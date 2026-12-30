/* Vertex cache (decisions D39): a side channel from the GTE's RTPS/RTPT to
 * the GPU renderer, like PsyCross's PGXP but without changing the primitive
 * layout. Each projected vertex is recorded under the 16-bit screen
 * coordinates the game got back (SXY2) with its sub-pixel position and view
 * depth. When DrawOTag builds a polygon, each of its vertices is looked up by
 * the coordinates in the prim and the answer is left in the GrVertex's
 * unused trailing bytes (tcx, tcy, _p0, _p1) for the renderer. The cache
 * only reads GTE registers: nothing the game reads changes. */
#ifndef PSX_VCACHE_H
#define PSX_VCACHE_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* The host checks walk copies. Identify their renderer by the original
 * command address, without reading the original (it may be overwritten).
 * Each walk gets a private copy of derived positions. NULL uses the live
 * record addresses for a marker. */
#if !defined(__vita__) && !defined(SPYRO_NATIVE_MEM)
void psx_vcache_check_begin(void);
void psx_vcache_check_end(void);
void psx_vcache_check_command(const void *command);
#else
static inline void psx_vcache_check_begin(void) {}
static inline void psx_vcache_check_end(void) {}
static inline void psx_vcache_check_command(const void *command) { (void)command; }
#endif

/* A GrVertex's reference (its last 4 bytes, little-endian). 0: not part of
 * a polygon (sprites, tiles, lines) or no cache. */
