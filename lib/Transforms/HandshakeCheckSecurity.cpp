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
#include "llvm/ADT/DenseSet.h"
#include "llvm/ADT/MapVector.h"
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

struct MemoryDependencies {
  // Maps a memory interface (LSQ or MC) to the memref it "wraps".
  DenseMap<Operation*, Value> regions;

  // Maps a memref to the data channels that can read from it.
  DenseMap<Value, SmallVector<Value>> reads;

  // Map the address input operand of a memory interface to the data channel
  // that will carry the data read/wrote from/to that address.
  DenseMap<OpOperand*, Value> addresses;

  // Store address and data input operands that can affect region contents.
  // This includes the control operands of LSQ groups with stores.
  // The operand's owner identifies the region through `regions`.
  DenseSet<OpOperand*> writes;

  // Control operands of LSQ groups.
  DenseSet<OpOperand*> lsqGroupControls;
};

} // namespace

/// Returns the results whose payload or availability may depend on the given
/// aspect of this operand.
/// The semantics here are:
///     (operand, Payload) => the op. results depend on the payload of `operand`
///     (operand, Availability) => the op. results depend on the availability of `operand`
/// We return an Unmodeled marker if we haven't got a model for that op.
static DependentResults getDependentResults(OpOperand &operand,
                                            const DependencyKind kind) {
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
    // NOTE: the data result dependency on the addr argument is modeled by the
    //       memory-interface model produced by getMemoryDependencies()
    // availability of both doesn't depend on the payload
    if (kind == DependencyKind::Payload)
      return DependentResults {forwarded, {}};

    // kind == Availability:
    // via a very similar reasoning as above availability is "forwarded"
    return DependentResults {{}, forwarded};
  }

  // In the following ops the arguments die with the operation,
  // so they cannot influence any result.
  // `End` op availability is reported after propagation.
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

/// Collects relevant aspects (see MemoryDependencies) of each memory interface
/// in the function `func`.
static MemoryDependencies getMemoryDependencies(handshake::FuncOp func) {
  MemoryDependencies memory;

  // memory controller (MC) and LSQ ops both implement MemoryOpInterface
  // each of them is responsible for a memory region, identified by a memref
  for (auto interface : func.getOps<handshake::MemoryOpInterface>()) {
    auto ports = getMemoryPorts(interface);

    Value memref;

    if (interface.isMasterInterface()) {
      // here the possible cases are:
      // 1. `interface` is a memory controller, by itself
      // 2. `interface` is a memory controller, and an LSQ is connected to it
      // 3. `interface` is an LSQ, by itself

      // In each case, the interface carries the memref as an operand.
      memref = interface.getMemRef();
    } else if (!ports.interfacePorts.empty()) {
      // Note the ELSE here!
      // The interface must be an LSQ connected to a memory controller.
      // We're recovering the memref from the connected controller
      auto controller = cast<MCLoadStorePort>(ports.interfacePorts.front());
      memref = controller->getMCOp().getMemRef();
    }

    if (!memref) {
      // This should never happen? Maybe a warning could be issued here
      continue;
    }

    Operation* op = interface.getOperation();

    memory.regions[op] = memref;

    auto &reads = memory.reads[memref];
    auto addRead = [&](const unsigned addressIdx, const unsigned resultIdx) {
      // This result is the channel on which the interface returns the read data.
      const Value dataReadChannel = op->getResult(resultIdx);

      // This memref can be accessed from this read channel:
      // If the region's contents become secret, this response may carry them.
      reads.push_back(dataReadChannel);

      // This address input to the memory interface
      // selects the data that will be read on this channel.
      memory.addresses[&op->getOpOperand(addressIdx)] = dataReadChannel;
    };

    for (const auto &group : ports.groups) {
      if (group.ctrlPort && isa<handshake::LSQOp>(op)) {
        auto* control = &op->getOpOperand(group.ctrlPort->getCtrlInputIndex());

        // Collect the control operands of all LSQ groups
        memory.lsqGroupControls.insert(control);

        // If the group has a control input and it is an LSQ with stores
        // then the control input availability may affect region contents
        if (group.hasAnyPort<StorePort>())
          memory.writes.insert(control);
      }

      // Each port description is a connection to a load/store op
      for (const auto &port : group.accessPorts) {
        if (auto load = dyn_cast<LoadPort>(port)) {
          // This port represents a load from the memory interface

          // The address input selects the data that will be read on the data output.
          addRead(load->getAddrInputIndex(), load->getDataOutputIndex());
        } else if (auto store = dyn_cast<StorePort>(port)) {
          auto* address = &op->getOpOperand(store->getAddrInputIndex());

          // this address input channel selects the target of a store
          memory.addresses.try_emplace(address);

          // this address input channel selects the target of a store,
          // so it can affect region contents
          memory.writes.insert(address);

          // this data input channel carries the data to be stored,
          // so it can affect region contents
          memory.writes.insert(&op->getOpOperand(store->getDataInputIndex()));
        }
      }
    }

    // MCs can also serve reads from an LSQ through a shared connection
    for (const auto &port : ports.interfacePorts) {
      // An LSQLoadStorePort describes the LSQ client of the current controller
      if (auto lsq = dyn_cast<LSQLoadStorePort>(port)) {
        // The LSQ sends a read address to the MC and receives a response back

        addRead(lsq->getLoadAddrInputIndex(), lsq->getLoadDataOutputIndex());
      }
    }
  }

  return memory;
}

