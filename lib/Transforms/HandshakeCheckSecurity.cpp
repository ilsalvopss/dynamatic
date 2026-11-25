//===- HandshakeCheckSecurity.cpp - Check Handshake security ---*- C++ -*-===//
//
// Dynamatic is under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#include "dynamatic/Dialect/Handshake/HandshakeOps.h"
#include "llvm/ADT/DenseMap.h"
#include "llvm/ADT/STLExtras.h"
#include "llvm/ADT/SmallVector.h"

#include <utility>

// [START Boilerplate code for the MLIR pass]
#include "dynamatic/Transforms/Passes.h" // IWYU pragma: keep
namespace dynamatic {
#define GEN_PASS_DEF_HANDSHAKECHECKSECURITY
#include "dynamatic/Transforms/Passes.h.inc"
} // namespace dynamatic
// [END Boilerplate code for the MLIR pass]

using namespace mlir;
using namespace dynamatic;

/// Returns the results whose payload may depend on this operand's payload.
static ValueRange getPayloadDependentResults(const OpOperand &use) {
  Operation *op = use.getOwner();

  if (auto branch = dyn_cast<handshake::ConditionalBranchOp>(op)) {
    // From HandshakeOps.td:
    // The cbranch operation represents a conditional
    // branch.  The data input is propagated to one of the two outputs
    // based on the condition input.

    if (&use == &branch.getDataOperandMutable()[0])
      return op->getResults();

    return {};
  }

  if (auto mux = dyn_cast<handshake::MuxOp>(op)) {
    // Every candidate can supply the payload. The selector can change which
    // payload is chosen only when there are multiple candidates.
    if (&use == &mux.getSelectOperandMutable()[0] &&
        mux.getDataOperands().size() == 1)
      return {};

    return mux->getResults();
  }

  // Forks, branches, and buffers forward the payload. Init forwards inputs
  // after its reset token, and ndwire preserves the payload across stalls.
  if (isa<handshake::ForkOp, handshake::LazyForkOp, handshake::BranchOp,
          handshake::BufferOp, handshake::InitOp, handshake::NDWireOp>(op))
    return op->getResults();

  // A constant's ctrl decides when the token appears. The data is.. constant.
  // Look at HandshakeArithOps.td
  if (isa<handshake::ConstantOp>(op))
    return {};

  // noti complements its input bits. For arithmetic, including comparisons,
  // casts, and select, any operand may influence the result.
  if (isa<handshake::NotIOp, handshake::ArithOpInterface>(op))
    return op->getResults();

  // Stop at unsupported operations, such as merges. An empty result here is
  // not evidence of independence.
  return {};
}

static LogicalResult checkFunction(handshake::FuncOp func) {
  Attribute attr = func->getAttr("hwsec.secret_args");
  // External functions have no body to check, also
  // if there is no metadata, there are no secret inputs to check
  if (func.isExternal() || !attr)
    return success();

  const auto indices = dyn_cast<ArrayAttr>(attr);
  if (!indices)
    return func.emitOpError("'hwsec.secret_args' must be an array");

  // Maps each value to the secret arguments that may influence its payload.
  DenseMap<Value, SmallVector<unsigned>> payloadSources;
  // Worklist of (value, source) pairs to propagate through the SSA graph
  SmallVector<std::pair<Value, unsigned>> worklist;

  auto enqueue = [&](Value value, unsigned index) {
    auto &valueSources = payloadSources[value];
    if (llvm::is_contained(valueSources, index))
      return;

    valueSources.push_back(index);
    worklist.emplace_back(value, index);
  };

  // The frontend encodes zero-based argument positions as i64 attributes.
  // Validate the metadata before using it to look up an SSA block argument.
  for (Attribute entry : indices) {
    auto index = dyn_cast<IntegerAttr>(entry);

    if (!index || !index.getType().isSignlessInteger(64))
      return func.emitOpError("'hwsec.secret_args' must contain i64 indices");

    int64_t position = index.getInt();
    if (position < 0 || position >= func.getNumArguments())
      return func.emitOpError("'hwsec.secret_args' index out of range: ")
             << position;

    unsigned argIndex = static_cast<unsigned>(position);
    BlockArgument argument = func.getArgument(argIndex);

    if (!isa<handshake::ChannelType>(argument.getType()))
      return func.emitOpError("'hwsec.secret_args' must refer to a data channel, "
                              "got argument #") << argIndex;

    // First: mark the argument itself as dependent on its own index
    enqueue(argument, argIndex);
  }

  // Follow SSA uses until there are no new dependencies to propagate.
  // A (value, source) pair enters the worklist only once
  while (!worklist.empty()) {
    // pop a (value, source) pair
    auto [value, index] = worklist.pop_back_val();

    for (OpOperand &use : value.getUses()) {
      // use is any operand of an operation that uses value as an input

      for (Value result : getPayloadDependentResults(use)) {
        // Only data channels carry payload values for this worklist.
        if (isa<handshake::ChannelType>(result.getType()))
          enqueue(result, index);
      }
    }
  }

  auto warnIfSecret = [&](Operation *op, Value value, StringRef role) {
    const auto found = payloadSources.find(value);
    if (found == payloadSources.end())
      return;

    auto &secretIdxs = found->second;
    llvm::sort(secretIdxs);

    auto warning = op->emitWarning();

    warning << "@" << func.getName() << ": " << role << " may depend on secret "
            << (secretIdxs.size() == 1 ? "input " : "inputs ");
    llvm::interleaveComma(secretIdxs, warning, [&](unsigned index) {
      warning << '#' << index << " ('" << func.getArgName(index).getValue()
              << "')";
    });
  };

  for (auto branch : func.getOps<handshake::ConditionalBranchOp>()) {
    warnIfSecret(branch, branch.getConditionOperand(), "branch condition");
  }

  for (auto mux : func.getOps<handshake::MuxOp>()) {
    if (mux.getDataOperands().size() > 1)
      warnIfSecret(mux, mux.getSelectOperand(), "mux select");
  }

  return success();
}

namespace {

struct HandshakeCheckSecurityPass
    : public dynamatic::impl::HandshakeCheckSecurityBase<
          HandshakeCheckSecurityPass> {

  void runOnOperation() override {

    // Check every handshake.func in the module.
    for (const auto func : getOperation().getOps<handshake::FuncOp>()) {
      if (failed(checkFunction(func)))
        return signalPassFailure();
    }

    // We only emit warnings or we fail.
    // No changes are made to the IR, so all analyses are preserved.
    markAllAnalysesPreserved();
  }
};

} // namespace
