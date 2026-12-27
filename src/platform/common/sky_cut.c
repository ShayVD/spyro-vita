/* A portal's sky, its corners at their own places (#381, psx_sky_cut.h). */
#include "psx_sky_cut.h"

#include <stdio.h>
#include <stdlib.h>

/* tests/sky_cut's deliberate errors; none in any other build */
#ifdef SKY_CUT_TEST
extern int g_sky_cut_mutant;
uint32_t sky_cut_test_clip(uint32_t from, uint32_t to, uint32_t e0, uint32_t e1, int *t); /* tests/sky_cut/clip.h */
#define MUTANT(m) (g_sky_cut_mutant == (m))
#else
#define MUTANT(m) 0
#endif

/* The clipper's functions name nothing the program can write to but what they are
 * given: the presenter calls them on its own thread (tests/pres/link_check.py). It
 * can't look into a static function, so theirs are inlined */
#define INL static inline __attribute__((always_inline))

SkyCut *g_sky_cut, *g_pres_sky_cut;

static SkyCut *context(int lists) {
  SkyCut *const s = calloc(1, sizeof *s);
  int i;
  for (i = 0; s && i < SKY_CUT_SETS; i++)
    if (!(s->list[i] = i < lists ? calloc(1, sizeof *s->list[i]) : s->list[0])) {
      if (i)
        free(s->list[0]);
      free(s);
      return NULL;
    }
  return s;
}

void psx_sky_cut_set(int mode) {
  static SkyCut *game, *pres;
  if (mode > 0) {
    if (!game)
      game = context(SKY_CUT_SETS);
    if (!pres)
      pres = context(1);
  }
  mode = mode > 0 && game && pres;
  g_sky_cut = mode ? game : NULL;
  g_pres_sky_cut = mode ? pres : NULL;
}

/* ---- the clipper's ---- */

SkyCut *psx_sky_cut_begin(SkyCut *s, const uint32_t *now, const void *prim, int ofx, int ofy, int h) {
  const uint32_t id = *now;
  SkyCutList *const l = s->list[MUTANT(12) ? 0 : SKY_CUT_SET(id)];
  const uint32_t at = psx_sky_cut_at((uintptr_t)prim, 0);
  if (l->id != id || MUTANT(10)) {
    l->id = id;
    l->n = 0;
    s->made.lists++;
  }
  /* A list's primitives lie one after the other. One drawn from here a second
   * time (--fast-render-check) is written over. So is what is left of a list whose
   * id has come round again (it has 11 bits of count); of that, polygons at lower
   * addresses stay, and their marks keep them from being an answer */
  while (l->n && (int32_t)(at - l->p[l->n - 1].at) <= 0 && !MUTANT(15))
    l->n--;
  l->hint = 0;
  s->l = l;
  s->id = now;
  s->first = l->n;
  s->out = 0;
  s->ox = ofx * (1.0 / 65536), s->oy = ofy * (1.0 / 65536), s->h = h;
  s->made.portals++;
  return s;
}

/* The portal's polygons all go to the vertex table: beside a polygon looked up
 * there, one from the list could leave a line open */
INL void refuse(SkyCut *s) {
  if (!MUTANT(8)) {
    s->made.full += s->l->n - s->first;
    s->l->n = s->first;
  }
  s->out = 1;
}

/* a 44-bit sum / 4096 (exact; no 64-bit conversion, a library call on the A9) */
INL double sum(long long m) { return (double)(int32_t)(m >> 12) + (int32_t)(m & 0xFFF) * (1.0 / 4096); }

INL void vertex(SkyCut *s, SkyCorner *o, uint32_t i) {
  SkyCorner *const c = &s->v[i];
  if (!c->made) {
    const long long *const m = s->m[i];
    c->made = !MUTANT(3);
    c->x = c->y = c->w = 0;
    if (c->ok) {
      const double z = sum(m[2]), r = s->h / z;
      c->x = s->ox + sum(m[0]) * r, c->y = s->oy + sum(m[1]) * r, c->w = z;
      if (MUTANT(3))
        s->ox += 1.0 / 1024; /* (worked out again for each triangle, and not quite the same) */
      s->made.verts++;
    }
  }
  *o = *c;
}

