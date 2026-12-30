#include "../../src/platform/vita/draw_limit.h"
#include <stdio.h>

int main(void) {
  /* All triangle-aligned lengths up to the vertex buffer capacity. Check
   * the boundary independently of the constant used by the renderer. */
  for (int n = 0; n <= 65535; n += 3) {
    int first = 65535 - n, left = n, calls = 0;
    while (left) {
      int count = vita_draw_count(left);
      if (count <= 0 || count % 3 || count > left || count > 49152) {
        printf("unsafe draw of %d vertices at %d\n", count, first);
        return 1;
      }
      left -= count;
      first += count;
      calls++;
    }
    if (first != 65535 || calls != (n + 49151) / 49152)
      return 1;
  }
  return 0;
}
