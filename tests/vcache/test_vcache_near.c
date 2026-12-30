/* A near model at the GTE's capped divide (#336, vcache.c near_model): a
 * MobyDraw, LitDraw, SpecDraw or SpyroDraw polygon's vertices nearer than
 * H / 2, where the GTE's quotient stays at 0x1FFFF / 65536, must be answered
 * at the place the GTE gave them (their key, to its rounding) and at the one
 * depth where H / z is the cap; the others, and every other renderer's, at
 * their exact place and depth as before (D195).
 *
 * vcache.c itself (VH_TEST, for its mutants), driven through gte_native.h's
 * RTPS, psx_vc_ctx and psx_vcache_poly on one thread. A polygon's renderer
 * comes from a record pool's range (native_draw.c's), so its x/y sit there;
 * in #366's cases from the primitive buffer's, in a block laid across a
 * 16 MB boundary (cross).
 *
 * VC_NEAR_MUTANT=4|5 (vcache.c VH_MUTANT; the test must fail):
 *  4 no polygon capped (the behaviour until #336);
 *  5 the capped place, but the real depth. */
#include <math.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>

#include "gte_native.h"
#include "psx_arena.h"
#include "psx_gpu.h"
#include "psx_vcache.h"

static GrVertex s_vb[MAX_VERTEX_BUFFER_SIZE];
static PsxGpuWalk s_gw;
PsxGpuWalk *psx_gpu_game_walk(void) {
  s_gw.vb = s_vb;
  return &s_gw;
}
static char s_line[1024]; /* the `vcache near models:` line */
void PsyX_Log(const char *fmt, ...) {
  char b[1024];
  va_list ap;
  va_start(ap, fmt);
  vsnprintf(b, sizeof b, fmt, ap);
  va_end(ap);
  if (!strncmp(b, "vcache near models:", 19))
    strcpy(s_line, b);
}
int g_vh_test_mutant;
void vh_test_delay(void) {}
void vh_test_pause(int where) { (void)where; }

static int s_fail;
#define CHECK(c, ...)                                                                              \
  do {                                                                                             \
    if (!(c)) {                                                                                    \
      if (s_fail++ < 20) {                                                                         \
        printf("FAIL ");                                                                           \
        printf(__VA_ARGS__);                                                                       \
        putchar('\n');                                                                             \
      }                                                                                            \
    }                                                                                              \
  } while (0)

enum { H = 341, OFX = 256, OFY = 120 };
static const double QD = 0x1FFFF / 65536.0;

/* the registers: the vertex is the view-space point */
static NgteProj proj(void) {
  NgteProj p;
  memset(&p, 0, sizeof p);
  p.r11 = p.r22 = p.r33 = 4096;
  p.trz = 1; /* (not the world's x16 path) */
  p.ofx = OFX << 16, p.ofy = OFY << 16;
  p.h = H;
  p.dqa = -100, p.dqb = 0x1400000;
  ngte_proj_regen(&p);
  return p;
}

typedef struct {
  double x, y, w; /* its place on the screen (pixels) and depth */
  uint32_t ref;
} Ans;
/* (by its fields: the struct ends in padding, which nothing sets) */
static int same(const Ans *a, const Ans *b) {
  return !memcmp(&a->x, &b->x, sizeof a->x) && !memcmp(&a->y, &b->y, sizeof a->y) &&
         !memcmp(&a->w, &b->w, sizeof a->w) && a->ref == b->ref;
}

static short s_pool[4096][2];
static int s_np;
/* #366: the polygon in the primitive buffer instead: its x/y as the walk reads
 * them, and the renderer's range [p0, p1) as it wrote them; NULL: the pool */
static const struct Prim {
  short (*xy)[2];
  uintptr_t p0, p1;
} *s_prim;
static const int *s_first; /* a point projected first in the frame, long before the polygon */

/* a frame with one polygon of n vertices v (x, y, z in view space), drawn by
 * the renderer named: its answers, and in key the GTE's points */
