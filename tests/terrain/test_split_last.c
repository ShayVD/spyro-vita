/* The environment renderer's last list (env_hand.c SplitLast, #399): which of
 * a near primitive's pieces it leaves out, with the wobble fix on and off.
 *
 * Primitives are made from corners in the camera's space, projected with the
 * GTE's formula (its quotient stops just under 2, its places at +-1023), put
 * on the list and split by the game's code. The test follows it piece by
 * piece, knowing each piece's place in 3D, and holds against it:
 *   - the wobble fix on: a piece is left out if and only if the primitive's
 *     corners it is made of are all off one side;
 *   - and by geometry alone, no piece left out has a point in the picture;
 *   - the wobble fix off: the asm's rule, by the middles of the pixels.
 * Then the cases of the rule one by one, and the list at its limit.
 *
 * And near_split=1 (#400): the corners handed to the walk, against the points
 * in 3D; the pieces of the renderer's own list (those with a corner behind the
 * eye, and those the asm drops though they are in view), which take no place on
 * the game's and are what they are in the asm without room; and the primitive
 * buffer nearly full.
 *
 *   test_split_last [-n PRIMITIVES] [-m MUTANT]     (env_hand.c SPLIT_MUTANT) */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "mips2c_rt.h"
#include "native_draw.h"
#include "psx_arena.h"
#include "psx_gpu.h"
#include "psx_mem.h"
#include "psx_vcache.h"

int g_split_mutant;
u32 split_last_test(u32 fp, u32 ot, u32 n);
u16 *split_last_off(u32 *max);
void split_near_begin(void);
int split_near_piece(u32 fp, int small, u32 eye);
int split_near_seen(u32 fp, const float (*at)[3], u32 n, u32 w3);
int split_env_full(u32 fp);
int split_near_queue(u32 fp);
u32 split_near_end(void);
u32 split_near_test(u32 fp, u32 ot);
float (*split_near_at(void))[4][3];
u32 *split_near_eyes(u32 *max, u32 *n);
void split_near_grid(const s16 (*zxy)[3], u32 n, float (*at)[3]);

extern char D_8006FCF4[], D_8006D5C8[], D_8006D5E4[], D_80075780[];
extern int g_fast_render, g_native_draw;
extern P32F(uint32_t *) s1_scratch_relocs[];

#define ADDR(p) ((u32)(uintptr_t)P32_ENC(p))
enum { AT_PRIMS = 0x80100000u, AT_OT = 0x800F0000u }; /* overlay space, free here */
enum { H = 341, OFX = 256, OFY = 120, OUT = 0x28 };
enum { LEFT = 4, RIGHT = 8, TOP = 1, BOTTOM = 2 };

#if SPYRO_PSX_LAYOUT
typedef struct {
  uint32_t psx_addr;
  const void *image;
  uint32_t image_size, psx_span;
} PsxImage;
extern const PsxImage s1_psx_image[];
#endif

static int s_bad;

/* the draw distance's bound on the primitive buffer (lod.c), here an address: 0 none */
static u32 s_full_at;
int split_env_full(u32 fp) { return s_full_at && fp > s_full_at; }
static void fail(const char *what, int at, const char *more) { /* the first two of a kind */
  static const char *kind[24];
  static int n[24];
  int i = 0;
  s_bad++;
  while (i < 23 && kind[i] && strcmp(kind[i], what))
    i++;
  kind[i] = what;
  if (n[i]++ < 2)
    printf("split last FAIL: %s: %d%s\n", what, at, more);
}

/* ---- points ---- */

typedef struct {
  double p[3]; /* in the camera's space */
  int x, y;    /* the pixel */
  u32 uv;
  unsigned of; /* the primitive's corners it is made of, a bit each */
} Pt;

static int limit(double v, int lo, int hi) { return v < lo ? lo : v > hi ? hi : (int)__builtin_floor(v); }
static Pt corner(int x, int y, int z, int i) {
  Pt p = {{x, y, z}, 0, 0, 0, 1u << i};
  const double q = z <= 0 || 2 * z <= H ? 131071.0 / 65536 : (double)(((unsigned)H << 16) / (unsigned)z) / 65536;
  p.x = limit(OFX + x * q, -1024, 1023), p.y = limit(OFY + y * q, -1024, 1023);
  return p;
}
static Pt middle(const Pt *a, const Pt *b) {
  Pt m = {{(a->p[0] + b->p[0]) / 2, (a->p[1] + b->p[1]) / 2, (a->p[2] + b->p[2]) / 2}, 0, 0, 0, a->of | b->of};
  m.x = (a->x + b->x) >> 1, m.y = (a->y + b->y) >> 1;
  m.uv = (((a->uv & 0xFF00) + (b->uv & 0xFF00)) >> 1 & 0xFF00) | ((a->uv & 0xFF) + (b->uv & 0xFF)) >> 1;
  return m;
}
/* the asm's test of a pixel (ScreenFlags) */
static int sides(int x, int y) {
  return (y <= 0 || (y == 1 && x == 0) ? TOP : 0) | (y >= 256 ? BOTTOM : 0) | (x <= 0 ? LEFT : 0) | (x >= 512 ? RIGHT : 0);
}

/* Whether the triangle has a point in the picture, by cutting it with the
 * planes through the eye and the picture's edges, two pixels inside them. */
