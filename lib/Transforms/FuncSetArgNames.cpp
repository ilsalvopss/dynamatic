//===- FuncSetArgNames.cpp - Set argument names from C source ---*- C++ -*-===//
//
// Part of this file is part of the project assignment for the 2026 edition
// of the Polimi Hardware Security and Trust course by prof. Pilato
// and was authored in 2026 by Salvatore Passaro
//
// Dynamatic is under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//
//
// This file implements the --func-set-arg-names pass. It also transfers
// source-level security annotations to function attributes.
//
//===----------------------------------------------------------------------===//

#include "mlir/Dialect/Func/IR/FuncOps.h"
#include "mlir/IR/Attributes.h"
#include "mlir/IR/BuiltinAttributes.h"
#include "mlir/IR/BuiltinOps.h"
#include "mlir/IR/BuiltinTypes.h"
#include "mlir/IR/MLIRContext.h"
#include "clang-c/Index.h"
#include "llvm/ADT/STLExtras.h"

#include <utility>

// [START Boilerplate code for the MLIR pass]
#include "dynamatic/Transforms/Passes.h" // IWYU pragma: keep
namespace dynamatic {
#define GEN_PASS_DEF_FUNCSETARGNAMES
#include "dynamatic/Transforms/Passes.h.inc"
} // namespace dynamatic
// [END Boilerplate code for the MLIR pass]

using namespace mlir;
using namespace dynamatic;

using FuncArgs = SmallVector<std::string>;
using FuncSecretArgs = SmallVector<unsigned>;

namespace {

struct FuncInfo {
  FuncArgs argNames;
  FuncSecretArgs secretArgsIndices;
};

} // namespace

using FuncData = llvm::StringMap<FuncInfo>;
using FuncVisitorData = std::pair<FuncData &, ModuleOp>;

/// Returns the cursor's spelling as a C++ string.
static std::string getCursorSpelling(CXCursor cursor) {
  CXString cursorSpelling = clang_getCursorSpelling(cursor);
  std::string result = clang_getCString(cursorSpelling);

  clang_disposeString(cursorSpelling);
  return result;
}

/// Checks whether a parameter has the hwsec secret annotation.
static CXChildVisitResult visitParamAttr(CXCursor cursor, CXCursor _,
                                        CXClientData secretPtr) {
  if (clang_getCursorKind(cursor) == CXCursor_AnnotateAttr &&
      getCursorSpelling(cursor) == "hwsec.secret")
    *static_cast<bool *>(secretPtr) = true;

  return CXChildVisit_Continue;
}

/// Records parameter names and secret indices in a FuncInfo.
/// CXClientData is expected to be a `FuncInfo*`.
static CXChildVisitResult visitParamDecl(CXCursor cursor, CXCursor parent,
                                         CXClientData infoPtr) {
  CXCursorKind cursorKind = clang_getCursorKind(cursor);
  if (cursorKind != CXCursor_ParmDecl)
    return CXChildVisit_Continue;

  auto *info = static_cast<FuncInfo *>(infoPtr);
  const unsigned index = info->argNames.size();
  info->argNames.push_back(getCursorSpelling(cursor));

  // Check if the parameter has the secret attribute
  bool secret = false;
  clang_visitChildren(cursor, visitParamAttr, &secret);
  if (secret)
    info->secretArgsIndices.push_back(index);

  return CXChildVisit_Continue;
}

/// Keeps names from the first declaration and combines secret input indices.
static CXChildVisitResult visitFuncDecl(CXCursor cursor, CXCursor parent,
                                        CXClientData dataPtr) {
  CXCursorKind cursorKind = clang_getCursorKind(cursor);
  if (cursorKind != CXCursor_FunctionDecl)
    return CXChildVisit_Continue;

  auto &[data, module] = *static_cast<FuncVisitorData *>(dataPtr);
  const std::string funcName = getCursorSpelling(cursor);
  FuncInfo parsed;
  clang_visitChildren(cursor, visitParamDecl, &parsed);

  auto [it, inserted] = data.try_emplace(funcName, std::move(parsed));
  if (inserted) // First occurrance of this function, nothing to merge or check
    return CXChildVisit_Continue;

  auto &[argNames, secretArgsIndices] = it->second;

  if (argNames.size() != parsed.argNames.size()) {
    module.emitError() << "C parameter count differs between declarations of '"
                       << funcName << "' (" << argNames.size() << " vs "
                       << parsed.argNames.size() << ")";

    return CXChildVisit_Break;
  }

  if (secretArgsIndices != parsed.secretArgsIndices) {
    module.emitWarning()
        << "secret parameter annotations differ between declarations of '"
        << funcName << "'; merging secret input indices";

    for (unsigned idx : parsed.secretArgsIndices) {
      if (!llvm::is_contained(secretArgsIndices, idx))
        secretArgsIndices.push_back(idx);
    }

    llvm::sort(secretArgsIndices);
  }

  return CXChildVisit_Continue;
}

