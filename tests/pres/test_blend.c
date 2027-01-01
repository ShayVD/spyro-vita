/* The in-between frame's rules of src/game/pres/pres_blend.h (issue #353),
 * each alone, at the in-between frame's 1/2 and the by-time weights (D148):
 *  - the camera's angles after an update that drew nothing: the values of
 *    five traced switches (two portal entries, an arrival, two ways home) come
 *    out a tick's turn from the ones the next update sets, and right ones
 *    aren't touched;
 *  - a line particle: moved by the game's own rules for a whole life its
 *    length in between is between the two ticks'; a slot taken by another
 *    spark isn't blended;
 *  - the credits' letters: flight, landing and fall in between, the dash's
 *    record taken for another letter not blended;
 *  - the bull's reversal: turn and pose from one tick; other turns blended.
 * BLEND_MUTANT=1..6 puts one rule back as it was; each must fail. */
#include <stdio.h>
#include <string.h>

#include "pres/pres_blend.h"

#ifndef BLEND_MUTANT
#define BLEND_MUTANT 0
#endif

static int s_bad, s_n;
static void want(int ok, const char *what, int a, int b) {
  s_n++;
  if (!ok && s_bad++ < 12)
    printf("%s: %d, %d\n", what, a, b);
}
static int between(int v, int a, int b) { return a < b ? v >= a && v <= b : v >= b && v <= a; }

static unsigned s_seed = 1;
static int rnd(void) { return (int)((s_seed = s_seed * 0x41C64E6Du + 0x3039u) >> 16 & 0x7FFF); }

/* ---- the camera: rot as left, sphere azimuth and elevation, its offset's
 * radius, the angles the next update set (runs of #353) ---- */
static void camera(void) {
  static const struct {
    const char *what;
    short rot[3];
    int az, el;
    short next[3];
  } t[] = {
      {"portal entry", {0, 138, 247}, 0x800 + 1449, 138, {0, 137, 2638}},
      {"portal entry, 60 Hz", {0, 268, 193}, 0x800 - 737, 268, {0, 266, 729}},
      {"arrival", {0, 0, 0}, 0x800 - 5, -145, {0, -145, 54}},
      {"home by EXIT LEVEL", {0, 224, -2041}, 0x800 - 551, 224, {0, 224, 548}},
      {"home by the vortex", {0, 224, -2047}, 0x800 + 1119, 224, {0, 224, -1120}},
  };
  static const int off[3] = {0, 0, 0};
  size_t i;
  int k;
  for (i = 0; i < sizeof t / sizeof t[0]; i++) {
    short r[3], keep[3];
    memcpy(r, t[i].rot, sizeof r);
#if BLEND_MUTANT != 1
    want(pres_sphere_angles(r, t[i].az, t[i].el, off) == 1, t[i].what, 0, 0);
#endif
    for (k = 0; k < 3; k++) /* a tick's turn away, not a jump */
      want(pres_angle_off12(r[k], t[i].next[k]) < 64, t[i].what, r[k], t[i].next[k]);
    /* right already, or a rounding off: left alone */
    memcpy(keep, r, sizeof r);
    r[2] = (short)(r[2] + 2), keep[2] = r[2];
    want(!pres_sphere_angles(r, t[i].az, t[i].el, off) && !memcmp(r, keep, sizeof r), "right angles touched", r[2], keep[2]);
  }
}

/* The old list ends before a stale point with a plausible timer. */
static int age_matches(int cls, int prev, int cur) {
#if BLEND_MUTANT == 6
  return cur >= prev && cur - prev <= 16;
#else
  return pres_particle_age(cls, prev, cur);
#endif
}
static void particle_slots(void) {
  const unsigned char prev[] = {0xFE, 2, 0xFF, 0};
  const unsigned char cur[] = {0, 2, 0, 0};
  int i;
  for (i = 0; i < 4; i++)
    if (BLEND_MUTANT == 5 ? cur[i] == 0xFF : pres_particle_end(prev[i], cur[i]))
      break;
  want(i == 2, "previous end after a hole", i, 2);
  want(pres_particle_end(0, 0xFF), "current end", 0, 0xFF);
  want(!pres_particle_end(2, 0xFE), "current hole", 2, 0xFE);
  want(!age_matches(1, 0, 0), "replacement puff", 0, 0);
  want(pres_particle_age(1, 0, 1), "aging puff", 0, 1);
  want(pres_particle_age(66, 0, 0), "unchanged point timer", 0, 0);
  want(pres_particle_age(66, 4, 20) && !pres_particle_age(66, 4, 21), "timer limit", 4, 20);
  want(!pres_particle_age(66, 7, 6), "timer reset", 7, 6);
}

