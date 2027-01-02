/* The wobble fix's table when it runs out of room (#378, #379): a corner the
 * grid moved on screen finds its own projection in a frame whose order log is
 * full, wherever its grid lies against the log's end; a corner on a pixel with
 * too many points is still left alone there (resolve); and a corner whose
 * projection found no free slot in its probe is found in the overflow, whatever
 * its renderer, instead of being guessed from the frame's order. And every
 * projection keeps its place in that order, one in the overflow and one with no
 * entry at all too: the places behind it stay where the grids expect them. And in a
 * frame with such keys two of the world's polygons draw a corner they share at one
 * place, whatever else each of them finds. With grid_corner=1 (#386) a corner the
 * grid moved finds its own projection when another point has an entry on that pixel.
 *
 * vcache.c itself, driven through gte_native.h's RTPS and psx_vcache_poly.
 * VC_FULL_GRID0=1: the same with grid_corner=0, without the rule's own cases (#401).
 * VC_FULL_MUTANT=27|28|31|32|43-52|58-65|82 (vcache.c VH_MUTANT; the test must fail): 27 the
 * order read to the log's end only; 28 the overflow read for SkyDraw's polygons
 * only; 31 an entry whose projections all lie past the log's end keeps the place
 * it had in an earlier frame; 32 the order not read again when the frame has
 * grown since; 44 a projection in the overflow takes no place in the order; 45 one
 * with no entry takes none; 46 that one's place names another's entry; 47 a corner on that
 * one's key is derived; 43 with no memory to note such keys, corners are derived in
 * their frame all the same; 48 a polygon that can't derive such a corner leaves it on
 * its pixel; 49 one that can takes the order's word for it, not its key's; 50 a corner
 * moved onto its pixel too, with no entry of its own, is forgotten; 51 a corner is
 * moved to a projection whose pixel has other points; 52 one beside a corner behind
 * the eye is moved too (#266); 58 a grid's corner is taken with one other of its piece's in
 * place, 59 with the last two corners looked for the other way round, 60 with another
 * point of the grid on a corner's pixel, 61 with every grid's row 3 long; 62 of two that
 * fit, the second; 63 only a corner's last eight projections are looked at; 64 a
 * corner the full table had no entry for counts as not in place, 65 the moved one is taken though its
 * new pixel is such a key. 82 counts two corners on one pixel twice. (30 and 42, no mutant: no memory for the places past
 * the log, which the test sets itself.) */
#include <math.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "gte_native.h"
#include "psx_gpu.h"
#include "psx_vcache.h"

static GrVertex s_vb[MAX_VERTEX_BUFFER_SIZE], s_other[6];
static PsxGpuWalk s_gw;
PsxGpuWalk *psx_gpu_game_walk(void) {
  s_gw.vb = s_vb;
  return &s_gw;
}
void PsyX_Log(const char *fmt, ...) { (void)fmt; }
int g_vh_test_mutant;
void vh_test_delay(void) {}
void vh_test_pause(int where) { (void)where; }

static int s_fail, s_checks;
#define CHECK(c, ...)                                                                              \
  do {                                                                                             \
    s_checks++;                                                                                    \
    if (!(c) && s_fail++ < 20) {                                                                   \
      printf("FAIL ");                                                                             \
      printf(__VA_ARGS__);                                                                         \
      putchar('\n');                                                                               \
    }                                                                                              \
  } while (0)

/* vcache.c's sizes (VC_LOG, VC_XLOG, VC_BITS, VC_PROBE) */
enum { H = 341, OFX = 256, OFY = 120, LOG = 8192, XLOG = 8192, BITS = 13, PROBE = 32, OV = 64, MAX = 6144 };

typedef struct {
  int x, y, z;
} Pt3;
static NgteProj s_p;
static int s_presenter; /* the frame is the in-between one */
static short s_pool[64][6]; /* the polygons' corners, as their records hold them */
static int s_np;

static void frame_begin(void) {
  if (s_presenter)
    (void)psx_vcache_pres_begin(1);
  else
    psx_vcache_ot_done();
  s_np = 0;
}
static void frame_end(void) {
  if (s_presenter)
    psx_vcache_ot_done();
}
static uint32_t rtps(Pt3 v) {
  const uint32_t vxy = (uint32_t)(v.x & 0xFFFF) | (uint32_t)v.y << 16, vz = (uint32_t)(v.z & 0xFFFF);
  NgteRtp t;
  if (!s_presenter)
    return ngte_rtps_w(&s_p, vxy, vz).sxy;
  t = ngte_rtps(&s_p, ngte_vx(vxy), ngte_vy(vxy), ngte_vz(vz));
  pres_vcache_ngte(&s_p, vxy, vz, &t);
  return t.sxy;
}
static double px(Pt3 v) { return OFX + v.x * (double)H / v.z; }
static double py(Pt3 v) { return OFY + v.y * (double)H / v.z; }

/* a polygon of renderer name with corners at keys (the walk's order); a[k]:
 * its corners' answers */
static void draw(const char *name, const uint32_t *keys, int n, VCacheVert *a) {
  static const int o4[4] = {0, 1, 5, 2};
  VCacheVert side[6];
  short *xy[4];
  GrVertex *const vb = s_presenter ? s_other : s_vb;
  int k;
  for (k = 0; k < n; k++) {
    xy[k] = s_pool[s_np + k];
    xy[k][0] = (short)keys[k], xy[k][1] = (short)(keys[k] >> 16);
  }
  (s_presenter ? pres_vc_ctx : psx_vc_ctx)(name, 0, 0, (uintptr_t)s_pool[s_np], (uintptr_t)s_pool[s_np + n], 0);
  s_np += n;
  memset(vb, 0, sizeof *vb * 6);
  memset(side, 0, sizeof side);
  psx_vcache_poly(vb, xy, n, side);
  for (k = 0; k < n; k++)
    a[k] = side[n == 4 ? o4[k] : k];
}

/* a at point v's own place, drawn under key */
static void at(const char *what, int i, const VCacheVert *a, uint32_t key, Pt3 v) {
  const double x = px(v) - (short)key - 0.5, y = py(v) - (short)(key >> 16) - 0.5;
  CHECK(fabs(a->dx - x) < 0.01 && fabs(a->dy - y) < 0.01 && fabs(a->w - v.z) < 0.02 * v.z,
        "%s %d: at %.2f %.2f depth %.0f, want %.2f %.2f depth %d", what, i, a->dx, a->dy, a->w, x, y, v.z);
}
static void on_pixel(const char *what, int i, const VCacheVert *a) {
  CHECK(a->dx == 0 && a->dy == 0, "%s %d: at %.2f %.2f, want its pixel", what, i, a->dx, a->dy);
}

