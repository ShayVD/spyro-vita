/* The transition sweep for the headless linux32 host (--sweep, decisions
 * D285, docs/whole-game-host.md "Every transition"). After the --pad script
 * (a new game), it plays every way the game moves between levels,
 * closed-loop on the game's own state:
 *   - every homeworld portal (levels 11-15, 21-25, ..., 61-64): Spyro is
 *     poked down in front of the arch, facing it, then steered through it
 *     with the pad, and the portal surface (special_surfaces.c type 6) does
 *     the rest;
 *   - every exit vortex (moby class 9): Spyro is held just above it, in the
 *     window its code takes him from, and the vortex lifts him and takes
 *     him home;
 *   - EXIT LEVEL from the pause menu, in Stone Hill (ground; its vortex is
 *     played on a second entry), in every flight level (they have no
 *     vortex; the flight results come first) and in a level without a
 *     vortex (Gnasty Gnorc, the boss kind);
 *   - every balloonist ride, forward 10 -> 20 -> ... -> 60 and back
 *     60 -> 50 -> ... -> 10: Spyro is poked in front of the balloonist,
 *     facing him, and the destination menu is driven with the pad.
 * It starts in Artisans once the game plays, with what the LEVELS OPEN and
 * 99 LIVES cheats store. Pokes put Spyro (and the camera) where a walk would
 * take him; from there on everything is the game's code, as in routes A and
 * B. Each step logs "sweep: step K/N ... begins" and "sweep: ok" or
 * "sweep: FAIL ... why"; the last line is "sweep: done, N steps, F failed,
 * S with stray stores". Game state is read and pokes are made between
 * frames, from the host's vblank (the --tour's way). Host only: nothing else
 * calls it, so no other build links it. */
#include "psx_hooks.h"

#include <assert.h> /* PsyCross headers use C11 static_assert */
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#include "balloonist.h"
#include "camera.h"
#include "checkpoint.h"
#include "common.h"
#include "cyclorama.h"
#include "loaders.h"
#include "moby.h"
#include "psx_mem.h"
#include "spyro.h"
#include "variables.h"

int Atan2(int pY, int pX, int output16Bit);
int Sin(int pAngle);
int Cos(int pAngle);
extern int D_80075720;  /* the pause menu's selected item (update.c) */
extern int D_80075940;  /* the respawn spiral's state (update.c) */
extern int D_800757C8;  /* the pause menu's sub-screen: 0 main (update.c) */
/* PS1 kernel RAM: the game's stray stores through small integers land here
 * (PSX_KUSEG, src/compat/port_prefix.h) */
extern unsigned char g_psx_kernel_ram[0x10000];
static unsigned char s_kram[0x10000];
static int s_stray;

/* PS1 pad bits, as the host's pad script uses them */
#define B_START 0x0008
#define B_UP 0x0010
#define B_RIGHT 0x0020
#define B_DOWN 0x0040
#define B_LEFT 0x0080
#define B_CROSS 0x4000

#define GS_PLAY 0
#define GS_TRANS 1
#define GS_PAUSE 2
#define GS_FLIGHT_RESULTS 7
#define GS_BALLOON 12

enum { K_PORTAL, K_VORTEX, K_EXIT_MENU, K_EXIT_ANY, K_BALLOON };
static const char *const k_kind[] = {"portal", "vortex", "exit-level", "exit", "balloon"};

typedef struct {
  int kind;
  int from, to; /* levels */
} Step;

#define STEP_MAX 128
static Step s_steps[STEP_MAX];
static int s_n, s_i = -1, s_failed, s_done, s_on;
static void (*s_log)(const char *fmt, ...);
static void (*s_shot)(const char *name); /* a picture in the shot dir */
static int s_best; /* the portal try's closest approach to the centre */

