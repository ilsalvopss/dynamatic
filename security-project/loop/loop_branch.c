#include "dynamatic/Integration.h"
#include "dynamatic/Security.h"

unsigned loop_branch(unsigned key HWSEC_SECRET, unsigned value,
                     unsigned rounds) {
  if (key & 1u) {
    for (unsigned i = 0; i < rounds; ++i)
      value += value ^ (value >> 3);
  }
  return value;
}

int main(void) {
  unsigned key = 0;
  unsigned value = 0;
  unsigned rounds = 7;
  CALL_KERNEL(loop_branch, key, value, rounds);
  return 0;
}
