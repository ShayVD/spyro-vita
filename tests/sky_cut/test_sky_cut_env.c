/* A portal's sky and its face, their corners at their own places (#381, #404),
 * through the game's own clipper.
 *
 * The sky: func_8004F4BC and func_80050240 (src/game/sky_clip_hand.c) draw a sky
 * the test makes, a net of triangles past every side of the picture, behind
 * outlines put at random. For each draw:
 *
 *   the same as with 0   the primitives, the ordering table, the clipper's
 *                        working memory and what it hands to the vertex table
 *   all kept             every polygon drawn is in the list, by its address
 *   no open side         a side of a polygon lies on the outline, or another
 *                        polygon has the same two corners, to the last bit. (A
 *                        corner with no crossing to take is on the line by the
 *                        clipper's own pixel, so level with the pixel along it: by
 *                        an outline's corner that can be past the other line there.
 *                        Draws with one are counted apart: no side is over 2 pixels
 *                        off the outline, inside or outside)
 *   from the inside      every cut starts at the corner inside the line, so a
 *                        side's two triangles have the same pixel for it
 *   depth                a corner's is the net's at its place, in draws where
 *                        every corner has its own
 *
 * The face: the game's own set-up (func_80050BD0, cyclorama_hand.c Portals) draws one
 * or two portals the test puts in the world, seen from anywhere, and the vertex table
 * records. Then each of the faces' polygons is asked for as the walk does
 * (psx_vcache_poly). The outline's points are projected here again, on their own. For
 * each face:
 *
 *   the same as with 0   as above
 *   all or none          its polygons are all in the list, or none when a point is
 *                        behind the eye: then the answers are 0's (clamped points
 *                        aren't checked here, only in test_sky_cut.c)
 *   nothing outside      within rounding error, or two pixels at a picture corner
 *   nothing open         what is inside the outline and seen is covered, but for the
 *                        slivers whole pixels don't show the clipper
 *   no open side         as above
 *
 * With -m 26 the faces go to the vertex table, as before #404, which keeps a cut at its
 * pixel when it is 8 pixels off, cut by cut.
 *
 *   test_sky_cut_env [-m MUTANT] */
#include "clip.h"
#include "mips2c_rt.h"
#include "native_draw.h"
#include "psx_arena.h"
#include "psx_gpu.h"
#include "psx_mem.h"
#include "psx_region.h"
#include "psx_sky_cut.h"
#include "psx_vcache.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

int g_sky_cut_mutant;

extern char g_WorldOT[], D_8006FCF4[], D_800757B0[], D_80075780[], D_80075798[], D_80077EA0[], D_8007AA00[];
extern char D_8007575C[], D_800757D4[], D_80075934[];
extern int g_fast_render;
typedef P32F(uint32_t *) ScratchWord;
extern ScratchWord s1_scratch_relocs[];
void SetGeomOffset(int ofx, int ofy);
void SetGeomScreen(int h);
u32 func_8004F4BC(u32, u32, u32, u32, u32, u32, u32, u32);
u32 func_80050240(u32, u32, u32, u32, u32, u32, u32, u32);

#define W(p, off) (*(u32 *)((char *)(p) + (off)))
#define ADDR(p) ((u32)(uintptr_t)P32_ENC(p))
/* overlay space, all of it free here */
enum { AT_SKY = 0x80090000u, AT_PRIMS = 0x80190000u, AT_OT = 0x801F0000u, PRIMS = 0x50000, OT = 0x4000 };
enum { WORK = 12704 }; /* D_8006FCF4, the clipper's working memory: its size on the disc */
enum { COLS = 14, ROWS = 11, SECTORS = 2 }; /* a sector's net; the second lies beside the first */

/* port.c's start, as far as the clipper needs it (tests/terrain/test_terrain_env.c) */
#if SPYRO_PSX_LAYOUT
typedef struct {
  uint32_t psx_addr;
  const void *image;
  uint32_t image_size, psx_span;
} PsxImage;
extern const PsxImage s1_psx_image[];
#endif
static void start(void) {
  ScratchWord *r;
  psx_arena_init();
#if SPYRO_PSX_LAYOUT
  for (const PsxImage *p = s1_psx_image; p->psx_addr; p++)
    memcpy(PSX_ARENA(p->psx_addr), p->image, p->image_size < p->psx_span ? p->image_size : p->psx_span);
#endif
  for (r = s1_scratch_relocs; P32_GET(*r); r++)
#if SPYRO_NATIVE_MEM
    *P32_GET(*r) = ADDR(g_psx_scratch + (*P32_GET(*r) & 0x3FFu));
#else
    **r = ADDR((char *)PSX_ARENA(0x80000000u) + (**r & 0x3FFu));
  g_mips_sp = ADDR(PSX_ARENA(0x80020000u));
#endif
  g_native_draw = 0;
  g_fast_render = 3;
  SetGeomOffset(256, 120);
  SetGeomScreen(341);
}

static uint32_t s_seed = 381;
static int rnd(int n) {
  s_seed = s_seed * 1103515245u + 12345u;
  return (int)((s_seed >> 8) % (uint32_t)n);
}

/* ---- the sky: a net, turned by nothing (x right, y down, z away) ---- */

typedef struct {
  double x, y, iw; /* on screen, 1 / depth */
} Vert;
static Vert s_v[SECTORS][ROWS * COLS];
static int s_tri[SECTORS][(ROWS - 1) * (COLS - 1) * 2][3], s_ntri;

