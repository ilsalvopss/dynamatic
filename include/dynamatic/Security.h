//===- Security.h - Source-level security annotations ------------*- C -*-===//
//
// Dynamatic is under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//

#ifndef DYNAMATIC_SECURITY_H
#define DYNAMATIC_SECURITY_H

// Only the metadata reparse exposes annotations. Normal compilation produces
// ordinary LLVM IR without annotation intrinsics.
#ifdef DYNAMATIC_SECURITY_METADATA
#define HWSEC_SECRET __attribute__((annotate("hwsec.secret")))
#else
#define HWSEC_SECRET
#endif

#endif // DYNAMATIC_SECURITY_H