void psx_sky_cut_tri(SkyCut *s, uint32_t a, uint32_t b, uint32_t c) {
  if (s->out)
    return;
  if (a >= SKY_CUT_VERTS || b >= SKY_CUT_VERTS || c >= SKY_CUT_VERTS) {
    refuse(s);
    return;
  }
  vertex(s, &s->t[0], a);
  vertex(s, &s->t[1], b);
  vertex(s, &s->t[2], c);
}

void psx_sky_cut_half(SkyCut *s, uint32_t place) {
  int i;
  if (s->out)
    return;
  if (place >= SKY_CUT_WAIT) {
    refuse(s);
    return;
  }
  for (i = 0; i < 3; i++)
    s->t[i] = s->wait[place][i];
}

/* An order of two corners that doesn't depend on which one a triangle has first */
INL int after(const SkyCorner *a, const SkyCorner *b) {
  if (a->key != b->key)
    return a->key > b->key;
  if (a->x != b->x)
    return a->x > b->x;
  if (a->y != b->y)
    return a->y > b->y;
  return a->w > b->w;
}

/* The cut's place is where the side between its ends' exact places crosses the
 * outline's line, through the centres of its two pixels. 1 / depth is linear
 * along a side on screen, which gives the depth there.
 *
 * The clipper made its corner another way: from the ends' whole pixels, at a
 * fraction in steps of 1/128 of the side. Half a step is up to 2 pixels of a
 * side as long as the screen is wide, and an end's whole pixel can move the
 * crossing by a pixel over the sine of the angle between side and line. So up
 * to 8 pixels apart the two are the same cut, and the crossing is the exact one.
 * Further apart, or with the crossing past an end, the side runs nearly along the
 * line and a fraction of a pixel decides where they cross, if they do. There the
 * corner is the point of the line nearest to the clipper's own pixel, with the
 * depth at the clipper's fraction of the side. That pixel is by the line whatever
 * the exact ends do: on three routes the furthest was 1.4 pixels off. Left on the
 * pixel itself, between neighbours on the line, it bent the portal's edge by up to
 * 6 of a picture's 1088 rows, where the portal's frame didn't cover it. (The place
 * at that fraction of the exact side was up to 8 pixels inside: an end that is a
 * cut itself can be some pixels along from its pixel.) Along the line it stays level
 * with the pixel, so like the pixel it can be past the end of the outline's side: by
 * 3.0 pixels at most on three routes. Both triangles of a side have the same pixel,
 * because the clipper cuts from the corner inside to the one outside in all of its
 * cases. 8 is also where the vertex table gives up a cut (vcache.c derive_hand).
 *
 * Never inlined: the host's x87 keeps more bits of a value than it stores, and
 * two copies of this code could keep different ones. */
__attribute__((noinline)) int psx_sky_cut_side(SkyCorner *o, const SkyCorner *from, const SkyCorner *to, uint32_t e0,
                                               uint32_t e1, int t, uint32_t key) {
  const int turned = after(from, to) && !MUTANT(1);
  const SkyCorner *const a = turned ? to : from, *const b = turned ? from : to;
  int on = 0;
  o->key = key;
  o->made = 1;
  o->ok = a->ok && b->ok && t != SKY_CUT_NO_T;
  o->clamped = a->clamped || b->clamped;
  o->x = o->y = o->w = 0;
  if (o->ok) {
    const int k = t < 0 ? 0 : t > 4096 ? 4096 : t;
    const double x0 = (short)(e0 & 0xFFFF) + 0.5, y0 = (short)(e0 >> 16) + 0.5;
    const double nx = y0 - ((short)(e1 >> 16) + 0.5), ny = (short)(e1 & 0xFFFF) + 0.5 - x0;
    const double da = nx * (a->x - x0) + ny * (a->y - y0), db = nx * (b->x - x0) + ny * (b->y - y0);
    double f = (turned && !MUTANT(2) ? 4096 - k : k) * (1.0 / 4096);
    double x = a->x + (b->x - a->x) * f, y = a->y + (b->y - a->y) * f;
    if (da != db) {
      const double g = da / (da - db), gx = a->x + (b->x - a->x) * g, gy = a->y + (b->y - a->y) * g;
      const double dx = gx - x, dy = gy - y;
      const int in = MUTANT(7) ? g > 0 && g < 1 : g >= 0 && g <= 1;
      const int same = dx <= 8 && dx >= -8 && dy <= 8 && dy >= -8 && !(MUTANT(18) && (dx == 8 || dx == -8));
      if ((in || MUTANT(5)) && (same || MUTANT(4)))
        x = gx, y = gy, f = MUTANT(16) ? f : g, on = 1;
    } else if (MUTANT(6))
      o->ok = 0;
    if (!on && !MUTANT(17)) {
      const double nn = nx * nx + ny * ny; /* (0: an outline's side of no length) */
      x = (short)(key & 0xFFFF) + 0.5, y = (short)(key >> 16) + 0.5;
      if ((nn > 0 || MUTANT(21)) && !MUTANT(20)) {
        const double q = (nx * (x - x0) + ny * (y - y0)) / nn;
        x -= nx * q, y -= ny * q;
      }
    }
    o->x = x, o->y = y;
    o->w = a->w * b->w / ((1 - f) * b->w + f * a->w);
  }
  return on;
}