static void make_sky(void) {
  u32 *const sky = PSX_ARENA(AT_SKY);
  u32 *p = sky + 8;
  int s, i, j, k, z[ROWS][COLS * SECTORS], x[ROWS][COLS * SECTORS], y[ROWS][COLS * SECTORS];
  /* the picture is 512 x 240 and more: every column and row of the net some 50 and 40 pixels on, its points moved,
   * near and far by turns */
  for (i = 0; i < ROWS; i++)
    for (j = 0; j < COLS * SECTORS - 1; j++) {
      const double sx = -420 + j * 52 + rnd(24), sy = -90 + i * 42 + rnd(20);
      z[i][j] = 250 + rnd(250); /* (a sector's offsets have 11, 11 and 10 bits) */
      x[i][j] = (int)((sx - 256) * z[i][j] / 341), y[i][j] = (int)((sy - 120) * z[i][j] / 341);
    }
  sky[0] = SECTORS;
  sky[1] = ADDR(sky + 2);
  s_ntri = 0;
  for (s = 0; s < SECTORS; s++) {
    /* the two share a column: the same points, each sector's own */
    const int j0 = s * (COLS - 1), n = ROWS * COLS;
    u32 *const sec = p;
    int nt = 0, ox = -9999, oy = -9999, oz = 9999;
    for (i = 0; i < n; i++) {
      const int r = i / COLS, c = j0 + i % COLS;
      ox = x[r][c] > ox ? x[r][c] : ox, oy = y[r][c] > oy ? y[r][c] : oy, oz = z[r][c] < oz ? z[r][c] : oz;
    }
    sky[2 + s] = ADDR(sec);
    sec[0] = 0, sec[1] = 16u | 1000u << 16;                  /* its sphere: in front */
    sec[2] = (u32)(ox & 0xFFFF) | (u32)oy << 16, sec[3] = (u32)n | (u32)oz << 16;
    p = sec + 6;
    for (i = 0; i < n; i++) {
      const int X = x[i / COLS][j0 + i % COLS], Y = y[i / COLS][j0 + i % COLS], Z = z[i / COLS][j0 + i % COLS];
      const int dx = ox - X, dy = oy - Y, dz = Z - oz;
      if (dx < 0 || dx > 0x7FF || dy < 0 || dy > 0x3FF || dz < 0 || dz > 0x7FF) {
        printf("sky cut env FAIL: the test's net doesn't fit a sector (%d %d %d)\n", dx, dy, dz);
        exit(1);
      }
      *p++ = (u32)dz << 21 | (u32)dx << 10 | (u32)dy;
      /* the game puts x + (y << 16) together (ProjectVertex), so an x below 0 takes one from y */
      s_v[s][i] = (Vert){256 + X * 341.0 / Z, 120 + (Y - (X < 0)) * 341.0 / Z, 1.0 / Z};
    }
    for (i = 0; i < 16; i++) /* colours */
      *p++ = 0x30000000u | (u32)rnd(1 << 24);
    for (i = 0; i < ROWS - 1; i++)
      for (j = 0; j < COLS - 1; j++) {
        const int a = i * COLS + j, turn = rnd(2);
        const int q[2][2][3] = {{{a, a + 1, a + COLS}, {a + 1, a + COLS + 1, a + COLS}},
                                {{a, a + 1, a + COLS + 1}, {a, a + COLS + 1, a + COLS}}};
        for (k = 0; k < 2; k++, nt++) {
          const int *const t = q[turn][k];
          const int r = rnd(3); /* any corner first */
          s_tri[s][nt][0] = t[r], s_tri[s][nt][1] = t[(r + 1) % 3], s_tri[s][nt][2] = t[(r + 2) % 3];
          *p++ = (u32)s_tri[s][nt][0] << 22 | (u32)s_tri[s][nt][1] << 12 | (u32)s_tri[s][nt][2] << 2;
          *p++ = (u32)rnd(16) << 22 | (u32)rnd(16) << 12 | (u32)rnd(16) << 2;
        }
      }
    sec[4] = (u32)nt | 16u * 4 << 14;
    s_ntri = nt;
  }
}

/* ---- the outline: a rounded shape, as cyclorama_hand.c's SetEdge has it ---- */

typedef struct {
  int n, x[12], y[12];
} Outline;

static void outline(Outline *o, int cx, int cy, int rx, int ry) {
  int i, lo[2] = {9999, 9999}, hi[2] = {-9999, -9999};
  u32 *e = (u32 *)D_80077EA0;
  o->n = 5 + rnd(6);
  for (i = 0; i < o->n; i++) {
    const double a = (i + rnd(60) / 100.0) * 6.283185307 / o->n;
    o->x[i] = cx + (int)(rx * cos(a)), o->y[i] = cy + (int)(ry * sin(a));
    if (o->x[i] < lo[0]) lo[0] = o->x[i];
    if (o->x[i] > hi[0]) hi[0] = o->x[i];
    if (o->y[i] < lo[1]) lo[1] = o->y[i];
    if (o->y[i] > hi[1]) hi[1] = o->y[i];
  }
  for (i = 0; i < o->n; i++, e += 6) {
    const int j = (i + 1) % o->n, dy = o->y[i] - o->y[j], dx = o->x[j] - o->x[i];
    e[0] = 1;
    e[1] = (u32)o->y[i] << 16 | (u16)o->x[i], e[2] = (u32)o->y[j] << 16 | (u16)o->x[j];
    e[3] = (u32)dy, e[4] = (u32)dx, e[5] = (u32)(-dy * o->x[i] - dx * o->y[i]);
  }
  *e = 0;
  W(D_8007AA00, 0) = (u32)lo[1] << 16, W(D_8007AA00, 4) = (u32)hi[1] << 16;
  W(D_8007AA00, 8) = (u32)hi[0] << 16, W(D_8007AA00, 12) = (u32)lo[0] << 16;
}
/* how far a side a-b is from the outline's nearest line: the end that is further from it; *in, *out: how far inside and
 * outside that line the two are */
static double off_outline(const Outline *o, const double *a, const double *b, double *in, double *out) {
  double best = 1e9;
  int i;
  for (i = 0; i < o->n; i++) {
    const int j = (i + 1) % o->n;
    const double x0 = o->x[i] + .5, y0 = o->y[i] + .5, nx = o->y[i] - o->y[j], ny = o->x[j] - o->x[i];
    const double len = sqrt(nx * nx + ny * ny);
    const double da = (nx * (a[0] - x0) + ny * (a[1] - y0)) / len, db = (nx * (b[0] - x0) + ny * (b[1] - y0)) / len;
    const double hi = da > db ? da : db, lo = da > db ? db : da, d = hi > -lo ? hi : -lo;
    if (d < best)
      best = d, *in = hi > 0 ? hi : 0, *out = lo < 0 ? -lo : 0;
  }
  return best;
}

/* ---- what the clipper hands to the vertex table ---- */

static uint32_t s_hand[1 << 16], s_nhand;
static void derive(int how, unsigned sxy, unsigned a, unsigned b, int p, int q) {
  const uint32_t w[6] = {(uint32_t)how, sxy, a, b, (uint32_t)p, (uint32_t)q};
  if (s_nhand + 6 <= sizeof s_hand / 4)
    memcpy(s_hand + s_nhand, w, sizeof w);
  s_nhand += 6;
}

