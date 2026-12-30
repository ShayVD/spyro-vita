/* The terrain decoder (src/platform/common/terrain_mesh.c, #356) on its own:
 *
 *   test_terrain synth [-m MUTANT] [-s SEED]
 *     sectors the test packs itself: every face kind against vertices worked
 *     out here, the faces' winding on the screen, the bands, the fog, the
 *     refill, sectors that move (terrain_gpu=1, #358: what the renderer gets,
 *     and that nothing it still reads is written over), near faces (#359:
 *     which, their pieces, their textures' places, and what happens without
 *     room for either), the parts terrain_check=1 draws in (#388), and
 *     malformed sectors, with a page that can't be read right after the data.
 *   test_terrain levels WAD.WAD
 *     every level of the user's disc: the counts of section 2 of the design
 *     (docs/terrain-gpu.md) and the buffers' own rules. Exit 77 without the
 *     file.
 *
 * test_terrain_env.c compares the same code with the game's renderer. */
#include "psx_terrain.h"
#include "../../src/game/terrain_fill.h"
#include "wad.h"

#include <math.h>
#include <signal.h>
#include <sys/mman.h>
#include <unistd.h>

int g_terrain_mutant, g_terrain_test_verts, g_terrain_test_places;
static int s_checks, s_fail;

#define CHECK(ok, ...)                                                         \
  do {                                                                         \
    s_checks++;                                                                \
    if (!(ok) && s_fail++ < 20) {                                              \
      printf("terrain FAIL: ");                                                \
      printf(__VA_ARGS__);                                                     \
      printf("\n");                                                            \
    }                                                                          \
  } while (0)

/* ---- a packed level ---- */

enum { BASE = 0x80123450u, MAXB = 1 << 16 };
static uint8_t s_buf[MAXB];
static uint32_t s_len;

static void put32(uint32_t v) {
  int k;
  for (k = 0; k < 4; k++)
    s_buf[s_len++] = (uint8_t)(v >> (8 * k));
}
static uint32_t rd32_test(uint32_t at) {
  return (uint32_t)s_buf[at] | (uint32_t)s_buf[at + 1] << 8 | (uint32_t)s_buf[at + 2] << 16 | (uint32_t)s_buf[at + 3] << 24;
}
static void set32(uint32_t at, uint32_t v) {
  const uint32_t len = s_len;
  s_len = at;
  put32(v);
  s_len = len;
}
static uint32_t vert(int x, int y, int z) { return (uint32_t)x << 21 | (uint32_t)y << 10 | (uint32_t)z; }

static uint32_t seed = 358;
static int rnd(int n) { /* 0..n-1 */
  seed = seed * 1103515245u + 12345u;
  return (int)((seed >> 8) % (uint32_t)n);
}

/* The sector's parts, as words */
typedef struct {
  uint32_t lv[4], lc[4], lp[8][2], hv[5], hn[5], hf[5], hp[255][4];
  int nlv, nlc, nlp, nhv, nhc, nhp;
  uint32_t kind;
} Parts;

/* Four LP corners and four HP ones of a square in the plane x = 400, facing
 * -x: seen from there, corner 0 is top left, 1 top right, 2 bottom right and
 * 3 bottom left (y grows to the left, z up). */
static uint32_t corner(int k) {
  static const int c[4][2] = {{300, 200}, {100, 200}, {100, 40}, {300, 40}};
  return vert(400, c[k][0], c[k][1]);
}
static uint32_t hp_v(int a, int b, int c, int d) {
  return (uint32_t)a << 24 | (uint32_t)b << 16 | (uint32_t)c << 8 | (uint32_t)d;
}
static uint32_t lp_v(int a, int b, int c, int d) {
  return (uint32_t)a << 26 | (uint32_t)b << 20 | (uint32_t)c << 14 | (uint32_t)d << 8;
}

enum { HPF_NOFADE = 1, HPF_REV = 2, HPF_2S = 4, HPF_BIAS5 = 5 << 3, HPF_NOSUB = 0x80 };

static void add_hp(Parts *p, uint32_t v, uint32_t c, uint32_t tex, uint32_t flags) {
  uint32_t *const f = p->hp[p->nhp++];
  f[0] = v, f[1] = c, f[2] = tex, f[3] = flags;
}
static void add_lp(Parts *p, uint32_t v, uint32_t c) {
  p->lp[p->nlp][0] = v;
  p->lp[p->nlp++][1] = c;
}

/* Origin 1000, 2000, 3000 */
static void put_sector(const Parts *p) {
  int k, j;
  const int lw = p->nlv + p->nlc + p->nlp * 2;
  put32(1200u << 16 | 2200u);
  put32(3100u << 16 | p->kind | 500u);
  put32(1000u << 16 | 2000u);
  put32(3000u << 16 | 0x123u);
  put32((uint32_t)p->nlv | (uint32_t)p->nlc << 8 | (uint32_t)p->nlp << 16);
  put32((uint32_t)p->nhv | (uint32_t)p->nhc << 8 | (uint32_t)p->nhp << 16 | (uint32_t)lw << 24);
  put32(0xFFFFFFFFu);
  for (k = 0; k < p->nlv; k++) put32(p->lv[k]);
  for (k = 0; k < p->nlc; k++) put32(p->lc[k]);
  for (k = 0; k < p->nlp; k++) put32(p->lp[k][0]), put32(p->lp[k][1]);
  for (k = 0; k < p->nhv; k++) put32(p->hv[k]);
  for (k = 0; k < p->nhc; k++) put32(p->hn[k]);
  for (k = 0; k < p->nhc; k++) put32(p->hf[k]);
  for (k = 0; k < p->nhp; k++)
    for (j = 0; j < 4; j++) put32(p->hp[k][j]);
}

/* near colour k, far colour k, LP colour k: all different */
static uint32_t colour(int which, int k) {
  return 0x55000000u | (uint32_t)(which * 60 + k * 10 + 3) << 16 | (uint32_t)(which * 60 + k * 10 + 2) << 8 |
         (uint32_t)(which * 60 + k * 10 + 1);
}

static Parts parts(void) {
  Parts p;
  int k;
  memset(&p, 0, sizeof p);
  p.nlv = p.nlc = p.nhv = p.nhc = 4;
  for (k = 0; k < 4; k++) {
    p.lv[k] = p.hv[k] = corner(k);
    p.hn[k] = colour(0, k);
    p.hf[k] = colour(1, k);
    p.lc[k] = colour(2, k);
  }
  return p;
}

typedef struct {
  TerrainCounts n;
  TerrainMesh m;
  int r;
} Built;

static Built build(const TerrainLevel *lv) {
  Built b;
  memset(&b, 0, sizeof b);
  b.r = terrain_mesh_count(lv, &b.n);
  if (b.r != TERRAIN_OK)
    return b;
  b.m.hp = calloc(b.n.hp_verts + 1, sizeof *b.m.hp);
  b.m.lp = calloc(b.n.lp_verts + 1, sizeof *b.m.lp);
  b.m.idx = calloc(b.n.indices + 1, sizeof *b.m.idx);
  b.m.semi = calloc(b.n.semi + 1, 1);
  b.m.sec = calloc(b.n.sectors + 1, sizeof *b.m.sec);
  b.r = terrain_mesh_build(lv, &b.n, &b.m);
  return b;
}
static void drop(Built *b) {
  free(b->m.hp), free(b->m.lp), free(b->m.idx), free(b->m.semi), free(b->m.sec);
}

/* A table of one sector, then the sector */
static TerrainLevel one(const Parts *p) {
  TerrainLevel lv;
  s_len = 0;
  put32(BASE + 4);
  put_sector(p);
  lv.mem = s_buf, lv.addr = BASE, lv.size = s_len;
  lv.sectors = BASE, lv.count = 1, lv.tiles = 10, lv.hq = 0;
  return lv;
}

/* A camera at -x of the square (or behind it), looking along +x (-x): the
 * game's camera space is (-dy, -dz, dx) for a view along +x. */
static TerrainCamera camera(int behind, int dist) {
  TerrainCamera c;
  memset(&c, 0, sizeof c);
  c.r[0][0] = behind ? -4096 : 4096;
  c.r[1][1] = 4096 * 320 / 512;
  c.r[2][2] = behind ? -4096 : 4096;
  c.pos[0] = (float)((1000 + 400) * 4 + (behind ? dist : -dist));
  c.pos[1] = (2000 + 200) * 4;
  c.pos[2] = (3000 + 120) * 4;
  c.ofx = 256, c.ofy = 120, c.h = 341;
  c.cx = 256, c.cy = 120, c.hw = 256, c.hh = 120;
  c.lod = c.lod1 = 0x8000, c.cull = 0x40000;
  return c;
}
static TerrainView view(int behind, int dist) {
  const TerrainCamera c = camera(behind, dist);
  TerrainView v;
  terrain_view_set(&v, &c);
  v.borrow = 0; /* exact places here; test_terrain_env has the game's */
  return v;
}

/* Twice the triangle's area on the screen, positive when clockwise as seen
 * (clip y is up) */
static float turn(const TerrainVsOut *a, const TerrainVsOut *b, const TerrainVsOut *c) {
  const float ax = a->pos[0] / a->pos[3], ay = a->pos[1] / a->pos[3];
  return -((b->pos[0] / b->pos[3] - ax) * (c->pos[1] / c->pos[3] - ay) -
           (c->pos[0] / c->pos[3] - ax) * (b->pos[1] / b->pos[3] - ay));
}

/* ---- the checks ---- */

/* An HP face's vertices, against the corners named here. uv: a digit pair a
 * corner, right and down. */
static void want_hp(const TerrainMesh *m, uint32_t at, int n, const int *v, const int *c, const char *uv, int bias,
                    int tile, int nofade, int nosub, const char *what) {
  static const int cx[4][2] = {{300, 200}, {100, 200}, {100, 40}, {300, 40}};
  int k, a, sum[3] = {0, 0, 0};
  for (k = 0; k < 4; k++) {
    const int i = v[n == 3 && k == 3 ? 2 : k];
    sum[0] += 400, sum[1] += cx[i][0], sum[2] += cx[i][1];
  }
  for (k = 0; k < n; k++) {
    const TerrainHpVertex *const o = &m->hp[at + (uint32_t)k];
    const int p[3] = {400, cx[v[k]][0], cx[v[k]][1]}, org[3] = {1000, 2000, 3000};
    for (a = 0; a < 3; a++) {
      CHECK(o->pos[a] == (float)((org[a] + p[a]) * 4), "%s: corner %d position %d: %g", what, k, a, o->pos[a]);
      CHECK(o->centre[a] == sum[a] - p[a] * 4, "%s: corner %d centroid %d: %d, want %d", what, k, a, o->centre[a],
            sum[a] - p[a] * 4);
      CHECK(o->near_c[a] == c[k] * 10 + 1 + a && o->far_c[a] == 60 + c[k] * 10 + 1 + a,
            "%s: corner %d colour %d: %d and %d", what, k, a, o->near_c[a], o->far_c[a]);
    }
    CHECK(o->uv[0] == (uv[k * 2] - '0') * 31 && o->uv[1] == (uv[k * 2 + 1] - '0') * 31,
          "%s: corner %d texture place %d,%d", what, k, o->uv[0], o->uv[1]);
    CHECK(o->bias == bias, "%s: OT bias %d, want %d", what, o->bias, bias);
    CHECK(o->tile == tile && o->nofade == nofade && o->nosub == nosub, "%s: tile %d nofade %d nosub %d", what,
          o->tile, o->nofade, o->nosub);
  }
}

