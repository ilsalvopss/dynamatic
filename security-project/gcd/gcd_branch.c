#include "dynamatic/Integration.h"
#include "dynamatic/Security.h"

// Binary GCD, adapted from integration-test/gcd/gcd.c
unsigned gcd_branch(unsigned a HWSEC_SECRET, unsigned b) {
  if (a == 0)
    return b;
  if (b == 0)
    return a;

  // Find the greatest power of 2 that divides both a and b
  unsigned k = 0;
  while (((a | b) & 1u) == 0) {
    a >>= 1;
    b >>= 1;
    ++k;
  }

  // a := __builtin_ctz(a)
  while ((a & 1u) == 0)
    a >>= 1;
  // b := __builtin_ctz(b)
  while ((b & 1u) == 0)
    b >>= 1;

  while (a != 0) {
    unsigned diff = a < b ? b - a : a - b;
    // b := min(a, b);
    if (a < b)
      b = a;

    a = diff;
    while (a != 0 && (a & 1u) == 0)
      a >>= 1;
  }

  return b << k;
}

int main(void) {
  unsigned a = 10;
  unsigned b = 7;
  CALL_KERNEL(gcd_branch, a, b);
  return 0;
}