/* ---- a draw of one or two portals ---- */

typedef struct {
  Outline o;
  int fog, cx, cy, rx, ry;
  u32 from, to; /* its primitives */
} Portal;

static unsigned s_polys, s_left, s_lost, s_open, s_sides, s_edge, s_depth, s_far, s_draws, s_changed, s_most;
static unsigned s_own_edge, s_notch; /* in draws with a corner by the clipper's own pixel */
static unsigned s_cuts, s_outside, s_model;
static double s_worst_edge, s_worst_in, s_worst_out, s_worst_depth, s_worst_own_depth;

/* memory as a draw left it */
static uint8_t s_mem[2][PRIMS + OT + WORK];
static uint32_t s_hands[2][1 << 16], s_nhands[2];

static void draw(Portal *p, int n, int slot) {
  const u32 view[5] = {0x1000, 0, 0x1000, 0, 0x1000};
  u32 *const m = PSX_ARENA(AT_SKY - 0x100);
  int i;
  memcpy(m, view, sizeof view);
  memset(PSX_ARENA(AT_PRIMS), 0, PRIMS);
  memset(PSX_ARENA(AT_OT), 0, OT);
  memset(D_8006FCF4, 0, WORK);
  W(g_WorldOT, 0) = ADDR(PSX_ARENA(AT_OT));
  W(D_800757B0, 0) = ADDR(PSX_ARENA(AT_PRIMS));
  W(D_80075780, 0) = ADDR(PSX_ARENA(AT_PRIMS + PRIMS));
  W(D_80075934, 0) = 100;
  W(D_8007575C, 0) = 0x700, W(D_800757D4, 0) = 0x305070;
  s_nhand = 0;
  for (i = 0; i < n; i++) {
    const uint32_t seed = s_seed;
    s_seed = (uint32_t)(p[i].cx * 7919 + p[i].cy * 31 + p[i].rx); /* the same outline each time */
    outline(&p[i].o, p[i].cx, p[i].cy, p[i].rx, p[i].ry);
    s_seed = seed;
    W(D_80075798, 0) = ADDR(D_8006FCF4) + 0x800;
    if (i) /* the next portal's face comes between them */
      W(D_800757B0, 0) += 0x14;
    p[i].from = W(D_800757B0, 0);
    (p[i].fog ? func_80050240 : func_8004F4BC)(ADDR(PSX_ARENA(AT_SKY)), ADDR(m), ADDR(m), 0, 0, 0, 0, 0);
    p[i].to = W(D_800757B0, 0);
  }
  memcpy(s_mem[slot], PSX_ARENA(AT_PRIMS), PRIMS);
  memcpy(s_mem[slot] + PRIMS, PSX_ARENA(AT_OT), OT);
  memcpy(s_mem[slot] + PRIMS + OT, D_8006FCF4, WORK);
  memcpy(s_hands[slot], s_hand, sizeof s_hand);
  s_nhands[slot] = s_nhand;
}

typedef struct {
  uint32_t key;
  VCacheVert v;
} Corner;
typedef struct {
  Corner a, b; /* a before b */
} Side;
static Side s_side[3 * SKY_CUT_POLYS];
static int by_side(const void *a, const void *b) { return memcmp(a, b, sizeof(Side)); }

/* 1 / depth of the net at x, y */
static double net(double x, double y, double *room) {
  double best = -1e9, iw = 0;
  int s, i;
  for (s = 0; s < SECTORS; s++)
    for (i = 0; i < s_ntri; i++) {
      const Vert *const a = &s_v[s][s_tri[s][i][0]], *const b = &s_v[s][s_tri[s][i][1]], *const c = &s_v[s][s_tri[s][i][2]];
      const double d = (b->x - a->x) * (c->y - a->y) - (c->x - a->x) * (b->y - a->y);
      const double u = ((x - a->x) * (c->y - a->y) - (c->x - a->x) * (y - a->y)) / d;
      const double v = ((b->x - a->x) * (y - a->y) - (x - a->x) * (b->y - a->y)) / d;
      const double in = u < v ? (u < 1 - u - v ? u : 1 - u - v) : (v < 1 - u - v ? v : 1 - u - v);
      if (in > best)
        best = in, iw = a->iw + u * (b->iw - a->iw) + v * (c->iw - a->iw);
    }
  *room = best;
  return iw;
}

static void check(const Portal *p, uint32_t id, int own) {
  uint32_t at = p->from + 4; /* (a word before the first: ChainBegin) */
  unsigned ns = 0, i, k, run;
  while (at < p->to) {
    const u32 *const q = (const u32 *)P32_DEC((uintptr_t)at);
    const int flat = (q[1] >> 24) == 0x20;
    const int step = flat ? 1 : 2;
    const uint32_t xy[3] = {q[2], q[2 + step], q[2 + 2 * step]};
    const SkyCutPoly *const e =
        psx_sky_cut_find(g_sky_cut, id, psx_sky_cut_at((uintptr_t)&q[2], 0), psx_sky_cut_mark(xy[0], xy[1], xy[2]));
    if ((q[1] >> 24) != 0x20 && (q[1] >> 24) != 0x30) {
      printf("sky cut env FAIL: no polygon at %08x\n", at);
      exit(1);
    }
    s_polys++;
    at += flat ? 0x14 : 0x1C;
    if (!e) {
      s_lost++;
      continue;
    }
    for (k = 0; k < 3; k++) {
      Corner c[2];
      int j;
      for (j = 0; j < 2; j++)
        c[j].key = xy[(k + (unsigned)j) % 3], c[j].v = e->v[(k + (unsigned)j) % 3];
      {
        const double x = (short)c[0].key + .5 + c[0].v.dx, y = (short)(c[0].key >> 16) + .5 + c[0].v.dy;
        double room;
        const double iw = net(x, y, &room), err = fabs(iw * c[0].v.w - 1);
        /* (its place is cut to 1/256 pixel, and depth moves by some 2% a pixel at most) */
        double *const worst = own ? &s_worst_own_depth : &s_worst_depth;
        s_depth += !own && !(err < 2e-3);
        if (err > *worst)
          *worst = err;
        s_far += fabsf(c[0].v.dx) > 3 || fabsf(c[0].v.dy) > 3;
      }
      if (!memcmp(&c[0], &c[1], sizeof c[0]))
        continue; /* no length */
      j = memcmp(&c[0], &c[1], sizeof c[0]) > 0;
      s_side[ns++] = (Side){c[j], c[!j]};
    }
  }
  s_sides += ns;
  qsort(s_side, ns, sizeof *s_side, by_side);
  for (i = 0; i < ns; i += run) {
    for (run = 1; i + run < ns && !by_side(&s_side[i], &s_side[i + run]); run++)
      ;
    if (run & 1) { /* no neighbour: on the outline */
      const Corner *const c = &s_side[i].a;
      const double a[2] = {(short)c[0].key + .5 + c[0].v.dx, (short)(c[0].key >> 16) + .5 + c[0].v.dy};
      const double b[2] = {(short)c[1].key + .5 + c[1].v.dx, (short)(c[1].key >> 16) + .5 + c[1].v.dy};
      double in = 0, past = 0;
      const double d = off_outline(&p->o, a, b, &in, &past);
      if (own) {
        s_own_edge++;
        s_notch += in > 2;
        s_worst_in = in > s_worst_in ? in : s_worst_in;
        s_worst_out = past > s_worst_out ? past : s_worst_out;
      } else {
        s_edge++;
        s_open += d > 1. / 128; /* (its place is cut to 1/256 pixel each way) */
        s_worst_edge = d > s_worst_edge ? d : s_worst_edge;
      }
    }
  }
}

