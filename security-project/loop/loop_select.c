#include "dynamatic/Integration.h"
#include "dynamatic/Security.h"

unsigned loop_select(unsigned key HWSEC_SECRET, unsigned value,
                     unsigned rounds) {
  unsigned state = value;
  for (unsigned i = 0; i < rounds; ++i)
    state += state ^ (state >> 3);
  return (key & 1u) ? state : value;
}

int main(void) {
  unsigned key = 0;
  unsigned value = 0;
  unsigned rounds = 7;
  CALL_KERNEL(loop_select, key, value, rounds);
  return 0;
}
