/* The wobble fix's answers, picture by picture (#378): three runs of one walk (a
 * VC_CHECK build's VC_CHECK_OUT streams, vcache.c ck_poly): BASE, NEW and STRICT,
 * the reference with room for every key. tools/vcache_check.sh runs it, and says what
 * its three measures and their limits are for.
 *
 * usage: vcache_check BASE NEW STRICT LEVEL [LIST]; exit 1 with a worse picture, 2 with
 * streams that don't match or none of LEVEL's pictures. */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define WRONG_PX 4.0   /* a polygon, or a pixel, this far (of 960x544) from the reference */
#define WORSE_PX 100.0 /* a picture with more of it than this is worse, or wrong */
#define TORN_PX 1.0    /* two polygons draw their common edge this far apart: it is torn */
#define EDGE_POLYS 8   /* (polygons on one edge that are compared: more lie on each other) */
#define W 960
#define H 544
#define SX (W / 512.0)
#define SY (H / 240.0)

typedef struct { int n, vb, level, persp; } Head; /* n -1: a frame starts, persp its keys with no entry */
typedef struct { float x, y, w; short kx, ky; } Corner;
typedef struct { Head h; Corner c[4]; } Poly;
typedef struct { Poly *p; int n, cap; } Pic;

static int next(FILE *f, Poly *p) {
  if (fread(&p->h, sizeof p->h, 1, f) != 1)
    return 0;
  if (p->h.n == -1)
    return 1;
  if (p->h.n != 3 && p->h.n != 4) {
    fprintf(stderr, "vcache_check: a stream is broken\n");
    exit(2);
  }
  return fread(p->c, sizeof p->c, 1, f) == 1;
}
static void keep(Pic *g, const Poly *p) {
  if (g->n == g->cap && !(g->p = realloc(g->p, sizeof *g->p * (size_t)(g->cap = g->cap * 2 + 4096))))
    exit(2);
  g->p[g->n++] = *p;
}

/* how far p is from the reference r, in pixels */
static double off(const Poly *p, const Poly *r) {
  double most = 0;
  int i;
  for (i = 0; i < p->h.n; i++) {
    const double d = hypot((p->c[i].x - r->c[i].x) * SX, (p->c[i].y - r->c[i].y) * SY);
    most = d > most ? d : most;
  }
  if (r->h.persp && !p->h.persp)
    for (i = 0; i < p->h.n; i++) { /* an edge's middle, with perspective or without */
      const Corner *const a = &r->c[i], *const b = &r->c[(i + 1) % r->h.n];
      const double len = hypot((a->x - b->x) * SX, (a->y - b->y) * SY);
      const double d = a->w > 0 && b->w > 0 ? fabs(a->w / (a->w + b->w) - 0.5) * len : 0;
      most = d > most ? d : most;
    }
  return most;
}
/* half p's box on the screen, in its pixels */
static double area(const Poly *p) {
  double x0 = 1e9, x1 = -1e9, y0 = 1e9, y1 = -1e9;
  int i;
  for (i = 0; i < p->h.n; i++) {
    x0 = fmin(x0, p->c[i].x), x1 = fmax(x1, p->c[i].x);
    y0 = fmin(y0, p->c[i].y), y1 = fmax(y1, p->c[i].y);
  }
  x0 = fmax(x0, 0), y0 = fmax(y0, 0), x1 = fmin(x1, 512), y1 = fmin(y1, 240);
  return x1 > x0 && y1 > y0 ? (x1 - x0) * (y1 - y0) * SX * SY / 2 : 0;
}

/* the picture g painted in its order, every polygon opaque: the pixels whose texture
 * lies WRONG_PX or more from where the reference r has it (*most: the farthest) */
