#include "defs.h"
#include <machine/fpu.h>

static struct savefpu fpu_clean;
static int fpu_clean_ready;

void fpureset(struct savefpu *area) {
  fpuclear();
  fpusave(area);
}

void fpuclean(struct savefpu *area) {
  if (!fpu_clean_ready) {
    fpuclear();
    fpusave(&fpu_clean);
    fpu_clean_ready = 1;
  }
  *area = fpu_clean;
}