/* a 3x3 grid as the world's renderer projects one: a floor, its rows deeper */
static void grid(Pt3 g[9], int x0, int z0) {
  int i;
  for (i = 0; i < 9; i++)
    g[i] = (Pt3){x0 + 151 * (i % 3) + 3 * (i / 3), 203 + 5 * (i % 3), z0 + 97 * (i / 3) + 7 * (i % 3)};
}
static const int k_quad[4] = {0, 1, 4, 3}; /* the quad of points 0 1 3 4, the walk's order */

/* n projections of a few points far from the grids' */
static void fill(int n) {
  int i;
  for (i = 0; i < n; i++)
    rtps((Pt3){-1500 + 40 * (i % 60), -500, 2000});
}

/* the grid's centre is drawn 9 pixels off its own (GridCorrect), so nothing
 * was projected under its key */
static uint32_t moved(uint32_t key) { return (key & 0xFFFF0000u) | ((key + 9) & 0xFFFFu); }

static PsxVcacheDeriveHook s_pres_hook; /* psx_vcache_pres_begin sets it */
/* the world's renderer names the projection made p back as the moved corner key's own
 * (env_hand.c NameMoved, #229), as it does for every corner its grid moves */
static void name_moved(uint32_t key, int p) {
  (s_presenter ? s_pres_hook : g_psyxRtpDeriveHook)(VCD(VCD_PERSP, VCD_ENV_SPLIT) | VCD_SELF, key, key, VCD_MOVED, p, 0);
}

/* #378: the grid projected after `before` others */
static void log_full(const char *what, int before, int found) {
  Pt3 g[9];
  uint32_t key[9], q[4];
  VCacheVert a[4];
  int i;
  grid(g, -200, 700);
  frame_begin();
  fill(before);
  for (i = 0; i < 9; i++)
    key[i] = rtps(g[i]);
  for (i = 0; i < 4; i++)
    q[i] = i == 2 ? moved(key[4]) : key[k_quad[i]];
  draw("EnvDraw", q, 4, a);
  if (found)
    at(what, before, &a[2], q[2], g[4]);
  else
    on_pixel(what, before, &a[2]);
  if (before + 9 <= LOG + XLOG)
    for (i = 0; i < 4; i++)
      if (i != 2)
        at(what, before, &a[i], q[i], g[k_quad[i]]);
  frame_end();
}

/* a frame with the grid's projections in the log, then one with the same grid
 * past it: the places the corners had are other points' now. Before #378 the
 * centre was drawn at one of those (one of fill's, 180 pixels off) */
static void log_stale(int before, int found) {
  log_full("stale, the frame before", 40, 1);
  log_full("stale, the same keys past the log", before, found);
}

/* a frame whose polygons are drawn, then goes on (as --native-draw-check's
 * second list does): the order is read again with what came since, the log's end
 * passed in between */
static void log_grows(int before) {
  Pt3 g[9];
  uint32_t key[9], q[4];
  VCacheVert a[4];
  int i, j;
  grid(g, -200, 700);
  frame_begin();
  for (i = 0; i < 9; i++)
    key[i] = rtps(g[i]);
  for (i = 0; i < 4; i++)
    q[i] = i == 2 ? moved(key[4]) : key[k_quad[i]];
  draw("EnvDraw", q, 4, a);
  at("grows, in the log", before, &a[2], q[2], g[4]);
  fill(before - 9);
  for (j = 0; j < 2; j++) { /* another grid past the log, then a third */
    grid(g, -210 + 400 * j, 900 + 200 * j);
    for (i = 0; i < 9; i++)
      key[i] = rtps(g[i]);
    for (i = 0; i < 4; i++)
      q[i] = i == 2 ? moved(key[4]) : key[k_quad[i]];
    draw("EnvDraw", q, 4, a);
    at("grows, past it", before + j, &a[2], q[2], g[4]);
  }
  frame_end();
}

/* ... and without filling its log, after a frame that did: the entries that are
 * new since the first walk had places past the log's end in that one */
static void order_grows(void) {
  Pt3 g[9];
  uint32_t key[9], q[4];
  VCacheVert a[4];
  int i, j;
  log_full("grows, the full frame before", LOG + 700, 1);
  frame_begin();
  for (j = 1; j >= 0; j--) { /* a grid not in that frame, walked; then that frame's */
    grid(g, -200 + 10 * j, 700 + 200 * j);
    for (i = 0; i < 9; i++)
      key[i] = rtps(g[i]);
    for (i = 0; i < 4; i++)
      q[i] = i == 2 ? moved(key[4]) : key[k_quad[i]];
    draw("EnvDraw", q, 4, a);
    at("grows, the log not full", j, &a[2], q[2], g[4]);
  }
  frame_end();
}

/* the same grid twice, its centre another point: two places, so none is taken */
static void log_two(int first, int second) {
  Pt3 g[9];
  uint32_t key[9], q[4];
  VCacheVert a[4];
  int i;
  grid(g, -200, 700);
  frame_begin();
  fill(first);
  for (i = 0; i < 9; i++)
    key[i] = rtps(g[i]);
  fill(second - first - 9);
  g[4].x += 30;
  for (i = 0; i < 9; i++)
    (void)rtps(g[i]);
  for (i = 0; i < 4; i++)
    q[i] = i == 2 ? moved(key[4]) : key[k_quad[i]];
  draw("EnvDraw", q, 4, a);
  on_pixel("two places", second, &a[2]);
  frame_end();
}

/* a pixel with six points at depths 1.5 times apart, more than an entry holds
 * (ambiguous), each projected with two points beside it: every triangle takes
 * its own, by the order, or none (affine) in a frame whose log is full. The
 * triangles' records start after `before` others, 300 apart (resolve looks 256
 * round a polygon's other corners) */