/* the cuts a draw handed to the vertex table (CutSide's PSX_VC_DERIVE): each from the corner inside the line to one that
 * isn't, and as clip.h has them */
static void cuts(void) {
  uint32_t i;
  for (i = 0; i + 6 <= s_nhands[1]; i += 6) {
    const uint32_t *const w = &s_hands[1][i];
    int t;
    if (!VCD_HAS_T(w[0]))
      continue; /* not a sky side's cut */
    s_cuts++;
    s_outside += !sky_cut_test_inner(w[2], w[4], w[5]) || sky_cut_test_inner(w[3], w[4], w[5]);
    s_model += sky_cut_test_clip(w[2], w[3], w[4], w[5], &t) != w[1] || t != VCD_T_OF(w[0]);
  }
}

/* ---- a portal's face (#404) ---- */

extern uint32_t D_8006CB8C[6];
static int s_height = 240;
static unsigned s_face_seed = 404;
extern char g_Portals[], g_PortalCount[], g_Camera[], g_Cyclorama[], g_LevelTicks[], g_SkipLowPolyWorld[];
void func_80050BD0(void);
enum { AT_PORTALS = 0x80120000u, POINTS = 13 };

typedef struct {
  int n, dist;
  double at[POINTS][2]; /* its points on screen, by their own projection */
  int behind; /* a point behind the eye */
  int wild;  /* ... or too far off the screen for the GTE's 11 bits */
  int close; /* a point so near that the GTE's whole numbers can move it by over a pixel */
  double clip[2 * POINTS + 8][2]; /* what of it the picture shows */
  int nclip, borders;             /* ... and how many of its borders cut it */
  int back, wide;                 /* seen from its other side; in a 16:9 picture */
} Door;

static int s16_of(double v) { return (int)floor(v + 0.5); }

/* what of the outline is in the picture, which ends in the middle of the pixel after its last */
static void door_clip(Door *d) {
  double a[2 * POINTS + 8][2];
  int e, i, n = d->n;
  for (i = 0; i < n; i++)
    a[i][0] = d->at[i][0], a[i][1] = d->at[i][1];
  for (d->borders = e = 0; e < 4; e++) {
    const double at = e == 0 || e == 2 ? 0 : e == 1 ? 512.5 : s_height + 0.5, way = e == 0 || e == 2 ? 1 : -1;
    double b[2 * POINTS + 8][2];
    int m = 0, cut = 0;
    for (i = 0; i < n; i++) {
      const double *const p = a[i], *const q = a[(i + 1) % n];
      const double dp = (p[e >> 1] - at) * way, dq = (q[e >> 1] - at) * way;
      if (dp >= 0)
        b[m][0] = p[0], b[m++][1] = p[1];
      if ((dp >= 0) != (dq >= 0)) {
        const double u = dp / (dp - dq);
        cut = 1;
        b[m][0] = p[0] + (q[0] - p[0]) * u, b[m++][1] = p[1] + (q[1] - p[1]) * u;
      }
    }
    memcpy(a, b, sizeof a), n = m, d->borders += cut;
  }
  memcpy(d->clip, a, sizeof a), d->nclip = n;
}

/* A portal and a camera: an arch on the ground, as the game's are, or rounder; the camera on either side of it, near or
 * far, looking at it or past it, 4:3 or wide */
