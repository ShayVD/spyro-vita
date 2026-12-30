/* A renderer's own corners handed to the walk (#375, psx_vcache.h VcHand):
 * vcache.c itself (VH_TEST, for its mutants), its records laid out in a pool
 * as pete_render_hand.c lays them, driven through gte_native.h's RTPS and
 * psx_vcache_poly on one thread.
 *
 * #376's draws of many models too, as moby_hand.c lays them, and #329's
 * shadows and glows, as shadows_hand.c and particles_hand.c do, and #380's lit
 * mobys (moby_hand.c's LitMoby).
 *
 * #387: the log's line, how full a set got and what refused.
 *
 * #400: the corners the ground's last list hands over, also behind the eye.
 *
 * VC_HAND_MUTANT=7..26, 33..41, 77..81 (tests/vcache/CMakeLists.txt; the test must fail). */
#include <math.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

extern int g_vh_test_mutant;
#define VC_HAND_MUTANT(m) (g_vh_test_mutant == (m))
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
static char s_line[2][1024]; /* the hand-over's, the game's and the presenter's (#387; the logs' lines are as long) */
void PsyX_Log(const char *fmt, ...) {
  char buf[sizeof s_line[0]];
  va_list ap;
  va_start(ap, fmt);
  vsnprintf(buf, sizeof buf, fmt, ap);
  va_end(ap);
  if (!strncmp(buf, "vcache handover", 15))
    strcpy(s_line[!strncmp(buf + 15, " in-between:", 12)], buf);
}
int g_vh_test_mutant;
void vh_test_delay(void) {}
void vh_test_pause(int where) { (void)where; }

static int s_fail;
#define CHECK(c, ...)                                                                              \
  do {                                                                                             \
    if (!(c) && s_fail++ < 20) {                                                                   \
      printf("FAIL ");                                                                             \
      printf(__VA_ARGS__);                                                                         \
      putchar('\n');                                                                               \
    }                                                                                              \
  } while (0)

enum { H = 341, OFX = 256, OFY = 120, WORDS = 16384 };
static const double QD = 0x1FFFF / 65536.0;

static NgteProj proj(void) { /* the vertex is the view-space point (z less 1) */
  NgteProj p;
  memset(&p, 0, sizeof p);
  p.r11 = p.r22 = p.r33 = 4096;
  p.trz = 1;
  p.ofx = OFX << 16, p.ofy = OFY << 16;
  p.h = H;
  p.dqa = -100, p.dqb = 0x1400000;
  ngte_proj_regen(&p);
  return p;
}
static NgteRtp rtp(const NgteProj *p, const int v[3], int record) {
  const unsigned xy = (unsigned)(v[0] & 0xFFFF) | (unsigned)v[1] << 16, z = (unsigned)((v[2] - 1) & 0xFFFF);
  return record ? ngte_rtps_w(p, xy, z) : ngte_rtps(p, ngte_vx(xy), ngte_vy(xy), ngte_vz(z));
}

/* psx_vc_hand_pin for two corners or more on a pixel, written out: the area of
 * the three exact places */
static void pin_plain(VcHand *s, uint32_t a, uint32_t b, uint32_t c, uint32_t xa, uint32_t xb, uint32_t xc) {
  const uint32_t id[3] = {a, b, c}, xy[3] = {xa, xb, xc};
  double x[3], y[3];
  int i;
  for (i = 0; i < 3; i++) {
    const VCacheVert *const v = &s->v[id[i]];
    if (!(v->w > 0))
      return;
    x[i] = (int16_t)xy[i] + (double)v->dx, y[i] = (int16_t)(xy[i] >> 16) + (double)v->dy;
  }
  if (!((x[1] - x[0]) * (y[2] - y[0]) - (x[2] - x[0]) * (y[1] - y[0]) > 0))
    return;
  for (i = 0; i < 3; i++) {
    const int j = i == 2 ? 0 : i + 1;
    if (xy[i] == xy[j])
      s->v[id[i]].dx = s->v[id[i]].dy = s->v[id[j]].dx = s->v[id[j]].dy = 0;
  }
}

static uint32_t s_pool[3][WORDS]; /* the game's two, the presenter's */

/* A draw: vertices v (nv), one record of n corners c (an index, or -1: the
 * point t / 4096 of the way from v[ea] to v[eb]). */
typedef struct {
  int nv, n, c[4], ea, eb, t;
  const int (*v)[3];
} Draw;
typedef struct {
  short *xy[4]; /* as the walk gives them (a quad's 0, 1, 3, 2) */
  uint32_t *rec, *end;
  int handed;
} Rec;

static Rec emit(const Draw *d, int pool, uint32_t *wp) {
  static const int k_order[4] = {0, 1, 3, 2};
  const NgteProj p = proj();
  uint32_t key[8], id[4] = {0, 0, 0, 0}, first = 0;
  float cam[8][3];
  Rec o;
  int i;
  VcHand *(*const begin)(const void *, size_t, uint32_t *, uint32_t, uint32_t, size_t, uint32_t *) =
      pool == 2 ? pres_vc_hand_begin : psx_vc_hand_begin;
  VcHand *const s = begin(s_pool[pool], sizeof s_pool[pool], wp, (uint32_t)d->nv, 4, 64, &first);
  o.handed = s != NULL;
  if (s) {
    wp += VC_HAND_HEAD;
    psx_vc_hand_proj(s, p.ofx, p.ofy, p.h);
  }
  for (i = 0; i < d->nv; i++) {
    const NgteRtp r = rtp(&p, d->v[i], !s);
    key[i] = r.sxy;
    if (s)
      psx_vc_hand_vert(s, first + (uint32_t)i, r.m1, r.m2, r.m3, r.sz3, r.flag, r.sxy, cam[i]);
  }
  o.rec = wp + (s ? VC_HAND_NAMES : 0);
  for (i = 0; i < d->n; i++) {
    uint32_t k;
    if (d->c[i] >= 0) {
      k = key[d->c[i]];
      id[i] = first + (uint32_t)d->c[i];
    } else {
      const int ax = (short)key[d->ea], ay = (short)(key[d->ea] >> 16);
      const int bx = (short)key[d->eb], by = (short)(key[d->eb] >> 16);
      k = (uint32_t)(ax + ((bx - ax) * d->t >> 12)) & 0xFFFF;
      k |= (uint32_t)(ay + ((by - ay) * d->t >> 12)) << 16;
      if (s)
        id[i] = psx_vc_hand_cut(s, cam[d->ea], cam[d->eb], d->t, k);
    }
    o.rec[2 + 3 * i] = 0x808080;
    o.rec[3 + 3 * i] = k;
    o.rec[4 + 3 * i] = 0x1234;
  }
  o.rec[0] = 0xFFFFFFFFu;
  o.rec[1] = 7;
  if (s)
    psx_vc_hand_name(s, wp, id[0], id[1], id[2], id[3]);
  o.end = o.rec + 2 + 3 * d->n;
  if (s)
    (pool == 2 ? pres_vc_hand_end : psx_vc_hand_end)(s, o.end, (unsigned)d->nv);
  for (i = 0; i < d->n; i++)
    o.xy[i] = (short *)&o.rec[3 + 3 * (d->n == 4 ? k_order[i] : i)];
  return o;
}

typedef struct {
  double x, y, w;
  uint32_t ref;
} Ans;
/* the record's answers by its corners, as the walk leaves them */
static void walk(const Rec *o, int n, Ans *a) {
  static const int o4[4] = {0, 1, 2, 5}, v4[4] = {0, 1, 3, 2}; /* the primitive's corners in side and in the vertices */
  int i;
  memset(s_vb, 0, sizeof s_vb[0] * 6);
  memset(g_vcache_side, 0, sizeof g_vcache_side[0] * 6);
  psx_vcache_poly(s_vb, o->xy, n, g_vcache_side);
  for (i = 0; i < n; i++) {
    const VCacheVert *const q = &g_vcache_side[n == 4 ? o4[i] : i];
    const short *const k = (const short *)&o->rec[3 + 3 * i];
    a[i].x = k[0] + 0.5 + (double)q->dx, a[i].y = k[1] + 0.5 + (double)q->dy, a[i].w = q->w;
    memcpy(&a[i].ref, &s_vb[n == 4 ? v4[i] : i].tcx, 4);
  }
}

