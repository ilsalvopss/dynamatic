#include "dynamatic/Integration.h"
#include "dynamatic/Security.h"

unsigned loop_fixed(unsigned key HWSEC_SECRET, unsigned value,
                    unsigned rounds) {
  unsigned state = value;
  for (unsigned i = 0; i < rounds; ++i)
    state += state ^ (state >> 3);
  unsigned delta = state - value;
  return value + (1u + (key & 1u)) * delta - delta;
}

int main(void) {
  unsigned key = 0;
  unsigned value = 0;
  unsigned rounds = 7;
  CALL_KERNEL(loop_fixed, key, value, rounds);
  return 0;
}