static long pixels(const Pic *g, const Pic *r, double *most) {
  static const int k_quad[6] = {0, 1, 3, 1, 3, 2};
  static __thread float sh[H][W];
  long n = 0;
  int i, t, k, x, y;
  memset(sh, 0, sizeof sh);
  for (i = 0; i < g->n; i++) {
    const Poly *const p = &g->p[i], *const q = &r->p[i];
    const int same = !memcmp(p->c, q->c, sizeof p->c) && p->h.persp == q->h.persp;
    for (t = 0; t < (p->h.n == 4 ? 6 : 3); t += 3) {
      double a[3][3], b[3][3], ar, x0, x1, y0, y1;
      for (k = 0; k < 3; k++) {
        const int c = p->h.n == 4 ? k_quad[t + k] : k;
        a[k][0] = p->c[c].x * SX, a[k][1] = p->c[c].y * SY, a[k][2] = p->h.persp && p->c[c].w > 0 ? p->c[c].w : 1;
        b[k][0] = q->c[c].x * SX, b[k][1] = q->c[c].y * SY, b[k][2] = q->h.persp && q->c[c].w > 0 ? q->c[c].w : 1;
      }
      ar = (a[1][0] - a[0][0]) * (a[2][1] - a[0][1]) - (a[1][1] - a[0][1]) * (a[2][0] - a[0][0]);
      if (ar == 0)
        continue;
      x0 = fmax(fmin(a[0][0], fmin(a[1][0], a[2][0])), 0), x1 = fmin(fmax(a[0][0], fmax(a[1][0], a[2][0])), W - 1);
      y0 = fmax(fmin(a[0][1], fmin(a[1][1], a[2][1])), 0), y1 = fmin(fmax(a[0][1], fmax(a[1][1], a[2][1])), H - 1);
      for (y = (int)y0; y <= (int)y1; y++)
        for (x = (int)x0; x <= (int)x1; x++) {
          double e[3], s = 0, u = 0, v = 0;
          for (k = 0; k < 3; k++) {
            const double *const m = a[(k + 1) % 3], *const o = a[(k + 2) % 3];
            e[k] = ((o[0] - m[0]) * (y + 0.5 - m[1]) - (o[1] - m[1]) * (x + 0.5 - m[0])) / ar;
            if (e[k] < 0)
              break;
          }
          if (k < 3)
            continue;
          if (!same) { /* where the reference draws this pixel's texture */
            for (k = 0; k < 3; k++) {
              e[k] /= a[k][2];
              s += e[k] * b[k][2], u += e[k] * b[k][2] * b[k][0], v += e[k] * b[k][2] * b[k][1];
            }
            sh[y][x] = (float)hypot(u / s - x - 0.5, v / s - y - 0.5);
          } else
            sh[y][x] = 0;
        }
    }
  }
  for (y = 0; y < H; y++)
    for (x = 0; x < W; x++) {
      n += sh[y][x] >= WRONG_PX;
      *most = sh[y][x] > *most ? sh[y][x] : *most;
    }
  return n;
}

/* a polygon's side by its corners' pixels (the smaller first): what its neighbour has too */
typedef struct { unsigned k0, k1; int i, a, b; } Side;
static int side_cmp(const void *a, const void *b) {
  const Side *const p = a, *const q = b;
  if (p->k0 != q->k0)
    return p->k0 < q->k0 ? -1 : 1;
  if (p->k1 != q->k1)
    return p->k1 < q->k1 ? -1 : 1;
  return p->i - q->i;
}
/* where p draws the point u of its side s (0 to 1, along the edge in the world) */
static void point(const Poly *p, const Side *s, double u, double at[2]) {
  const Corner *const a = &p->c[s->a], *const b = &p->c[s->b];
  const int persp = p->h.persp && a->w > 0 && b->w > 0;
  const double wa = persp ? a->w : 1, wb = persp ? b->w : 1;
  const double t = u * wb / ((1 - u) * wa + u * wb);
  at[0] = (a->x + t * (b->x - a->x)) * SX, at[1] = (a->y + t * (b->y - a->y)) * SY;
}
/* how far apart two polygons draw their common edge: *ends its corners (a gap one can
 * look through), and the return value any of its points (its texture and colours too) */