namespace {

/// Pass driver that transfers C parameter names and secret indices
/// to func.func attributes.
struct FuncSetArgNamesPass
    : public dynamatic::impl::FuncSetArgNamesBase<FuncSetArgNamesPass> {

  using FuncSetArgNamesBase::FuncSetArgNamesBase;

  void runDynamaticPass() override {
    // Open the source file with clang
    CXIndex index = clang_createIndex(0, 0);
    const std::string includeArg = "-I" + includeDir;
    SmallVector<const char *> parseArgs = {"-DDYNAMATIC_SECURITY_METADATA"};
    if (!includeDir.empty())
      parseArgs.push_back(includeArg.c_str());

    CXTranslationUnit unit = clang_parseTranslationUnit(
        index, source.c_str(), parseArgs.data(),
        static_cast<int>(parseArgs.size()), nullptr, 0, CXTranslationUnit_None);
    if (unit == nullptr) {
      llvm::errs() << "Unable to parse translation unit\n";
      return signalPassFailure();
    }

    // libclang can return an incomplete AST after a parse error.
    // now that we also check for security annotations here we're stricter
    // to avoid that an incomplete AST "loses" a security annotation
    for (unsigned i = 0, e = clang_getNumDiagnostics(unit); i < e; ++i) {
      CXDiagnostic diagnostic = clang_getDiagnostic(unit, i);

      if (clang_getDiagnosticSeverity(diagnostic) >= CXDiagnostic_Error) {
        const CXString message = clang_getDiagnosticSpelling(diagnostic);
        getOperation().emitError()
            << "Failed to parse C source: " << clang_getCString(message);
        clang_disposeString(message);
        clang_disposeDiagnostic(diagnostic);
        clang_disposeTranslationUnit(unit);
        clang_disposeIndex(index);
        return signalPassFailure();
      }

      clang_disposeDiagnostic(diagnostic);
    }

    CXCursor cursor = clang_getTranslationUnitCursor(unit);

    // Visit all functions in the C source and store the name of their arguments
    FuncData data;
    FuncVisitorData visitorData{data, getOperation()};
    const bool stopped = clang_visitChildren(cursor, visitFuncDecl, &visitorData);

    // Free all clang resources
    clang_disposeTranslationUnit(unit);
    clang_disposeIndex(index);
    if (stopped)
      return signalPassFailure();

    // Set argument names on func-level functions in the IR
    mlir::ModuleOp modOp = getOperation();
    MLIRContext *ctx = &getContext();
    auto nameAttrName = StringAttr::get(ctx, "handshake.arg_name");
    for (auto funcOp : modOp.getOps<func::FuncOp>()) {
      StringRef funcName = funcOp.getName();
      if (auto funcData = data.find(funcName); funcData != data.end()) {
        const auto &[argNames, secretArgsIndices]
          = funcData->second;

        if (argNames.size() != funcOp.getNumArguments()) {
          funcOp.emitError("C parameter count does not match MLIR argument count");
          return signalPassFailure();
        }

        SmallVector<Attribute> args;
        llvm::transform(argNames, std::back_inserter(args),
          [&](StringRef argName) {
              auto argNameAttr = StringAttr::get(ctx, argName);
              auto namedArgNameAttr = NamedAttribute(nameAttrName, argNameAttr);
              return DictionaryAttr::get(ctx, {namedArgNameAttr});
            });

        funcOp.setArgAttrsAttr(ArrayAttr::get(&getContext(), args));

        SmallVector<Attribute> secretArgs;
        for (unsigned idx : secretArgsIndices) {
          const Type type = funcOp.getArgument(idx).getType();
          if (!isa<IntegerType, FloatType, MemRefType>(type)) {
            funcOp.emitError()
                << "hwsec.secret requires a numeric scalar or memref "
                   "(parameter #" << idx << ")";
            return signalPassFailure();
          }

          secretArgs.push_back(
              IntegerAttr::get(IntegerType::get(ctx, 64), idx));
        }

        if (secretArgs.empty())
          funcOp->removeAttr("hwsec.secret_args");
        else
          funcOp->setAttr("hwsec.secret_args", ArrayAttr::get(ctx, secretArgs));
      } else {
        funcOp->emitError()
            << "Failed to find function in C source (" << source << ")";
        return signalPassFailure();
      }
    }
  };
};

} // namespace