static void many_points(const char *what, int before, int found) {
  Pt3 v[6][3];
  uint32_t key[6][3];
  VCacheVert a[3];
  int i, k, z = 600;
  frame_begin();
  fill(before);
  for (i = 0; i < 6; i++, z = z * 3 / 2) {
    if (i)
      fill(300);
    for (k = 0; k < 3; k++) {
      const int sx = k == 0 ? 60 : k == 1 ? 90 + 9 * i : 40 + 9 * i, sy = k == 0 ? 50 : k == 1 ? 70 : 90;
      v[i][k] = (Pt3){(int)floor((sx + 0.5) * z / H + 0.5), (int)floor((sy + 0.5) * z / H + 0.5), z};
      key[i][k] = rtps(v[i][k]);
    }
    CHECK(key[i][0] == key[0][0], "%s: point %d's pixel", what, i);
  }
  for (i = 0; i < 6; i++) {
    if (getenv("VC_TEST_RESOLVE"))
      draw("EnvDraw", key[i], 3, a); /* repeat a selection, then move the anchors */
    draw("EnvDraw", key[i], 3, a);
    on_pixel(what, before + i, &a[0]);
    CHECK(found ? fabs(a[0].w - v[i][0].z) < 0.02 * v[i][0].z : a[0].w == 1 && a[1].w == 1,
          "%s %d, point %d: depth %.0f, want %d", what, before, i, a[0].w, found ? v[i][0].z : 1);
  }
  frame_end();
}

static uint32_t slot(uint32_t key) { return (key * 0x9E3779B1u) >> (32 - BITS); }

/* points that take the PROBE slots from key's on, one each; not the grid's
 * pixels */
static void crowd(uint32_t key, const uint32_t *not, int nn) {
  int j, x, y, k;
  for (j = 0; j < PROBE; j++) {
    const uint32_t want = (slot(key) + (uint32_t)j) & ((1u << BITS) - 1);
    int done = 0;
    for (y = -200; y < 440 && !done; y++)
      for (x = -300; x < 800 && !done; x++) {
        const uint32_t c = (uint32_t)(x & 0xFFFF) | (uint32_t)y << 16;
        const Pt3 v = {(int)floor((x + 0.5 - OFX) * 3 + 0.5), (int)floor((y + 0.5 - OFY) * 3 + 0.5), 3 * H};
        if (slot(c) != want)
          continue;
        for (k = 0; k < nn && not[k] != c; k++)
          ;
        if (k < nn)
          continue;
        done = 1;
        CHECK(rtps(v) == c, "crowd: %d %d is not its point's pixel", x, y);
      }
    CHECK(done, "crowd: no pixel for slot %u", want);
  }
}

/* #379: a grid whose centre's record finds no free slot: a quad and a triangle
 * using it, of renderer name */
static void overflow(const char *name) {
  Pt3 g[9];
  uint32_t key[9], q[4], old;
  VCacheVert a[4];
  VCacheStats s0, s1;
  int i;
  grid(g, -200, 700);
  frame_begin();
  for (i = 0; i < 9; i++) /* the keys alone */
    key[i] = rtps(g[i]);
  frame_end();
  frame_begin();
  crowd(key[4], key, 9);
  psx_vcache_stats_sum(&s0);
  for (i = 0; i < 9; i++)
    CHECK(rtps(g[i]) == key[i], "%s: point %d's pixel", name, i);
  for (i = 0; i < 4; i++)
    q[i] = key[k_quad[i]];
  draw(name, q, 4, a);
  for (i = 0; i < 4; i++)
    at(name, i, &a[i], q[i], g[k_quad[i]]);
  q[0] = key[4], q[1] = key[5], q[2] = key[7];
  draw(name, q, 3, a);
  at(name, 10, &a[0], q[0], g[4]);
  at(name, 11, &a[1], q[1], g[5]);
  psx_vcache_stats_sum(&s1);
  CHECK(s1.ov_kept - s0.ov_kept == 1 && s1.ov_found - s0.ov_found == 2, "%s: %u in the overflow, %u found there", name,
        s1.ov_kept - s0.ov_kept, s1.ov_found - s0.ov_found);
  old = key[4];
  frame_end();

  /* the next frame has none there: last frame's is not read, and one with
   * another point there leaves a key of neither at its pixel */
  for (i = 0; i < 2; i++) {
    int j;
    frame_begin();
    if (i)
      crowd(old, key, 9), rtps((Pt3){g[4].x + 1, g[4].y, g[4].z}), rtps(g[4]);
    for (j = 0; j < 9; j++)
      if (j != 4)
        rtps(g[j]);
    q[0] = i ? old + 3 : old, q[1] = key[5], q[2] = key[7];
    draw(name, q, 3, a);
    on_pixel(i ? "a key of neither" : "last frame's overflow", i, &a[0]);
    frame_end();
  }
}

/* a grid drawn in quads, its centre 9 pixels off its own as in log_full, where one
 * of its points, miss, finds no free slot: it goes to the overflow (none: the
 * overflow is full too, so it has no entry). before: the projections before the
 * grid's, so its places are in the log or past it. The corner is at its own point
 * where that has an entry, else on its pixel: never at the point projected next */
static int s_nomem; /* no memory for the keys with no entry: none is derived in their frames */
static void place_kept(const char *what, int before, int miss, int none) {
  Pt3 g[9], v;
  uint32_t key[9], q[4];
  VCacheVert a[4];
  VCacheStats s0, s1;
  int i, j, n = 0;
  grid(g, -200, 700);
  frame_begin();
  for (i = 0; i < 9; i++) /* the keys alone */
    key[i] = rtps(g[i]);
  frame_end();
  frame_begin();
  crowd(key[miss], key, 9);
  psx_vcache_stats_sum(&s0);
  /* pixels whose probe is taken: slots of key[miss]'s, one after another */
  for (j = -200; none && j < 440 && n < OV; j++)
    for (i = -1000; i < 1000 && n < OV; i++) {
      const uint32_t c = (uint32_t)(i & 0xFFFF) | (uint32_t)j << 16;
      int k;
      if (slot(c) != slot(key[miss]))
        continue;
      for (k = 0; k < 9 && key[k] != c; k++)
        ;
      v = (Pt3){(int)floor((i + 0.5 - OFX) * 3 + 0.5), (int)floor((j + 0.5 - OFY) * 3 + 0.5), 3 * H};
      if (k == 9 && rtps(v) == c) { /* (one of them the crowd's own) */
        psx_vcache_stats_sum(&s1);
        n = (int)(s1.ov_kept - s0.ov_kept);
      }
    }
  psx_vcache_stats_sum(&s1);
  CHECK(s1.full == s0.full && (!none || s1.ov_kept - s0.ov_kept == OV), "%s: %u in the overflow, %u without an entry", what,
        s1.ov_kept - s0.ov_kept, s1.full - s0.full);
  fill(before);
  psx_vcache_stats_sum(&s0);
  for (i = 0; i < 9; i++)
    CHECK(rtps(g[i]) == key[i], "%s: point %d's pixel", what, i);
  psx_vcache_stats_sum(&s1);
  CHECK(none ? s1.full - s0.full == 1 : s1.ov_kept - s0.ov_kept == 1, "%s %d: %u in the overflow, %u without an entry",
        what, miss, s1.ov_kept - s0.ov_kept, s1.full - s0.full);
  name_moved(moved(key[4]), 8 - 4);
  for (j = 0; j < 2; j++) { /* (the world's by its key, another's by the order) */
    const char *const who = j ? "MobyDraw" : "EnvDraw";
    for (i = 0; i < 4; i++)
      q[i] = i == 2 ? moved(key[4]) : key[k_quad[i]];
    draw(who, q, 4, a);
    if ((miss == 4 || s_nomem) && none)
      on_pixel(what, before, &a[2]);
    else
      at(what, before, &a[2], q[2], g[4]);
    if (miss != 4) { /* a quad whose last corner is on that point's pixel, though the order names the centre */
      q[2] = key[miss];
      draw(who, q, 4, a);
      if (none)
        on_pixel(what, -before, &a[2]);
      else
        at(what, -before, &a[2], q[2], g[miss]);
    }
  }
  frame_end();
}