static double apart(const Pic *g, const Side *s, const Side *o, double *ends) {
  double most = 0, p[2], q[2], d;
  int u;
  *ends = 0;
  for (u = 0; u <= 8; u++) {
    point(&g->p[s->i], s, u / 8.0, p), point(&g->p[o->i], o, u / 8.0, q);
    d = hypot(p[0] - q[0], p[1] - q[1]);
    most = d > most ? d : most;
    if ((u == 0 || u == 8) && d > *ends)
      *ends = d;
  }
  return most;
}
enum { TORN, SLID, KINDS }; /* the edge's ends are apart; only its texture and colours */
typedef struct { long torn[KINDS], ref[KINDS], healed[KINDS]; double most[KINDS]; int x, y; } Edges; /* ref: torn newly, and in the reference too */
/* the edges newly torn in the picture g[1]: whole in g[0], the base's. Only those on the screen */
static void edges(const Pic *g, Edges *e) {
  static __thread Side *s;
  static __thread int cap;
  int n = 0, i, j, k, m;
  memset(e, 0, sizeof *e);
  if (cap < g[2].n * 4 && !(s = realloc(s, sizeof *s * (size_t)(cap = g[2].n * 8))))
    exit(2);
  for (i = 0; i < g[2].n; i++) {
    const Poly *const p = &g[2].p[i];
    for (k = 0; k < p->h.n; k++) {
      const int b = (k + 1) % p->h.n;
      const Corner *const c = &p->c[k], *const d = &p->c[b];
      const unsigned kc = (unsigned)(c->kx + 32768) << 16 | (unsigned)(c->ky + 32768), kd = (unsigned)(d->kx + 32768) << 16 | (unsigned)(d->ky + 32768);
      if (kc == kd || fmax(c->x, d->x) < 0 || fmax(c->y, d->y) < 0 || fmin(c->x, d->x) > 512 || fmin(c->y, d->y) > 240)
        continue;
      s[n].k0 = kc < kd ? kc : kd, s[n].k1 = kc < kd ? kd : kc, s[n].i = i;
      s[n].a = kc < kd ? k : b, s[n++].b = kc < kd ? b : k;
    }
  }
  qsort(s, (size_t)n, sizeof *s, side_cmp);
  for (i = 0; i < n; i = m) {
    int is[KINDS] = {0, 0}, own[KINDS] = {0, 0}, heal[KINDS] = {0, 0}; /* own: whole in the reference */
    for (m = i + 1; m < n && s[m].k0 == s[i].k0 && s[m].k1 == s[i].k1; m++)
      ;
    for (j = i; j < m && j < i + EDGE_POLYS; j++)
      for (k = j + 1; k < m && k < i + EDGE_POLYS; k++) {
        double end[3], any[3];
        int v, t;
        if (s[j].i == s[k].i)
          continue;
        for (v = 0; v < 3; v++)
          any[v] = apart(&g[v], &s[j], &s[k], &end[v]);
        for (t = 0; t < KINDS; t++) {
          const double *const d = t == TORN ? end : any;
          if (t == SLID && (end[0] >= TORN_PX || end[1] >= TORN_PX))
            continue;
          if (d[0] < TORN_PX && d[1] >= TORN_PX) {
            is[t] = 1, own[t] |= d[2] < TORN_PX;
            if (d[1] > e->most[t]) {
              e->most[t] = d[1];
              if (t == TORN || !e->most[TORN])
                e->x = (int)(s[i].k0 >> 16) - 32768, e->y = (int)(s[i].k0 & 65535) - 32768;
            }
          }
          heal[t] |= d[0] >= TORN_PX && d[1] < TORN_PX;
        }
      }
    for (k = 0; k < KINDS; k++)
      e->torn[k] += is[k], e->ref[k] += is[k] && !own[k], e->healed[k] += heal[k];
  }
}

static long s_pictures, s_worse[3], s_better[3], s_bad[2][2]; /* [0] the pixels, [1] the polygons, [2] the edges */
static long s_torn[KINDS][4]; /* the edges newly torn, those torn in the reference too, the pictures with one, the healed */
static double s_most[KINDS];
static int s_keys;
/* a picture ends: g the base's, the new one's and the reference's polygons */
static void picture(const Pic *g, int vb, int keys, FILE *list) {
  double far[2] = {0, 0}, more[2] = {0, 0}, wrong[2] = {0, 0}, seen[2] = {0, 0}, d[2], a;
  long px[2] = {0, 0};
  int i, k, w[3], b[3];
  Edges e;
  s_pictures++;
  s_keys = keys > s_keys ? keys : s_keys;
  for (i = 0; i < g[2].n; i++) {
    for (k = 0; k < 2; k++)
      d[k] = off(&g[k].p[i], &g[2].p[i]);
    for (k = 0; k < 2; k++)
      if (d[k] >= WRONG_PX && (a = fmax(area(&g[k].p[i]), area(&g[2].p[i]))) > 0) {
        wrong[k] += a;
        far[k] = fmax(far[k], d[k]);
        if (d[k] > d[!k] + WRONG_PX)
          more[k] += a;
      }
  }
  for (k = 0; k < 2; k++)
    if (wrong[k] > 0) /* (else no pixel is, either) */
      px[k] = pixels(&g[k], &g[2], &seen[k]);
  w[0] = px[1] > px[0] + WORSE_PX, b[0] = px[0] > px[1] + WORSE_PX;
  w[1] = more[1] > WORSE_PX, b[1] = more[0] > WORSE_PX;
  for (k = 0; k < 2; k++)
    s_worse[k] += w[k], s_better[k] += b[k], s_bad[0][k] += px[k] > WORSE_PX, s_bad[1][k] += wrong[k] > WORSE_PX;
  edges(g, &e);
  w[2] = e.torn[TORN] > e.ref[TORN], b[2] = !e.torn[TORN] && e.healed[TORN];
  s_worse[2] += w[2], s_better[2] += b[2];
  for (k = 0; k < KINDS; k++) {
    s_torn[k][0] += e.torn[k], s_torn[k][1] += e.ref[k], s_torn[k][2] += e.torn[k] > 0, s_torn[k][3] += e.healed[k];
    s_most[k] = fmax(s_most[k], e.most[k]);
  }
  if (list && (w[0] || w[1] || w[2] || b[0] || b[1] || b[2] || px[0] > WORSE_PX || px[1] > WORSE_PX || e.torn[SLID]))
    fprintf(list, "vblank %d: pixels %s, %ld wrong, was %ld, the farthest %.1f, was %.1f; polygons %s, %.0f px farther off, "
                  "%.0f nearer, the farthest %.1f, was %.1f; %d keys with no entry; edges %s, %ld newly torn "
                  "(%ld in the reference too) by %.1f px at most, near %d,%d, %ld healed; %ld slid (%ld), by %.1f px\n",
            vb, w[0] ? "WORSE" : b[0] ? "better" : "same", px[1], px[0], seen[1], seen[0],
            w[1] ? "WORSE" : b[1] ? "better" : "same", more[1], more[0], far[1], far[0], keys,
            w[2] ? "WORSE" : b[2] ? "better" : "same", e.torn[TORN], e.ref[TORN], e.most[TORN], e.x, e.y, e.healed[TORN],
            e.torn[SLID], e.ref[SLID], e.most[SLID]);
}

