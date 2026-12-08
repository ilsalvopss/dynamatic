//===- HandshakeCheckSecurity.cpp - Check Handshake security ---*- C++ -*-===//
//
// This is part of the project assignment for the 2026 edition
// of the Polimi Hardware Security and Trust course by prof. Pilato
// and was authored in 2026 by Salvatore Passaro
//
// Dynamatic is under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#include "dynamatic/Analysis/NameAnalysis.h"
#include "dynamatic/Dialect/Handshake/HandshakeOps.h"
#include "dynamatic/Support/CFG.h"
#include "llvm/ADT/DenseMap.h"
#include "llvm/ADT/STLExtras.h"
#include "llvm/ADT/SmallVector.h"

#include <tuple>

// [START Boilerplate code for the MLIR pass]
#include "dynamatic/Transforms/Passes.h" // IWYU pragma: keep
namespace dynamatic {
#define GEN_PASS_DEF_HANDSHAKECHECKSECURITY
#include "dynamatic/Transforms/Passes.h.inc"
} // namespace dynamatic
// [END Boilerplate code for the MLIR pass]

using namespace mlir;
using namespace dynamatic;

namespace {

enum class DependencyKind { Payload, Availability };

/// Marks an unmodeled op.
struct Unmodeled {};

/// A secret can affect the bits a result carries, the arrival of its token,
/// or both. Each range refers to result storage owned by the operation.
struct DependentResults {
  ValueRange payload;
  ValueRange availability;
  bool modeled;

  DependentResults(ValueRange payload, ValueRange availability)
      : payload(payload), availability(availability), modeled(true) {}

  DependentResults(Unmodeled) : modeled(false) {}
};

} // namespace

