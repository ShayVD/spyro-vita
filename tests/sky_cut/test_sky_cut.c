/* A portal's sky and its face, their corners at their own places (#381, #404, sky_cut.c): the rules
 * that keep one corner in one place, and which list a walk is answered from.
 * test_sky_cut_env.c runs the clipper itself.
 *
 *   test_sky_cut [-m MUTANT]
 *
 * The mutants (sky_cut.c MUTANT, each a case's own): 1 a cut's ends in the order
 * the triangle has them; 2 the clipper's fraction not turned round with them; 3 a
 * vertex worked out again for each triangle; 4 the crossing however far from the
 * clipper's corner; 5 ... or past the side's end; 6 a side parallel to the line has
 * no place; 7 a corner on the line isn't a crossing; 8 a full list keeps the part of
 * a portal that fitted; 10 the second portal starts the list again; 11 the list's id
 * not compared; 12 one list for both draws; 13 the half that waits has the other
 * half's corners; 14 a primitive written over not noticed; 15 a portal drawn twice
 * is kept twice; 16 a crossing with the depth at the clipper's fraction; 17 no crossing:
 * the place at the clipper's fraction of the exact side, not by its pixel; 18 a crossing
 * just 8 pixels away not taken; 19 the clipper's pixel from the side's other end, where
 * the triangle has it the other way round; 20 no crossing: the clipper's pixel itself,
 * not the line's point by it; 21 the same by a line of no length.
 * The face's: 22 a point off its pixel not noticed; 23 the half that waits lies on the
 * other half's lines; 24 a corner on two sides that meet goes to the nearest point of
 * one; 25 the rule's first form, where a side ends before the border: always its end;
 * 26 the faces left to the vertex table (test_sky_cut_env.c); 27 the rule's first form,
 * where two sides don't meet: the middle, however much they leave open;
 * 28 a face stays though its polygons leave the outline open; 29 a polygon turned
 * over counts as if it covered some of it; 30 always 240 rows; 31 excess
 * area allowed; 32 only the end checked; 33 x alone; 34 one pixel only;
 * 35 losing a queued half; 36 too many points; 37 empty faces counted;
 * 40 a clipped outline truncated at 31 points. */
#include "clip.h"
#include "psx_sky_cut.h"

#include <math.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

int g_sky_cut_mutant;
uintptr_t g_psx_arena_base = 0x10000000u;

static int s_fail, s_checks;
#define CHECK(c, ...)                                                                              \
  do {                                                                                             \
    s_checks++;                                                                                    \
    if (!(c) && s_fail++ < 20) {                                                                   \
      printf("sky cut FAIL: ");                                                                    \
      printf(__VA_ARGS__);                                                                         \
      putchar('\n');                                                                               \
    }                                                                                              \
  } while (0)

static uint32_t s_seed = 381;
static uint32_t rnd(void) { return (s_seed = s_seed * 1103515245u + 12345u) >> 8; }
static double real(double lo, double hi) { return lo + (hi - lo) * (rnd() & 0xFFFFF) / 0x100000; }

static uint32_t word(int x, int y) { return (uint32_t)(x & 0xFFFF) | (uint32_t)y << 16; }
static SkyCorner corner(double x, double y, double w) {
  SkyCorner c;
  memset(&c, 0, sizeof c);
  c.x = x, c.y = y, c.w = w;
  c.key = word((int)floor(x), (int)floor(y));
  c.made = c.ok = 1;
  return c;
}
static int same(const SkyCorner *a, const SkyCorner *b) {
  return !memcmp(&a->x, &b->x, sizeof a->x) && !memcmp(&a->y, &b->y, sizeof a->y) &&
         !memcmp(&a->w, &b->w, sizeof a->w) && a->key == b->key && a->ok == b->ok && a->clamped == b->clamped;
}

/* ---- one corner, one place ---- */

static void shared(void) {
  unsigned on = 0, own = 0, bad = 0, again = 0;
  int i;
  for (i = 0; i < 200000; i++) {
    const int flat = i % 4 == 0; /* a side nearly along the line */
    const double x0 = real(-200, 700), y0 = real(-100, 350);
    const SkyCorner a = corner(x0, y0, real(200, 60000));
    const SkyCorner b = corner(real(-200, 700), flat ? y0 + real(-1, 1) : real(-100, 350), real(200, 60000));
    const uint32_t e0 = word((int)real(0, 512), flat ? (int)y0 : (int)real(0, 240));
    const uint32_t e1 = word((int)real(0, 512), flat ? (int)y0 : (int)real(0, 240));
    /* the clipper's fraction: near the crossing where there is one, else any */
    const double nx = (short)(e0 >> 16) - (short)(e1 >> 16), ny = (short)e1 - (short)e0;
    const double da = nx * (a.x - (short)e0 - .5) + ny * (a.y - (short)(e0 >> 16) - .5);
    const double db = nx * (b.x - (short)e0 - .5) + ny * (b.y - (short)(e0 >> 16) - .5);
    const int t = da * db < 0 ? (int)(da / (da - db) * 4096) / 32 * 32 : (int)(rnd() % 4097);
    const uint32_t key = word((int)real(0, 512), (int)real(0, 240));
    SkyCorner p, q, p2, q2;
    if (psx_sky_cut_side(&p, &a, &b, e0, e1, t, key))
      on++;
    else
      own++;
    psx_sky_cut_side(&q, &b, &a, e0, e1, 4096 - t, key);
    bad += !same(&p, &q);
    /* what is left of the side, cut again at the outline's next line */
    {
      const uint32_t next = word((int)real(0, 512), (int)real(0, 240));
      psx_sky_cut_side(&p2, &p, &a, e1, next, t / 2, key + 1);
      psx_sky_cut_side(&q2, &a, &q, e1, next, 4096 - t / 2, key + 1);
      again += !same(&p2, &q2);
    }
  }
  CHECK(!bad, "shared: %u of 200000 cuts at another place for the triangle that has the side the other way round", bad);
  CHECK(!again, "shared: %u of 200000 cuts of a cut side at another place", again);
  CHECK(on > 20000 && own > 20000, "shared: %u crossings, %u by the clipper's pixel: one kind hardly tried", on, own);
}

/* ---- where a cut is ---- */

static int at(const SkyCorner *c, double x, double y) { return fabs(c->x - x) < 1e-9 && fabs(c->y - y) < 1e-9; }
static double depth(const SkyCorner *a, const SkyCorner *b, double f) { return 1 / ((1 - f) / a->w + f / b->w); }

