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
 *   test_split_last [-n PRIMITIVES] [-m MUTANT]     (env_hand.c SPLIT_MUTANT) */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "mips2c_rt.h"
#include "psx_arena.h"
#include "psx_mem.h"
#include "psx_vcache.h"

int g_split_mutant;
u32 split_last_test(u32 fp, u32 ot, u32 n);
u16 *split_last_off(u32 *max);

extern char D_8006FCF4[], D_8006D5C8[], D_8006D5E4[];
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
  printf("split last: %s\n", s_bad ? "FAILED" : "ok");
  return s_bad != 0;
}
