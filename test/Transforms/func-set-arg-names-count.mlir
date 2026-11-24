// RUN: not dynamatic-opt --func-set-arg-names="source=%S/Inputs/func-set-arg-names.c include-dir=%S/../../include" %s 2>&1 | FileCheck %s
// RUN: not dynamatic-opt --func-set-arg-names="source=%S/Inputs/func-set-arg-names-count.c" %s 2>&1 | FileCheck %s --check-prefix=DECL-COUNT

module {
  func.func @annotated(%arg0: i32, %arg1: i32) -> i32 {
    return %arg0 : i32
  }
}

// CHECK: C parameter count does not match MLIR argument count
// DECL-COUNT: C parameter count differs between declarations of 'annotated' (0 vs 2)
