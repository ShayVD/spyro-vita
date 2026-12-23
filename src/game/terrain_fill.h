/* The land that exists only in a sector's low-poly model (#354).
 *
 * With a longer draw distance func_800258F0 (env_hand.c) draws a sector's
 * high-poly faces (HP) farther out and drops its low-poly ones (LP) there,
 * taking the first to stand where the second did. Some land has no HP at all:
 * in Stone Hill 71 of 239 sectors have none, and others' HP doesn't reach
 * over all their LP. That land vanished, and the sky's backdrop showed.
 *
 * So each LP face is marked here when no HP face of any sector lies over it,
 * and a marked face keeps the original's distance (1x) whatever the scale.
 * The marks depend on the level's data alone, not on the camera or the
 * renderer: env_hand.c reads them, and so can a renderer that draws the same
 * faces on the GPU (docs/terrain-gpu.md; its LP vertex has a spare byte).
 *
 * How a face is tested: ten points spread over each of its triangles. A point
 * is covered when an HP triangle lies over or under it, along the axis the LP
 * triangle faces most, no farther than TF_GAP (or a tenth of the face's size,
 * whichever is more; the LP is a coarse copy). A face with TF_OPEN_NUM /
 * TF_OPEN_DEN of its points or more uncovered is marked. Whole numbers
 * throughout, so every target marks the same faces.
 *
 * A marked face may still lie partly over HP land. It stays in its own
 * ordering-table slot, 64 behind the HP's, so the HP covers it there.
 *
 * Everything is static: lod.c builds the marks (port_lod_draw_begin), and
 * tests/lod/test_terrain_fill.c compiles its own copy. */
#ifndef SPYRO_TERRAIN_FILL_H
#define SPYRO_TERRAIN_FILL_H

#include <stdint.h>
#include <string.h>

/* A level has at most 255 sectors (the occlusion lists name them in a byte,
 * 0xFF ending the list), a sector 255 faces. The largest level on the disc
 * has 4,113 LP faces (tests/lod terrain_fill_levels prints it); a level over
 * TF_FACES gets no marks past them. */
enum { TF_SECTORS = 255, TF_FACES = 8192 };
enum { TF_GAP = 32 }; /* in the LP vertices' units of 16: 512 in the world */
enum { TF_OPEN_NUM = 1, TF_OPEN_DEN = 4 };

/* The tests' builds can put one deliberate error in, which they must catch. */
enum { TF_MUT_GAP = 1, TF_MUT_OWN, TF_MUT_AXIS, TF_MUT_CORNER, TF_MUT_ROW, TF_MUT_ROW_END, /* here */
       TF_MUT_VERTEX, TF_MUT_ALL, TF_MUT_NEAR, TF_MUT_BOTH }; /* env_hand.c */
#if TERRAIN_FILL_TEST
extern int g_tf_mutant;
#define TF_MUTANT(m) (g_tf_mutant == (m))
#else
#define TF_MUTANT(m) 0
#endif

typedef struct {
  uint16_t n;                     /* sectors done */
  uint16_t first[TF_SECTORS + 1]; /* each sector's first face, in keep */
  uint8_t keep[TF_FACES / 8 + 4]; /* a bit a face: 1 marked (4 spare: tf_row reads by fives) */
  uint8_t any[(TF_SECTORS + 8) / 8]; /* a bit a sector: 1, it has a marked face */
} __attribute__((aligned(64))) TerrainFill; /* (lod.c's handle counts in 64s) */

static inline int tf_sector(const TerrainFill *t, uint32_t sec) {
  return sec < t->n && (t->any[sec >> 3] >> (sec & 7) & 1);
}
/* face: its number in the sector's LP list */
static inline int tf_face(const TerrainFill *t, uint32_t sec, uint32_t face) {
  const uint32_t at = t->first[sec] + face; /* sec: one tf_sector took */
  return at < t->first[sec + 1] && (t->keep[at >> 3] >> (at & 7) & 1);
}
/* All of a sector's marks at once (#368): face f's is bit f & 31 of
 * row[f >> 5]. faces: how many the sector has; none past them is marked. */
static inline void tf_row(const TerrainFill *t, uint32_t sec, uint32_t faces, uint32_t row[8]) {
  const uint32_t at = t->first[sec], n = t->first[sec + 1] - at, in = at & 7;
  const uint8_t *k = &t->keep[at >> 3];
  uint32_t i;
  if (faces > n)
    faces = n;
  for (i = 0; i < 8; i++, k += 4) {
    const uint32_t left = faces > i * 32 ? faces - i * 32 : 0;
    row[i] = 0;
    if (!left)
      continue;
    row[i] = (k[0] | (uint32_t)k[1] << 8 | (uint32_t)k[2] << 16 | (uint32_t)k[3] << 24) >> (TF_MUTANT(TF_MUT_ROW) ? 0 : in);
    if (in)
      row[i] |= (uint32_t)k[4] << (32 - in);
    if (left < 32 && !TF_MUTANT(TF_MUT_ROW_END))
      row[i] &= (1u << left) - 1;
  }
}