/* What a cut makes of a triangle, by the corners outside (OutsideEdge's bits
 * from 0x08 up), as ClipSky's six cases have it. 0-2 are its corners, 3 and 4 the
 * two cuts, each from the corner inside to the one outside; then what goes on,
 * and what waits (9: nothing) */
static const uint8_t k_split[7][10] = {
    {0},
    {1, 0, 2, 0, 3, 1, 2, 4, 3, 2},
    {2, 1, 0, 1, 0, 3, 2, 4, 3, 0},
    {2, 0, 2, 1, 3, 4, 2, 9, 9, 9},
    {0, 2, 1, 2, 0, 1, 3, 4, 3, 1},
    {1, 0, 1, 2, 3, 1, 4, 9, 9, 9},
    {0, 1, 0, 2, 0, 3, 4, 9, 9, 9},
};

void psx_sky_cut_split(SkyCut *s, uint32_t out, uint32_t e0, uint32_t e1, uint32_t q0, uint32_t q1, int t0, int t1,
                       uint32_t place) {
  const uint8_t *const k = k_split[out >> 3 & 7];
  SkyCorner c[5];
  int i;
  if (s->out)
    return;
  for (i = 0; i < 3; i++)
    c[i] = s->t[i];
  s->made.cuts += 2;
  s->made.own_t += !psx_sky_cut_side(&c[3], &c[k[0]], &c[k[1]], e0, e1, t0, q0);
  s->made.own_t += !psx_sky_cut_side(&c[4], &c[k[2]], &c[k[3]], e0, e1, t1, q1);
#ifdef SKY_CUT_TEST
  /* mutant 19: the pixel as if the clipper had started at the other end, where the triangle has the side that way */
  for (i = 0; i < 2 && MUTANT(19); i++)
    if (k[2 * i] > k[2 * i + 1]) {
      const SkyCorner *const from = &c[k[2 * i]], *const to = &c[k[2 * i + 1]];
      const uint32_t key = c[3 + i].key;
      int t;
      const uint32_t q = sky_cut_test_clip(to->key, from->key, e0, e1, &t);
      psx_sky_cut_side(&c[3 + i], to, from, e0, e1, t, q);
      c[3 + i].key = key;
    }
#endif
  for (i = 0; i < 3; i++)
    s->t[i] = c[k[4 + i]];
  if (k[7] == 9)
    return;
  if (place >= SKY_CUT_WAIT) {
    refuse(s);
    return;
  }
  for (i = 0; i < 3; i++)
    s->wait[place][i] = c[k[(MUTANT(13) ? 4 : 7) + i]];
}

/* As the vertex table keeps an offset from the pixel's centre (vcache.c fix8):
 * cut to 1/256 pixel, unless it is far off. So a vertex is where the table has it */
INL float offset(double d) {
  return d > -127 && d < 127 ? (float)(int)(d * 256) * (1.0f / 256) : (float)d;
}

