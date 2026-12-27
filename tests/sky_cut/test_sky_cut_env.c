/* A portal's sky, its corners at their own places (#381), through the game's own
 * clipper: func_8004F4BC and func_80050240 (src/game/sky_clip_hand.c) draw a sky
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
 *   test_sky_cut_env [-m MUTANT] */
#include "clip.h"
#include "mips2c_rt.h"
#include "native_draw.h"
#include "psx_arena.h"
#include "psx_mem.h"
#include "psx_sky_cut.h"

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

int main(int argc, char **argv) {
  SkyCut *cut;
  char line[600];
  int i, bad = 0;
  if (argc > 2 && !strcmp(argv[1], "-m"))
    g_sky_cut_mutant = atoi(argv[2]);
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
  psx_sky_cut_line(&cut->made, &cut->read, line, sizeof line);
  puts(line);
  printf("%u draws, %u polygons, %u sides, %u of them on the outline, at most %.4f pixels off it; in draws with a corner "
         "by the clipper's own pixel %u, at most %.4f inside and %.4f outside; depths at most %.6f apart, %.6f in those draws; %u "
         "corners more than 3 pixels from their pixel; %u cuts\n",
         s_draws, s_polys, s_sides, s_edge, s_worst_edge, s_own_edge, s_worst_in, s_worst_out, s_worst_depth,
         s_worst_own_depth, s_far, s_cuts);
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
  printf("sky cut env: %s\n", bad ? "FAILED" : "ok");
  return bad;
}