static void check_faces(void) {
  static const int q[4] = {0, 1, 2, 3}, rc[4] = {3, 2, 1, 0}, t[3] = {0, 1, 3}, t2[3] = {1, 2, 3}, tc[3] = {2, 0, 1};
  Parts p = parts();
  TerrainLevel lv;
  Built b;
  const TerrainSector *s;
  uint32_t k;
  add_hp(&p, hp_v(0, 1, 2, 3), hp_v(3, 2, 1, 0), 7, HPF_BIAS5);
  add_hp(&p, hp_v(0, 1, 3, 3), hp_v(2, 0, 1, 1), 0x002, 0);
  add_hp(&p, hp_v(0, 1, 3, 3), hp_v(2, 0, 1, 1), 0x102, 0);
  add_hp(&p, hp_v(0, 1, 3, 3), hp_v(2, 0, 1, 1), 0x202, 0);
  add_hp(&p, hp_v(0, 1, 3, 3), hp_v(2, 0, 1, 1), 0x302, HPF_NOFADE);
  add_hp(&p, hp_v(0, 1, 2, 3), hp_v(0, 1, 2, 3), 0x85, 0);         /* semi-transparent */
  add_hp(&p, hp_v(0, 1, 2, 3), hp_v(3, 2, 1, 0), 0xFF, HPF_NOSUB); /* no texture */
  add_hp(&p, hp_v(1, 2, 3, 3), hp_v(2, 0, 1, 1), 0xFF, HPF_2S);
  add_hp(&p, hp_v(0, 1, 2, 3), hp_v(3, 2, 1, 0), 3, HPF_2S | (7 << 3));
  /* (an LP quad's corners go 0, 1, 3, 2 round) */
  add_lp(&p, lp_v(0, 1, 3, 2) | 9, lp_v(0, 1, 2, 3) | 21 << 3);
  add_lp(&p, lp_v(0, 1, 2, 2), lp_v(0, 1, 2, 2) | 4); /* semi-transparent */
  add_lp(&p, lp_v(0, 1, 2, 2) | 0x80, lp_v(3, 1, 2, 2));
  lv = one(&p);
  b = build(&lv);
  CHECK(b.r == TERRAIN_OK, "build: %d", b.r);
  if (b.r != TERRAIN_OK)
    return;
  CHECK(b.n.bad == 0 && b.n.hp_verts == 27 && b.n.lp_verts == 7 && b.n.semi == 2, "lengths: %u bad, %u HP, %u LP, %u",
        b.n.bad, b.n.hp_verts, b.n.lp_verts, b.n.semi);
  want_hp(&b.m, 0, 4, q, rc, "00101101", 20, 7, 0, 0, "quad");
  want_hp(&b.m, 4, 3, t, tc, "001001", 0, 2, 0, 0, "triangle, rotation 0");
  want_hp(&b.m, 7, 3, t, tc, "101100", 0, 2, 0, 0, "triangle, rotation 1");
  want_hp(&b.m, 10, 3, t, tc, "110110", 0, 2, 0, 0, "triangle, rotation 2");
  want_hp(&b.m, 13, 3, t, tc, "010011", 0, 2, 255, 0, "triangle, rotation 3");
  want_hp(&b.m, 16, 4, q, rc, "00101101", 0, 0, 0, 255, "untextured quad");
  want_hp(&b.m, 20, 3, t2, tc, "001001", 0, 0, 0, 0, "untextured triangle");
  want_hp(&b.m, 23, 4, q, rc, "00101101", 28, 3, 0, 0, "double-sided quad");
  s = b.m.sec;
  CHECK(s->idx[TERRAIN_HP_TEX].count == 6 + 4 * 3 && s->idx[TERRAIN_HP_TEX_2S].count == 6 &&
            s->idx[TERRAIN_HP_FLAT].count == 6 && s->idx[TERRAIN_HP_FLAT_2S].count == 3 &&
            s->idx[TERRAIN_LP].count == 6 && s->idx[TERRAIN_LP_2S].count == 3,
        "the classes' ranges");
  CHECK(s->hp_semi.count == 1 && b.m.semi[s->hp_semi.first] == 5 && s->lp_semi.count == 1 &&
            b.m.semi[s->lp_semi.first] == 1, "the semi-transparent faces");
  CHECK(s->sphere[0] == 1200 && s->sphere[1] == 2200 && s->sphere[2] == 3100 && s->radius == 500 &&
            s->face_flags == 0x123 && s->flags == 0, "the sector's own words");
  /* the LP: corners 0, 1, 3, 2; the triangle's centroid counts corner 2 twice */
  CHECK(b.m.lp[0].pos[1] == 2300 * 4 && b.m.lp[2].pos[1] == 2300 * 4 && b.m.lp[2].pos[2] == 3040 * 4 &&
            b.m.lp[3].pos[1] == 2100 * 4, "LP positions");
  CHECK(b.m.lp[0].bias == 21 && b.m.lp[0].near_bias == 9 && b.m.lp[0].c[0] == 121 && b.m.lp[3].c[2] == 153,
        "LP biases and colours: %d %d %d %d", b.m.lp[0].bias, b.m.lp[0].near_bias, b.m.lp[0].c[0], b.m.lp[3].c[2]);
  CHECK(b.m.lp[4].centre[1] == (300 + 100 + 100 + 100) - 300 * 4 && b.m.lp[4].c[0] == 151, "LP triangle: %d %d",
        b.m.lp[4].centre[1], b.m.lp[4].c[0]);
  for (k = 0; k < b.n.indices; k++)
    CHECK(b.m.idx[k] < (k < s->idx[TERRAIN_LP].first ? b.n.hp_verts : b.n.lp_verts), "index %u", k);
  drop(&b);
}

/* What faces the camera is clockwise, for each kind of face and its reversed
 * twin; from behind it is not. */
static void check_winding(void) {
  int kind, behind, k;
  for (kind = 0; kind < 6; kind++)
    for (behind = 0; behind < 2; behind++) {
      Parts p = parts();
      TerrainLevel lv;
      TerrainView v = view(behind, 0x1800);
      Built b;
      /* all seen from -x: clockwise 0, 1, 2, 3 */
      if (kind == 0) add_hp(&p, hp_v(0, 1, 2, 3), 0, 1, 0);
      if (kind == 1) add_hp(&p, hp_v(3, 2, 1, 0), 0, 1, HPF_REV);
      if (kind == 2) add_hp(&p, hp_v(0, 1, 2, 2), 0, 1, 0);
      if (kind == 3) add_hp(&p, hp_v(2, 1, 0, 0), 0, 1, HPF_REV);
      if (kind == 4) add_lp(&p, lp_v(0, 1, 3, 2), 0);
      if (kind == 5) add_lp(&p, lp_v(0, 1, 2, 2), 0);
      lv = one(&p);
      b = build(&lv);
      CHECK(b.r == TERRAIN_OK && b.n.indices == (kind == 0 || kind == 1 || kind == 4 ? 6u : 3u), "winding: build");
      v.lp_near = -1; /* the LP at any distance */
      for (k = 0; b.r == TERRAIN_OK && k < (int)b.n.indices; k += 3) {
        TerrainVsOut o[3];
        int j;
        float s;
        for (j = 0; j < 3; j++)
          if (kind >= 4)
            terrain_vs_lp(&v, &b.m.lp[b.m.idx[k + j]], &o[j]);
          else
            terrain_vs_hp(&v, &b.m.hp[b.m.idx[k + j]], &o[j]);
        s = turn(&o[0], &o[1], &o[2]);
        CHECK(o[0].keep == 1, "winding: kind %d not drawn", kind);
        CHECK(behind ? s < -1e-4f : s > 1e-4f, "winding: kind %d %s, triangle %d: %g", kind,
              behind ? "from behind" : "from the front", k / 3, s);
      }
      drop(&b);
    }
}

/* The square's distance is its depth: bands, slots, fog rows, colours */
static void check_stage(void) {
  Parts p = parts();
  TerrainLevel lv;
  Built b;
  TerrainVsOut o;
  int d, k;
  add_hp(&p, hp_v(0, 1, 2, 3), hp_v(0, 1, 2, 3), 1, HPF_BIAS5);
  add_hp(&p, hp_v(0, 1, 2, 3), hp_v(0, 1, 2, 3), 1, HPF_NOSUB | HPF_NOFADE);
  add_lp(&p, lp_v(0, 1, 3, 2), lp_v(0, 1, 2, 3) | 2 << 3);
  lv = one(&p);
  b = build(&lv);
  CHECK(b.r == TERRAIN_OK, "stage: build");
  for (d = 0x100; d < 0x2800; d += 7) {
    const TerrainView v = view(0, d);
    const int zs = d * 4, row = zs / 4 - 0x1000 > 0 ? (zs / 128 * 32 - 0x1000) >> 8 : 0;
    const int near_edge = zs % 128 < 2; /* (the half units the GTE cuts) */
    float w;
    terrain_vs_hp(&v, &b.m.hp[0], &o);
    CHECK(o.zsum == (float)zs - 2, "stage: zsum %g at %d", o.zsum, zs);
    CHECK(o.keep == (zs - 2 >= 0x2000 - 4 && zs - 2 < 0x8000), "stage: keep %g at %d", o.keep, zs);
    if (!near_edge)
      CHECK(floorf(o.slot) == (float)(zs / 128 + 20), "stage: slot %g at %d", o.slot, zs);
    if (o.keep == 1) {
      if (!near_edge)
        CHECK(o.row == (float)row, "stage: row %g, want %d", o.row, row);
      CHECK(o.pos[3] == (float)d, "stage: w %g at %d", o.pos[3], d);
      { /* terrain_gpu=3's key, less than TERRAIN_KEY_IN farther (psx_terrain.h) */
        const float key = (1 - o.pos[2] / o.pos[3]) * 65536, at = 2 * (TERRAIN_KEY_SLOT0 - floorf(o.slot));
        CHECK(key < at + 0.02f && key > at - TERRAIN_KEY_IN - 0.02f, "stage: key %g in slot %g", key, o.slot);
      }
      w = d < 0x1000 ? 1 : d > 0x2000 ? 0 : (float)(0x2000 - d) / 4096;
      CHECK(fabsf(o.rgb[0] * 255 - (61 + (1 - 61) * w)) < 0.01f, "stage: colour %g", o.rgb[0] * 255);
      /* row k is (k - 1/2) / 16 of the way to level 16 (128 of 255) */
      const float r = o.row > 0 ? (o.row * 2 - 1) / 32 : 0;
      CHECK(fabsf(o.a[0] - o.rgb[0] * 255 / 128 * (1 - r)) < 1e-5f && fabsf(o.b[0] - o.rgb[0] * r) < 1e-5f,
            "stage: fog");
    } else {
      CHECK(o.pos[0] == 2 && o.pos[1] == 2 && o.pos[2] == 2 && o.pos[3] == 1, "stage: a dropped vertex's place");
    }
    terrain_vs_hp(&v, &b.m.hp[4], &o); /* never cut, never fogged */
    CHECK(o.keep == (zs - 2 < 0x8000) && o.row == 0, "stage: nosub, nofade at %d: %g %g", zs, o.keep, o.row);
    CHECK(o.keep == 0 || fabsf(o.rgb[0] * 255 - 1) < 0.01f, "stage: nofade colour %g", o.rgb[0] * 255);
    terrain_vs_lp(&v, &b.m.lp[0], &o);
    if (zs % 128 >= 16 && zs % 128 < 112) {
      CHECK(floorf(o.slot) == (float)(zs / 128 + 16 + 64), "stage: LP slot %g at %d", o.slot, zs);
      CHECK(o.keep == (zs / 128 >= 0x100 - 0x20), "stage: LP keep %g at %d", o.keep, zs); /* no corner farther */
    }
  }
  /* the corners' places on the screen */
  {
    const TerrainView v = view(0, 0x1000);
    static const int c[4][2] = {{300, 200}, {100, 200}, {100, 40}, {300, 40}};
    for (k = 0; k < 4; k++) {
      const float x = (float)(200 - c[k][0]) * 4 * 341 / 0x1000, y = (float)(120 - c[k][1]) * 4 * 341 / 0x1000 * .625f;
      terrain_vs_hp(&v, &b.m.hp[k], &o);
      CHECK(fabsf(o.pos[0] / o.pos[3] * 256 - x) < 0.01f && fabsf(-o.pos[1] / o.pos[3] * 120 - y) < 0.01f,
            "stage: corner %d at %g, %g", k, o.pos[0] / o.pos[3] * 256, -o.pos[1] / o.pos[3] * 120);
    }
  }
  drop(&b);
}

/* The LP's near limit (DrawLowSectors): a face goes in when its mean depth is
 * at the limit, or up to 0x20 slots short of it with a corner past it. Faces
 * put at random around it, some with a bias of their own, some marked; every
 * vertex has to say what the game's whole numbers say. */
