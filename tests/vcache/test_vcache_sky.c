/* A portal's sky and its face, drawn with the corners their clipper kept (#381, #404, psx_sky_cut.h):
 * the walk's side, vcache.c's poly_sky (VH_TEST, for its mutants), over lists the
 * real writer makes (sky_cut.c). What the lists hold is tests/sky_cut's; here
 * it is who gets an answer from them, and in which form:
 *
 *   in place        the list drawn last, walked by the game thread
 *   later           walked with the frame taken at its hand-over, out of the copy,
 *                   when the game has drawn the next list
 *   the presenter's its own list; on its own thread, into its own answers
 *   not asked       another list's words at that address, a quad, sky_cut=0: as
 *                   without the lists
 *
 *   a face          its corners at their own places, flat, though the table has another
 *                   point on the same pixels (the ground's, at a portal's foot); one that is
 *                   turned over as a whole goes to the table, as without the lists
 *
 * VC_SKY_MUTANT=66..72, 81 (tests/vcache/CMakeLists.txt; the test must fail). */
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "gte_native.h"
#include "psx_arena.h"
#include "psx_gpu.h"
#include "psx_sky_cut.h"
#include "psx_vcache.h"

static GrVertex s_vb[MAX_VERTEX_BUFFER_SIZE], s_own_vb[6]; /* the game's walk's; the presenter's on its thread */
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

enum { H = 341, OFX = 256, OFY = 120, POLYS = 3, WORDS = 8 };

/* the ids of native_draw.h: magic, pool (bit 11), serial */
static uint32_t s_id = 0x4E4005u, s_pres_id = 0x4E4805u;
static void next_list(void) { s_id = (s_id & ~0xFFFu) | (~s_id & 0x800u) | ((s_id + 1) & 0x7FFu); }

static uint32_t *s_mem;       /* the arena: two pools */
static uint32_t *s_copy;      /* the walk's copy of it */
static uint32_t s_pres_pool[POLYS * WORDS]; /* the presenter's own buffer, outside the arena */

/* a draw's vertices: the first five are points of the view, moved a little with each draw. The first is behind the
 * eye, the second past the GTE's range */
static void point(int draw, int i, double p[3]) {
  static const double v[5][3] = {{40, 30, -200}, {4000, 100, 300}, {101, 51, 1008}, {300, 40, 900}, {-150, -90, 700}};
  p[0] = v[i][0] + draw * 3, p[1] = v[i][1] - draw * 2, p[2] = v[i][2] + draw * 5;
}
static const int k_tri[POLYS][3] = {{2, 3, 4}, {1, 3, 4}, {0, 2, 3}};

/* a primitive as the walk sees one: three (or four) corners, two words each */
static void xy_of(const uint32_t *prim, short *xy[4], int n) {
  static const int o[4] = {0, 1, 3, 2};
  int i;
  for (i = 0; i < n; i++)
    xy[i] = (short *)&prim[2 * (n == 4 ? o[i] : i)];
}

/* the clipper's part: a portal's sky of POLYS triangles, none of them cut */
static void draw(SkyCut *s, const uint32_t *id, uint32_t *prims, int which) {
  uint32_t key[5];
  int i, k;
  if (s)
    psx_sky_cut_begin(s, id, prims, OFX << 16, OFY << 16, H);
  for (i = 0; i < 5; i++) {
    const NgteProj p0 = {.r11 = 4096, .r22 = 4096, .r33 = 4096, .ofx = OFX << 16, .ofy = OFY << 16, .h = H};
    NgteProj p = p0;
    double v[3];
    NgteRtp r;
    point(which, i, v);
    ngte_proj_regen(&p);
    r = ngte_rtps(&p, (int)v[0], (int)v[1], (int)v[2]);
    key[i] = r.sxy;
    if (s)
      psx_sky_cut_vertex(s, (uint32_t)i, r.m1, r.m2, r.m3, r.sz3, r.flag, r.sxy);
  }
  for (i = 0; i < POLYS; i++) {
    uint32_t *const w = prims + i * WORDS, xy[3];
    for (k = 0; k < 3; k++)
      w[2 * k] = xy[k] = key[k_tri[i][k]], w[2 * k + 1] = 0x808080;
    w[6] = key[4], w[7] = 0;
    if (s) {
      psx_sky_cut_tri(s, (uint32_t)k_tri[i][0], (uint32_t)k_tri[i][1], (uint32_t)k_tri[i][2]);
      psx_sky_cut_put(s, w, xy);
    }
  }
  if (s)
    psx_sky_cut_end(s);
}