/* ---- line particles ---- */
static int len2(const short *a) {
  int k, s = 0;
  for (k = 0; k < 3; k++)
    s += (a[3 + k] - a[k]) * (a[3 + k] - a[k]);
  return s;
}
/* one update: half its length (65, 70, 77, 79) or all of it (71, 80), or away
 * from its end (72), with their randomness */
static void line_step(int kind, short *a) {
  int d[3], k;
  for (k = 0; k < 3; k++) {
    d[k] = a[3 + k] - a[k];
    if (kind == 0) {
      d[k] >>= 1;
      a[k] = (short)(a[k] + d[k]);
      d[k] += (rnd() & 2) - 1;
      a[3 + k] = (short)(a[3 + k] + d[k]);
    } else if (kind == 1) {
      d[k] += (rnd() & 2) - 1;
      a[3 + k] = (short)(a[3 + k] + d[k]);
      a[k] = (short)(a[3 + k] - d[k]);
    } else {
      d[k] = (-d[k] >> 1) + (rnd() & 4) - 2;
      a[k] = (short)(a[k] + d[k]);
      a[3 + k] = (short)(a[k] - d[k] * 2);
    }
  }
}
static void blend_line(short *c, const short *p, int dt, int wn, int wd) {
#if BLEND_MUTANT == 2 /* the start alone, whatever the slot holds */
  int k;
  (void)dt;
  for (k = 0; k < 3; k++)
    c[k] = (short)(c[k] - pres_back(c[k] - p[k], wn, wd));
#else
  if (pres_line_same(c, p, dt))
    pres_blend_line(c, p, wn, wd);
#endif
}
static void lines(int wn, int wd) {
  int kind, i, t, k;
  for (kind = 0; kind < 3; kind++)
    for (i = 0; i < 50; i++) {
      short a[6], p[6], c[6], other[6];
      for (k = 0; k < 3; k++) {
        a[k] = (short)(8000 + rnd() % 3000);
        a[3 + k] = (short)(a[k] + rnd() % 65 - 32);
      }
      for (t = 0; t < 32; t++) {
        memcpy(p, a, sizeof p);
        line_step(kind, a);
        want(pres_line_same(a, p, 1), "the same spark not blended", kind, t);
        memcpy(c, a, sizeof c);
        blend_line(c, p, 1, wn, wd);
        for (k = 0; k < 6; k++)
          want(between(c[k], p[k], a[k]), "end", c[k], p[k]);
        /* never longer than the longer of the two ticks' (and a rounding) */
        {
          const int m = len2(p) > len2(a) ? len2(p) : len2(a);
          want(len2(c) <= m + 6 * (m / 32 + 8), "length", len2(c), m);
        }
        /* another spark in the slot, its timer a little on */
        for (k = 0; k < 6; k++)
          other[k] = (short)(a[k] + 400 + (k % 3) * 100);
        for (k = 0; k <= 16; k += 4) {
          memcpy(c, other, sizeof c);
          blend_line(c, p, k, wn, wd);
          want(!memcmp(c, other, sizeof c), "another spark blended", len2(c), len2(other));
        }
      }
    }
}

