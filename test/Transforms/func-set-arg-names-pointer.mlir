// RUN: not dynamatic-opt --func-set-arg-names="source=%S/Inputs/func-set-arg-names-pointer.c include-dir=%S/../../include" %s 2>&1 | FileCheck %s

module {
  func.func @pointer(%arg0: memref<i32>) -> i32 {
    %0 = memref.load %arg0[] : memref<i32>
    return %0 : i32
  }
}

// CHECK: hwsec.secret requires a scalar numeric parameter (parameter #0)