/* a portal's face of one triangle, its outline the draw's third, fifth and fourth points: the way round of the picture's
 * two triangles, which the clipper cuts (over: the other way round); and the ground's points on the same pixels, which
 * the table has */
static const int k_face[2][3] = {{2, 4, 3}, {2, 3, 4}};
static void draw_face(SkyCut *s, const uint32_t *id, uint32_t *prim, int which, int over) {
  NgteProj p = {.r11 = 4096, .r22 = 4096, .r33 = 4096, .ofx = OFX << 16, .ofy = OFY << 16, .h = H};
  uint32_t key[3];
  int i, k;
  ngte_proj_regen(&p);
  if (s) {
    psx_sky_face_outline(s, 3, 3);
    s->f.turn = 1;
  }
  for (i = 0; i < 3; i++) {
    double v[3];
    point(which, k_face[over][i], v);
    key[i] = ngte_rtps(&p, (int)v[0], (int)v[1], (int)v[2]).sxy;
    for (k = 0; k < 3 && s; k++)
      s->f.m[i][k] = (long long)v[k] * 4096;
    if (s)
      s->f.from[i] = (uint8_t)i;
    /* the ground's: another place on that pixel */
    for (k = 0; k < 400; k++) {
      const int z = 2000 + k, x = (int)((((short)key[i] + .9) - OFX) * z / H), y = (int)((((short)(key[i] >> 16) + .1) - OFY) * z / H);
      if (ngte_rtps(&p, x, y, z).sxy == key[i]) {
        ngte_rtps_w(&p, (uint32_t)(x & 0xFFFF) | (uint32_t)y << 16, (uint32_t)z); /* (recorded) */
        break;
      }
    }
    CHECK(k < 400, "a face: no other point on corner %d's pixel", i);
  }
  for (k = 0; k < 3; k++)
    prim[k] = key[k];
  if (s) {
    psx_sky_face_begin(s, id, prim, OFX << 16, OFY << 16, H, 3);
    const uint32_t screen[] = {0, 512, 512 | (240u << 16)};
    psx_sky_face_tri(s, screen);
    for (i = 0; i < 3; i++)
      psx_sky_face_side(s, i, key[i], key[(i + 1) % 3]);
    for (i = 0; i < 3; i++)
      s->f.on[i] = 1u << i | 1u << (i + 2) % 3; /* the clipper's cuts are tests/sky_cut's */
    psx_sky_face_put(s, prim, key);
    psx_sky_face_end(s);
  }
}

typedef struct {
  VCacheVert v[6];
  uint32_t ref[6];
} Ans;
static const VCacheVert k_none = {99, 99, 99};
/* what the walk leaves for a primitive: in the game's answers, or (own) the presenter's from its thread */
static Ans walk(const uint32_t *prim, int n, int own) {
  GrVertex *const vb = own ? s_own_vb : s_vb;
  const VCacheVert *const from = own ? psx_vcache_pres_side() : g_vcache_side;
  short *xy[4];
  Ans a;
  int i;
  memset(vb, 0, sizeof *vb * 6);
  for (i = 0; i < 6; i++) {
    g_vcache_side[i] = k_none;
    if (own)
      ((VCacheVert *)(uintptr_t)from)[i] = k_none;
  }
  xy_of(prim, xy, n);
  psx_vcache_poly(vb, xy, n, g_vcache_side);
  memcpy(a.v, from, sizeof a.v);
  if (own)
    for (i = 0; i < 6; i++)
      CHECK(!memcmp(&g_vcache_side[i], &k_none, sizeof k_none), "the presenter's thread wrote in the game's answers");
  for (i = 0; i < 6; i++)
    memcpy(&a.ref[i], &vb[i].tcx, 4);
  return a;
}