/// Returns the results whose payload or availability may depend on the given
/// aspect of this operand.
/// The semantics here are:
///     (operand, Payload) => the op. results depend on the payload of `operand`
///     (operand, Availability) => the op. results depend on the availability of `operand`
/// We return an Unmodeled marker if we haven't got a model for that op.
static DependentResults getDependentResults(OpOperand &operand,
                                            DependencyKind kind) {
  Operation* op = operand.getOwner();
  const auto results = op->getResults();

  if (isa<handshake::MemPortOpInterface>(op)) {
    // Load/store ports forward the address and data on separate channels;
    // the order, both for operand & result is address, data.

    const auto forwarded = results.slice(operand.getOperandNumber(), 1);
    // `forwarded` contains the result operand that corresponds to the
    // input operand. for example, if operand is the address input, then
    // `forwarded` will contain the address output.

    // if op is the addr arg, the payload of addr result depends on the payload
    // of the addr inp
    // if op is the data arg, the payload of data result depends on the payload
    // of the data inp
    // availability of both doesn't depend on the payload
    if (kind == DependencyKind::Payload)
      return DependentResults {forwarded, {}};

    // kind == Availability:
    // via a very similar reasoning as above availability is "forwarded"
    return DependentResults {{}, forwarded};
  }

  // In the following ops the arguments die with the operation,
  // so they cannot influence any result.
  // TODO: maybe the availability of the operands of EndOp is really importnat instead....
  if (isa<handshake::SinkOp, handshake::DeadBufferOp, handshake::EndOp>(op))
    return {{}, {}};

  if (auto branch = dyn_cast<handshake::ConditionalBranchOp>(op)) {
    // From HandshakeOps.td:
    // The cbranch operation represents a conditional
    // branch. The data input is propagated to one of the two outputs
    // based on the condition input.

    // An operand's payload gets "propagated" only if it is the data operand
    if (kind == DependencyKind::Payload &&
        &operand == &branch.getDataOperandMutable()[0])
      return DependentResults {results, {}};

    // either kind == Payload and operand is the condition
    //    => the condition's payload chooses which output. thus the
    //       availability of the output depends on the payload of the condition.
    // or kind == Availability and operand is any:
    //    => the availability of the output depends on the Availability of
    //       both inputs (data+condition)

    return DependentResults {{}, results};
  }

  if (isa<handshake::MergeOp, handshake::ControlMergeOp>(op)) {
    // Result 0 carries the winning input's payload. For control_merge,
    // result 1 identifies its port (index), so a secret payload in `operand`
    // propagates only to result 0.
    if (kind == DependencyKind::Payload)
      return DependentResults {results.take_front(), {}};

    // kind == Availability:

    // Each output gets a token from the winning input. With one input the
    // control_merge index is always zero and the same port supplies the data.
    // Its arrival can therefore change only the availability of the outputs.
    if (op->getNumOperands() == 1)
      return DependentResults {{}, results};

    // With competing inputs, arrival can change the winning port. That can
    // change the selected payload and, for control_merge, the numeric index.
    return DependentResults {results, results};
  }

  if (auto mux = dyn_cast<handshake::MuxOp>(op)) {
    // Every candidate can supply the payload. The selector can change which
    // payload is chosen only when there are multiple candidates.

    // Output valid requires the selector token AND the selected candidate.
    // Any candidate can be selected, so conservatively follow its arrival.
    if (kind == DependencyKind::Availability)
      return DependentResults {{}, results};

    // kind == Payload:

    if (&operand == &mux.getSelectOperandMutable()[0]) {
      // The selector's payload choose which candidate's valid gates the output.
      if (mux.getDataOperands().size() == 1)
        return DependentResults {{}, results};

      return DependentResults {results, results};
    }

    // kind == Payload && operand is a "candidate" input
    return DependentResults {results, {}};
  }

  if (kind == DependencyKind::Availability) {
    // A buffer can delay a token, but a token "exiting" requires it has
    // entered before!
    // Forwarders, arithmetic, and join may wait on this operand's token.
    // For init, this conservatively covers tokens after its reset token.
    // ArithOpInterface includes constants, whose trigger controls emission.
    if (isa<handshake::ForkOp, handshake::LazyForkOp, handshake::BranchOp,
            handshake::BufferOp, handshake::InitOp, handshake::NDWireOp,
            handshake::NotIOp, handshake::ArithOpInterface, handshake::JoinOp>(
            op))
      return DependentResults {{}, results};

    // We have no model for the availability of other operations
    // let's be clear on that
    return Unmodeled{};
  }

  // kind == Payload:

  // Forks, branches, and buffers forward the payload. Init forwards inputs
  // after its reset token, and ndwire preserves the payload across stalls.
  if (isa<handshake::ForkOp, handshake::LazyForkOp, handshake::BranchOp,
          handshake::BufferOp, handshake::InitOp, handshake::NDWireOp>(op))
    return DependentResults {results, {}};

  // A constant's ctrl decides when the token appears. The data is.. constant.
  // Look at HandshakeArithOps.td
  if (isa<handshake::ConstantOp>(op))
    return {{}, {}};

  // Join has only control inputs and produces no payload.
  if (isa<handshake::JoinOp>(op))
    return {{}, {}};

  // The select condition chooses both the payload and which candidate must
  // arrive. Input availability is already handled by the common rule above.
  if (auto select = dyn_cast<handshake::SelectOp>(op)) {
    if (&operand == &select.getConditionMutable()[0])
      return DependentResults {results, results};
  }

  // noti complements its input bits (and it's outside the ArithOpInterface).
  // For arithmetic, including comparisons, casts, and select,
  // any operand may influence the result.
  if (isa<handshake::NotIOp, handshake::ArithOpInterface>(op))
    return DependentResults {results, {}};

  // We have no model for the payload of other operations
  // let's be clear on that
  return Unmodeled{};

}