static void draw(const char *name, const int v[][3], int n, Ans *a, short key[][2]) {
  static const int o4[4] = {0, 1, 5, 2}; /* side: 0 1 3, 1 3 2 */
  const NgteProj p = proj();
  VCacheVert *const side = g_vcache_side;
  short *xy[4];
  short(*pt)[2];
  int i, at = s_np;
  psx_vcache_ot_done(); /* the next frame */
  s_np = s_np + n > 4000 ? 0 : s_np + n;
  if (at + n > 4096)
    at = 0;
  pt = s_prim ? s_prim->xy : &s_pool[at];
  if (s_first) { /* (over VC_NEAR projections before: not near the polygon's in the order) */
    ngte_rtps_w(&p, (unsigned)(s_first[0] & 0xFFFF) | (unsigned)s_first[1] << 16,
                (unsigned)((s_first[2] - 1) & 0xFFFF));
    for (i = 0; i < 600; i++)
      ngte_rtps_w(&p, (unsigned)(i % 40 * 10 & 0xFFFF) | (unsigned)(i / 40 * 10) << 16, 899);
  }
  for (i = 0; i < n; i++) {
    const NgteRtp r = ngte_rtps_w(&p, (unsigned)(v[i][0] & 0xFFFF) | (unsigned)v[i][1] << 16,
                                  (unsigned)((v[i][2] - 1) & 0xFFFF));
    key[i][0] = pt[i][0] = (short)(r.sxy & 0xFFFF);
    key[i][1] = pt[i][1] = (short)(r.sxy >> 16);
    xy[i] = pt[i];
  }
  if (s_prim)
    psx_vc_ctx(name, s_prim->p0, s_prim->p1, 0, 0, 0);
  else
    psx_vc_ctx(name, 0, 0, (uintptr_t)pt, (uintptr_t)(pt + n), 0);
  memset(s_vb, 0, sizeof s_vb[0] * 6);
  memset(side, 0, sizeof side[0] * 6);
  psx_vcache_poly(s_vb, xy, n, side);
  for (i = 0; i < n; i++) {
    const VCacheVert *const q = &side[n == 4 ? o4[i] : i];
    a[i].x = key[i][0] + 0.5 + (double)q->dx;
    a[i].y = key[i][1] + 0.5 + (double)q->dy;
    a[i].w = q->w;
    memcpy(&a[i].ref, &s_vb[i].tcx, 4);
  }
}

static double area(const Ans *a) {
  return (a[1].x - a[0].x) * (a[2].y - a[0].y) - (a[2].x - a[0].x) * (a[1].y - a[0].y);
}
static double karea(short k[][2]) {
  return (double)(k[1][0] - k[0][0]) * (k[2][1] - k[0][1]) -
         (double)(k[2][0] - k[0][0]) * (k[1][1] - k[0][1]);
}

/* the answer wanted for view-space point v: capped (model) or exact */
static void want(const char *what, const int *v, int model, const Ans *a, const short *key) {
  const double q = H / (double)v[2], s = model && q > QD ? QD : q;
  const double x = OFX + v[0] * s, y = OFY + v[1] * s, w = model && q > QD ? H / QD : v[2];
  CHECK(fabs(a->x - x) < 0.02 && fabs(a->y - y) < 0.02, "%s: z %d at %.3f %.3f, want %.3f %.3f",
        what, v[2], a->x, a->y, x, y);
  CHECK((a->ref & VREF_PERSP) && fabs(a->w - w) < 0.01, "%s: z %d depth %.3f, want %.3f", what,
        v[2], a->w, w);
  if (model && q > QD && key[0] > -1024 && key[0] < 1023 && key[1] > -1024 && key[1] < 1023) {
    CHECK(fabs(a->x - key[0] - 0.5) < 3 && fabs(a->y - key[1] - 0.5) < 3,
          "%s: z %d drawn %.3f %.3f, the GTE's %d %d", what, v[2], a->x, a->y, key[0], key[1]);
    CHECK(!(a->ref & VREF_CLAMP), "%s: z %d still a clamped vertex", what, v[2]);
  }
}

/* #366: a renderer's primitives at p0..p1, the polygon's x/y read at xy: its
 * renderer known (found: a near model capped, a MobyDraw sprite whose depths
 * nothing brings together perspective-correct, #312) or not (exact; affine) */
static void prim(const char *what, uintptr_t xy, uintptr_t p0, uintptr_t p1, int found) {
  static const int near4[4][3] = {{-40, -30, 100}, {50, -20, 90}, {10, 35, 110}, {60, 40, 95}};
  static const int apart[3][3] = {{-300, -200, 400}, {900, -500, 2500}, {100, 700, 2400}};
  const struct Prim pr = {(short(*)[2])xy, p0, p1};
  Ans a[4];
  short k[4][2];
  int i;
  s_prim = &pr;
  draw("SpecDraw", near4, 4, a, k);
  for (i = 0; i < 4; i++)
    want(what, near4[i], found, &a[i], k[i]);
  draw("FlameDraw", near4, 4, a, k);
  for (i = 0; i < 4; i++)
    want(what, near4[i], 0, &a[i], k[i]);
  draw("MobyDraw", apart, 3, a, k);
  CHECK(!(a[0].ref & VREF_PERSP) == !found, "%s: a sprite 6 times as deep at one corner %s", what,
        found ? "affine" : "perspective-correct");
  s_prim = NULL;
}