/* triangle i of a draw: each corner at its own projection */
static void want(const char *what, const uint32_t *prim, int which, int i, const Ans *a) {
  int k, none = 0;
  double p[3][3];
  for (k = 0; k < 3; k++) {
    point(which, k_tri[i][k], p[k]);
    none |= p[k][2] <= 0;
  }
  for (k = 0; k < 3; k++) {
    const double kx = (short)prim[2 * k] + 0.5, ky = (short)(prim[2 * k] >> 16) + 0.5;
    const double x = OFX + p[k][0] * H / p[k][2], y = OFY + p[k][1] * H / p[k][2];
    const int out = p[k][2] <= 0;
    CHECK((a->ref[k] & VREF_POLY) && !(a->ref[k] & VREF_PERSP) == !!none, "%s %d: corner %d ref %08x", what, i, k, a->ref[k]);
    if (out)
      CHECK(a->v[k].dx == 0 && a->v[k].dy == 0, "%s %d: corner %d behind the eye off its pixel", what, i, k);
    else
      CHECK(fabs(kx + (double)a->v[k].dx - x) < 0.005 && fabs(ky + (double)a->v[k].dy - y) < 0.005,
            "%s %d: corner %d at %.3f %.3f, not %.3f %.3f", what, i, k, kx + (double)a->v[k].dx, ky + (double)a->v[k].dy, x, y);
    CHECK(fabs((double)a->v[k].w - (none ? 1 : p[k][2])) < 0.01, "%s %d: corner %d depth %.3f, not %.3f", what, i, k,
          (double)a->v[k].w, none ? 1 : p[k][2]);
    CHECK(!(a->ref[k] & VREF_CLAMP) == (k_tri[i][k] != 1), "%s %d: corner %d clamped: ref %08x", what, i, k, a->ref[k]);
  }
}
static int same(const Ans *a, const Ans *b) { return !memcmp(a, b, sizeof *a); }

