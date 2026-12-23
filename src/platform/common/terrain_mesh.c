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

enum { MUT_WINDING = 1, MUT_BIAS, MUT_COLOUR, MUT_CENTRE, MUT_ROTATION, MUT_BOUNDS, MUT_CUT, MUT_MARKS };
#if TERRAIN_TEST
extern int g_terrain_mutant;
#define MUTANT(m) (g_terrain_mutant == (m))
#else
#define MUTANT(m) 0
#endif

_Static_assert(sizeof(TerrainHpVertex) == 32, "the HP vertex's layout");
_Static_assert(sizeof(TerrainLpVertex) == 24, "the LP vertex's layout");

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

/* 1 if sector i lies in the block and its parts have the sizes it says. */
static int sector_open(const TerrainLevel *lv, const uint8_t *table, uint32_t i, Sector *s) {
  const uint32_t at = rd32(table + i * 4);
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
   * of cull >> 7. It also drops a face up to 0x20 slots further out when all
   * its corners are too near, which one centroid can't tell: those are drawn
   * here too, under the HP that is there. */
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

void terrain_vs_lp(const TerrainView *v, const TerrainLpVertex *in, TerrainVsOut *o) {
  const float zc = place(v, in->pos, in->centre, o->pos);
  float slot;
  int a;
  /* the LP's own units are four times as coarse, so its cut corners lose four
   * times as much */
  o->zsum = zc * 4.0f - 8.0f;
  slot = o->zsum * (1.0f / 128.0f);
  o->slot = slot + (float)in->bias * 8.0f + 64.0f;
  o->keep = step(v->lp_near + (v->lp_near1 - v->lp_near) * ((float)in->mark * UNORM),
                 slot + (float)in->near_bias * 8.0f) * (1.0f - step(v->lp_far, slot));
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

/* ---- terrain_gpu=1: the level's mesh and the frame's claim (#357) ---- */

TerrainStats g_terrain_stats;
int g_terrain_exact;

/* Two meshes: the level's, and the one before it until the renderer has let
 * go of it. The renderer's log of draws (the pause screen's replay) checks a
 * packet's serial against the mesh's. */
static TerrainLevelMesh s_lm[2];
static int s_lm_cur;
static uint32_t s_serial, s_taken; /* s_taken: the renderer's */
static struct {
  uint32_t sig[8];
  int tick, refused;
  uint32_t roll;       /* the next sector whose data is checked */
  uint32_t lost, hold; /* packets the renderer lost, and the frames without a claim that follow */
} s_lv;

enum { PACKETS = 16, ROLL = 6, HOLD = 60 };
static TerrainPacket s_packet[PACKETS];
static uint32_t s_packet_id;

/* A sector's words but its animations' (SEC_ANIMS, which step) */
static uint32_t sector_sum(const TerrainLevel *lv, const uint8_t *table, uint32_t i) {
  Sector s;
  const uint8_t *p, *end;
  uint32_t h = 0x811C9DC5u, k;
  if (!sector_open(lv, table, i, &s))
    return 0;
  for (k = 0; k < SEC_WORDS - 1; k++)
    h = (h ^ s.w[k]) * 0x01000193u;
  end = s.hv + (s.nhv + s.nhc * 2 + (s.w[5] >> 16 & 0xFF) * 4) * 4;
  for (p = s.lv; p != end; p += 4) {
    uint32_t w;
    memcpy(&w, p, 4);
    h = (h ^ w) * 0x01000193u;
  }
  return h;
}

static void mesh_free(TerrainLevelMesh *l) {
  free(l->m.hp); /* one block */
  memset(l, 0, sizeof *l);
}

/* the farthest vertex from the sector's centre, in the sphere's units: the
 * stored radius isn't trusted to hold them all */
static uint16_t sector_reach(const TerrainMesh *m, const TerrainSector *s) {
  float most = 0, r = 1;
  uint32_t k;
  int a, lod;
  for (lod = 0; lod < 2; lod++)
    for (k = 0; k < (lod ? s->lp.count : s->hp.count); k++) {
      const float *const p = lod ? m->lp[s->lp.first + k].pos : m->hp[s->hp.first + k].pos;
      float d = 0;
      for (a = 0; a < 3; a++) {
        const float e = p[a] * 0.25f - (float)s->sphere[a];
        d += e * e;
      }
      if (d > most)
        most = d;
    }
  while (r * r < most) /* (no libm: a few dozen steps, once a level) */
    r = r + r < 65535.0f && r * r * 4 <= most ? r + r : r + 16;
  r += 1;
  return r > 65535.0f ? 65535 : (uint16_t)r > s->radius ? (uint16_t)r : s->radius;
}

static int mesh_build(const TerrainLevel *lv, const uint8_t *tex, TerrainLevelMesh *l) {
  const uint8_t *const table = sector_table(lv);
  TerrainCounts *const n = &l->n;
  size_t hp, lp, idx, sec;
  uint32_t i, j, k;
  uint8_t *b;
  if (!table || !lv->count || lv->count > TERRAIN_SECTORS || terrain_mesh_count(lv, n) != TERRAIN_OK ||
      n->bad == n->sectors || !(n->hp_verts + n->lp_verts))
    return 0;
  hp = n->hp_verts * sizeof *l->m.hp;
  lp = n->lp_verts * sizeof *l->m.lp;
  sec = n->sectors * sizeof *l->m.sec;
  idx = (n->indices * sizeof *l->m.idx + 3) & ~(size_t)3;
  l->bytes = hp + lp + sec + idx + n->semi + n->lp_verts;
  b = malloc(l->bytes);
  if (!b)
    return 0;
  l->m.hp = (void *)b;
  l->m.lp = (void *)(b + hp);
  l->m.sec = (void *)(b + hp + lp);
  l->m.idx = (void *)(b + hp + lp + sec);
  l->m.semi = b + hp + lp + sec + idx;
  l->lp_face = l->m.semi + n->semi;
  if (terrain_mesh_build(lv, n, &l->m) != TERRAIN_OK) {
    mesh_free(l);
    return 0;
  }
  l->tiles = lv->tiles;
  memcpy(l->tex, tex, lv->tiles * sizeof l->tex[0]);
  for (i = 0; i < n->sectors; i++) {
    const TerrainSector *const o = &l->m.sec[i];
    uint32_t v = o->lp.first;
    Sector s;
    Face f;
    l->cpu[i] = (o->flags & TERRAIN_SEC_BAD) != 0;
    if (l->cpu[i])
      continue;
    l->sum[i] = sector_sum(lv, table, i);
    l->reach[i] = sector_reach(&l->m, o);
    (void)sector_open(lv, table, i, &s);
    for (j = 0; j < s.nlp; j++) {
      (void)lp_face(&s, j, &f);
      for (k = 0; f.cls >= 0 && k < (uint32_t)f.n; k++)
        l->lp_face[v++] = (uint8_t)j;
    }
  }
  return 1;
}

/* A texture's record has changed (it scrolls, or shows another picture): the
 * sectors that use it are the CPU's. */
static void tile_to_cpu(TerrainLevelMesh *l, uint32_t tile) {
  uint32_t i, k;
  l->tile_cpu[tile] = 1;
  for (i = 0; i < l->n.sectors; i++) {
    const TerrainSector *const s = &l->m.sec[i];
    for (k = 0; !l->cpu[i] && k < s->idx[TERRAIN_HP_TEX].count + s->idx[TERRAIN_HP_TEX_2S].count; k += 3) {
      const uint32_t a = s->idx[TERRAIN_HP_TEX].count;
      const uint16_t v = l->m.idx[k < a ? s->idx[TERRAIN_HP_TEX].first + k : s->idx[TERRAIN_HP_TEX_2S].first + k - a];
      l->cpu[i] = l->m.hp[v].tile == tile;
    }
  }
}

void terrain_sector_cpu(uint32_t s) {
  if (s < TERRAIN_SECTORS)
    s_lm[s_lm_cur].cpu[s] = 1;
}

TerrainPacket *terrain_frame(const TerrainLevel *lv, uint32_t textures, int level, int tick, int *claim) {
  const uint8_t *const table = sector_table(lv);
  const uint8_t *const tex = lv->tiles <= TERRAIN_TILES ? span(lv, textures, lv->tiles * 16) : NULL;
  TerrainLevelMesh *l = &s_lm[s_lm_cur], *const o = &s_lm[s_lm_cur ^ 1];
  const uint32_t taken = __atomic_load_n(&s_taken, __ATOMIC_ACQUIRE);
  TerrainPacket *p;
  uint32_t sig[8], k;
  int state;
  *claim = 0;
  if (!g_terrain_exact || !table || !tex || !lv->count || lv->count > TERRAIN_SECTORS)
    return NULL;
  if (o->serial && l->serial && taken == l->serial)
    mesh_free(o); /* the level before's */
  sig[0] = (uint32_t)level, sig[1] = lv->sectors, sig[2] = lv->count, sig[3] = lv->tiles, sig[4] = textures;
  sig[5] = rd32(table), sig[6] = rd32(table + (lv->count - 1) * 4), sig[7] = lv->addr;
  if (memcmp(sig, s_lv.sig, sizeof sig) || tick < s_lv.tick) {
    if (o->serial)
      return NULL; /* the renderer hasn't come to the last one yet */
    mesh_free(o);
    memcpy(s_lv.sig, sig, sizeof sig);
    s_lv.roll = 0;
    s_lv.refused = !mesh_build(lv, tex, o);
    if (s_lv.refused) {
      g_terrain_stats.refused++;
    } else {
      o->serial = ++s_serial;
      s_lm_cur ^= 1;
      l = o;
      g_terrain_stats.builds++;
    }
  }
  s_lv.tick = tick;
  if (s_lv.refused)
    return NULL;
  for (k = 0; k < l->tiles; k++)
    if (!l->tile_cpu[k] && memcmp(l->tex[k], tex + k * 16, 16))
      tile_to_cpu(l, k);
  for (k = 0; k < ROLL; k++) {
    const uint32_t i = s_lv.roll;
    if (!l->cpu[i] && sector_sum(lv, table, i) != l->sum[i])
      l->cpu[i] = 1;
    s_lv.roll = i + 1 < l->n.sectors ? i + 1 : 0;
  }
  state = __atomic_load_n(&l->state, __ATOMIC_ACQUIRE);
  if (state == TERRAIN_FAILED)
    return NULL;
  k = __atomic_load_n(&g_terrain_stats.lost, __ATOMIC_RELAXED);
  if (k != s_lv.lost)
    s_lv.lost = k, s_lv.hold = HOLD;
  if (s_lv.hold) {
    s_lv.hold--;
    return NULL;
  }
  p = &s_packet[(s_packet_id + 1) % PACKETS];
  __atomic_store_n(&p->id, 0, __ATOMIC_RELEASE);
  p->serial = l->serial;
  p->mesh = l;
  p->fill = NULL;
  p->nhp = p->nlp = 0;
  *claim = state == TERRAIN_READY;
  if (*claim)
    g_terrain_stats.frames++;
  else
    g_terrain_stats.waited++;
  return p;
}

uint32_t terrain_frame_end(TerrainPacket *p) {
  s_packet_id = (s_packet_id + 1) & 0xFFFFFF;
  if (!s_packet_id)
    s_packet_id = PACKETS; /* 0 is none; the ring's place stays the same */
  g_terrain_stats.hp_sectors += p->nhp;
  g_terrain_stats.lp_sectors += p->nlp;
  __atomic_store_n(&p->id, s_packet_id, __ATOMIC_RELEASE);
  return s_packet_id;
}

const TerrainPacket *terrain_packet(uint32_t id) {
  const TerrainPacket *const p = &s_packet[id % PACKETS];
  return id && __atomic_load_n(&p->id, __ATOMIC_ACQUIRE) == id ? p : NULL;
}

void terrain_mesh_taken(TerrainLevelMesh *l, uint32_t serial, int state) {
  __atomic_store_n(&l->state, state, __ATOMIC_RELEASE);
  __atomic_store_n(&s_taken, serial, __ATOMIC_RELEASE);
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

int terrain_indices(const TerrainPacket *p, uint16_t *out, uint32_t cap, TerrainRange cls[TERRAIN_CLASSES],
                    uint32_t top[TERRAIN_CLASSES]) {
  const TerrainMesh *const m = &p->mesh->m;
  uint32_t used = 0, i, j;
  int k;
  for (k = 0; k < TERRAIN_CLASSES; k++) {
    const int lp = TERRAIN_CLASS_IS_LP(k);
    cls[k].first = used;
    top[k] = 0;
    for (i = 0; i < (lp ? p->nlp : p->nhp); i++) {
      const TerrainSector *const s = &m->sec[lp ? p->lp[i] : p->hp[i]];
      const TerrainRange r = s->idx[k], v = lp ? s->lp : s->hp;
      if (!r.count)
        continue;
      if (r.count > cap - used)
        return 0;
      if (lp && p->lp_only[i]) {
        for (j = r.first; j < r.first + r.count; j += 3)
          if (m->lp[m->idx[j]].mark)
            memcpy(out + used, m->idx + j, 3 * sizeof *out), used += 3;
      } else {
        memcpy(out + used, m->idx + r.first, r.count * sizeof *out);
        used += r.count;
      }
      if (v.first + v.count > top[k] + 1)
        top[k] = v.first + v.count - 1;
    }
    cls[k].count = used - cls[k].first;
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

/* A record: uv and CLUT, uv and page. The second half is the unfogged one's;
 * both name one picture (#356). */
TerrainTile terrain_tile(const TerrainLevelMesh *l, uint32_t tile) {
  const uint32_t a = l->tex[tile][2], b = l->tex[tile][3];
  TerrainTile t;
  t.u = a & 0xFF, t.v = a >> 8 & 0xFF;
  t.cx = (a >> 16 & 0x3F) * 16, t.cy = a >> 22 & 0x1FF;
  t.px = (b >> 16 & 0xF) * 64, t.py = (b >> 20 & 1) * 256;
  t.fmt = b >> 23 & 3;
  if (t.fmt > 2)
    t.fmt = 2;
  return t;
}

void terrain_tile_decode(const TerrainLevelMesh *l, uint32_t tile, const uint16_t *vram, uint8_t *out,
                         size_t row_bytes) {
  const TerrainTile t = terrain_tile(l, tile);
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
int terrain_tile_in(const TerrainLevelMesh *l, uint32_t tile, int x, int y, int w, int h) {
  const TerrainTile t = terrain_tile(l, tile);
  const int bits = 4 << t.fmt;
  /* (a tile over its page's edge wraps in it: the whole page, then) */
  const int over = t.u > 224 || t.v > 224;
  if (meet(x, y, w, h, over ? t.px : t.px + (t.u * bits >> 4), over ? t.py : t.py + t.v,
           over ? 16 * bits : 2 * bits + 1, over ? 256 : 32))
    return 1;
  return bits < 16 && meet(x, y, w, h, t.cx, t.cy, 1 << bits, 1);
}

void terrain_stats_draw(uint32_t draws, uint32_t indices, uint32_t verts, uint32_t copies) {
  TerrainStats *const s = &g_terrain_stats;
  s->draws += draws;
  s->indices += indices;
  s->verts += verts;
#define MOST(m, v) (s->m = s->m > (v) ? s->m : (v))
  MOST(draws_max, draws);
  MOST(index_max, indices);
  MOST(verts_max, verts);
  MOST(copies_max, copies / 1024);
#undef MOST
}

void terrain_stats_line(char *out, size_t len) {
  TerrainStats *const s = &g_terrain_stats;
  const TerrainLevelMesh *const l = &s_lm[s_lm_cur];
  const uint32_t f = s->frames ? s->frames : 1, d = s->packets ? s->packets : 1;
  uint32_t cpu = 0, i;
  for (i = 0; i < l->n.sectors; i++)
    cpu += l->cpu[i];
  snprintf(out, len,
           "terrain1: mesh %u, %u KB (HP %u LP %u vertices, %u indices), %u of %u sectors the CPU's; built %u refused %u "
           "taken %u tiles %u; a list: HP %u LP %u sectors, %u with no loop, %u close, %u the level's, %u faces "
           "skipped; a picture: %u.%02u draws (most %u), %u indices (most %u), %u vertices (most %u), copies at most "
           "%u KB; lists %u, waited %u, packets %u, lost %u",
           (unsigned)l->serial, (unsigned)(l->bytes / 1024), (unsigned)l->n.hp_verts, (unsigned)l->n.lp_verts,
           (unsigned)l->n.indices, (unsigned)cpu, (unsigned)l->n.sectors, (unsigned)s->builds, (unsigned)s->refused,
           (unsigned)s->uploads, (unsigned)s->tiles, (unsigned)(s->hp_sectors / f), (unsigned)(s->lp_sectors / f),
           (unsigned)(s->whole / f), (unsigned)(s->cpu_close / f), (unsigned)(s->cpu_level / f), (unsigned)(s->faces / f),
           (unsigned)(s->draws / d), (unsigned)((uint64_t)s->draws * 100 / d % 100), (unsigned)s->draws_max,
           (unsigned)(s->indices / d), (unsigned)s->index_max, (unsigned)(s->verts / d), (unsigned)s->verts_max,
           (unsigned)s->copies_max, (unsigned)s->frames, (unsigned)s->waited, (unsigned)s->packets, (unsigned)s->lost);
  s->frames = s->waited = s->hp_sectors = s->lp_sectors = s->whole = s->cpu_close = s->cpu_level = s->faces = 0;
  s->packets = s->draws = s->indices = s->verts = s->verts_max = s->copies_max = s->index_max = s->draws_max = 0;
}