#define VREF_POLY 0x80000000u  /* built by MakeVertexTriangle/Quad */
#define VREF_PERSP 0x40000000u /* every vertex of its polygon was found */
#define VREF_NOPOS 0x20000000u /* different points share the key: integer position */
#define VREF_CLAMP 0x10000000u /* the GTE clamped this projection (#178), or the renderer
                                  moved the vertex after it (#183): its exact position is
                                  drawn even without subpixel */
#define VREF_SLOT 0x00FFFFFFu  /* entry + 1, or 0: not found or ambiguous */
/* bits 24-25: which of the entry's depths this polygon uses (vcache.c) */

/* dx, dy: floats since #178. A vertex the GTE clamped (IR1/IR2 or SX/SY
 * saturated, divide overflow) is answered with its exact position, which
 * can lie far outside the screen; an int16 in 1/256 pixel held +-128
 * pixels. Every other answer is still a multiple of 1/256 pixel within
 * that range, the same value as before. 12 bytes a vertex (was 8). */
typedef struct VCacheVert {
  float dx, dy; /* exact screen position - (integer SX/SY + 0.5), pixels */
  float w;      /* view-space depth (> 0), at the scale the polygon's other
                   vertices use: only ratios within a polygon mean anything */
} VCacheVert;
extern VCacheVert g_vcache_side[]; /* a vertex buffer's (psx_vcache_poly, below) */

/* 0: no hooks. 1: polygons are marked VREF_POLY (nothing is found).
 * 2: projections are recorded and looked up too. */
void psx_vcache_enable(int mode);

/* The presenter's projections worked out only when a lookup, a hand-over
 * or a derived point first reads their entry (#193, vcache.c; the same
 * answers). 1 (the default) or 0: each one at once, as before #193 (and the
 * logic draw's, below). */
void psx_vcache_set_lazy(int on);
/* The logic draw's too (#179), worked out by its walk: 1 (the default)
 * while the presenter draws no in-between frames (60 Hz logic, or 30 fps)
 * and the last frame's walk has ended; 2 makes every frame lazy, in-between
 * frames too (vcache.c lz_next), but keeps no more: the keep rule is still
 * the walk-idle one (D270, `vc_lazy_logic=2` kept 125,184 per 300 vblanks
 * against 1's 125,290); 0 never (each one at once on the game thread, as
 * before). 3 (#204): as 1, but a quota of each
 * frame's first projections, sized from the walk's idle time before the
 * game thread's last projections in recent frames (vcache.c LZ_QUOTA); a
 * `vcache quota:` line with the cost lines. The same answers in each. */
void psx_vcache_set_lazy_logic(int mode);
/* #233: the walk's lookup of a polygon whose vertices are all found takes a
 * short path of its own (psx_vcache_poly), the rest the whole one as
 * before: 2 (the default) that path, reading the polygon's first probes
 * up front; 1 that path without; 0 every polygon the whole path. The same
 * answers in each. */
void psx_vcache_set_found_fast(int mode);
/* #228: an exact repeat's maths skipped (vcache.c rp_skip): 0 never; 1
 * with the last projection worked out kept in each table's rp array
 * (D221); 2 (the default, #259) kept in the entry itself, in 8 bytes
 * where its candidate 3 would go, while it has at most three, so the
 * record reads no line of another array. The same answers in each; set
 * before the cache records. */
void psx_vcache_set_repeat(int mode);
/* #259: the logic draw's native records, bits: 1 (the default) the
 * record's find and maths inlined (0: called, as before D261); 2 without
 * the cost model's counts (divisions, probes, lines: diagnostics only);
 * 4 each record done one late, after the next has prefetched its entry.
 * Any nonzero mode includes 1. The same answers in each (vcache.c FR_*). */
void psx_vcache_set_fast_record(int mode);
/* #259: the game thread's records in the logic draw's frame so far: [0]
 * recorded, [1] worked out at once (repeats skipped among them), [2] kept
 * for the walk, [3] repeats skipped (since the start). The draw profiles
 * (prof_draw.c) take each renderer's share from the difference across its
 * call; the first three start again at the frame's end. */
void psx_vcache_game_recs(unsigned out[4]);
/* #221: a record whose probe runs out (VC_PROBE, 32 slots of the frame's
 * other keys; late in a busy frame, as the main sky's records come) makes
 * its entry in a small overflow apart from the table's slots, where before
 * it made none and every polygon of its vertex's fan was missed (1, the
 * default; 0: none, as before). The slots hold what they held before; an
 * overflow entry takes no place in the frame's order, is worked out at
 * once, is no hand-over's source, and is read only for a polygon's vertex
 * with no entry in the slots (#379: any polygon's; before, SkyDraw's
 * alone), in a frame that has one. Host builds read VC_OVERFLOW=0 from the
 * environment too. */
void psx_vcache_set_overflow(int on);

/* Points a renderer makes or moves on screen after the projection (#189):
 * a hand renderer tells the cache "this screen key derives from these
 * keys", and the cache records the derived point's exact place and depths
 * from the sources' entries in the frame being recorded. A key with an
 * entry of its own (a projection under it) keeps that entry: the hand-over
 * is used only for a vertex that would otherwise have none. Forms (how's
 * low 4 bits; p and q as below):
 *  - VCD_ALIAS: sxy is a's point (a moby shadow's corner nudged a line);
 *  - VCD_LERP: sxy is where the side a-b crosses the line through keys p
 *    and q, cut in 2D (the sky's and a portal face's clip at the portal's
 *    outline): the place from the four's exact places (a key with no entry
 *    there is a 2D point at its pixel centre: the face's screen corners),
 *    the depth the side's there (1/w is linear on screen) when a and b have
 *    depths, else the place only (the polygon stays affine: flat, so only
 *    the place shows);
 *  - VCD_OFFSET: sxy = a + (p, q) pixels (a glow's rim round its projected
 *    centre): a's exact place plus the offset, at a's depth;
 *  - VCD_PERSP: the 3D point p / 4096 of the way from a to b (the world's
 *    split midpoints, p 2048; Spyro clipped at the floor): place
 *    ((1 - t) sa za + t sb zb) / ((1 - t) za + t zb), depth (1 - t) za + t zb.
 * how's bits 4-7: the renderer (VCD_SHADOWS...), for the counters. A
 * source with no usable entry (none, ambiguous, invalid, different points
 * under its key), or two hand-overs placing one key differently, leave the
 * key without one, as before; since #202 two cuts at one key within 2
 * pixels share their mean place, and an alias or offset of an ambiguous
 * key is resolved with it from the frame's order (vcache.c). The hook reads only its arguments and writes
 * only the cache's table: nothing the game reads changes. NULL unless the
 * cache records; the presenter's renderers call their own copy
 * (render_ctx_names.h g_pres_rtp_derive_hook, which render_ctx.c hands to
 * psx_vcache_pres_derive_at and psx_vcache_pres_begin sets with its value
 * hook). */
enum { VCD_ALIAS = 0, VCD_LERP = 1, VCD_OFFSET = 2, VCD_PERSP = 3 };
/* (VCD_PARTICLES: the particles' screen-facing quads, reserved by #202;
 * since #209 ParticlesDraw hands over their corners, VCD_OFFSET from the
 * projected centre. A particle corner counts only where no other renderer
 * placed the key, gives way to any other's, and is no source for another
 * hand-over, so every point placed before stays as it was. #231: two quads
 * side by side share a corner's pixel, each at its own place, and the
 * hand-over leaves that key with none; so the quad also names its centre
 * (VCD_SELF) and its corners (VCD_OWN, the offset) under its first
 * corner's key, as the glows do (#216, below), and the walk's own-point
 * step takes a particle quad nothing else finds.) #243: two quads of
 * different sizes with one first corner's key named both under one anchor,
 * so neither was kept; their anchor is now VCD_QUAD_ANCHOR, all four
 * corners' keys mixed.
 * VCD_MOBY_SPRITE (#243): a moby's screen-facing square (moby_hand.c
 * DrawSprite: a POLY_FT4 at its first vertex's projection, sized by its
 * depth; MobyDraw's and SpecDraw's, the attract demo's sparks). Its
 * corners are handed over as VCD_PARTICLES' are: an offset from the
 * centre's projection, counted only where no other renderer placed the
 * key, giving way to any other's and no source for another, with the
 * centre named (VCD_SELF) and the corners its own (VCD_OWN) under
 * VCD_QUAD_ANCHOR. */
enum { VCD_SHADOWS, VCD_SKY_CLIP, VCD_GLOWS, VCD_ENV_SPLIT, VCD_PETE_CLIP, VCD_PARTICLES,
       VCD_MOBY_SPRITE, VCD_WHO_N };
#define VCD(form, who) ((form) | (who) << 4)
/* #215: a VCD_LERP cut's own fraction, or'ed into how: t / 4096 of the way
 * from a to b, as the clipper moved its integer ends (the sky through a
 * portal: sky_clip_hand.c CutSide's IR0). Where the cut through the edge's
 * line leaves its key with no place (more than 8 pixels off, an ambiguous
 * end, two cuts placed apart), the cache places it t of the way between
 * a's and b's exact places instead (an ambiguous end: its last projection
 * in the frame's order), at the depth there; both ends need depths. Such a
 * place is kept apart from the hand-overs: it is no source for another,
 * and a polygon takes it only for a vertex nothing else finds (vcache.c
 * frac_hand). how's bit 8 says t is there, its high half is t. */
#define VCD_T(t) ((int)(0x100u | (unsigned)(unsigned short)(t) << 16))
#define VCD_HAS_T(how) (((unsigned)(how) & 0x100u) != 0)
#define VCD_T_OF(how) ((int)(short)((unsigned)(how) >> 16))
/* #216: a glow's or a moby shadow's own points, kept apart from the
 * hand-overs (hk) by the projection that made them. A key holds whatever
 * projected or was handed over at its pixel, so where another point shares
 * it (another renderer's cut, another moby's shadow corner, the world's
 * vertex) the key names no single point and the hand-over leaves the
 * vertex with none. Those renderers also name their points by the call
 * that made them, under (sxy, b), b the key of their polygons' first
 * vertex (the fan's centre, which the walk reads from the polygon):
 *  - VCD_SELF (alone: no hand-over): sxy is the projection the renderer
 *    made p projections back (0: its last), named by its place in the
 *    frame's order;
 *  - VCD_OWN (with an alias or offset hand-over, as before): the point is
 *    also its source's own point (a's under (a, b), else a's last
 *    projection in the frame's order) plus the offset.
 * A polygon of theirs takes these only where nothing else finds it (after
 * #181's, #197's and #202's resolution), every vertex not found having one
 * (vcache.c own_look): every polygon found before is found as it was. A
 * point whose projection the GTE could not give (behind the eye) is drawn
 * as the PS1 draws it, and its vertex is counted exempt (VCX_NO_PROJ).
 *
 * #217: the world's pieces split on the last list (env_hand.c SplitLast).
 * A piece queued there names its corners (VCD_SELF) under its first
 * vertex's key; each split point's VCD_PERSP hand-over adds VCD_OWN with q
 * that anchor (p stays its fraction). Where an end's key gives no source
 * (an ambiguous or invalid key: a corner the GTE clamped to the screen's
 * limit, which other clamped points share), the end is taken at its own
 * point, after the hand-over's two passes (#202) fail; a place made so is
 * tainted (#202: it counts only where nothing else placed the key), and
 * may lie far from the PS1's key (a clamped end's exact place: within
 * 16384 pixels, not 1024). An end with no projection (behind the eye)
 * leaves the key with none, its vertex exempt (VCX_NO_PROJ). A
 * piece the split queues again, or draws, names the corners it keeps
 * under its own first vertex (VCD_SELF with VCD_OWN: sxy's own point under
 * q, if any, becomes its own point under b), and the walk's own-point step
 * above takes a world piece's too. Each corner is named under the anchor
 * VCD_CORNER(first vertex's key, its corner number), so two corners on one
 * key (both clamped to one screen corner) stay apart; the VCD_PERSP
 * hand-over gives its ends' corner numbers in how (VCD_ENDS). */
#define VCD_OWN 0x200
#define VCD_SELF 0x400
#define VCD_ENDS(ia, ib) ((int)((unsigned)(ia) << 16 | (unsigned)(ib) << 20)) /* #217 (VCD_PERSP) */
#define VCD_ENDS_A(how) (((unsigned)(how) >> 16) & 15u)
#define VCD_ENDS_B(how) (((unsigned)(how) >> 20) & 15u)
#define VCD_CORNER(anchor, i) ((unsigned)(anchor) ^ (unsigned)(i) << 28)
/* #229: where two split points of different pieces fall on one pixel (the
 * integer midpoints of clamped corners) the key names no single point, and
 * D182 drops both. So each split point is also kept as its piece's own,
 * apart from the hand-overs: its place and depths under its key and the
 * anchor VCD_CORNER(piece's anchor, VCD_EDGE(ia, ib)), which each GT3 that
 * SplitLast emits moves to VCD_CORNER(its own anchor, its vertex number) as
 * it does its corners (VCD_SELF with VCD_OWN; p 1 for a split point), so a
 * GT3 queued again finds its ends there too. Where its ends' keys give no
 * place, it is made from the piece's own ends, paired however far apart
 * their depths are (a polygon found so whose depths no choice brings under
 * 4 times apart is drawn affine, as any such polygon is). A
 * piece's corner the grid moved off its projection (GridCorrect: no entry,
 * or another point's) is kept the same way, at the projection that made it
 * (VCD_SELF names it). The walk's own-point step takes these only for a
 * world polygon nothing else finds; no hand-over reads them (vcache.c Sp). */
#define VCD_EDGE(ia, ib) (4u + 4u * (unsigned)(ia) + (unsigned)(ib)) /* ia < ib: 5..15 */
/* #229: a world piece's anchor (above, and #217's corners') is all its
 * corners' keys and texture coordinates mixed, not its first vertex's key
 * alone: GT3s of one piece that start at one point and have two different
 * corners on one clamped key at one vertex number (or two split points on
 * one pixel) named both under one anchor, so neither was kept. Each vertex's
 * term: its key xy, its u/v (the low half of the primitive's word after
 * xy), and its place in the primitive (0..3); the anchor is the terms xored. */
#define VCD_PIECE_V(xy, uv, i)                                                                 \
  (((unsigned)(xy) ^ (unsigned)(unsigned short)(uv) * 0x9E3779B1u) *                          \
   (0x85EBCA77u + 0x40000000u * (unsigned)(i)))
/* #243: a screen-facing quad's anchor (VCD_PARTICLES', VCD_MOBY_SPRITE's):
 * its four corners' keys, k0..k3 in the primitive's order, mixed as
 * VCD_PIECE_V mixes a world piece's (no u/v); the walk mixes a quad's
 * vertices the same way (its order 0 1 3 2 is the primitive's) */
#define VCD_QUAD_ANCHOR(k0, k1, k2, k3)                                                        \
  (VCD_PIECE_V(k0, 0, 0) ^ VCD_PIECE_V(k1, 0, 1) ^ VCD_PIECE_V(k2, 0, 2) ^ VCD_PIECE_V(k3, 0, 3))
/* #229: a grid point GridCorrect moved, named (VCD_SELF) under this anchor
 * once for every piece of its grid: a world quad drawn at once (not split)
 * finds its moved corner there */
#define VCD_MOVED 0xFFFFFFFFu
/* #242: Spyro clipped at the floor (pete_render_hand.c ClipTriangle). Where
 * two of his edges cross the floor at one pixel (they crowd along the floor's
 * line on screen), the two clip points are different points under one key,
 * and D182 drops both. So with VCD_KEEP or'ed into a VCD_PERSP hand-over,
 * the point is also kept as its polygon's own (vcache.c Sp, as #229's world
 * points), under q: VCD_CORNER(the drawn primitive's anchor, the point's place
 * in it), the anchor VCD_PIECE_V's terms of all its vertices xored. The
 * hand-over itself (hk) is as before. The walk takes these only for a
 * SpyroDraw polygon nothing else finds, for each of its vertices not found.
 * An edge's end whose key names no single point (two of Spyro's vertices on
 * one pixel) is taken at its own projection: while Spyro is clipped, his
 * renderer names each vertex's projection (VCD_SELF) under VCD_PETE_V(its
 * index), and the clip point's hand-over gives its ends' indices in how
 * (VCD_PETE_ENDS). A drawn vertex of a clipped primitive (VCD_SELF with
 * VCD_KEEP, b its VCD_PETE_V) is kept the same way under q, at its own
 * projection, so a vertex of his whose key names no single point is found
 * there too. None of these touch the hand-overs (hk).
 * #242: a moby shadow's nudged corner (VCD_ALIAS with VCD_OWN) whose source
 * key holds two of its shadow's corners (a far shadow, a few pixels wide)
 * has no own point there (two under one key and anchor: dead). With q
 * non-zero, that corner is the projection q - 1 back (0: the last), as
 * VCD_SELF names one; it is taken only where the source's own point is dead,
 * so every own point kept before is kept as it was. */
#define VCD_KEEP 0x800
#define VCD_PETE_V(j) (0x7FFF0000u | (unsigned)(j)) /* (y 32767: no screen key's) */
#define VCD_PETE_ENDS(ja, jb) ((int)((unsigned)(ja) << 16 | (unsigned)(jb) << 24)) /* (0..255) */
#define VCD_PETE_ENDS_A(how) (((unsigned)(how) >> 16) & 255u)
#define VCD_PETE_ENDS_B(how) (((unsigned)(how) >> 24) & 255u)
/* #226: a moby shadow's centre is also named (VCD_SELF) under this anchor of
 * its own. A shadow seen nearly edge-on has a corner on its centre's pixel,
 * and that corner's own point is under (centre, centre) too, so the
 * centre's there is dead. The walk reads this one only for a shadow polygon's
 * first vertex (its centre) that nothing found and whose own point under
 * (centre, centre) is missing or dead: a polygon every earlier step, #216's
 * own points included, leaves unfound. (y's top nibble flipped: no
 * screen key's, which lie within -1024..1023.) */
#define VCD_CENTRE(c) VCD_CORNER(c, 15u)
typedef void (*PsxVcacheDeriveHook)(int how, unsigned int sxy, unsigned int a, unsigned int b,
                                    int p, int q);
extern PsxVcacheDeriveHook g_psyxRtpDeriveHook;
void psx_vcache_pres_derive_at(PsxVcacheDeriveHook *hook);
/* A renderer's call, nothing when the cache doesn't record. The call
 * through the pointer is in psx_vc_derive (vcache.c; the presenter's
 * render_ctx.c pres_vc_derive), as gte_native.h's projections call
 * ngte_vcache: the renderers themselves call no function pointer (the
 * presenter's tests/pres/link_check.py). */
void psx_vc_derive(int how, unsigned int sxy, unsigned int a, unsigned int b, int p, int q);
#define PSX_VC_DERIVE(how, sxy, a, b, p, q)                                                    \
  do {                                                                                         \
    if (__builtin_expect(g_psyxRtpDeriveHook != 0, 0))                                         \
      psx_vc_derive((how), (sxy), (a), (b), (p), (q));                                         \
  } while (0)

/* The walk's (gpu_walk.c, native_draw.c), when psx_vcache_polys (mode 1 or
 * 2): a polygon's vertices (a GrVertex each, 3 or 4, before a quad is split
 * into triangles) with the primitive's own screen coordinates. It fills
 * each vertex's tcx/tcy/_p0/_p1 (PsyCross's poly hook, patch 0007, before
 * D117) and, at side, the polygon's answers for the renderer (D43), one for
 * each vertex after the walk's quad split (3 or 6): dx, dy (0 where the
 * position stays integer) and w (1 unless the whole polygon was found), so
 * the renderer reads them in order instead of looking each one up. NULL:
 * no answers (psx_vcache_poly_ref, the form of PsyCross's hook: walk_check's
 * reference walk).
 *
 * g_vcache_side is the answers of the vertex buffer a walk is filling: the
 * walk gives each polygon g_vcache_side + its first vertex's index
 * (native_draw.c), whichever walk's buffer it is, and the renderer's
 * GR_UpdateVertexBuffer reads them at the same indices, for the vertices
 * whose reference has VREF_POLY. Inline, one array is enough because only
 * one walk fills a buffer at a time and draws it before another starts:
 * the game's (on the parse thread too, D71) is joined before the
 * presenter's runs inline. On its own thread (#162, below) the presenter's
 * answers go to its own array at the same index instead. Until D152 the
 * answers were placed by the buffer the renderer had drawn last, so with
 * two walks taking turns (the presenter's in-between frame, stage 7f)
 * neither wrote any and both drew with old ones. */
/* terrain_gpu=1's faces (#357). Points that share a pixel have no exact
 * place under its key, and a polygon's corner there is drawn on the whole
 * pixel (VREF_NOPOS), as the face beside it is. The GPU's terrain is always at
 * its exact place, so beside it such a corner left a gap. The terrain the CPU
 * still draws in a list with a packet for the GPU therefore says where its
 * corners come from: per face its record and the vertices as the GTE took
 * them; the walk works a place out only for a corner that has none.
 *
 * Its own storage, one set for each of native_draw's record pools, found by
 * the record's address: the game writes a set only while it writes that
 * pool's records, and a pool is not written while its list is walked, so the
 * walk needs no other rule than the records' own. The presenter's lists
 * (#358) have a set of their own, over its own pool, with counts of their
 * own: it writes and walks them on its own thread. */
enum { VC_NOTE_SETS = 2, VC_NOTE_FACES = 2048 };
typedef struct VcNotes {
  uintptr_t base;    /* the pool's first word */
  size_t bytes;
  uint32_t lo, hi;   /* the terrain's records, as offsets */
  uint32_t nf, full;
  int r[9], ofx, ofy, h; /* the projection (no translation) */
  struct VcNote {
    uint32_t at;     /* its first corner's xy, as an offset; ascending */
    uint32_t vxy[4]; /* VXY0 and VZ0 of its corners, in the record's order */
    int16_t vz[4];
  } f[VC_NOTE_FACES];
} VcNotes;
extern VcNotes g_vc_notes[VC_NOTE_SETS];
extern VcNotes *g_vc_note; /* the set being written, or NULL */
typedef struct {
  uint32_t lists, faces, full; /* noted (the game thread's), and past the room */
  uint32_t fixed, left; /* corners given their place; still on the whole pixel, or a cut piece's */
} VcNoteStats;
extern VcNoteStats g_vc_note_stats, g_pres_vc_note_stats;
/* them, for a log, and back to 0; pres 1: the in-between frames' ("" when
 * there were none) */
void psx_vc_notes_line(int pres, char *out, size_t len);
/* The set of the pool at base begins (rows: the matrix), and ends at the
 * record `to` */
void psx_vc_notes_begin(const void *base, size_t bytes, const void *from, const int rows[9], int ofx, int ofy, int h);
void psx_vc_notes_end(const void *to);
extern VcNotes g_pres_vc_notes, *g_pres_vc_note;
void pres_vc_notes_begin(const void *base, size_t bytes, const void *from, const int rows[9], int ofx, int ofy, int h);
void pres_vc_notes_end(const void *to);
/* Room for the face whose record has its first xy at xy0, or NULL: the
 * caller fills in the corners (a triangle's three) */
static inline struct VcNote *psx_vc_note_face(VcNotes *s, const void *xy0) {
  struct VcNote *const f = &s->f[s->nf];
  if (s->nf == VC_NOTE_FACES) {
    s->full++;
    return NULL;
  }
  s->nf++;
  f->at = (uint32_t)((uintptr_t)xy0 - s->base);
  return f;
}

/* #386: a world quad's corner its 3x3 or 5x5 grid moved on the screen
 * (VCD_MOVED) found at its own projection whatever else was projected onto its
 * new pixel, by the frame's order (vcache.c grid_corner). Off, the ground
 * takes a model's point there and tears. The counts, the game's and the
 * in-between frames': */
typedef struct {
  uint32_t named; /* moved corners the renderer named */
  uint32_t quads, asked; /* the walk's: the world's quads with a corner's pixel among them, those asked of the order */
  uint32_t found, twice; /* ... with a corner found so; with two that fit (neither is taken) */
} VcGridStats;
extern VcGridStats g_vc_grid_stats[2];
extern int g_vc_grid; /* grid_corner= */
void psx_vcache_set_grid_corner(int on); /* before the cache records */

/* #381: with 1, a portal's sky is drawn with the corners the clipper worked out
 * itself (psx_sky_cut.h), not with what is found on their pixels: the horizon
 * behind a portal tilts there and the portal's edge has notches. */
void psx_vcache_set_sky_cut(int mode); /* sky_cut=, before the cache records */
int psx_vcache_sky_cut(void);          /* on (0 without memory for its lists) */

/* #401: both are on by default, in every build (vcache.c has the one place). A
 * value set (config.txt; VC_GRID_CORNER, VC_SKY_CUT) wins, whether it comes before
 * psx_vcache_enable or after. The sky's lists get their memory when the cache
 * first records with sky_cut=1, so never with 0 or with the wobble fix off.
 * The line for the log: what each one is, and why not if it can't be on */
void psx_vcache_rules_line(char *out, size_t len);

/* ---- a renderer's own corners, handed to the walk (#375) ----
 *
 * A renderer that has just projected a vertex knows its exact place, which
 * the table then finds again by the pixel it fell on, once per polygon corner,
 * and can't when several points share that pixel. With handover=1 it keeps
 * the place here instead, records nothing in the table, and each of its
 * records names its corners' entries in the VC_HAND_NAMES words in front of
 * it (native_draw.h's records are unchanged: a record's place in its pool is
 * free). The walk reads the entries by those names.
 *
 * One set for each of native_draw's record pools and one for the presenter's,
 * found by the record's address: like the notes above, written only while its
 * pool is written, which is never while the pool's list is walked.
 *
 * A draw begins with VC_HAND_HEAD words in the pool, which its range keeps
 * too: a mark, and where it lies. A pool is written from its start without
 * gaps, so a later list whose records reach the range has written over them,
 * and the range then names nothing. Until then it is good, however often its
 * list is walked.
 *
 * The choice is made once per draw, at its begin: with no room for all the
 * draw could need, it records in the table as with handover=0, and is
 * counted. So no face is left with neither. A record in a good range whose
 * names don't fit the set is looked up in the table, and counted.
 *
 * A draw of many models (#376, handover=2: MobyDraw's and SpecDraw's) is one
 * range, so the walk's search stays as short as the list's draws are few. It
 * begins with no entries, and makes the choice for each model as it comes
 * (psx_vc_hand_model). One without room is recorded in the table, its records
 * with names that never fit (psx_vc_hand_unnamed), and counted. The moby
 * shadows and the glows (handover=3) are such draws, a shadow or a glow a
 * model, and the lit mobys (handover=4, #380), each with the projection of its
 * own (a HUD model's screen offset); Spyro's shadow and the dragon ring are
 * whole ones. */
enum { VC_HAND_DEPTH = 2 };
enum { VC_HAND_SETS = 2, VC_HAND_VERTS = 8192, VC_HAND_RANGES = 16, VC_HAND_HEAD = 2, VC_HAND_NAMES = 2,
       VC_HAND_MODEL = 256 };
/* what a set can run out of (#387): the refusals and the most used are counted by it */
enum { VCH_ENTRIES, VCH_RANGES, VCH_POOL, VCH_N };
#define VC_HAND_MAGIC 0x37505950u
#define VC_HAND_AT(lo) ((lo) / 4 ^ 0x5AA5A5u) /* the second word, for a draw at byte lo */
typedef struct VcHand {
  uintptr_t base; /* the pool's first word */
  size_t bytes;
  uint32_t n, nr;  /* the entries; the draws */
  uint32_t nverts, faces, models; /* the draw being written: its vertices, its records named, its models
                                     (#376: of a draw of many) */
  uint32_t full;                  /* ... and those without room */
  uint32_t no[VCH_N];             /* ... by what they had no room in (#387) */
  uint32_t top;                   /* the most entries it held before a model dropped whole gave its own back */
  uint32_t tests, pins;           /* psx_vc_hand_pin's: triangles with no area, those pinned */
  int pin;                        /* g_vc_hand_pins */
  /* #382: the twins of the pinned (psx_vc_hand_twins), from handover=2 on:
   * the model being written (or the whole draw), its first entry and its
   * vertices; the pixels these are drawn at; those pinned, each at its own
   * place from before */
  int twin;
  uint32_t first, mverts, npin;
  uint32_t twins, crowded; /* the draw's: those pinned as another's twin; models with no room for all their vertices */
  uint32_t key[VC_HAND_MODEL];
  struct {
    uint32_t key;
    VCacheVert at;
  } was[VC_HAND_MODEL];
  float ox, oy, h; /* its projection (psx_vc_hand_proj) */
  struct {
    uint32_t lo, hi; /* a draw's words in the pool, as byte offsets */
    uint32_t exact;  /* 1: #400 signed XYZ entries. VC_HAND_DEPTH: #402 depth words before each record */
  } r[VC_HAND_RANGES];
  /* a place, as g_vcache_side's. w: 0 no projection (the eye's plane or
   * behind it: drawn at its key), negative the GTE clamped it (the depth is
   * -w, the reference VREF_CLAMP) */
  VCacheVert v[VC_HAND_VERTS];
} VcHand;
typedef struct {
  uint32_t draws, verts, faces, full; /* the renderer's: draws handed over, those without room */
  uint32_t walked, corners, none, lost; /* the walk's: polygons answered, their corners, those with no
                                           projection; polygons whose names didn't fit ... */
  uint32_t stale; /* ... or whose set was written over; both looked up in the table */
  uint32_t models; /* the renderer's (#376): the models of the draws of many (in full: those without room) */
  uint32_t tests, pins; /* triangles dropped with no area, those pinned */
  uint32_t twins, crowded; /* (#382) vertices pinned as another's twin; models too large to find them all */
  /* #387: full, by what there was no room in (the first of ranges, entries and
   * pool words that didn't fit; neither, and so in full alone: a model of more
   * vertices than its renderer hands over, a third pool) */
  uint32_t no[VCH_N];
  /* ... and the most a set held in a draw since the last window: entries,
   * ranges, words of its pool (hand_lines starts them again) */
  uint32_t top[VCH_N];
} VcHandStats;
extern VcHandStats g_vc_hand_stats[2]; /* the game's, the presenter's */
extern int g_vc_handover;      /* handover= (default 0, on the Vita 4 since #404; 1 Spyro's, 2 the regular and specular
                                  mobys' too, 3 the shadows', the glows' and the dragon ring's too, 4 the lit
                                  mobys' too) */
extern int g_pres_vc_handover; /* the same, by the presenter's name (tests/render_ctx/link_check.sh) */
void psx_vcache_set_handover(int mode); /* before the cache records */
/* #400: near_split= (default 0): the ground's nearest pieces, those the renderer's
 * last list splits (env_hand.c SplitLast), hand their corners over too, each at its
 * place in 3D, also behind the eye, where the GPU cuts the triangle. A GPU can only
 * do that with the vertex's depth as its w: a renderer that doesn't give it (its
 * expand() with persp=0, subpixel=1) draws such a corner at its mirrored place, a
 * wall over half the picture. Without subpixel (persp=1, subpixel=0) the polygons
 * beside these lie on their pixels, and a dotted seam shows. So a platform turns
 * this on only with persp=1 and subpixel=1 */
extern int g_vc_near_split, g_pres_vc_near_split;
void psx_vcache_set_near_split(int on); /* before the cache records */
extern int g_vc_hand_pins; /* 1; 0 only to measure what the pins cost: none looked at (cracks) */

/* A draw's begin, while the cache records: nverts entries (its vertices,
 * psx_vc_hand_vert, from *first on) and up to `more` appended (its clip
 * points), and the pool words it may need, names included. from: the pool's
 * next free word; the draw's records start VC_HAND_HEAD words on. NULL:
 * record in the table. */
VcHand *psx_vc_hand_begin(const void *base, size_t bytes, uint32_t *from, uint32_t nverts, uint32_t more,
                          size_t words, uint32_t *first);
VcHand *pres_vc_hand_begin(const void *base, size_t bytes, uint32_t *from, uint32_t nverts, uint32_t more,
                           size_t words, uint32_t *first);
/* to: the pool's next free word; made: the projections the draw made */
void psx_vc_hand_end(VcHand *s, const void *to, unsigned made);
void pres_vc_hand_end(VcHand *s, const void *to, unsigned made);

#ifndef VC_HAND_MUTANT
#define VC_HAND_MUTANT(m) 0 /* (tests/vcache's) */
#endif
/* the GTE's divide at its cap */
#define VC_HAND_QD ((float)0x1FFFF * (1.0f / 65536))
/* FLAG's bits: IR1, IR2, SZ3, the divide, SX or SY saturated; a sum past 44 bits */
#define VC_HAND_SAT (1u << 24 | 1u << 23 | 1u << 18 | 1u << 17 | 1u << 14 | 1u << 13)
#define VC_HAND_LOST 0x7E000000u

/* the projection of the vertices that follow: a draw's, or a model's of its
 * own (#380: a HUD model has a screen offset of its own) */
static inline void psx_vc_hand_proj(VcHand *s, int ofx, int ofy, int h) {
  if (VC_HAND_MUTANT(25) && s->models > 1)
    return;
  s->ox = (float)ofx * (1.0f / 65536), s->oy = (float)ofy * (1.0f / 65536), s->h = (float)h;
}

/* The place of the camera-space point x, y, z drawn under pixel key: the
 * exact projection, or, nearer than the GTE's divide can follow, the capped
 * one at the depth where the cap starts (D327: the game chose the model's
 * faces for that shape). clamped: the key isn't the place's own pixel.
 * Returns whether it is the capped one. */
static inline int psx_vc_hand_place(const VcHand *s, VCacheVert *o, float x, float y, float z, uint32_t key,
                                    int clamped) {
  const int sx = (int16_t)key, sy = (int16_t)(key >> 16);
  const int capped = z * VC_HAND_QD < s->h && !VC_HAND_MUTANT(8);
  float q, w = z;
  if (!(z > 0)) {
    o->dx = o->dy = o->w = 0;
    return 0;
  }
  if (capped) {
    q = VC_HAND_QD;
    w = s->h * (1.0f / VC_HAND_QD);
    clamped = sx <= -1024 || sx >= 1023 || sy <= -1024 || sy >= 1023;
  } else {
    q = s->h / z;
  }
  o->dx = s->ox + x * q - (float)sx - 0.5f;
  o->dy = s->oy + y * q - (float)sy - 0.5f;
  o->w = clamped ? -w : w;
  return capped;
}

/* A vertex as its RTPS left it: the sums (12 fraction bits), SZ3, FLAG and
 * SXY. xyz: its camera-space point, for the clip points between it and
 * another; NULL: not wanted. Returns whether it is drawn at the capped place. */
static inline int psx_vc_hand_vert(VcHand *s, uint32_t at, long long mx, long long my, long long mz,
                                   unsigned sz3, unsigned flag, uint32_t sxy, float *xyz) {
  /* (as vcache.c's rtp_apply_in: the low 12 bits as an int, no 64-bit conversion) */
  const float x = (float)(int32_t)(mx >> 12) + (float)(int32_t)(mx & 0xFFF) * (1.0f / 4096);
  const float y = (float)(int32_t)(my >> 12) + (float)(int32_t)(my & 0xFFF) * (1.0f / 4096);
  const float z = (float)(int32_t)(mz >> 12) + (float)(int32_t)(mz & 0xFFF) * (1.0f / 4096);
  if (xyz)
    xyz[0] = x, xyz[1] = y, xyz[2] = z;
  if (at - s->first < VC_HAND_MODEL)
    s->key[at - s->first] = sxy;
  return psx_vc_hand_place(s, &s->v[at], x, y, sz3 && !(flag & VC_HAND_LOST) ? z : 0, sxy,
                           (flag & VC_HAND_SAT) != 0);
}

/* #329, #348: a corner of a shadow, a glow or the dragon ring, as its RTPS left
 * it, drawn under pixel key: its exact place however near (D327's cap is the
 * models'). moved: the renderer put the key off the projection's own pixel (a
 * shadow's corner moved a line: its place, counted from the key, takes the
 * line back), or the entry names corners off it too (a glow's, each as far from
 * its own pixel as the centre is from its), so its own place is always drawn
 * (as a derived vertex's, #189). */
static inline void psx_vc_hand_point(VcHand *s, uint32_t at, long long mx, long long my, long long mz, unsigned sz3,
                                     unsigned flag, uint32_t key, int moved) {
  const float x = (float)(int32_t)(mx >> 12) + (float)(int32_t)(mx & 0xFFF) * (1.0f / 4096);
  const float y = (float)(int32_t)(my >> 12) + (float)(int32_t)(my & 0xFFF) * (1.0f / 4096);
  const float z = (float)(int32_t)(mz >> 12) + (float)(int32_t)(mz & 0xFFF) * (1.0f / 4096);
  VCacheVert *const o = &s->v[at];
  if (VC_HAND_MUTANT(20)) {
    psx_vc_hand_place(s, o, x, y, z, key, moved || (flag & VC_HAND_SAT) != 0);
    return;
  }
  if (!sz3 || (flag & VC_HAND_LOST) || !(z > 0)) { /* at or behind the eye: at its key, as the PS1 draws it */
    o->dx = o->dy = o->w = 0;
    return;
  }
  o->dx = s->ox + x * (s->h / z) - (float)(int16_t)key - 0.5f;
  o->dy = s->oy + y * (s->h / z) - (float)(int16_t)(key >> 16) - 0.5f;
  if (moved && VC_HAND_MUTANT(23)) /* (the tests': counted from its own pixel, not the key's) */
    o->dx -= (float)(int)(o->dx + (o->dx < 0 ? -0.5f : 0.5f)), o->dy -= (float)(int)(o->dy + (o->dy < 0 ? -0.5f : 0.5f));
  o->w = (moved && !VC_HAND_MUTANT(21)) || (flag & VC_HAND_SAT) ? -z : z;
}

/* The point t / 4096 of the way from a to b (their camera-space points), drawn
 * under pixel key: its entry. The key is worked out along the edge on the
 * screen, so the point's own place is always drawn (as a derived vertex's,
 * #189). */
static inline uint32_t psx_vc_hand_cut(VcHand *s, const float *a, const float *b, int t, uint32_t key) {
  const float f = (float)t * (1.0f / 4096);
  const uint32_t at = s->n++;
  psx_vc_hand_place(s, &s->v[at], a[0] + (b[0] - a[0]) * f, a[1] + (b[1] - a[1]) * f, a[2] + (b[2] - a[2]) * f,
                    key, 1);
  return at;
}

/* #400: this draw's entries are psx_vc_hand_eye's */
static inline void psx_vc_hand_exact(VcHand *s) { s->r[s->nr - 1].exact = 1; }
/* The camera-space point p drawn under pixel key, before the eye or behind it:
 * its place there is the mirrored one, its depth below 0, and place times
 * depth is what the GPU cuts the triangle with. (In the eye's plane it has no
 * place: a thousandth in front of it or behind.) */
static inline void psx_vc_hand_eye(VcHand *s, uint32_t at, const float *p, uint32_t key) {
  VCacheVert *const o = &s->v[at];
  float w = VC_HAND_MUTANT(77) && p[2] < 0 ? -p[2] : p[2];
  if (w < 1e-3f && w > -1e-3f && !VC_HAND_MUTANT(78))
    w = w < 0 ? -1e-3f : 1e-3f;
  o->dx = s->ox + p[0] * (s->h / w) - (float)(int16_t)key - 0.5f;
  o->dy = s->oy + p[1] * (s->h / w) - (float)(int16_t)(key >> 16) - 0.5f;
  o->w = w;
}

/* #382: a model can have the same vertex twice: a face dropped with no area
 * names the one, the face beside it the other. With only the named one pinned
 * they part, and a slit opens between the two faces (the ring of the home
 * worlds' balloon). So at the model's end each vertex on the same pixel, at
 * exactly the same place and depth as a pinned one was, is pinned too. The
 * pixel is compared as well: an entry holds its place counted from its pixel,
 * so different points of two pixels can look the same.
 * The pinned are found by their pixel (a small hash), and a model with none
 * costs nothing. Past VC_HAND_MODEL vertices (no model of the game's has
 * more) a twin isn't found, and the model is counted. */
static __attribute__((noinline, unused)) void psx_vc_hand_twins(VcHand *s) {
  const uint32_t n = s->mverts < VC_HAND_MODEL ? s->mverts : VC_HAND_MODEL;
  uint16_t head[64] = {0}, next[VC_HAND_MODEL];
  uint32_t i, j;
  if (s->mverts > n)
    s->crowded++;
  for (i = 0; i < s->npin; i++) {
    uint16_t *const h = &head[(s->was[i].key * 0x9E3779B1u) >> 26];
    next[i] = *h, *h = (uint16_t)(i + 1);
  }
  for (i = 0; i < n; i++) {
    VCacheVert *const v = &s->v[s->first + i];
    if (v->dx == 0 && v->dy == 0)
      continue; /* there already */
    for (j = head[(s->key[i] * 0x9E3779B1u) >> 26]; j; j = next[j - 1]) {
      const VCacheVert *const w = &s->was[j - 1].at;
      if ((s->was[j - 1].key == s->key[i] || VC_HAND_MUTANT(34)) &&
          ((v->dx == w->dx && v->dy == w->dy && v->w == w->w) || VC_HAND_MUTANT(35))) {
        v->dx = v->dy = 0;
        s->twins++;
        break;
      }
    }
  }
  s->npin = 0;
}
/* ... a vertex pinned at its pixel key: noted for its twins, unless it is
 * there already (so once: there is room for every vertex of a model) */
static inline void psx_vc_hand_pinned(VcHand *s, VCacheVert *v, uint32_t key) {
  if (s->twin && !(v->dx == 0 && v->dy == 0) && s->npin < VC_HAND_MODEL && !VC_HAND_MUTANT(33)) {
    s->was[s->npin].key = key;
    s->was[s->npin++].at = *v;
  }
  v->dx = v->dy = 0;
}

/* #376: a model of a draw of many begins: nverts entries from *first on, and
 * room for `more` appended and for the pool words it may need from wp on,
 * names included. 0: no room; it is recorded in the table. */
static inline int psx_vc_hand_model(VcHand *s, const uint32_t *wp, uint32_t nverts, uint32_t more, size_t words,
                                    uint32_t *first) {
  if (s->npin && !VC_HAND_MUTANT(36))
    psx_vc_hand_twins(s); /* the model before */
  s->npin = 0;
  if (nverts + more > VC_HAND_VERTS - s->n) {
    s->no[VC_HAND_MUTANT(37) ? VCH_POOL : VCH_ENTRIES]++;
    return 0;
  }
  if ((uintptr_t)wp - s->base + words * 4 > s->bytes) {
    s->no[VC_HAND_MUTANT(39) ? VCH_ENTRIES : VCH_POOL]++;
    return 0;
  }
  *first = s->first = s->n;
  s->mverts = nverts;
  s->n += nverts;
  s->nverts += nverts;
  s->models++;
  return 1;
}
/* ... and is dropped whole, before any record named its entries */
static inline void psx_vc_hand_unmodel(VcHand *s, uint32_t first) {
  if (s->n > s->top && !VC_HAND_MUTANT(41))
    s->top = s->n;
  s->nverts -= s->n - first;
  s->n = first;
}

/* ... or has no room: psx_vc_hand_model's 0, counted */
static inline void psx_vc_hand_full(VcHand *s) { s->full++; }

/* #376: the centre of a square that faces the screen, the camera-space point
 * xyz drawn under pixel key: its entry, which names all four corners (each is
 * drawn as far from its own pixel as the centre is from its). Its real place
 * even nearer than the cap: such a square is sized by its real depth (D327). */
static inline uint32_t psx_vc_hand_centre(VcHand *s, const float *xyz, uint32_t key) {
  const uint32_t at = s->n++;
  const float q = VC_HAND_MUTANT(14) ? VC_HAND_QD : s->h / xyz[2];
  VCacheVert *const o = &s->v[at];
  o->dx = s->ox + xyz[0] * q - (float)(int16_t)key - 0.5f;
  o->dy = s->oy + xyz[1] * q - (float)(int16_t)(key >> 16) - 0.5f;
  o->w = -xyz[2];
  return at;
}

/* A triangle the renderer dropped because the PS1's cull found no area in it
 * (entries a, b, c under pixels xa, xb, xc; it would face the camera in this
 * order, or, two, in both: a face drawn from both sides). With two of its
 * corners on one pixel its neighbours meet there on the PS1; at their exact
 * places, up to a pixel apart, they would leave a crack as wide where the
 * triangle is missing. With its corners in a line they meet along it, and
 * would leave a crack as long. So where the exact triangle faces the camera,
 * those two corners, or all three, are drawn at their pixel, as the vertex
 * cache draws different points of one pixel.
 * Far models drop some hundreds of them a draw, most with nothing to pin
 * (#376): so the corner outside the shared pixel comes last, and the test is
 * one cross product of the two points' distance. */
static inline void psx_vc_hand_pin(VcHand *s, uint32_t a, uint32_t b, uint32_t c, uint32_t xa, uint32_t xb,
                                   uint32_t xc, int two) {
  VCacheVert *p = &s->v[a], *q = &s->v[b], *r = &s->v[c];
  uint32_t at = xa, last = xc;
  float ex, ey, m;
  int line = 0;
  if (!s->pin)
    return;
  if (xa != xb) { /* turned, in the same order */
    VCacheVert *const t = p;
    if (xb == xc)
      p = q, q = r, r = t, at = xb, last = xa;
    else if (xc == xa)
      p = r, r = q, q = t, last = xb;
    else
      line = 1;
  }
  s->tests++;
  if (!(p->w > 0) || !(q->w > 0) || !(r->w > 0))
    return; /* no projection, or its pixel isn't its own */
  ex = q->dx - p->dx, ey = q->dy - p->dy;
  if (line) {
    if (VC_HAND_MUTANT(19))
      return;
    ex += (float)((int16_t)xb - (int16_t)xa), ey += (float)((int16_t)(xb >> 16) - (int16_t)(xa >> 16));
  }
  m = ex * ((float)((int16_t)(last >> 16) - (int16_t)(at >> 16)) + r->dy - p->dy) -
      ey * ((float)((int16_t)last - (int16_t)at) + r->dx - p->dx);
  if (two && !VC_HAND_MUTANT(16) ? m == 0 : !(m > 0))
    return;
  if (VC_HAND_MUTANT(12))
    return;
  s->pins++;
  psx_vc_hand_pinned(s, p, at);
  psx_vc_hand_pinned(s, q, line ? xb : at);
  if (line || last == at)
    psx_vc_hand_pinned(s, r, last);
}

/* #380: a quad (entries id under pixels xy, in the primitive's order) that the
 * renderer dropped whole; m and m2: its NCLIPs (0 1 2) and (3 1 2). The first
 * half faces the camera with m above 0, the second with m2 below 0, so a half
 * without area is pinned in the order (0 1 2) or (1 3 2). A triangle: m2 not 0. */
static inline void psx_vc_hand_drop(VcHand *s, const uint32_t *id, const uint32_t *xy, int m, int m2) {
  if (m == 0)
    psx_vc_hand_pin(s, id[0], id[1], id[2], xy[0], xy[1], xy[2], 0);
  if (m2 == 0 && VC_HAND_MUTANT(26))
    psx_vc_hand_pin(s, id[3], id[1], id[2], xy[3], xy[1], xy[2], 0);
  else if (m2 == 0)
    psx_vc_hand_pin(s, id[1], id[3], id[2], xy[1], xy[3], xy[2], 0);
}

/* The names of a record's corners, in the primitive's order (d: 0 for a
 * triangle), into the two words in front of it: 14 bits each, and the low
 * bits of its draw's VC_HAND_AT. */
static inline void psx_vc_hand_name(VcHand *s, uint32_t *w, uint32_t a, uint32_t b, uint32_t c, uint32_t d) {
  w[0] = a | b << 14 | c << 28;
  w[1] = c >> 4 | d << 10 | VC_HAND_AT(s->r[s->nr - 1].lo) << 24;
  s->faces++;
}
/* #376: names that never fit, for a record whose corners are in the table */
static inline void psx_vc_hand_unnamed(const VcHand *s, uint32_t *w) {
  w[0] = 0;
  w[1] = (VC_HAND_MUTANT(13) ? VC_HAND_AT(s->r[s->nr - 1].lo) : ~VC_HAND_AT(s->r[s->nr - 1].lo)) << 24;
}

extern int psx_vcache_polys;
void psx_vcache_poly(void *vertex, short *const *xy, int n, VCacheVert *side);
void psx_vcache_poly_ref(void *vertex, short *const *xy, int n);

/* #245: the HUD OT's primitives (order_table.c func_800168DC: 2D, made by
 * the game's C on screen by hand), noted as they are linked, so the walk's
 * lookups skip their polygons: no vertex of theirs takes a projection's
 * place (a corner on the pixel of a 3D vertex behind it took that vertex's
 * sub-pixel place, D230), and each is drawn at its integer place, as its
 * corners nothing finds already were. The logic draw's (present.c
 * port_present_note_2d) and the presenter's (pres_note_2d) into their own
 * frame's table, as the renderer contexts; pools: the narrowed copies the
 * walk parses in their place (present.c squeeze, 0 the logic draw's, 1 the
 * presenter's), all of them HUD primitives. */
void psx_vcache_note_hud(const void *prim);
void pres_vcache_note_hud(const void *prim);
void psx_vcache_hud_pool(int which, const void *pool, size_t bytes);

/* DrawOTag (libgpu.c, and the presenter's, present.c) as it returns, drawn
 * or skipped: the next frame's projections begin (nothing with mode 0). */
void psx_vcache_ot_done(void);

/* The vertex a reference names (1), or 0 if none; valid until the next
 * DrawOTag returns. The logic draw's frames only (no caller since D43). */
int psx_vcache_get(uint32_t ref, VCacheVert *out);

/* The OT walked later or on another thread (walk.c, D71): the frame's
 * table, taken as its list is handed over (before DrawOTag's done hook
 * moves on), and used while it's walked (NULL afterwards: the current
 * one). psx_vcache_double() makes the frames take turns between two
 * tables, so the next frame can record meanwhile. */
typedef struct {
  const void *tab;
  uint32_t gen;
  uint32_t sky; /* #381: the draw's id in the clipper's lists (psx_sky_cut.h) */
} PsxVcacheFrame;
int psx_vcache_double(void); /* 0 = ok */
void psx_vcache_frame_take(PsxVcacheFrame *f);
void psx_vcache_frame_use(const PsxVcacheFrame *f);

/* The presenter's frame (pres_draw.c, D129: every frame the logic draw
 * doesn't draw; #158): from here to its DrawOTag's psx_vcache_ot_done, the
 * presenter's projections record into a table of its own and its polygons
 * are looked up there, so neither kind of frame finds the other's. walks:
 * 0 when its DrawOTag won't walk or call the done hook (the GPU disabled).
 * Returns the presenter's projection hook (render_ctx.h
 * g_pres_rtp_value_hook), NULL when the cache doesn't record. Called on
 * the game thread, after the game's walk is joined. */
typedef void (*PsxVcacheValueHook)(const int *proj, int vx, int vy, int vz, unsigned int sxy,
                                   int sz3);
PsxVcacheValueHook psx_vcache_pres_begin(int walks);

/* The native projections' record (#205; the sky's records too since #213,
 * sky_hand.c): gte_native.h's RTPS and RTPT, while
 * the hook above (or the game's g_psyxRtpValueHook) is set, call the cache
 * by name with the registers by pointer, their generation (NgteProj gen:
 * the same generation, the same registers) and the sums and SZ3 the GTE
 * emulation worked out (NgteRtp), instead of copying 15 registers into the
 * hook's form for each vertex and summing again here. ngte_vcache
 * (declared in gte_native.h) records the game's into the logic draw's
 * table, pres_vcache_ngte (the presenter's build's ngte_vcache,
 * render_ctx_names.h) the presenter's into its own; each is what the hook
 * set then does with the same projection. g_ngte_gen and g_pres_ngte_gen
 * (gte_native.h) count the two builds' generations. */
struct NgteProj;
struct NgteRtp;
void pres_vcache_ngte(const struct NgteProj *p, unsigned int vxy, unsigned int vz,
                      const struct NgteRtp *o);

/* The presenter's frame on its own thread (the Vita's pres_thread=1, D126;
 * #162), beside the logic draw:
 *  - psx_vcache_pres_async_ok: it may run there. The cache records and
 *    the presenter's table and answers' array are there (made by its first
 *    psx_vcache_pres_begin, inline), so its answers can be written from its
 *    first polygon;
 *  - psx_vcache_pres_detach (the game thread, after psx_vcache_pres_begin,
 *    before the job is posted and the logic draw starts): the frame opened
 *    becomes the presenter's thread's. A polygon whose vertices aren't in
 *    the game's walk's buffer is then the presenter's: looked up in its
 *    table, its answers at the index the walk gives (D152) but in
 *    psx_vcache_pres_side (not g_vcache_side), its counters in
 *    g_vcache_pres_work. The logic draw's polygons and table are as
 *    without it;
 *  - psx_vcache_pres_end (the presenter's thread, as its buffer closes,
 *    after its last polygon): the frame ends (DrawOTag's done hook doesn't
 *    run for it there). Nothing if no frame was detached;
 *  - psx_vcache_pres_side: the presenter's answers (NULL until its first
 *    frame with the cache recording), read by its thread as it records its
 *    vertex buffer. */
int psx_vcache_pres_async_ok(void);
void psx_vcache_pres_detach(void);
void psx_vcache_pres_end(void);
const VCacheVert *psx_vcache_pres_side(void);

/* What the cache's work cost (issue #159), never reset, beside vcache.c's
 * work counters (g_vcache_work: projections, polygons, vertices, misses):
 * g_vcache_cost the game thread's, g_vcache_pres_cost the presenter's
 * thread's (#162), one writer each. Counts that don't depend on timing:
 * float divisions, the table's slots probed, and the 32-byte lines of the
 * table touched (a model: the lines the accesses fall in), for the records
 * (projections) and the lookups (polygon vertices). psx_vcache_stats_sum()
 * logs them ("vcache cost" lines) since its last call. */
enum {
  VCC_REC_DIV,
  VCC_REC_PROBES,
  VCC_REC_LINES,
  VCC_LOOK_DIV,
  VCC_LOOK_PROBES,
  VCC_LOOK_LINES,
  VCC_N
};

/* The cache's work (issue #160, D165), never reset, one writer each:
 * g_vcache_work the game thread's (and its walk's), g_vcache_pres_work the
 * presenter's thread's (#162). The Vita's work counters (perfcount.c, vc.*)
 * are the game thread's. */
enum {
  VCW_PROJ,     /* projections recorded */
  VCW_POLYS,    /* polygons looked up */
  VCW_VERTS,    /* ... their vertices */
  VCW_MISSES,   /* ... of those not found */
  VCW_INVALID,  /* projections recorded as invalid: never used (#178) */
  VCW_FALLBACK, /* polygons drawn affine because a vertex's key was invalid (#178) */
  VCW_CLAMPED,  /* projections the GTE clamped, recorded at their exact position (#178) */
  VCW_N
};
/* Each thread's counters on cache lines of their own (#193): [0] the game
 * thread's (g_vcache_work, g_vcache_cost), [1] the presenter's thread's
 * (g_vcache_pres_work, g_vcache_pres_cost). Until #193 the four arrays were
 * packed together, so the presenter's adds on core 1 and the logic draw's
 * on core 0 wrote the same 32-byte lines while both draws ran. */
typedef struct {
  unsigned work[VCW_N];
  unsigned cost[VCC_N];
} __attribute__((aligned(64))) VCacheCounters;
extern VCacheCounters g_vcache_ctr[2];
#define g_vcache_work (g_vcache_ctr[0].work)
#define g_vcache_pres_work (g_vcache_ctr[1].work)
#define g_vcache_cost (g_vcache_ctr[0].cost)
#define g_vcache_pres_cost (g_vcache_ctr[1].cost)

/* The logic draw's records by thread (#179), never reset: [0] the game
 * thread's, [1] its walk's (the parse thread on the Vita, D71): projections
 * kept for later (the game thread's only), worked out at once as they came
 * (likewise), worked out in all, and the divisions, probes and table lines
 * that cost (the records' part of g_vcache_cost, which has both), and the
 * 32-byte lines of the store the kept ones were written to (a model, as the
 * table's; not in g_vcache_cost, as #193 left the presenter's). Each thread
 * adds its own once a frame.
 * #272 (D270, docs/vcache-core2.md): [2] the core-2 helper's (vc_helper=1),
 * and the helper's words after VCR_STORE: the projections the game thread
 * worked out at once because the helper was behind (VCR_BEHIND, [0]),
 * entries an owner took before the helper reached them (VCR_STEAL, [0] the
 * game thread, [1] the walk), entries an owner took while the helper was
 * working on its copy, which it then dropped (VCR_DROP, [0] or [1]; #272
 * attempt 2: an owner never waits for the helper), the entries the helper
 * worked out (VCR_ENTS, [2]) and the staged copies owners adopted
 * (VCR_ADOPT, [0] or [1]); 0 with vc_helper=0. */
enum {
  VCR_KEPT, VCR_ONCE, VCR_WORKED, VCR_DIV, VCR_PROBES, VCR_LINES, VCR_STORE,
  VCR_BEHIND, VCR_STEAL, VCR_DROP, VCR_ADOPT, VCR_ENTS, VCR_N
};
extern unsigned g_vcache_rec[3][VCR_N];

/* #272 (D270, docs/vcache-core2.md): the vertex cache's helper, a thread
 * that works out the logic draw's kept projections while the game thread
 * records (on the Vita core 2, below the render thread: pres_thread.c).
 * psx_vcache_set_helper, before the cache records: 0 (the default) none,
 * today's code; 1 the helper (its thread then runs
 * psx_vcache_helper_loop); 2 a diagnostic with no helper: every projection
 * of a lazy logic frame is kept while the store has room, so the walk
 * works them all out (the game thread's cost of a kept projection). The
 * same answers in each. Host builds read VC_HELPER=0/1/2
 * (psx_vcache_enable) and start the helper's thread themselves. */
typedef struct {
  void (*sleep)(unsigned us); /* the helper's: until wake() or us microseconds */
  void (*wake)(void);         /* the game thread's: the helper has work */
} PsxVcacheHelperOps;
void psx_vcache_set_helper(int mode);
int psx_vcache_helper_mode(void);
void psx_vcache_helper_loop(const PsxVcacheHelperOps *ops); /* the thread's body; never returns */
/* running totals since the start (each word written by one thread, or by
 * atomic adds; read as a word each), for the platform's line */
typedef struct {
  unsigned worked;   /* projections the helper worked out (its repeats skipped among them) */
  unsigned ents;     /* entries it worked out (a claim each) */
  unsigned busy_us;  /* its time on a table with work */
  unsigned kept;     /* the logic draw's projections the game thread kept */
  unsigned behind;   /* ... worked out at once because the helper was behind */
  unsigned steal;    /* entries owners took before the helper */
  unsigned drop;     /* ... while it worked on its copy (the copy dropped; never a wait) */
  unsigned adopt;    /* its staged copies owners adopted */
  unsigned hs_wait;  /* tables the game thread waited for the helper to leave */
  unsigned hs_max_us; /* the longest of those waits since the start */
  unsigned far_full; /* far or lfar slots refused, the array full (VCacheStats far_full, both kinds) */
} PsxVcacheHelperStats;
void psx_vcache_helper_stats(PsxVcacheHelperStats *out);

/* Renderer contexts (#211): which renderer wrote a polygon, so a vertex
 * left with no entry can be told apart: missed (a 3D renderer's vertex the
 * cache should have placed) or exempt (drawn in screen space on purpose).
 * A renderer, as it returns, tells the cache the primitives it wrote in the
 * frame being recorded: the primitive buffer's pointer before and after
 * (p0, p1) and native_draw's record cursor before and after (n0, n1; nb the
 * record pool's start after, for a pool begun in the call). The name is its
 * hand C's (render_hand.h HAND_RENDERER's hand: "EnvDraw"...). The walk
 * then finds the polygon's primitive (or record) among the frame's ranges,
 * the smallest that holds it, a copy's (walk.c, D71) by its offset in its
 * 16 MB window. #222: for the counters, by its offset in the game's memory
 * (psx_arena.h), the copy's too: the native build's (the Vita's) blocks
 * aren't 16 MB-aligned, so there a primitive the walk read from the copy
 * (the portals' sky) was filed outside; #244: the placement's renderer
 * gates (#215, #217, #221, #227) compare the same offsets. So the class
 * comes from what the frame recorded, not from the walk's timing. Classes:
 *  - a known renderer's (VCX_ENV...VCX_PORTAL_SKY_FOG) or another marked
 *    one's (VCX_OTHER): missed;
 *  - VCX_PORTAL_FACE (a portal's face: screen corners clipped flat at the
 *    portal's outline, place-only hand-overs) and VCX_OUTSIDE (in no
 *    renderer's range: the HUD's text and boxes, fades, borders, drawn by
 *    the game's own C into the HUD OT, order_table.c func_800168DC; #222:
 *    in some a vertex shares a pixel with a projection and is found, e.g.
 *    the title menu's borders, TitlescreenDrawSprite, over the 3D scene;
 *    #245: the HUD OT's polygons are no longer looked up, hud_polys):
 *    exempt;
 *  - VCX_UNMARKED: the frame has no range at all (no renderer told the
 *    cache), so nothing says which;
 *  - VCX_NO_PROJ (#216): a glow's or moby shadow's vertex whose own point
 *    (VCD_OWN) comes from a projection the GTE could not give (a glow
 *    behind the eye, its centre clamped to the screen's limit): drawn as
 *    the PS1 draws it, exempt; #217: a world split point whose end has no
 *    projection (behind the eye) too.
 * psx_vc_ctx is the logic draw's, pres_vc_ctx the presenter build's (its
 * objects may call only pres_ names, tests/render_ctx/link_check.sh); both
 * do nothing when the cache doesn't record. Only for the counters: no
 * answer changes. */
enum {
  VCX_ENV,             /* EnvDraw */
  VCX_MOBY,            /* MobyDraw */
  VCX_LIT,             /* LitDraw */
  VCX_SPEC,            /* SpecDraw */
  VCX_SPYRO,           /* SpyroDraw */
  VCX_SPYRO_SHADOW,    /* SpyroShadow */
  VCX_MOBY_SHADOWS,    /* MobyShadows */
  VCX_FLAME,           /* FlameDraw */
  VCX_PARTICLES,       /* ParticlesDraw */
  VCX_GLOWS,           /* GlowsAndSparkles */
  VCX_RING,            /* DragonRing */
  VCX_SKY,             /* SkyDraw */
  VCX_FOG_SKY,         /* FogSky */
  VCX_PORTAL_SKY,      /* PortalSkyPlain */
  VCX_PORTAL_SKY_FOG,  /* PortalSkyFog */
  VCX_PORTAL_FACE,     /* PortalFace (exempt) */
  VCX_OTHER,           /* a marked renderer with another name */
  VCX_OUTSIDE,         /* in no renderer's range (exempt) */
  VCX_UNMARKED,        /* the frame has no ranges */
  VCX_NO_PROJ,         /* #216: a glow's or shadow's point made from a projection the GTE could
                          not give (behind the eye): the PS1's place (exempt) */
  VCX_N
};
void psx_vc_ctx(const char *name, uintptr_t p0, uintptr_t p1, uintptr_t n0, uintptr_t n1,
                uintptr_t nb);
void pres_vc_ctx(const char *name, uintptr_t p0, uintptr_t p1, uintptr_t n0, uintptr_t n1,
                 uintptr_t nb);

/* Counters since the start or the last psx_vcache_stats_reset() (the Vita
 * takes them with psx_vcache_stats_take instead, #181), by kind of frame:
 * [VC_LOGIC] the logic draw's, [VC_PRES] the presenter's. */
enum { VC_LOGIC = 0, VC_PRES = 1 };

#ifndef __vita__
/* #218, host builds only (not in the Vita's): the record compares a native
 * projection's registers by their generation (gte_native.h NgteProj gen,
 * #205), so a renderer that changes a field after a projection without
 * ngte_proj_regen would get another projection's answers. With the check on
 * (VC_CHECK_GEN=1 in the environment, read at the first native projection,
 * or psx_vcache_set_check_gen(1); off by default), each generation's fields
 * as its first projection had them are compared word by word with every
 * later projection of that generation, and each that differs counts as
 * gen_stale under the renderer context that returns next (VCX_*), with a
 * `vcache gen check:` line in each report. psx_vcache_gen_stale: kind's
 * count in context cx, -1 for all, VCX_N for those no renderer has named
 * yet. Counts only: no answer changes. */
void psx_vcache_set_check_gen(int on);
unsigned psx_vcache_gen_stale(int kind, int cx);
#endif
/* Why an ambiguous vertex was left ambiguous (#197, VCacheStats res_why):
 * its polygon also has a vertex with no entry that nothing finds (not a
 * quad's only one, or none of its corners' order names it: no hand-over
 * either), an invalid vertex, or a vertex handed over as a place only
 * (flat); an invalid projection under its key near the polygon's others;
 * a clamped point among several near ones; no depth choice under 4
 * (depths 4x apart, or the derived vertex's plane); the frame's log full or
 * too many depths */
enum { RW_NONE, RW_INVALID, RW_FLAT, RW_INV_NEAR, RW_CLAMP_SEV, RW_SPREAD, RW_FULL, RW_N };
typedef struct {
  unsigned frames;    /* DrawOTag calls */
  unsigned records;   /* vertices projected */
  unsigned invalid;   /* clamped, overflowed or sf=0: never used */
  unsigned ambiguous; /* another vertex with different values had the same SXY */
  unsigned full;      /* not recorded: table full */
  unsigned peak;      /* most entries in one frame */
  unsigned polys;     /* polygons looked up */
  unsigned persp;     /* ... with every vertex found */
  unsigned verts;     /* polygon vertices looked up */
  unsigned hits;      /* ... found */
  unsigned miss_none, miss_invalid, miss_ambiguous; /* ... not found, and why */
  unsigned other;     /* hits on an entry the other kind of frame's projections made */
  unsigned side_lost; /* polygon vertices whose answer couldn't go to g_vcache_side (not in
                         a known vertex buffer): the renderer reads another walk's there */
  /* #178 */
  unsigned clamped;     /* projections the GTE clamped, recorded at their exact position */
  unsigned fallback;    /* polygons drawn affine because a vertex's key was invalid */
  unsigned clamp_polys; /* polygons with a clamped vertex found */
  unsigned clamp_persp; /* ... drawn with every vertex found (perspective) */
  unsigned spread;      /* polygons with every vertex found, drawn affine: depths 4x apart */
  unsigned inv_depth;   /* projections invalid: a depth of 0 or less */
  unsigned inv_key;     /* ... the key isn't the GTE's answer for the inputs */
  /* #183: a quad's one vertex with no entry, found again from its polygon
   * (vcache.c derive), counted in hits (and its polygon in persp), not in
   * miss_none */
  unsigned derived;  /* ... drawn with the polygon's depth */
  unsigned der_snap; /* ... of those at the projection recorded before the renderer moved it */
  /* #181: vertices whose key is ambiguous (different points on its pixel)
   * drawn with a depth from the projections under it near the polygon's
   * others in the frame's order (vcache.c resolve), counted in hits (and
   * their polygon in persp), not in miss_ambiguous; #192: a clamped point
   * the order names alone at its own place (counted in clamp_polys too),
   * and keys with more than 32 projections */
  unsigned resolved;
  unsigned res_order; /* ... of those where the order left one point */
  /* #189: vertices with no entry found from their renderer's hand-over
   * (PSX_VC_DERIVE), by renderer, counted in hits (and their polygon in
   * persp when every vertex is found), not in miss_none */
  unsigned hooked[VCD_WHO_N];
  /* ... the hand-overs: made, kept (a place for their key), a source not
   * usable, a key placed differently by another (left with none), the
   * frame's table of them full */
  unsigned hk_calls, hk_kept, hk_nosrc, hk_conflict, hk_full;
  /* #197: ambiguous vertices found again together with their polygon's one
   * vertex with no entry (a quad's: resolved, then derived; counted in
   * resolved and derived too), and those left ambiguous (miss_ambiguous) by
   * why (RW_*) */
  unsigned res_der;
  unsigned res_why[RW_N];
  /* #202: hand-overs cut at an edge's pixel another cut had placed
   * differently, merged into one place (their mean) */
  unsigned hk_merged;
  /* #202: derived vertices at the projection the order named whose depth
   * is that projection's own, chosen with the polygon's others, where the
   * plane through those gave none (counted in derived too) */
  unsigned der_own;
  /* #202: hand-overs of one point (an alias, an offset) whose source key is
   * ambiguous, kept as that key's; and the vertices found so, resolved
   * from the frame's order (counted in hits, not in hooked or resolved) */
  unsigned hk_ambsrc, res_alias;
  /* #211: the vertices left with no entry (miss_none), by the renderer
   * context whose primitive their polygon is (VCX_*, above): their sum is
   * miss_none */
  unsigned ne[VCX_N];
  /* #215: vertices with no entry found at their cut's own fraction (VCD_T;
   * counted in hits and hooked too); the cuts placed so, and those with an
   * end not usable or more than 8 pixels from their key */
  unsigned hk_frac, fr_kept, fr_nosrc;
  /* #230: a cut's fallback places kept (vcache.c fa_put: a cut of a cut on
   * one pixel, a cut made from such a key, two own fractions fr drops, ends
   * 4 times apart), those seeded with hk's place for a cut of a cut, and
   * the vertices found from them (counted in hk_frac, hits and hooked too) */
  unsigned fa_kept, fa_seed, fa_found;
  /* #216: vertices found from their renderer's own point (VCD_OWN,
   * VCD_SELF; counted in hits, not in hooked), those of them whose key was
   * ambiguous (not counted in resolved), the vertices of their polygons
   * found otherwise but drawn at their own point too (one projection's
   * depths for the whole polygon), and the own points kept, not usable when
   * made (no source, or the projection named is not the key's; #226: not
   * counting a world corner the grid moved, kept as its piece's own instead,
   * sp_moved; two different points under one key are not counted here),
   * and not kept (full) */
  unsigned own_found, own_amb, own_over, own_kept, own_nosrc, own_full;
  /* #217: the world's split points (VCD_PERSP with VCD_OWN) placed from
   * their ends' own points, where an end's key gave none (an ambiguous or
   * invalid key: corners the GTE clamped to the screen's limit) */
  unsigned hk_own;
  /* #217: quads' vertices with no entry derived at their place with a
   * depth from a projection the frame's order named but derive couldn't
   * take (two places, or a key with different points), where the plane
   * through the others gave none (counted in derived too) */
  unsigned der_named;
  /* #217: world split points not placed because an end has no projection
   * (behind the eye), marked so their vertices count as exempt
   * (VCX_NO_PROJ) */
  unsigned hk_noproj;
  /* #229: world points kept as their piece's own (psx_vcache.h VCD_EDGE):
   * vertices found from one (counted in hits and own_found too), the
   * records made (split points, the moves to each GT3, moved corners), not
   * kept (full), the split points among them placed only by pairing ends
   * whose depths are 4x apart or more, and the corners the grid moved; and
   * the world polygons found from their own points whose depths no choice
   * brings under 4x apart, drawn affine (counted in spread too); and the
   * ambiguous corners of world quads found so, resolved from the frame's
   * order near their moved corner's own projection (counted in resolved),
   * and the moved corners found where those weren't (their polygon drawn
   * affine, its ambiguous corners left as they were) */
  unsigned sp_found, sp_kept, sp_full, sp_wide, sp_moved, sp_spread, sp_res, sp_part;
  /* #242: Spyro's clip points (VCD_KEEP): vertices found from their
   * polygon's own one (counted in hits and own_found too), the records made
   * and not kept (full: they share #229's store); moby shadows' nudged
   * corners whose own point was taken from their corner's projection (the
   * source key's own point dead) */
  unsigned pk_found, pk_kept, pk_full, own_corner;
  /* #221: projections recorded in the overflow, their probe past VC_PROBE
   * (32) slots (none recorded before: counted in full then); and the
   * polygons' vertices found there (#379: any renderer's) */
  unsigned ov_kept, ov_found;
  /* #226: moby shadows' centres not found whose own point under (centre,
   * centre) was missing or dead, taken under VCD_CENTRE (counted in hits
   * and own_found too, when their polygon is found so) */
  unsigned own_centre;
  /* #237: projections of frames whose order log was full (8,192) placed
   * past it (vcache.c Xlog: read by the own points, their names and, since
   * #378, derive's order, not by resolve), and those that got no place there
   * either (that store full too, or no memory for it) */
  unsigned ord_x, ord_lost;
  /* #266: vertices with no entry counted exempt (VCX_NO_PROJ) because
   * their world polygon has a corner with no projection (#217's split point
   * with an end behind the eye, or an own point with none): the polygon
   * has no depth there, so it is drawn affine at its keys whatever the
   * others find (counted in miss_none too) */
  unsigned np_poly;
  /* #245: polygons of the HUD OT (psx_vcache_note_hud) not looked up,
   * and their vertices (each drawn at its integer place) */
  unsigned hud_polys, hud_verts;
  /* #296 (D270): candidates (#178) and clamped log places (#192) out of an
   * int16's range not kept because the frame's far or lfar array was full
   * (VC_FAR, VC_LFAR: 1,024 each). Which one is turned away then depends on
   * the order the slots are taken in, which #272's helper makes timing; the
   * host routes' same-answers gate needs it at 0. The `vcache far:` line. */
  unsigned far_full;
} __attribute__((aligned(64))) VCacheStats; /* each kind's own lines (#193) */
extern VCacheStats g_vcache_stats[2];
void psx_vcache_stats_reset(void);
/* At the end of a list, on its walk thread. own identifies the presenter's
 * separate walk. The inline presenter can also use the game walk. */
void psx_vcache_walk_complete(int own);
/* the two kinds' counters added (peak: the larger); also logs the cost
 * line (above) since the last call: both reports call it once a report */
void psx_vcache_stats_sum(VCacheStats *out);
/* The Vita's report (#181), from another thread than the walks': each
 * kind's counters since its last call (win) and their sum, with the same
 * lines as psx_vcache_stats_sum. Polygon and vertex lookup counts cover
 * complete walks per kind (#419). Other counters, including projection
 * and frame totals, are sampled independently and may straddle a walk.
 * It writes none of them but the peaks: a
 * reset (psx_vcache_stats_reset) from there raced the walk's adds, and a
 * lost one carried a whole report's polygons into the next (the 44% of
 * logs/owner-20261120-1056 at vblank 3,600). */
void psx_vcache_stats_take(VCacheStats win[2], VCacheStats *sum);

#ifdef __cplusplus
}
#endif

#endif