static void places(void) {
  /* the line y = 50.5; a side from .25 above it to .75 below, over 200 pixels: they cross a quarter along, at 150 */
  const uint32_t e0 = word(0, 50), e1 = word(511, 50);
  const SkyCorner a = corner(100, 50.25, 1000), b = corner(300, 51.25, 4000), far_b = corner(300, 50.4375, 4000);
  const SkyCorner on_a = corner(120, 50.5, 700), out = corner(130, 90, 900), par = corner(300, 50.25, 4000);
  /* the same over 256 pixels, for places without rounding: the crossing is at 164, 4096 / 256 = 16 a pixel */
  const SkyCorner b256 = corner(356, 51.25, 4000);
  const uint32_t key = word(171, 51); /* the clipper's pixel, whatever it is */
  const double g = 0.25;
  const int near_t = (int)((g + 7.5 / 200) * 4096), far_t = (int)((g + 8.5 / 200) * 4096);
  SkyCorner c;
  int on, way;
  for (way = 0; way < 2; way++) {
#define CUT(p, q, t) \
  (way ? psx_sky_cut_side(&c, &(q), &(p), e0, e1, 4096 - (t), key) : psx_sky_cut_side(&c, &(p), &(q), e0, e1, (t), key))
#define BY_KEY at(&c, 171.5, 50.5) /* the line's point by it */
    on = CUT(a, b, near_t);
    CHECK(on && at(&c, 150, 50.5), "8 pixels: a crossing 7.5 from the clipper's corner not taken: %.4f %.4f", c.x, c.y);
    CHECK(fabs(c.w - depth(&a, &b, g)) < 1e-6, "8 pixels: the crossing's depth %.3f, not %.3f", c.w, depth(&a, &b, g));
    on = CUT(a, b, far_t);
    CHECK(!on && BY_KEY, "8 pixels: 8.5 from the clipper's corner, not by the clipper's pixel: %.4f %.4f", c.x, c.y);
    CHECK(fabs(c.w - depth(&a, &b, far_t / 4096.)) < 1e-6, "8 pixels: the clipper's fraction's depth %.3f", c.w);
    /* the limit itself, on both sides of the crossing, and 1/16 pixel past it */
    on = CUT(a, b256, 1024 + 128) && at(&c, 164, 50.5);
    on += CUT(a, b256, 1024 - 128) && at(&c, 164, 50.5);
    CHECK(on == 2, "the limit: %d of 2 crossings just 8 pixels away taken", on);
    on = CUT(a, b256, 1024 + 129) || !BY_KEY;
    on += CUT(a, b256, 1024 - 129) || !BY_KEY;
    CHECK(!on, "the limit: %d of 2 crossings 8.06 pixels away not by the clipper's pixel", on);
    /* the line is past the side's end, by a third of the side, and by next to nothing */
    on = CUT(a, far_b, 2048);
    CHECK(!on && BY_KEY && fabs(c.w - depth(&a, &far_b, 0.5)) < 1e-6, "past the end: %.4f %.4f, depth %.3f", c.x, c.y,
          c.w);
    {
      const SkyCorner before = corner(300, 50.4999, 4000);
      on = CUT(a, before, 4090);
      CHECK(!on && BY_KEY, "past the end: a crossing the side doesn't reach taken: %.4f %.4f", c.x, c.y);
    }
    on = CUT(a, par, 1024);
    CHECK(!on && c.ok && BY_KEY && fabs(c.w - depth(&a, &par, 0.25)) < 1e-6,
          "parallel: a side along the line isn't by the clipper's pixel: ok %d, %.4f %.4f %.3f", c.ok, c.x, c.y, c.w);
    /* a corner on the line is the cut, whatever the clipper's rounding made of it */
    on = CUT(on_a, out, 120);
    CHECK(on && at(&c, 120, 50.5) && fabs(c.w - 700) < 1e-9, "on the line: the corner is at %.4f %.4f, depth %.3f", c.x,
          c.y, c.w);
    on = CUT(out, on_a, 4096 - 120);
    CHECK(on && at(&c, 120, 50.5) && fabs(c.w - 700) < 1e-9, "on the line: the corner is at %.4f %.4f, depth %.3f", c.x,
          c.y, c.w);
#undef CUT
#undef BY_KEY
  }
  /* the same by a slanting line, 3 down for 4 along, from 100 40 to 140 70, and a side parallel to it: a pixel on the line
   * keeps its centre, another gets the point straight across. So too at the end of the outline's side and past it, where
   * the clipper's pixel can be */
  {
    const uint32_t s0 = word(100, 40), s1 = word(140, 70);
    static const struct {
      int x, y;
      double px, py;
    } k_by[] = {{120, 55, 120.5, 55.5}, {121, 54, 120.66, 55.62}, {140, 70, 140.5, 70.5},
                {139, 71, 140.34, 70.38}, {100, 40, 100.5, 40.5}, {144, 73, 144.5, 73.5}};
    const SkyCorner p = corner(104.5, 41.5, 1000), q = corner(144.5, 71.5, 4000);
    unsigned i;
    for (i = 0; i < sizeof k_by / sizeof *k_by; i++)
      for (way = 0; way < 2; way++) {
        const uint32_t k = word(k_by[i].x, k_by[i].y);
        on = way ? psx_sky_cut_side(&c, &q, &p, s0, s1, 4096 - 1024, k) : psx_sky_cut_side(&c, &p, &q, s0, s1, 1024, k);
        CHECK(!on && c.ok && at(&c, k_by[i].px, k_by[i].py) && fabs(c.w - depth(&p, &q, .25)) < 1e-6,
              "by the line: from pixel %d %d a corner at %.4f %.4f, depth %.3f, not at %.4f %.4f", k_by[i].x, k_by[i].y, c.x,
              c.y, c.w, k_by[i].px, k_by[i].py);
      }
    /* an outline's side of no length has no line: the pixel */
    on = psx_sky_cut_side(&c, &p, &q, s0, s0, 1024, key);
    CHECK(!on && at(&c, 171.5, 51.5), "no length: the corner is at %.4f %.4f", c.x, c.y);
  }
  /* no fraction (a side parallel to the line on whole pixels), or an end behind the eye: no place */
  psx_sky_cut_side(&c, &a, &b, e0, e1, SKY_CUT_NO_T, 1);
  CHECK(!c.ok, "no fraction: a place");
  {
    SkyCorner eye = a;
    eye.ok = 0, eye.clamped = 1;
    psx_sky_cut_side(&c, &b, &eye, e0, e1, 100, 1);
    CHECK(!c.ok && c.clamped, "an end behind the eye: ok %d, clamped %d", c.ok, c.clamped);
  }
}