static LogicalResult checkFunction(handshake::FuncOp func, bool strict = false) {
  Attribute attr = func->getAttr("hwsec.secret_args");
  // If there is no metadata, there are no secret inputs to check.
  if (!attr)
    return success();

  const auto indices = dyn_cast<ArrayAttr>(attr);
  if (!indices)
    return func.emitOpError("'hwsec.secret_args' must be an array");

  // Maps each value to the secret arguments that may influence its payload.
  DenseMap<Value, SmallVector<unsigned>> payloadSources;
  // A public payload can arrive on "a secretly chosen route".
  // Track also the "availability" of token
  DenseMap<Value, SmallVector<unsigned>> availabilitySources;
  // Worklist of (value, source) pairs to propagate through the SSA graph,
  // tagged with the kind of dependency that reached the value.
  SmallVector<std::tuple<Value, unsigned, DependencyKind>> worklist;

  auto enqueue = [&](Value value, unsigned index, DependencyKind kind) {
    auto &sources =
        kind == DependencyKind::Payload ? payloadSources : availabilitySources;

    auto &valueSources = sources[value];
    if (llvm::is_contained(valueSources, index))
      return;

    valueSources.push_back(index);
    worklist.emplace_back(value, index, kind);
  };

  // The frontend encodes zero-based argument positions as i64 attributes.
  // Validate the metadata against the signature, including external functions.
  auto argumentTypes = func.getArgumentTypes();
  for (Attribute entry : indices) {
    auto index = dyn_cast<IntegerAttr>(entry);

    if (!index || !index.getType().isSignlessInteger(64))
      return func.emitOpError("'hwsec.secret_args' must contain i64 indices");

    int64_t position = index.getInt();
    if (position < 0 || position >= func.getNumArguments())
      return func.emitOpError("'hwsec.secret_args' index out of range: ")
             << position;

    unsigned argIndex = static_cast<unsigned>(position);
    if (!isa<handshake::ChannelType, MemRefType>(argumentTypes[argIndex]))
      return func.emitOpError("'hwsec.secret_args' must refer to a data channel "
                              "or memref, got argument #") << argIndex;

    // First: mark the argument itself as dependent on its own index.
    // External functions have no body to check.
    if (!func.isExternal())
      enqueue(func.getArgument(argIndex), argIndex, DependencyKind::Payload);
  }

  // Follow SSA uses until there are no new dependencies to propagate.
  // A (value, source) pair enters the worklist only once per kind.
  while (!worklist.empty()) {
    // Pop a (value, source) pair and the kind to propagate.
    auto [value, index, kind] = worklist.pop_back_val();

    for (OpOperand &use : value.getUses()) {
      // use is any operand of an operation that uses value as an input

      auto results = getDependentResults(use, kind);

      for (Value result : results.payload) {
        // Only data channels carry payload values for this worklist.
        if (isa<handshake::ChannelType>(result.getType()))
          enqueue(result, index, DependencyKind::Payload);
      }

      for (Value result : results.availability)
        enqueue(result, index, DependencyKind::Availability);
    }
  }

  // A decision reads the predicate or selector bits when its token arrives.
  auto warnIfSecret = [&](Operation *op, Value value, StringRef role) {
    const auto found = payloadSources.find(value);
    if (found == payloadSources.end())
      return success();

    auto &secretIdxs = found->second;
    llvm::sort(secretIdxs);

    auto diagnostic = strict ? op->emitError() : op->emitWarning();

    auto bb = getLogicBB(op);
    auto name = op->getAttrOfType<StringAttr>(NameAnalysis::ATTR_NAME);
    bool hasName = name && !name.getValue().empty();
    diagnostic << "@" << func.getName();
    if (bb || hasName) {
      diagnostic << " [";
      if (bb)
        diagnostic << "BB " << *bb;
      if (bb && hasName)
        diagnostic << ", ";
      if (hasName)
        diagnostic << name.getValue();
      diagnostic << "]";
    }

    diagnostic << ": " << role << " may depend on secret "
               << (secretIdxs.size() == 1 ? "input " : "inputs ");
    llvm::interleaveComma(secretIdxs, diagnostic, [&](unsigned index) {
      diagnostic << '#' << index << " ('" << func.getArgName(index).getValue()
                 << "')";
    });

    return strict ? failure() : success();
  };

  LogicalResult result = success();

  for (auto branch : func.getOps<handshake::ConditionalBranchOp>()) {
    if (failed(warnIfSecret(branch, branch.getConditionOperand(),
                            "branch condition")))
      result = failure();
  }

  for (auto mux : func.getOps<handshake::MuxOp>()) {
    if (mux.getDataOperands().size() > 1 &&
        failed(warnIfSecret(mux, mux.getSelectOperand(), "mux select")))
      result = failure();
  }

  for (auto select : func.getOps<handshake::SelectOp>()) {
    if (failed(warnIfSecret(select, select.getCondition(), "select condition")))
      result = failure();
  }

  return result;
}

namespace {

struct HandshakeCheckSecurityPass
    : public dynamatic::impl::HandshakeCheckSecurityBase<
          HandshakeCheckSecurityPass> {

  using HandshakeCheckSecurityBase::HandshakeCheckSecurityBase;

protected:
  void runOnOperation() override {
    LogicalResult result = success();

    // Check every handshake.func in the module.
    for (const auto func : getOperation().getOps<handshake::FuncOp>()) {
      // When strict, we fail on any warning;
      // regardless, we always emit all warnings
      if (failed(checkFunction(func, failOnWarning)))
        result = failure();
    }

    if (failed(result))
      return signalPassFailure();

    // We only emit warnings or we fail.
    // No changes are made to the IR, so all analyses are preserved.
    markAllAnalysesPreserved();
  }
};

} // namespace
