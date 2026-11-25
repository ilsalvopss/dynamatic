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

/// Returns the results whose carried data may depend on this operand. This
/// first version tracks payload values. It does not track token availability.
static ValueRange getDependentResults(const OpOperand &use) {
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
    // With one candidate, the selector cannot change the carried value.
    if (&use == &mux.getSelectOperandMutable()[0] &&
        mux.getDataOperands().size() == 1)
      return {};

    return mux->getResults();
  }

  // A constant's ctrl decides when the token appears. The data is.. constant.
  // Look at HandshakeArithOps.td
  if (isa<handshake::ConstantOp>(op))
    return {};

  // These routing ops copy their input data. For arithmetic (including
  // comparisons, casts, and select), conservatively track every operand as a
  // possible influence on the result, without evaluating the computation.
  if (isa<handshake::ForkOp, handshake::LazyForkOp, handshake::BufferOp,
          handshake::BranchOp, handshake::ArithOpInterface>(op))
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

  // Map from a SSA value to the set of argument indices that may influence it
  DenseMap<Value, SmallVector<unsigned>> sources;
  // Worklist of (value, source) pairs to propagate through the SSA graph
  SmallVector<std::pair<Value, unsigned>> worklist;

  auto enqueue = [&](Value value, unsigned index) {
    auto &valueSources = sources[value];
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

      for (const Value result : getDependentResults(use)) {
        // Only data channels carry payload values for this worklist.
        if (isa<handshake::ChannelType>(result.getType()))
          enqueue(result, index);
      }
    }
  }

  // Propagation done

  // Obvious security violation: a secret input is used as a branch condition
  for (auto branch : func.getOps<handshake::ConditionalBranchOp>()) {
    auto found = sources.find(branch.getConditionOperand());
    if (found == sources.end())
      continue;

    // Note that if the branch condition didn't depend on any secret inputs,
    // it won't be in the sources map.

    auto &secretIdxs = found->second;
    llvm::sort(secretIdxs);

    auto warning = branch.emitWarning();

    warning << "@" << func.getName()
            << ": branch condition may depend on secret "
            << (secretIdxs.size() == 1 ? "input " : "inputs ");

    llvm::interleaveComma(secretIdxs, warning, [&](unsigned index) {
      warning << '#' << index << " ('" << func.getArgName(index).getValue()
              << "')";
    });
  }

  // A secret input is used as a mux select
  for (auto mux : func.getOps<handshake::MuxOp>()) {
    if (mux.getDataOperands().size() <= 1) {
      // A mux with less than 2 data operands cannot disclose much
      continue;
    }

    auto found = sources.find(mux.getSelectOperand());
    if (found == sources.end())
      continue;

    auto &secretIdxs = found->second;
    llvm::sort(secretIdxs);

    auto warning = mux.emitWarning();

    warning << "@" << func.getName()
            << ": mux select may depend on secret "
            << (secretIdxs.size() == 1 ? "input " : "inputs ");

    llvm::interleaveComma(secretIdxs, warning, [&](unsigned index) {
      warning << '#' << index << " ('" << func.getArgName(index).getValue()
              << "')";
    });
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
