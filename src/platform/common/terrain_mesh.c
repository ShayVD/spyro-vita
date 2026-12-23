/* The level's terrain as GPU buffers, and the vertex stage in C (psx_terrain.h,
 * #356). Written from func_800258F0 (src/game/env_hand.c), which draws the
 * same data on the CPU: the names in brackets below are its functions.
 * tests/terrain checks every number here against it.
 *
 * The tests' builds (TERRAIN_TEST) can put one deliberate error in
 * (g_terrain_mutant), which the checks must catch. */
#include "psx_terrain.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../../game/terrain_fill.h"

enum { MUT_WINDING = 1, MUT_BIAS, MUT_COLOUR, MUT_CENTRE, MUT_ROTATION, MUT_BOUNDS, MUT_CUT, MUT_MARKS,
       MUT_STALE, MUT_FENCE, MUT_EARLY, MUT_NEAR, MUT_RECORD, MUT_RUNS, MUT_CORNERS };
#if TERRAIN_TEST
extern int g_terrain_mutant;
#define MUTANT(m) (g_terrain_mutant == (m))
#else
#define MUTANT(m) 0
#endif

_Static_assert(sizeof(TerrainHpVertex) == 32, "the HP vertex's layout");
_Static_assert(sizeof(TerrainLpVertex) == 36, "the LP vertex's layout");

/* ---- the level's data ---- */

/* A sector (env_hand.c SEC_*): seven words, then the LP's vertices, colours
 * and 8-byte faces, then the HP's vertices, near colours, far colours and
 * 16-byte faces. */
enum { SEC_WORDS = 7, SEC_BYTES = SEC_WORDS * 4 };
#define KIND_NO_LP 0x2000u
#define KIND_NO_HP 0x4000u
#define KIND_ALWAYS_LP 0x8000u

/* The bytes [a, a + n) of the game's memory, or NULL when they are not all in
 * the block. */
static const uint8_t *span(const TerrainLevel *lv, uint32_t a, uint32_t n) {
  const uint32_t at = a - lv->addr;
  return n <= lv->size && at <= lv->size - n ? lv->mem + at : NULL;
}

