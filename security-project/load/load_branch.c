#include "dynamatic/Integration.h"
#include "dynamatic/Security.h"

// the key controls a read at a public address
unsigned load_branch(unsigned key HWSEC_SECRET, unsigned table[8],
                     unsigned write_index, unsigned read_index, unsigned value) {
  table[write_index & 7u] = value;
  if (key & 1u)
    return value * table[read_index & 7u];
  return value;
}

int main(void) {
  unsigned key = 0;
  unsigned table[8] = {0, 1, 2, 3, 4, 5, 6, 7};
  unsigned write_index = 2;
  unsigned read_index = 1;
  unsigned value = 5;
  CALL_KERNEL(load_branch, key, table, write_index, read_index, value);
  return 0;
}
