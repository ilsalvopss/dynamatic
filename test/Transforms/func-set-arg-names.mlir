// RUN: dynamatic-opt --func-set-arg-names="source=%S/Inputs/func-set-arg-names.c include-dir=%S/../../include" %s | FileCheck %s
// RUN: dynamatic-opt --func-set-arg-names="source=%S/Inputs/func-set-arg-names.c include-dir=%S/../../include" --lower-cf-to-handshake %s | FileCheck %s --check-prefix=HANDSHAKE

module {
  func.func @annotated(%arg0: i32, %arg1: i32, %arg2: i32) -> i32 {
    return %arg1 : i32
  }
  func.func @plain(%arg0: i32) -> i32 attributes {hwsec.secret_args = [0]} {
    return %arg0 : i32
  }
  func.func @renamed(%arg0: i32) -> i32 {
    return %arg0 : i32
  }
  func.func @no_args() {
    return
  }
  func.func @array(%arg0: i32, %arg1: memref<8xi32>) -> i32 {
    %c0 = arith.constant 0 : index
    %word = memref.load %arg1[%c0] {handshake.mem_interface = #handshake.mem_interface<MC>} : memref<8xi32>
    %result = arith.addi %word, %arg0 : i32
    return %result : i32
  }
}

// CHECK: func.func @annotated(%arg0: i32 {handshake.arg_name = "key"}, %arg1: i32 {handshake.arg_name = "data"}, %arg2: i32 {handshake.arg_name = "mask"}) -> i32 attributes {hwsec.secret_args = [0, 2]}
// CHECK: func.func @plain(%arg0: i32 {handshake.arg_name = "value"}) -> i32 {
// CHECK: func.func @renamed(%arg0: i32 {handshake.arg_name = "prototype_name"}) -> i32 {
// CHECK: func.func @no_args()
// CHECK: func.func @array(%arg0: i32 {handshake.arg_name = "offset"}, %arg1: memref<8xi32> {handshake.arg_name = "key"}) -> i32 attributes {hwsec.secret_args = [1]}

// HANDSHAKE: handshake.func @annotated(
// HANDSHAKE-SAME: argNames = ["key", "data", "mask", "start"]
// HANDSHAKE-SAME: hwsec.secret_args = [0, 2]
// HANDSHAKE: handshake.func @array(
// HANDSHAKE-SAME: argNames = ["offset", "key", "key_start", "start"]
// HANDSHAKE-SAME: hwsec.secret_args = [1]