/* per-step state */
static int s_t;       /* vblanks into the step's phase */
static int s_total;   /* vblanks into the step */
static int s_gs = -1; /* the gamestate last vblank */
static int s_phase;   /* the step's own sub-state */
static int s_settle;  /* vblanks in play in the step's start level */
static int s_try;     /* portal approach attempt */
static int s_px, s_py, s_vx, s_vy; /* steering: last position, velocity */
static int s_left_sign; /* +1: LEFT turns counter-clockwise; 0: not learned */
static int s_turn_err, s_turned;
static int s_jump;
static int s_tx, s_ty; /* steering target */
static int s_vz; /* how far above the vortex Spyro is put */
static int s_sx, s_sy, s_sz; /* where Spyro stood, settled, when the step began */
static int s_minz; /* the portal's foot */
static int s_dead; /* vblanks in GS_Respawn */
static int s_cx, s_cy, s_hop; /* the portal's centre; jumped in this try */
static int s_btn_t;   /* menu presses: vblank of the last press */
static int s_far;     /* balloonist: vblanks spent arming */
static int s_ok_level; /* where the step must end */
static int s_wait;     /* vblanks in the end state */

static void add(int kind, int from, int to) {
  if (s_n < STEP_MAX) {
    s_steps[s_n].kind = kind;
    s_steps[s_n].from = from;
    s_steps[s_n++].to = to;
  }
}

static int is_flight(int level) { return level % 10 == 5; }

void spyro_sweep_init(void (*log)(const char *fmt, ...), void (*shot)(const char *name)) {
  int h, l, last;
  s_log = log;
  s_shot = shot;
  s_on = 1;
  for (h = 10; h <= 60; h += 10) {
    last = h == 60 ? 64 : h + 5;
    for (l = h + 1; l <= last; l++) {
      add(K_PORTAL, h, l);
      if (l == 11) { /* ground: EXIT LEVEL, then in again for the vortex */
        add(K_EXIT_MENU, l, h);
        add(K_PORTAL, h, l);
        add(K_VORTEX, l, h);
      } else if (is_flight(l)) {
        add(K_EXIT_MENU, l, h);
      } else {
        add(K_EXIT_ANY, l, h); /* its vortex, or EXIT LEVEL without one */
      }
    }
    if (h < 60)
      add(K_BALLOON, h, h + 10);
  }
  for (h = 60; h > 10; h -= 10)
    add(K_BALLOON, h, h - 10);
}

int spyro_sweep_active(void) { return s_on && !s_done; }

/* Successful sweeps save only portal retries, after 300 vblanks in phase 2.
 * Warm both display buffers before then, including after a fall sets s_t to
 * 290. For an unexpected step failure sweep_check.py replays in full. */
int spyro_sweep_needs_pixels(void) {
  return !spyro_sweep_active() ||
         (s_i >= 0 && s_steps[s_i].kind == K_PORTAL && s_phase == 2 && s_t >= 290);
}

/* 1 once every step has ended; *code: 0 all went through, 3 a step
 * failed, 4 a stray store */
int spyro_sweep_done(int *code) {
  if (code)
    *code = s_failed ? 3 : s_stray ? 4 : 0;
  return s_done;
}

static const Moby *find_moby(int cls_lo, int cls_hi) {
  const Moby *m = P32_GET(g_LevelMobys);
  int i;
  if (!m)
    return NULL;
  for (i = 0; i < 4096 && m[i].m_State != 0xff; i++)
    if (m[i].m_Class >= cls_lo && m[i].m_Class <= cls_hi)
      return &m[i];
  return NULL;
}

static const Portal *find_portal(int level) {
  int i;
  for (i = 0; i < g_PortalCount && i < 6; i++) {
    const Portal *p = P32_GET(g_Portals[i]);
    if (p && p->m_LevelId == level)
      return p;
  }
  return NULL;
}

/* signed difference of two 8-bit angles */
static int adiff(int a, int b);

/* The unit vector (x4096) of 8-bit angle a, the way Atan2 measures it:
 * which of Cos and Sin is x is checked against Atan2 once. */
static void dir8(int a, int *dx, int *dy) {
  static int s_swap = -1;
  if (s_swap < 0) {
    int e = adiff(Atan2(Cos(32 * 16), Sin(32 * 16), 0), 32);
    s_swap = e > 4 || e < -4;
  }
  *dx = s_swap ? Sin(a * 16) : Cos(a * 16);
  *dy = s_swap ? Cos(a * 16) : Sin(a * 16);
}

