#include "dynamatic/Integration.h"
#include "dynamatic/Security.h"

unsigned product_fixed(unsigned key HWSEC_SECRET, unsigned value,
                       unsigned factor) {
  unsigned product = value * factor;
  unsigned delta = product - value;
  return value + (1u + (key & 1u)) * delta - delta;
}

int main(void) {
  unsigned key = 0;
  unsigned value = 0;
  unsigned factor = 3;
  CALL_KERNEL(product_fixed, key, value, factor);
  return 0;
}
