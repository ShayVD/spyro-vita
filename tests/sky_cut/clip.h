/* The clipper's own arithmetic (src/game/sky_clip_hand.c CutSide), for the tests
 * of #381: where the side from-to is cut by the line through e0 and e1, as the
 * pixel, and *t, the fraction / 4096. The fraction is in steps of 1/128 counted
 * from the end it starts at, so the other end gives another one, and at times
 * another pixel. test_sky_cut_env.c compares it with the clipper itself; sky_cut.c's
 * mutant 19 cuts from the wrong end with it. */
#ifndef SKY_CUT_TEST_CLIP_H
#define SKY_CUT_TEST_CLIP_H
#include <stdint.h>

uint32_t sky_cut_test_clip(uint32_t from, uint32_t to, uint32_t e0, uint32_t e1, int *t);
uint32_t sky_cut_test_clip(uint32_t from, uint32_t to, uint32_t e0, uint32_t e1, int *t) {
  const int x = (short)from, y = (short)(from >> 16), dx = (short)to - x, dy = (short)(to >> 16) - y;
  const int ex = (short)e0, ey = (short)(e0 >> 16), A = ey - (short)(e1 >> 16), B = (short)e1 - ex;
  *t = -((((A * (x - ex) + B * (y - ey)) * 128) + 0x40) / (A * dx + B * dy)) * 32 + 16;
  return ((uint32_t)(x + (dx * *t >> 12)) & 0xFFFF) | (uint32_t)(y + (dy * *t >> 12)) << 16;
}
/* whether a pixel is inside that line (OutsideEdge's sign) */
static inline int sky_cut_test_inner(uint32_t key, uint32_t e0, uint32_t e1) {
  const int ex = (short)e0, ey = (short)(e0 >> 16);
  return ((short)e1 - ex) * ((short)(key >> 16) - ey) - ((short)(e1 >> 16) - ey) * ((short)key - ex) > 0;
}
#endif
