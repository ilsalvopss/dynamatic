// RUN: dynamatic-opt --func-set-arg-names="source=%S/Inputs/func-set-arg-names-pointer.c include-dir=%S/../../include" %s | FileCheck %s

module {
  func.func @pointer(%arg0: memref<i32>) -> i32 {
    %0 = memref.load %arg0[] : memref<i32>
    return %0 : i32
  }
}

// CHECK: func.func @pointer(%arg0: memref<i32> {handshake.arg_name = "key"}) -> i32 attributes {hwsec.secret_args = [0]}