static void doors(Door *d, int n) {
  s32 *const cam = (s32 *)g_Camera;
  s16 *const m = (s16 *)g_Camera;
  const int wide = rnd(2), far = rnd(4);
  const double yaw = rnd(6283) / 1000., pitch = (rnd(500) - 250) / 1000.;
  const double f[3] = {cos(pitch) * cos(yaw), cos(pitch) * sin(yaw), sin(pitch)}; /* forward, right and down */
  const double rt[3] = {sin(yaw), -cos(yaw), 0}, dn[3] = {sin(pitch) * cos(yaw), sin(pitch) * sin(yaw), -cos(pitch)};
  int i, k;
  /* the rows take (eye.y - y, eye.z - z, x - eye.x) */
  const double *const row[3] = {rt, dn, f};
  for (k = 0; k < 3; k++) {
    const double sc = k == 0 ? (wide ? 3072 : 4096) : k == 1 ? 2560 : 4096;
    m[3 * k] = (s16)s16_of(-row[k][1] * sc), m[3 * k + 1] = (s16)s16_of(-row[k][2] * sc), m[3 * k + 2] = (s16)s16_of(row[k][0] * sc);
  }
  for (k = 0; k < 3; k++)
    cam[10 + k] = 60000 + rnd(40000);
  m[0x4C / 2] = m[0x4E / 2] = m[0x50 / 2] = 0;
  W(g_Camera, 0x4C) = 0, W(g_Camera, 0x50) = (u32)((int)(yaw * 4096 / 6.283185307) & 0xFFF);
  W(g_Camera, 0x54) = 0xFFFFFFFFu;
  for (i = 0; i < n; i++) {
    s32 *const p = (s32 *)PSX_ARENA(AT_PORTALS + (u32)i * 0x200);
    Door *const o = &d[i];
    const double dist = far == 0 ? 300 + rnd(1500) : far == 1 ? 1500 + rnd(4000) : 5000 + rnd(14000);
    const double side = (rnd(1000) / 1000. - .5) * 1.5 * dist, up = (rnd(1000) / 1000. - .5) * .9 * dist;
    const double turn = yaw + (rnd(2) ? 0 : 3.14159265) + (rnd(2600) - 1300) / 1000.; /* the way it faces */
    const double u[2] = {-sin(turn), cos(turn)};
    const int arch = rnd(3), half = 250 + rnd(900), high = 400 + rnd(1400);
    o->n = 5 + rnd(POINTS - 4);
    W(p, 0) = ADDR(PSX_ARENA(AT_PORTALS + 0x1000)); /* its sky: none */
    p[1] = o->n;
    p[2] = s16_of(4096 * cos(turn)), p[3] = s16_of(4096 * sin(turn)), p[4] = 0; /* the way through it */
    p[5] = -1;
    for (k = 0; k < o->n; k++) {
      double a, along, z, w[3], v[3];
      int j;
      if (arch) { /* its two feet, then over the top */
        a = k < 2 ? 0 : 3.14159265 * (k - 1.5) / (o->n - 2);
        along = k == 0 ? -half : k == 1 ? half : half * cos(a), z = k < 2 ? 0 : high * (.4 + .6 * sin(a));
      } else
        a = 6.283185307 * k / o->n, along = half * cos(a), z = high * (.5 + .5 * sin(a));
      w[0] = cam[10] + f[0] * dist + rt[0] * side - dn[0] * up + u[0] * along;
      w[1] = cam[11] + f[1] * dist + rt[1] * side - dn[1] * up + u[1] * along;
      w[2] = cam[12] + f[2] * dist + rt[2] * side - dn[2] * up + z;
      for (j = 0; j < 3; j++)
        p[8 + 3 * k + j] = s16_of(w[j]);
      for (j = 0; j < 3; j++)
        v[j] = (m[3 * j] * (double)(cam[11] - p[9 + 3 * k]) + m[3 * j + 1] * (double)(cam[12] - p[10 + 3 * k]) +
                m[3 * j + 2] * (double)(p[8 + 3 * k] - cam[10])) / 4096;
      o->at[k][0] = 256 + v[0] * 341 / v[2], o->at[k][1] = s_height / 2 + v[1] * 341 / v[2];
      if (k == 0)
        o->behind = o->wild = o->close = 0;
      o->behind |= v[2] <= 0;
      o->wild |= v[2] <= 341 / 2. + 2 || fabs(o->at[k][0]) > 1020 || fabs(o->at[k][1]) > 1020;
      o->close |= v[2] < 1500;
    }
    {
      const double x = p[8] - cam[10], y = p[9] - cam[11], z = p[10] - cam[12];
      o->dist = (int)sqrt(x * x + y * y + z * z);
      o->back = x * p[2] + y * p[3] < 0, o->wide = wide;
    }
    if (!o->wild)
      door_clip(o);
    W(g_Portals, 4 * i) = ADDR(p);
  }
  W(g_PortalCount, 0) = (u32)n;
}

static void draw_doors(void) {
  u32 *const sky = PSX_ARENA(AT_PORTALS + 0x1000);
  memset(PSX_ARENA(AT_PRIMS), 0, PRIMS);
  memset(PSX_ARENA(AT_OT), 0, OT);
  memset(D_8006FCF4, 0, WORK);
  memset(D_80077EA0, 0, 24 * 0x18);
  memset(g_Cyclorama, 0, 0x14);
  sky[0] = 0, sky[1] = ADDR(sky + 8), sky[4] = 0x305070;
  W(g_LevelTicks, 0) = 0, W(g_SkipLowPolyWorld, 0) = 0;
  W(g_WorldOT, 0) = ADDR(PSX_ARENA(AT_OT));
  W(D_800757B0, 0) = ADDR(PSX_ARENA(AT_PRIMS));
  W(D_80075780, 0) = ADDR(PSX_ARENA(AT_PRIMS + PRIMS));
  s_nhand = 0;
  func_80050BD0();
}
static void keep(int slot) {
  memcpy(s_mem[slot], PSX_ARENA(AT_PRIMS), PRIMS);
  memcpy(s_mem[slot] + PRIMS, PSX_ARENA(AT_OT), OT);
  memcpy(s_mem[slot] + PRIMS + OT, D_8006FCF4, WORK);
  memcpy(s_hands[slot], s_hand, sizeof s_hand);
  s_nhands[slot] = s_nhand;
}

typedef struct {
  uint32_t key[3];
  double p[3][2];
  Corner c[3];
} FaceTri;
static FaceTri s_tris[256];
static unsigned s_ntris;

/* the drawing's polygons, as the walk is answered: in the list, or by the vertex table */
static void answers(void) {
  static GrVertex vb[6];
  uint32_t at = ADDR(PSX_ARENA(AT_PRIMS));
  s_ntris = 0;
  while (at < W(D_800757B0, 0) && s_ntris < 256) {
    u32 *const q = (u32 *)P32_DEC((uintptr_t)at);
    FaceTri *const t = &s_tris[s_ntris];
    VCacheVert side[6];
    short *xy[4];
    int k;
    if ((q[1] >> 24) != 0x20 || (q[0] >> 24 & 0xF) != 4) { /* (what a sky with no polygon leaves between two faces) */
      at += 4;
      continue;
    }
    memset(vb, 0, sizeof vb), memset(side, 0, sizeof side);
    for (k = 0; k < 3; k++)
      xy[k] = (short *)&q[2 + k];
    xy[3] = xy[2];
    psx_vcache_poly(vb, xy, 3, side);
    for (k = 0; k < 3; k++) {
      memset(&t->c[k], 0, sizeof t->c[k]);
      t->key[k] = t->c[k].key = q[2 + k];
      t->c[k].v = side[k];
      t->p[k][0] = (short)q[2 + k] + .5 + side[k].dx, t->p[k][1] = (short)(q[2 + k] >> 16) + .5 + side[k].dy;
    }
    s_ntris++;
    at += 0x14;
  }
}

