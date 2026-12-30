#include "dynamatic/Integration.h"
#include "dynamatic/Security.h"

// https://xlinux.nist.gov/dads/HTML/binaryGCD.html
// The following hold:
// a, b both even => gcd(a, b) = 2 * gcd(a/2, b/2)
// a even, b odd => gcd(a, b) = gcd(a/2, b)
// a odd, b even => gcd(a, b) = gcd(a, b/2)
// a, b both odd, a >= b => gcd(a, b) = gcd(a - b, b)

// Single-word adaptation of BoringSSL's bn_gcd_consttime
// https://boringssl.googlesource.com/boringssl.git/+/1044553d6d43632d0272e60b21166bb41e49bfa2/crypto/fipsmodule/bn/gcd.c
unsigned gcd_fixed(unsigned a HWSEC_SECRET, unsigned b) {
    unsigned shift = 0;
    // Run exactly 64 iterations, assuming 32-bit unsigned integers.
    // The combined bit length of a and b is at most 64 bits.
    for (unsigned i = 0; i < 64; ++i) {
        unsigned both_odd = a & b & 1u;

        // Unsigned subtraction wraps modulo 2^32:
        // 0u - 0u = 0x00000000
        // 0u - 1u = 0xFFFFFFFF
        //
        // subtract_b is all ones if both operands are odd
        // and a >= b. Otherwise, it is all zeros.
        unsigned subtract_b = 0u - (both_odd & (a >= b));

        // subtract_a is all ones if both operands are odd
        // and a < b. Otherwise, it is all zeros.
        unsigned subtract_a = 0u - (both_odd & (a < b));

        // Conditionally subtract the smaller operand
        // from the larger operand without an explicit branch.
        // x & 0xFFFFFFFF = x
        // x & 0x00000000 = 0
        unsigned next_a = a - (b & subtract_b);
        unsigned next_b = b - (a & subtract_a);

        // If both operands were odd, subtracting one from
        // the other produces an even number.
        // Therefore, at least one of next_a and next_b
        // is now even.
        unsigned even_a = 1u ^ (next_a & 1u);
        unsigned even_b = 1u ^ (next_b & 1u);

        // If both operands are even
        // gcd(2x, 2y) = 2 * gcd(x, y)

        // even_a & even_b equals 1 only when both are even.
        // Otherwise, shift remains unchanged.
        shift += even_a & even_b;

        // Conditionally divide each operand by two.
        //
        // If the operand is even, shift right by 1.
        // If the operand is odd, shift right by 0.
        //
        // Halving an even operand when the other is odd
        // preserves the GCD.
        //
        // Equivalent to:
        // a = even_a ? next_a / 2 : next_a;
        // b = even_b ? next_b / 2 : next_b;
        a = next_a >> even_a;
        b = next_b >> even_b;

        // Once one operand is zero and the other is odd,
        // subsequent iterations leave both operands and
        // shift unchanged.
    }

    // At this point, at least one operand is zero.
    // a | 0 = a
    // 0 | b = b
    //
    // Restore the common factors of two by multiplying
    // the surviving operand by 2^shift.
    //
    // Special case: gcd(0, 0)
    // Both operands remain zero throughout the loop,
    // causing shift to reach 64.
    // A shift count >= 32 is undefined behaviour for a
    // 32-bit unsigned integer.
    //
    // Masking with 31u (0b11111) guarantees that the shift
    // count is in the range [0, 31].
    //
    // For nonzero input pairs, shift is already <= 31,
    // so the mask does not affect the mathematical result.
    return (a | b) << (shift & 31u);
}

int main(void) {
  unsigned a = 10;
  unsigned b = 7;
  CALL_KERNEL(gcd_fixed, a, b);
  return 0;
}