static int in_view(const Pt *t) {
  static const double pl[5][3] = {
      {H, 0, OFX - 2}, {-H, 0, 510 - OFX}, {0, H, OFY - 2}, {0, -H, 254 - OFY}, {0, 0, 1}};
  double v[2][12][3];
  int n = 3, i, k, a;
  for (i = 0; i < 3; i++)
    for (a = 0; a < 3; a++)
      v[0][i][a] = t[i].p[a];
  for (k = 0; k < 5 && n; k++) {
    double(*const in)[3] = v[k & 1], (*const out)[3] = v[~k & 1];
    int m = 0;
    for (i = 0; i < n; i++) {
      const double *const p = in[i], *const q = in[(i + 1) % n];
      const double dp = pl[k][0] * p[0] + pl[k][1] * p[1] + pl[k][2] * p[2] - (k == 4);
      const double dq = pl[k][0] * q[0] + pl[k][1] * q[1] + pl[k][2] * q[2] - (k == 4);
      if (dp >= 0) {
        for (a = 0; a < 3; a++)
          out[m][a] = p[a];
        m++;
      }
      if ((dp >= 0) != (dq >= 0)) {
        for (a = 0; a < 3; a++)
          out[m][a] = p[a] + (q[a] - p[a]) * dp / (dp - dq);
        m++;
      }
    }
    n = m;
  }
  return n > 0;
}

/* ---- a run ---- */

typedef struct {
  int n; /* 3 or 4 */
  Pt c[4];
  int off[4]; /* the sides the listed primitive's corners are off, of its first split */
} Prim;
typedef struct {
  unsigned pieces, kept, dropped, seen, again, twice, behind;
} Count;
static Count s_n;

static void hook(int how, unsigned sxy, unsigned a, unsigned b, int p, int q) {
  (void)how, (void)sxy, (void)a, (void)b, (void)p, (void)q;
}

enum { QUEUE = 6000 };
static Prim s_q[QUEUE];
static unsigned char s_depth[QUEUE];

/* The primitives s_q[0..n) on the list, split. *left: the pieces of the first
 * primitive's first split left out, a bit each in the table's order. */
static void run(int n, int wobble_fix, unsigned *left) {
  u32 *const list = (u32 *)(D_8006FCF4 + 0x2000), *const ot = PSX_ARENA(AT_OT);
  u32 prim = ADDR(PSX_ARENA(AT_PRIMS)), at, end;
  int i, k, q = n;
  char say[160];
  ot[0] = ot[1] = 0;
  for (i = 0; i < n; i++) {
    u32 *const w = P32_DEC(prim);
    const Prim *const s = &s_q[i];
    memset(w, 0, 0x34);
    w[0] = (u32)(s->n == 4 ? 0xC : 9) << 24;
    for (k = 0; k < s->n; k++) {
      w[1 + k * 3] = k ? 0 : s->n == 4 ? 0x3C000000u : 0x34000000u;
      w[2 + k * 3] = (u32)(s->c[k].x & 0xFFFF) | (u32)s->c[k].y << 16;
      w[3 + k * 3] = s->c[k].uv;
    }
    list[i] = prim;
    if (i) { /* after the last one, in one slot */
      u32 *const t = P32_DEC(ot[0]);
      *t = (*t & 0xFF000000u) | (prim & 0xFFFFFFu);
    } else
      ot[1] = prim;
    ot[0] = prim;
    s_depth[i] = 0;
    prim += 0x34;
  }
  g_psyxRtpDeriveHook = wobble_fix ? hook : NULL;
  at = prim;
  end = split_last_test(prim, ADDR(ot), (u32)n);
  if (left)
    *left = 0;
  for (i = 0; i < q; i++) {
    const Prim s = s_q[i];
    const u32 *t = (const u32 *)(s.n == 4 ? D_8006D5E4 : D_8006D5C8);
    const int pieces = s.n == 4 ? 12 : 7;
    static const signed char e4[9][2] = {{0, -1}, {0, 1}, {1, -1}, {0, 2}, {1, 2}, {1, 3}, {2, -1}, {2, 3}, {3, -1}};
    static const signed char e3[6][2] = {{0, -1}, {0, 1}, {1, -1}, {0, 2}, {1, 2}, {2, -1}};
    Pt g[9];
    s_n.twice += s_depth[i] >= 2;
    for (k = 0; k < (s.n == 4 ? 9 : 6); k++) {
      const signed char *const e = s.n == 4 ? e4[k] : e3[k];
      g[k] = e[1] < 0 ? s.c[(int)e[0]] : middle(&s.c[(int)e[0]], &s.c[(int)e[1]]);
    }
    for (k = 0; k < pieces; k++) {
      const u32 *const w = P32_DEC(at);
      Prim c = {3, {g[t[k] >> 28], g[t[k] >> 20 & 15], g[t[k] >> 12 & 15]}, {s.off[0], s.off[1], s.off[2], s.off[3]}};
      const unsigned of = c.c[0].of | c.c[1].of | c.c[2].of;
      int v, there = at < end, all = 15, px, big = 0, behind = 0;
      for (v = 0; v < 3; v++) {
        const Pt *const a = &c.c[v], *const b = &c.c[(v + 1) % 3];
        there = there && w[2 + v * 3] == ((u32)(a->x & 0xFFFF) | (u32)a->y << 16) && (w[3 + v * 3] & 0xFFFF) == a->uv;
        big |= __builtin_abs(a->y - b->y) >= 0x200 || __builtin_abs(a->x - b->x) >= 0x400;
        behind |= a->p[2] <= 0;
      }
      for (v = 0; v < 4; v++)
        if (of >> v & 1)
          all &= s.off[v];
      px = sides(c.c[0].x, c.c[0].y) & sides(c.c[1].x, c.c[1].y) & sides(c.c[2].x, c.c[2].y);
      s_n.pieces++, s_n.behind += behind;
      snprintf(say, sizeof say, " (piece %d of %d,%d %d,%d %d,%d%s)", k, c.c[0].x, c.c[0].y, c.c[1].x, c.c[1].y,
               c.c[2].x, c.c[2].y, s_depth[i] ? ", queued again" : "");
      if (!there) {
        s_n.dropped++;
        if (left && !i)
          *left |= 1u << k;
        if (wobble_fix && in_view(c.c))
          fail(s_depth[i] ? "queued again: a piece in view left out" : behind ? "behind the camera: a piece in view left out"
                                                                             : "a piece in view left out", i, say);
        if (wobble_fix ? !all : !px)
          fail(wobble_fix ? "a piece left out whose corners aren't off one side" : "wobble fix off: not the asm's rule", i, say);
        continue;
      }
      s_n.kept++, s_n.seen += wobble_fix && px && in_view(c.c);
      if (wobble_fix ? all : px)
        fail(wobble_fix ? "a piece kept that is off one side" : "wobble fix off: not the asm's rule", i, say);
      at += OUT;
      if (!(t[k] & 1) && big && q < QUEUE) {
        s_depth[q] = (unsigned char)(s_depth[i] + 1);
        s_n.again++;
        s_q[q++] = c;
      }
    }
  }
  if (at != end)
    fail("the list's end", (int)(end - at), " bytes too many");
}