/* ---- the lists ---- */

enum { STEP = 0x1C, FIRST = 0x20000 }; /* a POLY_G3's bytes */
static const void *prim(uint32_t i) { return (const void *)(g_psx_arena_base + FIRST + i * STEP); }
static uint32_t ofs(uint32_t i) { return FIRST + i * STEP; }

/* native_draw.c nd_list_linked's id */
static uint32_t next_id(uint32_t id) {
  const uint32_t cur = (id >> 11 & 1) ^ 1;
  return 0x4E4000u | cur << 11 | (((id & 0x7FFu) + 1) & 0x7FFu);
}

/* a sector of three vertices, whose places tell which draw and polygon they are from */
static void tri_at(SkyCut *s, uint32_t tag, uint32_t i, uint32_t xy[3]) {
  int k;
  for (k = 0; k < 3; k++) {
    const int X = (int)((i * 7 + (uint32_t)k * 31) % 400) - 200, Y = (int)((tag * 13 + (uint32_t)k * 17) % 200) - 100;
    const int Z = 341 * 2;
    const long long m1 = (long long)X * 2 * 4096 + 2048, m2 = (long long)Y * 2 * 4096 + 1024; /* X + .25, Y + .125 */
    xy[k] = word(256 + X, 120 + Y);
    psx_sky_cut_vertex(s, (uint32_t)k, m1, m2, (long long)Z * 4096, (uint32_t)Z, 0, xy[k]);
  }
}
/* the context keeps where a draw's id is, as the game's cursor holds it: each thread's own */
static const uint32_t *now(uint32_t id) {
  static _Thread_local uint32_t s_now;
  s_now = id;
  return &s_now;
}
/* polygons from..to of a portal */
static void portal(SkyCut *s, uint32_t id, uint32_t tag, uint32_t from, uint32_t to) {
  uint32_t i, xy[3];
  psx_sky_cut_begin(s, now(id), prim(from), 256 << 16, 120 << 16, 341);
  for (i = from; i < to; i++) {
    tri_at(s, tag, i, xy);
    psx_sky_cut_tri(s, 0, 1, 2);
    psx_sky_cut_put(s, prim(i), xy);
  }
  psx_sky_cut_end(s);
}
/* how many of from..to are answered, each with its own places */
static uint32_t answered(SkyCut *s, uint32_t id, uint32_t tag, uint32_t from, uint32_t to, uint32_t *wrong) {
  uint32_t i, n = 0;
  int k;
  for (i = from; i < to; i++) {
    const SkyCutPoly *p;
    uint32_t xy[3];
    for (k = 0; k < 3; k++)
      xy[k] = word(256 + (int)((i * 7 + (uint32_t)k * 31) % 400) - 200, 120 + (int)((tag * 13 + (uint32_t)k * 17) % 200) - 100);
    if (!(p = psx_sky_cut_find(s, id, ofs(i), psx_sky_cut_mark(xy[0], xy[1], xy[2]))))
      continue;
    n++;
    for (k = 0; k < 3; k++)
      if (p->v[k].dx != -0.25f || p->v[k].dy != -0.375f || p->v[k].w != 682.f)
        ++*wrong;
  }
  return n;
}

static void lists(void) {
  SkyCut *const s = g_sky_cut;
  uint32_t id = 0x4E4000u, wrong = 0, a, b, c, none, absent, full;
  /* two portals in one draw, a face between them */
  portal(s, id, 1, 0, 100);
  portal(s, id, 1, 110, 150);
  a = answered(s, id, 1, 0, 100, &wrong), b = answered(s, id, 1, 110, 150, &wrong);
  CHECK(a == 100 && b == 40 && !wrong, "two portals: %u of 100 and %u of 40 answered, %u corners wrong", a, b, wrong);
  absent = s->read.absent;
  a = answered(s, id, 1, 100, 110, &wrong);
  CHECK(a == 0 && s->read.absent == absent + 10, "not a sky's: %u of 10 answered, %u counted", a, s->read.absent - absent);
  /* backwards: nothing goes by the order */
  for (a = 0, b = 150; b-- > 0;)
    a += answered(s, id, 1, b, b + 1, &wrong);
  CHECK(a == 140 && !wrong, "any order: %u of 140 answered, %u corners wrong", a, wrong);
  /* a primitive written over by another */
  a = answered(s, id, 2, 0, 100, &wrong);
  CHECK(a == 0, "written over: %u of 100 answered", a);
  /* drawn a second time from the same place (--fast-render-check) */
  portal(s, id, 1, 110, 150);
  a = answered(s, id, 1, 0, 150, &wrong);
  CHECK(a == 140 && s->list[SKY_CUT_SET(id)]->n == 140 && !wrong, "drawn twice: %u answered, %u kept, %u wrong", a,
        s->list[SKY_CUT_SET(id)]->n, wrong);
  /* two draws later, with no portal: the same list and addresses, and none is its */
  id = next_id(next_id(id));
  none = s->read.none;
  a = answered(s, id, 1, 0, 150, &wrong);
  CHECK(a == 0 && s->read.none == none + 1, "no portal: %u answered, %u draws counted", a, s->read.none - none);
  /* a full list: the portal that doesn't fit isn't kept at all, a later one that does is */
  id = next_id(id);
  full = s->made.full;
  portal(s, id, 3, 0, SKY_CUT_POLYS - 500);
  portal(s, id, 3, SKY_CUT_POLYS - 500, SKY_CUT_POLYS + 200);
  portal(s, id, 3, SKY_CUT_POLYS + 200, SKY_CUT_POLYS + 700);
  a = answered(s, id, 3, 0, SKY_CUT_POLYS - 500, &wrong);
  b = answered(s, id, 3, SKY_CUT_POLYS - 500, SKY_CUT_POLYS + 200, &wrong);
  c = answered(s, id, 3, SKY_CUT_POLYS + 200, SKY_CUT_POLYS + 700, &wrong);
  CHECK(a == SKY_CUT_POLYS - 500 && b == 0 && c == 500 && s->made.full == full + 700 && !wrong,
        "full: %u, %u and %u answered, %u left out, %u corners wrong", a, b, c, s->made.full - full, wrong);
  /* the presenter's own buffer, outside the game's memory */
  {
    const uintptr_t was = g_psx_arena_base;
    g_psx_arena_base = 0x70000000u;
    CHECK(psx_sky_cut_at(was + 0x1234, 0) == (uint32_t)(was + 0x1234), "address: outside the game's memory");
    CHECK(psx_sky_cut_at(g_psx_arena_base + 0x1234, 0) == 0x1234 && psx_sky_cut_at(was + 0x1234, was) == 0x1234,
          "address: in the game's memory, or in the walk's copy");
    g_psx_arena_base = was;
  }
  /* the id DrawOTag is given, from the one after it, all the way round */
  {
    uint32_t bad = 0;
    for (a = 0, id = 0x4E4000u; a < 5000; a++) {
      b = next_id(id);
      bad += psx_sky_cut_linked(b) != id || SKY_CUT_SET(b) == SKY_CUT_SET(id);
      id = b;
    }
    CHECK(!bad, "ids: %u of 5000 not the one before", bad);
  }
}