/* This draw's marks: NULL at 1x (nothing is dropped early there), in a fog
 * level (always 1x) and until they are built. lod.c; the presenter's build has
 * its own, over the same marks. */
#if RENDER_PRES
#define port_terrain_fill pres_terrain_fill
#endif
const TerrainFill *port_terrain_fill(void);

/* What the low-poly pass does with them, counted (#368): only where a build
 * says TF_COUNT (tests/lod), nothing anywhere else. The only_ ones are of
 * the sectors listed for their marked faces alone, and part of the others. */
#ifdef TF_COUNT
typedef struct {
  unsigned draws, sectors, verts, faces, prims;
  unsigned only_sectors, only_verts, only_faces, only_prims;
} TfCount;
extern TfCount g_tf_count;
#define TF_ADD(field, n) (g_tf_count.field += (unsigned)(n))
#else
#define TF_ADD(field, n) ((void)0)
#endif

#ifdef TERRAIN_FILL_BUILD
/* n words at a game address, or NULL outside the level's memory */
typedef const uint32_t *(*TfWords)(uint32_t addr, uint32_t n);

/* a sector, as env_hand.c reads it (SEC_*). Units of 16, the LP vertices'. */
typedef struct {
  const uint32_t *lv, *lp, *hv, *hp; /* vertices and faces */
  uint32_t nlv, nlp, nhv, nhp;
  int32_t o[3]; /* origin */
} TfSector;

typedef struct {
  int32_t lo[3], hi[3];
} TfBox;

/* The build's working memory: static in lod.c, too large for a stack. */
typedef struct {
  int32_t v[64][3]; /* the sector's LP vertices */
  int32_t h[256][3]; /* another's HP ones */
  uint8_t past[256];
  TfBox box[255];
  int32_t at[255][20][3]; /* its points, ten a triangle */
  uint32_t open[255]; /* a bit a point: 1 not covered yet */
  int16_t gap[255];
  uint8_t axis[255][2]; /* per triangle */
} TfWork;

/* 0: malformed, or outside the memory */
static int tf_open(TfWords words, uint32_t addr, TfSector *s) {
  const uint32_t *w = words(addr, 7);
  uint32_t lw, nlc, nhc;
  if (!w)
    return 0;
  s->nlv = w[4] & 0xFF, nlc = w[4] >> 8 & 0xFF, s->nlp = w[4] >> 16 & 0xFF;
  s->nhv = w[5] & 0xFF, nhc = w[5] >> 8 & 0xFF, s->nhp = w[5] >> 16 & 0xFF;
  lw = w[5] >> 24; /* the LP's words */
  if (s->nlv + nlc + s->nlp * 2 > lw || !(w = words(addr, 7 + lw + s->nhv + nhc * 2 + s->nhp * 4)))
    return 0;
  s->o[0] = (int32_t)(w[2] >> 16), s->o[1] = (int32_t)(w[2] & 0xFFFF), s->o[2] = (int32_t)(w[3] >> 16);
  s->lv = w + 7;
  s->lp = s->lv + s->nlv + nlc;
  s->hv = s->lv + lw;
  s->hp = s->hv + s->nhv + nhc * 2;
  if (w[1] & 0x2000) /* never drawn */
    s->nlp = 0;
  if (w[1] & 0x4000)
    s->nhp = 0;
  return 1;
}

/* the packed vertex, 11, 11 and 10 bits: the same in both models */
static void tf_vertex(const int32_t o[3], uint32_t w, int32_t p[3]) {
  p[0] = o[0] + (int32_t)(w >> 21);
  p[1] = o[1] + (int32_t)(w >> 10 & 0x7FF);
  p[2] = o[2] + (int32_t)(w & 0x3FF);
}

static void tf_box(TfBox *b, const int32_t *const p[4], int n) {
  int a, k;
  for (a = 0; a < 3; a++) {
    b->lo[a] = b->hi[a] = p[0][a];
    for (k = 1; k < n; k++) {
      if (p[k][a] < b->lo[a])
        b->lo[a] = p[k][a];
      if (p[k][a] > b->hi[a])
        b->hi[a] = p[k][a];
    }
  }
}

static int tf_apart(const TfBox *a, const TfBox *b, int32_t gap) {
  return a->lo[0] > b->hi[0] + gap || b->lo[0] > a->hi[0] + gap || a->lo[1] > b->hi[1] + gap ||
         b->lo[1] > a->hi[1] + gap || a->lo[2] > b->hi[2] + gap || b->lo[2] > a->hi[2] + gap;
}

