#include "dynamatic/Integration.h"
#include "dynamatic/Security.h"

unsigned load_fixed(unsigned key HWSEC_SECRET, unsigned table[8],
                    unsigned write_index, unsigned read_index, unsigned value) {
  table[write_index & 7u] = value;
  unsigned product = value * table[read_index & 7u];
  unsigned delta = product - value;
  return value + (1u + (key & 1u)) * delta - delta;
}

int main(void) {
  unsigned key = 0;
  unsigned table[8] = {0, 1, 2, 3, 4, 5, 6, 7};
  unsigned write_index = 2;
  unsigned read_index = 1;
  unsigned value = 5;
  CALL_KERNEL(load_fixed, key, table, write_index, read_index, value);
  return 0;
}
