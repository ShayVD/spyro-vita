/* A portal's sky and its face, their corners at their own places (#381, #404, psx_sky_cut.h). */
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

INL void begin(SkyCut *s, const uint32_t *now, const void *prim, int ofx, int ofy, int h) {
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
}

SkyCut *psx_sky_cut_begin(SkyCut *s, const uint32_t *now, const void *prim, int ofx, int ofy, int h) {
  begin(s, now, prim, ofx, ofy, h);
  s->face = 0;
  s->made.portals++;
  return s;
}

/* The portal's polygons all go to the vertex table: beside a polygon looked up
 * there, one from the list could leave a line open */
INL void refuse(SkyCut *s) {
  if (!MUTANT(8)) {
    s->made.full += s->face ? 0 : s->l->n - s->first;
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

/* the next place in the list, for the primitive with these words; NULL: no room, the portal goes the old way */
INL SkyCutPoly *next(SkyCut *s, const void *xy0, const uint32_t *xy) {
  SkyCutList *const l = s->l;
  SkyCutPoly *p;
  if (!s->out && l->n == SKY_CUT_POLYS)
    refuse(s);
  if (s->out) {
    s->made.full += !s->face;
    return NULL;
  }
  p = &l->p[l->n++];
  p->at = psx_sky_cut_at((uintptr_t)xy0, 0);
  p->mark = psx_sky_cut_mark(xy[0], xy[1], xy[2]);
  return p;
}

void psx_sky_cut_put(SkyCut *s, const void *xy0, const uint32_t *xy) {
  SkyCutPoly *p;
  int i;
  if (!s->out && (s->t[0].key != xy[0] || s->t[1].key != xy[1] || s->t[2].key != xy[2])) {
    s->made.odd++;
    refuse(s);
  }
  if (!(p = next(s, xy0, xy)))
    return;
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

/* ---- a portal's face (#404) ---- */

SkyCut *psx_sky_face_begin(SkyCut *s, const uint32_t *now, const void *prim, int ofx, int ofy, int h, int sides) {
  SkyFace *const f = &s->f;
  int i;
  begin(s, now, prim, ofx, ofy, h);
  s->face = 1;
  f->drawn = 0;
  f->has_poly = 0;
  f->height = 0;
  if (f->sides != sides || !sides || MUTANT(26)) { /* no outline came with this face */
    refuse(s);
    return s;
  }
  for (i = 0; i < f->points; i++) {
    const double z = sum(f->m[i][2]), r = z > 0 ? s->h / z : 0;
    f->x[i] = s->ox + sum(f->m[i][0]) * r, f->y[i] = s->oy + sum(f->m[i][1]) * r;
    if (z <= 0 && !MUTANT(22)) { /* behind the eye */
      refuse(s);
      break;
    }
  }
  return s;
}

/* A point's pixel is where the GTE has it, which cuts to whole pixels, after a shift of far points that can move
 * it by a fraction more. A point further off was clamped */
INL int there(const SkyFace *f, int i, uint32_t pixel) {
  const double dx = f->x[i] - ((short)(pixel & 0xFFFF) + 0.5), dy = f->y[i] - ((short)(pixel >> 16) + 0.5);
  const double limit = MUTANT(34) ? 1.0 : 1.5;
  return dx <= limit && dx >= -limit && (MUTANT(33) || (dy <= limit && dy >= -limit));
}

/* the point after p, and how many of them on q is */
INL int after_point(const SkyFace *f, int p) {
  p += f->turn;
  return p < 0 ? f->points - 1 : p == f->points ? 0 : p;
}
INL int points_on(const SkyFace *f, int p, int q) {
  const int n = (q - p) * f->turn;
  return n < 0 ? n + f->points : n;
}

void psx_sky_face_side(SkyCut *s, int side, uint32_t from, uint32_t to) {
  const SkyFace *const f = &s->f;
  if (!s->out && !MUTANT(22) && !((MUTANT(32) || there(f, f->from[side], from)) &&
                                  there(f, after_point(f, f->from[side]), to)))
    refuse(s);
}

void psx_sky_face_tri(SkyCut *s, const uint32_t *xy) {
  int i;
  for (i = 0; i < 3; i++) {
    if ((xy[i] >> 16) > s->f.height)
      s->f.height = xy[i] >> 16;
    s->f.on[i] = (xy[i] & 0xFFFF ? SKY_FACE_RIGHT : SKY_FACE_LEFT) | (xy[i] >> 16 ? SKY_FACE_BOTTOM : SKY_FACE_TOP);
  }
}

void psx_sky_face_half(SkyCut *s, uint32_t place) {
  int i;
  for (i = 0; !s->out && i < 3; i++) /* (a place past the room was refused when it was filled) */
    s->f.on[i] = s->face_wait[place][i];
}

/* As k_split, for the six cases of ClipFace: the ends of the two sides cut, what goes on, and what waits */
static const uint8_t k_face[7][10] = {
    {0},
    {1, 0, 2, 0, 3, 1, 2, 3, 2, 4},
    {0, 1, 2, 1, 0, 3, 2, 3, 4, 2},
    {2, 0, 2, 1, 3, 4, 2, 9, 9, 9},
    {0, 2, 1, 2, 0, 1, 3, 3, 1, 4},
    {1, 0, 1, 2, 3, 1, 4, 9, 9, 9},
    {0, 1, 0, 2, 0, 3, 4, 9, 9, 9},
};

void psx_sky_face_split(SkyCut *s, uint32_t out, int side, uint32_t place) {
  const uint8_t *const k = k_face[out >> 3 & 7];
  uint32_t c[5];
  int i;
  if (s->out)
    return;
  for (i = 0; i < 3; i++)
    c[i] = s->f.on[i];
  /* a cut lies on the line it is cut at, and on those its side lies on */
  c[3] = (c[k[0]] & c[k[1]]) | 1u << side;
  c[4] = (c[k[2]] & c[k[3]]) | 1u << side;
  for (i = 0; i < 3; i++)
    s->f.on[i] = c[k[4 + i]];
  if (k[7] == 9)
    return;
  if (place >= SKY_CUT_WAIT) {
    if (!MUTANT(35)) /* drop the half without refusing, never write past the queue */
      refuse(s);
    return;
  }
  for (i = 0; i < 3; i++)
    s->face_wait[place][i] = c[k[(MUTANT(23) ? 4 : 7) + i]];
}

/* the point of the side from p that is nearest (px, py), and the square of how far that is */
INL double nearest(const SkyFace *f, int p, double px, double py, double *x, double *y) {
  const int q = after_point(f, p);
  const double dx = f->x[q] - f->x[p], dy = f->y[q] - f->y[p], l = dx * dx + dy * dy;
  double t = l > 0 ? ((px - f->x[p]) * dx + (py - f->y[p]) * dy) / l : 0;
  t = t < 0 ? 0 : t > 1 ? 1 : t;
  *x = f->x[p] + dx * t, *y = f->y[p] + dy * t;
  return (*x - px) * (*x - px) + (*y - py) * (*y - py);
}

/* psx_sky_cut.h has the rules. Never inlined, as psx_sky_cut_side: a corner that two
 * triangles share has the same place in both */
__attribute__((noinline)) void psx_sky_face_place(const SkyFace *f, uint32_t on, uint32_t key, double *ox, double *oy) {
  const uint32_t sides = on & (SKY_FACE_LEFT - 1);
  /* the clipper's pixel; on a border, the picture's edge there (its right and lower edges are past the last pixel) */
  const double px = (short)(key & 0xFFFF) + (on & SKY_FACE_LEFT ? 0 : 0.5);
  const double py = (short)(key >> 16) + (on & SKY_FACE_TOP ? 0 : 0.5);
  double x = px, y = py, best = 1e30;
  if (sides & (sides - 1) && !MUTANT(24)) {
    int a, b, p = 0, q = 0, way = SKY_FACE_SIDES;
    /* the two that leave the fewest points open between them, from p to q (the same one: they meet there) */
    for (a = 0; a < f->sides; a++)
      for (b = 0; b < f->sides; b++)
        if (a != b && sides >> a & 1 && sides >> b & 1) {
          const int to = after_point(f, f->from[a]), n = points_on(f, to, f->from[b]);
          const double mx = (f->x[to] + f->x[f->from[b]]) * 0.5, my = (f->y[to] + f->y[f->from[b]]) * 0.5;
          const double d = (mx - px) * (mx - px) + (my - py) * (my - py);
          if (n < way || (n == way && d < best))
            way = n, best = d, p = to, q = f->from[b], x = mx, y = my;
        }
    if ((f->x[p] - f->x[q]) * (f->x[p] - f->x[q]) + (f->y[p] - f->y[q]) * (f->y[p] - f->y[q]) > 4 * 4 && !MUTANT(27))
      for (best = 1e30; p != q; p = after_point(f, p)) {
        double nx, ny;
        const double d = nearest(f, p, px, py, &nx, &ny);
        if (d < best)
          best = d, x = nx, y = ny;
      }
  } else if (sides) {
    const int side = f->from[__builtin_ctz(sides)];
    const int upright = (on & (SKY_FACE_LEFT | SKY_FACE_RIGHT)) != 0; /* the border's x is given, or its y */
    const double *const u = upright ? f->x : f->y, *const v = upright ? f->y : f->x;
    const double at = upright ? px : py, by = upright ? py : px;
    int p;
    best = nearest(f, side, px, py, &x, &y);
    for (p = 0; p < f->points && on & ~sides; p++) {
      const int q = after_point(f, p);
      if ((u[p] >= at) != (u[q] >= at)) {
        const double c = v[p] + (v[q] - v[p]) * ((at - u[p]) / (u[q] - u[p])), d = p == side ? -1 : (c - by) * (c - by);
        if (d < best && (p == side || !MUTANT(25)))
          best = d, x = upright ? at : c, y = upright ? c : at;
      }
    }
  }
  *ox = x, *oy = y;
}

INL double size_of(double v) { return v < 0 ? -v : v; }

void psx_sky_face_put(SkyCut *s, const void *xy0, const uint32_t *xy) {
  SkyCutPoly *const p = next(s, xy0, xy);
  double x[3], y[3], a;
  int i;
  s->f.has_poly = 1;
  if (!p)
    return;
  for (i = 0; i < 3; i++) {
    psx_sky_face_place(&s->f, s->f.on[i], xy[i], &x[i], &y[i]);
    p->v[i].dx = offset(x[i] - ((short)(xy[i] & 0xFFFF) + 0.5));
    p->v[i].dy = offset(y[i] - ((short)(xy[i] >> 16) + 0.5));
    p->v[i].w = 0; /* no depth: the walk draws it flat (vcache.c poly_sky) */
  }
  a = (x[1] - x[0]) * (y[2] - y[0]) - (y[1] - y[0]) * (x[2] - x[0]);
  s->f.drawn += MUTANT(29) ? size_of(a) : a;
}

/* Twice the area inside the clipper's picture, or -1 if a nonconvex
 * outline crosses a border too many times to keep every point (#411). */
static double outline_area(const SkyFace *f) {
  double a[SKY_FACE_SIDES + 4][2], b[SKY_FACE_SIDES + 4][2], sum = 0;
  int n = f->points, i, e;
  for (i = 0; i < n; i++)
    a[i][0] = f->x[i], a[i][1] = f->y[i];
  for (e = 0; e < 4; e++) { /* left, right, top, bottom */
    const double at = e == 1 ? 512.5 : e == 3 ? (MUTANT(30) ? 240 : f->height) + 0.5 : 0, in = e & 1 ? -1 : 1;
    int m = 0;
    for (i = 0; i < n && (!MUTANT(40) || m < SKY_FACE_SIDES + 3); i++) {
      const double *const p = a[i], *const q = a[i + 1 == n ? 0 : i + 1];
      const double dp = (p[e >> 1] - at) * in, dq = (q[e >> 1] - at) * in;
      const int crosses = (dp >= 0) != (dq >= 0);
      if (m + (dp >= 0) + crosses > SKY_FACE_SIDES + 4)
        return -1;
      if (dp >= 0)
        b[m][0] = p[0], b[m][1] = p[1], m++;
      if (crosses) {
        const double u = dp / (dp - dq);
        b[m][0] = p[0] + (q[0] - p[0]) * u, b[m][1] = p[1] + (q[1] - p[1]) * u, m++;
      }
    }
    for (i = 0, n = m; i < n; i++)
      a[i][0] = b[i][0], a[i][1] = b[i][1];
  }
  for (i = 0; i < n; i++) {
    const int q = i + 1 == n ? 0 : i + 1;
    sum += a[i][0] * a[q][1] - a[q][0] * a[i][1];
  }
  return size_of(sum);
}

void psx_sky_face_end(SkyCut *s) {
  if (!s->f.has_poly && !MUTANT(37))
    return;
  if (!s->out) {
    /* Seen edge-on a non-planar portal can fold back on itself. Reject
     * excessive coverage as well as a hole, for the entire face. */
    const double area = outline_area(&s->f);
    if (area < 0 || (!MUTANT(28) && s->f.drawn * 5 < area * 4) || (!MUTANT(31) && s->f.drawn * 5 > area * 6))
      refuse(s);
  }
  s->made.faces += !s->out;
  s->made.face_old += s->out;
  s->made.face_polys += s->l->n - s->first;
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
  if (m->portals || m->faces || m->face_old)
    snprintf(out, len,
             "sky cut: %u lists with a portal, %u portals' skies, %u polygons kept (at most %u in a list), %u left out for "
             "want of room, %u of them not the clipper's; %u vertices worked out, %u cuts, %u of them by the "
             "clipper's own pixel; %u portals' faces of %u polygons, %u faces left to the table; the walk: %u lists, %u "
             "with none; %u polygons answered, %u absent",
             m->lists, m->portals, m->polys, m->peak, m->full, m->odd, m->verts, m->cuts, m->own_t, m->faces,
             m->face_polys, m->face_old, r->lists, r->none, r->found, r->absent);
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