/* a vertex three triangles share, a corner the GTE clamped, one behind the eye */
static void corners(void) {
  SkyCut *const s = g_sky_cut;
  const uint32_t id = 0x4E4123u;
  const SkyCutPoly *p[3];
  uint32_t xy[5], tri[3], i;
  int k;
  static const uint8_t k_tri[3][3] = {{0, 1, 2}, {0, 2, 3}, {4, 0, 3}};
  psx_sky_cut_begin(s, now(id), prim(0), 256 << 16, 120 << 16, 341);
  for (i = 0; i < 5; i++) {
    const long long m1 = 123457LL * (int)(i + 1), m2 = -98765LL * (int)i, m3 = i == 4 ? -4096 : 1234567;
    xy[i] = word((int)floor(256 + (double)m1 * 341 / 1234567), (int)floor(120 + (double)m2 * 341 / 1234567));
    psx_sky_cut_vertex(s, i, m1, m2, m3, i == 4 ? 0 : 301, i == 3 ? 1u << 14 : 0, xy[i]);
  }
  for (i = 0; i < 3; i++) {
    psx_sky_cut_tri(s, k_tri[i][0], k_tri[i][1], k_tri[i][2]);
    for (k = 0; k < 3; k++)
      tri[k] = xy[k_tri[i][k]];
    psx_sky_cut_put(s, prim(i), tri);
  }
  psx_sky_cut_end(s);
  for (i = 0; i < 3; i++) {
    for (k = 0; k < 3; k++)
      tri[k] = xy[k_tri[i][k]];
    p[i] = psx_sky_cut_find(s, id, ofs(i), psx_sky_cut_mark(tri[0], tri[1], tri[2]));
    CHECK(p[i] != NULL, "corners: triangle %u not answered", i);
    if (!p[i])
      return;
  }
  CHECK(!memcmp(&p[0]->v[0], &p[1]->v[0], 12) && !memcmp(&p[0]->v[0], &p[2]->v[1], 12) &&
            !memcmp(&p[0]->v[2], &p[1]->v[1], 12),
        "one vertex, one place: %.6f %.6f, %.6f %.6f, %.6f %.6f", p[0]->v[0].dx, p[0]->v[0].dy, p[1]->v[0].dx,
        p[1]->v[0].dy, p[2]->v[1].dx, p[2]->v[1].dy);
  CHECK(p[1]->v[2].w < 0 && p[1]->v[0].w > 0, "clamped: depths %.3f %.3f", p[1]->v[2].w, p[1]->v[0].w);
  CHECK(p[2]->v[0].w == 0 && p[2]->v[0].dx == 0, "behind the eye: depth %.3f", p[2]->v[0].w);
}

/* ---- the clipper's six cases ---- */

static double area(const SkyCorner *t) {
  return (t[1].x - t[0].x) * (t[2].y - t[0].y) - (t[2].x - t[0].x) * (t[1].y - t[0].y);
}
/* what is on the line's inner side (y below 100.5) of a triangle, twice its area */
static double inside(const SkyCorner *t) {
  double x[8], y[8], a = 0;
  int i, n = 0;
  for (i = 0; i < 3; i++) {
    const SkyCorner *const p = &t[i], *const q = &t[(i + 1) % 3];
    if (p->y > 100.5)
      x[n] = p->x, y[n++] = p->y;
    if ((p->y > 100.5) != (q->y > 100.5))
      x[n] = p->x + (q->x - p->x) * (100.5 - p->y) / (q->y - p->y), y[n++] = 100.5;
  }
  for (i = 0; i < n; i++)
    a += x[i] * y[(i + 1) % n] - x[(i + 1) % n] * y[i];
  return a;
}

static void split(void) {
  SkyCut *const s = g_sky_cut;
  const uint32_t e0 = word(0, 100), e1 = word(511, 100);
  unsigned tried[8] = {0}, bad = 0;
  int i, k;
  for (i = 0; i < 20000; i++) {
    SkyCorner t[3];
    double want, got;
    uint32_t out = 0;
    int f[3], from, to, q[2][2], m = 0;
    for (k = 0; k < 3; k++) {
      t[k] = corner(real(0, 512), k == i % 3 || (k == (i + 1) % 3 && i % 2) ? real(0, 95) : real(106, 240), real(100, 9000));
      out |= t[k].y < 100.5 ? 8u << k : 0;
    }
    if (!out || out == 0x38)
      continue;
    tried[out >> 3]++;
    /* the two sides cut, each from its inner corner: ClipSky's order is the table's to know; the
     * fraction only has to be near */
    for (from = 0; from < 3; from++)
      for (to = 0; to < 3; to++)
        if (!(out & 8u << from) && (out & 8u << to) && m < 2)
          q[m][0] = from, q[m++][1] = to;
    /* (the cases with one inner corner cut to the lower corner first; those with one outer corner
     * follow the clipper's own order, 1-0 2-0, 2-1 0-1, 0-2 1-2) */
    if (out == 0x10)
      q[0][0] = 2, q[0][1] = 1, q[1][0] = 0, q[1][1] = 1;
    for (k = 0; k < 2; k++) {
      const SkyCorner *const a = &t[q[k][0]], *const b = &t[q[k][1]];
      f[k] = (int)((100.5 - a->y) / (b->y - a->y) * 4096);
    }
    want = inside(t);
    s->out = 0;
    s->l = s->list[0];
    memcpy(s->t, t, sizeof t);
    psx_sky_cut_split(s, out, e0, e1, 11, 12, f[0], f[1], 5);
    got = area(s->t);
    if (out == 0x08 || out == 0x10 || out == 0x20) {
      psx_sky_cut_half(s, 5);
      got += area(s->t);
      bad += s->t[0].key != 12 || s->t[1].key != 11;
    }
    bad += fabs(got - want) > 1e-6 * fabs(want) + 1e-6;
  }
  CHECK(!bad, "split: %u triangles' pieces don't make up what is inside", bad);
  for (k = 1; k < 7; k++)
    CHECK(tried[k] > 1000, "split: case %d tried %u times", k * 8, tried[k]);
}