static void prim(Prim *s, int n) {
  int k;
  s->n = n;
  for (k = 0; k < n; k++) {
    s->c[k].uv = (u32)(0x1008 + k * 0x3010);
    s->off[k] = sides(s->c[k].x, s->c[k].y);
  }
}

static uint32_t s_seed = 399;
static int rnd(int n) {
  s_seed = s_seed * 1103515245u + 12345u;
  return (int)((s_seed >> 8) % (uint32_t)n);
}

/* ---- the rule's cases: a triangle at depth 341 (a pixel a unit), its pieces
 * in the table's order: 0 the one at corner 0, 1 the middle one, 2 at corner
 * 1, 3 at corner 2, then the lines along the edges (both corners and the
 * middle, against gaps to the neighbours): 4 0-1, 5 1-2, 6 2-0 ---- */

static void one(const char *what, int x0, int y0, int x1, int y1, int x2, int y2, unsigned on, unsigned off) {
  const int xy[3][2] = {{x0, y0}, {x1, y1}, {x2, y2}};
  int f, k;
  for (f = 0; f < 2; f++) {
    unsigned left;
    char say[80];
    for (k = 0; k < 3; k++)
      s_q[0].c[k] = corner(xy[k][0] - OFX, xy[k][1] - OFY, H, k);
    prim(&s_q[0], 3);
    run(1, f, &left);
    snprintf(say, sizeof say, " pieces left out (bits), not 0x%X, wobble fix %s", f ? on : off, f ? "on" : "off");
    if (left != (f ? on : off))
      fail(what, (int)left, say);
  }
}

static void cases(void) {
  one("all in the picture", 20, 20, 400, 30, 40, 200, 0, 0);
  one("all off the left", -600, 20, -100, 30, -90, 200, 0x7F, 0x7F);
  /* 0-1's and 0-2's middles are off the left as corner 0 is, 1 and 2 in view:
   * the asm drops the piece at 0 */
  one("one end off", -600, 100, 300, 100, 300, 180, 0, 0x01);
  /* 0, 1 and all three middles off the left: only the line 0-1 is sure to be
   * out of view, the asm leaves the piece at 2 and the lines to it */
  one("both ends off", -600, 100, -500, 200, 300, 150, 0x10, 0x17);
  /* 0 off the left, 1 and 2 off the top, 0-1's and 0-2's middles off both:
   * only the line 1-2 is, the asm leaves the lines from 0 */
  one("ends off different sides", -600, 100, 100, -600, 140, -600, 0x20, 0x2F);
}

/* The list full to its last word: a piece queued there keeps its corners'
 * sides, one past it has none kept (and counts as on the screen). */
static void at_limit(void) {
  u32 max, i;
  u16 *const off = split_last_off(&max);
  int k, over;
  for (over = 0; over < 2; over++) {
    const u32 n = max - 4 + (u32)over * 3; /* the first one queues four */
    for (i = 0; i < 8; i++)
      off[max + i] = 0xA5A5;
    off[max - 1] = 0xFFFF;
    for (i = 0; i < n; i++) {
      s_q[i].c[0] = corner(i ? 10 : 900 - OFX, i ? 10 : -900 - OFY, H, 0);
      s_q[i].c[1] = corner(i ? 20 : -900 - OFX, i ? 10 : 100 - OFY, H, 1);
      s_q[i].c[2] = corner(i ? 10 : 900 - OFX, i ? 20 : 900 - OFY, H, 2);
      prim(&s_q[i], 3);
    }
    if (!over)
      run((int)n, 1, NULL);
    else { /* past the end the pieces kept are more than the rule's: only the memory, and that it ends */
      u32 *const list = (u32 *)(D_8006FCF4 + 0x2000), *const ot = PSX_ARENA(AT_OT);
      u32 keep[64], p = ADDR(PSX_ARENA(AT_PRIMS));
      memcpy(keep, list + max, sizeof keep);
      run(1, 1, NULL); /* the first primitive's words again, then the list by hand */
      for (i = 0; i < n; i++) {
        u32 *const w = P32_DEC(p + i * 0x34);
        memset(w, 0, 0x34);
        w[0] = 9u << 24 | (i + 1 < n ? (p + (i + 1) * 0x34) & 0xFFFFFFu : 0);
        for (k = 0; k < 3; k++) {
          w[1 + k * 3] = k ? 0 : 0x34000000u;
          w[2 + k * 3] = (u32)(s_q[i].c[k].x & 0xFFFF) | (u32)s_q[i].c[k].y << 16;
        }
        list[i] = p + i * 0x34;
      }
      ot[1] = p, ot[0] = p + (n - 1) * 0x34;
      split_last_test(p + n * 0x34, ADDR(ot), n);
      memcpy(list + max, keep, sizeof keep);
    }
    if (off[max - 1] == 0xFFFF)
      fail("limit: the last word's piece has no sides kept", (int)max, " words");
    for (i = 0; i < 8; i++)
      if (off[max + i] != 0xA5A5) {
        fail("limit: written past the end", (int)i, " words on");
        break;
      }
  }
}