static double cross(const double *a, const double *b, const double *c) {
  return (b[0] - a[0]) * (c[1] - a[1]) - (b[1] - a[1]) * (c[0] - a[0]);
}
/* how far a point is from the nearest polygon (0: in it); pixels: from those with their corners at the clipper's pixels */
static double away(double x, double y, int pixels) {
  const double p[2] = {x, y};
  double best = 1e9;
  unsigned i;
  int k;
  for (i = 0; i < s_ntris && best > 0; i++) {
    const uint32_t *const w = s_tris[i].key;
    const double px[3][2] = {{(short)w[0] + .5, (short)(w[0] >> 16) + .5},
                             {(short)w[1] + .5, (short)(w[1] >> 16) + .5},
                             {(short)w[2] + .5, (short)(w[2] >> 16) + .5}};
    const double (*const t)[2] = pixels ? px : (const double (*)[2])s_tris[i].p;
    const double a = cross(t[0], t[1], p), b = cross(t[1], t[2], p), c = cross(t[2], t[0], p);
    if ((a > 0 && b > 0 && c > 0) || (a < 0 && b < 0 && c < 0))
      return 0;
    for (k = 0; k < 3; k++) {
      const double *const q = t[k], dx = t[(k + 1) % 3][0] - q[0], dy = t[(k + 1) % 3][1] - q[1], l = dx * dx + dy * dy;
      double u = l > 0 ? ((x - q[0]) * dx + (y - q[1]) * dy) / l : 0, d;
      u = u < 0 ? 0 : u > 1 ? 1 : u;
      d = hypot(q[0] + dx * u - x, q[1] + dy * u - y);
      best = d < best ? d : best;
    }
  }
  return best;
}
/* Integer world coordinates can put an outline point just inside the
 * chord between its neighbours. Test the actual polygon, not the
 * intersection of its edges' half planes. */
static double outside(double (*a)[2], int n, const double *p) {
  double best = 1e30;
  int inside = 0;
  for (int i = 0; i < n; i++) {
    const double *u = a[i], *v = a[(i + 1) % n];
    const double dx = v[0] - u[0], dy = v[1] - u[1], l = dx * dx + dy * dy;
    const double x = p[0] - u[0], y = p[1] - u[1];
    if (g_sky_cut_mutant == 38 && cross(u, v, p) < 0 && l)
      return -cross(u, v, p) / sqrt(l); /* assume convex and counterclockwise */
    double t = l ? (x * dx + y * dy) / l : 0;
    t = t < 0 ? 0 : t > 1 ? 1 : t;
    const double d = hypot(x - t * dx, y - t * dy);
    if (d < best)
      best = d;
    if ((u[1] > p[1]) != (v[1] > p[1]) && x < dx * (y / dy))
      inside ^= 1;
  }
  return inside ? 0 : best;
}

/* how wide a convex shape is where it is narrowest */
static double width(double (*a)[2], int n) {
  double least = 1e9;
  int i, k;
  for (i = 0; i < n; i++) {
    const double *const b = a[(i + 1) % n], l = hypot(b[0] - a[i][0], b[1] - a[i][1]);
    double most = 0;
    for (k = 0; k < n && l > 1e-6; k++) {
      const double d = fabs(cross(a[i], b, a[k])) / l;
      most = d > most ? d : most;
    }
    if (l > 1e-6 && most < least)
      least = most;
  }
  return least;
}

/* The faces' counts. An outline seen so much from the side that it is only THIN pixels wide has sides that whole pixels
 * can't tell apart, and the clipper drops some: those are counted apart, open 7 pixels at most, and when over
 * a fifth of one is open it is left to the table */
enum { THIN = 10 };
static struct {
  unsigned draws, faces, polys, old, out, half, changed, behind, table, back, borders, wide, holes;
  double most_out;
  int out_at;
  struct {
    unsigned n, open, side;
    double most;
    int at;
  } k[2]; /* wide ones, and thin ones */
} s_face;

/* A picture corner comes from the whole-pixel clipper, not an
 * outline projection. Only that corner gets the two-pixel limit. */
static int corner_outside(const double *p, double distance) {
  const int corner = (p[0] == 0 || p[0] == 512.5) && (p[1] == 0 || p[1] == s_height + .5);
  return distance > (corner && g_sky_cut_mutant != 39 ? 2 : 1. / 64);
}

static int geometry(void) {
  double rim[][2] = {{0, 0}, {8, 0}, {8, 8}, {4, 7.9}, {0, 8}};
  const double notch[] = {4, 7.95}, corner[] = {512.5, s_height + .5}, edge[] = {512.5, 50};
  if (outside(rim, 5, rim[0]) != 0 || outside(rim, 5, rim[2]) != 0 || outside(rim, 5, notch) < .04)
    return puts("sky cut env FAIL: concave outline"), 1;
  if (corner_outside(corner, 1.6) || !corner_outside(corner, 2.01) || !corner_outside(edge, 1.6))
    return puts("sky cut env FAIL: picture corner tolerance"), 1;
  return 0;
}