static void check_lp_near(void) {
  int i, k, in = 0, out = 0, mean_only = 0;
  for (i = 0; i < 4000; i++) {
    Parts p = parts();
    const int n = 3 + rnd(2), nb = rnd(3) ? 0 : rnd(6), mark = rnd(4) == 0;
    const int near = (mark ? 0x100 : 0x180) - 0x20;
    int z[4], y[4], h[4], mean, d, most = 0, want;
    TerrainLevel lv;
    TerrainVsOut o;
    TerrainView v;
    TerrainCamera c;
    Built b;
    for (k = 0; k < 4; k++) { /* the sector's own places: along the view, across, up */
      z[k] = rnd(500), y[k] = rnd(400), h[k] = rnd(240);
      if (n == 3 && k == 3)
        z[k] = z[2], y[k] = y[2], h[k] = h[2];
      p.lv[k] = vert(z[k], y[k], h[k]);
    }
    p.nlv = 4;
    add_lp(&p, n == 4 ? lp_v(0, 1, 2, 3) | (uint32_t)nb : lp_v(0, 1, 2, 2) | (uint32_t)nb, lp_v(0, 1, 2, 3));
    lv = one(&p);
    b = build(&lv);
    CHECK(b.r == TERRAIN_OK && b.n.lp_verts == (uint32_t)n, "LP near: build");
    d = (near - nb * 8 - 0x10) * 8 + rnd(0x40 * 8) - 0x20 * 8 - (z[0] + z[1] + z[2] + z[3]) / 4; /* the camera's distance */
    memset(&c, 0, sizeof c);
    c.r[0][0] = 4096, c.r[1][1] = 4096 * 320 / 512, c.r[2][2] = 4096;
    c.pos[0] = (float)((1000 - d) * 4), c.pos[1] = 2200 * 4, c.pos[2] = 3120 * 4;
    c.ofx = c.cx = c.hw = 256, c.ofy = c.cy = c.hh = 120, c.h = 341;
    c.lod = 0xC000, c.lod1 = 0x8000, c.cull = 0x40000;
    terrain_view_set(&v, &c);
    v.borrow = 0;
    for (mean = k = 0; k < 4; k++) {
      mean += z[k] + d;
      if (z[k] + d > most) most = z[k] + d;
    }
    if ((mean >> 5) + nb * 8 - near == -0x20 && mean % 32 > 20)
      goto next; /* on the edge itself, where the stage has the mean finer */
    if ((mean >> 5) + nb * 8 - near == -0x1F && mean % 32 < 12)
      goto next;
    want = (mean >> 5) + nb * 8 - near > -0x20 && most >= (near - nb * 8) * 8;
    in += want, out += !want, mean_only += !want && (mean >> 5) + nb * 8 - near > -0x20;
    for (k = 0; k < n; k++) {
      b.m.lp[k].mark = mark ? 255 : 0;
      terrain_vs_lp(&v, &b.m.lp[k], &o);
      CHECK(o.keep == (float)want, "LP near: corner %d of %d: keep %g, the game's %d (mean %d, most %d, limit %d)", k, n,
            o.keep, want, mean >> 5, most, near - nb * 8);
    }
  next:
    drop(&b);
  }
  CHECK(in > 300 && mean_only > 300 && out > mean_only + 100, "LP near: %d in, %d out, %d for their corners", in, out,
        mean_only);
}

/* An animated sector: new vertices and colours in the same places */
static void check_refill(void) {
  Parts p = parts();
  TerrainLevel lv;
  Built b, c;
  TerrainHpVertex hp[7];
  TerrainLpVertex lp[4];
  add_hp(&p, hp_v(0, 1, 2, 3), hp_v(0, 1, 2, 3), 1, 0);
  add_hp(&p, hp_v(0, 1, 2, 3), hp_v(0, 1, 2, 3), 0x81, 0);
  add_hp(&p, hp_v(0, 1, 3, 3), hp_v(0, 1, 2, 2), 1, HPF_2S);
  add_lp(&p, lp_v(0, 1, 3, 2), lp_v(0, 1, 2, 3));
  lv = one(&p);
  b = build(&lv);
  p.hv[2] = p.lv[2] = vert(450, 90, 30);
  p.hn[1] = 0x123456, p.lc[3] = 0x654321;
  lv = one(&p);
  c = build(&lv);
  CHECK(terrain_mesh_refill(&lv, &b.m, 0, hp, lp) == TERRAIN_OK, "refill");
  CHECK(memcmp(hp, c.m.hp, sizeof hp) == 0 && memcmp(lp, c.m.lp, sizeof lp) == 0, "refill: not a fresh build's");
  CHECK(memcmp(b.m.idx, c.m.idx, b.n.indices * 2) == 0, "refill: other indices");
  CHECK(memcmp(b.m.hp, c.m.hp, sizeof hp) != 0, "refill: nothing changed");
  CHECK(terrain_mesh_refill(&lv, &b.m, 1, hp, lp) == TERRAIN_BAD_TABLE, "refill: sector 1 of 1");
  p.hp[2][0] = hp_v(0, 1, 2, 3); /* a triangle become a quad */
  lv = one(&p);
  CHECK(terrain_mesh_refill(&lv, &b.m, 0, hp, lp) == TERRAIN_CHANGED, "refill: another shape");
  drop(&b);
  drop(&c);
}

/* The fill rule's marks (#354) are ready some 48 draws after the mesh: the
 * renderer brings its LP vertices up to them then, once */
static void check_marks(void) {
  static TerrainFill fill, other;
  Parts p = parts();
  TerrainLevel lv;
  TerrainLevelMesh l;
  TerrainPacket k;
  Built b;
  uint8_t face[10] = {0, 0, 0, 0, 1, 1, 1, 2, 2, 2};
  int i, v;
  add_lp(&p, lp_v(0, 1, 3, 2), lp_v(0, 1, 2, 3));
  add_lp(&p, lp_v(0, 1, 3, 3), lp_v(0, 1, 2, 2));
  add_lp(&p, lp_v(1, 2, 3, 3), lp_v(0, 1, 2, 2));
  lv = one(&p);
  b = build(&lv);
  CHECK(b.r == TERRAIN_OK && b.n.lp_verts == 10, "marks: %u LP vertices", (unsigned)b.n.lp_verts);
  if (b.r != TERRAIN_OK || b.n.lp_verts != 10)
    return;
  memset(&l, 0, sizeof l), memset(&k, 0, sizeof k);
  l.n = b.n, l.m = b.m, l.lp_face = face, k.mesh = &l;
  CHECK(terrain_marks(&k) == 0, "marks: something to do before there are any");
  fill.n = 1, fill.first[1] = 3, fill.any[0] = 1, fill.keep[0] = 1 << 1; /* the second face */
  k.fill = &fill;
  CHECK(terrain_marks(&k) == 1, "marks: finished after the mesh, not taken");
  for (v = 0; v < 10; v++)
    CHECK(b.m.lp[v].mark == (face[v] == 1 ? 255 : 0), "marks: vertex %d has %d", v, b.m.lp[v].mark);
  CHECK(terrain_marks(&k) == 0, "marks: taken twice");
  k.fill = NULL; /* a draw at 1x */
  CHECK(terrain_marks(&k) == 0 && b.m.lp[4].mark == 255, "marks: lost at 1x");
  other.n = 1, other.first[1] = 3; /* no marked face */
  k.fill = &other;
  CHECK(terrain_marks(&k) == 1, "marks: other ones not taken");
  for (i = v = 0; v < 10; v++)
    i += b.m.lp[v].mark;
  CHECK(i == 0, "marks: old ones left");
  drop(&b);
}

/* ---- terrain_gpu=1: sectors that move (#358) ---- */

enum { MANY = 5, FACES = 120, AHEAD = 3 };
static uint32_t s_at[MANY]; /* where each sector begins in s_buf */
static uint8_t s_hq[10 * 0xA8], s_tex[10 * 16];

/* A level of MANY sectors of FACES quads each, so that a picture with all of
 * them moving fills more than a quarter of a pool; then its textures */
static TerrainLevel put_many(const Parts *p);
static TerrainLevel many(void) {
  Parts p = parts();
  int k;
  for (k = 0; k < FACES; k++)
    add_hp(&p, hp_v(0, 1, 2, 3), hp_v(0, 1, 2, 3), 1, 0);
  add_lp(&p, lp_v(0, 1, 3, 2), lp_v(0, 1, 2, 3));
  return put_many(&p);
}
static TerrainLevel put_many(const Parts *p) {
  TerrainLevel lv;
  int k;
  s_len = MANY * 4;
  for (k = 0; k < MANY; k++) {
    set32((uint32_t)k * 4, BASE + s_len);
    s_at[k] = s_len;
    put_sector(p);
  }
  lv.mem = s_buf, lv.addr = BASE, lv.size = s_len + sizeof s_hq + sizeof s_tex;
  lv.sectors = BASE, lv.count = MANY, lv.tiles = 10, lv.hq = BASE + s_len;
  memcpy(s_buf + s_len, s_hq, sizeof s_hq);
  memcpy(s_buf + s_len + sizeof s_hq, s_tex, sizeof s_tex);
  return lv;
}
/* Sector k's HP (LP) vertex 0, as the game's animations write it */
static void move(int k, int lp, uint32_t v) {
  const uint32_t at = s_at[k], lw = 4 + 4 + 2;
  set32(at + 28 + (lp ? 0 : lw * 4), v);
}
static TerrainPacket *frame(const TerrainLevel *lv, int tick, int *claim) {
  return terrain_frame(lv, BASE + lv->size - (uint32_t)sizeof s_tex, 7, tick, claim);
}
static void take(const TerrainPacket *p) { terrain_mesh_taken(p->mesh, p->serial, TERRAIN_READY); }

/* What every picture on its way still reads: where, and what must be there */
static struct {
  const TerrainPacket *p;
  const TerrainHpVertex *at[MANY];
  TerrainHpVertex want[MANY];
  const TerrainHpVertex *cut[TERRAIN_CUTS]; /* its near faces' pieces: the last vertex of each */
  TerrainHpVertex cut_want[TERRAIN_CUTS];
  uint32_t swap;
} s_way[16];
static int s_nway;
static int s_busy;
static void other_memory(int k) {
  TerrainPool *const o = &g_terrain_pool[k];
  s_busy++;
  o->hp = malloc(TERRAIN_POOL_HP * sizeof *o->hp + TERRAIN_POOL_LP * sizeof *o->lp); /* (the old one is still read) */
  o->lp = (TerrainLpVertex *)(void *)(o->hp + TERRAIN_POOL_HP);
}

/* The vertices of a near face's pieces (cut_count) */
static int cut_n(const TerrainPacket *p, const TerrainCut *c) {
  const int tri = p->mesh->face[c->face].flags & TERRAIN_FACE_TRI;
  return !(c->flags & TERRAIN_CUT_4) ? (tri ? 12 : 16) : !(c->flags & TERRAIN_CUT_OWN) ? (tri ? 48 : 64) : tri ? 57 : 76;
}

/* The renderer places p at `swap`, and reads it until AHEAD swaps later */
static void place(TerrainPacket *p, uint32_t swap) {
  static const TerrainPoolOps ops = {NULL, other_memory};
  int i, k;
  terrain_place(p, swap, &ops);
  for (i = k = 0; i < s_nway; i++)
    if (swap - s_way[i].swap < AHEAD)
      s_way[k++] = s_way[i];
  s_nway = k;
  for (i = 0; i < s_nway; i++)
    for (k = 0; k < MANY; k++)
      CHECK(!s_way[i].at[k] || !memcmp(s_way[i].at[k], &s_way[i].want[k], sizeof *s_way[i].want),
            "moving: a picture on its way lost sector %d's vertices", k);
  for (i = 0; i < s_nway; i++)
    for (k = 0; k < TERRAIN_CUTS && s_way[i].cut[k]; k++)
      CHECK(!memcmp(s_way[i].cut[k], &s_way[i].cut_want[k], sizeof *s_way[i].cut_want),
            "near: a picture on its way lost face %d's pieces", k);
  if (s_nway == 16)
    return;
  memset(&s_way[s_nway], 0, sizeof *s_way);
  s_way[s_nway].swap = swap;
  for (i = 0; (uint32_t)i < p->nmoved; i++)
    if (!p->moved[i].lp) {
      s_way[s_nway].at[p->moved[i].s] = terrain_hp(p, 1) + p->moved[i].first;
      s_way[s_nway].want[p->moved[i].s] = terrain_hp(p, 1)[p->moved[i].first];
    }
  for (i = 0; (uint32_t)i < p->ncut; i++) {
    s_way[s_nway].cut[i] = terrain_hp(p, 1) + p->cut[i].first + cut_n(p, &p->cut[i]) - 1;
    s_way[s_nway].cut_want[i] = *s_way[s_nway].cut[i];
  }
  s_nway++;
}

/* corner 0's x in the picture's sector k, in the sectors' units: from the
 * mesh, or where it moved */
static float seen_x(const TerrainPacket *p, int k) {
  const int at = p->at[0][k];
  return 0.25f * (at ? terrain_hp(p, 1)[p->moved[at - 1].first] : p->mesh->m.hp[p->mesh->m.sec[k].hp.first]).pos[0];
}