/* the table at its limit of entries: the grid's points have one but for miss, whose
 * projection finds no room (as table_full's) */
static void no_room(const Pt3 g[9], int miss) {
  VCacheStats s0, s1;
  uint32_t r = 1;
  int i, x, y, n = 0;
  for (i = 0; i < 9; i++)
    if (i != miss) {
      rtps(g[i]);
      fill(20);
    }
  psx_vcache_stats_sum(&s0);
  for (s1 = s0; s1.full == s0.full && n < 2 * MAX; n++) {
    r = r * 1103515245u + 12345u;
    x = (int)(r >> 8) % 1200 - 350, y = (int)(r >> 20) % 700 - 230;
    if (fabs(x - px(g[miss])) > 4 || fabs(y - py(g[miss])) > 4)
      rtps((Pt3){(int)floor((x + 0.5 - OFX) * 3 + 0.5), (int)floor((y + 0.5 - OFY) * 3 + 0.5), 3 * H});
    psx_vcache_stats_sum(&s1);
  }
}

/* #397: a last-list triangle. One corner is a split hand-over, one is
 * on a distant point's pixel. Only this piece's name can place it. */
static void split_shared(int wrong_piece) {
  const Pt3 near = {32, 72, 347}, far = {610, 2390, 8547};
  uint32_t q[3], b, anchor;
  VCacheVert a[3];
  PsxVcacheDeriveHook hook;
  frame_begin();
  hook = s_presenter ? s_pres_hook : g_psyxRtpDeriveHook;
  q[0] = rtps((Pt3){0, 140, 286});
  q[1] = rtps(far);
  b = rtps((Pt3){-20, 200, 220});
  q[2] = (uint32_t)249 | 458u << 16;
  hook(VCD(VCD_PERSP, VCD_ENV_SPLIT) | VCD_OWN | VCD_ENDS(0, 1), q[2], q[0], b, 2048, 123);
  rtps(near);
  anchor = VCD_PIECE_V(q[0], 0, 0) ^ VCD_PIECE_V(q[1], 0, 1) ^ VCD_PIECE_V(q[2], wrong_piece, 2);
  hook(VCD(VCD_PERSP, VCD_ENV_SPLIT) | VCD_SELF, q[1], q[1], VCD_CORNER(anchor, 1), 0, 0);
  draw("EnvDraw", q, 3, a);
  if (wrong_piece)
    CHECK(a[1].w == 1 && fabs(a[1].dy) < 1, "borrowed a different piece's split point");
  else
    at("split point on a distant key", 1, &a[1], q[1], near);
  frame_end();
}

/* #266 in such a frame: a triangle of the world with a split point whose end is behind
 * the eye is drawn affine at its keys, its other corners too, though its grid moved one
 * of them there, off pixels from its own projection, and the renderer named that */
static void behind_eye(int before, int off) {
  Pt3 g[9];
  uint32_t key[9], q[3], eye, split;
  VCacheVert a[3];
  VCacheStats s0, s1;
  int i;
  grid(g, -200, 700);
  frame_begin();
  eye = rtps((Pt3){g[0].x, g[0].y, -300});
  no_room(g, 2);
  fill(before);
  for (i = 0; i < 9; i++)
    key[i] = rtps(g[i]);
  q[1] = (key[4] & 0xFFFF0000u) | ((key[4] + (uint32_t)off) & 0xFFFFu);
  name_moved(q[1], 8 - 4);
  split = (key[8] & 0xFFFF0000u) | ((key[8] + 11) & 0xFFFFu);
  (s_presenter ? s_pres_hook : g_psyxRtpDeriveHook)(VCD(VCD_PERSP, VCD_ENV_SPLIT) | VCD_OWN | VCD_ENDS(0, 1), split, eye,
                                                   key[5], 2048, (int)split);
  q[0] = split, q[2] = key[5];
  psx_vcache_stats_sum(&s0);
  draw("EnvDraw", q, 3, a);
  psx_vcache_stats_sum(&s1);
  CHECK(s1.np_poly - s0.np_poly == 1, "behind the eye %d %d: not such a polygon", before, off);
  on_pixel("behind the eye, its split point", off, &a[0]);
  on_pixel("behind the eye, a moved corner beside it", off, &a[1]);
  frame_end();
}

/* #378's torn edge: two quads side by side (points 0 1 4 3 and 1 2 5 4) in a frame at
 * the table's limit, where point miss, a corner of the second alone, finds no room.
 * The first finds the centre in the order, the second, with two corners missing,
 * can't: both draw it at one place, whichever comes first. two: another point was
 * moved onto its pixel as well (2: miss, which has no projection to name), so the key
 * names none: on the pixel in both. 3: another point's projection is on the pixel of
 * the centre's own, which the order doesn't take either: on the pixel in both. With
 * grid_corner=1 the grid's order shows it: at its own point in both */