void psx_sky_cut_put(SkyCut *s, const void *xy0, const uint32_t *xy) {
  SkyCutList *const l = s->l;
  SkyCutPoly *p;
  int i;
  if (!s->out && (s->t[0].key != xy[0] || s->t[1].key != xy[1] || s->t[2].key != xy[2])) {
    s->made.odd++;
    refuse(s);
  }
  if (!s->out && l->n == SKY_CUT_POLYS)
    refuse(s);
  if (s->out) {
    s->made.full++;
    return;
  }
  p = &l->p[l->n++];
  p->at = psx_sky_cut_at((uintptr_t)xy0, 0);
  p->mark = psx_sky_cut_mark(xy[0], xy[1], xy[2]);
  for (i = 0; i < 3; i++) {
    const SkyCorner *const c = &s->t[i];
    VCacheVert *const v = &p->v[i];
    v->dx = v->dy = v->w = 0;
    if (c->ok) {
      v->dx = offset(c->x - ((short)(c->key & 0xFFFF) + 0.5));
      v->dy = offset(c->y - ((short)(c->key >> 16) + 0.5));
      v->w = (float)(c->clamped ? -c->w : c->w);
    }
  }
}

void psx_sky_cut_end(SkyCut *s) {
  s->made.polys += s->l->n - s->first;
  if (s->made.peak < s->l->n)
    s->made.peak = s->l->n;
}

/* ---- the walk's ---- */

const SkyCutPoly *psx_sky_cut_find(SkyCut *s, uint32_t id, uint32_t at, uint32_t mark) {
  SkyCutList *const l = s->list[MUTANT(12) ? 0 : SKY_CUT_SET(id)];
  const int here = (l->id == id || MUTANT(11)) && l->n;
  uint32_t lo, hi, i;
  if (s->read.id != id) {
    s->read.id = id;
    s->read.lists++;
    s->read.none += !here;
  }
  if (!here || at - l->p[0].at > l->p[l->n - 1].at - l->p[0].at)
    return NULL;
  /* the walk takes a portal's polygons in the order they were made */
  i = l->hint;
  if (i >= l->n || l->p[i].at != at)
    for (lo = 0, hi = l->n; (i = (lo + hi) / 2) != lo;) {
      if (l->p[i].at - l->p[0].at <= at - l->p[0].at)
        lo = i;
      else
        hi = i;
    }
  if (l->p[i].at != at || (l->p[i].mark != mark && !MUTANT(14))) {
    s->read.absent++;
    return NULL;
  }
  l->hint = i + 1;
  s->read.found++;
  return &l->p[i];
}

void psx_sky_cut_line(const SkyCutMade *m, const SkyCutRead *r, char *out, size_t len) {
  *out = 0;
  if (m->portals)
    snprintf(out, len,
             "sky cut: %u lists with a portal, %u portals, %u polygons kept (at most %u in a list), %u left out for "
             "want of room, %u of them not the clipper's; %u vertices worked out, %u cuts, %u of them by the "
             "clipper's own pixel; the walk: %u lists, %u with none; %u polygons answered, %u absent",
             m->lists, m->portals, m->polys, m->peak, m->full, m->odd, m->verts, m->cuts, m->own_t, r->lists,
             r->none, r->found, r->absent);
}

static void since(const volatile uint32_t *c, uint32_t *out, uint32_t *base, size_t n) {
  size_t i;
  for (i = 0; i < n; i++) {
    const uint32_t v = c[i];
    out[i] = base ? v - base[i] : v;
    if (base)
      base[i] = v;
  }
}

void psx_sky_cut_counts(const SkyCut *s, SkyCutMade *m, SkyCutRead *r, SkyCutMade *m0, SkyCutRead *r0) {
  since((const volatile uint32_t *)&s->made, (uint32_t *)m, (uint32_t *)m0, sizeof *m / sizeof(uint32_t));
  since((const volatile uint32_t *)&s->read, (uint32_t *)r, (uint32_t *)r0, sizeof *r / sizeof(uint32_t));
  m->peak = s->made.peak; /* (the run's) */
}
