/* Which values have a place between two ticks, for the in-between frame
 * (issue #353, after #335's present_border.h). The presenter blends its own
 * copies of the game's state (present.c blend_on, pres_snap.c); these are the
 * rules for the cases a plain blend got wrong. Plain arithmetic on what they
 * are given, so tests/pres/test_blend.c runs them alone.
 *
 * wn / wd: the way back from this tick to the last one, 1/2 for the
 * in-between frame, the frame's own time by time (D148).
 *
 * Two methods are OpenPete's (MIT, D306; no code copied): the reversal in the
 * tick of a new pose (games/common/renderer/moby.c, commit acf96909) and the
 * letters blended by their record, not across its reuse
 * (games/spyro-1/spyro_interp_regions.c, commit a352fbde). */
#ifndef PRES_BLEND_H
#define PRES_BLEND_H

static inline int pres_back(int d, int wn, int wd) { return d * wn / wd; }
static inline int pres_abs(int v) { return v < 0 ? -v : v; }
/* the short way round, for the game's 8-bit angles */
static inline int pres_step8(unsigned char prev, unsigned char cur) {
  return (signed char)(unsigned char)(cur - prev);
}

/* ---- the camera after an update that wasn't drawn ----
 *
 * The update that takes Spyro through a portal, and the one that sets him
 * down on the other side, put him, the camera and the world's directions
 * round at once and end with g_StateSwitch: main.c draws nothing. They leave
 * the camera's position where it belongs (func_80034204, from its sphere,
 * m_Sphere) but not its angles: func_800342F8 takes them from m_Simulation,
 * whose azimuth has Spyro's old angle added by then (moby_update.c class 398,
 * loaders.c), or func_80037714 sets them to 0. The next update puts them
 * right before the first picture. Those unseen angles are no place to blend
 * from: the first in-between frame looked the wrong way.
 * The angles the position goes with are the sphere's, by the camera's own
 * rule (func_800342F8): az, el its coordinates, off its offset. rot: the
 * camera's angles as the update left them, put right if they are off.
 * Returns 1 if they were (rounding, up to 2, isn't). */
static inline int pres_angle_off12(int a, int b) { return pres_abs(((a - b + 0x800) & 0xFFF) - 0x800); }
static inline int pres_sphere_angles(short *rot, int az, int el, const int *off) {
  const int to[3] = {off[0], (el + off[1]) & 0xFFF, (0x800 - az - off[2]) & 0xFFF};
  int k, bad = 0;
  for (k = 0; k < 3; k++)
    bad |= pres_angle_off12(rot[k], to[k]) > 2;
  for (k = 0; bad && k < 3; k++)
    rot[k] = (short)to[k];
  return bad;
}

#endif