/* 32 bits are enough here and in tf_over's sides: a face spans at most 2,047
 * units, and the points tested against it lie within another face's span. */
static void tf_normal(const int32_t *a, const int32_t *b, const int32_t *c, int32_t n[3]) {
  int k;
  for (k = 0; k < 3; k++) {
    const int i = (k + 1) % 3, j = (k + 2) % 3;
    n[k] = (b[i] - a[i]) * (c[j] - a[j]) - (b[j] - a[j]) * (c[i] - a[i]);
  }
}

/* A triangle's ten points, all inside it, in sixteenths of its sides. */
static void tf_point(const int32_t *a, const int32_t *b, const int32_t *c, int k, int32_t p[3]) {
  static const uint8_t at[10][2] = {{1, 1}, {5, 1}, {9, 1}, {13, 1}, {1, 5},
                                    {5, 5}, {9, 5}, {1, 9}, {5, 9}, {1, 13}};
  const int32_t u = at[k][0], v = at[k][1];
  int i;
  for (i = 0; i < 3; i++)
    p[i] = a[i] + (u * (b[i] - a[i]) + v * (c[i] - a[i])) / 16;
}

/* Is p over or under the triangle along axis k, at most gap away? */
static int tf_over(const int32_t *p, const int32_t *a, const int32_t *b, const int32_t *c,
                   const int32_t n[3], int k, int32_t gap) {
  const int i = (k + 1) % 3, j = (k + 2) % 3;
  const int32_t s0 = (b[i] - a[i]) * (p[j] - a[j]) - (b[j] - a[j]) * (p[i] - a[i]);
  const int32_t s1 = (c[i] - b[i]) * (p[j] - b[j]) - (c[j] - b[j]) * (p[i] - b[i]);
  int32_t s2;
  int64_t d, most;
  if (!n[k] || ((s0 ^ s1) < 0 && s0 && s1))
    return 0;
  s2 = (a[i] - c[i]) * (p[j] - c[j]) - (a[j] - c[j]) * (p[i] - c[i]);
  if ((s0 < 0 || s1 < 0 || s2 < 0) && (s0 > 0 || s1 > 0 || s2 > 0))
    return 0;
  d = (int64_t)n[0] * (p[0] - a[0]) + (int64_t)n[1] * (p[1] - a[1]) + (int64_t)n[2] * (p[2] - a[2]);
  most = (int64_t)(n[k] < 0 ? -n[k] : n[k]) * gap;
  return (d <= most && d >= -most) || TF_MUTANT(TF_MUT_GAP);
}

/* the corners of LP face f (points 0, 1, 2 and 1, 2, 3); how many */
static int tf_lp_corners(const TfWork *w, const TfSector *s, uint32_t f, const int32_t *p[4]) {
  const uint32_t w0 = s->lp[f * 2];
  int k;
  for (k = 0; k < 4; k++)
    p[k] = w->v[w0 >> (26 - 6 * k) & 63];
  return (w0 >> 14 & 63) != (w0 >> 8 & 63) ? 4 : 3;
}

/* Covers the sector's points with HP sector h's faces. */
static void tf_cover(TfWork *w, const TfSector *s, const TfBox *all, const TfSector *h, int32_t most) {
  uint32_t i, f, out = 63;
  /* Which sides of the faces' box, and gap, each vertex is past: a face with
   * all of its corners past one side is out. */
  for (i = 0; i < h->nhv; i++) {
    int32_t *const v = w->h[i];
    tf_vertex(h->o, h->hv[i], v);
    w->past[i] = (uint8_t)((v[0] < all->lo[0] - most) | (v[0] > all->hi[0] + most) << 1 |
                           (v[1] < all->lo[1] - most) << 2 | (v[1] > all->hi[1] + most) << 3 |
                           (v[2] < all->lo[2] - most) << 4 | (v[2] > all->hi[2] + most) << 5);
    out &= w->past[i];
  }
  if (out)
    return;
  for (i = 0; i < h->nhp; i++) {
    /* the PS1 cuts an HP quad 0 1 3, 1 3 2 */
    const uint32_t w0 = h->hp[i * 4];
    const int32_t *q[4];
    TfBox b;
    int t, tris, k;
    int32_t n[2][3];
    const uint32_t c0 = w0 >> 24, c1 = w0 >> 16 & 255, c2 = w0 >> 8 & 255, c3 = w0 & 255;
    if (((c0 >= h->nhv || c1 >= h->nhv || c2 >= h->nhv || c3 >= h->nhv) && !TF_MUTANT(TF_MUT_CORNER)) ||
        (w->past[c0] & w->past[c1] & w->past[c2] & w->past[c3]))
      continue;
    q[0] = w->h[c0], q[1] = w->h[c1], q[2] = w->h[c3], q[3] = w->h[c2];
    tris = c2 != c3 ? 2 : 1;
    tf_box(&b, q, 4);
    for (t = 0; t < tris; t++)
      tf_normal(q[t], q[t + 1], q[t + 2], n[t]);
    for (f = 0; f < s->nlp; f++) {
      const int32_t gap = w->gap[f];
      if (!w->open[f] || tf_apart(&w->box[f], &b, gap))
        continue;
      for (k = 0; k < 20; k++) {
        const int32_t *const p = w->at[f][k];
        if (!(w->open[f] >> k & 1) || p[0] < b.lo[0] - gap || p[0] > b.hi[0] + gap || p[1] < b.lo[1] - gap ||
            p[1] > b.hi[1] + gap || p[2] < b.lo[2] - gap || p[2] > b.hi[2] + gap)
          continue;
        for (t = 0; t < tris; t++)
          if (tf_over(p, q[t], q[t + 1], q[t + 2], n[t], w->axis[f][k / 10], gap)) {
            w->open[f] &= ~(1u << k);
            break;
          }
      }
    }
  }
}