/* ---- #400: near_split=1 ---- */

enum { POOL = 262144 };
static u32 s_pool[POOL + 16];
static struct {
  unsigned main, eye, whole, dropped, unnamed, corners, behind, plane, again;
} s_near_n;

static void near_start(u32 words) { /* a pool with room for so many words */
  static const s16 r[9] = {4096, 0, 0, 0, 4096, 0, 0, 0, 4096};
  static u32 serial;
  CTC2((u16)r[0], 0);
  CTC2((u16)r[3] | 0u, 1);
  CTC2((u16)r[4], 2);
  CTC2(0u, 3);
  CTC2((u16)r[8], 4);
  CTC2(0u, 5);
  CTC2(0u, 6);
  CTC2(0u, 7);
  CTC2((u32)OFX << 16, 24);
  CTC2((u32)OFY << 16, 25);
  CTC2((u32)H, 26);
  memset(g_nd_side, 0, sizeof(NdSide) * ND_SIDE_N);
  serial++;
  g_nd.base = g_nd.wp = s_pool;
  g_nd.lim = s_pool + words;
  g_nd.id = ND_MAGIC | (serial & ND_SERIAL);
  g_nd.key = g_nd.id << 21;
  g_nd.on = 1;
  split_near_begin();
}

/* a corner's packet words are s->c's; the list's place at gets the 3D points */
static u32 near_packet(u32 prim, const Prim *s, u32 next) {
  u32 *const w = P32_DEC(prim);
  int k;
  memset(w, 0, 0x34);
  w[0] = (u32)(s->n == 4 ? 0xC : 9) << 24 | (next & 0xFFFFFF);
  for (k = 0; k < s->n; k++) {
    w[1 + k * 3] = k ? 0 : s->n == 4 ? 0x3C000000u : 0x34000000u;
    w[2 + k * 3] = (u32)(s->c[k].x & 0xFFFF) | (u32)s->c[k].y << 16;
    w[3 + k * 3] = s->c[k].uv;
  }
  return prim + 0x34;
}
static void near_corners(int at, const Prim *s) {
  int k, a;
  for (k = 0; k < s->n; k++)
    for (a = 0; a < 3; a++)
      split_near_at()[at][k][a] = (float)s->c[k].p[a];
}

/* The walk's answer for the record at r: 1 handed over, each corner its place in 3D */
static int near_answer(const u32 *r, const Pt *c, int i, const char *say) {
  GrVertex v[3];
  VCacheVert side[3];
  short *xy[3];
  int k;
  memset(v, 0, sizeof v);
  memset(side, 0, sizeof side);
  for (k = 0; k < 3; k++)
    xy[k] = (short *)&r[3 + k * 3];
  psx_vcache_poly(v, xy, 3, side);
  for (k = 0; k < 3; k++) {
    const double w = side[k].w, z = c[k].p[2], tol = 0.05 + 1e-5 * (fabs(c[k].p[0]) + fabs(c[k].p[1]) + fabs(z) * 4);
    const double x = (c[k].x + 0.5 + side[k].dx - OFX) * w / H, y = (c[k].y + 0.5 + side[k].dy - OFY) * w / H;
    uint32_t ref;
    memcpy(&ref, &v[k].tcx, sizeof ref);
    if ((ref & ~VREF_CLAMP) != (VREF_POLY | VREF_PERSP))
      return 0;
    if (z < 0 && !(ref & VREF_CLAMP))
      fail("near: a corner behind the eye on its pixel without subpixel", i, say);
    if (fabs(z) < 1e-3 ? !(fabs(w) > 9e-4 && fabs(w) < 1.1e-3) : fabs(w - z) > tol)
      fail("near: a corner's depth", i, say);
    else if (!(fabs(x - c[k].p[0]) < tol && fabs(y - c[k].p[1]) < tol))
      fail("near: a corner's place", i, say);
    s_near_n.corners++, s_near_n.behind += z < 0, s_near_n.plane += z == 0;
  }
  return 1;
}

/* Other draws' part of the set (handover=4) before this one's: so many ranges, with so many entries in all */
static struct {
  u32 ranges, verts;
} s_others;
static void near_others(void) {
  u32 i, first;
  for (i = 0; i < s_others.ranges; i++) {
    VcHand *const h = psx_vc_hand_begin(g_nd.base, (size_t)(g_nd.lim - g_nd.base) * sizeof(u32), g_nd.wp,
                                        i ? 0 : s_others.verts, 0, 0, &first);
    if (!h) {
      fail("near: no room for the other draws", (int)i, "");
      return;
    }
    g_nd.wp += VC_HAND_HEAD;
    psx_vc_hand_end(h, g_nd.wp, 0);
  }
}

/* n primitives on the game's list, then m of the small ones with a corner
 * behind the eye, as the 4x4 pass leaves them: linked in one slot, split.
 * room: every one of them is to be handed over; 0: from the first without on
 * none, which `none` counts. */
