#include "../../src/platform/vita/readback.h"
#include <stdio.h>

int main(void) {
  uint8_t rgba[] = {7, 7, 7, 255};
  if (vita_readback_pixel(rgba) != 0)
    return 1;
  for (int c = 0; c < 3; c++) {
    for (int v = 0; v < 256; v++) {
      rgba[c] = (uint8_t)v;
      if (vita_readback_pixel(rgba) != (v / 8) << (5 * c)) {
        fprintf(stderr, "wrong VRAM value for channel %d at %d\n", c, v);
        return 1;
      }
    }
    rgba[c] = 7;
  }
  return 0;
}