static void check_moving(void) {
  static TerrainTiles t;
  TerrainLevel lv = many();
  TerrainPacket *p, *q, *late[12];
  TerrainStats before;
  float want[12];
  uint32_t reach, id, swap = 10;
  int claim, k, n, r, tick = 100;
  g_terrain_exact = 1;
  CHECK(terrain_pools() == 1, "moving: pools");

  p = frame(&lv, tick, &claim);
  CHECK(p && !claim, "moving: the first draw takes sectors before the buffers are there");
  if (!p)
    return;
  id = terrain_frame_end(p);
  CHECK(terrain_packet(id) == p && !(id & TERRAIN_ID_PRES), "moving: the packet by its number");
  take(p);

  /* nothing moves: the mesh's own */
  p = frame(&lv, ++tick, &claim);
  CHECK(p && claim, "moving: no claim once the buffers are there");
  r = terrain_claim(p, &lv, BASE + s_at[0], 0, 0, 5000, &reach);
  CHECK(r == TERRAIN_CLAIMED && p->nmoved == 0 && reach >= 500 && reach < 4000, "moving: a still sector (reach %u)",
        (unsigned)reach);
  terrain_frame_end(p);
  place(p, ++swap);

  /* sector 1 moves: another version, the others stay the mesh's; the second
   * draw of the same moment sends nothing more */
  move(1, 0, vert(500, 300, 200));
  terrain_sector_moved(1, 0x0001FFFFu);
  for (k = 0; k < 2; k++) {
    const uint32_t sent = g_terrain_stats.sent, new = k == 0;
    p = frame(&lv, ++tick, &claim);
    for (n = 0; n < 2; n++)
      CHECK(terrain_claim(p, &lv, BASE + s_at[n], (uint32_t)n, 0, 5000, &reach) == TERRAIN_CLAIMED, "moving: claim");
    CHECK(terrain_claim(p, &lv, BASE + s_at[1], 1, 1, 5000, &reach) == TERRAIN_CLAIMED && !p->at[1][1],
          "moving: its LP hasn't moved");
    CHECK(p->nmoved == 1 && p->at[0][1] == 1 && !p->at[0][0], "moving: %u sectors moved", (unsigned)p->nmoved);
    terrain_frame_end(p);
    place(p, ++swap);
    CHECK(terrain_placed(p), "moving: placed");
    CHECK(seen_x(p, 1) == 1500 && seen_x(p, 0) == 1400, "moving: sector 1 is at %.0f, sector 0 at %.0f",
          (double)seen_x(p, 1), (double)seen_x(p, 0));
    CHECK(g_terrain_stats.sent - sent == new, "moving: %u sectors sent", (unsigned)(g_terrain_stats.sent - sent));
  }
  move(1, 0, vert(520, 300, 200));
  p = frame(&lv, ++tick, &claim);
  terrain_claim(p, &lv, BASE + s_at[1], 1, 0, 5000, &reach);
  terrain_frame_end(p);
  place(p, ++swap);
  CHECK(seen_x(p, 1) == 1520, "moving: a stale sector, at %.0f", (double)seen_x(p, 1));
  /* back where the mesh has it: the mesh's again */
  move(1, 0, corner(0));
  p = frame(&lv, ++tick, &claim);
  CHECK(terrain_claim(p, &lv, BASE + s_at[1], 1, 0, 5000, &reach) == TERRAIN_CLAIMED && p->nmoved == 0,
        "moving: not the mesh's when it is back");
  terrain_frame_end(p);
  place(p, ++swap);

  /* a vertex that comes nearer than the stored sphere's edge: 1023 is as far
   * as one goes */
  move(2, 1, vert(2047, 1000, 1000));
  terrain_sector_moved(2, 0xFFFF0001u);
  p = frame(&lv, ++tick, &claim);
  n = (int)p->mesh->reach[2] + 0x20;
  terrain_claim(p, &lv, BASE + s_at[2], 2, 1, n, &reach);
  CHECK((int)reach > n, "moving: near: a vertex at the camera is out of reach (%u)", (unsigned)reach);
  terrain_frame_end(p);
  place(p, ++swap);
  move(2, 1, corner(0));

  /* five pictures a swap with everything moving: four pools aren't enough, and
   * nothing a picture on its way reads is written over */
  for (k = 0; k < 80; k++) {
    p = frame(&lv, k % 2 ? tick : ++tick, &claim);
    for (n = 0; n < MANY; n++) {
      move(n, 0, vert(100 + k * 4 + n, 300, 200));
      terrain_sector_moved((uint32_t)n, 0x0001FFFFu);
      r = terrain_claim(p, &lv, BASE + s_at[n], (uint32_t)n, 0, 5000, &reach);
      CHECK(r == TERRAIN_CLAIMED, "moving: all: claim %d of sector %d", r, n);
    }
    terrain_frame_end(p);
    place(p, swap + (uint32_t)k / 5);
    for (n = 0; n < MANY; n++)
      CHECK(seen_x(p, n) == (float)(1100 + k * 4 + n), "moving: all: sector %d is at %.0f", n, (double)seen_x(p, n));
  }
  CHECK(s_busy > 0, "moving: no pool came round too early: the test tests nothing");
  swap += 30;
  s_nway = 0;

  /* a renderer far behind: what it hasn't placed isn't written over, and what
   * finds no room is the CPU's */
  for (k = r = 0; k < 12; k++) {
    late[k] = frame(&lv, ++tick, &claim);
    for (n = 0; n < MANY; n++) {
      move(n, 0, vert(700 + k * 8, 300, 200));
      r += terrain_claim(late[k], &lv, BASE + s_at[n], (uint32_t)n, 0, 5000, &reach) == TERRAIN_CPU;
    }
    want[k] = (float)(1700 + k * 8);
    terrain_frame_end(late[k]);
  }
  CHECK(r > 0 && r < 12 * MANY, "moving: late: %d of %d had no room", r, 12 * MANY);
  for (k = 0; k < 12; k++) {
    terrain_place(late[k], ++swap, NULL);
    for (n = 0; n < MANY; n++)
      CHECK(!late[k]->at[0][n] || seen_x(late[k], n) == want[k], "moving: late: picture %d has sector %d at %.0f", k, n,
            (double)seen_x(late[k], n));
  }
  for (k = 0; k < 16; k++) {
    p = frame(&lv, ++tick, &claim);
    for (n = 0; n < MANY; n++) {
      move(n, 0, vert(700 + k * 8, 300, 210));
      CHECK(terrain_claim(p, &lv, BASE + s_at[n], (uint32_t)n, 0, 5000, &reach) == TERRAIN_CLAIMED, "moving: late: room again");
    }
    terrain_frame_end(p);
    terrain_place(p, ++swap, NULL);
  }
  CHECK(terrain_placed(p) && !terrain_placed(late[0]), "moving: a picture whose pool has gone can be drawn again");

  /* the presenter's: the same vertices, nothing sent, and none of the game's
   * state touched */
  pres_terrain_prepare(&lv, BASE + lv.size - (uint32_t)sizeof s_tex, 7, tick, 1);
  before = g_terrain_stats;
  q = pres_terrain_frame(&claim);
  CHECK(q && claim, "in-between: no packet");
  if (q) {
    CHECK(pres_terrain_claim(q, &lv, BASE + s_at[0], 0, 0, 5000, &reach) == TERRAIN_CLAIMED && q->nmoved == 1,
          "in-between: claim");
    id = pres_terrain_frame_end(q);
    CHECK((id & TERRAIN_ID_PRES) && terrain_packet(id) == q, "in-between: the packet by its number");
    terrain_place(q, ++swap, NULL);
    CHECK(seen_x(q, 0) == seen_x(p, 0) && q->moved[0].first == p->moved[0].first, "in-between: another place");
    CHECK(g_pres_terrain_stats.sent == 0 && g_pres_terrain_stats.moved == 1, "in-between: sent again");
    CHECK(!memcmp(&before, &g_terrain_stats, sizeof before), "in-between: the game's counts moved");
  }
  pres_terrain_prepare(&lv, BASE + lv.size - (uint32_t)sizeof s_tex, 8, tick, 1);
  CHECK(!pres_terrain_frame(&claim), "in-between: another level's mesh");
  pres_terrain_prepare(&lv, BASE + lv.size - (uint32_t)sizeof s_tex, 7, tick - 1, 1);
  CHECK(!pres_terrain_frame(&claim), "in-between: an earlier moment");

  /* the textures: those a face shows, sent once, and again when the record or
   * its VRAM changes */
  terrain_tiles_new(&t, p->mesh);
  CHECK(terrain_tiles_packet(&t, p) == 1 && t.dirty[1], "textures: %u to send at first", terrain_tiles_packet(&t, p));
  memset(t.dirty, 0, sizeof t.dirty);
  CHECK(terrain_tiles_packet(&t, p) == 0, "textures: sent again");
  p->tex[1][0] ^= 0x100; /* it scrolls */
  p->tex[2][0] ^= 0x100; /* (no face shows this one) */
  CHECK(terrain_tiles_packet(&t, p) == 1, "textures: a record that changed isn't sent");
  memset(t.dirty, 0, sizeof t.dirty);
  terrain_tiles_vram(&t, 0, 0, 1024, 512);
  CHECK(terrain_tiles_packet(&t, p) == 1, "textures: VRAM that changed isn't read");

  /* another shape: the CPU's, for good */
  set32(s_at[3] + 28 + (4 + 4 + 2 + 4 + 4 + 4) * 4, hp_v(0, 1, 3, 3));
  terrain_sector_moved(3, 0x0001FFFFu);
  p = frame(&lv, ++tick, &claim);
  CHECK(terrain_claim(p, &lv, BASE + s_at[3], 3, 0, 5000, &reach) == TERRAIN_CPU, "moving: another shape is the GPU's");
  terrain_frame_end(p);
  /* ... and one nobody said anything of is found at once after a jump */
  move(4, 1, vert(300, 300, 200));
  set32(s_at[4] + 28 + 8 * 4, lp_v(0, 1, 3, 3));
  p = frame(&lv, tick += 50, &claim);
  CHECK(p && p->mesh->cpu[4], "moving: a state loaded, and sector 4 not looked at");
  terrain_frame_end(p);
  /* back in time: the level is built again */
  k = (int)p->serial;
  p = frame(&lv, 5, &claim);
  CHECK(p && !claim && (int)p->serial == k + 1, "moving: an earlier state keeps the old mesh");
  terrain_frame_end(p);
  take(p);
}

/* ---- terrain_gpu=1: near faces (#359) ---- */

/* A texture's records up close: each with a page of its own, the 2x2's four
 * turned every way; tile 5 has a 4x4 of its own pictures */
static void hq_set(int tile, int scroll) {
  int k;
  for (k = 0; k < 21; k++) {
    const uint32_t rec[2] = {0x40000000u | (uint32_t)(k / 4 % 4 * 32 + scroll) << 8 | (uint32_t)k % 4 * 32,
                             (uint32_t)(k > 0 && (k < 5 || tile == 5) ? 64 + (tile + k) % 8 * 8 : (tile + k) % 8 * 8) << 25 |
                                 (uint32_t)(tile + 16) << 16 | 31};
    memcpy(s_hq + tile * 0xA8 + k * 8, rec, 8);
  }
}

/* The square five times over: two quads, a triangle, a quad the other way
 * round and one with two sides; n: the first n of them */
enum { NEAR_FACES = 5 };
static TerrainLevel near_level(int n) {
  Parts p = parts();
  int k;
  for (k = 0; k < 10; k++)
    hq_set(k, 0);
  add_hp(&p, hp_v(0, 1, 2, 3), hp_v(0, 1, 2, 3), 1, 0);
  add_hp(&p, hp_v(0, 1, 2, 3), hp_v(0, 1, 2, 3), 5, 0);
  add_hp(&p, hp_v(0, 1, 2, 2), hp_v(0, 1, 2, 2), 2, 0);
  add_hp(&p, hp_v(0, 3, 2, 1), hp_v(0, 3, 2, 1), 3, HPF_REV);
  add_hp(&p, hp_v(0, 1, 2, 3), hp_v(0, 1, 2, 3), 4, HPF_2S);
  p.nhp = n;
  add_lp(&p, lp_v(0, 1, 3, 2), lp_v(0, 1, 2, 3));
  return put_many(&p);
}

/* A frame of the level's first n sectors as `cam` sees them, all of them near
 * enough to look at; how many of them are the GPU's */
static TerrainPacket *near_frame(const TerrainLevel *lv, int level, int tick, const TerrainCamera *cam, int n, int *got) {
  const uint32_t tex = BASE + lv->size - (uint32_t)sizeof s_tex;
  int claim, k;
  uint32_t reach;
  TerrainPacket *p = terrain_frame(lv, tex, level, tick, &claim);
  if (p && !claim) {
    terrain_frame_end(p);
    take(p);
    p = terrain_frame(lv, tex, level, tick, &claim);
  }
  CHECK(p && claim, "near: no packet");
  if (!p || !claim)
    exit(1);
  p->cam = *cam;
  for (k = *got = 0; k < n; k++)
    if (terrain_claim(p, lv, BASE + s_at[k], (uint32_t)k, 0, 0, &reach) == TERRAIN_CLAIMED)
      p->hp[p->nhp++] = (uint8_t)k, ++*got;
  terrain_frame_end(p);
  return p;
}