static void near_run(int n, int m, u32 words, int room) {
  u32 *const ot = PSX_ARENA(AT_OT);
  u32 prim = ADDR(PSX_ARENA(AT_PRIMS)), at, end, len, tags[64], eye0 = 0;
  int i, k, q = n, lost = 0;
  char say[160];
  near_start(words);
  near_others();
  for (i = 0; i < n + m; i++) {
    const u32 p = prim;
    int place;
    prim = near_packet(p, &s_q[i], i + 1 < n + m ? p + 0x34 : 0);
    place = i < n ? split_near_queue(p) : split_near_piece(p, 1, (i - n) & 1 ? 0x34 : 1); /* every other: one the asm drops */
    if (place < 0) {
      fail("near: no place in the list", i, "");
      return;
    }
    near_corners(place, &s_q[i]);
    if (i == n)
      eye0 = p;
    if (i >= n && i - n < 64)
      tags[i - n] = *(u32 *)P32_DEC(p);
    s_depth[i] = 0;
  }
  len = split_near_end();
  if (len != (u32)n)
    fail("near: a piece the asm doesn't queue is on the game's list", (int)len, " words");
  ot[1] = ADDR(PSX_ARENA(AT_PRIMS)), ot[0] = prim - 0x34;
  g_psyxRtpDeriveHook = hook;
  at = prim;
  end = split_near_test(prim, ADDR(ot));
  for (i = 0; i < q; i++) { /* the game's list, as run() */
    const Prim s = s_q[i < n ? i : i + m];
    const u32 *t = (const u32 *)(s.n == 4 ? D_8006D5E4 : D_8006D5C8);
    static const signed char e4[9][2] = {{0, -1}, {0, 1}, {1, -1}, {0, 2}, {1, 2}, {1, 3}, {2, -1}, {2, 3}, {3, -1}};
    static const signed char e3[6][2] = {{0, -1}, {0, 1}, {1, -1}, {0, 2}, {1, 2}, {2, -1}};
    int named = 0, not = 0;
    Pt g[9];
    s_near_n.again += i >= n;
    for (k = 0; k < (s.n == 4 ? 9 : 6); k++) {
      const signed char *const e = s.n == 4 ? e4[k] : e3[k];
      g[k] = e[1] < 0 ? s.c[(int)e[0]] : middle(&s.c[(int)e[0]], &s.c[(int)e[1]]);
    }
    for (k = 0; k < (s.n == 4 ? 12 : 7); k++) {
      const u32 *const w = P32_DEC(at);
      const int mark = at < end && w[0] >> 24 == 2 && w[1] == g_nd.id;
      const u32 *const r = mark ? g_nd.base + w[2] : w - 1; /* (r + 1: as the packet's words) */
      const Prim c = {3, {g[t[k] >> 28], g[t[k] >> 20 & 15], g[t[k] >> 12 & 15]}, {s.off[0], s.off[1], s.off[2], s.off[3]}};
      int v, there = at < end, big = 0;
      for (v = 0; v < 3; v++) {
        const Pt *const a = &c.c[v], *const b = &c.c[(v + 1) % 3];
        there = there && r[3 + v * 3] == ((u32)(a->x & 0xFFFF) | (u32)a->y << 16) && (r[4 + v * 3] & 0xFFFF) == a->uv;
        big |= __builtin_abs(a->y - b->y) >= 0x200 || __builtin_abs(a->x - b->x) >= 0x400;
      }
      if (!there)
        continue;
      at += OUT;
      snprintf(say, sizeof say, " (piece %d)", k);
      if (!(t[k] & 1) && big) {
        if (q + m < QUEUE)
          s_q[q++ + m] = c;
      } else if (mark && near_answer(r, c.c, i, say))
        named++;
      else
        not++;
    }
    if (named && not)
      fail("near: a primitive handed over in part", i, "");
    if (named && lost)
      fail("near: handed over after one without room", i, "");
    if (not)
      lost = 1, s_near_n.unnamed++;
    s_near_n.main += named != 0;
  }
  if (at != end)
    fail("near: primitive memory taken by the pieces the asm doesn't split", (int)(end - at), " bytes");
  for (i = 0; i < m; i++) { /* the others: whole, or a marker with the pieces' records */
    const u32 p = eye0 + (u32)i * 0x34;
    const Prim *const s = &s_q[n + i];
    const u32 *const w = P32_DEC(p), *t = (const u32 *)(s->n == 4 ? D_8006D5E4 : D_8006D5C8);
    static const signed char e4[9][2] = {{0, -1}, {0, 1}, {1, -1}, {0, 2}, {1, 2}, {1, 3}, {2, -1}, {2, 3}, {3, -1}};
    static const signed char e3[6][2] = {{0, -1}, {0, 1}, {1, -1}, {0, 2}, {1, 2}, {2, -1}};
    u32 rec;
    Pt g[9];
    if ((w[0] & 0xFFFFFF) != (tags[i & 63] & 0xFFFFFF) && i < 64)
      fail("near: the slot's chain broken", i, "");
    if (i & 1 && !room && !lost && !(w[0] >> 24)) /* the first without room, unless none of its pieces is in view */
      for (k = 0; k < s->n; k++)
        lost |= !s->off[k];
    if (i & 1 && lost) { /* dropped, as the asm does: only its length is 0 */
      u32 keep[13];
      s_near_n.dropped++;
      memcpy(keep, w, sizeof keep);
      near_packet(p, s, keep[0]);
      if (keep[0] >> 24 || memcmp(keep + 1, w + 1, s->n == 4 ? 48 : 36))
        fail("near: a piece the asm drops isn't dropped without room", i, "");
      continue;
    }
    if (w[0] >> 24 > 2) { /* whole */
      u32 keep[13];
      s_near_n.whole++, lost = 1;
      memcpy(keep, w, sizeof keep);
      near_packet(p, s, keep[0]);
      if (memcmp(keep, w, s->n == 4 ? 52 : 40))
        fail("near: a piece without room isn't as it was", i, "");
      continue;
    }
    if (lost)
      fail("near: split after one without room", i, "");
    s_near_n.eye++;
    for (k = 0; k < (s->n == 4 ? 9 : 6); k++) {
      const signed char *const e = s->n == 4 ? e4[k] : e3[k];
      g[k] = e[1] < 0 ? s->c[(int)e[0]] : middle(&s->c[(int)e[0]], &s->c[(int)e[1]]);
    }
    rec = w[0] >> 24 == 2 ? w[2] : ND_END;
    for (k = 0; k < (s->n == 4 ? 12 : 7); k++) {
      const Pt c[3] = {g[t[k] >> 28], g[t[k] >> 20 & 15], g[t[k] >> 12 & 15]};
      const unsigned of = c[0].of | c[1].of | c[2].of;
      const u32 *const r = rec != ND_END ? g_nd.base + rec : NULL;
      int v, there = r != NULL, all = 15;
      for (v = 0; v < 3; v++)
        there = there && r[3 + v * 3] == ((u32)(c[v].x & 0xFFFF) | (u32)c[v].y << 16) && (r[4 + v * 3] & 0xFFFF) == c[v].uv;
      for (v = 0; v < 4; v++)
        if (of >> v & 1)
          all &= s->off[v];
      snprintf(say, sizeof say, " (behind the eye, piece %d)", k);
      if (!there) {
        if (!all)
          fail("near: a piece left out whose corners aren't off one side", i, say);
        continue;
      }
      if (all)
        fail("near: a piece kept that is off one side", i, say);
      if (!near_answer(r, c, i, say))
        fail("near: a piece behind the eye not handed over", i, say);
      rec = r[0];
    }
    if (rec != ND_END)
      fail("near: records left over", i, "");
  }
  if (room && lost)
    fail("near: no room where there is some", n, "");
  if (!room && !lost)
    fail("near: room where there is none", n, "");
  if (g_nd.wp > g_nd.lim + ND_MAXW)
    fail("near: past the pool's end", (int)(g_nd.wp - g_nd.lim), " words");
  g_nd.on = 0;
}