/* one face, answered: against its outline's own points */
static void face_check(Door *d, int draw) {
  const int thin = width(d->clip, d->nclip) < THIN;
  unsigned i, k, n = 0, run;
  double most = 0, mid[2] = {0, 0};
  int e;
  for (i = 0; i < s_ntris; i++)
    for (k = 0; k < 3; k++) {
      const double *const p = s_tris[i].p[k];
      const double o = outside(d->at, d->n, p); /* (past the picture's edge doesn't show) */
      s_face.out += corner_outside(p, o);
      if (o > s_face.most_out)
        s_face.most_out = o, s_face.out_at = draw;
    }
  /* from the shape's rim inwards: how deep is it open, where the clipper has a polygon? (Whole pixels lose it a corner
   * of the shape now and then; the game has that gap too) */
  for (e = 0; e < d->nclip; e++)
    mid[0] += d->clip[e][0] / d->nclip, mid[1] += d->clip[e][1] / d->nclip;
  for (e = 0; e < d->nclip; e++) {
    const double *const a = d->clip[e], *const b = d->clip[(e + 1) % d->nclip];
    for (k = 0; k < 24; k++) {
      const double u = (k + .5) / 24, x = a[0] + (b[0] - a[0]) * u, y = a[1] + (b[1] - a[1]) * u;
      const double l = hypot(mid[0] - x, mid[1] - y);
      double in;
      for (in = 1. / 32; in < l; in += in < 1 ? .25 : .5) {
        const double qx = x + (mid[0] - x) / l * in, qy = y + (mid[1] - y) / l * in, o = away(qx, qy, 0);
        if (o == 0)
          break;
        if (o > most && away(qx, qy, 1) == 0)
          most = o;
      }
    }
  }
  s_face.k[thin].n++;
  s_face.back += d->back, s_face.borders += d->borders > 1, s_face.wide += d->wide;
  s_face.k[thin].open += most > 3;
  if (most > s_face.k[thin].most)
    s_face.k[thin].most = most, s_face.k[thin].at = draw;
  /* a side without a neighbour lies on the shape's rim */
  for (i = 0; i < s_ntris; i++)
    for (k = 0; k < 3; k++) {
      const Corner *const c0 = &s_tris[i].c[k], *const c1 = &s_tris[i].c[(k + 1) % 3];
      const int j = memcmp(c0, c1, sizeof *c0) > 0;
      if (memcmp(c0, c1, sizeof *c0))
        s_side[n++] = (Side){j ? *c1 : *c0, j ? *c0 : *c1};
    }
  qsort(s_side, n, sizeof *s_side, by_side);
  for (i = 0; i < n; i += run) {
    for (run = 1; i + run < n && !by_side(&s_side[i], &s_side[i + run]); run++)
      ;
    if (run & 1) {
      const Corner *const c = &s_side[i].a;
      const double x = ((short)c[0].key + (double)c[0].v.dx + (short)c[1].key + (double)c[1].v.dx) / 2 + .5;
      const double y = ((short)(c[0].key >> 16) + (double)c[0].v.dy + (short)(c[1].key >> 16) + (double)c[1].v.dy) / 2 + .5;
      const double l = hypot(mid[0] - x, mid[1] - y);
      if (l <= 4)
        continue;
      double p[2] = {x - (mid[0] - x) / l * 4, y - (mid[1] - y) / l * 4};
      /* A split edge can have two shorter neighbours. Count a gap only
       * if the point beyond it was covered before and is now uncovered. */
      s_face.k[thin].side += outside(d->clip, d->nclip, p) == 0 &&
                             away(p[0], p[1], 1) == 0 && away(p[0], p[1], 0) > 0;
    }
  }
}

static void faces(SkyCut *cut, PsxVcacheDeriveHook table) {
  int i;
  s_seed = s_face_seed; /* the same draws whatever ran before; a draw's number in the log is this i */
  for (i = 0; i < (g_sky_cut_mutant ? 400 : 4000); i++) {
    static Door d[2];
    const int n = 1 + (i % 4 == 3);
    unsigned kept, old, polys, found;
    int wild, close, k;
    PsxVcacheFrame f;
    doors(d, n);
    /* the same as with 0 */
    g_psyxRtpDeriveHook = derive;
    g_sky_cut = NULL;
    draw_doors();
    keep(0);
    g_sky_cut = cut;
    draw_doors();
    keep(1);
    s_face.changed += memcmp(s_mem[0], s_mem[1], sizeof s_mem[0]) != 0 || s_nhands[0] != s_nhands[1] ||
                      memcmp(s_hands[0], s_hands[1], s_nhands[0] < sizeof s_hand / 4 ? s_nhands[0] * 4 : sizeof s_hand) != 0;
    s_most = s_nhand > s_most ? s_nhand : s_most;
    /* for the walk: recorded by the vertex table, the list linked */
    g_psyxRtpDeriveHook = table;
    nd_list_linked();
    psx_vcache_ot_done();
    kept = cut->made.faces, old = cut->made.face_old, polys = cut->made.face_polys;
    draw_doors();
    kept = cut->made.faces - kept, old = cut->made.face_old - old, polys = cut->made.face_polys - polys;
    nd_list_linked();
    psx_vcache_frame_take(&f);
    psx_vcache_ot_done();
    found = cut->read.found;
    psx_vcache_frame_use(&f);
    answers();
    found = cut->read.found - found;
    for (wild = close = 0, k = 0; k < n; k++)
      wild |= d[k].wild, close |= d[k].close;
    s_face.holes += !wild && !close && old; /* (its points are fine: its polygons would leave a hole) */
    s_face.draws++;
    s_face.faces += kept + old;
    s_face.old += old;
    s_face.polys += s_ntris;
    s_face.half += found != polys || (!old && found != s_ntris);
    if (n == 1 && old) { /* as with 0 */
      static FaceTri was[256];
      memcpy(was, s_tris, sizeof was);
      g_sky_cut = NULL;
      answers();
      g_sky_cut = cut;
      s_face.table += s_ntris && memcmp(was, s_tris, s_ntris * sizeof *was) != 0;
    }
    psx_vcache_frame_use(NULL);
    s_face.behind += n == 1 && d[0].behind && kept;
    if (n == 1 && s_ntris && !d[0].wild && (kept == 1 || g_sky_cut_mutant == 26) && d[0].nclip >= 3)
      face_check(&d[0], i);
  }
}