static void edge_whole(int before, int miss, int second_first, int two) {
  static const int k_next[4] = {1, 2, 5, 4};
  const char *const what = two == 3 ? "one edge, its corner's own pixel with two points"
                           : two    ? "one edge, its corner on two points' pixel"
                                    : "one edge";
  Pt3 g[9];
  uint32_t q[2][4], key[9];
  VCacheVert a[2][4];
  VCacheStats s0, s1;
  int i, k;
  grid(g, -200, 700);
  frame_begin();
  no_room(g, miss);
  if (two == 3) {
    const int z = g[4].z * 3 / 2;
    const Pt3 v = {(int)floor((floor(px(g[4])) + 0.8 - OFX) * z / H + 0.5), (int)floor((floor(py(g[4])) + 0.8 - OFY) * z / H + 0.5), z};
    CHECK(rtps(v) == rtps(g[4]), "%s: not the centre's pixel", what);
  }
  fill(before);
  psx_vcache_stats_sum(&s0);
  for (i = 0; i < 9; i++)
    key[i] = rtps(g[i]);
  psx_vcache_stats_sum(&s1);
  CHECK(s1.full - s0.full == 1, "%s %d %d: %u without an entry", what, before, miss, s1.full - s0.full);
  name_moved(moved(key[4]), 8 - 4);
  if (two == 1 || two == 2)
    name_moved(moved(key[4]), 8 - (two == 2 ? miss : 7));
  for (i = 0; i < 4; i++) {
    q[0][i] = i == 2 ? moved(key[4]) : key[k_quad[i]];
    q[1][i] = i == 3 ? moved(key[4]) : key[k_next[i]];
  }
  for (k = 0; k < 2; k++)
    draw("EnvDraw", q[k ^ second_first], 4, a[k ^ second_first]);
  CHECK(a[0][2].dx == a[1][3].dx && a[0][2].dy == a[1][3].dy, "%s %d %d: torn, %.2f %.2f and %.2f %.2f", what, before, miss,
        a[0][2].dx, a[0][2].dy, a[1][3].dx, a[1][3].dy);
  if (two && !(two == 3 && g_vc_grid))
    on_pixel(what, before, &a[0][2]);
  else
    at(what, before, &a[0][2], q[0][2], g[4]);
  on_pixel(what, -before, &a[1][k_next[1] == miss ? 1 : 2]);
  frame_end();
}

/* the table at its limit of entries (VC_MAX): a grid whose points have entries but
 * for miss, new to the full table. The corner stays on its pixel where it is the
 * one with none, and is at its own point where another is */
static void table_full(int before, int miss) {
  Pt3 g[9];
  uint32_t q[4], key[9];
  VCacheVert a[4];
  VCacheStats s0, s1;
  uint32_t r = 1;
  int i, x, y, n = 0;
  grid(g, -200, 700);
  frame_begin();
  for (i = 0; i < 9; i++) /* apart, so these places are no grid's */
    if (i != miss) {
      rtps(g[i]);
      fill(20);
    }
  /* other pixels, scattered, until one finds no room: the limit, not the overflow's */
  psx_vcache_stats_sum(&s0);
  for (s1 = s0; s1.full == s0.full && n < 2 * MAX; n++) {
    r = r * 1103515245u + 12345u;
    x = (int)(r >> 8) % 1200 - 350, y = (int)(r >> 20) % 700 - 230;
    if (fabs(x - px(g[miss])) > 4 || fabs(y - py(g[miss])) > 4)
      rtps((Pt3){(int)floor((x + 0.5 - OFX) * 3 + 0.5), (int)floor((y + 0.5 - OFY) * 3 + 0.5), 3 * H});
    psx_vcache_stats_sum(&s1);
  }
  CHECK(s1.full == s0.full + 1 && s1.ov_kept - s0.ov_kept < OV, "table full: %u without room, %u in the overflow",
        s1.full - s0.full, s1.ov_kept - s0.ov_kept);
  fill(before);
  psx_vcache_stats_sum(&s0);
  for (i = 0; i < 9; i++)
    key[i] = rtps(g[i]);
  psx_vcache_stats_sum(&s1);
  CHECK(s1.full - s0.full == 1, "table full %d %d: %u without an entry", before, miss, s1.full - s0.full);
  name_moved(moved(key[4]), 8 - 4);
  for (i = 0; i < 4; i++)
    q[i] = i == 2 ? moved(key[4]) : key[k_quad[i]];
  draw("EnvDraw", q, 4, a);
  if (miss == 4)
    on_pixel("table full, the corner with no entry", before, &a[2]);
  else
    at("table full, another point with none", before, &a[2], q[2], g[4]);
  frame_end();
}

/* the world's renderer names the projection made p back as a moved corner's own
 * (VCD_SELF, #229), whatever is at that place: one with no entry gives none, one
 * in the overflow its point */
static void named_back(int before, int none) {
  Pt3 g[9], v;
  uint32_t key[9];
  VCacheStats s0, s1;
  int i, j;
  grid(g, -200, 700);
  frame_begin();
  for (i = 0; i < 9; i++)
    key[i] = rtps(g[i]);
  frame_end();
  frame_begin();
  crowd(key[4], key, 9);
  psx_vcache_stats_sum(&s0);
  s1 = s0;
  for (j = -200; none && j < 440; j++)
    for (i = -1000; i < 1000 && s1.ov_kept - s0.ov_kept < OV; i++) {
      const uint32_t c = (uint32_t)(i & 0xFFFF) | (uint32_t)j << 16;
      v = (Pt3){(int)floor((i + 0.5 - OFX) * 3 + 0.5), (int)floor((j + 0.5 - OFY) * 3 + 0.5), 3 * H};
      if (slot(c) == slot(key[4]) && c != key[4]) {
        rtps(v);
        psx_vcache_stats_sum(&s1);
      }
    }
  fill(before);
  for (i = 0; i < 9; i++)
    rtps(g[i]);
  psx_vcache_stats_sum(&s0);
  name_moved(moved(key[4]), 4);
  psx_vcache_stats_sum(&s1);
  CHECK(s1.sp_moved - s0.sp_moved == (unsigned)!none, "named back %d, %s: %u kept", before,
        none ? "no entry" : "in the overflow", s1.sp_moved - s0.sp_moved);
  frame_end();
}

/* ---- #386, grid_corner=1 ---- */
static const int k_piece[2][4] = {{0, 1, 4, 3}, {0, 1, 6, 5}}; /* a piece's points from its first, the walk's order */

/* a face's grid, w points a row (3 or 5), the size on screen the same */
static void face(Pt3 *g, int w, int x0, int z0) {
  int i;
  for (i = 0; i < w * w; i++)
    g[i] = (Pt3){x0 + 302 / (w - 1) * (i % w) + 3 * (i / w), 203 + 5 * (i % w), z0 + 194 / (w - 1) * (i / w) + 7 * (i % w)};
}
/* a point of a model on key's pixel, z deep: projected, and there */
static Pt3 on(uint32_t key, int z) {
  const Pt3 v = {(int)floor(((short)key + 0.5 - OFX) * z / H + 0.5), (int)floor(((short)(key >> 16) + 0.5 - OFY) * z / H + 0.5), z};
  const uint32_t k = rtps(v);
  CHECK(k == key, "a model's point on %08x is on %08x", key, k);
  return v;
}