static void near_prim(Prim *s, int quad, int eye) {
  const int w = eye ? 200 : 3000;
  int k, base[3];
  base[0] = rnd(400) - 200, base[1] = rnd(300) - 150, base[2] = eye ? rnd(120) : rnd(900) - 100;
  for (;;) {
    int front = 0, behind = 0, big = 0;
    for (k = 0; k < 3 + quad; k++) {
      const int z = base[2] + rnd(w) - w / 3;
      s->c[k] = corner(base[0] + rnd(w) - w / 2, base[1] + rnd(w) - w / 2, rnd(12) ? z : 0, k);
      front += s->c[k].p[2] > 0, behind += s->c[k].p[2] <= 0;
    }
    for (k = 0; k < 3 + quad; k++)
      big |= __builtin_abs(s->c[k].x - s->c[(k + 1) % (3 + quad)].x) >= 0x400 ||
             __builtin_abs(s->c[k].y - s->c[(k + 1) % (3 + quad)].y) >= 0x200 ||
             __builtin_abs(s->c[0].x - s->c[2].x) >= 0x400 || __builtin_abs(s->c[0].y - s->c[2].y) >= 0x200;
    if (front && (!eye || (behind && !big)))
      break;
  }
  prim(s, 3 + quad);
}

/* What of a piece is in view, from points all over it: 0 nothing, 1 its front (wound as the GTE's
 * positive area), -1 its back. A corner's 3D place is all this knows. */
static int near_view(const float p[3][3]) {
  enum { N = 48 };
  int a, b, k, c;
  for (a = 0; a <= N; a++)
    for (b = 0; a + b <= N; b++) {
      const double f[3] = {(double)a / N, (double)b / N, (double)(N - a - b) / N}, e = 1.0 / 4096;
      double q[3][2];
      for (k = 0; k < 3; k++) { /* the point, and two beside it, along the piece's edges */
        double v[3];
        for (c = 0; c < 3; c++)
          v[c] = p[0][c] * f[0] + p[1][c] * f[1] + p[2][c] * f[2] + (k ? (p[k][c] - p[0][c]) * e : 0);
        if (v[2] < 1)
          break;
        q[k][0] = OFX + v[0] * H / v[2], q[k][1] = OFY + v[1] * H / v[2];
      }
      if (k == 3 && q[0][0] > 1 && q[0][0] < 511 && q[0][1] > 1 && q[0][1] < 255) {
        const double area = (q[1][0] - q[0][0]) * (q[2][1] - q[0][1]) - (q[2][0] - q[0][0]) * (q[1][1] - q[0][1]);
        if (fabs(area) > 1e-7)
          return area > 0 ? 1 : -1;
      }
    }
  return 0;
}

/* The pieces the asm drops: taken back when they show their front, never their back */
static void near_seen(int n) {
  const u32 at = ADDR(PSX_ARENA(AT_PRIMS));
  unsigned seen = 0, back = 0, out = 0, none = 0, behind = 0, edge = 0;
  int i, k, c;
  near_start(1000);
  for (i = 0; i < n; i++) {
    const int quad = rnd(3) == 0, w3 = (int[]){0, 2, 4, 6}[rnd(4)], wide = rnd(2) ? 300 : 3000;
    float p[4][3], h[3][3];
    int base[3], v[2] = {0, 0}, got, eye = 0, f;
    base[0] = rnd(400) - 200, base[1] = rnd(300) - 150, base[2] = rnd(300) - 100;
    for (k = 0; k < 3; k++) {
      p[k][0] = (float)(base[0] + rnd(wide) - wide / 2), p[k][1] = (float)(base[1] + rnd(wide) - wide / 2);
      p[k][2] = (float)(base[2] + rnd(wide) - wide / 3), eye += p[k][2] <= 0;
    }
    for (c = 0; c < 3; c++) /* a quad's corners: 0 1, 2 3; in one plane */
      p[3][c] = p[1][c] + p[2][c] - p[0][c];
    v[0] = near_view(p);
    if (quad) {
      memcpy(h[0], p[3], sizeof h[0]), memcpy(h[1], p[2], sizeof h[0]), memcpy(h[2], p[1], sizeof h[0]);
      v[1] = near_view(h);
    }
    *(u32 *)D_80075780 = at + 0x34 + 0xB000; /* just room for it, and what is left alone */
    got = split_near_seen(at, p, quad ? 4 : 3, (u32)w3);
    if (got) { /* the primitive buffer nearly full: dropped, as the asm does */
      static const u32 less[3] = {4, 0xB000 + 0x34, 0xB000 + 0x38};
      edge++;
      for (k = 0; k < 3; k++) {
        *(u32 *)D_80075780 = at + 0x34 + 0xB000 - less[k];
        if (split_near_seen(at, p, quad ? 4 : 3, (u32)w3))
          fail("near: a piece taken back with the primitive buffer nearly full", i, "");
      }
    }
    f = w3 & 2 ? -1 : 1;
    if (!v[0] && !v[1])
      none++, out += !got;
    else if (w3 & 4 || v[0] == f || v[1] == f) {
      seen++, behind += eye > 0;
      if (!got)
        fail("near: a piece in view not seen", i, quad ? " (quad)" : "");
    } else {
      back++;
      if (got)
        fail("near: a piece seen from behind", i, quad ? " (quad)" : "");
    }
  }
  g_nd.on = 0;
  printf("split last near: of the pieces the asm may drop %u in view (%u with a corner behind the eye), %u from behind, "
         "%u of %u out of view told so; %u at the buffer's edge\n", seen, behind, back, out, none, edge);
  if (!behind || !back || !out || !edge)
    fail("near: too few of a kind to say anything", 0, "");
}

