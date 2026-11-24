//===- HandshakeCheckSecurity.cpp - Check Handshake security ---*- C++ -*-===//
//
// Dynamatic is under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#include "dynamatic/Dialect/Handshake/HandshakeOps.h"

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

struct HandshakeCheckSecurityPass
    : public dynamatic::impl::HandshakeCheckSecurityBase<
          HandshakeCheckSecurityPass> {

  void runOnOperation() override {

    // Check every handshake.func in the module.
    for (const auto func : getOperation().getOps<handshake::FuncOp>()) {

    }

    // We only emit warnings or we fail.
    // No changes are made to the IR, so all analyses are preserved.
    markAllAnalysesPreserved();
  }
};

} // namespace