/* ---- a side nearly along the line, from both of its triangles ---- */

/* ClipSky's cuts, by the corners outside: from, to, twice */
static const int k_cuts[7][4] = {{0}, {1, 0, 2, 0}, {2, 1, 0, 1}, {2, 0, 2, 1}, {0, 2, 1, 2}, {1, 0, 1, 2}, {0, 1, 0, 2}};

/* cuts t as the clipper does; the corners of what is left into c (3, or 6 with the half that waits) */
static int cut_tri(SkyCut *s, const SkyCorner *t, uint32_t e0, uint32_t e1, SkyCorner *c) {
  uint32_t out = 0, q[2];
  const int *k;
  int i, f[2];
  for (i = 0; i < 3; i++)
    out |= sky_cut_test_inner(t[i].key, e0, e1) ? 0 : 8u << i;
  if (!out || out == 0x38)
    return 0;
  k = k_cuts[out >> 3];
  for (i = 0; i < 2; i++)
    q[i] = sky_cut_test_clip(t[k[2 * i]].key, t[k[2 * i + 1]].key, e0, e1, &f[i]);
  s->out = 0;
  s->l = s->list[0];
  memcpy(s->t, t, 3 * sizeof *t);
  psx_sky_cut_split(s, out, e0, e1, q[0], q[1], f[0], f[1], 5);
  memcpy(c, s->t, 3 * sizeof *c);
  if (out != 0x08 && out != 0x10 && out != 0x20)
    return 3;
  psx_sky_cut_half(s, 5);
  memcpy(c + 3, s->t, 3 * sizeof *c);
  return 6;
}

static void neighbours(void) {
  SkyCut *const s = g_sky_cut;
  unsigned n = 0, turned = 0, own = 0, apart = 0, off = 0, i;
  double most = 0, moved = 0;
  for (i = 0; i < 200000; i++) {
    /* the line, turned any way; the side's ends' pixels on its two sides, 0 to 3 pixels from it and 20 to 300 apart, and
     * their places up to 5 pixels along from them, as an end that is a cut itself can be */
    const double turn = real(0, 6.283185), cx = cos(turn), cy = sin(turn);
    const uint32_t e0 = word((int)(256 - 200 * cx), (int)(120 - 200 * cy)), e1 = word((int)(256 + 200 * cx), (int)(120 + 200 * cy));
    SkyCorner end[2], tri[2][3], got[2][6], side;
    int j, k, m[2], f, found[2] = {0, 0}, from;
    uint32_t q;
    for (j = 0; j < 2; j++) {
      const double along = j ? real(20, 150) : real(-150, -20), over = j ? real(0, 3) : real(-3, 0), slip = real(-5, 5);
      const double x = 256.5 + cx * along - cy * over, y = 120.5 + cy * along + cx * over;
      end[j] = corner(x, y, real(200, 9000));
      end[j].x += cx * slip, end[j].y += cy * slip;
    }
    if (sky_cut_test_inner(end[0].key, e0, e1) == sky_cut_test_inner(end[1].key, e0, e1))
      continue;
    /* the two triangles: the side at any two of their corners, the one's the other way round of the other's */
    for (j = 0; j < 2; j++) {
      const int at0 = (int)(rnd() % 3), at1 = (at0 + (j ? 2 : 1)) % 3;
      const double over = (j ? 1 : -1) * real(10, 60);
      tri[j][at0] = end[0], tri[j][at1] = end[1];
      tri[j][3 - at0 - at1] = corner(256.5 - cy * over, 120.5 + cx * over, real(200, 9000));
      m[j] = cut_tri(s, tri[j], e0, e1, got[j]);
    }
    from = sky_cut_test_inner(end[1].key, e0, e1);
    q = sky_cut_test_clip(end[from].key, end[!from].key, e0, e1, &f);
    n++;
    if (psx_sky_cut_side(&side, &end[from], &end[!from], e0, e1, f, q))
      continue;
    own++;
    /* the place: the line's point nearest to the pixel's centre, straight across from it; the depth: the exact side's at
     * the clipper's fraction */
    {
      const double nx = (short)(e0 >> 16) - (short)(e1 >> 16), ny = (short)e1 - (short)e0, len = sqrt(nx * nx + ny * ny);
      const double px = (short)q + .5 - side.x, py = (short)(q >> 16) + .5 - side.y;
      const double d = fabs(nx * (side.x - (short)e0 - .5) + ny * (side.y - (short)(e0 >> 16) - .5)) / len;
      const double w = depth(&end[from], &end[!from], (f < 0 ? 0 : f > 4096 ? 4096 : f) / 4096.);
      most = d > most ? d : most;
      moved = hypot(px, py) > moved ? hypot(px, py) : moved;
      off += fabs(nx * py - ny * px) / len > 1e-9 || fabs(side.w / w - 1) > 1e-9;
    }
    for (j = 0; j < 2; j++)
      for (k = 0; k < m[j]; k++)
        found[j] |= same(&got[j][k], &side);
    apart += !found[0] || !found[1];
    for (j = 0, k = 0; j < 2; j++) {
      int a = 0, b = 0, c;
      for (c = 0; c < 3; c++)
        a = same(&tri[j][c], &end[0]) ? c : a, b = same(&tri[j][c], &end[1]) ? c : b;
      k += a < b;
    }
    turned += k == 1;
  }
  CHECK(!apart, "neighbours: %u of %u corners by the clipper's pixel at another place in one of the side's two triangles", apart, own);
  CHECK(!off, "neighbours: %u of %u not straight across from the clipper's pixel, with the depth at its fraction", off, own);
  CHECK(most < 1e-9, "neighbours: a corner %.4f pixels off the line", most);
  CHECK(moved < 2, "neighbours: a corner %.4f pixels from the clipper's pixel", moved);
  CHECK(own > 20000 && turned > 5000, "neighbours: %u sides, %u by the clipper's pixel, %u the other way round: hardly tried", n, own, turned);
  printf("neighbours: %u sides nearly along the line, %u corners by the clipper's pixel (%u with the side the other way round in "
         "the two triangles), at most %.4f pixels from it and %.1e off the line\n", n, own, turned, moved, most);
}

/* ---- a portal's face (#404) ---- */

