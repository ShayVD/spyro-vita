/* The letterbox bars' in-between height (src/game/present_border.h, #335).
 *  - every height, both switches, 1-4 vblanks a tick and the by-time weights
 *    (D148): the presenter's draw gives a height between the two ticks', less
 *    than a line from the exact one;
 *  - a whole opening and closing, tick by tick with the in-between frame: the
 *    first step, the last one (cut short at 22 and 0), the bars held open and
 *    away, and the switch turned round half way;
 *  - a frame without a blend starts from the game's height, untouched.
 * BORDER_MUTANT: the presenter's old way (its step from the last tick's
 * height); must fail. */
#include <stdio.h>

#include "present_border.h"

static int s_bad;

/* the height the presenter's frame shows */
static int shown(int h, int blend, int timed, int prev, int on, int dt, int wn, int wd) {
#ifdef BORDER_MUTANT
  (void)blend, (void)timed, (void)prev, (void)wn, (void)wd;
  return present_border_step(h, on, dt);
#else
  return present_border_step(present_border_from(h, blend, timed, prev, on, dt, wn, wd), on, dt);
#endif
}

static void want(const char *what, int i, int got, int exp) {
  if (got != exp && s_bad++ < 20)
    printf("%s, step %d: drew %d, not %d\n", what, i, got, exp);
}

/* From height h, the frames shown: in-between, real, in-between, real, ... */
static void run(const char *what, int h, int on, int dt, const int *exp, int n) {
  int i;
  for (i = 0; i < n; i += 2) {
    want(what, i, shown(h, 1, 0, h, on, dt, 1, 2), exp[i]);
    h = present_border_step(h, on, dt);
    want(what, i + 1, h, exp[i + 1]);
  }
}
#define RUN(what, h, on, dt, ...)                                              \
  do {                                                                         \
    static const int e[] = {__VA_ARGS__};                                      \
    run(what, h, on, dt, e, (int)(sizeof e / sizeof e[0]));                    \
  } while (0)

int main(void) {
  int prev, on, dt, wd, wn, moved = 0, n = 0;
  for (on = 0; on < 2; on++)
    for (dt = 1; dt <= 4; dt++)
      for (prev = 0; prev <= 22; prev++)
        for (wd = 2; wd <= 24; wd++)
          for (wn = 0; wn <= wd; wn++) {
            const int next = present_border_step(prev, on, dt);
            const int lo = prev < next ? prev : next, hi = prev < next ? next : prev;
            /* by time a tick's later frames find the height stepped already */
            const int h = shown(wn & 1 ? next : prev, wn != 0, 1, prev, on, dt, wn, wd);
            const int off = wd * h - (next * (wd - wn) + prev * wn); /* wd (h - exact) */
            n++;
            if (h < lo || h > hi || off <= -wd || off >= wd || (wn == 0 && h != next)) {
              if (s_bad++ < 10)
                printf("on %d dt %d prev %d next %d at %d/%d: drew %d\n", on, dt, prev, next, wn, wd, h);
            } else if (h != next && h != prev) {
              moved++;
            }
          }
  /* 30 Hz: the first step, the last one and the bars held */
  RUN("opening", 0, 1, 2, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 17, 18, 19, 20, 21, 22, 22, 22, 22, 22);
  RUN("closing", 22, 0, 2, 21, 20, 19, 18, 17, 16, 15, 14, 13, 12, 11, 10, 9, 8, 7, 6, 5, 4, 3, 2, 1, 0, 0, 0, 0, 0);
  /* a last step cut short (from an odd height, or 4 vblanks a tick) */
  RUN("opening from 21", 21, 1, 2, 22, 22, 22, 22);
  RUN("closing from 1", 1, 0, 2, 0, 0, 0, 0);
  RUN("opening, 4 a tick", 16, 1, 4, 18, 20, 21, 22, 22, 22);
  RUN("closing, 4 a tick", 6, 0, 4, 4, 2, 1, 0, 0, 0);
  /* switched off half way open, and on half way closed */
  RUN("turned round, off", 12, 0, 2, 11, 10, 9, 8);
  RUN("turned round, on", 12, 1, 2, 13, 14, 15, 16);
  /* no blend: the game's own height, whatever the last tick's was */
  for (on = 0; on < 2; on++)
    for (prev = 0; prev <= 22; prev++)
      want("no blend", prev, present_border_from(prev, 0, 0, 22 - prev, on, 2, 1, 2), prev);
  printf("border: %d cases, %d strictly between, %d bad\n", n, moved, s_bad);
  return s_bad != 0;
}