static uint32_t rd32(const uint8_t *p) {
  return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

typedef struct {
  uint32_t w[SEC_WORDS];
  const uint8_t *lv, *lc, *lp;      /* LP vertices, colours, faces */
  const uint8_t *hv, *hn, *hf, *hp; /* HP vertices, near and far colours, faces */
  uint32_t nlv, nlc, nlp, nhv, nhc, nhp;
} Sector;

/* 1 if the sector at address `at` lies in the block and its parts have the
 * sizes it says. */
static int sector_open_at(const TerrainLevel *lv, uint32_t at, Sector *s) {
  const uint8_t *p = span(lv, at, SEC_BYTES);
  uint32_t k, lo, hi, lw, words;
  if (!p)
    return 0;
  for (k = 0; k < SEC_WORDS; k++)
    s->w[k] = rd32(p + k * 4);
  lo = s->w[4], hi = s->w[5];
  s->nlv = lo & 0xFF, s->nlc = lo >> 8 & 0xFF, s->nlp = lo >> 16 & 0xFF;
  s->nhv = hi & 0xFF, s->nhc = hi >> 8 & 0xFF, s->nhp = hi >> 16 & 0xFF;
  lw = hi >> 24; /* the LP's words: where the HP starts */
  if (s->nlv + s->nlc + s->nlp * 2 != lw)
    return 0;
  words = SEC_WORDS + lw + s->nhv + s->nhc * 2 + s->nhp * 4;
  if (!span(lv, at, words * 4) && !MUTANT(MUT_BOUNDS))
    return 0;
  s->lv = p + SEC_BYTES;
  s->lc = s->lv + s->nlv * 4;
  s->lp = s->lc + s->nlc * 4;
  s->hv = s->lv + lw * 4;
  s->hn = s->hv + s->nhv * 4;
  s->hf = s->hn + s->nhc * 4;
  s->hp = s->hf + s->nhc * 4;
  /* what the game never draws */
  if (s->w[1] & KIND_NO_LP)
    s->nlp = 0;
  if (s->w[1] & KIND_NO_HP)
    s->nhp = 0;
  return 1;
}

static int sector_open(const TerrainLevel *lv, const uint8_t *table, uint32_t i, Sector *s) {
  return sector_open_at(lv, rd32(table + i * 4), s);
}

/* ---- the faces ---- */

typedef struct {
  int n;               /* corners: 4, or 3 */
  uint32_t v[4], c[4]; /* vertex and colour numbers */
  int cls;             /* TERRAIN_*, or -1: semi-transparent */
  int reversed;
  uint32_t bias, near_bias, rot, tile;
  int nofade, nosub;
} Face;

static int in_range(const uint32_t *v, int n, uint32_t count) {
  int k;
  for (k = 0; k < n; k++)
    if (v[k] >= count)
      return 0;
  return 1;
}

/* An LP face (env_hand.c DrawLowSectors). 0: it names a vertex or colour the
 * sector doesn't have. */
static int lp_face(const Sector *s, uint32_t i, Face *f) {
  const uint32_t w0 = rd32(s->lp + i * 8), w1 = rd32(s->lp + i * 8 + 4);
  int k;
  memset(f, 0, sizeof *f);
  for (k = 0; k < 4; k++) {
    f->v[k] = w0 >> (26 - 6 * k) & 0x3F;
    f->c[k] = w1 >> (26 - 6 * k) & 0x3F;
  }
  f->n = f->v[2] != f->v[3] ? 4 : 3;
  f->cls = w1 & 4 ? -1 : w0 & 0x80 ? TERRAIN_LP_2S : TERRAIN_LP;
  f->bias = w1 >> 3 & 0x1F;
  f->near_bias = w0 & 0x1F;
  return in_range(f->v, f->n, s->nlv) && in_range(f->c, f->n, s->nlc);
}

/* An HP face (DrawHighSectors) */
static int hp_face(const Sector *s, uint32_t i, uint32_t tiles, Face *f) {
  const uint8_t *p = s->hp + i * 16;
  const uint32_t w0 = rd32(p), w1 = rd32(p + 4), w2 = rd32(p + 8), w3 = rd32(p + 12);
  const uint32_t tex = w2 & 0xFF;
  int k;
  memset(f, 0, sizeof *f);
  for (k = 0; k < 4; k++) {
    f->v[k] = w0 >> (24 - 8 * k) & 0xFF;
    f->c[k] = w1 >> (24 - 8 * k) & 0xFF;
  }
  f->n = f->v[2] != f->v[3] ? 4 : 3;
  if (tex == 0xFF) {
    f->cls = TERRAIN_HP_FLAT;
  } else {
    f->cls = tex & 0x80 ? -1 : TERRAIN_HP_TEX;
    f->tile = tex & 0x7F;
    if (f->tile >= tiles)
      return 0;
  }
  if (f->cls >= 0 && (w3 & 4))
    f->cls++; /* the class's double-sided twin */
  f->reversed = (w3 & 2) != 0;
  f->bias = (w3 & 0x38) >> 1;
  f->rot = f->n == 3 ? w2 >> 8 & 3 : 0; /* a quad's is only for its cut pieces */
  f->nofade = w3 & 1;
  f->nosub = (w3 & 0x80) != 0;
  return in_range(f->v, f->n, s->nhv) && in_range(f->c, f->n, s->nhc);
}

/* A face's triangles, as corner numbers: the ones the PS1 GPU cuts its
 * primitive into, clockwise on the screen when the game's NCLIP tests take
 * them as facing the camera. Returns how many indices. */
static int face_triangles(const Face *f, uint8_t t[6]) {
  static const uint8_t hp[6] = {0, 1, 3, 1, 2, 3}; /* the primitive's corners: 0, 1, 3, 2 */
  static const uint8_t lp[6] = {0, 1, 2, 1, 3, 2}; /* ... 0, 1, 2, 3 */
  static const uint8_t tri[3] = {0, 1, 2};
  const int n = f->n == 4 ? 6 : 3, rev = f->reversed && !MUTANT(MUT_WINDING);
  const uint8_t *from = n == 3 ? tri : TERRAIN_CLASS_IS_LP(f->cls) ? lp : hp;
  int k;
  for (k = 0; k < n; k += 3) {
    t[k] = from[k];
    t[k + 1] = from[k + (rev ? 2 : 1)];
    t[k + 2] = from[k + (rev ? 1 : 2)];
  }
  return n;
}

/* A packed vertex (11, 11 and 10 bits) times 4: LowVXY's and HighVertexXY's
 * fields. The two levels of detail pack it the same way. */
static void unpack(uint32_t w, int32_t p[3]) {
  p[0] = (int32_t)(w >> 21) * 4;
  p[1] = (int32_t)(w >> 10 & 0x7FF) * 4;
  p[2] = (int32_t)(w & 0x3FF) * 4;
}

/* Four times the face's centroid, as the game weighs it: a triangle's third
 * corner counts twice (z0 + z1 + z2 + z2). Always a multiple of 4 here. */
static void face_corners(const Face *f, const uint8_t *verts, int32_t p[4][3], int32_t centre[3]) {
  int k, a;
  for (k = 0; k < 4; k++)
    unpack(rd32(verts + f->v[f->n == 3 && k == 3 ? 2 : k] * 4), p[k]);
  for (a = 0; a < 3; a++) {
    centre[a] = (p[0][a] + p[1][a] + p[2][a] + p[3][a]) / 4;
    if (f->n == 3 && MUTANT(MUT_CENTRE))
      centre[a] = (p[0][a] + p[1][a] + p[2][a]) / 3;
  }
}

static void put_rgb(uint8_t c[3], const uint8_t *table, uint32_t i) {
  memcpy(c, table + i * 4, 3);
}

/* A face's place in its 32x32 tile, by its texture rotation: the corners as
 * bits, 1 right and 2 down (DrawHighSectors' texture words). */
static uint32_t corner_uv(const Face *f, int k) {
  static const uint8_t quad[4] = {0, 1, 3, 2};
  static const uint8_t tri[4][3] = {{0, 1, 2}, {1, 3, 0}, {3, 2, 1}, {2, 0, 3}};
  if (f->n == 4)
    return quad[k];
  return tri[MUTANT(MUT_ROTATION) ? 0 : f->rot][k];
}

static void hp_vertices(const Sector *s, const Face *f, TerrainHpVertex *o) {
  /* the origin times 4. The game shifts the whole word, so the top two bits
   * of its lower half come along (they are 0 in every sector it draws) */
  const uint32_t x = s->w[2] >> 14, y = (s->w[2] & 0xFFFF) << 2, z = s->w[3] >> 14;
  int32_t p[4][3], c[3];
  int k, a;
  face_corners(f, s->hv, p, c);
  for (k = 0; k < f->n; k++, o++) {
    const uint32_t uv = corner_uv(f, k);
    const uint32_t col = MUTANT(MUT_COLOUR) ? f->c[k] ^ 1 : f->c[k];
    o->pos[0] = (float)((int32_t)x + p[k][0]);
    o->pos[1] = (float)((int32_t)y + p[k][1]);
    o->pos[2] = (float)((int32_t)z + p[k][2]);
    put_rgb(o->near_c, s->hn, col < s->nhc ? col : 0);
    put_rgb(o->far_c, s->hf, col < s->nhc ? col : 0);
    o->bias = (uint8_t)(MUTANT(MUT_BIAS) ? f->bias / 2 : f->bias);
    o->nofade = f->nofade ? 255 : 0;
    for (a = 0; a < 3; a++)
      o->centre[a] = (int16_t)(c[a] - p[k][a]);
    o->tile = (uint8_t)f->tile;
    o->nosub = f->nosub ? 255 : 0;
    o->uv[0] = uv & 1 ? 31 : 0;
    o->uv[1] = uv & 2 ? 31 : 0;
  }
}

static void lp_vertices(const Sector *s, const Face *f, TerrainLpVertex *o) {
  const uint32_t x = (s->w[2] >> 16) * 4, y = (s->w[2] & 0xFFFF) * 4, z = (s->w[3] >> 16) * 4;
  int32_t p[4][3], c[3];
  int k, a;
  face_corners(f, s->lv, p, c);
  for (k = 0; k < f->n; k++, o++) {
    o->pos[0] = (float)((int32_t)x + p[k][0]);
    o->pos[1] = (float)((int32_t)y + p[k][1]);
    o->pos[2] = (float)((int32_t)z + p[k][2]);
    put_rgb(o->c, s->lc, f->c[k]);
    o->bias = (uint8_t)f->bias;
    for (a = 0; a < 3; a++)
      o->centre[a] = (int16_t)(c[a] - p[k][a]);
    o->near_bias = (uint8_t)f->near_bias;
    o->mark = 0;
    for (a = 0; a < 3; a++) {
      o->other[0][a] = (int16_t)(p[k == 0][a] - p[k][a]);
      o->other[1][a] = (int16_t)(p[k < 2 ? 2 : 1][a] - p[k][a]);
    }
  }
}

/* ---- the buffers ---- */

/* One sector's lengths, or 0: malformed. */
typedef struct {
  uint32_t hp, lp, idx[TERRAIN_CLASSES], faces[TERRAIN_CLASSES], quads[TERRAIN_CLASSES];
  uint32_t hp_semi, lp_semi;
} Shape;

static int sector_shape(const Sector *s, uint32_t tiles, Shape *n) {
  uint32_t i;
  int lod;
  memset(n, 0, sizeof *n);
  for (lod = 0; lod < 2; lod++)
    for (i = 0; i < (lod ? s->nlp : s->nhp); i++) {
      Face f;
      if (!(lod ? lp_face(s, i, &f) : hp_face(s, i, tiles, &f)))
        return 0;
      if (f.cls < 0) {
        *(lod ? &n->lp_semi : &n->hp_semi) += 1;
        continue;
      }
      *(lod ? &n->lp : &n->hp) += (uint32_t)f.n;
      n->idx[f.cls] += f.n == 4 ? 6 : 3;
      n->faces[f.cls]++;
      n->quads[f.cls] += f.n == 4;
    }
  return 1;
}

static const uint8_t *sector_table(const TerrainLevel *lv) {
  return lv->count <= lv->size / 4 ? span(lv, lv->sectors, lv->count * 4) : NULL;
}

int terrain_mesh_count(const TerrainLevel *lv, TerrainCounts *n) {
  const uint8_t *const table = sector_table(lv);
  uint32_t i;
  int k;
  memset(n, 0, sizeof *n);
  if (!table)
    return TERRAIN_BAD_TABLE;
  n->sectors = lv->count;
  for (i = 0; i < lv->count; i++) {
    Sector s;
    Shape h;
    if (!sector_open(lv, table, i, &s) || !sector_shape(&s, lv->tiles, &h)) {
      n->bad++;
      continue;
    }
    n->hp_verts += h.hp;
    n->lp_verts += h.lp;
    n->hp_semi += h.hp_semi;
    n->lp_semi += h.lp_semi;
    n->semi += h.hp_semi + h.lp_semi;
    for (k = 0; k < TERRAIN_CLASSES; k++) {
      n->indices += h.idx[k];
      n->faces[k] += h.faces[k];
      n->quads[k] += h.quads[k];
    }
    if (n->hp_verts > 0x10000 || n->lp_verts > 0x10000)
      return TERRAIN_TOO_BIG;
  }
  return TERRAIN_OK;
}

static TerrainRange take(uint32_t *used, uint32_t count) {
  TerrainRange r;
  r.first = *used;
  r.count = count;
  *used += count;
  return r;
}

int terrain_mesh_build(const TerrainLevel *lv, const TerrainCounts *n, TerrainMesh *m) {
  const uint8_t *const table = sector_table(lv);
  uint32_t hp = 0, lp = 0, idx = 0, semi = 0, i, j;
  if (!table)
    return TERRAIN_BAD_TABLE;
  if (n->sectors < lv->count)
    return TERRAIN_NO_ROOM;
  for (i = 0; i < lv->count; i++) {
    TerrainSector *const o = &m->sec[i];
    uint32_t at[TERRAIN_CLASSES], semi_at, v;
    Sector s;
    Shape h;
    int k, lod;
    memset(o, 0, sizeof *o);
    if (!sector_open(lv, table, i, &s) || !sector_shape(&s, lv->tiles, &h)) {
      o->flags = TERRAIN_SEC_BAD;
      continue;
    }
    o->sphere[0] = (uint16_t)(s.w[0] >> 16);
    o->sphere[1] = (uint16_t)s.w[0];
    o->sphere[2] = (uint16_t)(s.w[1] >> 16);
    o->radius = s.w[1] & 0x1FFF;
    o->flags = (s.w[1] & KIND_NO_LP ? TERRAIN_SEC_NO_LP : 0) | (s.w[1] & KIND_NO_HP ? TERRAIN_SEC_NO_HP : 0) |
               (s.w[1] & KIND_ALWAYS_LP ? TERRAIN_SEC_ALWAYS_LP : 0);
    o->face_flags = s.w[3] & 0xFFFF;
    o->hp = take(&hp, h.hp);
    o->lp = take(&lp, h.lp);
    for (k = 0; k < TERRAIN_CLASSES; k++) {
      o->idx[k] = take(&idx, h.idx[k]);
      at[k] = o->idx[k].first;
    }
    o->hp_semi = take(&semi, h.hp_semi);
    o->lp_semi = take(&semi, h.lp_semi);
    if (hp > n->hp_verts || lp > n->lp_verts || idx > n->indices || semi > n->semi)
      return TERRAIN_NO_ROOM;
    if (hp > 0x10000 || lp > 0x10000)
      return TERRAIN_TOO_BIG;
    for (lod = 0; lod < 2; lod++) {
      v = lod ? o->lp.first : o->hp.first;
      semi_at = lod ? o->lp_semi.first : o->hp_semi.first;
      for (j = 0; j < (lod ? s.nlp : s.nhp); j++) {
        Face f;
        uint8_t t[6];
        int nt;
        (void)(lod ? lp_face(&s, j, &f) : hp_face(&s, j, lv->tiles, &f));
        if (f.cls < 0) {
          m->semi[semi_at++] = (uint8_t)j;
          continue;
        }
        if (lod)
          lp_vertices(&s, &f, m->lp + v);
        else
          hp_vertices(&s, &f, m->hp + v);
        nt = face_triangles(&f, t);
        for (k = 0; k < nt; k++)
          m->idx[at[f.cls]++] = (uint16_t)(v + t[k]);
        v += (uint32_t)f.n;
      }
    }
  }
  return TERRAIN_OK;
}

int terrain_mesh_refill(const TerrainLevel *lv, const TerrainMesh *m, uint32_t i, TerrainHpVertex *hp,
                        TerrainLpVertex *lp) {
  const uint8_t *const table = sector_table(lv);
  const TerrainSector *o;
  uint32_t j;
  Sector s;
  Shape h;
  Face f;
  int k;
  if (!table || i >= lv->count)
    return TERRAIN_BAD_TABLE;
  o = &m->sec[i];
  if ((o->flags & TERRAIN_SEC_BAD) || !sector_open(lv, table, i, &s) || !sector_shape(&s, lv->tiles, &h) ||
      h.hp != o->hp.count || h.lp != o->lp.count)
    return TERRAIN_CHANGED;
  for (k = 0; k < TERRAIN_CLASSES; k++)
    if (h.idx[k] != o->idx[k].count)
      return TERRAIN_CHANGED;
  for (j = 0; hp && j < s.nhp; j++) {
    (void)hp_face(&s, j, lv->tiles, &f);
    if (f.cls >= 0) {
      hp_vertices(&s, &f, hp);
      hp += f.n;
    }
  }
  for (j = 0; lp && j < s.nlp; j++) {
    (void)lp_face(&s, j, &f);
    if (f.cls >= 0) {
      lp_vertices(&s, &f, lp);
      lp += f.n;
    }
  }
  return TERRAIN_OK;
}

/* ---- the vertex stage ---- */

/* The arithmetic below is the shader's, line for line: 32-bit floats, sums
 * and products, clamp, floor and step; no division, no branch, no integer.
 * The divisions are here, once a frame. */

void terrain_view_set(TerrainView *v, const TerrainCamera *c) {
  const float sx = c->h / c->hw, sy = -c->h / c->hh;
  const float ox = (c->ofx - c->cx) / c->hw, oy = -(c->ofy - c->cy) / c->hh;
  /* the game's camera space takes (-dy, -dz, dx) of level space
   * (HighVertexXY, HighVertexZ) */
  static const int from[3] = {2, 0, 1};
  static const float sign[3] = {1.0f, -1.0f, -1.0f};
  int a;
  for (a = 0; a < 3; a++) {
    const float s = sign[a] / 4096.0f;
    const float r0 = (float)c->r[0][from[a]] * s, r1 = (float)c->r[1][from[a]] * s;
    v->cam[a] = c->pos[a];
    v->rw[a] = (float)c->r[2][from[a]] * s;
    v->rx[a] = r0 * sx + v->rw[a] * ox;
    v->ry[a] = r1 * sy + v->rw[a] * oy;
  }
  /* 1 - key / 65536, key = 2 * (TERRAIN_KEY_SLOT0 - slot) */
  v->key_mul = 2.0f / 65536.0f;
  v->key_add = 1.0f - 2.0f * TERRAIN_KEY_SLOT0 / 65536.0f;
  v->hp_near = TERRAIN_CUT - TERRAIN_BAND_SLACK;
  v->hp_far = (float)c->lod;
  /* DrawLowSectors' limits, whole slots there: past (lod >> 7) - 0x40, short
   * of cull >> 7. A face up to 0x20 slots further out has to have a corner
   * there as well (LP_CORNER). */
  v->lp_near = (float)((c->lod >> 7) - 0x3F) - 0.125f;
  v->lp_far = (float)(c->cull >> 7) + 0.125f;
  v->lp_near1 = (float)((c->lod1 >> 7) - 0x3F) - 0.125f;
  v->fade = (float)c->lod * 0.25f;
  v->fog = 128.0f / 255.0f; /* the palettes' level 16, as terrain_tile_decode gives it */
  v->borrow = 1.0f;
}

static float dot3(const float *a, const float *b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }
static float step(float edge, float x) { return x >= edge ? 1.0f : 0.0f; }
static float clamp01(float x) { return x < 0.0f ? 0.0f : x > 1.0f ? 1.0f : x; }
static float minf(float x, float m) { return x < m ? x : m; }
static float floor_pos(float x) { return (float)(int32_t)x; } /* 0 <= x < 2^31 */

/* The clip position, and the view depth of the face's centroid: every vertex
 * of a face works out the same centroid, the sums before the rotation being
 * exact (whole numbers under 2^19). */
static float place(const TerrainView *v, const float *pos, const int16_t *centre, float clip[4]) {
  float d[3], e[3];
  int a;
  for (a = 0; a < 3; a++) {
    d[a] = pos[a] - v->cam[a];
    e[a] = (pos[a] + (float)centre[a]) - v->cam[a];
  }
  d[2] += step(0.5f, d[1]) * v->borrow; /* whole numbers: 1 up when y > 0 */
  clip[0] = dot3(v->rx, d);
  clip[1] = dot3(v->ry, d);
  clip[3] = dot3(v->rw, d);
  return dot3(v->rw, e);
}

/* The depth from the slot, and a face not drawn out of the picture. The slot's
 * fraction is squeezed to TERRAIN_KEY_IN / 2 of a slot, so that no face comes
 * near the keys of the next slot's faces (psx_terrain.h). */
static void finish(const TerrainView *v, TerrainVsOut *o) {
  const float drop = 1.0f - o->keep, in = o->slot > 0.0f ? o->slot : 0.0f;
  const float squeezed = in - (1.0f - TERRAIN_KEY_IN / 2.0f) * (in - floor_pos(in));
  o->pos[2] = minf(squeezed * v->key_mul + v->key_add, 65535.0f / 65536.0f) * o->pos[3];
  o->pos[0] = o->pos[0] * o->keep + 2.0f * drop;
  o->pos[1] = o->pos[1] * o->keep + 2.0f * drop;
  o->pos[2] = o->pos[2] * o->keep + 2.0f * drop;
  o->pos[3] = o->pos[3] * o->keep + drop;
}

#define UNORM (1.0f / 255.0f) /* what the attribute fetch does */

void terrain_vs_hp(const TerrainView *v, const TerrainHpVertex *in, TerrainVsOut *o) {
  const float nofade = (float)in->nofade * UNORM, nosub = (float)in->nosub * UNORM;
  const float zc = place(v, in->pos, in->centre, o->pos);
  const float fade = v->fade + nofade * 8192.0f;
  float near_w, r;
  int a;
  /* four corners, each cut to a whole number by the GTE: half a unit lower
   * on average */
  o->zsum = zc * 4.0f - (MUTANT(MUT_CUT) ? 0.0f : 2.0f);
  o->slot = o->zsum * (1.0f / 128.0f) + (float)in->bias;
  o->keep = step(v->hp_near * (1.0f - nosub), o->zsum) * (1.0f - step(v->hp_far, o->zsum));
  /* FadeColour: by the vertex's own depth, over the last 0x1000 */
  near_w = clamp01((fade - o->pos[3]) * (1.0f / 4096.0f));
  /* the palette row: one for the face, over the last 0x4000 of zsum */
  r = clamp01((o->zsum * 0.25f - fade + 4096.0f) * (1.0f / 4096.0f));
  o->row = minf(floor_pos(r * 16.0f), 15.0f);
  /* What the row's palette holds of the fog: k / 16, each entry rounded
   * towards the texture's own colour, half a row's worth on average (a dark
   * or light texture would be 0.7 of a level off without it, #357) */
  r = o->row * (1.0f / 16.0f) - (1.0f / 32.0f);
  r = r > 0.0f ? r : 0.0f;
  for (a = 0; a < 3; a++) {
    const float n = (float)in->near_c[a] * UNORM, f = (float)in->far_c[a] * UNORM;
    o->rgb[a] = f + (n - f) * near_w;
    o->a[a] = o->rgb[a] * (255.0f / 128.0f) * (1.0f - r);
    o->b[a] = o->rgb[a] * (255.0f / 128.0f) * r * v->fog;
  }
  o->uv[0] = (float)in->uv[0];
  o->uv[1] = (float)in->uv[1];
  finish(v, o);
}

/* The near limit of a face's farthest corner, past its centroid's: 0x1F slots
 * on, where the game compares whole depths (z >= near * 8 in LP units). */
#define LP_CORNER 31.125f

/* The farthest of an LP face's corners. Every vertex of the face has the same
 * four, in another order: other[] and what they and the centroid leave. */
static float lp_most(const TerrainView *v, const TerrainLpVertex *in) {
  float most = 0;
  int k, a;
  for (k = 0; k < 4; k++) {
    float d[3], z;
    for (a = 0; a < 3; a++) {
      const float p = (float)in->other[0][a], q = (float)in->other[1][a];
      const float to = k == 0 ? 0.0f : k == 1 ? p : k == 2 ? q : (float)in->centre[a] * 4.0f - p - q;
      d[a] = in->pos[a] + to - v->cam[a];
    }
    d[2] += step(0.5f, d[1]) * v->borrow;
    z = dot3(v->rw, d);
    most = k == 0 || z > most ? z : most;
  }
  return most;
}

void terrain_vs_lp(const TerrainView *v, const TerrainLpVertex *in, TerrainVsOut *o) {
  const float zc = place(v, in->pos, in->centre, o->pos);
  const float near = v->lp_near + (v->lp_near1 - v->lp_near) * ((float)in->mark * UNORM);
  float slot;
  int a;
  /* the LP's own units are four times as coarse, so its cut corners lose four
   * times as much */
  o->zsum = zc * 4.0f - 8.0f;
  slot = o->zsum * (1.0f / 128.0f);
  o->slot = slot + (float)in->bias * 8.0f + 64.0f;
  o->keep = step(near, slot + (float)in->near_bias * 8.0f) * (1.0f - step(v->lp_far, slot));
  if (!MUTANT(MUT_CORNERS))
    o->keep *= step(near + LP_CORNER, lp_most(v, in) * (1.0f / 32.0f) + (float)in->near_bias * 8.0f);
  o->row = 0.0f;
  for (a = 0; a < 3; a++) {
    o->rgb[a] = (float)in->c[a] * UNORM;
    o->a[a] = o->b[a] = 0.0f;
  }
  o->uv[0] = o->uv[1] = 0.0f;
  finish(v, o);
}

void terrain_uniforms(const TerrainView *v, int lp, float u[5][4]) {
  int a;
  for (a = 0; a < 3; a++) {
    u[0][a] = v->cam[a];
    u[1][a] = v->rx[a];
    u[2][a] = v->ry[a];
    u[3][a] = v->rw[a];
  }
  u[0][3] = v->fade;
  u[1][3] = v->key_mul;
  u[2][3] = v->key_add;
  u[3][3] = v->fog;
  u[4][0] = lp ? v->lp_near : v->hp_near;
  u[4][1] = lp ? v->lp_far : v->hp_far;
  u[4][2] = v->lp_near1;
  u[4][3] = v->borrow;
}

/* ---- terrain_gpu=1: the level's mesh and the frame's claim (#357, #358) ---- */

TerrainStats g_terrain_stats, g_pres_terrain_stats;
int g_terrain_exact;

/* Two meshes: the level's, and the one before it until the renderer has let
 * go of it. The renderer's log of draws (the pause screen's replay) checks a
 * packet's serial against the mesh's. The game thread writes all of a mesh
 * but the renderer's parts; the presenter reads it: a mesh is freed at the
 * earliest in the draw after the one that replaced it, and the presenter's
 * frame has ended before that. */
static TerrainLevelMesh s_lm[2];
static int s_lm_cur;
static uint32_t s_serial, s_taken; /* s_taken: the renderer's */
static struct {
  uint32_t sig[8];
  int tick, refused;
  uint32_t roll; /* the next sector whose data is checked */
} s_lv;

/* JUMP: ticks further on at once are another moment (a save state): every
 * sector is checked again */
enum { PACKETS = 16, ROLL = 6, HOLD = 60, JUMP = 4 };

/* What draws a frame has of its own: the game thread, and the presenter,
 * which may run beside it. */
typedef struct {
  TerrainPacket packet[PACKETS];
  uint32_t id, pres;   /* the last packet's, without its flag; the flag */
  uint32_t done;       /* the renderer's: the last packet it has placed */
  uint32_t lost, hold; /* packets the renderer lost, and the frames without a claim that follow */
  /* The moved sectors' vertices on their way to the renderer. head: bytes
   * taken since the start. What a packet that isn't done names, from lo on,
   * isn't written over. */
  uint8_t *ring;
  uint32_t head, lo[PACKETS];
  uint32_t serial; /* the mesh that `now` is about */
  struct {
    uint64_t ver;
    uint32_t at;
    uint16_t reach, n, nrun;
    uint8_t have;
  } now[2][TERRAIN_SECTORS]; /* each moved sector as last decoded */
  TerrainStats *st;
  /* the presenter's, from the game thread (pres_terrain_prepare) */
  TerrainLevelMesh *l;
  TerrainLevel lv;
  uint32_t textures;
  uint8_t moved[2][TERRAIN_SECTORS], cpu[TERRAIN_SECTORS];
} Side;
static Side s_side[2] = {{.st = &g_terrain_stats}, {.st = &g_pres_terrain_stats, .pres = TERRAIN_ID_PRES}};
/* KEEP: a sector that has stopped is decoded again once it is this far back,
 * so that no packet holds on to more of the ring */
enum { RING = 1 << 19, KEEP = RING / 4 };

/* ---- what a sector's data is, in a few words ---- */

static uint32_t mix(uint32_t h, const uint8_t *p, const uint8_t *end) {
  for (; p != end; p += 4) {
    uint32_t w;
    memcpy(&w, p, 4);
    h = (h ^ w) * 0x01000193u;
  }
  return h;
}

/* All but the vertices and colours, and the animations' word (SEC_ANIMS,
 * which steps) */
static uint32_t sector_sum(const Sector *s) {
  uint32_t h = 0x811C9DC5u, k;
  for (k = 0; k < SEC_WORDS - 1; k++)
    h = (h ^ s->w[k]) * 0x01000193u;
  h = mix(h, s->lp, s->hv);
  return mix(h, s->hp, s->hp + (s->w[5] >> 16 & 0xFF) * 16);
}

/* Which of a model's vertices and colours aren't what the mesh was built
 * from */
typedef struct {
  uint32_t v[8], c[8]; /* bits, by number */
} Diff;

/* Returns their version: the numbers and the words of all that differ, in 64
 * bits, so that two moments of a sector are as good as never taken for one
 * another; 0 when nothing does. */
static uint64_t sector_diff(const Sector *s, const uint32_t *base, int lp, Diff *d) {
  const uint8_t *const p = lp ? s->lv : s->hv;
  const uint32_t nv = lp ? s->nlv : s->nhv, nc = lp ? s->nlc : s->nhc, n = nv + (lp ? nc : 2 * nc);
  uint32_t a = 0x811C9DC5u, b = 0x9E3779B9u, k, any = 0;
  memset(d, 0, sizeof *d);
  if (lp)
    base += s->nhv + 2 * s->nhc;
  for (k = 0; k < n; k++) {
    uint32_t w, is, *bits = d->v;
    memcpy(&w, p + k * 4, 4);
    is = w ^ base[k];
    if (k >= nv)
      is &= 0xFFFFFFu; /* a colour's top byte isn't read */
    if (!is)
      continue;
    any = 1;
    a = (a ^ w ^ k << 24) * 0x01000193u;
    b = ((b << 7 | b >> 25) + (w ^ k)) * 0x85EBCA6Bu;
    is = k;
    if (k >= nv)
      is = (k - nv) % nc, bits = d->c;
    bits[is >> 5] |= 1u << (is & 31);
  }
  return any ? (uint64_t)a << 32 | b | 1 : 0;
}

static int diff_has(const uint32_t bits[8], uint32_t names) {
  uint32_t k, r = 0;
  for (k = 0; k < 32; k += 8)
    r |= bits[(names >> k & 0xFF) >> 5] >> (names >> k & 31);
  return r & 1;
}

/* The faces that name one of those, decoded into out, and the runs of
 * vertices they are in the mesh. 0: the faces aren't those of the mesh. */
static int diff_faces(const Sector *s, const TerrainSector *o, uint32_t tiles, int lp, const Diff *d, void *out,
                      TerrainRun *run, uint32_t *n, uint32_t *nrun) {
  const uint32_t faces = lp ? s->nlp : s->nhp, all = lp ? o->lp.count : o->hp.count;
  uint32_t at = 0, i;
  *n = *nrun = 0;
  for (i = 0; i < faces; i++) {
    const uint8_t *const p = lp ? s->lp + i * 8 : s->hp + i * 16;
    uint32_t v = rd32(p), c = rd32(p + 4), corners, in;
    Face f;
    if (lp) {
      if (c & 4)
        continue; /* semi-transparent: not the mesh's */
      v = (v >> 26) | (v >> 20 & 0x3F) << 8 | (v >> 14 & 0x3F) << 16 | (v >> 8 & 0x3F) << 24;
      c = (c >> 26) | (c >> 20 & 0x3F) << 8 | (c >> 14 & 0x3F) << 16 | (c >> 8 & 0x3F) << 24;
      corners = v >> 16 == (v >> 24) * 0x101 ? 3 : 4;
    } else {
      const uint32_t tex = rd32(p + 8) & 0xFF;
      if (tex != 0xFF && (tex & 0x80))
        continue;
      corners = (v & 0xFF) == (v >> 8 & 0xFF) ? 3 : 4;
    }
    in = at;
    at += corners;
    if (at > all)
      return 0;
    if (!diff_has(d->v, v) && !diff_has(d->c, c))
      continue;
    if (!(lp ? lp_face(s, i, &f) : hp_face(s, i, tiles, &f)))
      return 0;
    if (lp)
      lp_vertices(s, &f, (TerrainLpVertex *)out + *n);
    else
      hp_vertices(s, &f, (TerrainHpVertex *)out + *n);
    *n += corners;
    if (*nrun && run[*nrun - 1].at + run[*nrun - 1].n == in)
      run[*nrun - 1].n = (uint16_t)(run[*nrun - 1].n + corners);
    else
      run[*nrun].at = (uint16_t)in, run[(*nrun)++].n = (uint16_t)corners;
  }
  return at == all;
}

static void mesh_free(TerrainLevelMesh *l) {
  free(l->m.hp); /* one block */
  memset(l, 0, sizeof *l);
}

/* the farthest vertex from the sector's centre, in the sphere's units: the
 * stored radius isn't trusted to hold them all */
static uint16_t reach_of(float most, uint32_t radius) {
  float r = 1;
  while (r * r < most) /* (no libm: a few dozen steps) */
    r = r + r < 65535.0f && r * r * 4 <= most ? r + r : r + 16;
  r += 1;
  return r > 65535.0f ? 65535 : (uint16_t)r > radius ? (uint16_t)r : (uint16_t)radius;
}

static float reach_far(const float *pos, const uint16_t *sphere, float most) {
  float d = 0;
  int a;
  for (a = 0; a < 3; a++) {
    const float e = pos[a] * 0.25f - (float)sphere[a];
    d += e * e;
  }
  return d > most ? d : most;
}

static uint16_t sector_reach(const TerrainMesh *m, const TerrainSector *s) {
  float most = 0;
  uint32_t k;
  for (k = 0; k < s->hp.count; k++)
    most = reach_far(m->hp[s->hp.first + k].pos, s->sphere, most);
  for (k = 0; k < s->lp.count; k++)
    most = reach_far(m->lp[s->lp.first + k].pos, s->sphere, most);
  return reach_of(most, s->radius);
}

/* ... and of a model that has moved: its other vertices are the mesh's */
static uint16_t reach_now(const Sector *s, const TerrainSector *o, uint16_t built, int lp, const uint32_t bits[8]) {
  const uint8_t *const v = lp ? s->lv : s->hv;
  const uint32_t n = lp ? s->nlv : s->nhv;
  const int32_t x = (int32_t)(lp ? (s->w[2] >> 16) * 4 : s->w[2] >> 14), y = (int32_t)((s->w[2] & 0xFFFF) << 2);
  const int32_t z = (int32_t)(lp ? (s->w[3] >> 16) * 4 : s->w[3] >> 14);
  float most = 0;
  uint32_t k;
  for (k = 0; k < n && !MUTANT(MUT_NEAR); k++) {
    int32_t p[3];
    float q[3];
    if (!(bits[k >> 5] >> (k & 31) & 1))
      continue;
    unpack(rd32(v + k * 4), p);
    q[0] = (float)(x + p[0]), q[1] = (float)(y + p[1]), q[2] = (float)(z + p[2]);
    most = reach_far(q, o->sphere, most);
  }
  return most > 0 ? reach_of(most, built) : built;
}

static int mesh_build(const TerrainLevel *lv, TerrainLevelMesh *l) {
  const uint8_t *const table = sector_table(lv);
  TerrainCounts *const n = &l->n;
  size_t hp, lp, idx, sec;
  uint32_t i, j, k, words = 0;
  uint8_t *b;
  if (!table || !lv->count || lv->count > TERRAIN_SECTORS || terrain_mesh_count(lv, n) != TERRAIN_OK ||
      n->bad == n->sectors || !(n->hp_verts + n->lp_verts))
    return 0;
  hp = n->hp_verts * sizeof *l->m.hp;
  lp = n->lp_verts * sizeof *l->m.lp;
  sec = n->sectors * sizeof *l->m.sec;
  idx = (n->indices * sizeof *l->m.idx + 3) & ~(size_t)3;
  for (i = 0; i < n->sectors; i++) {
    Sector s;
    l->base_at[i] = words;
    if (sector_open(lv, table, i, &s))
      words += s.nhv + 2 * s.nhc + s.nlv + s.nlc;
  }
  l->bytes = hp + lp + sec + words * 4 + idx + n->semi + n->lp_verts;
  b = malloc(l->bytes);
  if (!b)
    return 0;
  l->m.hp = (void *)b;
  l->m.lp = (void *)(b + hp);
  l->m.sec = (void *)(b + hp + lp);
  l->base = (void *)(b + hp + lp + sec);
  l->m.idx = (void *)(l->base + words);
  l->m.semi = (uint8_t *)l->m.idx + idx;
  l->lp_face = l->m.semi + n->semi;
  if (terrain_mesh_build(lv, n, &l->m) != TERRAIN_OK) {
    mesh_free(l);
    return 0;
  }
  l->tiles = lv->tiles;
  for (i = 0; i < n->sectors; i++) {
    const TerrainSector *const o = &l->m.sec[i];
    uint32_t v = o->lp.first;
    Sector s;
    Face f;
    int c;
    l->cpu[i] = (o->flags & TERRAIN_SEC_BAD) != 0;
    if (l->cpu[i])
      continue;
    (void)sector_open(lv, table, i, &s);
    l->sum[i] = sector_sum(&s);
    memcpy(l->head[i], &s.w[2], sizeof l->head[i]);
    k = s.nhv + 2 * s.nhc;
    memcpy(l->base + l->base_at[i], s.hv, k * 4);
    memcpy(l->base + l->base_at[i] + k, s.lv, (s.nlv + s.nlc) * 4);
    l->reach[i] = sector_reach(&l->m, o);
    for (c = TERRAIN_HP_TEX; c <= TERRAIN_HP_TEX_2S; c++)
      for (k = o->idx[c].first; k < o->idx[c].first + o->idx[c].count; k += 3)
        l->used[l->m.hp[l->m.idx[k]].tile] = 1;
    for (j = 0; j < s.nlp; j++) {
      (void)lp_face(&s, j, &f);
      for (k = 0; f.cls >= 0 && k < (uint32_t)f.n; k++)
        l->lp_face[v++] = (uint8_t)j;
    }
  }
  return 1;
}

static void level_sig(const TerrainLevel *lv, const uint8_t *table, uint32_t textures, int level, uint32_t sig[8]) {
  sig[0] = (uint32_t)level, sig[1] = lv->sectors, sig[2] = lv->count, sig[3] = lv->tiles, sig[4] = textures;
  sig[5] = rd32(table), sig[6] = rd32(table + (lv->count - 1) * 4), sig[7] = lv->addr;
}

static const uint8_t *texture_table(const TerrainLevel *lv, uint32_t textures) {
  return lv->tiles <= TERRAIN_TILES ? span(lv, textures, lv->tiles * 16) : NULL;
}

/* After a packet the renderer lost: no claim for a while */
static int side_holds(Side *d) {
  const uint32_t lost = __atomic_load_n(&g_terrain_stats.lost, __ATOMIC_RELAXED);
  if (lost != d->lost)
    d->lost = lost, d->hold = HOLD;
  if (!d->hold)
    return 0;
  d->hold--;
  return 1;
}

static TerrainPacket *side_begin(Side *d, TerrainLevelMesh *l, const uint8_t *tex) {
  const uint32_t at = (d->id + 1) % PACKETS;
  TerrainPacket *const p = &d->packet[at];
  uint32_t k;
  __atomic_store_n(&p->id, 0, __ATOMIC_RELEASE);
  if (d->serial != l->serial) {
    d->serial = l->serial;
    memset(d->now, 0, sizeof d->now);
  }
  d->lo[at] = d->head;
  p->serial = l->serial;
  p->mesh = l;
  p->fill = NULL;
  p->nhp = p->nlp = 0;
  for (k = 0; k < l->tiles; k++)
    memcpy(p->tex[k], tex + k * 16 + 8, 8);
  p->nmoved = p->moved_hp = p->moved_lp = 0;
  memset(p->at, 0, sizeof p->at);
  p->pool = 0;
  p->pool_gen = 0;
  return p;
}

static uint32_t side_end(Side *d, TerrainPacket *p) {
  d->id = (d->id + 1) & (TERRAIN_ID_PRES - 1);
  if (!d->id)
    d->id = PACKETS; /* 0 is none; the ring's place stays the same */
  d->st->hp_sectors += p->nhp;
  d->st->lp_sectors += p->nlp;
  d->st->moved += p->nmoved;
  __atomic_store_n(&p->id, d->id | d->pres, __ATOMIC_RELEASE);
  return d->id | d->pres;
}

static uint32_t ring_size(uint32_t n) { return (n + 31) & ~31u; }

/* n bytes of the ring for the packet being filled in, or NULL: what the
 * renderer hasn't placed yet is in the way */
static uint8_t *ring_take(Side *d, uint32_t n) {
  const uint32_t done = __atomic_load_n(&d->done, __ATOMIC_ACQUIRE), cur = (d->id + 1) % PACKETS;
  uint32_t at = d->head, back = d->head - d->lo[cur], k;
  if (!d->ring && !(d->ring = malloc(RING)))
    return NULL;
  n = ring_size(n);
  for (k = 0; k < PACKETS - 1 && d->id - k != done; k++) {
    const uint32_t i = (d->id - k) % PACKETS;
    if (d->packet[i].id == ((d->id - k) | d->pres) && d->head - d->lo[i] > back)
      back = d->head - d->lo[i];
  }
  if ((at & (RING - 1)) + n > RING)
    at = (at + RING - 1) & ~(uint32_t)(RING - 1);
  if (at + n - d->head + back > RING && !MUTANT(MUT_EARLY))
    return NULL;
  d->head = at + n;
  return d->ring + (at & (RING - 1));
}

static int near_test(Side *d, int32_t depth, uint32_t reach) {
  if (depth - (int32_t)reach >= 0x20)
    return TERRAIN_CLAIMED;
  d->st->cpu_close++; /* a vertex near the camera or behind it */
  return TERRAIN_CLOSE;
}

/* cpu, moved: this side's view of what the game did to the level */
static int side_claim(Side *d, TerrainPacket *p, const TerrainLevel *lv, uint32_t at, uint32_t i, int lp,
                      int32_t depth, uint32_t *reach, const uint8_t *cpu, uint8_t moved[2][TERRAIN_SECTORS]) {
  const TerrainLevelMesh *const l = p->mesh;
  const TerrainSector *o;
  uint32_t n, nrun, back;
  uint64_t ver;
  TerrainMoved *mv;
  Sector s;
  Diff diff;
  int fresh;
  if (i >= l->n.sectors || cpu[i]) {
    d->st->cpu_level++;
    return TERRAIN_CPU;
  }
  *reach = l->reach[i];
  if (!moved[lp][i])
    return near_test(d, depth, *reach);
  o = &l->m.sec[i];
  if (!sector_open_at(lv, at, &s) || memcmp(&s.w[2], l->head[i], sizeof l->head[i])) {
    d->st->cpu_level++;
    return TERRAIN_CPU;
  }
  ver = sector_diff(&s, l->base + l->base_at[i], lp, &diff);
  if (!ver)
    return near_test(d, depth, *reach); /* as it was built */
  fresh = d->now[lp][i].have && d->now[lp][i].ver == ver;
  if (!fresh)
    d->now[lp][i].reach = reach_now(&s, o, l->reach[i], lp, diff.v), d->now[lp][i].ver = ver, d->now[lp][i].have = 1;
  *reach = d->now[lp][i].reach;
  if (near_test(d, depth, *reach) != TERRAIN_CLAIMED) {
    if (!fresh)
      d->now[lp][i].have = 0; /* (not decoded) */
    return TERRAIN_CLOSE;
  }
  if (p->nmoved == TERRAIN_MOVED)
    goto no_room;
  back = d->head - d->now[lp][i].at;
  if (!fresh || back > KEEP) {
    const uint32_t size = lp ? (uint32_t)sizeof(TerrainLpVertex) : (uint32_t)sizeof(TerrainHpVertex);
    const uint32_t most = lp ? o->lp.count : o->hp.count;
    uint8_t *const to = ring_take(d, most * size + (most / 3 + 1) * (uint32_t)sizeof(TerrainRun));
    TerrainRun *run;
    if (!to)
      goto no_room;
    /* the runs at the end of the room first, then right behind the vertices,
     * and what is over goes back */
    run = (TerrainRun *)(void *)(to + most * size);
    if (!diff_faces(&s, o, lv->tiles, lp, &diff, to, run, &n, &nrun)) {
      d->now[lp][i].have = 0;
      d->st->cpu_level++; /* its faces aren't the mesh's: the CPU's */
      return TERRAIN_CPU;
    }
    memmove(to + n * size, run, nrun * sizeof *run);
    d->now[lp][i].at = d->head - ring_size(most * size + (most / 3 + 1) * (uint32_t)sizeof(TerrainRun));
    d->head = d->now[lp][i].at + ring_size(n * size + nrun * (uint32_t)sizeof(TerrainRun));
    d->now[lp][i].n = (uint16_t)n, d->now[lp][i].nrun = (uint16_t)nrun;
    d->st->decoded++;
  }
  n = d->now[lp][i].n;
  if (!n)
    return TERRAIN_CLAIMED; /* only what no opaque face names */
  /* its pool has room for the picture's vertices, and 16 to round up by */
  if ((lp ? p->moved_lp : p->moved_hp) + n + 16 > (lp ? TERRAIN_POOL_LP : TERRAIN_POOL_HP)) {
    d->st->cpu_room++;
    return TERRAIN_CPU;
  }
  if (d->head - d->now[lp][i].at > d->head - d->lo[(d->id + 1) % PACKETS])
    d->lo[(d->id + 1) % PACKETS] = d->now[lp][i].at;
  mv = &p->moved[p->nmoved++];
  mv->ver = ver;
  mv->from = d->ring + (d->now[lp][i].at & (RING - 1));
  mv->run = (const TerrainRun *)(const void *)((const uint8_t *)mv->from +
                                               n * (lp ? sizeof(TerrainLpVertex) : sizeof(TerrainHpVertex)));
  mv->n = (uint16_t)n, mv->nrun = d->now[lp][i].nrun;
  mv->first = mv->first_run = 0;
  mv->s = (uint8_t)i, mv->lp = (uint8_t)lp;
  *(lp ? &p->moved_lp : &p->moved_hp) += n;
  p->at[lp][i] = (uint8_t)p->nmoved;
  return TERRAIN_CLAIMED;
no_room:
  if (!fresh)
    d->now[lp][i].have = 0;
  d->st->cpu_room++;
  return TERRAIN_CPU;
}

/* ---- the game thread's ---- */

static void sector_wrote(uint8_t moved[2][TERRAIN_SECTORS], uint32_t s, uint32_t anims) {
  if (s >= TERRAIN_SECTORS)
    return;
  if (anims >> 16 != 0xFFFF)
    moved[0][s] = 1;
  if ((anims & 0xFFFF) != 0xFFFF)
    moved[1][s] = 1;
}

void terrain_sector_moved(uint32_t s, uint32_t anims) { sector_wrote(s_lm[s_lm_cur].moved, s, anims); }

/* Sector i against what was built: the animations aren't the only ones that
 * may write a level's data */
static void sector_check(const TerrainLevel *lv, const uint8_t *table, TerrainLevelMesh *l, uint32_t i) {
  Sector s;
  Diff d;
  int lp;
  if (l->cpu[i])
    return;
  if (!sector_open(lv, table, i, &s) || memcmp(&s.w[2], l->head[i], sizeof l->head[i]) || sector_sum(&s) != l->sum[i]) {
    l->cpu[i] = 1; /* other faces */
    return;
  }
  for (lp = 0; lp < 2; lp++)
    if (!l->moved[lp][i] && sector_diff(&s, l->base + l->base_at[i], lp, &d))
      l->moved[lp][i] = 1;
}

TerrainPacket *terrain_frame(const TerrainLevel *lv, uint32_t textures, int level, int tick, int *claim) {
  const uint8_t *const table = sector_table(lv);
  const uint8_t *const tex = texture_table(lv, textures);
  TerrainLevelMesh *l = &s_lm[s_lm_cur], *const o = &s_lm[s_lm_cur ^ 1];
  const uint32_t taken = __atomic_load_n(&s_taken, __ATOMIC_ACQUIRE);
  Side *const d = &s_side[0];
  TerrainPacket *p;
  uint32_t sig[8], k, n = ROLL;
  int state;
  *claim = 0;
  if (!g_terrain_exact || !table || !tex || !lv->count || lv->count > TERRAIN_SECTORS)
    return NULL;
  if (o->serial && l->serial && taken == l->serial)
    mesh_free(o); /* the level before's */
  level_sig(lv, table, textures, level, sig);
  if (memcmp(sig, s_lv.sig, sizeof sig) || tick < s_lv.tick) {
    if (o->serial)
      return NULL; /* the renderer hasn't come to the last one yet */
    mesh_free(o);
    memcpy(s_lv.sig, sig, sizeof sig);
    s_lv.roll = 0;
    s_lv.refused = !mesh_build(lv, o);
    if (s_lv.refused) {
      g_terrain_stats.refused++;
    } else {
      o->serial = ++s_serial;
      __atomic_store_n(&s_lm_cur, s_lm_cur ^ 1, __ATOMIC_RELEASE);
      l = o;
      g_terrain_stats.builds++;
    }
  } else if (tick > s_lv.tick + JUMP) {
    n = l->n.sectors;
  }
  s_lv.tick = tick;
  if (s_lv.refused)
    return NULL;
  for (k = 0; k < n; k++) {
    sector_check(lv, table, l, s_lv.roll);
    s_lv.roll = s_lv.roll + 1 < l->n.sectors ? s_lv.roll + 1 : 0;
  }
  state = __atomic_load_n(&l->state, __ATOMIC_ACQUIRE);
  if (state == TERRAIN_FAILED || side_holds(d))
    return NULL;
  p = side_begin(d, l, tex);
  *claim = state == TERRAIN_READY;
  if (*claim)
    g_terrain_stats.frames++;
  else
    g_terrain_stats.waited++;
  return p;
}

int terrain_claim(TerrainPacket *p, const TerrainLevel *lv, uint32_t at, uint32_t s, int lp, int32_t depth,
                  uint32_t *reach) {
  return side_claim(&s_side[0], p, lv, at, s, lp, depth, reach, p->mesh->cpu, p->mesh->moved);
}

uint32_t terrain_frame_end(TerrainPacket *p) { return side_end(&s_side[0], p); }

/* ---- the presenter's ---- */

void pres_terrain_prepare(const TerrainLevel *lv, uint32_t textures, int level, int tick, int on) {
  const uint8_t *const table = sector_table(lv);
  TerrainLevelMesh *const l = &s_lm[s_lm_cur];
  Side *const d = &s_side[1];
  uint32_t sig[8];
  d->l = NULL;
  if (on == 2) /* a list that is only compared: no renderer will place it */
    __atomic_store_n(&d->done, d->id, __ATOMIC_RELEASE);
  if (!on || !g_terrain_exact || !table || !texture_table(lv, textures) || !lv->count || lv->count > TERRAIN_SECTORS ||
      !l->serial || s_lv.refused || __atomic_load_n(&l->state, __ATOMIC_ACQUIRE) != TERRAIN_READY || side_holds(d))
    return;
  /* the mesh is this level's, and the next draw won't find another moment */
  level_sig(lv, table, textures, level, sig);
  if (memcmp(sig, s_lv.sig, sizeof sig) || tick < s_lv.tick || tick > s_lv.tick + JUMP)
    return;
  d->l = l;
  d->lv = *lv;
  d->textures = textures;
  memcpy(d->moved, l->moved, sizeof d->moved);
  memcpy(d->cpu, l->cpu, sizeof d->cpu);
}

TerrainPacket *pres_terrain_frame(int *claim) {
  Side *const d = &s_side[1];
  *claim = 0;
  if (!d->l)
    return NULL;
  *claim = 1;
  g_pres_terrain_stats.frames++;
  return side_begin(d, d->l, texture_table(&d->lv, d->textures));
}

void pres_terrain_sector_moved(uint32_t s, uint32_t anims) { sector_wrote(s_side[1].moved, s, anims); }

int pres_terrain_claim(TerrainPacket *p, const TerrainLevel *lv, uint32_t at, uint32_t s, int lp, int32_t depth,
                       uint32_t *reach) {
  Side *const d = &s_side[1];
  return side_claim(d, p, lv, at, s, lp, depth, reach, d->cpu, d->moved);
}

uint32_t pres_terrain_frame_end(TerrainPacket *p) { return side_end(&s_side[1], p); }

/* ---- the renderer's ---- */

TerrainPacket *terrain_packet(uint32_t id) {
  TerrainPacket *const p = &s_side[(id & TERRAIN_ID_PRES) != 0].packet[id % PACKETS];
  return id && __atomic_load_n(&p->id, __ATOMIC_ACQUIRE) == id ? p : NULL;
}

void terrain_mesh_taken(TerrainLevelMesh *l, uint32_t serial, int state) {
  __atomic_store_n(&l->state, state, __ATOMIC_RELEASE);
  __atomic_store_n(&s_taken, serial, __ATOMIC_RELEASE);
}

TerrainPool g_terrain_pool[TERRAIN_POOLS];
/* the pool being filled, and what is in it */
static struct {
  int k;
  uint32_t serial;
  const void *marks;
  struct {
    uint64_t ver;
    uint16_t first, first_run;
    uint8_t in;
  } at[2][TERRAIN_SECTORS];
} s_in;

int terrain_pools(void) {
  int k;
  for (k = 0; k < TERRAIN_POOLS; k++) {
    TerrainPool *const o = &g_terrain_pool[k];
    if (!o->hp && !(o->hp = malloc(TERRAIN_POOL_HP * sizeof *o->hp + TERRAIN_POOL_LP * sizeof *o->lp)))
      return 0;
    if (!o->lp)
      o->lp = (TerrainLpVertex *)(void *)(o->hp + TERRAIN_POOL_HP);
  }
  return 1;
}

static void pool_next(const TerrainLevelMesh *l, uint32_t swaps, const TerrainPoolOps *ops, TerrainStats *st) {
  TerrainPool *o;
  s_in.k = (s_in.k + 1) % TERRAIN_POOLS;
  o = &g_terrain_pool[s_in.k];
  if (o->gen && swaps - o->used < TERRAIN_FENCE && !MUTANT(MUT_FENCE)) {
    st->busy++;
    if (ops && ops->busy)
      ops->busy(s_in.k);
  }
  o->nhp = o->nlp = o->nrun = 0;
  o->gen++;
  st->fills++;
  s_in.serial = l->serial;
  s_in.marks = l->marks;
  memset(s_in.at, 0, sizeof s_in.at);
}

static int pool_has(const TerrainMoved *m) {
  return s_in.at[m->lp][m->s].in && (s_in.at[m->lp][m->s].ver == m->ver || MUTANT(MUT_STALE));
}

/* Sector m->s into the pool being filled */
static void pool_put(const TerrainPacket *p, const TerrainMoved *m, const TerrainPoolOps *ops) {
  const TerrainLevelMesh *const l = p->mesh;
  const TerrainSector *const s = &l->m.sec[m->s];
  TerrainPool *const o = &g_terrain_pool[s_in.k];
  const uint32_t n = m->n, first = m->lp ? o->nlp : o->nhp;
  uint32_t j, k, at = 0;
  if (m->lp) {
    const TerrainLpVertex *const from = m->from;
    for (j = 0; j < m->nrun; j++)
      for (k = 0; k < m->run[j].n; k++, at++) { /* (the pool can be memory that is slow to read) */
        TerrainLpVertex v = from[at];
        v.mark = l->m.lp[s->lp.first + m->run[j].at + k].mark;
        memcpy(&o->lp[first + at], &v, sizeof v);
      }
    o->nlp += n;
  } else {
    memcpy(o->hp + first, m->from, n * sizeof *o->hp);
    o->nhp += n;
  }
  memcpy(o->run + o->nrun, m->run, m->nrun * sizeof *o->run);
  s_in.at[m->lp][m->s].first_run = (uint16_t)o->nrun;
  o->nrun += m->nrun;
  s_in.at[m->lp][m->s].ver = m->ver;
  s_in.at[m->lp][m->s].first = (uint16_t)first;
  s_in.at[m->lp][m->s].in = 1;
  if (n && ops && ops->wrote)
    ops->wrote(s_in.k, m->lp, first, n);
}

void terrain_place(TerrainPacket *p, uint32_t swaps, const TerrainPoolOps *ops) {
  const TerrainLevelMesh *const l = p->mesh;
  Side *const d = &s_side[(p->id & TERRAIN_ID_PRES) != 0];
  TerrainStats *const st = terrain_stats_of(p);
  TerrainPool *o = &g_terrain_pool[s_in.k];
  uint32_t i, sent = 0;
  if (p->nmoved && !terrain_placed(p)) {
    uint32_t hp = 15, lp = 15; /* what is to go in, and the rounding up */
    for (i = 0; i < p->nmoved; i++)
      if (!pool_has(&p->moved[i]))
        *(p->moved[i].lp ? &lp : &hp) += p->moved[i].n;
    if (!o->gen || s_in.serial != l->serial || s_in.marks != l->marks || o->nhp + hp > TERRAIN_POOL_HP ||
        o->nlp + lp > TERRAIN_POOL_LP)
      pool_next(l, swaps, ops, st);
    o = &g_terrain_pool[s_in.k];
    /* a whole number of 64-byte lines: no line a picture on its way reads
     * is written again */
    o->nhp = (o->nhp + 1) & ~1u;
    o->nlp = (o->nlp + 15) & ~15u;
    for (i = 0; i < p->nmoved; i++) {
      TerrainMoved *const m = &p->moved[i];
      if (!pool_has(m)) {
        pool_put(p, m, ops);
        st->sent++;
        sent += m->n * (uint32_t)(m->lp ? sizeof *o->lp : sizeof *o->hp);
      }
      m->first = s_in.at[m->lp][m->s].first;
      m->first_run = s_in.at[m->lp][m->s].first_run;
    }
    o->used = swaps;
    p->pool = (uint8_t)s_in.k;
    p->pool_gen = o->gen;
    st->sent_bytes += sent;
    if (sent > st->sent_max)
      st->sent_max = sent;
  }
  __atomic_store_n(&d->done, p->id & (TERRAIN_ID_PRES - 1), __ATOMIC_RELEASE);
}

int terrain_placed(const TerrainPacket *p) {
  return !p->nmoved || (p->pool_gen && g_terrain_pool[p->pool].gen == p->pool_gen);
}

int terrain_marks(const TerrainPacket *p) {
  const TerrainFill *const fill = p->fill;
  TerrainLevelMesh *const l = p->mesh;
  uint32_t i, k;
  int changed = 0;
  if (!fill || l->marks == fill || MUTANT(MUT_MARKS))
    return 0;
  l->marks = fill;
  for (i = 0; i < l->n.sectors; i++) {
    const TerrainRange r = l->m.sec[i].lp;
    const int any = tf_sector(fill, i);
    for (k = r.first; k < r.first + r.count; k++) {
      const uint8_t mark = any && tf_face(fill, i, l->lp_face[k]) ? 255 : 0;
      changed |= l->m.lp[k].mark != mark;
      l->m.lp[k].mark = mark;
    }
  }
  return changed;
}

int terrain_indices(const TerrainPacket *p, uint16_t *out, uint32_t cap, TerrainRange cls[2][TERRAIN_CLASSES],
                    uint32_t top[2][TERRAIN_CLASSES]) {
  const TerrainMesh *const m = &p->mesh->m;
  uint32_t used = 0, i, j;
  int k, moved;
  for (moved = 0; moved < 2; moved++)
    for (k = 0; k < TERRAIN_CLASSES; k++) {
      const int lp = TERRAIN_CLASS_IS_LP(k);
      cls[moved][k].first = used;
      top[moved][k] = 0;
      for (i = 0; (p->nmoved || !moved) && i < (lp ? p->nlp : p->nhp); i++) {
        const uint32_t n = lp ? p->lp[i] : p->hp[i], at = p->at[lp][n], from = used;
        const TerrainSector *const s = &m->sec[n];
        const TerrainRange r = s->idx[k], v = lp ? s->lp : s->hp;
        const int whole = !(lp && p->lp_only[i]);
        uint32_t last = v.first + v.count - 1;
        if (!r.count || (moved && !at))
          continue;
        if (r.count > cap - used)
          return 0;
        if (!at && whole) {
          memcpy(out + used, m->idx + r.first, r.count * sizeof *out);
          used += r.count;
        } else if (!at) {
          for (j = r.first; j < r.first + r.count; j += 3)
            if (m->lp[m->idx[j]].mark)
              memcpy(out + used, m->idx + j, 3 * sizeof *out), used += 3;
        } else {
          /* its faces, and the runs of those that moved, are both in the
           * mesh's order. A run's vertices lie in the pool from `to` on. */
          const TerrainMoved *const mv = &p->moved[at - 1];
          const TerrainRun *run = g_terrain_pool[p->pool].run + mv->first_run, *const end = run + mv->nrun;
          uint32_t to = mv->first;
          for (j = r.first; j < r.first + r.count; j += 3) {
            const uint32_t q = m->idx[j] - v.first;
            int in;
            while (run < end && q >= (uint32_t)run->at + run->n)
              to += MUTANT(MUT_RUNS) ? 0 : run->n, run++;
            in = run < end && q >= run->at;
            if (in != moved || !(whole || m->lp[m->idx[j]].mark))
              continue;
            memcpy(out + used, m->idx + j, 3 * sizeof *out);
            if (in) {
              const uint32_t by = to - run->at - v.first;
              out[used] = (uint16_t)(out[used] + by);
              out[used + 1] = (uint16_t)(out[used + 1] + by);
              out[used + 2] = (uint16_t)(out[used + 2] + by);
            }
            used += 3;
          }
          if (moved)
            last = mv->first + mv->n - 1u;
        }
        if (used > from && last > top[moved][k])
          top[moved][k] = last;
      }
      cls[moved][k].count = used - cls[moved][k].first;
    }
  return 1;
}

void terrain_views(const TerrainPacket *p, float cx, float cy, float hw, float hh, TerrainView *hp, TerrainView *lp) {
  TerrainCamera c = p->cam;
  /* half a pixel up and left of the exact place, where the renderers draw the
   * CPU's vertices: the vertex cache's dx is from the middle of the GTE's
   * pixel (psx_vcache.h), and they add it to the pixel's corner */
  c.cx = cx + 0.5f, c.cy = cy + 0.5f, c.hw = hw, c.hh = hh;
  if (!p->fill)
    c.lod1 = c.lod;
  terrain_view_set(hp, &c);
  memcpy(c.pos, p->lp_pos, sizeof c.pos);
  terrain_view_set(lp, &c);
  lp->borrow = 4.0f;
}

/* A record's half: uv and CLUT, uv and page. The fogged half names the same
 * picture (#356). */
TerrainTile terrain_tile(const uint32_t rec[2]) {
  const uint32_t a = rec[0], b = rec[1];
  TerrainTile t;
  t.u = a & 0xFF, t.v = a >> 8 & 0xFF;
  t.cx = (a >> 16 & 0x3F) * 16, t.cy = a >> 22 & 0x1FF;
  t.px = (b >> 16 & 0xF) * 64, t.py = (b >> 20 & 1) * 256;
  t.fmt = b >> 23 & 3;
  if (t.fmt > 2)
    t.fmt = 2;
  return t;
}

void terrain_tile_decode(const uint32_t rec[2], const uint16_t *vram, uint8_t *out, size_t row_bytes) {
  const TerrainTile t = terrain_tile(rec);
  const int bits = 4 << t.fmt;
  int x, y;
  for (y = 0; y < 32; y++) {
    const uint16_t *const row = vram + (t.py + ((t.v + y) & 0xFF)) * 1024;
    uint8_t *o = out + (size_t)y * row_bytes;
    for (x = 0; x < 32; x++, o += 4) {
      const int u = (t.u + x) & 0xFF;
      uint32_t c = row[(t.px + (u * bits >> 4)) & 1023];
      if (bits < 16)
        c = vram[t.cy * 1024 + ((t.cx + (int)(c >> (u * bits & 15) & ((1u << bits) - 1))) & 1023)];
      o[0] = (uint8_t)((c & 31) << 3);
      o[1] = (uint8_t)((c >> 5 & 31) << 3);
      o[2] = (uint8_t)((c >> 10 & 31) << 3);
      o[3] = 255;
    }
  }
}

static int meet(int ax, int ay, int aw, int ah, int bx, int by, int bw, int bh) {
  return ax < bx + bw && bx < ax + aw && ay < by + bh && by < ay + ah;
}
int terrain_tile_in(const uint32_t rec[2], int x, int y, int w, int h) {
  const TerrainTile t = terrain_tile(rec);
  const int bits = 4 << t.fmt;
  /* (a tile over its page's edge wraps in it: the whole page, then) */
  const int over = t.u > 224 || t.v > 224;
  if (meet(x, y, w, h, over ? t.px : t.px + (t.u * bits >> 4), over ? t.py : t.py + t.v,
           over ? 16 * bits : 2 * bits + 1, over ? 256 : 32))
    return 1;
  return bits < 16 && meet(x, y, w, h, t.cx, t.cy, 1 << bits, 1);
}

static void tile_dirty(TerrainTiles *t, uint32_t k) {
  t->dirty[k] = 1;
  t->ver[k]++;
}

void terrain_tiles_new(TerrainTiles *t, const TerrainLevelMesh *l) {
  uint32_t k;
  t->n = l->tiles;
  memset(t->dirty, 0, sizeof t->dirty);
  memset(t->rec, 0, sizeof t->rec);
  for (k = 0; k < t->n; k++)
    if (l->used[k])
      tile_dirty(t, k);
}

void terrain_tiles_vram(TerrainTiles *t, int x, int y, int w, int h) {
  uint32_t k;
  for (k = 0; k < t->n; k++)
    if (!t->dirty[k] && terrain_tile_in(t->rec[k], x, y, w, h))
      tile_dirty(t, k);
}

uint32_t terrain_tiles_packet(TerrainTiles *t, const TerrainPacket *p) {
  const uint8_t *const used = p->mesh->used;
  uint32_t k, n = 0;
  for (k = 0; k < t->n; k++) {
    if (!used[k]) {
      t->dirty[k] = 0; /* (no face to show it) */
      continue;
    }
    if (memcmp(t->rec[k], p->tex[k], sizeof t->rec[k]) && !MUTANT(MUT_RECORD)) {
      memcpy(t->rec[k], p->tex[k], sizeof t->rec[k]);
      tile_dirty(t, k);
    }
    n += t->dirty[k];
  }
  return n;
}

/* ---- the log ---- */

uint32_t terrain_stats_draw(const TerrainPacket *p, TerrainRange cls[2][TERRAIN_CLASSES],
                            uint32_t top[2][TERRAIN_CLASSES]) {
  const TerrainSector *const sec = p->mesh->m.sec;
  TerrainStats *const s = terrain_stats_of(p);
  uint32_t draws = 0, indices = 0, verts = 0, copies = 0, i;
  int k, moved;
  for (moved = 0; moved < 2; moved++)
    for (k = 0; k < TERRAIN_CLASSES; k++)
      if (cls[moved][k].count) {
        draws++;
        indices += cls[moved][k].count;
        copies += (top[moved][k] + 1) * TERRAIN_ATTRIBS *
                  (uint32_t)(TERRAIN_CLASS_IS_LP(k) ? sizeof(TerrainLpVertex) : sizeof(TerrainHpVertex));
      }
  for (i = 0; i < p->nhp; i++)
    verts += sec[p->hp[i]].hp.count;
  for (i = 0; i < p->nlp; i++)
    verts += sec[p->lp[i]].lp.count;
  s->draws += draws;
  s->indices += indices;
  s->verts += verts;
#define MOST(m, v) (s->m = s->m > (v) ? s->m : (v))
  MOST(draws_max, draws);
  MOST(index_max, indices);
  MOST(verts_max, verts);
  MOST(copies_max, copies / 1024);
#undef MOST
  return draws;
}

void terrain_stats_line(int pres, char *out, size_t len) {
  TerrainStats *const s = pres ? &g_pres_terrain_stats : &g_terrain_stats;
  const uint32_t f = s->frames ? s->frames : 1, d = s->packets ? s->packets : 1;
  int n = 0;
  *out = 0;
  if (pres && !s->frames && !s->packets)
    return;
  if (!pres) {
    const TerrainLevelMesh *const l = &s_lm[s_lm_cur];
    uint32_t cpu = 0, moved = 0, i;
    for (i = 0; i < l->n.sectors; i++)
      cpu += l->cpu[i], moved += (l->moved[0][i] | l->moved[1][i]) != 0;
    n = snprintf(out, len,
                 "terrain1: mesh %u, %u KB (HP %u LP %u vertices, %u indices), %u of %u sectors the CPU's, %u have moved; "
                 "built %u refused %u taken %u; ",
                 (unsigned)l->serial, (unsigned)(l->bytes / 1024), (unsigned)l->n.hp_verts, (unsigned)l->n.lp_verts,
                 (unsigned)l->n.indices, (unsigned)cpu, (unsigned)l->n.sectors, (unsigned)moved, (unsigned)s->builds,
                 (unsigned)s->refused, (unsigned)s->uploads);
  } else {
    n = snprintf(out, len, "terrain1 in-between: ");
  }
  if (n < 0 || (size_t)n >= len)
    return;
#define PER(v, by) (unsigned)((v) / (by)), (unsigned)((uint64_t)(v) * 100 / (by) % 100)
  snprintf(out + n, len - (size_t)n,
           "a list: HP %u LP %u sectors, %u with no loop, %u.%02u moved, %u.%02u decoded, %u close, %u.%02u the level's, "
           "%u.%02u no room, %u faces skipped; a picture: %u.%02u draws (most %u), %u indices (most %u), %u vertices "
           "(most %u), copies at most %u KB; sent: %u.%02u sectors, %u bytes (most %u), %u.%02u textures, %u bytes; pools "
           "%u, in use %u; lists %u, waited %u, packets %u, lost %u",
           (unsigned)(s->hp_sectors / f), (unsigned)(s->lp_sectors / f), (unsigned)(s->whole / f), PER(s->moved, f),
           PER(s->decoded, f), (unsigned)(s->cpu_close / f), PER(s->cpu_level, f), PER(s->cpu_room, f),
           (unsigned)(s->faces / f), PER(s->draws, d), (unsigned)s->draws_max, (unsigned)(s->indices / d),
           (unsigned)s->index_max, (unsigned)(s->verts / d), (unsigned)s->verts_max, (unsigned)s->copies_max,
           PER(s->sent, d), (unsigned)(s->sent_bytes / d), (unsigned)s->sent_max, PER(s->tiles, d),
           (unsigned)(s->tile_bytes / d), (unsigned)s->fills, (unsigned)s->busy, (unsigned)s->frames,
           (unsigned)s->waited, (unsigned)s->packets, (unsigned)s->lost);
#undef PER
  memset(s, 0, offsetof(TerrainStats, builds));
}