/* an outline's points on screen, the sides that start from its first ones */
static void outline(SkyFace *f, const double (*p)[2], int n, int sides, int turn) {
  int i;
  memset(f, 0, sizeof *f);
  f->points = n, f->sides = sides, f->turn = turn;
  for (i = 0; i < n; i++)
    f->x[i] = p[i][0], f->y[i] = p[i][1];
  for (i = 0; i < sides; i++)
    f->from[i] = (uint8_t)i;
}
static void placed(const char *what, const SkyFace *f, uint32_t on, int px, int py, double x, double y) {
  double gx, gy;
  psx_sky_face_place(f, on, word(px, py), &gx, &gy);
  CHECK(fabs(gx - x) < 1e-3 && fabs(gy - y) < 1e-3, "%s: %d %d at %.3f %.3f, not %.3f %.3f", what, px, py, gx, gy, x, y);
}
static void face_places(void) {
  /* a door 7 pixels wide, as the 4,000 draws of test_sky_cut_env.c had it */
  static const double door[13][2] = {{403.41, 116.73}, {410.63, 115.18}, {410.27, 101.92}, {409.86, 97.64}, {409.14, 94.12},
                                     {408.24, 91.71},  {407.23, 90.53},  {406.16, 90.61},  {405.19, 91.94}, {404.38, 94.28},
                                     {403.75, 97.42},  {403.32, 101.16}, {403.18, 105.18}};
  /* ... and one whose right side ends 11 pixels under the picture's upper border */
  static const double tall[5][2] = {{219.07, 71.05}, {411.91, 87.30}, {415.71, 10.67}, {413.22, -18.77}, {234.30, -133.09}};
  static const double flat[5][2] = {{100, 50}, {200, 60}, {205, 1.2}, {150, -5}, {90, -4}};
  static const double wide[4][2] = {{-20, 30}, {600, 60}, {590, 300}, {-10, 280}};
  SkyFace f;
  int i;
  outline(&f, door, 13, 13, 1);
  /* two sides that meet, however far off the pixel is: their point */
  placed("face, two sides that meet", &f, 1u << 0 | 1u << 1, 412, 117, 410.63, 115.18);
  placed("face, two sides that meet", &f, 1u << 0 | 1u << 12, 402, 109, 403.41, 116.73);
  placed("face, two sides that meet", &f, 1u << 0 | 1u << 1 | 1u << 3, 409, 114, 410.63, 115.18);
  /* one side: its point nearest the pixel, not past its end */
  placed("face, one side", &f, 1u << 1, 409, 107, 410.4208, 107.4750);
  placed("face, one side", &f, 1u << 1, 409, 90, 410.27, 101.92);
  /* a side cut off between the two (in whole pixels it is upright, and the next one's line runs down through the door's
   * foot): the outline's point by the pixel, not the middle of the 18 pixels between them */
  placed("face, an opening", &f, 1u << 0 | 1u << 3, 409, 114, 410.6111, 114.4703);
  placed("face, an opening", &f, 1u << 11 | 1u << 0, 402, 114, 403.3653, 114.4829);
  /* ... a short one: the middle */
  placed("face, a short opening", &f, 1u << 5 | 1u << 7, 407, 90, (407.23 + 406.16) / 2, (90.53 + 90.61) / 2);
  /* the same outline the other way round */
  {
    double back[13][2];
    for (i = 0; i < 13; i++)
      back[i][0] = door[12 - i][0], back[i][1] = door[12 - i][1];
    outline(&f, back, 13, 13, -1);
    placed("face, turned: two sides that meet", &f, 1u << 12 | 1u << 11, 412, 117, 410.63, 115.18);
    placed("face, turned: an opening", &f, 1u << 12 | 1u << 9, 409, 114, 410.6111, 114.4703);
  }
  outline(&f, tall, 5, 3, 1);
  placed("face, a side that ends before the border", &f, 1u << 1 | SKY_FACE_TOP, 414, 0, 414.8075, 0);
  placed("face, the border", &f, 1u << 2 | SKY_FACE_TOP, 414, 0, 414.8075, 0);
  /* ... its end, when the outline crosses the border further off */
  outline(&f, flat, 5, 3, 1);
  placed("face, a side's end by the border", &f, 1u << 1 | SKY_FACE_TOP, 205, 0, 205, 1.2);
  outline(&f, wide, 4, 4, 1);
  placed("face, the border", &f, 1u << 0 | SKY_FACE_LEFT, 0, 31, 0, 30.9677);
  placed("face, the border", &f, 1u << 0 | SKY_FACE_RIGHT, 512, 55, 512.5, 55.7661);
  placed("face, the picture's corner", &f, SKY_FACE_RIGHT | SKY_FACE_BOTTOM, 512, 240, 512.5, 240.5);
  placed("face, the picture's corner", &f, SKY_FACE_LEFT | SKY_FACE_TOP, 0, 0, 0, 0);
}

