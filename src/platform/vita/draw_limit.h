#ifndef SPYRO_VITA_DRAW_LIMIT_H
#define SPYRO_VITA_DRAW_LIMIT_H

/* vitaGL's shared sequential index list holds 49,152 vertices (#390).
 * The limit is per range, independent of the starting vertex. */
enum { VITA_DRAW_LIMIT = 49152 };

static inline int vita_draw_count(int remaining) {
#ifdef SPYRO_TEST_UNBOUNDED_DRAW
  return remaining;
#else
  return remaining > VITA_DRAW_LIMIT ? VITA_DRAW_LIMIT : remaining;
#endif
}
#endif