/* the grid projected after `before` others, its inner corners moved 9 pixels, each onto a
 * model's point (model 0: none, 1: projected before the grid, 2: after it), the face drawn
 * twice over with `again`. Every piece round every such corner has it at its own place with
 * own, else at the model's; the others where they are */
static void grid_own(const char *what, int w, int before, int model, int again, int own) {
  static const int k_in[2][4] = {{4}, {6, 8, 16, 18}};
  const int nin = w == 3 ? 1 : 4, n = w * w;
  Pt3 g[25], m[4];
  uint32_t key[25], q[4], to[4];
  VCacheVert a[4];
  int i, j, k, c, r;
  face(g, w, -200, 700);
  frame_begin();
  for (i = 0; i < n; i++) /* (the keys, off the frame's order) */
    key[i] = (uint32_t)((int)floor(px(g[i])) & 0xFFFF) | (uint32_t)(int)floor(py(g[i])) << 16;
  for (i = 0; i < nin; i++)
    to[i] = moved(key[k_in[w == 5][i]]);
  fill(before);
  for (i = 0; model == 1 && i < nin; i++)
    m[i] = on(to[i], 1500 + 100 * i);
  for (r = 0; r <= again; r++) {
    for (i = 0; i < n; i++) {
      const uint32_t p = rtps(g[i]);
      CHECK(p == key[i], "%s: point %d on %08x, not %08x", what, i, p, key[i]);
    }
    for (i = 0; i < nin; i++)
      name_moved(to[i], n - 1 - k_in[w == 5][i]);
  }
  for (i = 0; model == 2 && i < nin; i++)
    m[i] = on(to[i], 1500 + 100 * i);
  for (i = 0; i < nin; i++)
    for (j = 0; j < 4; j++) { /* the piece whose corner j it is */
      const int t = k_in[w == 5][i] - k_piece[w == 5][j];
      for (k = 0; k < 4; k++)
        q[k] = k == j ? to[i] : key[t + k_piece[w == 5][k]];
      draw("EnvDraw", q, 4, a);
      for (k = 0; k < 4; k++) {
        c = t + k_piece[w == 5][k];
        if (k != j)
          at(what, before, &a[k], q[k], g[c]);
        else if (own)
          at(what, before, &a[k], q[k], g[c]);
        else
          CHECK(fabs(a[k].dx - (px(m[i]) - (short)to[i] - 0.5)) < 0.01, "%s %d: at %.2f, want the model's place", what, before, a[k].dx);
      }
    }
  frame_end();
}

/* Edge-on grid. The first two corners project to one pixel. */
static void grid_shared_pixel(int before) {
  Pt3 g[9], v;
  uint32_t key[9], q[4], to;
  VCacheVert a[4];
  int i;
  face(g, 3, -200, 700);
  g[1] = g[0];
  frame_begin();
  fill(before);
  for (i = 0; i < 9; i++)
    key[i] = rtps(g[i]);
  to = moved(key[4]);
  name_moved(to, 4);
  v = on(to, 900);
  q[0] = key[0], q[1] = key[1], q[2] = to, q[3] = rtps((Pt3){-420, 380, 1200});
  draw("EnvDraw", q, 4, a);
  at("one supporting pixel", before, &a[2], to, v);
  q[3] = key[3];
  draw("EnvDraw", q, 4, a);
  at("two supporting pixels", before, &a[2], to, g[4]);
  /* Keep the two distinct witnesses at 1 and 3. Position 0 is now a
   * different point of this grid, which must veto the move (mutant 60). */
  q[0] = key[2];
  draw("EnvDraw", q, 4, a);
  at("two supporting pixels and a conflict", before, &a[2], to, v);
  frame_end();
}

/* what isn't the moved point keeps its own: a triangle along the grid's edge and another
 * face's quad with a corner really projected on that pixel, and a model's quad */
static void grid_not(int before) {
  Pt3 g[25], h[4], v;
  uint32_t key[25], q[4], to;
  VCacheVert a[4];
  int i, k;
  face(g, 3, -200, 700);
  frame_begin();
  fill(before);
  for (i = 0; i < 9; i++)
    key[i] = rtps(g[i]);
  to = moved(key[4]);
  name_moved(to, 4);
  v = on(to, 900);
  q[0] = key[0], q[1] = to, q[2] = key[1];
  draw("EnvDraw", q, 3, a);
  at("an edge's triangle", before, &a[1], to, v);
  for (i = 0; i < 4; i++) { /* a quad of points in no grid, the moved corner's pixel each of its corners */
    for (k = 0; k < 4; k++) {
      h[k] = (Pt3){-300 + 200 * (k == 1 || k == 2) + 20 * i, 300 + 9 * k, 1000 + 150 * (k > 1)};
      q[k] = k == i ? to : rtps(h[k]);
    }
    draw("EnvDraw", q, 4, a);
    at("another face's quad", i, &a[i], to, v);
  }
  for (i = 0; i < 4; i++) /* ... and one that shares a corner with the grid, just where the piece 0 1 4 3 has it */
    if (i != 2) {
      for (k = 0; k < 4; k++)
        q[k] = k == 2 ? to : k == i ? key[k_quad[i]] : rtps((Pt3){-420 + 60 * k, 380 + 9 * k, 1200 + 90 * k});
      draw("EnvDraw", q, 4, a);
      at("a neighbour's quad", i, &a[2], to, v);
      at("a neighbour's quad, the shared corner", i, &a[i], q[i], g[k_quad[i]]);
    }
  for (i = 0; i < 4; i++)
    q[i] = i == 2 ? to : key[k_quad[i]];
  draw("MobyDraw", q, 4, a);
  at("a model's quad", before, &a[2], to, v);
  frame_end();
}

/* a face seen edge-on: its row 6 7 8 is one pixel, and its centre moved onto its
 * neighbour's (5). One of the piece 4 5 8 7's two corners there is the centre, the other 5 */