int main(void) {
  const char *const mu = getenv("VC_SKY_MUTANT");
  const uintptr_t base0 = g_psx_arena_base;
  uint32_t *pool[2];
  PsxVcacheFrame f;
  Ans a, b, old[POLYS];
  uint32_t found, id0;
  int i, k;
  g_vh_test_mutant = mu ? atoi(mu) : 0;
  unsetenv("VC_HELPER");
  unsetenv("VC_HANDOVER");
  unsetenv("VC_SKY_CUT");
  s_mem = calloc(1, PSX_MEM_SIZE);
  s_copy = calloc(1, PSX_MEM_SIZE);
  if (!s_mem || !s_copy)
    return 1;
  g_psx_arena_base = (uintptr_t)s_mem;
  pool[0] = s_mem + 1000, pool[1] = s_mem + 9000;
  psx_vcache_enable(2);
  CHECK(g_sky_cut && g_pres_sky_cut, "sky_cut is off by default"); /* (#401) */
  psx_vcache_set_sky_cut(0);
  CHECK(!g_sky_cut && !g_pres_sky_cut, "sky_cut=0 leaves it on");
  psx_vcache_double();
  psx_vcache_ot_done();

  /* sky_cut=0: what the table alone gives these primitives */
  draw(NULL, NULL, pool[0], 0);
  for (i = 0; i < POLYS; i++)
    old[i] = walk(pool[0] + i * WORDS, 3, 0);

  psx_vcache_set_sky_cut(1);
  CHECK(g_sky_cut && g_pres_sky_cut, "sky_cut=1 without its lists");
  if (!g_sky_cut || !g_pres_sky_cut)
    return 1;
  a = walk(pool[0], 3, 0);
  CHECK(same(&a, &old[0]) && !g_sky_cut->read.lists, "before the first portal: not as with sky_cut=0");

  /* in place: the list just linked */
  for (k = 0; k < 4; k++) {
    uint32_t *const p = pool[s_id >> 11 & 1];
    draw(g_sky_cut, &s_id, p, k);
    next_list();
    psx_vcache_frame_take(&f);
    psx_vcache_ot_done();
    for (i = 0; i < POLYS; i++) {
      a = walk(p + i * WORDS, 3, 0);
      want("in place", p + i * WORDS, k, i, &a);
      psx_vcache_frame_use(&f); /* ... and with the frame it was taken with */
      b = walk(p + i * WORDS, 3, 0);
      psx_vcache_frame_use(NULL);
      CHECK(same(&a, &b), "with its frame, %d differs", i);
    }
  }

  /* a face, beside its sky */
  for (k = 0; k < 3; k++) {
    uint32_t *const p = pool[s_id >> 11 & 1], *const q = p + 100;
    short *xy[4] = {(short *)&p[0], (short *)&p[1], (short *)&p[2], (short *)&p[2]};
    draw_face(g_sky_cut, &s_id, p, k, 0);
    draw(g_sky_cut, &s_id, q, k);
    next_list();
    psx_vcache_frame_take(&f);
    psx_vcache_ot_done();
    psx_vcache_frame_use(&f);
    memset(s_vb, 0, sizeof *s_vb * 6);
    psx_vcache_poly(s_vb, xy, 3, g_vcache_side);
    for (i = 0; i < 3; i++) {
      const VCacheVert *const c = &g_vcache_side[i];
      uint32_t ref;
      double v[3];
      point(k, k_face[0][i], v);
      memcpy(&ref, &s_vb[i].tcx, 4);
      CHECK(ref == VREF_POLY && c->w == 1, "a face: corner %d not flat: ref %08x, depth %.3f", i, ref, (double)c->w);
      CHECK(fabs((short)p[i] + .5 + (double)c->dx - (OFX + v[0] * H / v[2])) < 0.005 &&
                fabs((short)(p[i] >> 16) + .5 + (double)c->dy - (OFY + v[1] * H / v[2])) < 0.005,
            "a face: corner %d at another place than its own: %.3f %.3f off its pixel, not %.3f %.3f", i, (double)c->dx,
            (double)c->dy, OFX + v[0] * H / v[2] - (short)p[i] - .5, OFY + v[1] * H / v[2] - (short)(p[i] >> 16) - .5);
    }
    for (i = 0; i < POLYS; i++) {
      a = walk(q + i * WORDS, 3, 0);
      want("the sky after a face", q + i * WORDS, k, i, &a);
    }
    psx_vcache_frame_use(NULL);
  }

  /* a face that is turned over: its area counts against it, so nothing of the outline is covered */
  for (k = 0; k < 3; k++) {
    uint32_t *const p = pool[s_id >> 11 & 1], *const q = p + 100;
    short *xy[4] = {(short *)&p[0], (short *)&p[1], (short *)&p[2], (short *)&p[2]};
    SkyCut *const s = g_sky_cut;
    const uint32_t faces = s->made.faces, old_way = s->made.face_old;
    VCacheVert side[3];
    uint32_t ref[3], ref0[3];
    draw_face(s, &s_id, p, k, 1);
    draw(s, &s_id, q, k);
    CHECK(s->made.faces == faces && s->made.face_old == old_way + 1, "a face turned over: not left to the table");
    next_list();
    psx_vcache_frame_take(&f);
    psx_vcache_ot_done();
    psx_vcache_frame_use(&f);
    memset(s_vb, 0, sizeof *s_vb * 6);
    psx_vcache_poly(s_vb, xy, 3, g_vcache_side);
    for (i = 0; i < 3; i++)
      side[i] = g_vcache_side[i], memcpy(&ref[i], &s_vb[i].tcx, 4);
    memset(s_vb, 0, sizeof *s_vb * 6);
    g_sky_cut = NULL;
    psx_vcache_poly(s_vb, xy, 3, g_vcache_side);
    g_sky_cut = s;
    for (i = 0; i < 3; i++) {
      memcpy(&ref0[i], &s_vb[i].tcx, 4);
      CHECK(ref[i] == ref0[i] && !memcmp(&side[i], &g_vcache_side[i], sizeof side[i]) && ref[i] & VREF_PERSP &&
                side[i].w > 1500,
            "a face turned over: corner %d not the table's: ref %08x and %08x, depth %.3f and %.3f", i, ref[i], ref0[i],
            (double)side[i].w, (double)g_vcache_side[i].w);
    }
    for (i = 0; i < POLYS; i++) {
      a = walk(q + i * WORDS, 3, 0);
      want("the sky after a face turned over", q + i * WORDS, k, i, &a);
    }
    psx_vcache_frame_use(NULL);
  }

  /* later, out of the copy: the game has drawn the next list and linked it by then, and waits for this walk to end */
  {
    uint32_t *const p = pool[s_id >> 11 & 1], *const c = s_copy + (p - s_mem);
    draw(g_sky_cut, &s_id, p, 4);
    next_list();
    memcpy(s_copy, s_mem, PSX_MEM_SIZE);
    psx_vcache_frame_take(&f);
    psx_vcache_ot_done();
    draw(g_sky_cut, &s_id, pool[s_id >> 11 & 1], 5);
    next_list();
    psx_vcache_frame_use(&f);
    s_gw.copy = (uintptr_t)s_copy;
    found = g_sky_cut->read.found;
    for (i = 0; i < POLYS; i++) {
      a = walk(c + i * WORDS, 3, 0);
      want("later", c + i * WORDS, 4, i, &a);
    }
    CHECK(g_sky_cut->read.found == found + POLYS, "later: %u of %d answered", g_sky_cut->read.found - found, POLYS);
    s_gw.copy = 0;
    psx_vcache_frame_use(NULL);
    psx_vcache_frame_take(&f);
    psx_vcache_ot_done();
  }

  /* not asked: a quad with a triangle's words; other words at that address; the list two draws on; a frame without a portal */
  {
    uint32_t *const p = pool[~s_id >> 11 & 1]; /* the list just linked, draw 5 */
    a = walk(p, 3, 0);
    want("the one after it", p, 5, 0, &a);
    found = g_sky_cut->read.found;
    a = walk(p, 4, 0);
    CHECK(g_sky_cut->read.found == found, "a quad was answered as a triangle");
    p[0] ^= 1;
    a = walk(p, 3, 0);
    p[0] ^= 1;
    CHECK(g_sky_cut->read.found == found, "other words at a kept address were answered");
    next_list(); /* a list with no portal in it */
    psx_vcache_frame_take(&f);
    psx_vcache_ot_done();
    psx_vcache_frame_use(&f);
    a = walk(p, 3, 0);
    psx_vcache_frame_use(NULL);
    b = walk(p, 3, 0);
    CHECK(g_sky_cut->read.found == found && same(&a, &b), "a list with no portal answered from an older one");
  }

  /* the presenter's: its own list, from its own cursor, in its own buffer and at the game's list's addresses */
  for (k = 0; k < 2; k++) {
    id0 = s_id;
    draw(g_sky_cut, &s_id, pool[s_id >> 11 & 1], 6);
    next_list();
    psx_vcache_frame_take(&f);
    psx_vcache_ot_done();
    psx_vcache_pres_begin(1);
    s_pres_id++;
    draw(g_pres_sky_cut, &s_pres_id, s_pres_pool, 7 + k);
    if (k)
      psx_vcache_pres_detach(); /* its walk on its own thread */
    CHECK(!k || psx_vcache_pres_side(), "the presenter has no answers of its own");
    found = g_pres_sky_cut->read.found;
    for (i = 0; i < POLYS; i++) {
      a = walk(s_pres_pool + i * WORDS, 3, k);
      want(k ? "the presenter's, on its thread" : "the presenter's", s_pres_pool + i * WORDS, 7 + k, i, &a);
    }
    CHECK(g_pres_sky_cut->read.found == found + POLYS, "the presenter's: %u of %d answered",
          g_pres_sky_cut->read.found - found, POLYS);
    if (k) { /* the game's walk meanwhile */
      a = walk(pool[id0 >> 11 & 1], 3, 0);
      want("the game's beside it", pool[id0 >> 11 & 1], 6, 0, &a);
      psx_vcache_pres_end();
    } else
      psx_vcache_ot_done();
  }

  psx_vcache_set_sky_cut(0);
  psx_vcache_ot_done();
  draw(NULL, NULL, pool[0], 0);
  for (i = 0; i < POLYS; i++) {
    a = walk(pool[0] + i * WORDS, 3, 0);
    CHECK(same(&a, &old[i]), "with 0 again, %d differs", i);
  }
  g_psx_arena_base = base0;
  printf("test_vcache_sky: %s (%d checks, %d failed)\n", s_fail ? "FAILED" : "ok", s_checks, s_fail);
  return s_fail != 0;
}