/* corner i against the exact place (or the capped one, D327) */
static void want(const char *what, const Draw *d, const Ans *a) {
  int i, none = 0;
  double p[4][3];
  for (i = 0; i < d->n; i++) {
    int j;
    for (j = 0; j < 3; j++)
      p[i][j] = d->c[i] >= 0 ? d->v[d->c[i]][j]
                             : d->v[d->ea][j] + (d->v[d->eb][j] - d->v[d->ea][j]) * (d->t / 4096.0);
    none |= p[i][2] <= 0;
  }
  for (i = 0; i < d->n; i++) {
    const double z = p[i][2], q = H / z > QD ? QD : H / z;
    CHECK(!(a[i].ref & VREF_PERSP) == !!none && (a[i].ref & VREF_POLY), "%s: corner %d ref %08x", what, i, a[i].ref);
    if (z <= 0) {
      CHECK(!(a[i].ref & VREF_CLAMP) && a[i].x == floor(a[i].x) + 0.5, "%s: corner %d behind the eye off its key", what, i);
      continue;
    }
    CHECK(fabs(a[i].x - (OFX + p[i][0] * q)) < 0.003 && fabs(a[i].y - (OFY + p[i][1] * q)) < 0.003,
          "%s: corner %d at %.4f %.4f, want %.4f %.4f", what, i, a[i].x, a[i].y, OFX + p[i][0] * q, OFY + p[i][1] * q);
    CHECK(fabs(a[i].w - (none ? 1 : H / q)) < 0.01, "%s: corner %d depth %.3f, want %.3f", what, i, a[i].w,
          none ? 1 : H / q);
  }
}

/* #387: the hand-over's line, the last window's or (whole) the run's, k 1 the presenter's: its figures in order */
enum { L_DRAWS, L_VERTS, L_FACES, L_FULL, L_OLD = 14, L_TOP = 14, L_NO = 20, L_N = 23 };
static void lines(int whole) {
  VCacheStats win[2], sum;
  s_line[0][0] = s_line[1][0] = 0;
  if (whole)
    psx_vcache_stats_sum(&sum);
  else
    psx_vcache_stats_take(win, &sum);
}
static int line(int k, unsigned *f) {
  char head[32];
  unsigned *const g = f + L_OLD;
  int n = 0, m = 0;
  memset(f, 0, L_N * sizeof *f);
  snprintf(head, sizeof head, "vcache handover%s: ", k ? " in-between" : "");
  if (strncmp(s_line[k], head, strlen(head)))
    return 0;
  /* the figures it had before, by the same names and in the same order: scripts read them */
  if (sscanf(s_line[k] + strlen(head),
             "%u draws handed over (%u vertices, %u faces named), %u without room; the walk: %u polygons answered (%u "
             "corners, %u with no projection), %u with names that don't fit, %u with their corners written over (#375); "
             "%u models; %u triangles dropped without area, %u pinned (#376), %u vertices pinned as another's twin, %u "
             "models too large for that (#382)%n",
             &f[0], &f[1], &f[2], &f[3], &f[4], &f[5], &f[6], &f[7], &f[8], &f[9], &f[10], &f[11], &f[12], &f[13],
             &n) != L_OLD || !n)
    return 0;
  return sscanf(s_line[k] + strlen(head) + n,
                "; the most in a set: %u of %u entries, %u of %u ranges, %u of %u pool words; refused for lack of "
                "entries %u, ranges %u, pool words %u (#387)%n",
                &g[0], &g[1], &g[2], &g[3], &g[4], &g[5], &g[6], &g[7], &g[8], &m) == L_N - L_OLD &&
         !s_line[k][strlen(head) + (size_t)n + (size_t)m];
}

static int same(const Ans *a, const Ans *b, int n) {
  int i;
  for (i = 0; i < n; i++)
    if (a[i].x != b[i].x || a[i].y != b[i].y || a[i].w != b[i].w || a[i].ref != b[i].ref)
      return 0;
  return 1;
}