/* Spyro to (x, y, z), and the camera with him: behind and above him, as
 * it follows him in play. Left where it was, it can stay behind a wall or
 * in the ground, and mobys far from it (the balloonist) aren't updated. */
static void put_spyro(int x, int y, int z) {
  int dx, dy;
  g_Spyro.m_Position.x = x;
  g_Spyro.m_Position.y = y;
  g_Spyro.m_Position.z = z;
  dir8(g_Spyro.m_bodyRotation.z, &dx, &dy);
  g_Camera.m_Position.x = x - dx * 0x900 / 4096;
  g_Camera.m_Position.y = y - dy * 0x900 / 4096;
  g_Camera.m_Position.z = z + 0x500;
}

/* signed difference of two 8-bit angles */
static int adiff(int a, int b) { return (signed char)(unsigned char)(a - b); }

static int isqrt(long long v) {
  long long r = 0, b = 1LL << 40;
  if (v <= 0)
    return 0;
  while (b > v)
    b >>= 2;
  while (b) {
    if (v >= r + b) {
      v -= r + b;
      r = (r >> 1) + b;
    } else {
      r >>= 1;
    }
    b >>= 2;
  }
  return (int)r;
}

static void step_begin(int vblank) {
  const Step *st = &s_steps[s_i];
  if (g_SpyroLifeCount < 50)
    g_SpyroLifeCount = 99; /* falls in the approaches must not end the game */
  s_t = s_total = s_phase = s_settle = s_try = s_far = s_wait = 0;
  s_jump = s_turned = 0;
  s_btn_t = -100;
  s_ok_level = st->to;
  s_log("sweep: step %d/%d %s %d -> %d begins at vblank %d", s_i + 1, s_n, k_kind[st->kind],
        st->from, st->to, vblank);
}

/* New stores into PS1 kernel RAM since the last step. The flight results
 * store into it on purpose (docs/whole-game-host.md, "What broke" 1: the
 * objective moby's m_ResultMobys[4..7] alias class IDs, as on the PS1), so
 * a flight level's exit may; anything else is a stray store. */
static void kram_check(const Step *st, int vblank) {
  int a, n = 0, len = 0;
  char list[200];
  list[0] = 0;
  for (a = 0; a < 0x10000; a++)
    if (g_psx_kernel_ram[a] != s_kram[a]) {
      if (n < 8)
        len += snprintf(list + len, sizeof list - len, " %04x=%02x", a, g_psx_kernel_ram[a]);
      n++;
      s_kram[a] = g_psx_kernel_ram[a];
    }
  if (!n)
    return;
  if ((st->kind == K_EXIT_MENU || st->kind == K_EXIT_ANY) && is_flight(st->from)) {
    s_log("sweep: kernel RAM: %d bytes stored by the flight results (known):%s", n, list);
  } else {
    s_stray++;
    s_log("sweep: STRAY kernel RAM stores in step %d at vblank %d: %d bytes:%s", s_i + 1, vblank,
          n, list);
  }
}

static void step_end(int vblank, int ok, const char *why) {
  const Step *st = &s_steps[s_i];
  kram_check(st, vblank);
  if (ok)
    s_log("sweep: ok step %d %s %d -> %d at vblank %d (%d vblanks)", s_i + 1, k_kind[st->kind],
          st->from, st->to, vblank, s_t);
  else {
    char name[64];
    s_failed++;
    snprintf(name, sizeof name, "sweep-fail-%02d.png", s_i + 1);
    s_shot(name);
    s_log("sweep: FAIL step %d %s %d -> %d at vblank %d: %s (gamestate %d, level %d)", s_i + 1,
          k_kind[st->kind], st->from, st->to, vblank, why, g_Gamestate, g_LevelId);
  }
  s_i++;
  if (s_i >= s_n) {
    s_done = 1;
    s_log("sweep: done, %d steps, %d failed, %d with stray stores, at vblank %d", s_n, s_failed,
          s_stray, vblank);
  } else {
    step_begin(vblank);
  }
}

/* One press: held 6 vblanks, then 6 released, so each one is a new press
 * for the game at 30, 25 or 60 Hz. */
