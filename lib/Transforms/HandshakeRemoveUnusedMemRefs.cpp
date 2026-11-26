//===- HandshakeRemoveUnusedMemRef.cpp - Remove unused MemRefs --*- C++ -*-===//
//
// Dynamatic is under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//
//
// This file implements the --handshake-remove-unused-memrefs pass.
//
//===----------------------------------------------------------------------===//

// [START Boilerplate code for the MLIR pass]
#include "dynamatic/Transforms/Passes.h" // IWYU pragma: keep
namespace dynamatic {
#define GEN_PASS_DEF_HANDSHAKEREMOVEUNUSEDMEMREFS
#include "dynamatic/Transforms/Passes.h.inc"
} // namespace dynamatic
// [END Boilerplate code for the MLIR pass]

using namespace dynamatic;

namespace dynamatic {

struct HandshakeRemoveUnusedMemRefsPass
    : dynamatic::impl::HandshakeRemoveUnusedMemRefsBase<
          HandshakeRemoveUnusedMemRefsPass> {

  using HandshakeRemoveUnusedMemRefsBase::HandshakeRemoveUnusedMemRefsBase;

  void runOnOperation() override {
    handshake::FuncOp func = getOperation();
    if (func.isExternal())
      return;

    // Iterate through the arguments backwards, this ensures that the block
    // argument indices remain stable after deletion.
    auto argNames = to_vector(func.getArgNames().getValue());
    auto secretAttr = func->getAttrOfType<ArrayAttr>("hwsec.secret_args");
    auto secretArgs = to_vector(secretAttr ? secretAttr.getValue()
                                         : ArrayRef<Attribute>());
    for (BlockArgument arg : llvm::reverse(func.getArguments())) {
      if (!arg.use_empty() || !isa<MemRefType>(arg.getType()))
        continue;

      unsigned argIndex = arg.getArgNumber();

      for (Attribute &entry : secretArgs) {
        auto index = dyn_cast<IntegerAttr>(entry);

        if (index && index.getType().isSignlessInteger(64)) {
          // A removed memref shouldn't at all be in the secret_args array

          if (index.getInt() == argIndex) {
            func.emitOpError("'hwsec.secret_args' must refer to a data "
                             "channel, got argument #") << argIndex;

            signalPassFailure();
            return;
          }

          // Erasing this slot shifts every later secret argument left.
          if (index.getInt() > argIndex)
            entry = IntegerAttr::get(index.getType(), index.getInt() - 1);
        }
      }

      func.eraseArgument(argIndex);
      argNames.erase(argNames.begin() + argIndex);
    }

    if (secretAttr)
      func->setAttr("hwsec.secret_args",
                    ArrayAttr::get(&getContext(), secretArgs));
    // Update the argument names as well.
    func->setAttr("argNames", ArrayAttr::get(&getContext(), argNames));
  }
};
} // namespace dynamatic