int main(int argc, char **argv) {
  FILE *f[3], *list = argc > 5 ? fopen(argv[5], "w") : NULL;
  const int level = argc > 4 ? atoi(argv[4]) : 0;
  static Pic g[3];
  int i, k, vb = 0, keys = 0, in = 0, got;
  Poly p[3];
  if (argc < 5)
    return fprintf(stderr, "usage: vcache_check BASE NEW STRICT LEVEL [LIST]\n"), 2;
  for (i = 0; i < 3; i++)
    if (!(f[i] = fopen(argv[1 + i], "rb")))
      return perror(argv[1 + i]), 2;
  puts("opened"); /* (vcache_check.sh waits for it) */
  fflush(stdout);
  for (;;) {
    for (got = i = 0; i < 3; i++)
      got += next(f[i], &p[i]);
    if (got && got != 3)
      return printf("the runs' lengths differ after %ld pictures\n", s_pictures), 2;
    if (in && (!got || p[0].h.n == -1))
      picture(g, vb, keys, list);
    if (!got)
      break;
    for (i = 0; i < 2; i++) {
      int same = p[i].h.n == p[2].h.n && p[i].h.vb == p[2].h.vb;
      for (k = 0; same && k < p[2].h.n; k++)
        same = p[i].c[k].kx == p[2].c[k].kx && p[i].c[k].ky == p[2].c[k].ky;
      if (!same)
        return printf("the runs differ at vblank %d: not the same game\n", p[2].h.vb), 2;
    }
    if (p[0].h.n == -1) {
      vb = p[1].h.vb, keys = p[1].h.persp, in = p[0].h.level == level;
      g[0].n = g[1].n = g[2].n = 0;
    } else if (in)
      for (i = 0; i < 3; i++)
        keep(&g[i], &p[i]);
  }
  printf("%ld pictures; by pixels wrong %ld, was %ld, better %ld, worse %ld; by polygons wrong %ld, was %ld, better %ld, "
         "worse %ld; at most %d keys with no entry; edges newly torn %ld (%ld in the reference too) in %ld pictures, by %.1f px "
         "at most, healed %ld, worse %ld; newly slid %ld (%ld) in %ld pictures, by %.1f px at most, healed %ld\n",
         s_pictures, s_bad[0][1], s_bad[0][0], s_better[0], s_worse[0], s_bad[1][1], s_bad[1][0], s_better[1], s_worse[1],
         s_keys, s_torn[TORN][0], s_torn[TORN][1], s_torn[TORN][2], s_most[TORN], s_torn[TORN][3], s_worse[2], s_torn[SLID][0],
         s_torn[SLID][1], s_torn[SLID][2], s_most[SLID], s_torn[SLID][3]);
  return !s_pictures ? 2 : s_worse[0] || s_worse[1] || s_worse[2];
}