static void grid_beside(int before, int fit) {
  Pt3 g[9];
  uint32_t key[9], q[4];
  VCacheVert a[4];
  int i;
  face(g, 3, -200, 700);
  for (i = 6; i < 9; i++)
    g[i] = (Pt3){-30, 900, 3000 + 2 * (i - 6)};
  if (fit) /* 3 on that pixel too: both of the piece's corners there fit the centre */
    g[3] = (Pt3){g[5].x, g[5].y, g[5].z};
  frame_begin();
  fill(before);
  for (i = 0; i < 9; i++)
    key[i] = rtps(g[i]);
  CHECK(key[6] == key[7] && key[7] == key[8] && key[4] != key[5], "edge-on: %08x %08x %08x", key[6], key[7], key[8]);
  name_moved(key[5], 4);
  q[0] = q[1] = key[5], q[2] = key[8], q[3] = key[7];
  draw("EnvDraw", q, 4, a);
  if (!fit)
    at("beside itself, the centre", before, &a[0], key[5], g[4]);
  else
    at("both fit, neither taken", before, &a[0], key[5], g[5]);
  at("beside itself, its neighbour", before, &a[1], key[5], g[5]);
  frame_end();
}

/* two of a piece's corners where another grid's order has the places a longer row would:
 * the face above ends with this one's first row (its points 6 7 8 are 0 1 2 here), and the
 * centre is moved onto 5: the piece 1 2 5 4 */
static void grid_above(int before) {
  Pt3 up[9], g[9];
  uint32_t key[9], q[4];
  VCacheVert a[4];
  int i;
  face(g, 3, -200, 700);
  face(up, 3, -206, 506);
  for (i = 0; i < 3; i++)
    up[6 + i] = g[i];
  frame_begin();
  fill(before);
  for (i = 0; i < 9; i++)
    (void)rtps(up[i]);
  for (i = 0; i < 9; i++)
    key[i] = rtps(g[i]);
  name_moved(key[5], 4);
  q[0] = key[1], q[1] = key[2], q[2] = q[3] = key[5];
  draw("EnvDraw", q, 4, a);
  at("the face above, the centre", before, &a[3], key[5], g[4]);
  at("the face above, its neighbour", before, &a[2], key[5], g[5]);
  frame_end();
}

/* two faces' centres moved onto one pixel: the name is dead, the corner as before (the
 * model's point there). And a corner with no entry beside a grid's own: from the order */
static void grid_two(int before, int two) {
  Pt3 g[9], g2[9], v;
  uint32_t key[9], q[4], to;
  VCacheVert a[4];
  int i;
  face(g, 3, -200, 700);
  face(g2, 3, 300, 1100);
  frame_begin();
  fill(before);
  for (i = 0; i < 9; i++)
    key[i] = rtps(g[i]);
  to = moved(key[4]);
  name_moved(to, 4);
  for (i = 0; i < 9; i++)
    (void)rtps(g2[i]);
  if (two)
    name_moved(to, 4);
  v = on(to, 1500);
  for (i = 0; i < 4; i++)
    q[i] = i == 2 ? to : i == 1 && !two ? moved(key[1]) : key[k_quad[i]];
  draw("EnvDraw", q, 4, a);
  at(two ? "two on one pixel" : "beside one with no entry", before, &a[2], to, two ? v : g[4]);
  if (!two)
    at("... and that one", before, &a[1], q[1], g[1]);
  frame_end();
}

/* a table with no room for some of the grid's points: those of has (a bit each, the centre always)
 * have an entry, from before it filled, and the model's point on the moved centre's pixel has one or
 * (late) none. The four pieces find the centre at one place, whatever each other corner has */
static void grid_full(int before, unsigned has, int late) {
  Pt3 g[9], v = {0, 0, 0};
  uint32_t key[9], q[4], to, r = 1;
  VCacheVert a[4];
  VCacheStats s0, s1;
  int i, j, k, x, y, n = 0;
  face(g, 3, -200, 700);
  for (i = 0; i < 9; i++)
    key[i] = (uint32_t)((int)floor(px(g[i])) & 0xFFFF) | (uint32_t)(int)floor(py(g[i])) << 16;
  to = moved(key[4]);
  frame_begin();
  fill(before);
  if (!late)
    v = on(to, 1500);
  for (i = 0; i < 9; i++)
    if ((has | 16) >> i & 1)
      (void)rtps(g[i]);
  psx_vcache_stats_sum(&s0);
  for (s1 = s0; s1.full == s0.full && n < 2 * MAX; n++) {
    r = r * 1103515245u + 12345u;
    x = (int)(r >> 8) % 1200 - 350, y = (int)(r >> 20) % 700 - 230;
    for (i = 0; i < 9 && (fabs(x - px(g[i])) > 4 || fabs(y - py(g[i])) > 4); i++)
      ;
    if (i == 9 && (abs(x - (short)to) > 4 || abs(y - (short)(to >> 16)) > 4))
      rtps((Pt3){(int)floor((x + 0.5 - OFX) * 3 + 0.5), (int)floor((y + 0.5 - OFY) * 3 + 0.5), 3 * H});
    psx_vcache_stats_sum(&s1);
  }
  s0 = s1;
  for (i = 0; i < 9; i++)
    CHECK(rtps(g[i]) == key[i], "full: point %d's pixel", i);
  psx_vcache_stats_sum(&s1);
  CHECK(s1.full - s0.full == 9u - (unsigned)__builtin_popcount(has | 16), "full, has %x: %u without an entry", has, s1.full - s0.full);
  name_moved(to, 4);
  if (late)
    v = on(to, 1500);
  for (j = 0; j < 4; j++) {
    const int t = 4 - k_piece[0][j];
    for (k = 0; k < 4; k++)
      q[k] = k == j ? to : key[t + k_piece[0][k]];
    draw("EnvDraw", q, 4, a);
    if (late)
      on_pixel("full, the new pixel's own point has no entry", (int)has, &a[j]);
    else
      CHECK(fabs(a[j].dx - (px(g[4]) - (short)to - 0.5)) < 0.01 && fabs(a[j].dy - (py(g[4]) - (short)(to >> 16) - 0.5)) < 0.01,
            "full, has %x, piece %d: at %.2f %.2f, the model's is %.2f", has, j, a[j].dx, a[j].dy, px(v) - (short)to - 0.5);
  }
  frame_end();
}