int main(int argc, char **argv) {
  SkyCut *cut;
  PsxVcacheDeriveHook table;
  char line[640];
  int i, bad = 0;
  if (argc > 2 && !strcmp(argv[1], "-m"))
    g_sky_cut_mutant = atoi(argv[2]);
  if (geometry())
    return 1;
  if (g_sky_cut_mutant == 38 || g_sky_cut_mutant == 39)
    return 0;
  start();
  g_psyxRtpDeriveHook = derive;
  psx_sky_cut_set(1);
  cut = g_sky_cut;
  if (!cut)
    return printf("sky cut env FAIL: no context\n"), 1;
  for (i = 0; i < (g_sky_cut_mutant && g_sky_cut_mutant < 17 ? 40 : 400); i++) { /* (17 and 19 show in few draws) */
    const int n = 1 + (i & 1);
    const unsigned own = cut->made.own_t;
    Portal p[2];
    int k;
    if (i % 20 == 0)
      make_sky();
    for (k = 0; k < n; k++) {
      p[k].fog = rnd(2);
      p[k].cx = 60 + rnd(400), p[k].cy = 30 + rnd(180), p[k].rx = 8 + rnd(150), p[k].ry = 8 + rnd(110);
    }
    g_sky_cut = NULL;
    draw(p, n, 0);
    g_sky_cut = cut;
    draw(p, n, 1);
    s_changed += memcmp(s_mem[0], s_mem[1], sizeof s_mem[0]) != 0 || s_nhands[0] != s_nhands[1] ||
                 memcmp(s_hands[0], s_hands[1], s_nhands[0] < sizeof s_hand / 4 ? s_nhands[0] * 4 : sizeof s_hand) != 0;
    if (s_nhand > s_most)
      s_most = s_nhand;
    for (k = 0; k < n; k++)
      check(&p[k], g_nd.id, cut->made.own_t != own);
    cuts();
    s_draws++;
    nd_list_linked();
  }
  s_left = cut->made.full;
  psx_vcache_enable(2);
  table = g_psyxRtpDeriveHook;
  if (g_sky_cut != cut || !table)
    return printf("sky cut env FAIL: no vertex table\n"), 1;
  if (argc > 2 && (!strcmp(argv[1], "--pal") || !strcmp(argv[1], "--seed"))) {
    s_face_seed = (unsigned)atoi(argv[2]);
    if (!strcmp(argv[1], "--pal")) {
      /* Reproduce the PAL picture triangles in the synthetic level. */
      g_Region = PSX_REGION_PAL;
      s_height = 256;
      SetGeomOffset(256, s_height / 2);
      for (i = 0; i < 6; i++)
        if (D_8006CB8C[i] >> 16)
          D_8006CB8C[i] = (D_8006CB8C[i] & 65535) | (unsigned)s_height << 16;
    }
  }
  if (!g_sky_cut_mutant || g_sky_cut_mutant > 21)
    faces(cut, table);
  psx_sky_cut_line(&cut->made, &cut->read, line, sizeof line);
  puts(line);
  printf("%u draws, %u polygons, %u sides, %u of them on the outline, at most %.4f pixels off it; in draws with a corner "
         "by the clipper's own pixel %u, at most %.4f inside and %.4f outside; depths at most %.6f apart, %.6f in those draws; %u "
         "corners more than 3 pixels from their pixel; %u cuts\n",
         s_draws, s_polys, s_sides, s_edge, s_worst_edge, s_own_edge, s_worst_in, s_worst_out, s_worst_depth,
         s_worst_own_depth, s_far, s_cuts);
  printf("faces: %u draws, %u faces of %u polygons, %u left to the table; at most %.4f pixels outside the outline (draw %d)\n",
         s_face.draws, s_face.faces, s_face.polys, s_face.old, s_face.most_out, s_face.out_at);
  printf("%u draws with a face left to the table for a hole; ", s_face.holes);
  printf("of the %u looked at: %u seen from the back, %u cut by two of the picture's borders or more, %u in 16:9\n",
         s_face.k[0].n + s_face.k[1].n, s_face.back, s_face.borders, s_face.wide);
  for (i = 0; i < 2; i++)
    printf("faces %s %d pixels wide: %u, %u of them open over 3 pixels deep, at most %.4f (draw %d); %u open sides\n",
           i ? "under" : "at least", THIN, s_face.k[i].n, s_face.k[i].open, s_face.k[i].most, s_face.k[i].at, s_face.k[i].side);
#define CHECK(ok, ...)                                                         \
  do {                                                                         \
    if (!(ok)) {                                                               \
      printf("sky cut env FAIL: ");                                            \
      printf(__VA_ARGS__);                                                     \
      putchar('\n');                                                           \
      bad = 1;                                                                 \
    }                                                                          \
  } while (0)
  CHECK(s_polys > (g_sky_cut_mutant ? 500u : 5000u) && cut->made.cuts > 1000, "too few polygons to say anything");
  CHECK(s_most < sizeof s_hand / 4, "the test has no room for %u words of hand-overs", s_most);
  CHECK(!s_changed, "%u draws' memory or hand-overs aren't as with 0", s_changed);
  CHECK(!s_left && !cut->made.odd, "%u polygons left out, %u of them not the clipper's", s_left, cut->made.odd);
  CHECK(!s_lost, "%u polygons not in the list", s_lost);
  CHECK(s_edge > (g_sky_cut_mutant ? 100u : 5000u), "only %u sides on the outline", s_edge);
  CHECK(!s_open, "%u sides without a neighbour or the outline", s_open);
  CHECK(!s_notch, "%u of %u sides over 2 pixels inside the outline, in draws with a corner by the clipper's pixel", s_notch,
        s_own_edge);
  CHECK(s_worst_out < 2, "a side %.4f pixels outside the outline", s_worst_out);
  CHECK(s_cuts == cut->made.cuts && !s_outside, "%u of %u cuts (%u kept) don't start inside the line", s_outside, s_cuts,
        cut->made.cuts);
  CHECK(!s_model, "%u of %u cuts aren't as clip.h has them", s_model, s_cuts);
  CHECK(!s_depth, "%u corners at another depth than the sky's there", s_depth);
  if (!g_sky_cut_mutant || g_sky_cut_mutant > 21) {
    CHECK(s_face.faces > (g_sky_cut_mutant ? 100u : 1000u) && s_face.old > (g_sky_cut_mutant ? 10u : 100u),
          "too few faces to say anything");
    if (!g_sky_cut_mutant)
      CHECK(s_face.back > 500 && s_face.back < 1800 && s_face.borders > 100 && s_face.wide > 500,
            "faces: hardly any from the back, or in a corner of the picture, or in 16:9");
    CHECK(!s_face.changed, "faces: %u draws' memory or hand-overs aren't as with 0", s_face.changed);
    CHECK(!s_face.half, "faces: %u draws with a face not all in the list or all in the table", s_face.half);
    CHECK(!s_face.behind, "faces: %u with a point behind the eye in the list", s_face.behind);
    CHECK(!s_face.table, "faces: %u left to the table aren't as with 0", s_face.table);
    CHECK(!s_face.out, "faces: %u corners outside the outline, at most %.4f pixels", s_face.out, s_face.most_out);
    CHECK(!s_face.k[0].open, "faces: %u open more than 3 pixels deep, at most %.4f (draw %d)", s_face.k[0].open,
          s_face.k[0].most, s_face.k[0].at);
    CHECK(s_face.k[1].most < 7, "faces: a thin one open %.4f pixels deep (draw %d)", s_face.k[1].most, s_face.k[1].at);
    CHECK(s_face.holes * 25 < s_face.draws, "faces: %u draws with one left to the table for a hole", s_face.holes);
    CHECK(!s_face.k[0].side, "faces: %u sides without a neighbour or the outline", s_face.k[0].side);
  }
  printf("sky cut env: %s\n", bad ? "FAILED" : "ok");
  return bad;
}
