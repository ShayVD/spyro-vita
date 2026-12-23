/* The terrain decoder (src/platform/common/terrain_mesh.c, #356) on its own:
 *
 *   test_terrain synth [-m MUTANT]
 *     sectors the test packs itself: every face kind against vertices worked
 *     out here, the faces' winding on the screen, the bands, the fog, the
 *     refill, and malformed sectors, with a page that can't be read right
 *     after the data.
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

int g_terrain_mutant;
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
static void set32(uint32_t at, uint32_t v) {
  const uint32_t len = s_len;
  s_len = at;
  put32(v);
  s_len = len;
}
static uint32_t vert(int x, int y, int z) { return (uint32_t)x << 21 | (uint32_t)y << 10 | (uint32_t)z; }

/* The sector's parts, as words */
typedef struct {
  uint32_t lv[4], lc[4], lp[8][2], hv[5], hn[5], hf[5], hp[16][4];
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
  lv.sectors = BASE, lv.count = 1, lv.tiles = 10;
  return lv;
}

/* A camera at -x of the square (or behind it), looking along +x (-x): the
 * game's camera space is (-dy, -dz, dx) for a view along +x. */
static TerrainView view(int behind, int dist) {
  TerrainCamera c;
  TerrainView v;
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
      CHECK(o.keep == (zs / 128 > 0x100 - 0x40), "stage: LP keep %g at %d", o.keep, zs);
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
    vb = b.n.hp_verts * 32 + b.n.lp_verts * 24, ib = b.n.indices * 2;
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
  /* section 2's table (its means are of whole KB a level) */
  CHECK(total[0] / WAD_LEVELS == 183 && total[1] / WAD_LEVELS == 29867 && worst_v == 40516, "section 2: corners");
  CHECK(vb_sum / WAD_LEVELS == 864 && worst_vb / 1024 == 1160 && ib_sum / WAD_LEVELS == 82 &&
            worst_ib / 1024 == 112, "section 2: buffers");
  CHECK(faces[0] == 192606 && faces[1] == 2327 && faces[2] == 81809 && faces[3] == 1592, "section 2: faces");
  return 0;
}

int main(int argc, char **argv) {
  int r = 0;
  if (argc > 3 && strcmp(argv[2], "-m") == 0)
    g_terrain_mutant = atoi(argv[3]);
  if (argc > 1 && strcmp(argv[1], "synth") == 0) {
    check_faces();
    check_winding();
    check_stage();
    check_refill();
    check_marks();
    check_malformed();
  } else if (argc > 2 && strcmp(argv[1], "levels") == 0) {
    r = levels(argv[2]);
    if (r)
      return r;
  } else {
    fprintf(stderr, "usage: test_terrain synth [-m MUTANT] | levels WAD.WAD\n");
    return 2;
  }
  printf("terrain %s: %d checks, %d failed\n", argv[1], s_checks, s_fail);
  return s_fail != 0;
}