static void grid_corners(void) {
  static const int k_at[] = {0, 4000, LOG - 30, LOG - 20, LOG - 9, LOG - 4, LOG, LOG + 900};
  int i, w, m;
  psx_vcache_set_grid_corner(0);
  for (w = 3; w <= 5; w += 2) /* off: the model's */
    for (m = 1; m < 3; m++)
      grid_own("off", w, 0, m, 0, 0);
  psx_vcache_set_grid_corner(1);
  for (i = 0; i < (int)(sizeof k_at / sizeof k_at[0]); i++) {
    for (w = 3; w <= 5; w += 2)
      for (m = 0; m < 3; m++) {
        grid_own("a grid's corner", w, k_at[i], m, 0, 1);
        grid_own("a grid drawn twice", w, k_at[i], m, 1, 1);
        grid_own("a grid drawn 20 times", w, k_at[i], m, 19, 1);
      }
    grid_shared_pixel(k_at[i]);
    grid_not(k_at[i]);
    grid_beside(k_at[i], 0);
    grid_beside(k_at[i], 1);
    grid_above(k_at[i]);
    grid_two(k_at[i], 0);
    grid_two(k_at[i], 1);
  }
  for (i = 0; i < 12; i++) { /* none, all, each side, each corner, and some between */
    static const unsigned k_has[12] = {0, 0x1FF, 0x007, 0x1C0, 0x049, 0x124, 0x001, 0x004, 0x040, 0x100, 0x0AA, 0x02B};
    grid_full(i & 1 ? LOG - 3000 : 0, k_has[i], 0);
    grid_full(i & 1 ? 0 : LOG - 3000, k_has[i], 1);
  }
  grid_own("the last places", 3, LOG + XLOG - 10, 1, 0, 1);
  grid_own("both full", 3, LOG + XLOG, 1, 0, 0); /* (no place in the order: as before) */
}

int main(void) {
  static const char *const names[] = {"EnvDraw", "MobyDraw", "ParticlesDraw", "PortalSkyPlain", "SkyDraw"};
  const char *const mu = getenv("VC_FULL_MUTANT");
  int i, k;
  g_vh_test_mutant = mu ? atoi(mu) : 0;
  unsetenv("VC_HELPER");
  unsetenv("VC_OVERFLOW");
  unsetenv("VC_GRID_CORNER");
  unsetenv("VC_SKY_CUT");
  psx_vcache_enable(2);
  CHECK(g_vc_grid == 1, "grid_corner is %d by default", g_vc_grid); /* (#401) */
  if (getenv("VC_FULL_GRID0")) /* every case but grid_corner's own, with grid_corner=0 */
    psx_vcache_set_grid_corner(0);
  psx_vcache_pres_derive_at(&s_pres_hook);
  memset(&s_p, 0, sizeof s_p);
  s_p.r11 = s_p.r22 = s_p.r33 = 4096;
  s_p.ofx = OFX << 16, s_p.ofy = OFY << 16;
  s_p.h = H;
  s_p.dqa = -100, s_p.dqb = 0x1400000;
  ngte_proj_regen(&s_p);
  psx_vcache_ot_done();
  for (k = 0; k < 2; k++) {
    s_presenter = k;
    if (getenv("VC_TEST_RESOLVE")) {
      many_points("extended, just full", LOG - 1518, 1);
      many_points("extended, across the end", LOG - 700, 1);
      many_points("extended, past the end", LOG + 20, 1);
      many_points("extended, a projection lost", LOG + XLOG, 0);
      g_vh_test_mutant = 30;
      many_points("extended, no extra log", LOG + 20, 0);
      g_vh_test_mutant = mu ? atoi(mu) : 0;
      many_points("extended, next frame", 0, 1);
      continue;
    }
    /* first, before a frame has made a table's bits: no memory for them. (The same
     * calls as below; mutant 43 has none either, and must fail here) */
    if (!mu || g_vh_test_mutant == 43) {
      g_vh_test_mutant = mu ? 43 : 42;
      s_nomem = 1;
      for (i = 4; i < 9; i++) {
        place_kept("no memory for the keys", 0, i, 1);
        place_kept("no memory for the keys, past the log", LOG + 700, i, 1);
      }
      s_nomem = 0;
      g_vh_test_mutant = mu ? 43 : 0;
      if (mu)
        continue;
    }
    split_shared(0);
    split_shared(1);
    log_full("early", 0, 1);
    log_full("in the log", 4000, 1);
    /* across the log's end, each way it can split the grid, and past it */
    for (i = LOG - 11; i <= LOG + 2; i++)
      log_full("the log's end", i, 1);
    log_full("past the log", LOG + 5000, 1);
    log_full("the last places", LOG + XLOG - 9, 1);
    log_stale(LOG + 60, 1);
    log_stale(LOG + XLOG, 0); /* (no place in the order at all) */
    log_full("both full", LOG + XLOG, 0);
    log_full("the frame after", 4000, 1);
    order_grows();
    log_grows(LOG);
    log_grows(LOG - 4);
    log_grows(LOG + 900);
    log_two(100, 300);
    log_two(100, LOG + 300);
    log_two(LOG + 20, LOG + 300);
    many_points("many points, early", 0, 1);
    many_points("many points, one place left", LOG - 1519, 1);
    many_points("many points, the log just full", LOG - 1518, 0);
    many_points("many points, across the log's end", LOG - 700, 0);
    many_points("many points, past the log", LOG + 20, 0);
    many_points("many points, the frame after", 0, 1);
    if (!mu) { /* no memory for the places past the log: what is in it is found, nothing guessed */
      g_vh_test_mutant = 30;
      log_full("no memory, in the log", 4000, 1);
      log_full("no memory, past it", LOG + 100, 0);
      g_vh_test_mutant = 0;
    }
    for (i = 0; i < (int)(sizeof names / sizeof names[0]); i++)
      overflow(names[i]);
    for (i = 0; i < 9; i++) /* each point of the grid left out in turn, but the quad's other corners */
      if (i != 0 && i != 1 && i != 3)
        for (int none = 0; none < 2; none++) {
          place_kept(none ? "no entry" : "an entry in the overflow", 0, i, none);
          place_kept(none ? "no entry, across the log's end" : "in the overflow, across the log's end", LOG - 100, i, none);
          place_kept(none ? "no entry, past the log" : "in the overflow, past the log", LOG + 700, i, none);
        }
    for (i = 2; i < 9; i += 2) { /* (2 and 4 before or at the corner's place, 6 and 8 behind it) */
      table_full(0, i);
      table_full(LOG, i);
    }
    for (i = 0; i < 4; i++)
      behind_eye(i & 1 ? LOG : 0, i & 2 ? 900 : 9);
    for (i = 0; i < 32; i++) /* (point 2 before the centre in the order, 5 behind it) */
      edge_whole(i & 1 ? LOG : 0, i & 2 ? 5 : 2, i >> 2 & 1, i >> 3);
    for (i = 0; i < 4; i++)
      named_back(i & 1 ? LOG + 40 : 0, i >> 1);
    if (g_vc_grid)
      grid_corners();
  }
  printf("test_vcache_full: %s (%d checks, %d failed)\n", s_fail ? "FAILED" : "passed", s_checks, s_fail);
  return s_fail != 0;
}
