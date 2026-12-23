/* The level's terrain as GPU buffers, and the vertex stage in C (psx_terrain.h,
 * #356). Written from func_800258F0 (src/game/env_hand.c), which draws the
 * same data on the CPU: the names in brackets below are its functions.
 * tests/terrain checks every number here against it.
 *
 * The tests' builds (TERRAIN_TEST) can put one deliberate error in
 * (g_terrain_mutant), which the checks must catch. */
#include "psx_terrain.h"

#include <string.h>

enum { MUT_WINDING = 1, MUT_BIAS, MUT_COLOUR, MUT_CENTRE, MUT_ROTATION, MUT_BOUNDS, MUT_CUT };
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
    o->pad = 0;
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
  v->key_mul = 2.0f / 2048.0f;
  v->key_add = -1.0f;
  v->hp_near = TERRAIN_CUT - TERRAIN_BAND_SLACK;
  v->hp_far = (float)c->lod;
  /* DrawLowSectors' limits, whole slots there: past (lod >> 7) - 0x40, short
   * of cull >> 7. It also drops a face up to 0x20 slots further out when all
   * its corners are too near, which one centroid can't tell: those are drawn
   * here too, under the HP that is there. */
  v->lp_near = (float)((c->lod >> 7) - 0x3F) - 0.125f;
  v->lp_far = (float)(c->cull >> 7) + 0.125f;
  v->fade = (float)c->lod * 0.25f;
  v->fog = 16.0f / 31.0f;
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
  clip[0] = dot3(v->rx, d);
  clip[1] = dot3(v->ry, d);
  clip[3] = dot3(v->rw, d);
  return dot3(v->rw, e);
}

/* The depth from the slot, and a face not drawn out of the picture. */
static void finish(const TerrainView *v, TerrainVsOut *o) {
  const float drop = 1.0f - o->keep;
  o->pos[2] = (o->slot * v->key_mul + v->key_add) * o->pos[3];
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
  r = o->row * (1.0f / 15.0f);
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
  o->keep = step(v->lp_near, slot + (float)in->near_bias * 8.0f) * (1.0f - step(v->lp_far, slot));
  o->row = 0.0f;
  for (a = 0; a < 3; a++) {
    o->rgb[a] = (float)in->c[a] * UNORM;
    o->a[a] = o->b[a] = 0.0f;
  }
  o->uv[0] = o->uv[1] = 0.0f;
  finish(v, o);
}