/* Twice a triangle's area as the camera at -x sees it, positive when its front
 * is there */
static float yz_area(const TerrainHpVertex *a, const TerrainHpVertex *b, const TerrainHpVertex *c) {
  return (b->pos[1] - a->pos[1]) * (c->pos[2] - a->pos[2]) - (c->pos[1] - a->pos[1]) * (b->pos[2] - a->pos[2]);
}
static int same_place(const TerrainHpVertex *a, const TerrainHpVertex *b) { return !memcmp(a->pos, b->pos, sizeof a->pos); }

/* Every near face of p: its pieces cover it, none twice and none the wrong way
 * round, and each edge is closed against a neighbour that isn't cut, or in
 * halves. soft: how many must be drawn with the 32x32 texture */
/* Whose edges the eye sees the front of, somewhere along them: bit e that from
 * corner e to the next. The cut quad is bilinear, so at a corner its plane is
 * that of the corner and the two beside it. */
static unsigned front_edges(const TerrainPacket *p, const TerrainHpVertex *v, int nc, int flags) {
  int at[4], k, a;
  unsigned out = 0;
  double e[4][3];
  if (flags & TERRAIN_FACE_2S)
    return (1u << nc) - 1;
  for (k = 0; k < nc; k++) {
    for (a = 0; a < 3; a++)
      e[k][a] = (double)v[k].pos[a] - p->cam.pos[a];
    e[k][2] += e[k][1] > 0;
  }
  for (k = 0; k < nc; k++) {
    const double *const x = e[k], *const y = e[(k + 1) % nc], *const z = e[(k + nc - 1) % nc];
    const double d = x[0] * (y[1] * z[2] - y[2] * z[1]) + x[1] * (y[2] * z[0] - y[0] * z[2]) + x[2] * (y[0] * z[1] - y[1] * z[0]);
    at[k] = flags & TERRAIN_FACE_REV ? d < 0 : d > 0;
  }
  for (k = 0; k < nc; k++)
    out |= (unsigned)(at[k] | at[(k + 1) % nc]) << k;
  return out;
}
static unsigned s_edges_seen; /* bit n: a face with n edges shown */

static void near_covers(const TerrainPacket *p, int soft, const char *what) {
  const uint32_t cap = TERRAIN_INDICES(p->mesh); /* (the renderers' room, no more) */
  uint16_t *const idx = malloc(cap * sizeof *idx);
  TerrainRange cls[2][TERRAIN_DRAWS];
  uint32_t top[2][TERRAIN_DRAWS], i, j;
  const TerrainHpVertex *const hp = terrain_hp(p, 1);
  int nsoft = 0;
  CHECK(terrain_placed(p), "%s: not placed", what);
  i = (uint32_t)terrain_indices(p, idx, cap, cls, top);
  CHECK(i == 1, "%s: no room for the indices", what);
  if (i != 1) {
    free(idx);
    return;
  }
  for (i = 0; i < p->ncut; i++) {
    const TerrainCut *const c = &p->cut[i];
    const int flags = p->mesh->face[c->face].flags, tri = (flags & TERRAIN_FACE_TRI) != 0, nc = tri ? 3 : 4;
    const int s = (c->flags & TERRAIN_CUT_SOFT) != 0, k = s ? TERRAIN_HP_TEX : TERRAIN_HP_NEAR, last = cut_n(p, c) - 1;
    const TerrainHpVertex *const v = (c->moved ? terrain_hp(p, 1) + p->moved[c->moved - 1].first : p->mesh->m.hp) + c->at;
    float area = 0, all = 0, want = 0;
    unsigned closed = 0;
    int e, m;
    nsoft += s;
    for (m = 1; m + 1 < nc; m++)
      want += fabsf(yz_area(&v[0], &v[m], &v[m + 1]));
    for (j = cls[1][k].first; j < cls[1][k].first + cls[1][k].count; j += 3) {
      const TerrainHpVertex *const a = &hp[idx[j]], *const b = &hp[idx[j + 1]], *const d = &hp[idx[j + 2]];
      const float t = yz_area(a, b, d);
      CHECK(idx[j] <= top[1][k] && idx[j + 1] <= top[1][k] && idx[j + 2] <= top[1][k], "%s: past the top", what);
      if (idx[j] < c->first || idx[j] > c->first + last)
        continue;
      area += t, all += fabsf(t);
      for (e = 0; e < nc && t == 0; e++) {
        const TerrainHpVertex *const A = &v[e], *const B = &v[(e + 1) % nc];
        TerrainHpVertex M = *A;
        for (m = 0; m < 3; m++)
          M.pos[m] = (A->pos[m] + B->pos[m]) / 2;
        for (m = 0; m < 3; m++) { /* A, the middle, B, and the other way round */
          const TerrainHpVertex *const t3[3] = {&hp[idx[j + (uint32_t)m]], &hp[idx[j + (uint32_t)(m + 1) % 3]],
                                                &hp[idx[j + (uint32_t)(m + 2) % 3]]};
          closed |= (unsigned)(same_place(t3[0], A) && same_place(t3[1], &M) && same_place(t3[2], B)) << e;
          closed |= (unsigned)(same_place(t3[0], B) && same_place(t3[1], &M) && same_place(t3[2], A)) << (e + 4);
        }
      }
      if (s)
        CHECK(a->tile == p->mesh->face[c->face].tile && a->uv[0] <= 31 && a->uv[1] <= 31, "%s: soft: texture place", what);
      else
        CHECK(a->tile == 0 && a->uv[0] < TERRAIN_NEAR_W && a->uv[1] < TERRAIN_NEAR_H, "%s: texture place", what);
    }
    CHECK(flags & TERRAIN_FACE_2S ? area == 0 && all == 2 * want : area == want && all == want,
          "%s: face %u's pieces cover %g of %g", what, (unsigned)i, (double)area, (double)want);
    {
      const unsigned front = front_edges(p, v, nc, flags) * 17;
      CHECK((closed & front) == front, "%s: face %u: an open edge (%x of %x)", what, (unsigned)i, closed, front);
      CHECK(!(closed & ~front), "%s: face %u: a line where it faces away (%x of %x)", what, (unsigned)i, closed, front);
      for (e = m = 0; e < nc; e++)
        m += closed >> e & 1;
      s_edges_seen |= 1u << m;
    }
  }
  CHECK(nsoft == soft, "%s: %d faces with the 32x32 texture, not %d", what, nsoft, soft);
  free(idx);
}

/* A packet with every face of the level in it, high and low */
static TerrainPacket *whole_frame(const TerrainLevel *lv, int level, int tick, const TerrainCamera *cam) {
  const uint32_t tex = BASE + lv->size - (uint32_t)sizeof s_tex;
  uint32_t reach;
  int claim, k, lod;
  TerrainPacket *p = terrain_frame(lv, tex, level, tick, &claim);
  if (p && !claim) {
    terrain_frame_end(p);
    take(p);
    p = terrain_frame(lv, tex, level, tick, &claim);
  }
  CHECK(p && claim, "room: no packet");
  if (!p || !claim)
    exit(1);
  p->cam = *cam;
  for (lod = 0; lod < 2; lod++)
    for (k = 0; k < MANY; k++)
      if (terrain_claim(p, lv, BASE + s_at[k], (uint32_t)k, lod, lod ? 9000 : 0, &reach) == TERRAIN_CLAIMED) {
        if (lod)
          p->lp_only[p->nlp] = 0, p->lp[p->nlp++] = (uint8_t)k;
        else
          p->hp[p->nhp++] = (uint8_t)k;
      }
  CHECK(p->nhp == MANY && p->nlp == MANY, "room: %u and %u sectors", (unsigned)p->nhp, (unsigned)p->nlp);
  terrain_frame_end(p);
  return p;
}

/* The renderers' room is enough for a picture of the whole level: no index
 * list is ever refused, or all terrain would be missing from it */
static void check_room(void) {
  TerrainLevel lv = near_level(NEAR_FACES);
  TerrainCamera cam = camera(0, 0x300);
  TerrainRange cls[2][TERRAIN_DRAWS];
  uint32_t top[2][TERRAIN_DRAWS], swap = 9000, n;
  int tick = 300000, k, moved, ok;
  uint16_t *idx;
  TerrainPacket *p;
  s_nway = 0;

  /* with near faces that got a texture and near faces that didn't */
  memset(g_terrain_places, 0, sizeof g_terrain_places);
  g_terrain_test_places = 1;
  p = whole_frame(&lv, 30, ++tick, &cam);
  place(p, ++swap);
  CHECK(p->ncut == MANY * NEAR_FACES, "room: %u near faces", (unsigned)p->ncut);
  near_covers(p, MANY * (NEAR_FACES - 1), "room: the whole level and a full atlas");
  /* ... and with a few faces of the last sector moved */
  move(MANY - 1, 0, vert(420, 320, 210));
  move(MANY - 1, 1, vert(420, 320, 210));
  terrain_sector_moved(MANY - 1, 0x0001FFFFu);
  p = whole_frame(&lv, 30, ++tick, &cam);
  place(p, ++swap);
  near_covers(p, MANY * (NEAR_FACES - 1), "room: the whole level, a full atlas and a sector that moved");
  g_terrain_test_places = 0;

  /* without near faces the mesh's own number of indices is enough, whatever
   * part of the last sector moved */
  {
    Parts q = parts();
    for (k = 0; k < FACES; k++)
      add_hp(&q, hp_v(1, 2, 3, 3), hp_v(0, 1, 2, 3), 1, 0);
    add_hp(&q, hp_v(0, 1, 2, 3), hp_v(0, 1, 2, 3), 1, 0);
    add_lp(&q, lp_v(0, 1, 3, 2), lp_v(0, 1, 2, 3));
    lv = put_many(&q);
  }
  cam = camera(0, 0x900);
  for (moved = 0; moved < 2; moved++) {
    if (moved) {
      move(MANY - 1, 0, vert(420, 320, 210));
      terrain_sector_moved(MANY - 1, 0x0001FFFFu);
    }
    p = whole_frame(&lv, 31, ++tick, &cam);
    place(p, ++swap);
    CHECK(p->ncut == 0 && p->nmoved == (uint32_t)moved, "room: far: %u near faces, %u sectors moved", (unsigned)p->ncut,
          (unsigned)p->nmoved);
    idx = malloc(p->mesh->n.indices * sizeof *idx);
    ok = terrain_indices(p, idx, p->mesh->n.indices, cls, top);
    CHECK(ok == 1, "room: far: the whole level (%s) has no room", moved ? "a face moved" : "nothing moved");
    for (n = 0, k = 0; ok && k < 2 * TERRAIN_DRAWS; k++)
      n += cls[k / TERRAIN_DRAWS][k % TERRAIN_DRAWS].count;
    CHECK(!ok || n == p->mesh->n.indices, "room: far: %u indices of %u", (unsigned)n, (unsigned)p->mesh->n.indices);
    free(idx);
  }
}