/* a face of so many polygons in the list of id, at i on; its outline: 4 points 300 units away, and what is wrong with it */
enum { FACE_RIGHT, FACE_BEHIND, FACE_CLAMPED, FACE_OTHER, FACE_SIDES, FACE_WAIT, FACE_OPEN, FACE_FOLD };
static void face(SkyCut *s, uint32_t id, uint32_t at, uint32_t n, int wrong) {
  static const int k[4][2] = {{-60, -50}, {60, -50}, {60, 50}, {-60, 50}};
  const uint32_t xy[3] = {word(100, 20), word(300, 20), word(300, 200)};
  uint32_t w[4], i;
  const int sides = wrong == FACE_SIDES ? SKY_FACE_SIDES + 1 : 4;
  for (i = 0; i < 4; i++)
    w[i] = word((int)floor(256.25 + k[i][0] * 341 / 300.), (int)floor(120.25 + k[i][1] * 341 / 300.));
  if (psx_sky_face_outline(s, sides, sides)) {
    for (i = 0; i < 4; i++) {
      s->f.m[i][0] = k[i][0] * 4096, s->f.m[i][1] = k[i][1] * 4096, s->f.m[i][2] = 300 * 4096;
      s->f.from[i] = (uint8_t)i;
    }
    s->f.turn = 1;
  }
  if (wrong == FACE_BEHIND) { /* (mirrored on screen, as the plain sum has it) */
    for (i = 0; i < 3; i++)
      s->f.m[2][i] = -s->f.m[2][i];
  }
  if (wrong == FACE_CLAMPED)
    w[1] = word(1023, 63);
  psx_sky_face_begin(s, now(id), prim(at), (int)(256.25 * 65536), (int)(120.25 * 65536), 341,
                     wrong == FACE_OTHER ? 3 : sides);
  for (i = 0; i < 4; i++)
    psx_sky_face_side(s, (int)i, w[i], w[(i + 1) & 3]);
  const uint32_t screen[] = {0, word(512, 0), word(512, 240)};
  psx_sky_face_tri(s, screen);
  if (wrong == FACE_WAIT) {
    psx_sky_face_split(s, 0x08, 1, SKY_CUT_WAIT);
    CHECK(s->out, "face queue overflow accepted");
    if (s->out)
      psx_sky_face_half(s, SKY_CUT_WAIT);
  }
  if (wrong == FACE_OPEN) /* all on one side: nothing of the outline is covered */
    s->f.on[0] = s->f.on[1] = s->f.on[2] = 1;
  if (wrong == FACE_FOLD) { /* seven tenths of the outline, and two tenths turned over */
    const uint32_t two[2][3] = {{word(100, 60), word(290, 60), word(290, 174)}, {word(100, 60), word(100, 114), word(215, 114)}};
    for (n = 2, i = 0; i < 2; i++)
      psx_sky_face_put(s, prim(at + i), two[i]);
  }
  for (i = at; i < at + n && wrong != FACE_FOLD; i++) {
    /* Only the first triangle covers area. Keep the others on one edge
     * so the list-capacity fixture does not draw the same area n times. */
    if (i != at)
      s->f.on[0] = s->f.on[1] = s->f.on[2] = 1;
    psx_sky_face_put(s, prim(i), xy);
  }
  psx_sky_face_end(s);
}
static uint32_t face_answered(SkyCut *s, uint32_t id, uint32_t from, uint32_t to) {
  const uint32_t mark = psx_sky_cut_mark(word(100, 20), word(300, 20), word(300, 200));
  uint32_t i, n = 0;
  for (i = from; i < to; i++) {
    const SkyCutPoly *const p = psx_sky_cut_find(s, id, ofs(i), mark);
    n += p && p->v[0].w == 0 && p->v[1].w == 0 && p->v[2].w == 0;
  }
  return n;
}
/* A rectangle extending below the NTSC picture. Its visible height is
 * 20 on NTSC and 36 on PAL. Compare actual polygon area in both modes. */
static void face_limits(void) {
  SkyCut *s = g_sky_cut;
  uint32_t id = 0x4D4000u;
  CHECK(!psx_sky_face_outline(s, SKY_FACE_SIDES + 1, 4), "face accepted too many points");
  for (int i = 0; i < 4; i++) {
    const int height = i == 1 ? 256 : 240;
    const uint32_t screen[] = {0, word(512, 0), word(512, height)};
    const uint32_t xy[] = {word(100, 220), word(i == 2 ? 150 : 140, 220), word(140, 240)};
    const unsigned kept = s->made.faces, old = s->made.face_old;
    psx_sky_face_outline(s, 4, 4);
    s->f.turn = 1;
    for (int j = 0; j < 4; j++) {
      s->f.from[j] = j;
      s->f.m[j][0] = (j == 1 || j == 2 ? 120 : 100) * 4096;
      s->f.m[j][1] = (j < 2 ? 220 : 260) * 4096;
      s->f.m[j][2] = 4096;
    }
    id = next_id(id);
    psx_sky_face_begin(s, now(id), prim(0), 32768, 32768, 1, 4);
    psx_sky_face_tri(s, screen);
    if (i != 3) {
      s->f.on[0] = s->f.on[1] = s->f.on[2] = 0;
      psx_sky_face_put(s, prim(0), xy);
    }
    psx_sky_face_end(s);
    CHECK(s->made.faces == kept + (i == 0) && s->made.face_old == old + (i == 1 || i == 2) &&
          s->l->n == (unsigned)(i == 0), "face area case %d", i);
  }
  /* A skipped side can leave a clamped point at just one end of an edge. */
  for (int i = 0; i < 4; i++) {
    s->out = 0;
    s->f.x[0] = i == 0 ? 1062.5 : 1023.5;
    s->f.y[0] = i == 1 ? 222.5 : 220.5;
    s->f.x[1] = i == 2 ? 122.5 : 120.5;
    s->f.y[1] = 220.5;
    if (i == 3)
      s->f.x[0] -= 1.5, s->f.y[1] += 1.5;
    psx_sky_face_side(s, 0, word(1023, 220), word(120, 220));
    CHECK(s->out == (i != 3), "face endpoint case %d", i);
  }
  /* Clipping four or twelve left-facing teeth adds one point per tooth.
   * The first outline just fits (twice its area is 10000 + 4 * 60).
   * The second needs 40 points. Its first 31 alone give 600 instead of
   * 10720: a polygon that small must not pass the area check. */
  for (int teeth = 4; teeth <= 12; teeth += 8) {
    const uint32_t xy[] = {word(10, 10), word(30, 10), word(10, 40)};
    const uint32_t screen[] = {0, word(512, 0), word(512, 240)};
    psx_sky_face_outline(s, 28, 28);
    for (int j = 0; j < 28; j++) {
      s->f.from[j] = j;
      s->f.m[j][0] = (j >= 26 ? 110 : (j & 1) && j < 2 * teeth ? -10 : 10) * 4096;
      s->f.m[j][1] = (j == 27 ? 10 : j == 26 ? 60 : 10 + 2 * j) * 4096;
      s->f.m[j][2] = 4096;
    }
    id = next_id(id);
    psx_sky_face_begin(s, now(id), prim(0), 0, 0, 1, 28);
    psx_sky_face_tri(s, screen);
    s->f.on[0] = s->f.on[1] = s->f.on[2] = 0;
    psx_sky_face_put(s, prim(0), xy);
    s->f.drawn = teeth == 4 ? 10240 : 600;
    psx_sky_face_end(s);
    CHECK(s->out == (teeth == 12) && s->l->n == (unsigned)(teeth == 4),
          "clipped outline with %d teeth", teeth);
  }
}