/* Six triangles of the game's list, then `back` pieces taken back, with the draw
 * distance's bound three of the six on: how many of the six are split */
static int near_cut(int back) {
  const u32 first = ADDR(PSX_ARENA(AT_PRIMS));
  u32 *const ot = PSX_ARENA(AT_OT);
  u32 p = first;
  int i, k, cut = 0;
  near_start(POOL - 64);
  for (i = 0; i < 6 + back; i++) {
    const int y = i < 6 ? 20 : 30;
    int at;
    for (k = 0; k < 3; k++)
      s_q[i].c[k] = corner(k == 1 ? y : -y, k == 2 ? y : -y, H, k);
    prim(&s_q[i], 3);
    near_packet(p, &s_q[i], p + 0x34);
    at = i < 6 ? split_near_queue(p) : split_near_piece(p, 1, 0x34);
    if (at < 0) {
      fail("near: no place in the list", i, " (cut)");
      return 0;
    }
    near_corners(at, &s_q[i]);
    p += 0x34;
  }
  ot[1] = first, ot[0] = p - 0x34;
  g_psyxRtpDeriveHook = hook;
  /* (their 7 pieces each from the first piece's address on; the bound doesn't see the taken back's bytes) */
  s_full_at = first + 6 * 0x34 + 3 * 7 * OUT;
  split_near_test(p, ADDR(ot));
  s_full_at = 0;
  for (i = 0; i < 6; i++)
    cut += (*(u32 *)P32_DEC(first + (u32)i * 0x34) >> 24) < 9;
  for (i = 6; i < 6 + back; i++)
    if ((*(u32 *)P32_DEC(first + (u32)i * 0x34) >> 24) != 2)
      fail("near: a piece taken back isn't split after the bound", i, "");
  g_nd.on = 0;
  return cut;
}