/* ---- the credits' letters, as credits_hand.c moves them ---- */
static void letters(int wn, int wd) {
  CreditsLetter l, p, c;
  int i, t, k;
  for (i = 0; i < 40; i++) {
    memset(&l, 0, sizeof l);
    l.m_State = LETTER_IN, l.m_Timer = 30, l.m_Line = 3, l.m_Model = 0x115;
    for (k = 0; k < 3; k++) {
      l.m_Vel[k] = (short)(k == 1 ? 0 : rnd() % 801 - 400);
      l.m_Pos[k] = (short)(256 - l.m_Vel[k] * 30);
      l.m_Spin[k] = (unsigned char)(rnd() % 37 - 18);
    }
    for (t = 0; t < 70; t++) {
      memcpy(&p, &l, sizeof p);
      for (k = 0; k < 3; k++) {
        l.m_Pos[k] = (short)(l.m_Pos[k] + l.m_Vel[k]);
        l.m_Angle[k] = (unsigned char)(l.m_Angle[k] + l.m_Spin[k]);
      }
      if (t == 29)
        l.m_State = LETTER_PLACED, memset(l.m_Vel, 0, sizeof l.m_Vel), memset(l.m_Spin, 0, sizeof l.m_Spin);
      if (t == 39)
        l.m_State = LETTER_OUT, l.m_Vel[0] = 8, l.m_Vel[1] = -9, l.m_Vel[2] = 30, l.m_Spin[0] = 250;
      if (t == 69)
        l.m_State = LETTER_GONE;
      memcpy(&c, &l, sizeof c);
#if BLEND_MUTANT != 3
      pres_blend_letter(&c, &p, wn, wd);
#endif
      for (k = 0; k < 3; k++) {
        const int d = pres_step8(p.m_Angle[k], l.m_Angle[k]), dc = pres_step8(p.m_Angle[k], c.m_Angle[k]);
        const int e = l.m_Pos[k] - p.m_Pos[k];
        want(wd * pres_abs(l.m_Pos[k] - c.m_Pos[k] - e * wn / wd) == 0, "letter's place", c.m_Pos[k], l.m_Pos[k]);
        want(between(dc, 0, d) && pres_abs(d - dc - d * wn / wd) == 0, "letter's angle", dc, d);
      }
      want(c.m_State == l.m_State && c.m_Model == l.m_Model && c.m_Timer == l.m_Timer, "letter's rest", c.m_State, l.m_State);
    }
    /* its record freed, and taken by a new letter far off */
    p = l, p.m_State = LETTER_FREE;
    l.m_State = LETTER_IN, l.m_Line = 4, l.m_Pos[0] = -900;
    c = l;
    pres_blend_letter(&c, &p, wn, wd);
    want(!memcmp(&c, &l, sizeof c), "a new letter blended", c.m_Pos[0], l.m_Pos[0]);
    p = l, c = l, c.m_State = LETTER_FREE; /* and one just freed */
    l = c;
    p.m_Pos[0] = 100;
    pres_blend_letter(&c, &p, wn, wd);
    want(!memcmp(&c, &l, sizeof c), "a freed letter blended", c.m_Pos[0], l.m_Pos[0]);
  }
}

/* ---- the turn and the pose: the angle the picture shows ---- */
static int facing(int turn, int mirrored) { return (turn + (mirrored ? 0x80 : 0)) & 0xFF; }
static void reversal(int wn, int wd) {
  static const unsigned char a[3] = {0, 0, 64}, b[3] = {0, 0, 192}, small[3] = {0, 0, 64 + 0x3F}, wrap[3] = {0, 224, 64};
  int turn = b[2];
#if BLEND_MUTANT == 4
  const int hold = 0;
#else
  const int hold = pres_reversal(a, b, 1); /* traced: moby 2, class 23, vblank 7452 */
#endif
  if (!hold)
    turn = (unsigned char)(b[2] - pres_back(pres_step8(a[2], b[2]), wn, wd));
  want(facing(turn, 1) == facing(a[2], 0), "the bull's facing", facing(turn, 1), facing(a[2], 0));
  want(!pres_reversal(a, b, 0), "a turn on one track held", 0, 0);
  want(!pres_reversal(a, small, 1) && !pres_reversal(a, wrap, 1), "a small turn held", 0, 0);
}

int main(void) {
  int wd, wn;
  camera();
  particle_slots();
  for (wd = 2; wd <= 24; wd++)
    for (wn = 1; wn < wd; wn++) {
      if (wd > 6 && wn % 5 != 1)
        continue;
      lines(wn, wd);
      letters(wn, wd);
      reversal(wn, wd);
    }
  printf("blend: %d checks, %d bad\n", s_n, s_bad);
  return s_bad != 0;
}