static void check_near(void) {
  TerrainLevel lv = near_level(NEAR_FACES);
  TerrainCamera cam = camera(0, 0x300);
  TerrainPacket *p, *q;
  TerrainStats before;
  uint32_t swap = 5000, i, first, serial;
  int tick = 200000, got, k, claim;
  s_nway = 0;

  /* which faces, and how */
  p = near_frame(&lv, 20, ++tick, &cam, 1, &got);
  CHECK(got == 1 && p->ncut == NEAR_FACES && p->cut_verts == 4 * 16 + 12, "near: %u faces cut, %u vertices",
        (unsigned)p->ncut, (unsigned)p->cut_verts);
  for (i = 0; i < p->ncut; i++)
    CHECK(p->cut[i].flags == 0, "near: face %u isn't 2x2", (unsigned)i);
  place(p, ++swap);
  near_covers(p, 0, "near: 2x2");
  cam = camera(0, 0x13F);
  p = near_frame(&lv, 20, ++tick, &cam, 1, &got);
  CHECK(got == 1 && p->ncut == NEAR_FACES && p->cut_verts == 3 * 64 + 76 + 48, "near: 4x4: %u faces cut, %u vertices",
        (unsigned)p->ncut, (unsigned)p->cut_verts);
  for (i = 0; i < p->ncut; i++)
    CHECK(p->cut[i].flags == (i == 1 ? TERRAIN_CUT_4 | TERRAIN_CUT_OWN : TERRAIN_CUT_4), "near: 4x4: face %u's kind is %d",
          (unsigned)i, p->cut[i].flags);
  place(p, ++swap);
  near_covers(p, 0, "near: 4x4");
  cam = camera(1, 0x300);
  p = near_frame(&lv, 20, ++tick, &cam, 1, &got);
  CHECK(got == 1 && p->ncut == 1 && p->mesh->face[p->cut[0].face].flags & TERRAIN_FACE_2S, "near: %u backs cut",
        (unsigned)p->ncut);
  place(p, ++swap);
  cam = camera(0, 0x900);
  p = near_frame(&lv, 20, ++tick, &cam, 1, &got);
  CHECK(got == 1 && p->ncut == 0, "near: %u faces cut that aren't near", (unsigned)p->ncut);
  place(p, ++swap);
  for (k = 0; k < 4; k++) { /* past each side of the picture, and then just inside */
    static const int far[4][2] = {{-1100, 0}, {1100, 0}, {0, 1000}, {0, -1000}};
    cam = camera(0, 0x300);
    cam.pos[1] += (float)far[k][0], cam.pos[2] += (float)far[k][1];
    p = near_frame(&lv, 20, ++tick, &cam, 1, &got);
    CHECK(got == 1 && p->ncut == 0, "near: %u faces cut outside the picture (side %d)", (unsigned)p->ncut, k);
    place(p, ++swap);
    cam.pos[1] -= (float)far[k][0] / 4, cam.pos[2] -= (float)far[k][1] / 4;
    p = near_frame(&lv, 20, ++tick, &cam, 1, &got);
    CHECK(got == 1 && p->ncut == NEAR_FACES, "near: %u faces cut at the picture's side %d", (unsigned)p->ncut, k);
    place(p, ++swap);
  }
  { /* a piece whose middle is behind the camera still shows */
    const TerrainView v = view(0, -0x300);
    TerrainHpVertex w = terrain_hp(p, 1)[p->cut[0].first];
    TerrainVsOut o;
    terrain_vs_hp(&v, &w, &o);
    CHECK(o.zsum < -0x800 && o.keep == 1, "near: a piece behind the camera is dropped (zsum %g)", (double)o.zsum);
  }

  /* the same face again: the same pieces, for the in-between frame too */
  cam = camera(0, 0x300);
  p = near_frame(&lv, 20, ++tick, &cam, 2, &got);
  place(p, ++swap);
  before = g_terrain_stats;
  cam = camera(0, 0x310);
  pres_terrain_prepare(&lv, BASE + lv.size - (uint32_t)sizeof s_tex, 20, tick, 1);
  q = pres_terrain_frame(&claim);
  CHECK(q && claim, "near: in-between: no packet");
  if (!q)
    return;
  q->cam = cam;
  CHECK(pres_terrain_claim(q, &lv, BASE + s_at[0], 0, 0, 0, &i) == TERRAIN_CLAIMED && q->ncut == NEAR_FACES,
        "near: in-between: %u faces cut", (unsigned)q->ncut);
  q->hp[q->nhp++] = 0;
  pres_terrain_frame_end(q);
  g_pres_terrain_stats.cut_new = 0;
  place(q, ++swap);
  near_covers(q, 0, "near: in-between");
  CHECK(g_pres_terrain_stats.cut_new == 0 && q->cut[0].first == p->cut[0].first, "near: in-between: %u faces made again",
        (unsigned)g_pres_terrain_stats.cut_new);
  CHECK(!memcmp(&before, &g_terrain_stats, sizeof before), "near: in-between: the game's counts moved");
  CHECK(terrain_placed(p), "near: in-between: the frame before it lost its places");

  /* a sector that moves: its pieces are where it is now, and made once */
  move(1, 0, vert(420, 320, 210));
  terrain_sector_moved(1, 0x0001FFFFu);
  for (k = 0; k < 2; k++) {
    first = g_terrain_stats.cut_new;
    p = near_frame(&lv, 20, ++tick, &cam, 2, &got);
    place(p, ++swap);
    CHECK(got == 2 && p->ncut == 2 * NEAR_FACES && p->cut[NEAR_FACES].moved, "near: moved: %u faces cut",
          (unsigned)p->ncut);
    CHECK(terrain_hp(p, 1)[p->cut[NEAR_FACES].first].pos[1] == (2000 + 320) * 4, "near: moved: a corner at %g",
          (double)terrain_hp(p, 1)[p->cut[NEAR_FACES].first].pos[1]);
    CHECK(g_terrain_stats.cut_new - first == (k ? 0 : NEAR_FACES), "near: moved: %u faces made",
          (unsigned)(g_terrain_stats.cut_new - first));
  }
  /* a quad bent so far that part of it faces away: no triangles along the
   * edges that do */
  s_edges_seen = 0;
  for (k = 0; k < 15 * 40; k++) {
    cam = camera(0, 0x300);
    cam.pos[1] += (float)(k / 40 % 5 - 2) * 0xC0, cam.pos[2] += (float)(k / 40 % 3 - 1) * 0xC0;
    move(1, 0, vert(k % 40 < 20 ? 400 + (k % 40 - 10) * 16 : 40 + (k % 40 - 20) * 48, 300, 200));
    terrain_sector_moved(1, 0x0001FFFFu);
    p = near_frame(&lv, 20, ++tick, &cam, 2, &got);
    place(p, ++swap);
    near_covers(p, 0, "near: bent");
  }
  CHECK((s_edges_seen & 0x18) == 0x18 && s_edges_seen & 6, "near: bent: the test tests nothing (%x)", s_edges_seen);
  /* pool after pool of them */
  before = g_terrain_stats;
  for (k = 0; k < 200; k++) {
    cam = camera(0, k % 2 ? 0x100 : 0x300);
    move(k % MANY, 0, vert(420, 320 + k % 50, 210));
    terrain_sector_moved((uint32_t)k % MANY, 0x0001FFFFu);
    p = near_frame(&lv, 20, ++tick, &cam, MANY, &got);
    CHECK(got == MANY && p->ncut == MANY * NEAR_FACES, "near: pools: %d sectors, %u faces", got, (unsigned)p->ncut);
    place(p, ++swap);
  }
  CHECK(g_terrain_stats.fills > before.fills + 5, "near: pools: the test tests nothing");
  CHECK(g_terrain_stats.soft == before.soft, "near: pools: a softer picture with places to spare");

  /* no room for the vertices: the sector is the CPU's, whole, and the packet
   * has nothing of it */
  before = g_terrain_stats;
  cam = camera(0, 0x300);
  for (k = 0; k < 3; k++) {
    g_terrain_test_verts = 40 + k * 80;
    p = near_frame(&lv, 20, ++tick, &cam, 3, &got);
    CHECK(got == k && p->ncut == (uint32_t)k * NEAR_FACES && p->cut_verts == (uint32_t)k * 76 && p->nmoved == (uint32_t)k,
          "near: a full pool: %d sectors the GPU's, %u faces, %u vertices, %u moved", got, (unsigned)p->ncut,
          (unsigned)p->cut_verts, (unsigned)p->nmoved);
    CHECK(!p->at[0][k], "near: a full pool: the CPU's sector is in the packet");
    place(p, ++swap);
    near_covers(p, 0, "near: a full pool");
  }
  CHECK(g_terrain_stats.cpu_cut - before.cpu_cut == 3 + 2 + 1, "near: a full pool: %u counted",
        (unsigned)(g_terrain_stats.cpu_cut - before.cpu_cut));
  g_terrain_test_verts = 0;

  /* no place for a texture: the pieces stay, with their part of the 32x32 one */
  before = g_terrain_stats;
  p = near_frame(&lv, 20, ++tick, &cam, 1, &got);
  place(p, ++swap);
  swap += 10;
  memset(g_terrain_places, 0, sizeof g_terrain_places);
  g_terrain_test_places = 2;
  q = near_frame(&lv, 20, ++tick, &cam, 1, &got);
  place(q, ++swap);
  near_covers(q, 3, "near: a full atlas");
  CHECK(g_terrain_stats.soft - before.soft == 3, "near: a full atlas: %u counted",
        (unsigned)(g_terrain_stats.soft - before.soft));
  p = near_frame(&lv, 20, ++tick, &cam, 1, &got);
  g_terrain_test_places = 0;
  place(p, ++swap);
  near_covers(p, 0, "near: places again");
  for (i = 0; i < p->ncut; i++) /* the same places on the screen and in the order */
    for (k = 0; k < cut_n(p, &p->cut[i]); k++) {
      const TerrainHpVertex *const a = terrain_hp(p, 1) + p->cut[i].first + k, *const b = terrain_hp(q, 1) + q->cut[i].first + k;
      CHECK(same_place(a, b) && !memcmp(a->centre, b->centre, sizeof a->centre) && a->bias == b->bias &&
                !memcmp(a->near_c, b->near_c, 3), "near: a full atlas: face %u's vertex %d", (unsigned)i, k);
    }

  /* a place is another texture's only when no picture on its way reads it */
  lv = near_level(1);
  swap += 10;
  memset(g_terrain_places, 0, sizeof g_terrain_places);
  g_terrain_test_places = 1;
  for (k = 0; k < 9; k++) {
    if (k % 3 != 2) /* it scrolls */
      hq_set(1, 1 + k), memcpy(s_buf + (lv.hq - BASE), s_hq, sizeof s_hq);
    p = near_frame(&lv, 21, ++tick, &cam, 1, &got);
    place(p, ++swap);
    CHECK(((p->cut[0].flags & TERRAIN_CUT_SOFT) == 0) == (k % 3 == 0),
          "near: a place: picture %d has %s", k, p->cut[0].flags & TERRAIN_CUT_SOFT ? "none" : "one that is still read");
    near_covers(p, k % 3 != 0, "near: a place");
  }
  g_terrain_test_places = 4;
  swap += 10;
  for (k = 0, q = NULL; k < 30; k++, q = p) {
    hq_set(1, 20 + k), memcpy(s_buf + (lv.hq - BASE), s_hq, sizeof s_hq);
    p = near_frame(&lv, 21, ++tick, &cam, 1, &got);
    place(p, ++swap);
    near_covers(p, 0, "near: places in turn");
    CHECK(!q || terrain_placed(q), "near: places in turn: picture %d took the last one's", k);
  }
  g_terrain_test_places = 0;

  /* VRAM written under a texture: another place, decoded again */
  i = p->place[0] - 1u, serial = p->place_serial[0];
  g_terrain_places[i].dirty = 0;
  terrain_places_vram(0, 0, 16, 16); /* (page 17 is at 64, 256) */
  p = near_frame(&lv, 21, ++tick, &cam, 1, &got);
  place(p, ++swap);
  CHECK(p->place_serial[0] == serial, "near: VRAM elsewhere changed the texture");
  terrain_places_vram(64, 256, 64, 256);
  p = near_frame(&lv, 21, ++tick, &cam, 1, &got);
  place(p, ++swap);
  CHECK(p->place_serial[0] != serial && p->place[0] != i + 1 && g_terrain_places[p->place[0] - 1].dirty,
        "near: VRAM that changed isn't read");
  near_covers(p, 0, "near: VRAM");

  /* no records of the textures: the CPU's */
  lv.hq = 0;
  p = near_frame(&lv, 21, ++tick, &cam, 1, &got);
  CHECK(got == 0 && p->ncut == 0, "near: pieces without textures");
  place(p, ++swap);
}

/* Identical triangles can occur in both pools. Compare multisets per
 * draw class, preserving the order of the corners and all their bytes. */
typedef struct {
  const void *v[3];
  size_t size;
} Triangle;

static int triangle_cmp(const void *a, const void *b) {
  const Triangle *x = a, *y = b;
  int i;
  for (i = 0; i < 3; i++) {
    int diff = memcmp(x->v[i], y->v[i], x->size);
    if (diff)
      return diff;
  }
  return 0;
}

static void triangle(Triangle *t, const void *vertices, size_t size, const uint16_t *idx) {
  int i;
  t->size = size;
  for (i = 0; i < 3; i++)
    t->v[i] = (const uint8_t *)vertices + idx[i] * size;
}

/* Every few faces of a sector moved or recoloured, at random: what the packet
 * draws, from the mesh and from the pool, is what a mesh built of the data as
 * it is now would draw, triangle by triangle */
