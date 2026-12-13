// RUN: split-file %s %t
// RUN: dynamatic-opt %t/static.mlir --func-set-arg-names="source=%S/Inputs/func-set-arg-names.c include-dir=%S/../../include" | FileCheck %s --check-prefix=STATIC
// RUN: dynamatic-opt %t/dynamic.mlir --func-set-arg-names="source=%S/Inputs/func-set-arg-names.c include-dir=%S/../../include" | FileCheck %s --check-prefix=DYNAMIC
// RUN: not dynamatic-opt %t/unsupported.mlir --func-set-arg-names="source=%S/Inputs/func-set-arg-names.c include-dir=%S/../../include" 2>&1 | FileCheck %s --check-prefix=INVALID

//--- static.mlir

// The C source supplies names and annotations for already typed MLIR arguments.
// This metadata pass accepts ranked memrefs independently of element type.
// STATIC: func.func @array(%arg0: i32 {handshake.arg_name = "offset"}, %arg1: memref<2x4xvector<2xi32>> {handshake.arg_name = "key"}) -> i32 attributes {hwsec.secret_args = [1]}
func.func @array(%arg0: i32, %arg1: memref<2x4xvector<2xi32>>) -> i32 {
  return %arg0 : i32
}

//--- dynamic.mlir

// Unknown dimension sizes also carry contents metadata.
// DYNAMIC: func.func @array(%arg0: i32 {handshake.arg_name = "offset"}, %arg1: memref<?xi32> {handshake.arg_name = "key"}) -> i32 attributes {hwsec.secret_args = [1]}
func.func @array(%arg0: i32, %arg1: memref<?xi32>) -> i32 {
  return %arg0 : i32
}

//--- unsupported.mlir

// A standalone vector falls outside the numeric-scalar and memref contract.
// INVALID: hwsec.secret requires a numeric scalar or memref (parameter #1)
func.func @array(%arg0: i32, %arg1: vector<2xi32>) -> i32 {
  return %arg0 : i32
}