/* Marks the next sector's faces (t->n; all zero to start). table: the
 * sectors' addresses, count of them. */
static void tf_step(TerrainFill *t, TfWork *w, TfWords words, const uint32_t *table, uint32_t count) {
  const uint32_t i = t->n;
  uint32_t f, j, at = t->first[i];
  int32_t most = 0;
  TfSector s, h;
  TfBox all;
  int k, a;
  if (!tf_open(words, table[i], &s) || s.nlv > 64 || at + s.nlp > TF_FACES)
    s.nlp = 0;
  for (f = 0; f < s.nlv && s.nlp; f++)
    tf_vertex(s.o, s.lv[f], w->v[f]);
  for (f = 0; f < s.nlp; f++) {
    const int32_t *p[4];
    const int n = tf_lp_corners(w, &s, f, p);
    int32_t size = 0;
    TfBox *const b = &w->box[f];
    tf_box(b, p, n);
    for (k = 0; k < (n == 4 ? 2 : 1); k++) {
      int32_t v[3];
      tf_normal(p[k], p[k + 1], p[k + 2], v);
      w->axis[f][k] = 2;
      for (a = 0; a < 3; a++) {
        const int m = w->axis[f][k];
        if ((v[a] < 0 ? -v[a] : v[a]) > (v[m] < 0 ? -v[m] : v[m]) && !TF_MUTANT(TF_MUT_AXIS))
          w->axis[f][k] = (uint8_t)a;
      }
      for (a = 0; a < 10; a++)
        tf_point(p[k], p[k + 1], p[k + 2], a, w->at[f][k * 10 + a]);
    }
    for (a = 0; a < 3; a++) {
      if (b->hi[a] - b->lo[a] > size)
        size = b->hi[a] - b->lo[a];
      if (!f || b->lo[a] < all.lo[a])
        all.lo[a] = b->lo[a];
      if (!f || b->hi[a] > all.hi[a])
        all.hi[a] = b->hi[a];
    }
    w->gap[f] = (int16_t)(size / 10 > TF_GAP ? size / 10 : TF_GAP);
    if (w->gap[f] > most)
      most = w->gap[f];
    w->open[f] = n == 4 ? 0xFFFFF : 0x3FF;
  }
  for (j = 0; j < count && s.nlp; j++) {
    const uint32_t *const o = TF_MUTANT(TF_MUT_OWN) && j != i ? NULL : words(table[j], 2); /* its bounding sphere */
    const int32_t far = o ? (int32_t)(o[1] & 0x1FFF) + most : 0;
    const int32_t x = o ? (int32_t)(o[0] >> 16) : 0, y = o ? (int32_t)(o[0] & 0xFFFF) : 0, z = o ? (int32_t)(o[1] >> 16) : 0;
    if (o && x + far >= all.lo[0] && x - far <= all.hi[0] && y + far >= all.lo[1] && y - far <= all.hi[1] &&
        z + far >= all.lo[2] && z - far <= all.hi[2] && tf_open(words, table[j], &h) && h.nhp)
      tf_cover(w, &s, &all, &h, most);
  }
  for (f = 0; f < s.nlp; f++, at++) {
    const int32_t *p[4];
    const int n = tf_lp_corners(w, &s, f, p) == 4 ? 20 : 10;
    int open = 0;
    for (k = 0; k < 20; k++)
      open += w->open[f] >> k & 1;
    if (open * TF_OPEN_DEN >= n * TF_OPEN_NUM) {
      t->keep[at >> 3] |= (uint8_t)(1u << (at & 7));
      t->any[i >> 3] |= (uint8_t)(1u << (i & 7));
    }
  }
  t->first[i + 1] = (uint16_t)at;
  t->n = (uint16_t)(i + 1);
}
#endif
#endif
