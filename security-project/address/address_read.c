#include "dynamatic/Integration.h"
#include "dynamatic/Security.h"

unsigned address_read(unsigned key HWSEC_SECRET, const unsigned table[8]) {
  return table[key & 7u];
}

int main(void) {
  unsigned key = 1;
  unsigned table[8] = {3, 11, 4, 8, 2, 11, 6, 9};
  CALL_KERNEL(address_read, key, table);
  return 0;
}