static void check_parts(void) {
  static uint16_t idx[40000];
  Parts p = parts();
  TerrainLevel lv;
  int k, n, claim, tick = 100000, wrong = 0, split = 0;
  uint32_t swap = 1000, reach, bytes = g_terrain_stats.sent_bytes, whole = 0;
  p.nhv = p.nhc = 5, p.nlv = p.nlc = 4;
  p.hv[4] = vert(410, 310, 210), p.hn[4] = colour(3, 0), p.hf[4] = colour(3, 1);
  for (k = 0; k < 40; k++) {
    const int a = rnd(5), b = (a + 1) % 5, c = (a + 2) % 5, d = k % 3 ? (a + 3) % 5 : c;
    add_hp(&p, hp_v(a, b, c, d), hp_v(b, c, d, d == c ? d : a), k % 7 == 6 ? 0x81 : k % 5 == 4 ? 0xFF : (uint32_t)k % 10,
           k % 4 == 3 ? HPF_2S : 0);
  }
  for (k = 0; k < 8; k++) {
    const int a = k % 4, b = (a + 1) % 4, c = (a + 2) % 4, d = k % 3 ? (a + 3) % 4 : c;
    p.lp[k][0] = lp_v(a, b, c, d) | (k & 1 ? 0x80u : 0);
    p.lp[k][1] = lp_v(b, c, d, d == c ? d : a) | (k == 5 ? 4u : 0);
    p.nlp++;
  }
  lv = put_many(&p);
  {
    TerrainPacket *const q = frame(&lv, tick, &claim);
    CHECK(q != NULL, "parts: no packet");
    if (!q)
      return;
    terrain_frame_end(q);
    take(q);
  }
  for (n = 0; n < 300; n++) {
    TerrainRange cls[2][TERRAIN_DRAWS];
    uint32_t top[2][TERRAIN_DRAWS];
    TerrainPacket *q;
    Built b;
    int lod, i;
    for (k = rnd(6); k > 0; k--) { /* a word that moves */
      /* the HP's 5 vertices, 5 near and 5 far colours, the LP's 4 vertices and 4 colours */
      const int w = rnd(5 + 5 + 5 + 4 + 4), sec = rnd(MANY), pos = w < 5 || (w >= 15 && w < 19);
      const uint32_t at = s_at[sec] + 28 + (uint32_t)(w < 15 ? 4 + 4 + 8 * 2 + w : w - 15) * 4;
      uint32_t to = (uint32_t)rnd(0x1000000);
      if (pos)
        to = (uint32_t)rnd(400), to = vert(300 + rnd(200), (int)to, rnd(300));
      else if (rnd(4) == 0) /* what nobody reads of a colour */
        to = rd32_test(at) ^ 0xFF000000u;
      set32(at, to);
      terrain_sector_moved((uint32_t)sec, w < 15 ? 0x0001FFFFu : 0xFFFF0001u);
    }
    q = frame(&lv, ++tick, &claim);
    for (lod = 0; lod < 2; lod++)
      for (i = 0; i < MANY; i++)
        if (terrain_claim(q, &lv, BASE + s_at[i], (uint32_t)i, lod, 9000, &reach) == TERRAIN_CLAIMED) {
          if (lod)
            q->lp_only[q->nlp] = 0, q->lp[q->nlp++] = (uint8_t)i;
          else
            q->hp[q->nhp++] = (uint8_t)i;
        }
    CHECK(q->nhp == MANY && q->nlp == MANY, "parts: %u and %u sectors", (unsigned)q->nhp, (unsigned)q->nlp);
    terrain_frame_end(q);
    terrain_place(q, ++swap, NULL);
    b = build(&lv);
    CHECK(terrain_indices(q, idx, 40000, cls, top) == 1, "parts: no room for the indices");
    for (k = 0; k < TERRAIN_CLASSES; k++) {
      enum { MAX_TRI = 2 * MANY * FACES };
      static Triangle want[MAX_TRI], got[MAX_TRI];
      const int lp = TERRAIN_CLASS_IS_LP(k);
      const size_t size = lp ? sizeof(TerrainLpVertex) : sizeof(TerrainHpVertex);
      uint32_t nw = 0, ng = 0, j;
      int m;
      for (i = 0; i < MANY; i++) {
        const TerrainRange r = b.m.sec[i].idx[k];
        if (r.count % 3 || r.count / 3 > MAX_TRI - nw) {
          wrong++;
          continue;
        }
        for (j = r.first; j < r.first + r.count; j += 3)
          triangle(&want[nw++], lp ? (const void *)b.m.lp : (const void *)b.m.hp, size, b.m.idx + j);
      }
      for (m = 0; m < 2; m++) {
        const TerrainRange r = cls[m][k];
        if (r.count % 3 || r.count / 3 > nw - ng) {
          wrong++;
          continue;
        }
        for (j = r.first; j < r.first + r.count; j += 3) {
          const uint16_t *v = idx + j;
          if (v[0] > top[m][k] || v[1] > top[m][k] || v[2] > top[m][k]) {
            wrong++;
            continue;
          }
          triangle(&got[ng++], lp ? (const void *)terrain_lp(q, m) : (const void *)terrain_hp(q, m), size, v);
          split |= 1 << m;
        }
      }
      qsort(want, nw, sizeof *want, triangle_cmp);
      qsort(got, ng, sizeof *got, triangle_cmp);
      wrong += (int)(nw - ng);
      for (j = 0; j < ng; j++)
        wrong += triangle_cmp(want + j, got + j) != 0;
    }
    whole += b.n.hp_verts * (uint32_t)sizeof(TerrainHpVertex);
    drop(&b);
  }
  bytes = g_terrain_stats.sent_bytes - bytes;
  CHECK(wrong == 0, "parts: %d triangles aren't what the data says", wrong);
  CHECK(split == 3 && bytes < whole / 2, "parts: %u bytes sent of %u: the test tests nothing", (unsigned)bytes,
        (unsigned)whole);
}

static void on_fault(int sig) {
  static const char m[] = "terrain FAIL: bounds: read past the end of the block\n";
  (void)sig;
  (void)!write(1, m, sizeof m - 1);
  _exit(1);
}

/* Data that is not what it says is refused. The block ends where a page that
 * can't be read begins. */
static void check_malformed(void) {
  const long page = sysconf(_SC_PAGESIZE);
  Parts p = parts();
  TerrainLevel lv, good;
  Built b;
  uint32_t n, at_hp;
  uint8_t *mem;
  add_hp(&p, hp_v(0, 1, 2, 3), hp_v(0, 1, 2, 3), 1, 0);
  add_lp(&p, lp_v(0, 1, 3, 2), lp_v(0, 1, 2, 3));
  good = one(&p);
  mem = mmap(NULL, (size_t)page * 2, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANON, -1, 0);
  if (mem == MAP_FAILED || (long)good.size > page || mprotect(mem + page, (size_t)page, PROT_NONE)) {
    CHECK(0, "bounds: no guard page");
    return;
  }
  fflush(stdout);
  signal(SIGSEGV, on_fault);
  signal(SIGBUS, on_fault);
  for (n = 0; n <= good.size; n++) { /* the block cut short after n bytes */
    int r;
    lv = good;
    lv.mem = memcpy(mem + page - n, s_buf, n);
    lv.size = n;
    b = build(&lv);
    r = b.r;
    CHECK(r == (n < 4 ? TERRAIN_BAD_TABLE : TERRAIN_OK), "bounds: %u of %u bytes: %d", n, good.size, r);
    if (r == TERRAIN_OK) {
      CHECK(b.n.bad == (n < good.size), "bounds: %u of %u bytes: %u bad sectors", n, good.size, b.n.bad);
      CHECK(b.n.bad == 0 || ((b.m.sec[0].flags & TERRAIN_SEC_BAD) && b.n.hp_verts + b.n.lp_verts + b.n.indices == 0),
            "bounds: a bad sector with something in it");
      drop(&b);
    }
  }
  signal(SIGSEGV, SIG_DFL);
  signal(SIGBUS, SIG_DFL);
  munmap(mem, (size_t)page * 2);

#define REFUSED(what)                                                          \
  do {                                                                         \
    b = build(&lv);                                                            \
    CHECK(b.r == TERRAIN_OK && b.n.bad == 1, "refused: %s: %d, %u bad", what, b.r, b.n.bad); \
    drop(&b);                                                                  \
  } while (0)
  lv = one(&p);
  set32(0, BASE - 64);
  REFUSED("a sector before the block");
  set32(0, 0xFFFFFFF8u);
  REFUSED("a sector at the top of the address space");
  set32(0, 0);
  REFUSED("a null sector");
  lv = one(&p);
  s_buf[4 + 0x17]++;
  REFUSED("an LP size that is not its parts'");
  at_hp = lv.size - 16;
  lv = one(&p);
  s_buf[at_hp]++; /* (little-endian: the fourth corner) */
  REFUSED("an HP vertex past the last");
  lv = one(&p);
  s_buf[at_hp + 4]++;
  REFUSED("an HP colour past the last");
  lv = one(&p);
  lv.tiles = 1;
  REFUSED("a texture past the last");
  p.lp[0][0] = lp_v(0, 1, 3, 4);
  lv = one(&p);
  REFUSED("an LP vertex past the last");
  p.lp[0][0] = lp_v(0, 1, 3, 2), p.lp[0][1] = lp_v(0, 4, 2, 3);
  lv = one(&p);
  REFUSED("an LP colour past the last");
  p.lp[0][1] = 0;
  p.kind = 0x6000; /* neither level of detail drawn */
  lv = one(&p);
  b = build(&lv);
  CHECK(b.r == TERRAIN_OK && b.n.bad == 0 && b.n.hp_verts + b.n.lp_verts == 0 &&
            b.m.sec[0].flags == (TERRAIN_SEC_NO_LP | TERRAIN_SEC_NO_HP), "a sector never drawn");
  drop(&b);
  p.kind = 0;
  lv = one(&p);
  lv.count = 0x40000001u;
  CHECK(build(&lv).r == TERRAIN_BAD_TABLE, "a sector count past the block");
  lv.count = 1, lv.sectors = BASE + lv.size - 3;
  CHECK(build(&lv).r == TERRAIN_BAD_TABLE, "a table over the block's end");
  lv.sectors = BASE;
  b = build(&lv);
  b.n.hp_verts--;
  CHECK(terrain_mesh_build(&lv, &b.n, &b.m) == TERRAIN_NO_ROOM, "one HP vertex short");
  drop(&b);
  { /* a buffer's limit: 1,025 times a sector of 64 vertices */
    int k;
    for (k = 1; k < 16; k++)
      add_hp(&p, hp_v(0, 1, 2, 3), 0, 1, 0);
    lv = one(&p);
    CHECK(terrain_mesh_count(&lv, &b.n) == TERRAIN_OK && b.n.hp_verts == 64, "a sector of 16 quads");
    s_len = 0;
    for (k = 0; k < 1025; k++)
      put32(BASE + 1025 * 4);
    put_sector(&p);
    lv.size = s_len, lv.count = 1025;
    CHECK(terrain_mesh_count(&lv, &b.n) == TERRAIN_TOO_BIG, "65,600 vertices");
    lv.count = 1024;
    b = build(&lv);
    CHECK(b.r == TERRAIN_OK && b.n.hp_verts == 65536 && b.m.idx[b.n.indices - 1 - 6] <= 65535, "65,536 vertices");
    drop(&b);
  }
}

/* ---- the disc's levels ---- */

/* Sectors, then opaque quads, triangles and semi-transparent faces of the HP
 * and of the LP: the counts of the design's own script (#340), which section
 * 2's table sums up. */
static const struct {
  int id;
  uint32_t sectors, hq, ht, hs, lq, lt, ls;
} k_levels[WAD_LEVELS] = {
    {10, 178, 4540, 659, 0, 1401, 382, 0}, {11, 239, 6092, 567, 0, 2263, 315, 0},
    {12, 85, 2098, 263, 0, 859, 151, 0}, {13, 216, 3472, 415, 0, 1269, 168, 0},
    {14, 174, 2496, 470, 0, 1438, 457, 0}, {15, 248, 5370, 1479, 0, 2010, 1180, 0},
    {20, 188, 3644, 869, 0, 1947, 343, 0}, {21, 106, 4103, 912, 0, 1418, 242, 0},
    {22, 109, 4732, 607, 0, 1158, 208, 0}, {23, 153, 4652, 1122, 0, 1823, 619, 0},
    {24, 116, 2536, 838, 0, 1443, 591, 0}, {25, 184, 3616, 956, 0, 1419, 893, 0},
    {30, 245, 4261, 759, 0, 2219, 394, 0}, {31, 252, 4145, 797, 0, 2340, 799, 0},
    {32, 250, 5720, 1362, 0, 2744, 858, 0}, {33, 252, 4357, 1272, 0, 2357, 712, 0},
    {34, 93, 2592, 438, 0, 1147, 295, 0}, {35, 219, 3055, 1703, 644, 1571, 1276, 494},
    {40, 254, 5193, 932, 0, 0, 0, 0}, {41, 141, 4252, 758, 0, 1759, 532, 0},
    {42, 248, 5759, 1256, 0, 0, 0, 0}, {43, 255, 5386, 1503, 0, 2306, 925, 0},
    {44, 140, 6015, 785, 0, 2271, 628, 0}, {45, 111, 5215, 813, 0, 1261, 651, 0},
    {50, 133, 4341, 1321, 180, 1541, 831, 110}, {51, 192, 5858, 1309, 0, 2089, 961, 0},
    {52, 173, 5057, 1727, 180, 1605, 880, 84}, {53, 144, 4952, 1184, 0, 1232, 431, 0},
    {54, 215, 4009, 1855, 0, 2107, 1445, 0}, {55, 202, 5658, 616, 705, 2994, 626, 493},
    {60, 115, 3102, 333, 0, 1162, 229, 0}, {61, 240, 6162, 482, 0, 2679, 506, 0},
    {62, 188, 6254, 285, 532, 2736, 367, 352}, {63, 190, 6090, 549, 0, 2299, 548, 0},
    {64, 176, 5763, 863, 86, 2686, 813, 59},
};

