/* A portal's sky and its face, their corners at their own places (#381, #404,
 * sky_cut.c).
 *
 * The sky behind a portal is cut at the portal's outline on screen
 * (src/game/sky_clip_hand.c). A corner made by a cut has no projection of its
 * own. The wobble fix (vcache.c) places it by the pixel it falls on, and
 * another point on that pixel, or a cut within 2 pixels of it, can give it that
 * point's place and depth: the horizon behind the portal then tilts, or the
 * portal's edge gets a notch, for a frame.
 *
 * With sky_cut=1 the clipper keeps each corner's exact place and depth itself,
 * through all of its cuts, and puts the finished polygon's three into a list, by
 * the address of its primitive. The primitives, and what the clipper hands to
 * the vertex table, are the same with 0 and 1. The default is 1 (#401); with 0
 * nothing is kept, worked out or allocated.
 *
 * The walk's look-up (vcache.c psx_vcache_poly) asks the list first, and answers a
 * polygon it finds there from it. Any other goes the old way.
 *
 * One corner, one place. Polygons that share a corner must draw it at the same
 * place, to the last bit, or a line of what is behind shows between them:
 *  - a vertex is worked out once and copied to each triangle that has it;
 *  - a cut is worked out from the side's two ends in an order of their own,
 *    whichever way round the triangle has them (psx_sky_cut_side). A corner that
 *    goes by the clipper's pixel has the same one for both: the clipper always
 *    cuts from the corner inside the outline to the one outside;
 *  - all of a portal's polygons are answered from the list, or none of them.
 *
 * The threads. There are two contexts, and they share nothing:
 *  - g_sky_cut, the logic draw's: two lists, which take turns as native_draw's
 *    two record pools do (NdCursor id, whose bit 11 says which). The game thread
 *    writes a list while it draws that list. Whoever walks it reads it: the
 *    game thread itself, or the parse thread (walk.c, D71) while the game thread
 *    draws the next one, which goes into the other list. A list is written again
 *    two draws later. By then DrawOTag has been called for the draw in between,
 *    and the first thing it does is wait for the walk to end (psx_walk_join). So
 *    the reader never sees a list being written. This is the record pools' own
 *    rule. The hand-over to the parse thread is the barrier, and the list's id
 *    must go with it (psx_sky_cut_linked): the game thread's g_nd.id moves on.
 *  - g_pres_sky_cut, the in-between frame's: one list. The presenter's thread
 *    writes it in its draw and walks it at the end of that draw. Without a
 *    thread of its own the presenter does both on the game thread.
 * The counts are apart for the same reason: the writer has its own (made), the
 * reader its own (read). */
#ifndef PSX_SKY_CUT_H
#define PSX_SKY_CUT_H

#include <limits.h>
#include <stddef.h>
#include <stdint.h>

#include "psx_arena.h"
#include "psx_vcache.h" /* VCacheVert, the answers' form */