static int press(int vblank, int buttons) {
  if (vblank - s_btn_t >= 12)
    s_btn_t = vblank;
  return vblank - s_btn_t < 6 ? buttons : 0;
}

/* Steer Spyro to (s_tx, s_ty) with the D-pad, as tools/steer.py does: hold
 * UP, and LEFT or RIGHT while the target is off to one side of where he is
 * going. Which of the two turns which way is learned from the first turns.
 * Decided every 4 vblanks. */
static int steer(int vblank) {
  static int s_btn;
  int x = g_Spyro.m_Position.x, y = g_Spyro.m_Position.y;
  {
    int d = isqrt((long long)(s_cx - x) * (s_cx - x) + (long long)(s_cy - y) * (s_cy - y));
    if (d < s_best)
      s_best = d;
  }
  if (s_t % 4 == 0) {
    int dx = s_tx - x, dy = s_ty - y;
    int vx = x - s_px, vy = y - s_py;
    int moving = (long long)vx * vx + (long long)vy * vy > 64;
    if (s_turned && s_left_sign == 0 && moving && (s_vx || s_vy)) {
      /* did the last LEFT (or RIGHT) turn the velocity ccw? */
      long long cross = (long long)s_vx * vy - (long long)s_vy * vx;
      if (cross != 0)
        s_left_sign = (cross > 0) == (s_turned == B_LEFT) ? 1 : -1;
    }
    s_turned = 0;
    s_btn = B_UP;
    if (moving) {
      int err = adiff(Atan2(dx, dy, 0), Atan2(vx, vy, 0));
      if (err > 8 || err < -8) {
        /* the target counter-clockwise of where he goes (x right, y up) */
        int ccw = (long long)vx * dy - (long long)vy * dx > 0;
        int side;
        if (s_left_sign == 0)
          side = ccw ? B_LEFT : B_RIGHT;
        else
          side = (s_left_sign == 1) == ccw ? B_LEFT : B_RIGHT;
        s_btn |= side;
        s_turned = side;
      }
    }
    if (s_jump) {
      s_btn |= B_CROSS;
      s_jump--;
    } else if (s_t > 8 && !moving && (s_t / 4) % 6 == 0) {
      s_jump = 2; /* stuck on a curb: jump (and glide) over it */
    } else if (!s_hop && (long long)(s_cx - x) * (s_cx - x) + (long long)(s_cy - y) * (s_cy - y) <
                             900LL * 900) {
      s_jump = 2; /* close to the portal: jump in, as route A does */
      s_hop = 1;
    }
    s_vx = vx;
    s_vy = vy;
    s_px = x;
    s_py = y;
  }
  (void)vblank;
  return s_btn;
}

/* The portal's outline: m_Center is its first point (loaders.c puts the sky
 * right after m_Points[m_PointCount - 1]), an upright arch. */
static const Vector3D *portal_pt(const Portal *p, int k) {
  return k == 0 ? &p->m_Center : &p->m_Points[k - 1];
}

/* The portal to L, approached from side (s_try & 1): Spyro out along its
 * facing (square to the arch's widest span), at its foot, facing it, and
 * steered through the middle of the arch. After the longer approaches,
 * try each side close up twice. Placement keeps the previous run's motion:
 * at the 60 -> 63 arch it can carry Spyro away before steering starts on
 * the first close pass (#364). Leave the game's physics and entry test alone. */
