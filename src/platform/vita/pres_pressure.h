#ifndef SPYRO_PRES_PRESSURE_H
#define SPYRO_PRES_PRESSURE_H

/* #198 trial. A presenter waiting for a free buffer for four successive
 * jobs can leave the game waiting for the presenter while the renderer
 * spends most of its time swapping. Ask for one normal pool hold, then
 * give the queue 60 jobs to settle before making another request. */
typedef struct {
  unsigned streak, cooldown;
} PresPressure;

static inline int pres_pressure_step(PresPressure *p, unsigned wait_us) {
  if (p->cooldown) {
    p->cooldown--;
    return 0;
  }
  if (wait_us < 4000) {
    p->streak = 0;
    return 0;
  }
  if (++p->streak < 4)
    return 0;
  p->streak = 0;
  p->cooldown = 60;
  return 1;
}
#endif
