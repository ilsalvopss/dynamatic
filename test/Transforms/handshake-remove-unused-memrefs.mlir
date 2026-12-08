// RUN: split-file %s %t
// RUN: dynamatic-opt %t/valid.mlir --handshake-remove-unused-memrefs | FileCheck %s
// RUN: dynamatic-opt %t/secret-memref.mlir --handshake-remove-unused-memrefs | FileCheck %s --check-prefix=REMOVED
// RUN: dynamatic-opt %t/malformed.mlir --handshake-remove-unused-memrefs --verify-diagnostics -o /dev/null

//--- valid.mlir

// Remove annotated arrays before, between, and after two secret scalars.
// The remaining secret indices must still refer to the scalars.
// CHECK-LABEL: handshake.func @shifted(
// CHECK-SAME: argNames = ["key", "limit", "public", "start"]
// CHECK-SAME: hwsec.secret_args = [0, 1]
handshake.func @shifted(
    %unused0: memref<4xi32>, %key: !handshake.channel<i32>,
    %unused1: memref<4xi32>, %limit: !handshake.channel<i32>,
    %public: !handshake.channel<i32>, %unused2: memref<4xi32>,
    %start: !handshake.control<>) -> !handshake.control<>
    attributes {hwsec.secret_args = [0, 1, 2, 3, 5]} {
  sink %key : <i32>
  sink %limit : <i32>
  sink %public : <i32>
  end %start : <>
}

// Removing a trailing array must leave the earlier scalar's index unchanged.
// CHECK-LABEL: handshake.func @unchanged(
// CHECK-SAME: argNames = ["key", "start"]
// CHECK-SAME: hwsec.secret_args = [0]
handshake.func @unchanged(%key: !handshake.channel<i1>,
    %unused: memref<4xi32>, %start: !handshake.control<>)
    -> !handshake.control<> attributes {hwsec.secret_args = [0]} {
  sink %key : <i1>
  end %start : <>
}

// An ordinary function must not "gain" secrecy metadata during argument removal.
// CHECK-LABEL: handshake.func @unmarked(
// CHECK-SAME: argNames = ["public"]
// CHECK-NOT: hwsec.secret_args
handshake.func @unmarked(%unused: memref<4xi32>, %public: !handshake.channel<i32>)
    -> !handshake.channel<i32> {
  end %public : <i32>
}

//--- secret-memref.mlir

// The only secret is removed. The public input shifts into its old slot.
// REMOVED-LABEL: handshake.func @unused_secret(
// REMOVED-SAME: argNames = ["public", "start"]
// REMOVED-SAME: hwsec.secret_args = []
handshake.func @unused_secret(%key: memref<4xi32>, %public: !handshake.channel<i1>,
    %start: !handshake.control<>) -> !handshake.control<>
    attributes {hwsec.secret_args = [0]} {
  sink %public : <i1>
  end %start : <>
}

//--- malformed.mlir

// Reject an invalid entry type before removing any arguments.
// expected-error @below {{'hwsec.secret_args' must contain i64 indices}}
handshake.func @malformed(%unused: memref<4xi32>, %public: !handshake.channel<i32>)
    -> !handshake.channel<i32> attributes {hwsec.secret_args = [0 : i32]} {
  end %public : <i32>
}
