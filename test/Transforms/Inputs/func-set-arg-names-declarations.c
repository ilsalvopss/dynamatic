#include "dynamatic/Security.h"

// Secret annotation directly on the definition: input 0 is secret.
int direct(int key HWSEC_SECRET, int data) { return key + data; }

// Secret annotation added after the definition: input 1 is secret.
int later(int key, int data) { return key + data; }
int later(int declaration_key, int declaration_data HWSEC_SECRET);

// Combine indices from different declarations, in order and without duplicates.
int combined(int key, int data, int mask HWSEC_SECRET) {
  return key + data + mask;
}
int combined(int declaration_key HWSEC_SECRET, int declaration_data,
             int declaration_mask);
int combined(int repeated_key HWSEC_SECRET, int repeated_data, int repeated_mask);
