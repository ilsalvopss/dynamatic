#include "dynamatic/Security.h"

int annotated(int key HWSEC_SECRET, int data, int mask HWSEC_SECRET) {
  return key + data + mask;
}

int plain(int value) { return value; }

int renamed(int prototype_name);
int renamed(int definition_name) { return definition_name; }

void no_args(void) {}