/* #366: the game's memory, walk.c's copy and any other buffer may lie
 * anywhere in the native build, so a renderer's primitives may cross a 16 MB
 * boundary: known all the same, wherever the polygon is in them. A range in
 * part in the game's memory and in part not, or none, stays unknown */
static void cross(void) {
  enum { MB = 0x100000, R = 0x400 };
  const uintptr_t base0 = g_psx_arena_base;
  uintptr_t m, b, c;
  int at;
  void *const p = mmap(NULL, 64 * MB, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANON, -1, 0);
  if (p == MAP_FAILED) {
    CHECK(0, "no memory for the blocks");
    return;
  }
  m = (uintptr_t)p;
  b = (m + 24 * MB) & ~(uintptr_t)0xFFFFFF; /* the boundary, 8 MB or more from either end */
  c = b + 20 * MB;                          /* walk.c's copy */
  for (at = -R; at < R; at += R / 2 - 8) { /* (the polygon before, over and past it) */
    const uintptr_t xy = b + (uintptr_t)(intptr_t)at;
    g_psx_arena_base = b - MB;
    prim("the game's memory over a boundary", xy, b - R, b + R, 1);
    s_gw.copy = c;
    prim("the same, read from the copy", c + (xy - g_psx_arena_base), b - R, b + R, 1);
    s_gw.copy = 0;
    g_psx_arena_base = b - PSX_MEM_SIZE - MB;
    prim("past the game's memory over a boundary", xy, b - R, b + R, 1);
    /* the range over the game's memory's end, and its start: refused */
    g_psx_arena_base = b - PSX_MEM_SIZE;
    prim("over the memory's end at a boundary", xy, b - R, b + R, 0);
    g_psx_arena_base = b - PSX_MEM_SIZE + 5 * MB;
    prim("over the memory's end", xy + 5 * MB, b + 5 * MB - R, b + 5 * MB + R, 0);
    g_psx_arena_base = b;
    prim("over the memory's start at a boundary", xy, b - R, b + R, 0);
    g_psx_arena_base = b + 5 * MB;
    prim("over the memory's start", xy + 5 * MB, b + 5 * MB - R, b + 5 * MB + R, 0);
  }
  /* ranges that end where the game's memory begins, and begin where it ends */
  g_psx_arena_base = b;
  prim("up to the memory's start", b - R, b - R, b, 1);
  g_psx_arena_base = b - PSX_MEM_SIZE;
  prim("from the memory's end", b, b, b + R, 1);
  /* outside the range: just before and after it, and 16 MB away */
  g_psx_arena_base = b - PSX_MEM_SIZE - MB;
  prim("before the range", b - R - 16, b - R, b + R, 0);
  prim("after the range", b + R, b - R, b + R, 0);
  prim("16 MB past the range", b + 16 * MB, b - R, b + R, 0);
  g_psx_arena_base = base0;
  munmap(p, 64 * MB);
}

