#include "dynamatic/Integration.h"
#include "dynamatic/Security.h"

unsigned product_select(unsigned key HWSEC_SECRET, unsigned value,
                        unsigned factor) {
  return (key & 1u) ? value * factor : value;
}

int main(void) {
  unsigned key = 0;
  unsigned value = 0;
  unsigned factor = 3;
  CALL_KERNEL(product_select, key, value, factor);
  return 0;
}