int main(void) {
  /* 0 and 1 share a pixel; 4 and 5 nearer than H / 2; 6 behind the eye; 7 past IR1 on the screen's edge */
  static const int v[8][3] = {{100, 50, 1000}, {101, 51, 1008}, {300, 40, 900}, {150, 400, 1100},
                              {30, -20, 90},   {-60, 40, 120},  {40, 30, -200}, {4000, 100, 300}};
  static const Draw t[] = {
      {8, 3, {0, 2, 3, 0}, 0, 0, 0, v},     {8, 4, {1, 2, 3, 0}, 0, 0, 0, v},  {8, 3, {4, 5, 2, 0}, 0, 0, 0, v},
      {8, 4, {4, 5, 3, 2}, 0, 0, 0, v},     {8, 3, {6, 2, 3, 0}, 0, 0, 0, v},  {8, 4, {3, 2, 6, 0}, 0, 0, 0, v},
      {8, 3, {7, 2, 3, 0}, 0, 0, 0, v},     {8, 3, {0, -1, 3, 0}, 0, 2, 1400, v},
      {8, 4, {0, 2, -1, 3}, 4, 3, 300, v},  {8, 3, {0, -1, 3, 0}, 6, 3, 3000, v},
  };
  const char *const mu = getenv("VC_HAND_MUTANT");
  const VcHandStats *const st = &g_vc_hand_stats[0];
  Ans a[4], b[4];
  unsigned r0[4], r1[4];
  int i, k;
  g_vh_test_mutant = mu ? atoi(mu) : 0;
  unsetenv("VC_HELPER");
  psx_vcache_enable(2);
  psx_vcache_set_handover(1);
  psx_vcache_ot_done();
  CHECK((rtp(&(NgteProj){0}, v[0], 0), rtp((NgteProj[]){proj()}, v[0], 0).sxy) ==
            rtp((NgteProj[]){proj()}, v[1], 0).sxy, "the first two points don't share a pixel");
  psx_vcache_ot_done();

  /* each place, walked in its own frame, after it, and again */
  for (i = 0; i < (int)(sizeof t / sizeof t[0]); i++) {
    char what[40];
    Rec o;
    snprintf(what, sizeof what, "case %d", i);
    psx_vcache_game_recs(r0);
    o = emit(&t[i], i & 1, s_pool[i & 1]);
    psx_vcache_game_recs(r1);
    CHECK(o.handed && r1[1] == r0[1] && r1[2] == r0[2], "%s: recorded in the table", what);
    CHECK(r1[0] == r0[0] + 8, "%s: %u projections counted for 8", what, r1[0] - r0[0]);
    walk(&o, t[i].n, a);
    want(what, &t[i], a);
    for (k = 0; k < 3; k++) { /* the list walked again, frames later */
      psx_vcache_ot_done();
      walk(&o, t[i].n, b);
      CHECK(same(a, b, t[i].n), "%s: walk %d of the same list differs", what, k + 2);
    }
  }
  CHECK(st->lost == 0 && st->full == 0, "%u lost, %u full", st->lost, st->full);

  { /* two draws in a list, another renderer's record between and after them */
    const Rec o = emit(&t[0], 0, s_pool[0]);
    Rec x, p;
    uint32_t walked;
    memcpy(o.end, o.rec, 11 * 4);
    p = emit(&t[3], 0, o.end + 11);
    walk(&o, 3, a);
    want("the first of two", &t[0], a);
    walk(&p, 4, a);
    want("the second of two", &t[3], a);
    x = o;
    for (i = 0; i < 3; i++)
      x.xy[i] = (short *)&o.end[3 + 3 * i];
    walked = st->walked;
    walk(&x, 3, a);
    CHECK(st->walked == walked, "a record between the draws answered as handed over");
  }
  { /* the pool written again by a list without the draw: records where its were */
    const Rec o = emit(&t[1], 1, s_pool[1]);
    const uint32_t walked = st->walked;
    uint32_t keep[40];
    memcpy(keep, s_pool[1], sizeof keep);
    for (i = 0; i < 64; i++)
      s_pool[1][i] = i == 1 ? 0 : keep[i % 40]; /* the same words but the head's */
    psx_vcache_ot_done();
    walk(&o, 4, a);
    CHECK(st->walked == walked, "a later list's record drawn from the old array");
    CHECK(!(a[0].ref & VREF_PERSP), "a later list's record found in an empty table");
    CHECK(st->stale == 0, "another renderer's record counted as his");
    psx_vc_ctx("SpyroDraw", 0, 0, (uintptr_t)o.rec, (uintptr_t)o.end, 0); /* his own, without its set */
    walk(&o, 4, a);
    CHECK(st->walked == walked && st->stale == 1, "his record without its set: %u answered, %u counted",
          st->walked - walked, st->stale);
  }
  { /* names that don't fit: another draw's mark, an entry past the last */
    Rec o = emit(&t[0], 0, s_pool[0]);
    const uint32_t walked = st->walked, lost = st->lost;
    o.rec[-1] += 1u << 24;
    walk(&o, 3, a);
    o.rec[-1] -= 1u << 24;
    o.rec[-2] |= 0x3FFF;
    walk(&o, 3, a);
    CHECK(st->walked == walked && st->lost == lost + 2, "names that don't fit: %u answered, %u lost",
          st->walked - walked, st->lost - lost);
  }
  { /* no room: the old way, whole */
    const uint32_t full = st->full;
    uint32_t first;
    Rec o;
    CHECK(!psx_vc_hand_begin(s_pool[1], sizeof s_pool[1], s_pool[1], VC_HAND_VERTS, 1, 16, &first), "too many entries");
    CHECK(!psx_vc_hand_begin(s_pool[1], sizeof s_pool[1], s_pool[1] + WORDS - 17, 8, 0, 16, &first), "too few words");
    CHECK(st->full == full + 2, "no room counted %u times", st->full - full);
    o = emit(&t[0], 1, s_pool[1] + WORDS - 60);
    CHECK(!o.handed, "handed over without room");
    psx_vc_ctx("SpyroDraw", 0, 0, (uintptr_t)o.rec, (uintptr_t)o.end, 0);
    walk(&o, 3, a);
    CHECK((a[0].ref & VREF_PERSP) && fabs(a[2].x - (OFX + 150 * 341 / 1100.0)) < 0.01, "not found in the table without room");
  }
  { /* a triangle the cull dropped with no area: its two corners on one pixel go
     * there, unless it would face away, or a corner's pixel isn't its own */
    static const VCacheVert v[3] = {{-0.4f, 0.3f, 900}, {0.45f, -0.2f, 950}, {0.1f, 0.2f, 1000}};
    const uint32_t p = 100 | 50u << 16, q = 90 | 20u << 16; /* a and b, c */
    uint32_t first;
    for (k = 0; k < 3; k++) {
      VcHand *const s = psx_vc_hand_begin(s_pool[0], sizeof s_pool[0], s_pool[0], 3, 0, 16, &first);
      const int shut = k == 0;
      if (!s) {
        CHECK(0, "no set for the dropped triangle");
        break;
      }
      memcpy(&s->v[first], v, sizeof v);
      if (k == 2)
        s->v[first + 1].w = -950; /* clamped */
      if (k == 1)
        psx_vc_hand_pin(s, first, first + 1, first + 2, p, p, q, 0); /* faces away */
      else
        psx_vc_hand_pin(s, first + 1, first, first + 2, p, p, q, 0);
      for (i = 0; i < 3; i++) {
        const VCacheVert *const o = &s->v[first + i];
        const int there = shut && i < 2;
        CHECK(o->dx == (there ? 0 : v[i].dx) && o->dy == (there ? 0 : v[i].dy) && fabsf(o->w) == v[i].w,
              "dropped triangle %d: corner %d at %g %g", k, i, o->dx, o->dy);
      }
      psx_vc_hand_end(s, s_pool[0] + 40, 0);
    }
  }
  for (k = 1; k < 3; k++) { /* a face drawn from both sides: pinned whichever way it turns */
    static const VCacheVert v[3] = {{-0.4f, 0.3f, 900}, {0.45f, -0.2f, 950}, {0.1f, 0.2f, 1000}};
    const uint32_t p = 100 | 50u << 16, q = 90 | 20u << 16;
    uint32_t first;
    VcHand *const s = psx_vc_hand_begin(s_pool[0], sizeof s_pool[0], s_pool[0], 3, 0, 16, &first);
    if (!s) {
      CHECK(0, "no set for the two-sided triangle");
      break;
    }
    memcpy(&s->v[first], v, sizeof v);
    psx_vc_hand_pin(s, first + (k == 1), first + (k != 1), first + 2, p, p, q, 1);
    CHECK(s->v[first].dx == 0 && s->v[first + 1].dy == 0 && s->v[first + 2].dx == v[2].dx,
          "a two-sided triangle dropped, order %d: its corners stay apart", k);
    psx_vc_hand_end(s, s_pool[0] + 40, 0);
  }
  for (k = 0; k < 3; k++) { /* three corners in a line: pinned if the triangle faces the camera, left if not */
    static const uint32_t xy[3] = {100 | 50u << 16, 104 | 52u << 16, 108 | 54u << 16};
    uint32_t first;
    VcHand *const s = psx_vc_hand_begin(s_pool[0], sizeof s_pool[0], s_pool[0], 3, 0, 16, &first);
    if (!s) {
      CHECK(0, "no set for the triangle in a line");
      break;
    }
    for (i = 0; i < 3; i++)
      s->v[first + (uint32_t)i] = (VCacheVert){0.1f, i == 1 ? (k == 1 ? 0.4f : -0.4f) : 0.1f, 900};
    psx_vc_hand_pin(s, first, first + 1, first + 2, xy[0], xy[1], xy[2], k == 2);
    for (i = 0; i < 3; i++)
      CHECK((s->v[first + (uint32_t)i].dy == 0) == (k != 1), "a triangle in a line, case %d: corner %d at %.1f", k, i,
            s->v[first + (uint32_t)i].dy);
    psx_vc_hand_end(s, s_pool[0] + 40, 0);
  }
  { /* psx_vc_hand_pin leaves what the plain test does (corners in any order, one, two or three on the pixel) */
    static const uint32_t px[4][3] = {{0, 0, 1}, {1, 0, 0}, {0, 1, 0}, {0, 0, 0}};
    uint32_t seed = 1, first, pins = 0;
    VcHand *const s = psx_vc_hand_begin(s_pool[0], sizeof s_pool[0], s_pool[0], 6, 0, 16, &first);
    for (k = 0; s && k < 4000; k++) {
      const uint32_t p0 = 100 | 50u << 16, p1 = (uint32_t)(94 + k % 13) | (uint32_t)(47 + k % 7) << 16;
      uint32_t xy[3];
      int j;
      for (j = 0; j < 3; j++) {
        VCacheVert *const o = &s->v[first + (uint32_t)j];
        xy[j] = px[k & 3][j] ? p1 : p0;
        o->dx = (float)(int)((seed = seed * 1103515245u + 12345u) >> 16 & 1023) * (1.0f / 1024) - 0.5f;
        o->dy = (float)(int)((seed = seed * 1103515245u + 12345u) >> 16 & 1023) * (1.0f / 1024) - 0.5f;
        o->w = k % 50 == 7 && j == k % 3 ? (k & 64 ? 0 : -900.0f) : 900;
        s->v[first + 3 + (uint32_t)j] = *o;
      }
      psx_vc_hand_pin(s, first, first + 1, first + 2, xy[0], xy[1], xy[2], 0);
      pin_plain(s, first + 3, first + 4, first + 5, xy[0], xy[1], xy[2]);
      CHECK(!memcmp(&s->v[first], &s->v[first + 3], 3 * sizeof s->v[0]), "dropped triangle %d: the two tests differ", k);
      pins += s->v[first].dx == 0 && s->v[first].dy == 0;
    }
    CHECK(!s || (s->pins > 1000 && s->tests == 4000 && pins > 500), "%u tests", s ? s->tests : 0);
    if (s)
      psx_vc_hand_end(s, s_pool[0] + 40, 0);
  }
  { /* #376: a draw of many models: one, one off the screen whole, one with no room (in the table), a square that
     * faces the screen nearer than H / 2 */
    const NgteProj pr = proj();
    const uint32_t mo = st->models, full = st->full, lost = st->lost, walked = st->walked;
    uint32_t *wp = s_pool[0], first = 0, n0, at;
    VcHand *s;
    float cam[8][3];
    Rec r[3];
    psx_vcache_ot_done(); /* the table without the cases' before */
    psx_vcache_set_handover(2);
    s = psx_vc_hand_begin(s_pool[0], sizeof s_pool[0], wp, 0, 0, 0, &first);
    CHECK(s != NULL, "no set for a draw of many");
    if (s) {
      wp += VC_HAND_HEAD;
      psx_vc_hand_proj(s, pr.ofx, pr.ofy, pr.h);
      memset(r, 0, sizeof r);
      for (k = 0; k < 3; k++) {
        const int corner[4] = {k == 2 ? 4 : 0, 2, 3, 0}; /* the square's centre: 4, near */
        int own;
        if (k == 1) { /* off the screen: its entries are the next one's */
          n0 = s->n;
          CHECK(psx_vc_hand_model(s, wp, 8, 0, 16, &first), "no room for the second model");
          psx_vc_hand_unmodel(s, first);
          CHECK(s->n == n0, "a model dropped whole keeps its entries");
        }
        own = psx_vc_hand_model(s, wp, k == 1 ? VC_HAND_VERTS : 8, 1, 16, &first);
        CHECK(own == (k != 1), "model %d: room %d", k, own);
        if (!own)
          psx_vc_hand_full(s);
        for (i = 0; i < 8; i++) {
          /* the model without room is twice as far, on the same pixels */
          const int far_[3] = {v[i][0] * 2, v[i][1] * 2, v[i][2] * 2};
          const NgteRtp t = rtp(&pr, own ? v[i] : far_, !own);
          int near_ = 0;
          if (own)
            near_ = psx_vc_hand_vert(s, first + (uint32_t)i, t.m1, t.m2, t.m3, t.sz3, t.flag, t.sxy, cam[i]);
          CHECK(!own || near_ == (i == 4 || i == 5), "vertex %d: near %d", i, near_);
          for (at = 0; at < 3; at++)
            if (corner[at] == i)
              wp[VC_HAND_NAMES + 3 + 3 * at] = t.sxy;
        }
        r[k].rec = wp + VC_HAND_NAMES;
        r[k].rec[0] = 0xFFFFFFFFu, r[k].rec[1] = k == 2 ? 5 : 6;
        if (k == 2) { /* four corners, 3 and 5 pixels from the centre */
          const uint32_t c = r[k].rec[3];
          for (i = 0; i < 4; i++) {
            r[k].rec[3 + 3 * i] = ((c + (i & 1 ? 3u : -3u)) & 0xFFFF) | ((c >> 16) + (i & 2 ? 5u : -5u)) << 16;
            r[k].xy[i == 2 ? 3 : i == 3 ? 2 : i] = (short *)&r[k].rec[3 + 3 * i];
          }
          at = psx_vc_hand_centre(s, cam[4], c);
          psx_vc_hand_name(s, wp, at, at, at, at);
          r[k].end = r[k].rec + 14;
        } else {
          for (i = 0; i < 3; i++)
            r[k].xy[i] = (short *)&r[k].rec[3 + 3 * i];
          if (own)
            psx_vc_hand_name(s, wp, first, first + 2, first + 3, first);
          else
            psx_vc_hand_unnamed(s, wp);
          r[k].end = r[k].rec + 11;
        }
        wp = r[k].end;
      }
      psx_vc_hand_end(s, wp, 24);
      CHECK(st->models == mo + 3 && st->full == full + 1, "%u models, %u without room", st->models - mo,
            st->full - full);
      psx_vc_ctx("MobyDraw", 0, 0, (uintptr_t)s_pool[0], (uintptr_t)wp, 0);
      walk(&r[0], 3, a);
      want("a model of many", &t[0], a);
      walk(&r[1], 3, a);
      CHECK(st->lost == lost + 1 && st->walked == walked + 1, "the model without room: %u looked up, %u answered",
            st->lost - lost, st->walked - walked);
      CHECK((a[0].ref & VREF_PERSP) && fabs(a[2].x - (OFX + 150 * 341 / 1100.0)) < 0.01,
            "the model without room isn't in the table");
      CHECK(r[0].rec[9] == r[1].rec[9] && fabs(a[2].w - 2200) < 1, "the model without room: depth %.1f on a pixel of the first's",
            a[2].w);
      walk(&r[0], 3, a);
      want("a model on the pixels of one without room", &t[0], a);
      walk(&r[2], 4, a);
      for (i = 0; i < 4; i++)
        CHECK(fabs(a[i].x - (OFX + 30 * 341 / 90.0 + (i & 1 ? 3 : -3))) < 0.003 &&
                  fabs(a[i].y - (OFY - 20 * 341 / 90.0 + (i & 2 ? 5 : -5))) < 0.003 && fabs(a[i].w - 90) < 0.01,
              "the square's corner %d at %.3f %.3f depth %.2f", i, a[i].x, a[i].y, a[i].w);
      { /* a moby's record whose set a later list wrote over is counted */
        const uint32_t stale = st->stale;
        s_pool[0][1] ^= 1;
        walk(&r[0], 3, a);
        CHECK(st->stale == stale + 1, "a moby's record without its set: %u counted", st->stale - stale);
      }
    }
    psx_vcache_set_handover(1);
  }
  { /* #329, #348: a moby's shadow, a fan of four triangles round its centre, its corners moved a line up or down;
     * a glow, whose rim is the centre and an offset; a corner nearer than H / 2; one behind the eye */
    static const int c[8][3] = {{100, 60, 1000}, {180, 58, 1100}, {96, 66, 1180}, {20, 64, 1090},
                                {104, 55, 910},  {30, 21, 90},    {40, 30, -200}, {-300, 40, 900}};
    static const int line[5] = {0, 1, -1, 1, -1};
    const NgteProj pr = proj();
    const uint32_t walked = st->walked;
    uint32_t *wp = s_pool[0], first = 0, key[8];
    Ans e[4][3];
    Rec r[7];
    VcHand *s;
    psx_vcache_ot_done();
    psx_vcache_set_handover(3);
    s = psx_vc_hand_begin(s_pool[0], sizeof s_pool[0], wp, 0, 0, 0, &first);
    CHECK(s && psx_vc_hand_model(s, wp + VC_HAND_HEAD, 8, 0, 7 * (11 + VC_HAND_NAMES), &first), "no set for a shadow");
    if (s) {
      wp += VC_HAND_HEAD;
      psx_vc_hand_proj(s, pr.ofx, pr.ofy, pr.h);
      for (i = 0; i < 8; i++) {
        const NgteRtp t = rtp(&pr, c[i], 0);
        key[i] = i < 5 ? t.sxy + (uint32_t)line[i] * 0x10000u : t.sxy;
        psx_vc_hand_point(s, first + (uint32_t)i, t.m1, t.m2, t.m3, t.sz3, t.flag, key[i], i == 7 || key[i] != t.sxy);
      }
      for (k = 0; k < 7; k++) {
        /* the fan; a triangle to the near point; the glow; one to the point behind the eye */
        const uint32_t at[3] = {k == 5 ? 7u : 0u, k < 4 ? 1u + (uint32_t)k : k == 5 ? 7u : 1u,
                                k < 4 ? 1u + (uint32_t)(k + 1) % 4 : k == 4 ? 5u : k == 5 ? 7u : 6u};
        r[k].rec = wp + VC_HAND_NAMES;
        r[k].rec[0] = 0xFFFFFFFFu, r[k].rec[1] = 6;
        for (i = 0; i < 3; i++) {
          r[k].rec[3 + 3 * i] = key[at[i]];
          r[k].xy[i] = (short *)&r[k].rec[3 + 3 * i];
        }
        if (k == 5) { /* 25 pixels right, then 17 right and 11 down */
          r[k].rec[6] = key[7] + 25;
          r[k].rec[9] = key[7] + 17 + (11u << 16);
        }
        psx_vc_hand_name(s, wp, first + at[0], first + at[1], first + at[2], first);
        wp = r[k].rec + 11;
      }
      psx_vc_hand_end(s, wp, 8);
      for (k = 0; k < 4; k++) {
        const int at[3] = {0, 1 + k, 1 + (k + 1) % 4};
        walk(&r[k], 3, e[k]);
        for (i = 0; i < 3; i++) {
          const int *const q = c[at[i]];
          CHECK(fabs(e[k][i].x - (OFX + (double)q[0] * H / q[2])) < 0.003 &&
                    fabs(e[k][i].y - (OFY + (double)q[1] * H / q[2])) < 0.003 && fabs(e[k][i].w - q[2]) < 0.01,
                "shadow triangle %d: corner %d at %.3f %.3f depth %.1f, want %.3f %.3f %d", k, i, e[k][i].x, e[k][i].y,
                e[k][i].w, OFX + (double)q[0] * H / q[2], OFY + (double)q[1] * H / q[2], q[2]);
          CHECK((e[k][i].ref & (VREF_POLY | VREF_PERSP)) == (VREF_POLY | VREF_PERSP) &&
                    !(e[k][i].ref & VREF_CLAMP) == !line[at[i]],
                "shadow triangle %d: corner %d ref %08x", k, i, e[k][i].ref);
        }
      }
      for (k = 0; k < 4; k++) /* triangle k's last corner is the next one's second */
        CHECK(same(&e[k][2], &e[(k + 1) & 3][1], 1) && same(&e[k][0], &e[(k + 1) & 3][0], 1),
              "shadow triangles %d and %d don't meet", k, (k + 1) & 3);
      walk(&r[4], 3, a); /* D327's cap is the models' */
      CHECK(fabs(a[2].x - (OFX + 30.0 * H / 90)) < 0.003 && fabs(a[2].y - (OFY + 21.0 * H / 90)) < 0.003 &&
                fabs(a[2].w - 90) < 0.01,
            "a shadow's corner near the camera at %.3f %.3f depth %.2f", a[2].x, a[2].y, a[2].w);
      walk(&r[5], 3, a);
      for (i = 0; i < 3; i++)
        CHECK(fabs(a[i].x - (OFX - 300.0 * H / 900 + (i == 1 ? 25 : i == 2 ? 17 : 0))) < 0.003 &&
                  fabs(a[i].y - (OFY + 40.0 * H / 900 + (i == 2 ? 11 : 0))) < 0.003 && fabs(a[i].w - 900) < 0.01 &&
                  (a[i].ref & VREF_CLAMP),
              "the glow's corner %d at %.3f %.3f depth %.1f ref %08x", i, a[i].x, a[i].y, a[i].w, a[i].ref);
      walk(&r[6], 3, a);
      CHECK(!(a[0].ref & VREF_PERSP) && !(a[2].ref & VREF_CLAMP) && a[2].x == (int16_t)key[6] + 0.5 && a[0].w == 1,
            "a shadow's corner behind the eye at %.3f, key %d", a[2].x, (int16_t)key[6]);
      CHECK(st->walked == walked + 7, "%u of a shadow's 7 answered", st->walked - walked);
      for (i = 0; i < 4; i++) { /* each renderer's record whose set a later list wrote over is counted */
        static const char *const who[4] = {"SpyroShadow", "MobyShadows", "GlowsAndSparkles", "DragonRing"};
        const uint32_t stale = st->stale;
        psx_vcache_ot_done();
        psx_vc_ctx(who[i], 0, 0, (uintptr_t)s_pool[0], (uintptr_t)wp, 0);
        s_pool[0][1] ^= 1;
        walk(&r[0], 3, a);
        s_pool[0][1] ^= 1;
        CHECK(st->stale == stale + 1, "%s's record without its set: %u counted", who[i], st->stale - stale);
      }
    }
    psx_vcache_set_handover(1);
  }
  { /* #380: lit mobys: a draw of two models, the second a HUD model with a screen offset of its own */
    static const int off[2][2] = {{OFX, OFY}, {OFX - 90, OFY + 35}};
    static const int at[3] = {0, 2, 3};
    const uint32_t walked = st->walked;
    uint32_t *wp = s_pool[0], first = 0;
    Rec r[2];
    VcHand *s;
    psx_vcache_ot_done();
    psx_vcache_set_handover(5);
    CHECK(g_vc_handover == 4 && g_pres_vc_handover == 4, "handover=5 is mode %d", g_vc_handover);
    s = psx_vc_hand_begin(s_pool[0], sizeof s_pool[0], wp, 0, 0, 0, &first);
    CHECK(s != NULL, "no set for the lit mobys");
    if (s) {
      wp += VC_HAND_HEAD;
      for (k = 0; k < 2; k++) {
        NgteProj pr = proj();
        pr.ofx = off[k][0] << 16, pr.ofy = off[k][1] << 16;
        ngte_proj_regen(&pr);
        CHECK(psx_vc_hand_model(s, wp, 8, 0, 11 + VC_HAND_NAMES, &first), "no room for lit moby %d", k);
        psx_vc_hand_proj(s, pr.ofx, pr.ofy, pr.h);
        r[k].rec = wp + VC_HAND_NAMES;
        r[k].rec[0] = 0xFFFFFFFFu, r[k].rec[1] = 6;
        for (i = 0; i < 8; i++) {
          const NgteRtp t = rtp(&pr, v[i], 0);
          int j;
          psx_vc_hand_vert(s, first + (uint32_t)i, t.m1, t.m2, t.m3, t.sz3, t.flag, t.sxy, NULL);
          for (j = 0; j < 3; j++)
            if (at[j] == i) {
              r[k].rec[3 + 3 * j] = t.sxy;
              r[k].xy[j] = (short *)&r[k].rec[3 + 3 * j];
            }
        }
        psx_vc_hand_name(s, wp, first, first + 2, first + 3, first);
        wp = r[k].rec + 11;
      }
      psx_vc_hand_end(s, wp, 16);
      for (k = 0; k < 2; k++) {
        walk(&r[k], 3, a);
        for (i = 0; i < 3; i++) {
          const int *const q = v[at[i]];
          CHECK(fabs(a[i].x - (off[k][0] + (double)q[0] * H / q[2])) < 0.003 &&
                    fabs(a[i].y - (off[k][1] + (double)q[1] * H / q[2])) < 0.003 && fabs(a[i].w - q[2]) < 0.01,
                "lit moby %d: corner %d at %.3f %.3f depth %.1f", k, i, a[i].x, a[i].y, a[i].w);
        }
      }
      CHECK(st->walked == walked + 2, "%u of the lit mobys' 2 answered", st->walked - walked);
      for (k = 3; k < 5; k++) { /* a record whose set a later list wrote over: theirs from mode 4 on */
        const uint32_t stale = st->stale;
        psx_vcache_set_handover(k);
        psx_vcache_ot_done();
        psx_vc_ctx("LitDraw", 0, 0, (uintptr_t)s_pool[0], (uintptr_t)wp, 0);
        s_pool[0][1] ^= 1;
        walk(&r[0], 3, a);
        s_pool[0][1] ^= 1;
        CHECK(st->stale == stale + (k == 4), "mode %d: a lit moby's record without its set: %u counted", k,
              st->stale - stale);
      }
    }
    psx_vcache_set_handover(1);
  }
  for (k = 0; k < 6; k++) { /* a lit quad dropped whole: a half without area is pinned if it faces the camera */
    /* k 0 to 2: the first half's corners 0 and 1 share a pixel; 3 to 5: the second's, 1 and 3; it faces the
     * camera, away, and, last, m or m2 says that it has an area */
    const int half = k / 3, away = k % 3 == 1, area = k % 3 == 2, p0 = half ? 1 : 0, p1 = half ? 3 : 1;
    const uint32_t p = 100 | 50u << 16, q = 90 | 20u << 16;
    const float x = away ? -0.4f : 0.4f;
    uint32_t first, id[4], xy[4] = {110 | 90u << 16, 0, q, 120 | 95u << 16};
    VcHand *const s = psx_vc_hand_begin(s_pool[0], sizeof s_pool[0], s_pool[0], 4, 0, 16, &first);
    if (!s) {
      CHECK(0, "no set for the dropped quad");
      break;
    }
    for (i = 0; i < 4; i++) {
      id[i] = first + (uint32_t)i;
      s->v[id[i]] = (VCacheVert){0.1f, 0.2f, 900};
    }
    xy[p0] = xy[p1] = p;
    s->v[id[p0]].dx = x, s->v[id[p1]].dx = -x; /* faces with p1 left of p0: the third corner is above them */
    psx_vc_hand_drop(s, id, xy, half || area ? -5 : 0, half && !area ? 0 : 5);
    for (i = 0; i < 4; i++) {
      const int pinned = k % 3 == 0 && (i == p0 || i == p1);
      CHECK((s->v[id[i]].dx == 0 && s->v[id[i]].dy == 0) == pinned, "dropped quad %d: corner %d at %g %g", k, i,
            s->v[id[i]].dx, s->v[id[i]].dy);
    }
    psx_vc_hand_end(s, s_pool[0] + 40, 0);
  }
  { /* #382: the twins of a pinned vertex go with it: draws of two models, the second a HUD model with a screen
     * offset of its own, their vertices projected. 0 and 1 share a pixel with an area between them that faces the
     * camera (1 0 2: dropped, pinned); 3 is 0 again and 6 is 1 again (twins, not the entry beside it); 4 is on
     * their pixel elsewhere; 5 is 0's place counted from another pixel, at the same depth; 7 has 0's place at
     * another depth */
    static const int tv[8][3] = {{-19, 11, 4 * H}, {-18, 9, 4 * H}, {-100, -200, 4 * H}, {-19, 11, 4 * H},
                                 {-17, 11, 4 * H}, {-59, 51, 4 * H}, {-18, 9, 4 * H},    {-38, 22, 8 * H}};
    static const int off[2][2] = {{OFX, OFY}, {OFX - 90, OFY + 35}};
    const int mode0 = g_vc_handover;
    int mode, pins;
    for (mode = 1; mode < 5; mode++)
      for (pins = 0; pins < 2; pins++) {
        const uint32_t twins = st->twins, crowded = st->crowded;
        uint32_t *wp = s_pool[0], at[2] = {0, 0};
        VCacheVert was[2][8];
        VcHand *s;
        int m;
        psx_vcache_set_handover(mode);
        g_vc_hand_pins = pins;
        psx_vcache_ot_done();
        s = psx_vc_hand_begin(s_pool[0], sizeof s_pool[0], wp, 0, 0, 0, &at[0]);
        if (!s) {
          CHECK(0, "no set for the twins");
          break;
        }
        wp += VC_HAND_HEAD;
        for (m = 0; m < 2; m++) {
          NgteProj pr = proj();
          uint32_t kv[8];
          pr.ofx = off[m][0] << 16, pr.ofy = off[m][1] << 16;
          ngte_proj_regen(&pr);
          CHECK(psx_vc_hand_model(s, wp, 8, 0, 16, &at[m]), "no room for the twins' model %d", m);
          psx_vc_hand_proj(s, pr.ofx, pr.ofy, pr.h);
          for (i = 0; i < 8; i++) {
            const NgteRtp q = rtp(&pr, tv[i], 0);
            psx_vc_hand_vert(s, at[m] + (uint32_t)i, q.m1, q.m2, q.m3, q.sz3, q.flag, q.sxy, NULL);
            kv[i] = q.sxy;
          }
          memcpy(was[m], &s->v[at[m]], sizeof was[m]);
          CHECK(kv[0] == kv[1] && kv[0] == kv[4] && kv[0] != kv[5] && kv[0] == kv[7] && was[m][0].dx == was[m][5].dx &&
                    was[m][0].dy == was[m][5].dy && was[m][0].w == was[m][5].w && was[m][0].dx == was[m][7].dx &&
                    was[m][0].dy == was[m][7].dy && was[m][0].dx != was[m][4].dx,
                "the twins' model %d isn't what it should be", m);
          psx_vc_hand_pin(s, at[m] + 1, at[m], at[m] + 2, kv[1], kv[0], kv[2], 0);
          wp += 16;
        }
        psx_vc_hand_end(s, wp, 16);
        for (m = 0; m < 2; m++)
          for (i = 0; i < 8; i++) {
            const VCacheVert *const o = &s->v[at[m] + (uint32_t)i], *const w = &was[m][i];
            const int there = pins && (i < 2 || (mode >= 2 && (i == 3 || i == 6)));
            CHECK(o->dx == (there ? 0 : w->dx) && o->dy == (there ? 0 : w->dy) && o->w == w->w,
                  "mode %d, pins %d, model %d: vertex %d at %g %g", mode, pins, m, i, o->dx, o->dy);
          }
        CHECK(st->twins == twins + (pins && mode >= 2 ? 4 : 0) && st->crowded == crowded,
              "mode %d, pins %d: %u twins counted", mode, pins, st->twins - twins);
      }
    g_vc_hand_pins = 1;
    psx_vcache_set_handover(4);
    for (k = 0; k < 2; k++) { /* a model as large as there is room for, all of it pinned, and one larger: its twins
                               * past the room stay, and it is counted; nothing else of it is touched */
      const uint32_t n = VC_HAND_MODEL + (k ? 40 : 0), crowded = st->crowded, p = 100 | 50u << 16;
      uint32_t *wp = s_pool[0], first = 0, j, wrong = 0;
      VcHand *s;
      psx_vcache_ot_done();
      s = psx_vc_hand_begin(s_pool[0], sizeof s_pool[0], wp, 0, 0, 0, &first);
      CHECK(s && psx_vc_hand_model(s, wp + VC_HAND_HEAD, n, 1, 16, &first), "no room for the large model");
      if (!s)
        break;
      for (j = 0; j < n; j++) { /* pairs of neighbours that differ; from n / 2 on the first half again */
        const uint32_t e = j % (n / 2);
        s->v[first + j] = (VCacheVert){(e & 1 ? 0.3f : -0.3f) + (float)e * (1.0f / 4096), 0.1f, 900};
        if (j < VC_HAND_MODEL)
          s->key[j] = p;
      }
      s->v[s->n++] = (VCacheVert){0, 0, 900}; /* the corner off their pixel */
      for (j = 0; j < (k ? n / 2 : n); j += 2) /* c above them, so it faces the camera with b left of a */
        psx_vc_hand_pin(s, first + j + 1, first + j, first + n, p, p, 100 | 20u << 16, 0);
      CHECK(s->npin == (k ? n / 2 : n), "%u of the large model's vertices noted", s->npin);
      psx_vc_hand_end(s, wp + 40, 0);
      for (j = 0; j < n; j++)
        wrong += (s->v[first + j].dx == 0 && s->v[first + j].dy == 0) != (j < VC_HAND_MODEL);
      CHECK(!wrong && st->crowded == crowded + (uint32_t)k, "a model of %u: %u vertices wrong, counted %u", n, wrong,
            st->crowded - crowded);
    }
    { /* the pinned one's place and depth on 253 other pixels (some fall in with it in the hash): none is its twin */
      const uint32_t p = 100 | 50u << 16, twins = st->twins;
      uint32_t *wp = s_pool[0], first = 0, j, wrong = 0;
      VcHand *s;
      psx_vcache_ot_done();
      s = psx_vc_hand_begin(s_pool[0], sizeof s_pool[0], wp, 0, 0, 0, &first);
      CHECK(s && psx_vc_hand_model(s, wp + VC_HAND_HEAD, VC_HAND_MODEL, 0, 16, &first), "no room for the pixels' model");
      if (s) {
        for (j = 0; j < VC_HAND_MODEL; j++) {
          s->v[first + j] = (VCacheVert){j == 1 ? 0.3f : -0.3f, 0.1f, 900};
          s->key[j] = j < 2 ? p : p + j % 16 + (j / 16 << 16);
        }
        psx_vc_hand_pin(s, first + 1, first, first + 2, p, p, 100 | 20u << 16, 0);
        psx_vc_hand_model(s, wp + VC_HAND_HEAD, 1, 0, 16, &j); /* (the next one ends it: here the mutants are in) */
        psx_vc_hand_end(s, wp + 40, 0);
        for (j = 0; j < VC_HAND_MODEL; j++)
          wrong += (s->v[first + j].dx == 0) != (j < 2 || s->key[j] == p);
        CHECK(!wrong && st->twins == twins, "%u of the pixels' model wrong, %u twins counted", wrong, st->twins - twins);
      }
    }
    psx_vcache_set_handover(mode0);
  }
  { /* a pool written past its last record's start has no room */
    const size_t bytes = 1024 * 4;
    uint32_t first;
    CHECK(!psx_vc_hand_begin(s_pool[1], bytes, s_pool[1] + 1026, 0, 0, 0, &first), "a draw begun past a full pool");
  }
  { /* #387: the log's line says what refused: a whole draw, then a model of a draw of many (after its first, which
     * fits), each with one limit out of room, or several: the first of ranges, entries and pool words counts */
    static const struct {
      const char *what;
      int before;                  /* draws in the list already */
      uint32_t draw[3], model[3];  /* vertices, more, words; 0 vertices: no such model */
      unsigned full, no[VCH_N];
    } c[] = {
        {"entries", 0, {VC_HAND_VERTS, 1, 2}, {VC_HAND_VERTS - 8, 1, 16}, 2, {2, 0, 0}},
        {"ranges", VC_HAND_RANGES, {1, 0, 2}, {0, 0, 0}, 1, {0, 1, 0}},
        {"pool words", 0, {1, 0, WORDS}, {8, 0, WORDS}, 2, {0, 0, 2}},
        {"ranges, entries and pool words", VC_HAND_RANGES, {VC_HAND_VERTS, 1, WORDS}, {0, 0, 0}, 1, {0, 1, 0}},
        {"entries and pool words", 0, {VC_HAND_VERTS, 1, WORDS}, {VC_HAND_VERTS - 8, 1, WORDS}, 2, {2, 0, 0}},
    };
    uint32_t *const pool = s_pool[0];
    unsigned f[L_N];
    uint32_t first;
    VcHand *s;
    lines(0);
    for (k = 0; k < (int)(sizeof c / sizeof c[0]); k++) {
      uint32_t *wp = pool;
      for (i = 0; i < c[k].before; i++, wp += VC_HAND_HEAD + 2) {
        s = psx_vc_hand_begin(pool, sizeof s_pool[0], wp, 1, 0, 2, &first);
        CHECK(s != NULL, "%s: no room for draw %d", c[k].what, i);
        if (s)
          psx_vc_hand_end(s, wp + VC_HAND_HEAD + 2, 0);
      }
      CHECK(!psx_vc_hand_begin(pool, sizeof s_pool[0], wp, c[k].draw[0], c[k].draw[1], c[k].draw[2], &first),
            "%s: a draw handed over without room", c[k].what);
      if (c[k].model[0] && (s = psx_vc_hand_begin(pool, sizeof s_pool[0], pool, 0, 0, 0, &first)) != NULL) {
        CHECK(psx_vc_hand_model(s, pool + 2, 8, 0, 16, &first), "%s: no room for the first model", c[k].what);
        CHECK(!psx_vc_hand_model(s, pool + 18, c[k].model[0], c[k].model[1], c[k].model[2], &first),
              "%s: a model handed over without room", c[k].what);
        psx_vc_hand_full(s);
        psx_vc_hand_end(s, pool + 40, 0);
      }
      lines(0);
      CHECK(line(0, f), "the line isn't as it should be: %s", s_line[0]);
      CHECK(f[L_FULL] == c[k].full && !memcmp(&f[L_NO], c[k].no, sizeof c[k].no),
            "%s: %u without room, for lack of entries %u, ranges %u, pool words %u", c[k].what, f[L_FULL], f[L_NO],
            f[L_NO + 1], f[L_NO + 2]);
      CHECK(!s_line[1][0], "%s: a line of the presenter's: %s", c[k].what, s_line[1]);
    }
    /* no limit's: a third pool, a model its renderer doesn't ask for */
    CHECK(!psx_vc_hand_begin(s_pool[2], sizeof s_pool[2], s_pool[2], 1, 0, 2, &first), "a third pool handed over");
    s = psx_vc_hand_begin(pool, sizeof s_pool[0], pool, 0, 0, 0, &first);
    CHECK(s != NULL, "no set for the last draw");
    if (s) {
      psx_vc_hand_full(s);
      psx_vc_hand_end(s, pool + 40, 0);
    }
    lines(0);
    CHECK(line(0, f) && f[L_FULL] == 2 && !f[L_NO] && !f[L_NO + 1] && !f[L_NO + 2],
          "no limit's: %u without room, for lack of entries %u, ranges %u, pool words %u", f[L_FULL], f[L_NO],
          f[L_NO + 1], f[L_NO + 2]);
  }
  { /* ... and how full a set got: the most a draw of the window left in it (or held before it dropped a model whole).
     * A window with a smaller list says so; one with no draw has no line; the run's is the most of all windows */
    uint32_t *const pool = s_pool[0];
    unsigned f[L_N];
    uint32_t first;
    VcHand *s;
    if ((s = psx_vc_hand_begin(pool, sizeof s_pool[0], pool, 8, 0, 16, &first)) != NULL)
      psx_vc_hand_end(s, pool + 30, 0);
    if ((s = psx_vc_hand_begin(pool, sizeof s_pool[0], pool + 30, 0, 0, 0, &first)) != NULL) {
      CHECK(psx_vc_hand_model(s, pool + 32, 300, 0, 16, &first), "no room for the large model");
      psx_vc_hand_unmodel(s, first);
      CHECK(psx_vc_hand_model(s, pool + 32, 20, 0, 16, &first), "no room for the small model");
      psx_vc_hand_end(s, pool + 90, 0);
    }
    if ((s = pres_vc_hand_begin(s_pool[2], sizeof s_pool[2], s_pool[2], 77, 0, 16, &first)) != NULL)
      pres_vc_hand_end(s, s_pool[2] + 50, 0);
    lines(0);
    CHECK(line(0, f) && f[L_DRAWS] == 2 && f[L_TOP] == 8 + 300 && f[L_TOP + 2] == 2 && f[L_TOP + 4] == 90,
          "two draws: the most %u entries, %u ranges, %u pool words", f[L_TOP], f[L_TOP + 2], f[L_TOP + 4]);
    CHECK(f[L_TOP + 1] == VC_HAND_VERTS && f[L_TOP + 3] == VC_HAND_RANGES && f[L_TOP + 5] == WORDS,
          "a set's size: %u entries, %u ranges, %u pool words", f[L_TOP + 1], f[L_TOP + 3], f[L_TOP + 5]);
    CHECK(line(1, f) && f[L_DRAWS] == 1 && f[L_VERTS] == 77 && f[L_TOP] == 77 && f[L_TOP + 2] == 1 && f[L_TOP + 4] == 50,
          "the presenter's draw: the most %u entries, %u ranges, %u pool words", f[L_TOP], f[L_TOP + 2], f[L_TOP + 4]);
    if ((s = psx_vc_hand_begin(pool, sizeof s_pool[0], pool, 5, 0, 16, &first)) != NULL)
      psx_vc_hand_end(s, pool + 20, 0);
    lines(0);
    CHECK(line(0, f) && f[L_DRAWS] == 1 && f[L_TOP] == 5 && f[L_TOP + 2] == 1 && f[L_TOP + 4] == 20,
          "the smaller list after it: the most %u entries, %u ranges, %u pool words", f[L_TOP], f[L_TOP + 2], f[L_TOP + 4]);
    lines(0);
    CHECK(!s_line[0][0] && !s_line[1][0], "a line without a draw: %s%s", s_line[0], s_line[1]);
    lines(1); /* (the cases above filled the ranges) */
    CHECK(line(0, f) && f[L_TOP] >= 8 + 300 && f[L_TOP + 2] == VC_HAND_RANGES && f[L_TOP + 4] >= 90,
          "the run's most: %u entries, %u ranges, %u pool words", f[L_TOP], f[L_TOP + 2], f[L_TOP + 4]);
  }
  { /* the presenter's polygons read its own set, the game's the game's */
    const Rec o = emit(&t[0], 0, s_pool[0]);
    const uint32_t mine = g_vc_hand_stats[1].walked;
    Rec p;
    psx_vcache_pres_begin(1);
    p = emit(&t[3], 2, s_pool[2]);
    walk(&p, 4, a);
    want("the presenter's", &t[3], a);
    walk(&o, 3, a);
    CHECK(g_vc_hand_stats[1].walked == mine + 1, "the presenter's walk read the game's set");
    psx_vcache_ot_done();
    walk(&o, 3, a);
    want("the game's after it", &t[0], a);
  }
  psx_vcache_set_handover(0);
  {
    const Rec o = emit(&t[0], 0, s_pool[0]);
    const uint32_t walked = st->walked;
    walk(&o, 3, a);
    CHECK(st->walked == walked, "answered with handover=0");
  }
  { /* #400: near_split=1 alone: the ground's draw answers with the depth as it is, below 0 behind the
     * eye and never 0; another draw of the pool, in its place after it, as before */
    static const float p[4][3] = {{100, 50, 700}, {-300, 20, -40.5f}, {60, 90, 0}, {5, -7, 1.25f}};
    static const uint32_t key[4] = {304 | 144u << 16, 0xFC00u | 0x3FFu << 16, 0x3FFu | 0x3FFu << 16, 100 | 0xFFF0u << 16};
    static const int c[2][3] = {{0, 1, 2}, {3, 1, 0}};
    int on, r;
    psx_vcache_set_near_split(1);
    for (on = 0; on < 2; on++) { /* and beside handover=4 */
      uint32_t *wp = s_pool[0], first, walked;
      VcHand *s;
      Rec o;
      psx_vcache_set_handover(on * 4);
      psx_vcache_ot_done();
      memset(s_pool[0], 0, 64 * 4);
      s = psx_vc_hand_begin(s_pool[0], sizeof s_pool[0], wp, 0, 0, 0, &first);
      CHECK(s != NULL, "near: no set");
      if (!s)
        break;
      wp += VC_HAND_HEAD;
      psx_vc_hand_proj(s, OFX << 16, OFY << 16, H);
      psx_vc_hand_exact(s);
      CHECK(psx_vc_hand_model(s, wp, 4, 0, 26, &first), "near: no room");
      for (i = 0; i < 4; i++)
        psx_vc_hand_eye(s, first + (uint32_t)i, p[i], key[i]);
      o.rec = wp + VC_HAND_NAMES;
      for (r = 0; r < 2; r++, wp += 13) {
        psx_vc_hand_name(s, wp, first + (uint32_t)c[r][0], first + (uint32_t)c[r][1], first + (uint32_t)c[r][2], 0);
        wp[2] = 0xFFFFFFFFu, wp[3] = 6;
        for (i = 0; i < 3; i++)
          wp[4 + 3 * i] = 0x808080, wp[5 + 3 * i] = key[c[r][i]], wp[6 + 3 * i] = 0x1234;
      }
      psx_vc_hand_end(s, wp, 0);
      walked = st->walked;
      for (r = 0; r < 2; r++, o.rec += 13) {
        for (i = 0; i < 3; i++)
          o.xy[i] = (short *)&o.rec[3 + 3 * i];
        walk(&o, 3, a);
        for (i = 0; i < 3; i++) {
          const float *const q = p[c[r][i]];
          const double w = q[2] == 0 ? 1e-3 : q[2];
          CHECK(a[i].ref == (VREF_POLY | VREF_PERSP | VREF_CLAMP), "near: corner %d ref %08x", i, a[i].ref);
          CHECK(fabs(a[i].w - w) < 1e-5, "near: corner %d depth %g, want %g", i, a[i].w, w);
          CHECK(fabs((a[i].x - OFX) * a[i].w / H - q[0]) < 0.01 && fabs((a[i].y - OFY) * a[i].w / H - q[1]) < 0.01,
                "near: corner %d at %g %g, depth %g", i, a[i].x, a[i].y, a[i].w);
        }
      }
      CHECK(st->walked == walked + 2, "near: %u answered", st->walked - walked);
      o.rec -= 13;
      { /* a later list in the pool: nothing is answered from the old set */
        const uint32_t keep = s_pool[0][1];
        s_pool[0][1] = 0;
        walk(&o, 3, a);
        CHECK(st->walked == walked + 2 && !(a[0].ref & VREF_CLAMP), "near: a later list's record drawn from the old set");
        s_pool[0][1] = keep;
      }
    }
    { /* #402: whole pieces keep the walk's screen positions even when depth
         spans more than 4:1. The repeated corners of a quad agree. */
      static const float z[4] = {31.5f, 92.75f, 503.25f, 155.0f};
      static const int order[4] = {0, 1, 3, 2};
      int n;
      for (n = 3; n <= 4; n++) {
        uint32_t *const wp = s_pool[0] + VC_HAND_HEAD;
        uint32_t first;
        VcHand *s;
        Rec o;
        psx_vcache_ot_done();
        memset(s_pool[0], 0, 64 * 4);
        s = psx_vc_hand_begin(s_pool[0], sizeof s_pool[0], s_pool[0], 0, 0, 0, &first);
        CHECK(s != NULL, "whole: no set");
        if (!s)
          break;
        s->r[s->nr - 1].exact = VC_HAND_DEPTH;
        o.rec = wp + n;
        for (i = 0; i < n; i++) {
          o.rec[3 + 3 * i] = key[i];
          o.xy[i] = (short *)&o.rec[3 + 3 * (n == 4 ? order[i] : i)];
        }
        psx_vc_hand_end(s, o.rec + 2 + 3 * n, 0);
        walk(&o, n, b); /* zero depths fall back to the ordinary walk */
        memcpy(wp, z, n * sizeof(float));
        walk(&o, n, a);
        for (i = 0; i < n; i++) {
          CHECK(a[i].w == z[i] && a[i].ref == (b[i].ref | VREF_PERSP), "whole: corner %d depth %g", i, a[i].w);
          CHECK(a[i].x == b[i].x && a[i].y == b[i].y, "whole: corner %d moved", i);
        }
        if (n == 4)
          CHECK(g_vcache_side[3].w == z[1] && g_vcache_side[4].w == z[2], "whole: repeated corners");
        wp[n - 1] = 0;
        walk(&o, n, a);
        for (i = 0; i < n; i++)
          CHECK(a[i].w == b[i].w && a[i].ref == b[i].ref, "whole: partial depth override");
        if (n == 3) {
          const NgteProj pr = proj();
          float actual[3];
          for (i = 0; i < 3; i++)
            o.rec[3 + 3 * i] = rtp(&pr, v[i ? i + 1 : 0], 1).sxy;
          walk(&o, n, b);
          CHECK(b[0].ref & VREF_PERSP, "whole: expected perspective in the control");
          for (i = 0; i < 3; i++)
            actual[i] = (float)b[i].w / 16;
          memcpy(wp, actual, sizeof actual);
          walk(&o, n, a);
          CHECK(same(a, b, n), "whole: common scale changed the walk");
          actual[1] *= 16;
          memcpy(wp, actual, sizeof actual);
          walk(&o, n, a);
          for (i = 0; i < 3; i++)
            CHECK(a[i].w == actual[i], "whole: mixed-scale corner %d depth %g", i, a[i].w);
        }
      }
    }
    psx_vcache_ot_done();
    memset(s_pool[0], 0, 64 * 4);
    { /* Spyro's draw where the ground's was */
      const Rec o = emit(&t[6], 0, s_pool[0]);
      walk(&o, 3, a);
      want("Spyro's after the ground's", &t[6], a);
    }
    psx_vcache_set_handover(0);
    psx_vcache_set_near_split(0);
    {
      const Rec o = emit(&t[0], 0, s_pool[0]);
      const uint32_t walked = st->walked;
      walk(&o, 3, a);
      CHECK(st->walked == walked, "answered with near_split=0");
    }
  }
  printf("test_vcache_hand: %s (%d)\n", s_fail ? "FAILED" : "ok", s_fail);
  return s_fail != 0;
}