#ifdef __cplusplus
extern "C" {
#endif

/* The room. The most polygons a picture had was 1,212 (six home worlds and a
 * flight, #381), so a list has room for 69% more. A sector's triangles name its
 * vertices with 8 bits. The clipper's stack has 292 places (0x2000 bytes of 0x1C)
 * before the fog's colours start. On the Vita a list is 90,124 bytes, and the
 * three lists and the two contexts are 364,948, allocated when the switch is
 * turned on. */
enum { SKY_CUT_POLYS = 2048, SKY_CUT_VERTS = 256, SKY_CUT_WAIT = 292, SKY_CUT_SETS = 2 };
#define SKY_CUT_SET(id) ((id) >> 11 & 1u) /* native_draw.h: the pool in a list's id */
#define SKY_CUT_NO_T INT_MIN              /* the clipper's cut has no fraction (its divisor was 0) */

/* A portal's face (#404), the flat polygon that is all a far portal has.
 *
 * It starts as two triangles as large as the picture, so its first cuts lie far
 * from the portal: there half a pixel in the outline moves a cut by many pixels.
 * The vertex table took each cut on its own, by its pixel. One further than 8
 * pixels from its pixel was left on the pixel, the other end of the same side was
 * not, and every later cut went by that askew side: the portal's foot was drawn up
 * to 12 of a picture's 544 rows too high, with the ground in the gap. Now and then
 * another point on the pixel gave its place, too.
 *
 * So no corner of a face is placed by its cuts. Each carries along which lines it
 * lies on, a bit for each side of the outline and for each border of the picture,
 * and gets its place at the end (psx_sky_face_place):
 *  - on one side: the point of that side nearest the clipper's pixel;
 *  - on two sides that meet: the outline's point there;
 *  - on two sides that don't, because in whole pixels those between them are cut
 *    off: the middle of what they leave open, or when that is over 4 pixels, the
 *    outline's point there nearest the pixel;
 *  - on a side and a border: where they cross; when the side ends before it, its
 *    end or where the outline crosses the border, whichever is nearer the pixel;
 *  - on borders only: the picture's corner.
 * Where the outline turns one way only, a triangle with its corners on it has nothing
 * outside it; and they are on it in the pixels' own order, so they cover it. A face is
 * flat: its corners have a place and no depth. The limits of that (#411), in PS1 pixels:
 *  - the portals to levels 21 to 25 have points up to 68 units off their plane: seen
 *    nearly from the side their outline turns both ways, and the face can reach up to 11
 *    pixels past it before the area check. In #404 the arch hid the face there.
 *  - a face with the picture's corner can lie outside the outline there: 1.7 pixels were
 *    seen on random views.
 *  - what the clipper's whole pixels leave out stays open: in the walks at most 3 of 544
 *    rows, once 4 at the border of a 4:3 picture; on random views up to 3 pixels (6.8
 *    rows), and more for an outline with many points, which the disc doesn't have.
 *
 * The outline's points come from Portals() (cyclorama_hand.c), which projects them.
 * A face goes to the vertex table as a whole, as before, when a point has no
 * place by its pixel (behind the eye, or clamped by the GTE: the clipper then cuts
 * at other lines than the outline's), when the outline has more than SKY_FACE_SIDES
 * sides or points, the clipped outline exceeds SKY_FACE_SIDES + 4 points,
 * or a list or the queue is full. And when its polygons leave
 * more than a fifth of the outline open or add more than a fifth to its area.
 * Seen from the side, a few pixels wide, its
 * sides can lie on the pixels in another order than their own (16 in 1,000 faces of
 * tests/sky_cut's random portals). In the ten walks of #404 149 of 28,370 faces went to
 * the table, for any of these reasons. */
enum { SKY_FACE_SIDES = 28 };
#define SKY_FACE_LEFT (1u << 28)
#define SKY_FACE_RIGHT (1u << 29)
#define SKY_FACE_TOP (1u << 30)
#define SKY_FACE_BOTTOM (1u << 31)
typedef struct SkyFace {
  int points, sides;          /* of this outline; sides 0: none was handed over */
  long long m[SKY_FACE_SIDES][3]; /* its points as the GTE would sum them, / 4096 (Portals) */
  int turn;                   /* 1 or -1: the way from one point to the next, as the sides run */
  uint8_t from[SKY_FACE_SIDES]; /* the point each side runs from */
  uint16_t height;             /* bottom edge of the clipper's two picture triangles */
  uint8_t has_poly;            /* even when the table has to answer it */
  double x[SKY_FACE_SIDES], y[SKY_FACE_SIDES]; /* the points' places, in PS1 pixels */
  uint32_t on[3];             /* the lines the triangle being cut has its corners on */
  double drawn;               /* twice the area of the polygons put so far, one turned over off it: they all go the way
                               * round of the two they come from, and a fold would else hide a hole */
} SkyFace;

/* A corner on its way through the cuts */
typedef struct SkyCorner {
  double x, y; /* its place on screen, in PS1 pixels (pixel n's centre is n + .5) */
  double w;    /* its view depth */
  uint32_t key; /* the pixel the game has it on, x | y << 16 */
  uint8_t made;    /* a vertex: x, y and w are worked out */
  uint8_t ok;      /* it has a projection (it isn't behind the eye) */
  uint8_t clamped; /* the GTE clamped it, or an end of its side: its pixel isn't its place's */
} SkyCorner;

typedef struct SkyCutPoly {
  uint32_t at;   /* its primitive's first x/y (psx_sky_cut_at); ascending */
  uint32_t mark; /* of its three x/y words: the primitive there is still this one */
  VCacheVert v[3]; /* in the primitive's order, as VcHand's v: w 0 no projection, negative clamped */
} SkyCutPoly;

typedef struct SkyCutList {
  uint32_t id; /* the draw's (g_nd.id); 0: never written */
  uint32_t n;
  uint32_t hint; /* the reader's: where the next one probably is */
  SkyCutPoly p[SKY_CUT_POLYS];
} SkyCutList;

typedef struct SkyCutMade { /* the writer's counts */
  uint32_t lists, portals, polys, peak; /* lists with a portal, portals, polygons kept, the most in a list */
  uint32_t verts, cuts; /* vertices worked out (a division each); cuts (two each) */
  uint32_t own_t;       /* ... of those, by the clipper's own pixel */
  uint32_t full;        /* polygons left to the vertex table: their portal had no room */
  uint32_t odd;         /* ... or a corner kept wasn't the primitive's (never) */
  uint32_t faces, face_polys; /* portals' faces kept, and their polygons */
  uint32_t face_old;    /* faces left to the vertex table */
} SkyCutMade;
typedef struct SkyCutRead { /* the reader's */
  uint32_t id;       /* the list asked last */
  uint32_t lists, none; /* lists asked; those with no portal in them */
  uint32_t found;    /* polygons answered */
  uint32_t absent;   /* between a list's first and last, and not in it: one left out */
} SkyCutRead;

typedef struct SkyCut {
  SkyCutList *list[SKY_CUT_SETS]; /* (the presenter's: one, twice) */
  SkyCutList *l;      /* the one being written */
  const uint32_t *id; /* where the draw's id is (NdCursor id); NULL until the first portal */
  uint32_t first;     /* where the portal being drawn starts in it */
  int face;           /* ... its face, not its sky */
  int out;            /* this one isn't kept: no room (or a face the table has to answer) */
  double ox, oy, h;   /* the portal's projection */
  long long m[SKY_CUT_VERTS][3]; /* the sector's vertices as the GTE summed them (NgteRtp m1-3) */
  SkyCorner v[SKY_CUT_VERTS];    /* ... and worked out, when a triangle first needs one */
  SkyCorner t[3];                /* the triangle being cut */
  SkyCorner wait[SKY_CUT_WAIT][3]; /* the halves on the clipper's stack, by their place there */
  SkyFace f;                     /* the face being cut */
  uint32_t face_wait[SKY_CUT_WAIT][3]; /* ... and its halves in the queue: SkyFace.on */
  SkyCutMade made;
  SkyCutRead read;
} SkyCut;

/* sky_cut=1: the contexts; NULL with 0 */
extern SkyCut *g_sky_cut;
extern SkyCut *g_pres_sky_cut; /* the in-between frame's, by the presenter's name (tests/pres) */
void psx_sky_cut_set(int mode); /* before the game draws. Without memory it stays 0 */

/* ---- the clipper's (sky_clip_hand.c), in the order it calls them ---- */

/* A portal's sky begins in the list *id (the draw's own NdCursor's, which is kept:
 * the walk's side asks what it is by then): prim is its first primitive's first
 * x/y; the projection's offset and distance. Returns s */
SkyCut *psx_sky_cut_begin(SkyCut *s, const uint32_t *id, const void *prim, int ofx, int ofy, int h);
/* the sector's vertex i as it is projected (NgteRtp's m1-3, sz3, flag, sxy) */
static inline void psx_sky_cut_vertex(SkyCut *s, uint32_t i, long long m1, long long m2, long long m3, uint32_t sz3,
                                      uint32_t flag, uint32_t sxy) {
  if (i < SKY_CUT_VERTS) {
    SkyCorner *const c = &s->v[i];
    s->m[i][0] = m1, s->m[i][1] = m2, s->m[i][2] = m3;
    c->key = sxy;
    c->made = 0;
    c->ok = m3 > 0 && sz3 != 0;
    c->clamped = (flag & VC_HAND_SAT) != 0;
  }
}
/* a triangle begins, of these vertices */
void psx_sky_cut_tri(SkyCut *s, uint32_t a, uint32_t b, uint32_t c);
/* ... or the half that waited at that place on the stack */
void psx_sky_cut_half(SkyCut *s, uint32_t place);
/* the triangle is cut at the line through e0 and e1 (screen words). out: the
 * corners outside it, as OutsideEdge gives them (0x08, 0x10, 0x20); q0, q1: the
 * clipper's two new corners, at its fractions t0 and t1 (/ 4096); place: where
 * the half that waits (when one corner is outside) lies on the stack */
void psx_sky_cut_split(SkyCut *s, uint32_t out, uint32_t e0, uint32_t e1, uint32_t q0, uint32_t q1, int t0, int t1,
                       uint32_t place);
/* what is left of it is drawn: its primitive's first x/y, and its three x/y words */
void psx_sky_cut_put(SkyCut *s, const void *xy0, const uint32_t *xy);
void psx_sky_cut_end(SkyCut *s);

/* The place where the side from-to is cut (sky_cut.c says how). Returns whether
 * it is the crossing; 0: the point of the line by the clipper's own pixel (key), or
 * it has none */
int psx_sky_cut_side(SkyCorner *o, const SkyCorner *from, const SkyCorner *to, uint32_t e0, uint32_t e1, int t,
                     uint32_t key);

/* ---- a portal's face (sky_clip_hand.c), in the order they are called ---- */

/* the outline: how many points and sides it has; then the way the sides run, each
 * point's sums (the projection's rows times the point less the camera), and the point
 * each of the clipper's sides starts from. 0: more than there is room for, no face */
static inline int psx_sky_face_outline(SkyCut *s, int points, int sides) {
  int ok = points <= SKY_FACE_SIDES && sides <= SKY_FACE_SIDES;
#ifdef SKY_CUT_TEST
  extern int g_sky_cut_mutant;
  if (g_sky_cut_mutant == 36)
    ok = sides <= SKY_FACE_SIDES;
#endif
  s->f.points = ok ? points : 0;
  s->f.sides = ok ? sides : 0;
  return ok;
}
/* a face begins (as psx_sky_cut_begin), then each of the clipper's sides with its two
 * words: a point whose place isn't at its pixel leaves the face to the table */
SkyCut *psx_sky_face_begin(SkyCut *s, const uint32_t *id, const void *prim, int ofx, int ofy, int h, int sides);
void psx_sky_face_side(SkyCut *s, int side, uint32_t from, uint32_t to);
/* one of its two triangles begins, of these screen words: the picture's corners */
void psx_sky_face_tri(SkyCut *s, const uint32_t *xy);
/* ... or the half that waited at that place in the queue */
void psx_sky_face_half(SkyCut *s, uint32_t place);
/* the triangle is cut at that side of the outline: the corners outside it, as
 * OutsideEdge gives them; place: where the half that waits lies in the queue */
void psx_sky_face_split(SkyCut *s, uint32_t out, int side, uint32_t place);
/* what is left of it is drawn (as psx_sky_cut_put) */
void psx_sky_face_put(SkyCut *s, const void *xy0, const uint32_t *xy);
void psx_sky_face_end(SkyCut *s);

/* The place of a corner on those lines, whose pixel is key */
void psx_sky_face_place(const SkyFace *f, uint32_t on, uint32_t key, double *x, double *y);

/* ---- the walk's (vcache.c) ---- */

/* The id of the list linked last, given the id of the one after it (g_nd.id once
 * nd_list_linked has run): what DrawOTag is given. Taken on the game thread */
static inline uint32_t psx_sky_cut_linked(uint32_t id) { return (id & ~0xFFFu) | (~id & 0x800u) | ((id - 1) & 0x7FFu); }

/* A primitive's address as the lists keep it: its offset in the game's memory,
 * which the walk may read in walk.c's copy (copy; 0: none), else the address
 * itself (the presenter's own buffer). vcache.c's cx_ofs, in 32 bits */
static inline uint32_t psx_sky_cut_at(uintptr_t a, uintptr_t copy) {
  if (a - g_psx_arena_base < PSX_MEM_SIZE)
    return (uint32_t)(a - g_psx_arena_base);
  if (copy && a - copy < PSX_MEM_SIZE)
    return (uint32_t)(a - copy);
  return (uint32_t)a;
}

static inline uint32_t psx_sky_cut_mark(uint32_t xy0, uint32_t xy1, uint32_t xy2) {
  return ((xy0 * 0x9E3779B1u ^ xy1) * 0x85EBCA77u ^ xy2) * 0xC2B2AE3Du;
}

/* The polygon at `at` in the list `id`, or NULL: it is looked up in the vertex
 * table as before (counted: no portal in the list, or absent from it) */
const SkyCutPoly *psx_sky_cut_find(SkyCut *s, uint32_t id, uint32_t at, uint32_t mark);

/* its counts, for a log ("" without a portal) */
void psx_sky_cut_line(const SkyCutMade *m, const SkyCutRead *r, char *out, size_t len);
/* ... since the start, or since *m0 and *r0, which are then brought up to date.
 * Another thread may be counting meanwhile: nothing is written back */
void psx_sky_cut_counts(const SkyCut *s, SkyCutMade *m, SkyCutRead *r, SkyCutMade *m0, SkyCutRead *r0);

#ifdef __cplusplus
}
#endif

#endif