static void face_lists(void) {
  static const char *const k_what[] = {"", "a point behind the eye", "a point the GTE clamped", "another outline's sides",
                                       "too many sides", "no room for the half that waits", "its outline open", "a fold"};
  SkyCut *const s = g_sky_cut;
  uint32_t id = 0x4E4000u, wrong = 0, a, b, c, kept = s->made.faces, old = s->made.face_old;
  int i;
  /* each before its own sky, as they are drawn */
  face(s, id, 0, 6, FACE_RIGHT);
  portal(s, id, 1, 7, 60);
  face(s, id, 61, 9, FACE_RIGHT);
  a = face_answered(s, id, 0, 6), b = face_answered(s, id, 61, 70), c = answered(s, id, 1, 7, 60, &wrong);
  CHECK(a == 6 && b == 9 && c == 53 && !wrong && s->made.faces == kept + 2 && s->made.face_old == old,
        "faces: %u of 6, %u of 9 and %u of the sky's 53 answered", a, b, c);
  /* all or none */
  for (i = FACE_BEHIND; i <= FACE_FOLD; i++) {
    id = next_id(id);
    old = s->made.face_old;
    portal(s, id, 1, 0, 20);
    face(s, id, 21, 8, i);
    portal(s, id, 1, 30, 50);
    a = face_answered(s, id, 21, 29), b = answered(s, id, 1, 0, 20, &wrong) + answered(s, id, 1, 30, 50, &wrong);
    CHECK(a == 0 && b == 40 && !wrong && s->made.face_old == old + 1,
          "face, %s: %u of 8 answered, %u of the skies' 40, %u faces left to the table", k_what[i], a, b, s->made.face_old - old);
  }
  /* a full list: none of the face that doesn't fit, all of what was there and of the next that does */
  id = next_id(id);
  portal(s, id, 1, 0, SKY_CUT_POLYS - 10);
  face(s, id, SKY_CUT_POLYS, 20, FACE_RIGHT);
  face(s, id, SKY_CUT_POLYS + 30, 10, FACE_RIGHT);
  a = answered(s, id, 1, 0, SKY_CUT_POLYS - 10, &wrong);
  b = face_answered(s, id, SKY_CUT_POLYS, SKY_CUT_POLYS + 20);
  c = face_answered(s, id, SKY_CUT_POLYS + 30, SKY_CUT_POLYS + 40);
  CHECK(a == SKY_CUT_POLYS - 10 && b == 0 && c == 10 && !wrong, "face, a full list: %u, %u and %u answered", a, b, c);
}

/* ---- the threads ----
 * As the game has them (psx_sky_cut.h): the game thread draws a list, links it
 * (its id moves on), waits for the walk before, hands the list over with its id,
 * and draws the next while the walk's thread reads this one. Some lists have no
 * portal, and some are walked by the game thread itself. */

static struct {
  pthread_mutex_t m;
  pthread_cond_t c;
  int posted, done, quit;
  uint32_t id, tag, n;
  uint32_t found, wrong;
} s_job = {.m = PTHREAD_MUTEX_INITIALIZER, .c = PTHREAD_COND_INITIALIZER};

static void walk_list(void) {
  s_job.wrong = 0;
  s_job.found = answered(g_sky_cut, s_job.id, s_job.tag, 0, 300, &s_job.wrong);
}
static void *walker(void *arg) {
  (void)arg;
  pthread_mutex_lock(&s_job.m);
  for (;;) {
    while (!s_job.posted && !s_job.quit)
      pthread_cond_wait(&s_job.c, &s_job.m);
    if (s_job.quit)
      break;
    s_job.posted = 0;
    pthread_mutex_unlock(&s_job.m);
    walk_list();
    pthread_mutex_lock(&s_job.m);
    s_job.done = 1;
    pthread_cond_broadcast(&s_job.c);
  }
  pthread_mutex_unlock(&s_job.m);
  return NULL;
}

static void threads(void) {
  SkyCut *const s = g_sky_cut;
  uint32_t id = 0x4E4000u, i, lost = 0, wrong = 0, extra = 0;
  int pending = 0;
  pthread_t t;
  pthread_create(&t, NULL, walker, NULL);
  for (i = 0; i <= 600; i++) {
    const uint32_t n = i % 5 == 3 ? 0 : 100 + rnd() % 200;
    if (n)
      portal(s, id, i, 0, n / 2), portal(s, id, i, n / 2, n);
    id = next_id(id); /* func_80016784 */
    if (pending) {    /* DrawOTag: psx_walk_join */
      pthread_mutex_lock(&s_job.m);
      while (!s_job.done)
        pthread_cond_wait(&s_job.c, &s_job.m);
      pthread_mutex_unlock(&s_job.m);
    }
    if (i) {
      lost += s_job.found < s_job.n ? s_job.n - s_job.found : 0;
      extra += s_job.found > s_job.n ? s_job.found - s_job.n : 0;
      wrong += s_job.wrong;
    }
    pthread_mutex_lock(&s_job.m);
    s_job.id = psx_sky_cut_linked(id), s_job.tag = i, s_job.n = n;
    s_job.done = 0;
    pending = i % 7 != 5;
    s_job.posted = pending;
    pthread_cond_broadcast(&s_job.c);
    pthread_mutex_unlock(&s_job.m);
    if (!pending)
      walk_list();
  }
  pthread_mutex_lock(&s_job.m);
  while (pending && !s_job.done)
    pthread_cond_wait(&s_job.c, &s_job.m);
  s_job.quit = 1;
  pthread_cond_broadcast(&s_job.c);
  pthread_mutex_unlock(&s_job.m);
  pthread_join(t, NULL);
  CHECK(!lost && !wrong && !extra, "threads: %u polygons lost, %u corners of another draw, %u answered that weren't there",
        lost, wrong, extra);
}

int main(int argc, char **argv) {
  char line[640];
  if (argc > 2 && !strcmp(argv[1], "-m"))
    g_sky_cut_mutant = atoi(argv[2]);
  psx_sky_cut_set(0);
  CHECK(!g_sky_cut && !g_pres_sky_cut, "off: a context");
  psx_sky_cut_set(1);
  if (!g_sky_cut || !g_pres_sky_cut || g_pres_sky_cut->list[0] != g_pres_sky_cut->list[1])
    return printf("sky cut FAIL: no contexts\n"), 1;
  psx_sky_cut_line(&g_sky_cut->made, &g_sky_cut->read, line, sizeof line);
  CHECK(!*line, "a line with nothing drawn: %s", line);
  shared();
  places();
  split();
  neighbours();
  corners();
  lists();
  face_places();
  face_limits();
  face_lists();
  threads();
  psx_sky_cut_line(&g_sky_cut->made, &g_sky_cut->read, line, sizeof line);
  puts(line);
  CHECK(!g_sky_cut->made.odd, "%u polygons' corners weren't the primitive's", g_sky_cut->made.odd);
  printf("a list: %u bytes; a context without them: %u; all three lists and both contexts: %u\n",
         (unsigned)sizeof(SkyCutList), (unsigned)sizeof(SkyCut), (unsigned)(3 * sizeof(SkyCutList) + 2 * sizeof(SkyCut)));
  printf("sky cut: %d checks, %d failed\n", s_checks, s_fail);
  return s_fail != 0;
}