static LogicalResult checkFunction(handshake::FuncOp func, bool strict = false) {
  Attribute attr = func->getAttr("hwsec.secret_args");
  // If there is no security metadata, there are no secret inputs to check.
  if (!attr)
    return success();

  const auto indices = dyn_cast<ArrayAttr>(attr);
  if (!indices)
    return func.emitOpError("'hwsec.secret_args' must be an array");

  // Maps each value to the secret arguments that may influence its payload,
  // or its contents for a memref.
  DenseMap<Value, SmallVector<unsigned>> payloadSources;

  // Maps each value to the secret arguments that may influence its availability
  DenseMap<Value, SmallVector<unsigned>> availabilitySources;

  // Maps each unmodeled operation to the secret arguments that may influence
  // its payload or availability. Those will intentionally be over-conservative.
  llvm::MapVector<Operation*, SmallVector<unsigned>> unmodeledSources;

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
  const auto argumentTypes = func.getArgumentTypes();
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

    // First: mark the argument Value itself as dependent on its own index.
    // External functions have no body to check.
    if (!func.isExternal())
      enqueue(func.getArgument(argIndex), argIndex, DependencyKind::Payload);
  }

  if (worklist.empty())
    return success();

  const auto memory = getMemoryDependencies(func);

  // Follow SSA uses until there are no new dependencies to propagate.
  // A (value, source) pair enters the worklist only once per kind.
  while (!worklist.empty()) {
    // Pop a (value, source) pair and the kind to propagate.
    auto [value, index, kind] = worklist.pop_back_val();

    // If value is a memref, all the reads from it may carry its contents.
    // Propagate to all read channels that can read from this memref
    if (auto it = memory.reads.find(value); it != memory.reads.end()) {
      for (Value channel : it->second)
        enqueue(channel, index, DependencyKind::Payload);
    }

    for (OpOperand& use : value.getUses()) {
      // use is any operand of an operation that uses value as an argument
      Operation* op = use.getOwner();

      // If this operand is an input argument to a memory interface:
      if (Value memref = memory.regions.lookup(op)) {
        // If this is an operand coming from a store,
        // either the address or the data input, then the contents of the
        // destination memref may be affected by the secret input.
        // The control of an LSQ group can also determine whether it writes.
        if (memory.writes.contains(&use))
          enqueue(memref, index, DependencyKind::Payload);

        // `address` has a value if this operand is an address input
        // to a memory interface.
        auto address = memory.addresses.find(&use);
        bool secretAddress = kind == DependencyKind::Payload &&
                             address != memory.addresses.end();

        // If address is mapped to a read channel, the read data
        // depends on the address input, which may depend on a secret input.
        if (secretAddress && address->second)
          enqueue(address->second, index, DependencyKind::Payload);

        if (secretAddress || kind == DependencyKind::Availability) {
          // This is an address input to a memory interface or
          // the secret aspect of this operand is its availability
          // Thus, the availability of any result of this memory interface
          // may depend on the secret input availability.
          for (Value result : op->getResults())
            enqueue(result, index, DependencyKind::Availability);
        }

        continue;
      }

      // This operand is not an input to a memory interface,
      // let's follow the SSA graph
      auto results = getDependentResults(use, kind);
      if (!results.modeled) {
        // We have no model for the operation's behavior.
        // Let's be clear on that, and report it to the user.
        auto &sources = unmodeledSources[op];
        if (!llvm::is_contained(sources, index))
          sources.push_back(index);

        continue;
      }

      for (Value result : results.payload) {
        // Only data channels carry payload values for this worklist.
        if (isa<handshake::ChannelType>(result.getType()))
          enqueue(result, index, DependencyKind::Payload);
      }

      for (Value result : results.availability)
        enqueue(result, index, DependencyKind::Availability);
    }
  }

  // Helper: report a warning or error if an op that may depend on secret inputs
  auto report = [&](Operation* op, StringRef role,
                    SmallVector<unsigned>& secretIdxs,
                    StringRef detail = {}) {
    llvm::sort(secretIdxs);

    auto diagnostic = strict ? op->emitError() : op->emitWarning();

    auto bb = getLogicBB(op);
    const auto name = op->getAttrOfType<StringAttr>(NameAnalysis::ATTR_NAME);
    const bool hasName = name && !name.getValue().empty();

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

    if (!detail.empty())
      diagnostic << " (" << detail << ')';
  };

  LogicalResult result = success();

  // Helper: check if a value may depend on secret inputs, and report it if so.
  //         also track a failure if strict is set.
  auto warnIfSecret = [&](Operation* op, const Value value, StringRef role) {
    const auto found = payloadSources.find(value);
    if (found == payloadSources.end())
      return;

    report(op, role, found->second);
    if (strict)
      result = failure();
  };

  auto end = dyn_cast<handshake::EndOp>(func.getBodyBlock()->getTerminator());
  if (!end)
    return func.emitOpError("expected a handshake.end terminator");

  // Helper: report secret-dependent timing at a function result or external
  //         memory interface.
  auto reportTiming = [&](Operation* op, SmallVector<unsigned>& sources,
                          const StringRef label, const StringRef name) {
    if (sources.empty())
      return;

    std::string detail = (label + " '" + name + "'").str();
    report(op, "output timing", sources, detail);
    if (strict)
      result = failure();
  };

  // For each output of the function
  for (auto [index, value] : llvm::enumerate(end.getInputs())) {
    const auto found = availabilitySources.find(value);
    if (found == availabilitySources.end())
      continue;

    // If any secret may affect the availability of this output report it
    reportTiming(end, found->second, "result", func.getResName(index).getValue());
  }

  // For each external memref entering this function check if any secret
  // may affect the timing of requests to it
  for (auto indexedArg : llvm::enumerate(func.getArguments())) {
    Value arg = indexedArg.value();
    if (!isa<MemRefType>(arg.getType()))
      continue;

    auto users = arg.getUsers();
    auto master = llvm::find_if(users, [&](Operation* user) {
      auto interface = dyn_cast<handshake::MemoryOpInterface>(user);
      return interface && interface.isMasterInterface() &&
             interface.getMemRef() == arg;
    });
    if (master == users.end())
      continue;

    // Sources will contain the indices of secret arguments that
    // may affect the timing of requests to this memref.
    SmallVector<unsigned> sources;
    auto collect = [&](const auto &dependencies, OpOperand* input) {
      // `input` must be an operand of a memory interface handling this memref
      if (memory.regions.lookup(input->getOwner()) != arg)
        return;

      // `input` operand must correspond to a value that we tracked as
      // potentially depending on secret inputs
      auto found = dependencies.find(input->get());
      if (found == dependencies.end())
        return;

      for (unsigned source : found->second) {
        if (!llvm::is_contained(sources, source))
          sources.push_back(source);
      }
    };

    // Request timing can depend on address bits or on the arrival of
    // address, store data, or LSQ group control tokens.

    // Collect all relevant address inputs
    for (const auto& [address, _] : memory.addresses) {
      collect(payloadSources, address);
      collect(availabilitySources, address);
    }
    // Collect all relevant store data inputs
    for (OpOperand* write : memory.writes) {
      collect(availabilitySources, write);
    }
    // Collect all relevant LSQ group control inputs
    for (OpOperand* control : memory.lsqGroupControls) {
      collect(availabilitySources, control);
    }

    reportTiming(*master, sources, "memory requests for",
                 func.getArgName(indexedArg.index()).getValue());
  }

  for (auto branch : func.getOps<handshake::ConditionalBranchOp>()) {
    warnIfSecret(branch, branch.getConditionOperand(), "branch condition");
  }

  for (auto mux : func.getOps<handshake::MuxOp>()) {
    if (mux.getDataOperands().size() > 1)
      warnIfSecret(mux, mux.getSelectOperand(), "mux select");
  }

  for (auto select : func.getOps<handshake::SelectOp>()) {
    warnIfSecret(select, select.getCondition(), "select condition");
  }

  for (auto port : func.getOps<handshake::MemPortOpInterface>()) {
    StringRef role = isa<handshake::LoadOp>(port.getOperation())
                         ? "load address"
                         : "store address";

    warnIfSecret(port, port.getAddressInput(), role);
  }

  for (auto& [op, sources] : unmodeledSources) {
    std::string role =
        ("unmodeled operation '" + op->getName().getStringRef() + "'").str();

    report(op, role, sources);
    if (strict)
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
