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

#include "credits_letter.h"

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

/* Particle slots (#365). A hole (0xFE) can have live slots after it.
 * Beyond either end marker the bytes can belong to a much older list. */
static inline int pres_particle_end(int prev_type, int cur_type) {
  return prev_type == 0xFF || cur_type == 0xFF;
}

/* A class 1 puff starts at zero and ages on each update. A culled puff's
 * replacement can also be zero ticks old in the very next snapshot. */
static inline int pres_particle_age(int cls, int prev, int cur) {
  return !(cls == 1 && cur == 0) && cur >= prev && cur - prev <= 16;
}

/* ---- line particles: a streak between two positions ----
 *
 * Types 1 and 4 are drawn from m_Position to m_Line.m_End
 * (particles_hand.c), so both ends move or neither does. c, p: a slot's
 * start and end now and a tick ago (6 shorts); dt: how far its timer moved.
 *
 * And a slot can hold another spark a tick later: a dying one's is taken at
 * once, and most of these start at a random timer, so the timer doesn't
 * tell. The line does: every one of them moves along itself, by half its
 * length or the whole of it, and up to 2 at random (particle_update.c
 * classes 65, 70-72, 77, 79, 80), once a tick. A start further from the last
 * one than that is another spark's, with nothing between the two. */
static inline int pres_is_line(int type) { return type == 1 || type == 4; }
static inline int pres_line_same(const short *c, const short *p, int dt) {
  int k;
  if (dt < 0 || dt > 1)
    return 0;
  for (k = 0; k < 3; k++)
    if (pres_abs(c[k] - p[k]) > dt * (pres_abs(p[3 + k] - p[k]) + 2))
      return 0;
  return 1;
}
static inline void pres_blend_line(short *c, const short *p, int wn, int wd) {
  int k;
  for (k = 0; k < 6; k++)
    c[k] = (short)(c[k] - pres_back(c[k] - p[k], wn, wd));
}

/* ---- the credits' letters ----
 *
 * A record is one letter from the tick it is taken (LETTER_FREE to
 * LETTER_IN, SpellLine) until it is free again; its state only goes up in
 * between. The first tick has no last place: the record holds the letter
 * before. */
static inline int pres_letter_same(const CreditsLetter *c, const CreditsLetter *p) {
  return p->m_State != LETTER_FREE && c->m_State >= p->m_State && c->m_Line == p->m_Line && c->m_Model == p->m_Model;
}
static inline void pres_blend_letter(CreditsLetter *c, const CreditsLetter *p, int wn, int wd) {
  int k;
  if (!pres_letter_same(c, p))
    return;
  for (k = 0; k < 3; k++) {
    c->m_Pos[k] = (short)(c->m_Pos[k] - pres_back(c->m_Pos[k] - p->m_Pos[k], wn, wd));
    c->m_Angle[k] = (unsigned char)(c->m_Angle[k] - pres_back(pres_step8(p->m_Angle[k], c->m_Angle[k]), wn, wd));
  }
}

/* ---- a turn made with a new pose ----
 *
 * Town Square's bull turns half round in the tick its next animation starts,
 * whose first pose is mirrored to match: the two cancel, and the picture
 * doesn't turn. Between the ticks there is no pose, so this tick's is shown
 * (mid_track), and then the turn has to be this tick's too. new_pose: the
 * pose isn't on the last tick's track, or is another animation's. Less than
 * a quarter turn is a moby turning while it starts to do something else, and
 * is blended as ever. */
#define PRES_REVERSAL 0x40
static inline int pres_reversal(const unsigned char *prev, const unsigned char *cur, int new_pose) {
  int k;
  for (k = 0; new_pose && k < 3; k++)
    if (pres_abs(pres_step8(prev[k], cur[k])) >= PRES_REVERSAL)
      return 1;
  return 0;
}

#endif