static void near_cases(int n) {
  u32 max, eyes, i, *eye;
  int k;
  psx_vcache_set_near_split(1);
  psx_vcache_enable(2);
  g_native_draw = 1;
  { /* the grid's points: small ones go through the GTE 16 times as large */
    static const s16 zxy[25][3] = {{100, 40, -30}, {-20, 200, 7}, {0, 255, -255}, {3000, -700, 900}, {-256, 1, 1},
                                   {-257, 1, 1}, {255, 0, 0}, {256, 0, 0}, {5, 5, 300}, {1, 0, 0}, {90, -33, 12}};
    /* a turned camera: x, y, z of the row vectors */
    static const s16 r[9] = {2896, -1448, 2508, 0, 3547, 2048, -2896, -1448, 2508};
    float at[25][3];
    near_start(1000);
    CTC2((u16)r[0] | (u32)(u16)r[1] << 16, 0);
    CTC2((u16)r[2] | (u32)(u16)r[3] << 16, 1);
    CTC2((u16)r[4] | (u32)(u16)r[5] << 16, 2);
    CTC2((u16)r[6] | (u32)(u16)r[7] << 16, 3);
    CTC2((u16)r[8], 4);
    split_near_begin();
    split_near_grid(zxy, 25, at);
    for (i = 0; i < 25; i++) {
      /* the asm adds x to y << 16: a negative x takes one from the y the GTE gets (a small one's 16 times as large) */
      const int small = i < 3 || i == 4 || i == 6 || i > 8;
      const double v[3] = {zxy[i][1], zxy[i][2] - (zxy[i][1] < 0 ? small ? 1 / 16.0 : 1 : 0), zxy[i][0]};
      for (k = 0; k < 3; k++)
        if (fabs(at[i][k] - (r[k * 3] * v[0] + r[k * 3 + 1] * v[1] + r[k * 3 + 2] * v[2]) / 4096) > 1e-3)
          fail("near: a grid point's place", (int)i, "");
    }
  }
  near_seen(n * 4);
  {
    const int none = near_cut(0), some = near_cut(4);
    if (none != 4)
      fail("near: the draw distance's bound cuts elsewhere", none, " split");
    if (some != none)
      fail("near: the pieces taken back make the draw distance's bound cut earlier", some, " split");
  }
  /* the game's list full to its last word: a piece it doesn't queue leaves it and the word after it alone */
  split_last_off(&max);
  near_start(1000);
  {
    u32 *const list = (u32 *)(D_8006FCF4 + 0x2000);
    const u32 keep = list[max];
    for (i = 0; i < max; i++)
      split_near_queue(0x80100000u + i * 0x34);
    list[max] = 0x12345678u;
    if (split_near_piece(0x80100000u, 1, 1) < 0)
      fail("near: no place in the renderer's own list", 0, "");
    if (split_near_end() != max || list[max] != 0x12345678u)
      fail("near: a piece the asm doesn't queue is on the game's list", (int)split_near_end(), " words, full");
    list[max] = keep;
  }
  /* the renderer's own list full */
  near_start(1000);
  eye = split_near_eyes(&max, &eyes);
  eye[max] = 0xA5A5A5A5u;
  for (i = 0; i < max; i++)
    if (split_near_piece(0x80100000u + i * 0x34, 1, 1) < 0)
      fail("near: the renderer's own list full early", (int)i, "");
  if (split_near_piece(0x80100000u, 1, 1) >= 0 || eye[max] != 0xA5A5A5A5u)
    fail("near: the renderer's own list written past its end", (int)max, " places");
  if (split_near_piece(0x80100000u, 1, 0) >= 0)
    fail("near: a piece in front of the eye split", 0, "");

  for (k = 0; k < n; k++) { /* with room */
    const int a = rnd(4), b = rnd(5);
    for (i = 0; i < (u32)(a + b); i++)
      near_prim(&s_q[i], rnd(2), (int)i >= a);
    if (a + b)
      near_run(a, b, POOL - 64, 1);
  }
  { /* the pool too full for a quad's pieces, not for a triangle's: the triangle stays whole too */
    near_prim(&s_q[0], 1, 1);
    near_prim(&s_q[1], 0, 1);
    near_run(0, 2, 2 + 12 * 13 - 1, 0);
    near_prim(&s_q[0], 1, 1);
    near_run(0, 1, 2 + 12 * 13, 1);
  }
  { /* the set's entries: 8 left for a quad's 9, then a triangle's 6 */
    const int quads = 908, tris = 2;
    for (i = 0; i < (u32)(quads + tris); i++) {
      static const int q[4][2] = {{0, 0}, {40, 0}, {0, 40}, {40, 40}};
      const int c = i < (u32)quads ? 4 : 3;
      for (k = 0; k < c; k++)
        s_q[i].c[k] = corner(q[k][0] + rnd(9), q[k][1] + rnd(9), H, k);
      prim(&s_q[i], c);
    }
    near_prim(&s_q[i], 1, 1);
    near_prim(&s_q[i + 1], 0, 1);
    near_run(quads + tris, 2, POOL - 64, 0);
  }
  { /* no set at all: a pool that is full */
    near_prim(&s_q[0], 1, 1);
    near_run(0, 1, 1, 0);
  }
  for (k = 0; k < 4; k++) { /* beside handover=4: the set's last range, then none; its last 9 entries, then 8 */
    static const struct {
      u32 ranges, verts;
      int room;
    } t[4] = {{VC_HAND_RANGES - 1, 0, 1}, {VC_HAND_RANGES, 0, 0}, {1, VC_HAND_VERTS - 9, 1}, {1, VC_HAND_VERTS - 8, 0}};
    psx_vcache_set_handover(4);
    s_others.ranges = t[k].ranges, s_others.verts = t[k].verts;
    near_prim(&s_q[0], 1, 1);
    near_prim(&s_q[1], 0, 1);
    near_run(0, t[k].room ? 1 : 2, POOL - 64, t[k].room);
    s_others.ranges = s_others.verts = 0;
    psx_vcache_set_handover(0);
  }
  printf("split last near: %u primitives of the list handed over, %u queued again, %u with a corner behind the eye, "
         "%u whole, %u dropped and %u looked up without room; %u corners, %u behind the eye, %u in its plane\n",
         s_near_n.main, s_near_n.again, s_near_n.eye, s_near_n.whole, s_near_n.dropped, s_near_n.unnamed, s_near_n.corners, s_near_n.behind,
         s_near_n.plane);
  if (!s_near_n.main || !s_near_n.again || !s_near_n.eye || !s_near_n.whole || !s_near_n.dropped || !s_near_n.behind || !s_near_n.plane)
    fail("near: too few of a kind to say anything", 0, "");
  psx_vcache_set_near_split(0);
  g_native_draw = 0;
}

int main(int argc, char **argv) {
  P32F(uint32_t *) *r;
  int n = 60000, i, k;
  Count on;
  for (i = 1; i + 1 < argc; i += 2) {
    if (!strcmp(argv[i], "-n")) n = atoi(argv[i + 1]);
    if (!strcmp(argv[i], "-m")) g_split_mutant = atoi(argv[i + 1]);
  }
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
#endif
  g_native_draw = 0;
  g_fast_render = 3;
  cases();
  at_limit();
  for (i = 0; i < n; i++) {
    const int quad = rnd(3) == 0, tiny = rnd(4) == 0;
    int base[3];
    base[0] = rnd(1200) - 600, base[1] = rnd(800) - 400, base[2] = rnd(900) - 100;
    for (k = 0; k < 3 + quad; k++) {
      const int w = tiny ? 300 : 3000;
      s_q[0].c[k] = corner(base[0] + rnd(w) - w / 2, base[1] + rnd(w) - w / 2, base[2] + rnd(w) - w / 3, k);
    }
    prim(&s_q[0], 3 + quad);
    run(1, 1, NULL);
  }
  on = s_n;
  memset(&s_n, 0, sizeof s_n);
  for (i = 0; i < n / 4; i++) {
    for (k = 0; k < 3; k++)
      s_q[0].c[k] = corner(rnd(3000) - 1500, rnd(3000) - 1500, rnd(1500) - 200, k);
    prim(&s_q[0], 3);
    run(1, 0, NULL);
  }
  printf("split last: %u pieces with the wobble fix, %u left out, %u kept and in view that the pixels' middles would drop, "
         "%u queued again (%u for the second time), %u with a corner behind the camera; %u without it\n",
         on.pieces, on.dropped, on.seen, on.again, on.twice, on.behind, s_n.pieces);
  if (!on.seen || !on.twice || !on.behind || !on.dropped)
    fail("too few of a kind to say anything", 0, "");
  near_cases(n / 30);
  printf("split last: %s\n", s_bad ? "FAILED" : "ok");
  return s_bad != 0;
}