static int levels(const char *path) {
  FILE *const f = fopen(path, "rb");
  uint32_t total[8] = {0}, worst_v = 0, worst_vb = 0, worst_ib = 0, faces[4] = {0};
  unsigned long long vb_sum = 0, ib_sum = 0;
  int i, k;
  if (!f) {
    printf("terrain levels: no %s, skipped\n", path);
    return 77;
  }
  for (i = 0; i < WAD_LEVELS; i++) {
    WadLevel l;
    TerrainLevel lv;
    Built b;
    uint32_t s, j, corners, vb, ib, hq, ht, lq, lt;
    if (!wad_level(f, i, &l)) {
      CHECK(0, "level %d: not in the WAD", wad_level_id(i));
      continue;
    }
    wad_patch(l.data, &l, BASE);
    lv.mem = l.data, lv.addr = BASE, lv.size = l.size;
    lv.sectors = BASE + l.table, lv.count = l.count, lv.tiles = l.tiles;
    b = build(&lv);
    CHECK(b.r == TERRAIN_OK && b.n.bad == 0, "level %d: %d, %u bad", wad_level_id(i), b.r, b.n.bad);
    if (b.r != TERRAIN_OK)
      continue;
    hq = ht = lq = lt = 0;
    for (k = 0; k < TERRAIN_CLASSES; k++)
      if (TERRAIN_CLASS_IS_LP(k))
        lq += b.n.quads[k], lt += b.n.faces[k] - b.n.quads[k];
      else
        hq += b.n.quads[k], ht += b.n.faces[k] - b.n.quads[k];
    CHECK(k_levels[i].id == wad_level_id(i) && b.n.sectors == k_levels[i].sectors && hq == k_levels[i].hq &&
              ht == k_levels[i].ht && b.n.hp_semi == k_levels[i].hs && lq == k_levels[i].lq && lt == k_levels[i].lt &&
              b.n.lp_semi == k_levels[i].ls,
          "level %d: %u sectors, HP %u %u %u, LP %u %u %u", wad_level_id(i), b.n.sectors, hq, ht, b.n.hp_semi, lq, lt,
          b.n.lp_semi);
    corners = b.n.hp_verts + b.n.lp_verts;
    vb = b.n.hp_verts * 32 + b.n.lp_verts * 36, ib = b.n.indices * 2;
    total[0] += b.n.sectors, total[1] += corners, vb_sum += vb / 1024, ib_sum += ib / 1024;
    faces[0] += hq + ht, faces[1] += b.n.hp_semi, faces[2] += lq + lt, faces[3] += b.n.lp_semi;
    for (k = 0; k < TERRAIN_CLASSES; k++)
      total[2 + k] += b.n.faces[k];
    if (corners > worst_v) worst_v = corners;
    if (vb > worst_vb) worst_vb = vb;
    if (ib > worst_ib) worst_ib = ib;
    /* each sector's indices stay in its own vertices, and a triangle's three
     * share one centroid and one set of flags */
    for (s = 0; s < b.n.sectors; s++) {
      const TerrainSector *const o = &b.m.sec[s];
      for (k = 0; k < TERRAIN_CLASSES; k++) {
        const TerrainRange v = TERRAIN_CLASS_IS_LP(k) ? o->lp : o->hp;
        for (j = 0; j < o->idx[k].count; j += 3) {
          const uint16_t *const t = &b.m.idx[o->idx[k].first + j];
          int n, a, ok = 1;
          for (n = 0; n < 3; n++)
            ok &= t[n] - v.first < v.count;
          for (n = 1; ok && n < 3; n++)
            for (a = 0; a < 3; a++)
              ok &= TERRAIN_CLASS_IS_LP(k)
                        ? b.m.lp[t[0]].pos[a] + b.m.lp[t[0]].centre[a] == b.m.lp[t[n]].pos[a] + b.m.lp[t[n]].centre[a]
                        : b.m.hp[t[0]].pos[a] + b.m.hp[t[0]].centre[a] == b.m.hp[t[n]].pos[a] + b.m.hp[t[n]].centre[a];
          CHECK(ok, "level %d sector %u class %d triangle %u", wad_level_id(i), s, k, j / 3);
        }
      }
      if (s % 16 == 0) { /* a refill is the build's own vertices */
        TerrainHpVertex hp[256 * 4];
        TerrainLpVertex lp[256 * 4];
        CHECK(terrain_mesh_refill(&lv, &b.m, s, hp, lp) == TERRAIN_OK &&
                  memcmp(hp, b.m.hp + o->hp.first, o->hp.count * sizeof *hp) == 0 &&
                  memcmp(lp, b.m.lp + o->lp.first, o->lp.count * sizeof *lp) == 0,
              "level %d sector %u: refill", wad_level_id(i), s);
      }
    }
    drop(&b);
    free(l.data);
  }
  fclose(f);
  printf("levels %d: sectors %u (mean %u), corners mean %u worst %u, vertex buffers mean %llu worst %u KB, "
         "index buffers mean %llu worst %u KB\n",
         WAD_LEVELS, total[0], total[0] / WAD_LEVELS, total[1] / WAD_LEVELS, worst_v, vb_sum / WAD_LEVELS,
         worst_vb / 1024, ib_sum / WAD_LEVELS, worst_ib / 1024);
  printf("faces: HP %u opaque %u semi, LP %u opaque %u semi; by class", faces[0], faces[1], faces[2], faces[3]);
  for (k = 0; k < TERRAIN_CLASSES; k++)
    printf(" %u", total[2 + k]);
  printf("\n");
  /* section 2's table (its means are of whole KB a level), with 36 bytes an LP vertex since #370 */
  CHECK(total[0] / WAD_LEVELS == 183 && total[1] / WAD_LEVELS == 29867 && worst_v == 40516, "section 2: corners");
  CHECK(vb_sum / WAD_LEVELS == 967 && worst_vb / 1024 == 1319 && ib_sum / WAD_LEVELS == 82 &&
            worst_ib / 1024 == 112, "section 2: buffers");
  CHECK(faces[0] == 192606 && faces[1] == 2327 && faces[2] == 81809 && faces[3] == 1592, "section 2: faces");
  return 0;
}

/* terrain_check=1's draws (vita/terrain_gl.c check, #388): every vertex once
 * and no draw longer than vitaGL's list of indices */
static void check_check_parts(void) {
  static const uint32_t n[] = {0, 1, 16383, 16384, 16385, 20137, 32768, 65536};
  static uint8_t seen[65536 + 2];
  unsigned i;
  for (i = 0; i < sizeof n / sizeof *n; i++) {
    uint32_t first = 0, count = 0, parts = 0, most = 0, past = 0, none = 0, twice = 0, j;
    memset(seen, 0, sizeof seen);
    while (parts < 100 && terrain_check_part(n[i], &first, &count)) {
      parts++;
      if (count > most)
        most = count;
      for (j = first; j < first + count; j++)
        if (j < n[i])
          twice += seen[j]++ != 0;
        else
          past++;
    }
    for (j = 0; j < n[i]; j++)
      none += !seen[j];
    CHECK(most * 3 <= 49152, "check's parts: %u vertices: a draw of %u, three times each", n[i], most);
    CHECK(!none && !twice && !past, "check's parts: %u vertices: %u in no part, %u in two, %u past the end", n[i], none,
          twice, past);
    CHECK(parts == (n[i] + 16383) / 16384, "check's parts: %u vertices: %u parts", n[i], parts);
  }
}

/* ---- draws whose list nobody walks (#404) ---- */

/* As env_hand.c's GpuBegin: hidden is port_present_hidden() */
static TerrainPacket *draw(const TerrainLevel *lv, int level, int tick, int hidden, int *claim) {
  const uint32_t tex = BASE + lv->size - (uint32_t)sizeof s_tex;
  TerrainPacket *p;
  *claim = 0;
  if (hidden && !terrain_frame_hidden(lv, tex, level, tick))
    return NULL;
  p = terrain_frame(lv, tex, level, tick, claim);
  if (p)
    terrain_frame_end(p);
  return p;
}
static int in_between(const TerrainLevel *lv, int level, int tick) {
  int claim;
  pres_terrain_prepare(lv, BASE + lv->size - (uint32_t)sizeof s_tex, level, tick, 1);
  return pres_terrain_frame(&claim) && claim;
}

/* Attract demos in 16:9: the logic draw is hidden, its packets reach no
 * renderer. Whatever they do, the next level that is shown gets its mesh. */
static void check_hidden(void) {
  const TerrainLevel lv = many();
  TerrainPacket *p;
  uint32_t builds;
  int claim, demos, k;
  for (demos = 0; demos < 4; demos++) {
    const int play = 40 + demos * 10;
    p = draw(&lv, play, 100, 0, &claim); /* a level is played */
    CHECK(p && !claim, "hidden: %d demos: the level after them has no mesh", demos);
    if (!p)
      return;
    take(p);
    p = draw(&lv, play, 101, 0, &claim);
    CHECK(p && claim && in_between(&lv, play, 101), "hidden: a level played isn't the GPU's");
    p = draw(&lv, play, 102, 1, &claim); /* frames by time: hidden, but the renderer has the mesh */
    CHECK(p && claim && in_between(&lv, play, 102), "hidden: a level's own draw");
    builds = g_terrain_stats.builds;
    for (k = 0; k < (demos + 1) * 3; k++) {
      p = draw(&lv, play + 1 + k / 3, 10 + k % 3, 1, &claim);
      CHECK(!p && !claim, "hidden: a demo's draw has a packet");
      CHECK(!in_between(&lv, play + 1 + k / 3, 10 + k % 3), "hidden: a demo has the mesh of the level before");
    }
    CHECK(g_terrain_stats.builds == builds, "hidden: %u meshes built for demos", (unsigned)(g_terrain_stats.builds - builds));
    /* what the demos did to the level's data, nobody has looked at */
    CHECK(!draw(&lv, play, 103, 1, &claim) && !in_between(&lv, play, 103), "hidden: a mesh from before the demos");
  }
  p = draw(&lv, 90, 100, 0, &claim); /* shown once, and hidden before the renderer comes to it */
  CHECK(p && !draw(&lv, 90, 101, 1, &claim), "hidden: a packet before the renderer has the mesh");
  if (p)
    take(p);
  CHECK(draw(&lv, 90, 102, 1, &claim) && claim, "hidden: none once it has");
  CHECK(draw(&lv, 90, 101, 1, &claim) == NULL && !in_between(&lv, 90, 101), "hidden: an earlier moment");
  CHECK((p = draw(&lv, 90, 102, 0, &claim)) && !claim, "hidden: no mesh after an earlier moment");
  if (p)
    take(p);
}

int main(int argc, char **argv) {
  int r = 0;
  for (int i = 2; i + 1 < argc; i += 2) {
    if (!strcmp(argv[i], "-m"))
      g_terrain_mutant = atoi(argv[i + 1]);
    else if (!strcmp(argv[i], "-s"))
      seed = (uint32_t)strtoul(argv[i + 1], NULL, 10);
  }
  if (argc > 1 && strcmp(argv[1], "synth") == 0) {
    check_faces();
    check_winding();
    check_stage();
    check_refill();
    check_marks();
    check_moving();
    check_near();
    check_room();
    check_parts();
    check_lp_near();
    check_check_parts();
    check_hidden();
    check_malformed();
  } else if (argc > 2 && strcmp(argv[1], "levels") == 0) {
    r = levels(argv[2]);
    if (r)
      return r;
  } else {
    fprintf(stderr, "usage: test_terrain synth [-m MUTANT] [-s SEED] | levels WAD.WAD\n");
    return 2;
  }
  printf("terrain %s: %d checks, %d failed\n", argv[1], s_checks, s_fail);
  return s_fail != 0;
}