static void portal_place(const Portal *p) {
  int nx = 1, ny = 0, len, k, j, minz = p->m_Center.z, d, npt;
  int side = (s_try & 1) ? -1 : 1;
  long long wide = -1, sx = 0, sy = 0;
  npt = p->m_PointCount;
  if (npt > 16)
    npt = 16;
  for (k = 0; k < npt; k++) {
    const Vector3D *a = portal_pt(p, k);
    sx += a->x;
    sy += a->y;
    if (a->z < minz)
      minz = a->z;
    for (j = k + 1; j < npt; j++) {
      const Vector3D *b = portal_pt(p, j);
      long long ex = b->x - a->x, ey = b->y - a->y;
      if (ex * ex + ey * ey > wide) {
        wide = ex * ex + ey * ey;
        nx = (int)-ey;
        ny = (int)ex;
      }
    }
  }
  s_cx = (int)(sx / (npt > 0 ? npt : 1));
  s_cy = (int)(sy / (npt > 0 ? npt : 1));
  len = isqrt((long long)nx * nx + (long long)ny * ny);
  if (len == 0) {
    nx = 1;
    ny = 0;
    len = 1;
  }
  d = s_try < 2 ? 700 : s_try < 4 ? 1200 : s_try < 6 ? 1700 : 300;
  g_Spyro.m_bodyRotation.z = (unsigned char)Atan2(-side * nx, -side * ny, 0);
  put_spyro(s_cx + side * (int)((long long)nx * d / len), s_cy + side * (int)((long long)ny * d / len),
            minz + 0x100);
  s_minz = minz;
  s_best = 1 << 30;
  s_hop = 0;
  s_tx = s_cx - side * (int)((long long)nx * 1200 / len);
  s_ty = s_cy - side * (int)((long long)ny * 1200 / len);
  s_px = g_Spyro.m_Position.x;
  s_py = g_Spyro.m_Position.y;
  s_vx = s_vy = 0;
  if (s_try == 0) {
    char pts[600];
    int n = 0;
    for (k = 0; k < npt && n < 550; k++)
      n += snprintf(pts + n, sizeof pts - n, " (%d,%d,%d)", portal_pt(p, k)->x, portal_pt(p, k)->y,
                    portal_pt(p, k)->z);
    s_log("sweep: portal %d: %d points:%s", p->m_LevelId, npt, pts);
  }
  s_log("sweep: portal %d: try %d, Spyro at (%d,%d,%d), middle (%d,%d)", p->m_LevelId, s_try,
        g_Spyro.m_Position.x, g_Spyro.m_Position.y, g_Spyro.m_Position.z, s_cx, s_cy);
}

/* Wait in the step's end level until it plays (gamestate 0, nothing
 * loading) for n vblanks. Flight results get Cross. 1 when there. */
static int arrived(int vblank, int n, int *btn) {
  if (g_Gamestate == GS_FLIGHT_RESULTS) {
    /* flight.c: item 1 leaves (func_8002C618), item 0 flies again */
    *btn = press(vblank, D_80075720 == 1 ? B_CROSS : B_DOWN);
    s_wait = 0;
    return 0;
  }
  if (g_Gamestate == GS_PLAY && g_LevelId == s_ok_level && g_LoadStage < 0)
    s_wait++;
  else
    s_wait = 0;
  return s_wait >= n;
}