int main(void) {
  static const char *const model[] = {"MobyDraw", "LitDraw", "SpecDraw", "SpyroDraw"};
  static const char *const scene[] = {"EnvDraw", "MobyShadows", "SpyroShadow", "FlameDraw"};
  const char *const mu = getenv("VC_NEAR_MUTANT");
  Ans a[4], b[4];
  short k[4][2];
  int i, j, z;
  g_vh_test_mutant = mu ? atoi(mu) : 0;
  unsetenv("VC_HELPER");
  psx_vcache_enable(2);
  psx_vcache_ot_done();

  /* every vertex nearer than the cap; some on each side of it; a quad with
   * one past it: a model's capped, everything else's exact */
  {
    static const int t[][4][3] = {
        {{-40, -30, 100}, {50, -20, 90}, {10, 35, 110}, {60, 40, 95}},
        {{-40, -30, 100}, {50, -20, 300}, {10, 35, 160}, {60, 40, 250}},
        {{-40, -30, 200}, {50, -20, 90}, {10, 35, 180}, {60, 40, 171}},
        {{-90, 30, 40}, {80, -60, 60}, {100, 70, 150}, {-20, 80, 120}},
    };
    for (i = 0; i < (int)(sizeof t / sizeof t[0]); i++) {
      int n, v;
      for (n = 3; n <= 4; n++) {
        for (j = 0; j < 4; j++) {
          draw(model[j], t[i], n, a, k);
          for (v = 0; v < n; v++)
            want(model[j], t[i][v], 1, &a[v], k[v]);
          draw(scene[j], t[i], n, a, k);
          for (v = 0; v < n; v++)
            want(scene[j], t[i][v], 0, &a[v], k[v]);
        }
      }
    }
  }

  /* a face past the cap whole: a model's as any other's, to the bit */
  {
    static const int t[3][3] = {{-300, -100, 400}, {200, -90, 500}, {50, 150, 450}};
    draw("MobyDraw", t, 3, a, k);
    draw("EnvDraw", t, 3, b, k);
    for (i = 0; i < 3; i++)
      CHECK(same(&a[i], &b[i]), "a far face differs between renderers, corner %d", i);
  }

  /* clamped in X alone (SX past 1023, the depth past the cap): exact, still
   * a clamped vertex (D195, D296) */
  {
    static const int t[3][3] = {{1200, 0, 300}, {100, 40, 300}, {90, -50, 320}};
    draw("MobyDraw", t, 3, a, k);
    CHECK(k[0][0] == 1023, "the X-clamped vertex isn't clamped (%d)", k[0][0]);
    for (i = 0; i < 3; i++)
      want("X clamped", t[i], 1, &a[i], k[i]);
    CHECK(a[0].ref & VREF_CLAMP, "an X-clamped vertex lost its reference's flag");
  }

  /* no jump: a face coming nearer by a unit at a time through H / 2, each
   * vertex crossing by itself, moves no more than the exact one would */
  for (z = 200; z > 120; z--) {
    const int t[3][3] = {{-90, -40, z}, {80, -35, z + 9}, {20, 45, z - 7}};
    draw("MobyDraw", t, 3, a, k);
    if (z < 200)
      for (i = 0; i < 3; i++) {
        const double x = t[i][0], y = t[i][1], zi = t[i][2];
        const double lx = fabs(x) * H * (1 / zi - 1 / (zi + 1)) + 0.02,
                     ly = fabs(y) * H * (1 / zi - 1 / (zi + 1)) + 0.02;
        CHECK(fabs(a[i].x - b[i].x) <= lx && fabs(a[i].y - b[i].y) <= ly &&
                  fabs(a[i].w - b[i].w) <= 1.01,
              "a jump at z %d: vertex %d by %.3f %.3f, depth %.3f", z, i, a[i].x - b[i].x,
              a[i].y - b[i].y, a[i].w - b[i].w);
      }
    memcpy(b, a, sizeof b);
  }

  /* a near vertex whose key is another point's too (ambiguous), named by the
   * frame's order, on a face whose depths no choice brings together: drawn
   * affine, the vertex at its own place (#192), a model's capped all the same */
  {
    static const int t[3][3] = {{-40, -30, 60}, {300, -90, 1500}, {50, 350, 1450}};
    static const int far[3] = {-318, -238, 1364};
    s_first = far;
    for (j = 0; j < 4; j++) {
      const int m = j != 3; /* (the 4th: a scene's, exact) */
      const double q = m ? QD : H / 60.0;
      draw(m ? model[j == 2 ? 3 : j] : "FlameDraw", t, 3, a, k);
      CHECK(k[0][0] == 176 && k[0][1] == 60, "the shared key is %d %d", k[0][0], k[0][1]);
      CHECK(!(a[0].ref & VREF_PERSP), "the spread face isn't affine");
      CHECK(fabs(a[0].x - (OFX - 40 * q)) < 0.02 && fabs(a[0].y - (OFY - 30 * q)) < 0.02,
            "%s: the shared key's vertex at %.3f %.3f, want %.3f %.3f", m ? "a model" : "a scene",
            a[0].x, a[0].y, OFX - 40 * q, OFY - 30 * q);
    }
    s_first = NULL;
  }

  cross();

  /* the bug: a face the game keeps by its NCLIP on the GTE's points must
   * face the same way as drawn (the exact places turn it round) */
  {
    uint32_t s = 336;
    int kept = 0, turned = 0;
    for (i = 0; i < 3000; i++) {
      int t[3][3];
      for (j = 0; j < 3; j++) {
        s = s * 1664525u + 1013904223u;
        t[j][0] = (int)(s >> 16) % 160 - 80;
        s = s * 1664525u + 1013904223u;
        t[j][1] = (int)(s >> 16) % 120 - 60;
        s = s * 1664525u + 1013904223u;
        t[j][2] = 40 + (int)(s >> 16) % 260;
      }
      draw("MobyDraw", t, 3, a, k);
      if (!(a[0].ref & VREF_PERSP) || fabs(karea(k)) < 1500)
        continue; /* (a sliver's side is its rounding's) */
      kept++;
      turned += area(a) * karea(k) < 0;
    }
    CHECK(kept > 1000 && !turned, "%d of %d faces drawn turned from the GTE's points", turned, kept);
  }

  {
    VCacheStats st[2];
    psx_vcache_stats_sum(st);
    puts(s_line);
  }
  printf("test_vcache_near: %s (%d)\n", s_fail ? "FAILED" : "passed", s_fail);
  return s_fail != 0;
}
