// RUN: split-file %s %t
// RUN: dynamatic-opt %t/valid.mlir --handshake-remove-unused-memrefs | FileCheck %s
// RUN: dynamatic-opt %t/valid.mlir --handshake-remove-unused-memrefs --handshake-check-security --verify-diagnostics -o /dev/null
// RUN: dynamatic-opt %t/secret-memref.mlir --handshake-remove-unused-memrefs --verify-diagnostics -o /dev/null
// RUN: dynamatic-opt %t/malformed.mlir --handshake-remove-unused-memrefs --handshake-check-security --verify-diagnostics -o /dev/null

//--- valid.mlir

// Remove arrays before, between, and after two secret scalars. The diagnostic
// must still name the scalars, rather than the public inputs shifted into place.
// CHECK-LABEL: handshake.func @shifted(
// CHECK-SAME: argNames = ["key", "limit", "public", "start"]
// CHECK-SAME: hwsec.secret_args = [0, 1]
handshake.func @shifted(
    %unused0: memref<4xi32>, %key: !handshake.channel<i32>,
    %unused1: memref<4xi32>, %limit: !handshake.channel<i32>,
    %public: !handshake.channel<i32>, %unused2: memref<4xi32>,
    %start: !handshake.control<>) -> !handshake.control<>
    attributes {hwsec.secret_args = [1, 3]} {
  %condition = cmpi ugt, %key, %limit : <i32>
  // expected-warning @below {{@shifted: branch condition may depend on secret inputs #0 ('key'), #1 ('limit')}}
  %yes, %no = cond_br %condition, %start : !handshake.channel<i1>, <>
  sink %public : <i32>
  sink %no : <>
  end %yes : <>
}

// Removing a trailing array must leave the earlier scalar's index unchanged.
// CHECK-LABEL: handshake.func @unchanged(
// CHECK-SAME: argNames = ["key", "start"]
// CHECK-SAME: hwsec.secret_args = [0]
handshake.func @unchanged(%key: !handshake.channel<i1>,
    %unused: memref<4xi32>, %start: !handshake.control<>)
    -> !handshake.control<> attributes {hwsec.secret_args = [0]} {
  // expected-warning @below {{@unchanged: branch condition may depend on secret input #0 ('key')}}
  %yes, %no = cond_br %key, %start : !handshake.channel<i1>, <>
  sink %no : <>
  end %yes : <>
}

// An ordinary function must not "gain" secrecy metadata during argument removal.
// CHECK-LABEL: handshake.func @unmarked(
// CHECK-SAME: argNames = ["public"]
// CHECK-NOT: hwsec.secret_args
handshake.func @unmarked(%unused: memref<4xi32>, %public: !handshake.channel<i32>)
    -> !handshake.channel<i32> {
  end %public : <i32>
}

//--- malformed.mlir

// Remapping must preserve an invalid entry's type for the checker to reject it.
// expected-error @below {{'hwsec.secret_args' must contain i64 indices}}
handshake.func @malformed(%unused: memref<4xi32>, %public: !handshake.channel<i32>)
    -> !handshake.channel<i32> attributes {hwsec.secret_args = [1 : i32]} {
  end %public : <i32>
}
