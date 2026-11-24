// RUN: dynamatic-opt --func-set-arg-names="source=%S/Inputs/func-set-arg-names-declarations.c include-dir=%S/../../include" %s > %t.out 2> %t.err
// RUN: FileCheck %s --check-prefix=WARN < %t.err
// RUN: FileCheck %s < %t.out

// Keep the first declaration's names and collect all secret annotations,
// including annotations introduced after a definition.
module {
  func.func @direct(%arg0: i32, %arg1: i32) -> i32 {
    return %arg0 : i32
  }
  func.func @later(%arg0: i32, %arg1: i32) -> i32 {
    return %arg1 : i32
  }
  func.func @combined(%arg0: i32, %arg1: i32, %arg2: i32) -> i32 {
    return %arg1 : i32
  }
}

// WARN-NOT: warning:
// WARN: warning: secret parameter annotations differ between declarations of 'later'; merging secret input indices
// WARN-NOT: warning:
// WARN: warning: secret parameter annotations differ between declarations of 'combined'; merging secret input indices
// WARN-NOT: warning:

// CHECK-LABEL: func.func @direct(
// CHECK-SAME: handshake.arg_name = "key"
// CHECK-SAME: handshake.arg_name = "data"
// CHECK-SAME: hwsec.secret_args = [0]

// CHECK-LABEL: func.func @later(
// CHECK-SAME: handshake.arg_name = "key"
// CHECK-SAME: handshake.arg_name = "data"
// CHECK-SAME: hwsec.secret_args = [1]

// CHECK-LABEL: func.func @combined(
// CHECK-SAME: handshake.arg_name = "key"
// CHECK-SAME: handshake.arg_name = "data"
// CHECK-SAME: handshake.arg_name = "mask"
// CHECK-SAME: hwsec.secret_args = [0, 2]