/* The buttons this vblank, or -1 to leave the pad alone. */
int spyro_sweep_vblank(int vblank) {
  const Step *st;
  int btn = 0;
  if (!s_on || s_done)
    return -1;
  if (s_i < 0) {
    /* wait for play in Artisans after the tour */
    if (g_Gamestate != GS_PLAY || g_LoadStage >= 0)
      return -1;
    /* what the LEVELS OPEN cheat stores (cheats.c case 3): every level
     * visited, every homeworld unlocked for the balloonists. Typed here
     * rather than in the inventory, which the PAL disc's lacks (D134). */
    for (int i = 0; i < 32; i++)
      g_VisitedFlags[i] = 1;
    for (int i = 0; i < 6; i++)
      D_800758D0[i] = 2;
    g_SpyroLifeCount = 99; /* the 99 LIVES cheat's store (cheats.c case 4) */
    s_i = 0;
    memcpy(s_kram, g_psx_kernel_ram, sizeof s_kram);
    step_begin(vblank);
  }
  st = &s_steps[s_i];
  s_t++;
  if (g_Gamestate != s_gs) {
    s_log("sweep: gamestate %d -> %d at vblank %d (level %d)", s_gs, g_Gamestate, vblank, g_LevelId);
    s_gs = g_Gamestate;
  }
  if ((g_Gamestate == 4 || g_Gamestate == 5) && s_total % 60 == 0)
    s_log("sweep: respawn: lives %d, D_80075940 %d, Spyro at (%d,%d,%d), start (%d,%d,%d)",
          g_SpyroLifeCount, D_80075940, g_Spyro.m_Position.x, g_Spyro.m_Position.y,
          g_Spyro.m_Position.z, g_Checkpoint.m_StartingPosition.x, g_Checkpoint.m_StartingPosition.y,
          g_Checkpoint.m_StartingPosition.z);
  /* A try that put Spyro outside the world can leave him there: each
   * respawn (update.c func_8002EDF0) kills him again where he is. Put him
   * back where the step began, on the ground. */
  if (g_Gamestate == 4) {
    if (++s_dead == 60 && s_phase > 0) {
      s_log("sweep: still respawning: Spyro back to (%d,%d,%d)", s_sx, s_sy, s_sz);
      put_spyro(s_sx, s_sy, s_sz);
    }
  } else {
    s_dead = 0;
  }
  if (++s_total > 8000) { /* stuck somewhere no phase looks for */
    step_end(vblank, 0, "timed out");
    return 0;
  }

  /* settle in the start level first */
  if (s_phase == 0) {
    if (g_Gamestate == GS_FLIGHT_RESULTS)
      return press(vblank, B_CROSS);
    if (g_LevelId != st->from) {
      /* an earlier step failed: settled in play elsewhere, this one can't
       * run */
      if (g_Gamestate == GS_PLAY && g_LoadStage < 0)
        s_settle++;
      else
        s_settle = 0;
      if (s_t > 3000 || s_settle > 60)
        step_end(vblank, 0, "not in the start level");
      return 0;
    }
    if (g_Gamestate == GS_PLAY && g_LoadStage < 0)
      s_settle++;
    else
      s_settle = 0;
    if (s_settle < (is_flight(st->from) ? 20 : 45))
      return 0;
    s_phase = 1;
    s_t = 0;
    s_sx = g_Spyro.m_Position.x;
    s_sy = g_Spyro.m_Position.y;
    s_sz = g_Spyro.m_Position.z;
  }

  switch (st->kind) {
  case K_PORTAL: {
    const Portal *p = find_portal(st->to);
    if (s_phase == 1) {
      if (!p) {
        step_end(vblank, 0, "no portal to that level");
        return 0;
      }
      portal_place(p);
      s_phase = 2;
      s_t = 0;
      return 0;
    }
    if (s_phase == 2) {
      if (g_Gamestate == GS_TRANS) {
        if (g_NextLevelId != st->to) {
          step_end(vblank, 0, "the portal leads elsewhere");
          return 0;
        }
        s_log("sweep: portal %d taken at vblank %d (try %d)", st->to, vblank, s_try);
        s_phase = 3;
        s_t = 0;
        return 0;
      }
      if (g_Gamestate == GS_PLAY && s_t > 30 && g_Spyro.m_Position.z < s_minz - 0x1800) {
        /* fell off: back to safe ground before the next try */
        s_log("sweep: portal %d: try %d fell to z %d", st->to, s_try, g_Spyro.m_Position.z);
        put_spyro(s_sx, s_sy, s_sz);
        s_t = 290;
      }
      if (g_Gamestate == GS_PLAY && s_t > 300) {
        char name[64];
        snprintf(name, sizeof name, "sweep-%02d-try%d.png", s_i + 1, s_try);
        s_shot(name);
        s_log("sweep: portal %d: try %d over, Spyro at (%d,%d,%d), closest %d", st->to, s_try,
              g_Spyro.m_Position.x, g_Spyro.m_Position.y, g_Spyro.m_Position.z, s_best);
        if (++s_try >= 10) {
          step_end(vblank, 0, "Spyro never went in");
          return 0;
        }
        if (p)
          portal_place(p);
        s_t = 0;
        return 0;
      }
      return g_Gamestate == GS_PLAY && s_t > 30 ? steer(vblank) : 0;
    }
    if (arrived(vblank, 30, &btn))
      step_end(vblank, 1, NULL);
    else if (s_t > 3000)
      step_end(vblank, 0, "never arrived");
    return btn;
  }

  case K_VORTEX:
  case K_EXIT_ANY:
    if (s_phase == 1) {
      const Moby *v = find_moby(9, 9);
      if (!v) {
        if (st->kind == K_VORTEX) {
          step_end(vblank, 0, "no exit vortex");
          return 0;
        }
        s_log("sweep: level %d has no exit vortex: EXIT LEVEL", st->from);
        s_phase = 10; /* the pause menu's way */
        s_t = 0;
        return 0;
      }
      {
        /* moby_update.c case 9 takes Spyro when he is 0x200 to
         * heightLimit - 0xc00 above it (heightLimit m_0x0c, or 0x2000):
         * put him in the middle of that window */
        const Moby9Props *vp = P32_GET(v->m_Props);
        int limit = vp && vp->m_0x0c ? vp->m_0x0c : 0x2000;
        s_vz = (0x200 + limit - 0xc00) / 2;
        if (s_vz < 0x240)
          s_vz = 0x240;
        s_log("sweep: vortex at (%d,%d,%d), height limit 0x%x: Spyro 0x%x above it", v->m_Position.x,
              v->m_Position.y, v->m_Position.z, limit, s_vz);
      }
      s_phase = 2;
      s_t = 0;
    }
    if (s_phase == 2) {
      const Moby *v = find_moby(9, 9);
      if (g_Gamestate == GS_TRANS) {
        s_log("sweep: vortex taken at vblank %d, to %d", vblank, g_NextLevelId);
        if (g_NextLevelId != st->to) {
          step_end(vblank, 0, "the vortex leads elsewhere");
          return 0;
        }
        s_phase = 3;
        s_t = 0;
        return 0;
      }
      /* until the vortex holds him (m_ControlFlags 0x80008000), keep him
       * just above it */
      if (v && g_Spyro.m_ControlFlags != (int)0x80008000 && s_t < 120)
        put_spyro(v->m_Position.x, v->m_Position.y, v->m_Position.z + s_vz);
      if (s_t > 900) {
        if (st->kind == K_VORTEX) {
          step_end(vblank, 0, "the vortex never took Spyro");
          return 0;
        }
        s_log("sweep: the vortex never took Spyro (Spyro at (%d,%d,%d), state %d, vortex state %d): "
              "EXIT LEVEL", g_Spyro.m_Position.x, g_Spyro.m_Position.y, g_Spyro.m_Position.z,
              g_Spyro.m_State, v ? v->m_State : -1);
        s_phase = 10;
        s_t = 0;
      }
      return 0;
    }
    if (s_phase >= 10)
      goto exit_menu;
    if (arrived(vblank, 30, &btn))
      step_end(vblank, 1, NULL);
    else if (s_t > 3000)
      step_end(vblank, 0, "never arrived");
    return btn;

  case K_EXIT_MENU:
    if (s_phase == 1) {
      s_phase = 10;
      s_t = 0;
    }
  exit_menu:
    if (s_phase == 10) { /* Start: the pause menu */
      if (g_Gamestate == GS_PAUSE) {
        s_phase = 11;
        s_t = 0;
        return 0;
      }
      if (s_t > 600) {
        step_end(vblank, 0, "the pause menu never opened");
        return 0;
      }
      return g_Gamestate == GS_PLAY ? press(vblank, B_START) : 0;
    }
    if (s_phase == 11) { /* Down to EXIT LEVEL (item 3), Cross */
      if (g_Gamestate == 10 || g_Gamestate == GS_FLIGHT_RESULTS || g_Gamestate == GS_TRANS) {
        s_log("sweep: EXIT LEVEL taken at vblank %d (gamestate %d)", vblank, g_Gamestate);
        s_phase = 12;
        s_t = 0;
        return 0;
      }
      if (s_t > 900) {
        step_end(vblank, 0, "EXIT LEVEL never taken");
        return 0;
      }
      if (g_Gamestate != GS_PAUSE || D_800757C8 != 0 || s_t < 40)
        return 0;
      return press(vblank, D_80075720 == 3 ? B_CROSS : B_DOWN);
    }
    if (arrived(vblank, 30, &btn))
      step_end(vblank, 1, NULL);
    else if (s_t > 4000)
      step_end(vblank, 0, "never arrived");
    return btn;

  case K_BALLOON: {
    const Moby *b = find_moby(187, 192);
    if (s_phase == 1 || s_phase == 2) {
      int a, r, ox, oy, ok;
      if (!b) {
        step_end(vblank, 0, "no balloonist");
        return 0;
      }
      if (g_Gamestate == GS_BALLOON) {
        s_log("sweep: balloonist talks at vblank %d", vblank);
        s_phase = 3;
        s_t = 0;
        return 0;
      }
      /* in front of him, where he faces (with Sin/Cos the right way round
       * for Atan2), far first to arm him (state 1), then close */
      r = s_phase == 1 ? 0x1400 : 0x400;
      ox = oy = 0;
      for (a = 0, ok = 999; a < 256; a++) {
        /* the direction Atan2 calls his facing, whatever Sin and Cos's
         * sense */
        int cx = Cos(a * 16) * r / 4096, cy = Sin(a * 16) * r / 4096;
        int e = adiff(Atan2(cx, cy, 0), b->m_Rotation.z);
        if (e < 0)
          e = -e;
        if (e < ok) {
          ok = e;
          ox = cx;
          oy = cy;
        }
      }
      /* facing him from there (ANGLE_FROM_SPYRO's way) */
      g_Spyro.m_bodyRotation.z = (unsigned char)Atan2(-ox, -oy, 0);
      if (s_phase == 1) {
        put_spyro(b->m_Position.x + ox, b->m_Position.y + oy, b->m_Position.z + 0x100);
        if (b->m_State != 0 && s_t > 20) {
          s_phase = 2;
          s_t = 0;
        } else if (s_t > 300) {
          step_end(vblank, 0, "the balloonist never armed");
        }
        return 0;
      }
      if (s_t == 1 || (s_t % 90) == 0)
        put_spyro(b->m_Position.x + ox, b->m_Position.y + oy, b->m_Position.z + 0x100);
      g_Spyro.m_bodyRotation.z =
          (unsigned char)Atan2(b->m_Position.x - g_Spyro.m_Position.x,
                               b->m_Position.y - g_Spyro.m_Position.y, 0);
      if (s_t > 600)
        step_end(vblank, 0, "the balloonist never talked");
      return 0;
    }
    if (s_phase == 3) { /* the dialogue and the destination menu */
      int want;
      if (g_Gamestate != GS_BALLOON) {
        if (g_Gamestate == GS_PLAY && g_LevelId == st->from && s_t > 60) {
          step_end(vblank, 0, "the balloonist let Spyro go");
          return 0;
        }
        return 0;
      }
      if (D_800777E8.m_State >= 2) {
        s_log("sweep: balloon ride to %d at vblank %d", g_NextLevelId, vblank);
        if (g_NextLevelId != st->to) {
          step_end(vblank, 0, "the balloon goes elsewhere");
          return 0;
        }
        s_phase = 4;
        s_t = 0;
        return 0;
      }
      if (D_800777E8.m_State != 1 || s_t > 3000) {
        if (s_t > 3000)
          step_end(vblank, 0, "the balloon never left");
        return 0;
      }
      if (D_800777E8.m_DialogueId == 30) {
        want = st->to / 10 - (st->to > st->from ? 1 : 0);
        return press(vblank, D_800777E8.unk_0x08 == want ? B_CROSS : B_DOWN);
      }
      if (D_800777E8.m_DialogueId == 31 || D_800777E8.m_DialogueId == 32) {
        /* 31: "the next homeworld?", 32: a level's hint ride; No goes back
         * to the menu (32) */
        want = D_800777E8.m_DialogueId == 31 && st->to == st->from + 10 ? 1 : 0;
        return press(vblank, D_800777E8.unk_0x08 == want ? B_CROSS : B_DOWN);
      }
      return press(vblank, B_CROSS); /* the dialogue */
    }
    if (arrived(vblank, 30, &btn))
      step_end(vblank, 1, NULL);
    else if (s_t > 4000)
      step_end(vblank, 0, "never arrived");
    return btn;
  }
  }
  return 0;
}
