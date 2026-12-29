#include "dynamatic/Integration.h"
#include "dynamatic/Security.h"

unsigned address_fixed(unsigned key HWSEC_SECRET, const unsigned table[8]) {
  unsigned index = key & 7u;
  unsigned result = 0;
  for (unsigned i = 0; i < 8; ++i) {
    unsigned word = table[i];
    unsigned match = i == index;
    result += (word << match) - word;
  }
  return result;
}

int main(void) {
  unsigned key = 1;
  unsigned table[8] = {3, 11, 4, 8, 2, 11, 6, 9};
  CALL_KERNEL(address_fixed, key, table);
  return 0;
}
