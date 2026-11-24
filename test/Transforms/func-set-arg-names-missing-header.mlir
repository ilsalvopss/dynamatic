// RUN: not dynamatic-opt --func-set-arg-names="source=%S/Inputs/func-set-arg-names.c" %s 2>&1 | FileCheck %s

module {
  func.func @annotated(%arg0: i32, %arg1: i32, %arg2: i32) -> i32 {
    return %arg0 : i32
  }
}

// CHECK: Failed to parse C source:
// CHECK-SAME: dynamatic/Security.h
