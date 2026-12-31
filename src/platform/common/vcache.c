/* Vertex cache (psx_vcache.h, decisions D39).
 *
 * RTPS/RTPT: PsyCross's GTE, and gte_inline.h's commands, call rtp_hook
 * after the integer projection; the hand renderers' native RTPS
 * (fast_render=2) call rtp_value_hook with the same values (D89). The hook
 * recomputes the same transform from the input registers without
 * the truncations (MAC >> 12, h/SZ3 by UNR division) and records the exact
 * screen position and depth under the SXY2 the game got. It only reads
 * (gteRegs, or the values it is given) and writes only this file's table.
 *
 * Spyro projects every vertex it draws through RTPS, including the midpoints
 * of subdivided near terrain (r_environment.s averages them in 3D, then
 * projects), and stores SXY2 into its prims unchanged, so the prim's
 * coordinates find the entry.
 *
 * Depth comes with a scale. The world renderer (r_environment.s) zeroes the
 * GTE's translation and projects camera-relative vertices, in units that
 * differ between its passes by powers of two: the same screen point comes
 * back with depths 4 or 16 times apart, and its near "precision" path
 * (all three coordinates within +-256) projects single vertices with their
 * coordinates times 16, so one polygon can mix scales. Two different
 * vertices can also land on the same integer pixel in one frame. So each
 * entry keeps up to four candidates (position and depth): every distinct
 * projection under its key, plus depth / 16 for a vertex that may be a
 * precision one (no translation, every coordinate a multiple of 16 below
 * 4096, but for the grids' borrow in y, #181). psx_vcache_poly then picks,
 * for each polygon, the candidates whose depths have the smallest spread:
 * one point at another scale is 4 or 16 times off, another point on the
 * same pixel is as far off as it is in depth, and a real polygon's depths
 * are much closer. A key with more than four is ambiguous (since #181,
 * resolved from the frame's order where it can be, below).
 *
 * Clamped projections (#178). When the GTE saturated IR1/IR2, SX/SY or
 * SZ3, or its division overflowed (H >= 2 SZ3), the SXY2 the game got isn't
 * the vertex's projection: at 16:9 the sides show large, close polygons
 * that cross the edge of the screen the 4:3 projection was made for. Until
 * #178 such a vertex was invalid and its polygons fell back (affine, the
 * clamped point pulled in). The hook checks the key against the GTE's own
 * answer from the same inputs, with its clamps, and records the exact,
 * unclamped position and depth under it, which the renderer draws even
 * without subpixel (VREF_CLAMP). Such a position can lie far outside the
 * screen: one that doesn't fit a candidate's int16 (1/256 pixel, +-128
 * pixels) goes to the table's far array (VC_FAR floats a frame), and the
 * candidate holds its index (dy FAR_MARK). Saturated keys collide (one
 * SX = 1023 for many points), so a clamped projection and another point
 * under one key make it ambiguous, never "multi" (T_MULTI's integer
 * position is the clamped one); since #192 the frame's order can name the
 * clamped point for a polygon (resolve, below). Still invalid: a depth of 0
 * or less, and a key that isn't the GTE's answer for these inputs.
 *
 * Ambiguous keys (#181). More than four different points under one key
 * (far mobys and far ground at a long draw distance) made it ambiguous,
 * never used: every polygon with such a vertex was drawn affine, and as
 * the camera moved, polygons switched between perspective and affine. The
 * table keeps the answer of each projection under a key with different
 * points (lc), so a polygon whose other vertices are found takes, for that
 * vertex, the depths of the projections under its key near theirs in the
 * frame's order (resolve), its position the key's integer one (#192: a
 * clamped point's own place, when the order names it alone).
 *
 * Sub-pixel positions are decided per key, not per polygon: a key that
 * is found gives every polygon using it the same point, and one that isn't
 * leaves it at the integer position everywhere, so polygons sharing a
 * vertex never crack apart. So the position is always candidate 0's, and
 * a key whose candidates are more than 1/8 pixel apart keeps the integer
 * position, whichever candidate's depth a polygon takes: with each
 * polygon's own pick, neighbours took points up to a pixel apart and the
 * waterfall showed a dashed crack.
 *
 * DrawOTag: each polygon's vertices are looked up (psx_vcache_poly) while the OT
 * is parsed, which happens inside DrawOTag, before the table moves on to the
 * next frame (done_hook). A frame is everything projected between two
 * DrawOTag calls; Spyro builds and draws its OT in the same frame
 * (gamestates/draw.c), and the presentation passes (D30) do too.
 *
 * When the OT is walked later or elsewhere (walk.c, D71), the frame's table
 * goes with the list (psx_vcache_frame_take) and the next frame records
 * into a second one: the two tables take turns.
 *
 * The presenter (D125-D129) draws every frame the logic draw doesn't, from
 * its own build of the renderers, on the game thread when the cache is on
 * (D126). Its projections come through its own hook (g_pres_rtp_value_hook)
 * into a table of its own, and from psx_vcache_pres_begin to its DrawOTag's
 * done hook its polygons are looked up there (#158). Before, it recorded
 * nothing and looked up the logic draw's table, between two logic frames:
 * its vertices were found in the update's projections or not at all, and
 * its done hook cut the logic frame's table short.
 *
 * On its own thread (the Vita's pres_thread=1, D126; #162) the presenter's
 * frame runs beside the logic draw, so nothing global may say whose frame
 * it is. The game thread opens it as above, then hands it over
 * (psx_vcache_pres_detach, as it places the job's buffer): from there a
 * polygon is the presenter's when its vertices aren't in the game's walk's
 * buffer (psx_gpu_game_walk, the only buffer the logic draw walks into),
 * and its answers go to a side array of the presenter's own (made with its
 * table, at its first frame, drawn inline), at the index its walk gives
 * (D152), which travels with its buffer to the render thread. The worker
 * ends the frame as its buffer closes (psx_vcache_pres_end). The
 * presenter's thread touches only its own table, its own side array, its
 * own counters and the presenter's VCacheStats; the logic draw never
 * reads the flag that says a presenter's frame is open.
 *
 * Vertices the renderer moved after projecting them (#183). The world
 * renderer's subdivision grids move their inner points on screen
 * (env_hand.c GridCorrect, the PS1's blend toward its affine look), so the
 * key such a point is drawn under was never recorded, and every quad using
 * it fell back to the PS1's drawing: they were most of the vertices with
 * no entry. A quad with one such vertex finds it again (derive): the grids
 * are projected in order, so the frame's order of projections (each
 * table's log) names the projection it was, and it is drawn there with
 * that depth, the place kept per key for the frame.
 *
 * The renderers' other screen-space vertices (#189): moby shadows' nudged
 * corners, the sky's portal cuts, glows' rims, the world's split midpoints
 * and Spyro's floor clip are made from projected points on screen, so they
 * have no projection either. Their renderers hand them over as they make
 * them (PSX_VC_DERIVE: an alias, a 2D cut at an outline, an offset, a 3D point between
 * two), and the cache keeps each one's exact place and depths, from its
 * sources' entries, in the table's hand-overs (hk). A vertex with no entry
 * is looked for there; one with an entry keeps it. 2D polygons (the HUD,
 * the title, fades, the border) stay as they were.
 *
 * Both at once (#197): a quad whose one vertex with no entry the order
 * names (derive) and whose other missing ones are ambiguous keys (resolve)
 * gets both: the projection derive names is one more of the polygon's
 * places in the order for resolve, and the depths resolve gives are the
 * third corner derive's plane needs. A vertex whose hand-over was dropped
 * because its source was ambiguous still has none.
 *
 * The cost (#159; D89 measured the cache at ~4.5 ms a vblank of the game
 * thread on hardware): every answer is as before, with less work. A record
 * finds its entry before the maths, and an ambiguous key needs none. Depth
 * ratios are compared without dividing unless the quotient's rounding
 * could decide the comparison (same_depth, under4, under3999). An entry is
 * 40 bytes, not 44. The g_vcache_cost counters count the divisions, probes
 * and table lines.
 *
 * A cheaper record (#205; D199 put the record at 85% of the logic draw's
 * non-raster time on the host): the hand renderers' native projections
 * call the record by name (ngte_vcache, pres_vcache_ngte) with their
 * registers by pointer and the sums and SZ3 the GTE emulation worked out,
 * so the record neither copies 15 registers a vertex for the value hook nor
 * multiplies them again (Pt), and a kept projection's registers are
 * compared with the last ones kept by their generation (gte_native.h
 * NgteProj gen), not word by word. The same sums, the same registers kept:
 * every answer is as before. Since #213 the sky's records (sky_hand.c) come
 * the same way, with no sums (NGTE_NO_SUMS: summed from the registers when
 * worked out at once, as from the words before), and the portal sky's
 * (sky_clip_hand.c) take one generation a draw, not one a sector; only the
 * register file's (rtp_hook) still pass words.
 *
 * The last misses (#202), tagged by renderer on host routes through
 * Artisans, its portal into Stone Hill and Stone Hill at 2x:
 *  - As Spyro flies into a portal, the sky through it fills the screen
 *    and its cuts at the portal's outline are most of the vertices with no
 *    entry: many sides cross one edge at the same integer pixel, each at
 *    its own exact point, and a key two hand-overs placed apart was
 *    dropped. Cuts of one renderer at one key within HK_MERGE pixels now
 *    share a place, their mean, which lies on the edge. So that nothing
 *    placed before changes, a place read from a merged one (taint) counts
 *    only where nothing else placed the key, and every hand-over's sources
 *    are first taken as before (hk_place with taint NULL).
 *  - A derived grid point at the projection the order named whose plane
 *    gives no depth (behind the eye, or 4 times off) takes that
 *    projection's own depth, chosen with the quad's other corners'.
 *  - A shadow's nudged corner or a glow's rim whose source key is
 *    ambiguous is kept as that key's (asrc), and a polygon whose vertices
 *    with no entry are all such is resolved from the frame's order, each
 *    drawn at its own key, as an ambiguous vertex is.
 * Left: 2D polygons, far mobys' clamped points among several, sky cuts
 * too far from their key or from an ambiguous end. (#302: a clamped point
 * among several is placed where the key's places all lie within a few
 * pixels, or one point's depth alone fits its polygon: res_several. Left of
 * those: far mobys whose saturated points spread wider, and models close to
 * the eye crossing the screen's edge, whose points have the same depths.
 * #310: those renderers, MobyDraw, SpecDraw and SpyroDraw, now name each
 * saturated projection and keep each drawn face's vertices at theirs:
 * VCD_NAMED, nm.) (The particles'
 * screen-facing quads: since #209 their renderer hands over each corner
 * as an offset from the projected centre, VCD_PARTICLES.)
 *
 * Cheaper walk lookups (#206; D199 put psx_vcache_poly and choose at about
 * 30% of the logic draw's non-raster host time, and resolve grows at
 * 2x): the polygon's depth choice and resolve's depth list test
 * ratios against 4, 3.999 and 1.02 on the depths' bits where that is exact
 * (under4b, under3999b, same_depthb), the float tests deciding otherwise;
 * choose tests each candidate against 4 once; and resolve finds a key's
 * projections near the polygon's others by walking its chain and the
 * anchors, sorted, together, not each place against every anchor. Every
 * answer is as before. */
#include "psx_vcache.h"

#include <assert.h> /* PsyCross headers use static_assert */
#include <math.h>
#include <stddef.h>
#include <stdio.h> /* #211: snprintf */
#include <stdlib.h>
#include <string.h>
#include <time.h> /* #204: the quota's clock */
#ifdef __vita__
#include <psp2/kernel/processmgr.h>
#endif
/* #272: the host's helper thread (psx_vcache_set_helper; the Vita's is
 * pres_thread.c's) */
#if !defined(__vita__) && (defined(__linux__) || defined(__APPLE__))
#define VH_HOST_THREAD 1
#include <pthread.h>
#include <sched.h>
#else
#define VH_HOST_THREAD 0
#endif

#include "psx_arena.h" /* #222: g_psx_arena_base, PSX_MEM_SIZE (cx_ofs) */
#include "psx_gpu.h"
#include "psx_sky_cut.h" /* #381 */
#include "psx/gtereg.h"
#include "psx/libgpu.h"
#include "../../game/gte_native.h" /* NgteProj, NgteRtp: the native projections' record (#205) */

void PsyX_Log(const char *fmt, ...); /* the platform's log (gpu_walk.c's too) */

/* tests/vcache/test_vcache_helper_real.c compiles this file with VH_TEST: a
 * delay before each of the helper's projections (to widen the windows), a
 * pause now and then while it has an entry in W (a preemption: before its
 * copy's check, 0, and before it stages it, 1; #272 attempt 2) and its
 * mutants, one deliberate error each, which it must catch. Every other
 * build compiles them out. */
#ifdef VH_TEST
extern int g_vh_test_mutant;
void vh_test_delay(void);
void vh_test_pause(int where);
#define VH_MUTANT(m) (g_vh_test_mutant == (m))
#define VH_DELAY() vh_test_delay()
#define VH_PAUSE(w) vh_test_pause(w)
#else
#if VC_CHECK /* tools/vcache_check.sh's host build (below, ck_env) */
static int s_ck_mutant;
#define VH_MUTANT(m) (s_ck_mutant == (m))
#else
#define VH_MUTANT(m) 0
#endif
#define VH_DELAY() ((void)0)
#define VH_PAUSE(w) ((void)0)
#endif

/* 8192 entries (320 KB) stay in the A9's L2; a frame projects up to ~4100
 * distinct points (logs/run6-host-demo-vcache2), and recording stops at
 * 3/4 full rather than probe far */
#ifndef VC_CHECK
#define VC_CHECK 0
#endif
#if VC_CHECK
/* tools/vcache_check.sh's host builds: 1 writes every polygon's answers (ck_poly,
 * VC_CHECK_OUT), 2 is the reference as well: room for every key and every place, and
 * it stops where it has none after all (CK_ROOM). VC_CHECK_MUTANT: a VH_MUTANT, to
 * show the check catches it. No other build has any of it. */
__attribute__((constructor)) static void ck_env(void) {
  const char *const m = getenv("VC_CHECK_MUTANT");
  s_ck_mutant = m ? atoi(m) : 0;
}
#endif
#if VC_CHECK == 2
#define CK_ROOM(ok, what)                                                                          \
  do {                                                                                             \
    if (!(ok)) {                                                                                   \
      fprintf(stderr, "vcache_check: the reference has no room for " what "\n");                   \
      abort();                                                                                     \
    }                                                                                              \
  } while (0)
#else
#define CK_ROOM(ok, what) ((void)0)
#endif
#define VC_BITS 13
#if VC_CHECK == 2 /* (level 51 at 4x: over 8,191 keys and 16,384 points in a frame) */
#define VC_SIZE (1u << (VC_BITS + 1))
#define VC_PROBE VC_SIZE
#define VC_MAX (VC_SIZE - 1)
#define VC_LOG 49152 /* (never full, so resolve reads every frame's) */
#define VC_XLOG 8192u
#define VC_XLFAR 8192
#define VC_FAR 8192
#define VC_LFAR 8192
typedef uint32_t LogW;
#define LOG_LC 0x80000000u
#define LOG_CL 0x40000000u
#define LOG_NONE 0xFFFFFu
#define LOG_E(x) ((x) & LOG_NONE)
#else
#define VC_SIZE (1u << VC_BITS)
#define VC_PROBE 32
#define VC_MAX (VC_SIZE * 3 / 4) /* entries per frame before recording stops */
#define VC_FAR 1024 /* exact positions out of a candidate's int16 range, per frame (#178) */
#define VC_LFAR 1024   /* those places out of a candidate's int16 range, per frame (#192) */
#define VC_LOG 8192  /* projections a frame in the order they came (#183) */
#define VC_XLOG 8192 /* places past a full log (#237), and the far ones' positions */
#define VC_XLFAR 512
#define LOG_LC 0x8000u /* a log place's flag: lc holds its answer (#181) */
#define LOG_CL 0x4000u /* ... a clamped projection's (#192: its own place, in lc or lfar) */
#define LOG_E(x) ((x) & 0x3FFFu) /* a log place's entry (#378: the overflow's too), or LOG_NONE */
/* #378: the place of a projection with no entry at all (its probe ran out and the
 * overflow is full, or the frame has its VC_MAX entries). It is kept so the places
 * after it stay where the renderers' grids expect them (derive_place's a + b - o),
 * and it names no entry: never a slot's index, see each reader. */
#define LOG_NONE 0x3FFFu
typedef uint16_t LogW; /* a log place's word */
#endif
/* #221: entries a frame for records whose probe ran out, apart from the
 * table's slots (s[VC_SIZE...]; ov_find) */
#define VC_OV 64
#define VC_CANDS 4
#define FAR_MARK INT16_MIN /* a candidate's dy: dx is the far array's index (fix8 never gives it) */
#define VREF_CAND_SHIFT 24 /* which of the entry's candidates (VREF bits 24-25) */
#define VC_DER 512   /* keys a frame's polygons derived (#183) */
#define VC_NOSEQ 0xFFFFu
#define VC_DROP 65536u /* bits (a power of two): a frame of level 51 at 4x has up to 2,109 such keys, 3 in 100 of them */

enum { E_VALID = 1, E_INVALID = 2, E_AMBIGUOUS = 3 };

/* One projection recorded under a key: its position (1/256 pixel, from the
 * pixel centre) and depth. */
typedef struct {
  int16_t dx, dy;
  float w;
} Cand;

/* An entry: its key, a tag, and the candidates. The tag holds the entry's
 * frame (24 bits: an entry from another frame is empty) and the rest of
 * what was its own 32-bit header before #159, so an entry is 40 bytes, not
 * 44: a probe and the first candidate fall in one 32-byte line more often. */
#define T_STATE(t) ((t) & 3u)      /* E_* (0: just made) */
#define T_N(t) (((t) >> 2) & 7u)   /* candidates */
#define T_MULTI 0x20u              /* candidates more than 1/8 pixel apart: different points */
#define T_SRC 0x40u                /* made by the presenter's projections (VC_PRES) */
#define T_CLAMP 0x80u              /* a projection under it was clamped by the GTE (#178) */
#define T_PEND 0x100u              /* projections waiting to be worked out (the presenter's, #193) */
#define T_GEN_SHIFT 9
#define T_GEN(t) ((t) >> T_GEN_SHIFT)
#define VC_GEN_END (1u << 23)      /* a table's frames count 1 to this, then from 1 again */

/* #228: the last projection an entry's maths was worked out for at once
 * this frame (rtp_point): its registers' generation (gte_native.h NgteProj
 * gen; 0: none, or the entry made since) and vertex, and whether it was
 * clamped. A projection the same in each (an exact repeat: a point two
 * sectors share, a grid's corner projected again) has the same answer; while
 * its entry is valid with one point, that answer is already among its
 * candidates and is logged nowhere, so the repeat changes nothing and its
 * maths is skipped. 12 bytes, in the table's rp array (RP_ARRAY, D221's). */
typedef struct {
  uint32_t g;
  int16_t vx, vy, vz;
  uint16_t clamped;
} Rp;
/* #259: the same in 8 bytes, kept in the entry itself where its candidate
 * 3 would go, while it has at most three (RP_ENTRY, the default): in the
 * lines its probe and candidates read, where D221's array cost a line of
 * its own on every record. The generation is its distance from the table's
 * frame's first (Table rp_g0) plus 1, in 15 bits (0: none), with the
 * clamped flag above: a generation 0x7FFF or more past the frame's first
 * keeps none and skips none, so a kept one names one generation exactly. */
typedef struct {
  uint16_t gc; /* RPE_G: the generation's distance + 1; RPE_CL: clamped */
  int16_t vx, vy, vz;
} RpE;
#define RPE_G 0x7FFFu
#define RPE_CL 0x8000u

typedef struct {
  uint32_t key; /* SXY2: (SY << 16) | (SX & 0xFFFF) */
  uint32_t tag;
  /* #259: with RP_ENTRY, candidate 3's place holds the entry's RpE while
   * it has at most three. Only candidates below T_N are ever read, and a
   * fourth one written there ends it (rp_skip reads it only while
   * T_N <= 3). */
  union {
    Cand c[VC_CANDS];
    struct {
      Cand c012[3];
      RpE rp;
    } e;
  };
} Entry;
_Static_assert(sizeof(Entry) == 40, "an entry stays 40 bytes (#159)");

/* #296 (D270 step 1, docs/vcache-core2.md): an entry's tag is read and
 * written as a relaxed atomic where another thread may touch the entry at
 * once: the probes (find_in, look, ov_find), the walk's prefetch and fast
 * path, and the commit (set_state, add_cand, rtp_apply_in, lz_add, rp_skip,
 * rp_keep, lz_flush, lz_need). With #272's helper on core 2 the game
 * thread's and the walk's probes read the tags of entries the helper is
 * writing, for the key and generation only, which never change while an
 * entry is current. The same instructions on both targets (ldr/str, mov);
 * only the compiler's freedom to merge or split the accesses goes. The log's
 * words (Table log, below) the same way. */
#define VC_TAG_LD(e) __atomic_load_n(&(e)->tag, __ATOMIC_RELAXED)
#define VC_TAG_ST(e, v) __atomic_store_n(&(e)->tag, (uint32_t)(v), __ATOMIC_RELAXED)
#define VC_LOG_LD(tb, r) ((unsigned)__atomic_load_n(&(tb)->log[r], __ATOMIC_RELAXED))
#define VC_LOG_ST(tb, r, v) __atomic_store_n(&(tb)->log[r], (LogW)(v), __ATOMIC_RELAXED)

/* A key with no entry whose position a polygon derived (#183): the same
 * for every polygon of the frame that uses it, so they don't crack apart.
 * dx, dy: pixels from the key's pixel centre; slot: the entry + 1 of the
 * projection it is, or 0 (kept at its key, the polygon's plane depth). */
typedef struct {
  uint32_t key, gen;
  float dx, dy;
  uint32_t slot;
} Der;

/* A point a renderer handed over (#189, psx_vcache.h PSX_VC_DERIVE): its
 * key, frame, place (pixels from the key's pixel centre) and depths (c[].w;
 * their dx, dy unused), the renderer (VCD_SHADOWS...), and dead: placed
 * differently by two hand-overs, so not used (#202: but for cuts at one
 * edge's pixel, merged; and taint, asrc, below). */
#define VC_HK 1024 /* hand-overs a frame */
#define HK_MERGE 2.0f /* #202: cuts at one edge's pixel this close share a place */
typedef struct {
  uint32_t key, gen;
  float dx, dy;
  uint8_t n, who, dead, placed; /* n 0: a place only (flat: a portal face's cut) */
  Cand c[VC_CANDS];
  float sx, sy; /* #202: the places merged on one edge, added (placed: how many) */
  uint8_t taint; /* #202: made from a merged place (only where nothing else placed the key) */
  uint16_t asrc; /* #202: an alias or offset of an ambiguous key: its entry + 1 (taint set, no place) */
  uint8_t low; /* #209: a particle quad's corner: gives way to any other renderer's, and is no
                * source for one (as if not there for every other hand-over) */
} Hk;
/* #217: a world split point one of whose ends has no projection (behind the
 * eye): not placed, low set, so no hand-over reads it, and the next that
 * places the key overwrites it as an empty slot; its vertex is exempt
 * (VCX_NO_PROJ) */
#define HK_NOPROJ(h) (!(h)->placed && (h)->low && !(h)->dead)

/* A renderer context's primitives in a frame (#211, psx_vcache.h VCX_*):
 * [lo, hi), when pb the primitive buffer's by cx_ofs (#222: the walk may
 * read them from walk.c's copy, whose addresses map to the same offsets;
 * usable only if ok, all in one block: #366, wherever its 16 MB boundaries
 * are), else a record pool's whole addresses (native_draw). #244: the
 * counters and the placement's gates alike; until #244 the gates compared
 * the low 24 bits, which in the native build (the Vita's, neither block
 * 16 MB-aligned) never matched a primitive read from the copy */
#define VC_CX 128 /* ranges a frame */
#define VC_HUD 512 /* #245: HUD OT primitives a frame (present.c's MAX_2D) */
#define VC_FR 256 /* #215: cuts a frame placed at their own fraction (frac_hand) */
/* #230: a cut's fallback place, in fr under its key with y's top nibble
 * flipped (as VCD_CENTRE), which no screen key has (fa_put) */
#define FR_ALT(key) VCD_CORNER(key, 15u)
typedef struct {
  uintptr_t lo, hi;
  uint8_t cx, pb, ok;
} Cx;

/* #216: a glow's or moby shadow's own point (psx_vcache.h VCD_OWN,
 * VCD_SELF): its key and its polygon's first vertex's (anchor), its frame,
 * the projection it comes from (r, its place in the frame's order) and its
 * offset in pixels from that projection's place; dead: two different
 * points under one key and anchor. The place is worked out by the walk,
 * and only for a polygon nothing else finds (own_point). */
#define VC_OW 2048
typedef struct {
  uint32_t key, anchor, gen;
  uint16_t r;
  uint8_t dead, placed;
  int32_t ox, oy;
} Ow;

/* #229: a world point kept as its piece's own (psx_vcache.h VCD_EDGE): a
 * split point under its piece's anchor and edge, moved to each GT3 that
 * keeps it, or a corner the grid moved, under its piece's anchor and corner
 * number. Its place (pixels from its key's pixel centre) and depths, worked
 * out when it is made; dead: two different points under one key and
 * anchor. No hand-over reads these (hk stays as it was): only the walk's
 * own-point step, for a world polygon nothing else finds, and a split
 * point's end here (sp_place). */
#define VC_SP 1024 /* (as hk: a frame's split points, their moves and moved corners; sp_full counts any not kept) */
typedef struct {
  uint32_t key, anchor, gen;
  float dx, dy;
  float w[VC_CANDS];
  uint8_t n, dead, placed;
  uint8_t back; /* #386: ... and how many projections before its grid's last */
  uint16_t r; /* a moved corner's projection, its place in the frame's order (SP_NOR: a split point) */
} Sp;
#define SP_NOR 0xFFFFu
#define GK_BITS 4096u /* (#386: a frame moves up to about 300) */
static inline unsigned gk_bit(uint32_t key) { return key * 0x9E3779B1u >> 20 & (GK_BITS - 1); }
/* #401: on in every build unless a value is set: the one place for both defaults */
int g_vc_grid = 1;         /* grid_corner= (psx_vcache.h) */
static int s_sky_want = 1; /* sky_cut=, the wish: g_sky_cut is whether it has its lists */
VcGridStats g_vc_grid_stats[2];
#define GS_ADD(c) __atomic_store_n(&(c), (c) + 1, __ATOMIC_RELAXED) /* (one walk writes it, the report reads it) */

/* #310: a saturated projection named by the renderer that made it. A far
 * moby's vertex whose IR1 or IR2 saturated, or a close one's whose SX or SY
 * did, lands on a key that other clamped points share (a moby's far
 * vertices pile onto a few keys), so neither the key nor the frame's order
 * says which point a polygon's vertex is (resolve: RW_CLAMP_SEV, where
 * #302's res_several gives none). MobyDraw, SpecDraw and SpyroDraw
 * (moby_hand.c, pete_render_hand.c) say it themselves: with who VCD_NAMED,
 *  - VCD_SELF: the projection made p back (0: the frame's last; key's) is
 *    named under (key, b), b the vertex's name (the moby drawn and its
 *    vertex index; Spyro's VCD_PETE_V);
 *  - VCD_SELF | VCD_KEEP: that named projection is a drawn polygon's vertex,
 *    kept under (key, q), q = VCD_CORNER(the polygon's anchor, its place):
 *    the anchor its vertices' keys mixed as VCD_PIECE_V mixes them (u/v 0 for
 *    a moby's: an untextured face has none the walk could read; Spyro's
 *    faces' own u/v), as the walk mixes them.
 * Both go to the table's nm, apart from every other store, so no point kept
 * before changes; the walk reads them only for a polygon of those renderers
 * that nothing before it found (poly_full's last own-point step).
 * VCD_NAMED is the who past psx_vcache.h's list (VCD_WHO_N): no hand-over
 * counter (hooked) has a place for it, and none is made. */
#define VCD_NAMED VCD_WHO_N
#define VC_NM_BITS 12
#define VC_NM (1u << VC_NM_BITS) /* names and kept vertices a frame */
#define NM_NEAR 0.5f /* two named points this close under one key and anchor: the first kept (nm_put) */
#define NM_LIM 1048576.0f /* a named point's place from its key: a clamped one lies far off the screen */
/* the counters, per kind of frame (the `vcache named:` line) */
enum {
  NM_NAMED,    /* projections named */
  NM_NOSRC,    /* ... not the frame's last projection under their key (not kept) */
  NM_KEPT,     /* drawn vertices kept */
  NM_NONAME,   /* ... with no usable name (none, or two projections under one) */
  NM_FULL,     /* names or vertices not kept: nm full */
  NM_MERGED,   /* second named points within NM_NEAR of the first (the first kept) */
  NM_FOUND,    /* polygon vertices found from a kept one */
  NM_POLYS,    /* ... their polygons */
  NM_TRIED,    /* polygons of those renderers this step looked at */
  NM_SEV_MOBY, /* vertices left a clamped point among several (RW_CLAMP_SEV), by renderer */
  NM_SEV_SPEC,
  NM_SEV_SPYRO,
  NM_SEV_LIT,
  NM_SEV_OTHER,
  NM_UV_TRIED, /* #325: MobyDraw and SpecDraw polygons looked at again by u/v or colour */
  NM_UV_FOUND, /* ... vertices found from a kept one */
  NM_UV_POLYS, /* ... their polygons */
  NM_N
};
static unsigned s_nm[2][NM_N];
#define NM_ADD(kind, f, v) __atomic_fetch_add(&s_nm[kind][f], (unsigned)(v), __ATOMIC_RELAXED)

/* #318: vertices left ambiguous on a polygon of one point (every vertex at
 * one screen point: no area, nothing to place; not counted under a reason,
 * RW_*), and those left at an invalid projection near (RW_INV_NEAR), by
 * renderer (the `vcache one point:` line; the resolved line's last count) */
enum {
  OP_ONE_SPYRO, /* one point: SpyroDraw */
  OP_ONE_OTHER,
  OP_INV_SPYRO, /* an invalid projection near: SpyroDraw */
  OP_INV_SHADOW, /* SpyroShadow */
  OP_INV_RING,   /* DragonRing */
  OP_INV_MOBY,   /* MobyDraw */
  OP_INV_OTHER,
  /* #312: polygons found whole whose depths no choice brought under 4 times
   * apart (spread), drawn perspective-correct after all (spread_fix): a
   * MobyDraw polygon, every vertex one candidate; a world polygon with a
   * corner the grid moved onto another point's key (its vertices so) */
  OP_SPR_MOBY,
  OP_SPR_MOVED,
  OP_SPR_MOVED_V,
  /* #336: a near model's polygons drawn at the GTE's capped divide
   * (near_model), by renderer, their vertices capped, and the polygons left
   * as they were since a vertex's capped place isn't its key's */
  OP_NR_MOBY,
  OP_NR_LIT,
  OP_NR_SPEC,
  OP_NR_SPYRO,
  OP_NR_V,
  OP_NR_MIXED, /* ... those with a vertex past the cap too */
  OP_NR_OFF,
  OP_N
};
static unsigned s_op[2][OP_N];
static unsigned s_opv[OP_N]; /* the report's: the run's or the window's (op_take) */
#define OP_ADD(kind, f, v) __atomic_fetch_add(&s_op[kind][f], (unsigned)(v), __ATOMIC_RELAXED)

/* #237: a frame's order past its log. A frame whose log is full (VC_LOG
 * projections: only the host's 2x Stone Hill has had one) keeps placing its
 * later projections here, at places VC_LOG on, with their own answers
 * (lc's, #181) and far places (lfar's, #192), apart from the log. The names
 * read them (the own points, #216, a moved corner's place, #229, and the
 * walk's own-point step), and since #378 derive's order (derive_place): the
 * last/prev chains go on through them (log_index), so a corner the grid
 * moved late in such a frame is found at its own projection as one early in
 * it is; it used to stay at the pixel it was moved to, up to 37 pixels
 * off. By default resolve still gives up on a full log (RW_FULL). The host
 * can opt into the extended order (#383). Made the first time a table's log fills
 * (malloc, as the lazy store): a table that never fills one gains nothing. */
typedef struct {
  LogW log[VC_XLOG]; /* as Table log: the entry, LOG_LC, LOG_CL */
  Cand lc[VC_XLOG];
  float lfar[VC_XLFAR][2];
  /* #378: Table prev of the whole order, the log's places and these, in such
   * a frame (written by the walk, log_index; ord_prevs) */
  uint16_t prev[VC_LOG + VC_XLOG];
} Xlog;

struct Lazy; /* the projections kept for later (#193, #179; below) */

typedef struct {
  Entry s[VC_SIZE + VC_OV]; /* (#221: the overflow's after the slots) */
  int stale; /* holds frames from before its count came round: cleared before it records */
  Hk hk[VC_HK]; /* the frame's hand-overs (#189), written by its renderers */
  /* the keys the walk of this table's frame derived (#183), written only
   * by that walk */
  Der der[VC_DER];
  /* The frame's projections in the order they came (#183): each one's
   * entry (log, nlog of them; #237: then xl's, nx of them), written as
   * they're recorded. The walk's
   * first derivation of the frame (idx_gen) indexes them: each entry's
   * last (last, VC_NOSEQ: none) and the one before it under the same
   * entry (prev; #378: xl's prev in a frame with places past the log). */
  unsigned nlog;
  uint32_t idx_gen;
  unsigned idx_n; /* #378: ... and how many it had then (ord_n) */
  LogW log[VC_LOG];
  uint16_t prev[VC_LOG], last[VC_SIZE + VC_OV];
  /* #378: how many of the frame's projections have no entry (LOG_NONE), and a bit
   * for the key of each, by a hash (VC_DROP bits, made the first time the table has
   * one; NULL: none yet, or no memory): a corner on one has no entry because of
   * that, not because its grid moved it (derive_place). And for the key such a
   * point was moved to (own_self): nothing says where it belongs */
  unsigned ndrop;
  uint32_t *drop;
  /* The answer of each projection a key with different points (or one
   * made ambiguous) had after its first (#181), at its log place, flagged
   * LOG_LC there: position as a candidate's, w > 0 its depth, w < 0 minus
   * the depth of a point that may be a precision one (-w / 16 is then a
   * depth too), 0 none (invalid, clamped or far). A place without the flag
   * is the entry's first projection or the first's point again: candidate
   * 0's position at one of the candidates' depths there. */
  Cand lc[VC_LOG];
  /* (#296: lc_line, the cost model's line of lc last written, is the
   * writing thread's now: Sink lc_line) */
  unsigned lc_line_unused; /* (kept so the cost model's lines of the rest stay where they were) */
  /* the exact positions (pixels from the pixel centre) of this table's
   * frame's candidates that don't fit an int16 (#178): only indexed by the
   * frame's own entries, so never cleared */
  float far[VC_FAR][2];
  /* #179 (last, so the cost model's lines of the rest stay where they
   * were): this frame's projections kept on their entries' lists (lazy, in
   * the store lz) or worked out at once; and the far array's positions this
   * frame (#178; was the Rec's: the walk now works out a frame's
   * projections while the next frame records into the other table) */
  int lazy, lz_tried;
  struct Lazy *lz;
  unsigned nfar;
  /* #192: the exact positions of the clamped projections lc holds that
   * don't fit an int16, one per projection (far is one per key's
   * candidate), nlfar of them this frame; only indexed by the frame's own
   * lc, so never cleared */
  unsigned nlfar;
  float lfar[VC_LFAR][2];
  /* #211 (last, as above): the primitives each renderer wrote in this
   * table's frame (cx_gen; psx_vc_ctx), ncx of them */
  uint32_t cx_gen;
  unsigned ncx;
  Cx cx[VC_CX];
  /* #215 (last, as above): the cuts placed at their own fraction in this
   * table's frame (VCD_T, frac_hand), apart from hk: no hand-over reads
   * them */
  Hk fr[VC_FR];
  /* #216 (last, as above): the glows' and moby shadows' own points in this
   * table's frame (VCD_OWN, VCD_SELF), apart from hk: no hand-over reads
   * them */
  Ow ow[VC_OW];
  /* #228 (last, as above): each entry's last projection worked out at once,
   * by the slot (Rp), with RP_ARRAY (D221's place); RP_ENTRY (#259) keeps
   * it in the entry instead */
  Rp rp[VC_SIZE + VC_OV];
  /* #229 (last, as above): the world's points kept as their piece's own */
  Sp sp[VC_SP];
  /* #386 (last, as above): with grid_corner=1, the keys the grids' moved
   * corners were named under in frame gk_gen, a bit each by their hash */
  uint32_t gk_gen, gk[GK_BITS / 32];
  /* #221 (last, as above): the frame whose records last made an overflow
   * entry (the walk looks there only in that frame; 0: none) */
  uint32_t ov_gen;
  /* #237 (last, as above): the frame's places past the log (Xlog, above),
   * nx of them; the projections that got no place (nlost: both full, or no
   * Xlog), after which "p back" in the order names no projection; the
   * cost model's line of xl's lc last written, + 1; xl's far places */
  unsigned nx, nlost, xlc_line, nxlfar;
  Xlog *xl;
  int xl_tried;
  /* #259 (last, as above): the generation (gte_native.h g_ngte_gen, the
   * presenter's g_pres_ngte_gen) when this table's frame began, RpE's
   * origin */
  uint32_t rp_g0;
  /* #245 (last, as above): the HUD OT's primitives in this table's frame
   * (hud_gen; psx_vcache_note_hud), [lo, hi) by lo ascending, nhud of
   * them, and their span */
  uint32_t hud_gen;
  unsigned nhud;
  uintptr_t hud_lo, hud_hi;
  uintptr_t hud[VC_HUD][2];
  /* #310 (last, as above): the saturated projections their renderers named,
   * and the drawn vertices kept at them (VCD_NAMED, above) */
  Ow nm[VC_NM];
  /* #336 (last, as above): H, OFX and OFY of a projection of this table's
   * whose divide overflowed (near_note; H 0: none yet), relaxed: the owner
   * and the core-2 helper both write them, every renderer's the same */
  int nr_h, nr_ofx, nr_ofy;
#if VH_HOST_THREAD
  struct ResolveCache *resolve_cache; /* #383: only the walk uses this */
  int resolve_tried;
#endif
} Table;

/* #237: the frame's order, the places past the log too: how many, and
 * place r's word (the entry and LOG_LC, LOG_CL). Only nx > 0 has places
 * past VC_LOG, and only with xl. */
static inline unsigned ord_n(const Table *tb) { return tb->nlog + tb->nx; }
static inline unsigned ord_w(const Table *tb, unsigned r) {
  return __builtin_expect(r < VC_LOG, 1) ? VC_LOG_LD(tb, r) : tb->xl->log[r - VC_LOG];
}

/* A frame's table: the projections of one kind of frame (VC_LOGIC, VC_PRES)
 * record into their own, so each frame looks up only its own (#158). Each
 * on a line of its own (#193): the logic draw's count moves on core 0 while
 * the presenter's does on core 1. */
typedef struct {
  Table *tab;     /* the table recording */
  uint32_t gen;   /* its frame */
  unsigned count; /* entries this frame */
} __attribute__((aligned(64))) Rec;

static Table s_tab0 __attribute__((aligned(64)));
static VCacheVert *s_pres_side; /* the presenter's answers while it runs on its own thread (#162) */
static Table *s_tab1;                  /* the logic draw's other table (D71) */
static Rec s_rec[2] = {{&s_tab0, 1, 0}, {NULL, 1, 0}}; /* the presenter's: psx_vcache_pres_begin */
static const Table *s_rtab;            /* the walk's table and frame, NULL: this one */
static uint32_t s_rgen;

/* a table on the heap, line-aligned like s_tab0 (never freed) */
static Table *table_new(void) {
  char *const p = calloc(1, sizeof(Table) + 63);
  return p ? (Table *)(((uintptr_t)p + 63) & ~(uintptr_t)63) : NULL;
}

static void table_clear(Table *t) {
  memset(t->s, 0, sizeof t->s);
  memset(t->der, 0, sizeof t->der);
  memset(t->hk, 0, sizeof t->hk);
  memset(t->fr, 0, sizeof t->fr); /* #215 */
  memset(t->ow, 0, sizeof t->ow); /* #216 */
  memset(t->sp, 0, sizeof t->sp); /* #229 */
  memset(t->nm, 0, sizeof t->nm); /* #310 */
  t->ov_gen = 0; /* #221 */
  t->cx_gen = 0;
  t->ncx = 0;
  t->hud_gen = 0; /* #245 */
  t->nhud = 0;
  t->stale = 0;
}

VCacheVert g_vcache_side[MAX_VERTEX_BUFFER_SIZE + 6];

static int s_pres; /* the presenter's frame, inline: its DrawOTag hasn't returned (psx_vcache_pres_begin) */
/* the presenter's frame on its own thread (#162): from psx_vcache_pres_detach
 * (the game thread, before it posts the job) to psx_vcache_pres_end (the
 * worker, at its buffer's close); read only for vertices outside the game's
 * walk's buffer */
static int s_pres_async;

VCacheStats g_vcache_stats[2];
/* Work since the start, never reset, for the Vita's work counters (issue
 * #160, D165; src/platform/vita/perfcount.c): projections recorded,
 * polygons looked up, their vertices, and those not found. g_vcache_work
 * is the game thread's (and its walk's: the logic draw, and the presenter
 * inline), g_vcache_pres_work the presenter's thread's (#162): one writer
 * each, plain adds. */
VCacheCounters g_vcache_ctr[2]; /* each thread's on lines of its own (#193) */
/* What that work cost (issue #159), the same way, counts that don't depend
 * on timing: float divisions, the table's slots a record's or a lookup's
 * probe examined, and the 32-byte lines of the table each touched (a model:
 * the lines its accesses fall in, from a line-aligned table). */
#define COST(work) ((work) == g_vcache_work ? g_vcache_cost : g_vcache_pres_cost)

/* Where a projection's counts go (#179): its thread's work and cost
 * counters, its kind of frame's stats, and (the logic draw's) its side of
 * g_vcache_rec, NULL for the presenter's.
 *
 * The logic draw's records count into the game thread's block (s_acc[0])
 * and the maths its walk works out for them into the walk's (s_acc[1]),
 * each added to g_vcache_ctr[0] and g_vcache_stats[VC_LOGIC] once a frame
 * by its own thread (done_hook; the walk's end, psx_vcache_frame_use), with
 * atomic adds. Until #179 every record added to the lines the walk's
 * lookups add to, from the other core on the Vita (D71, D196): those lines
 * moved between the cores for each projection. The walk's lookups still add
 * to their own words (polygons, vertices, misses...) directly: no word has a
 * plain add on one thread and any add on another. */
typedef struct {
  unsigned *work, *cost;
  VCacheStats *st;
  unsigned *rec;
  /* #296 (D270): the cost model's line of a table's lc last written, + 1 (0:
   * none since it was reset), the writing thread's own (it was the table's
   * until #296): with #272's helper a third thread writes lc. Reset where
   * the table's was, by its own thread: the game thread's as its frame
   * begins (done_hook), the walk's as it starts (psx_vcache_frame_use), the
   * presenter's in pres_next. Only the cost counters can move, and only
   * where two threads wrote one table's lc, which is timing already. */
  unsigned *lc_line;
} Sink;
typedef struct {
  unsigned work[VCW_N], cost[VCC_N], rec[VCR_N];
  VCacheStats st;
  unsigned lc_line; /* #296: Sink lc_line */
} __attribute__((aligned(64))) Acc;
/* [0] the game thread's (the logic draw's records), [1] its walk's, [2] the
 * core-2 helper's (#272, vc_helper=1; published by its own thread as it
 * leaves a frame's table) */
static Acc s_acc[3];
unsigned g_vcache_rec[3][VCR_N];
static int s_vh_mode; /* #272: psx_vcache_set_helper (0, 1 or 2; below, with the store) */
#define SINK_ACC(side)                                                                             \
  {s_acc[side].work, s_acc[side].cost, &s_acc[side].st, s_acc[side].rec, &s_acc[side].lc_line}
static unsigned s_pres_lc_line; /* #296: the presenter's Sink lc_line (one frame at a time) */

static void acc_add(unsigned *to, unsigned *from, size_t n) {
  size_t i;
  for (i = 0; i < n; i++)
    if (from[i]) {
      __atomic_fetch_add(&to[i], from[i], __ATOMIC_RELAXED);
      from[i] = 0;
    }
}

/* side's block into the counters (by its own thread) */
static void acc_publish(int side) {
  Acc *const a = &s_acc[side];
  unsigned *const r = g_vcache_rec[side];
  a->rec[VCR_DIV] = a->cost[VCC_REC_DIV];
  a->rec[VCR_PROBES] = a->cost[VCC_REC_PROBES];
  a->rec[VCR_LINES] = a->cost[VCC_REC_LINES];
  acc_add(r, a->rec, VCR_N);
  acc_add(g_vcache_ctr[0].work, a->work, VCW_N);
  acc_add(g_vcache_ctr[0].cost, a->cost, VCC_N);
  acc_add((unsigned *)&g_vcache_stats[VC_LOGIC], (unsigned *)&a->st,
          sizeof a->st / sizeof(unsigned));
}

/* The distinct lines one record or lookup touches (it reads upwards). */
typedef struct {
  uint32_t last;
  unsigned n;
} Touch;
static inline void touch(Touch *t, size_t at, size_t len) {
  uint32_t l = (uint32_t)(at / 32), h = (uint32_t)((at + len - 1) / 32);
  for (; l <= h; l++)
    if (l != t->last) {
      t->last = l;
      t->n++;
    }
}
#define TOUCH0 {0xFFFFFFFFu, 0}

/* #419: poly_found counts vertices before the lookup and hits afterwards.
 * Publish the walk-only counters together, once per list. One writer per
 * kind, no lock or retry on the renderer. The projection thread owns
 * clamped, so leave that one with the other projection counters. */
#define STAT_WORD(field) (offsetof(VCacheStats, field) / sizeof(unsigned))
enum { WALK_FIRST = STAT_WORD(polys), WALK_LAST = STAT_WORD(spread), WALK_SKIP = STAT_WORD(clamped) };
typedef struct {
  unsigned serial, value[2][WALK_LAST - WALK_FIRST + 1];
} __attribute__((aligned(64))) WalkTotals;
static WalkTotals s_totals[2];
static VCacheStats s_report_base[2];

void psx_vcache_walk_complete(int own) {
  const int k = own || s_pres;
  WalkTotals *const t = &s_totals[k];
  const unsigned next = __atomic_load_n(&t->serial, __ATOMIC_RELAXED) + 1;
  const unsigned *const c = (const unsigned *)&g_vcache_stats[k];
  unsigned i;
  /* A reader still using this slot must see the intervening publication
   * if it observes any of the new values (paired with the acquire fence). */
  __atomic_thread_fence(__ATOMIC_RELEASE);
  for (i = WALK_FIRST; i <= WALK_LAST; i++)
    if (i != WALK_SKIP)
      __atomic_store_n(&t->value[next & 1][i - WALK_FIRST], c[i], __ATOMIC_RELAXED);
  __atomic_store_n(&t->serial, next, __ATOMIC_RELEASE);
}

static void walk_totals(unsigned k, unsigned *out) {
  const WalkTotals *const t = &s_totals[k];
  unsigned version, i;
  do {
    version = __atomic_load_n(&t->serial, __ATOMIC_ACQUIRE);
    for (i = WALK_FIRST; i <= WALK_LAST; i++)
      if (i != WALK_SKIP)
        out[i] = __atomic_load_n(&t->value[version & 1][i - WALK_FIRST], __ATOMIC_RELAXED);
    __atomic_thread_fence(__ATOMIC_ACQUIRE);
  } while (version != __atomic_load_n(&t->serial, __ATOMIC_RELAXED));
}

void psx_vcache_stats_reset(void) {
  memset(g_vcache_stats, 0, sizeof g_vcache_stats);
  memset(s_totals, 0, sizeof s_totals);
  memset(s_report_base, 0, sizeof s_report_base);
}

static void qt_line(void);

/* #218: the generations' check (below, by the renderer contexts), in host
 * builds only: compiled out of the Vita's */
#ifndef __vita__
#define VC_GEN_CHECK 1
static int s_gc = -1; /* 1: on, 0: off, -1: VC_CHECK_GEN not read yet */
static void gc_check(int kind, const NgteProj *p, unsigned vxy, unsigned vz, const void *from);
static void gc_line(void);
#else
#define VC_GEN_CHECK 0
#endif

/* psx_vcache_set_repeat (#228): RP_OFF, RP_ARRAY (D221: the table's rp
 * array) or RP_ENTRY (#259, the default: in the entry, rp_skip). Set before
 * the cache records, not while it does. */
enum { RP_OFF, RP_ARRAY, RP_ENTRY };
static int s_repeat = RP_ENTRY;
/* a new entry (find, ov_find): no projection worked out under it yet (with
 * RP_ENTRY: the entry has no candidate, so its rp is free to write) */
static inline void rp_clear(Table *tb, int i) {
  if (s_repeat == RP_ENTRY)
    tb->s[i].e.rp.gc = 0;
  else if (s_repeat == RP_ARRAY)
    tb->rp[i].g = 0;
}

/* #221: the overflow (VC_OV entries after the table's slots, ov_find): on
 * by default. At ~60% of the slots late in a busy frame (Stone Hill at 2x
 * draw distance, ~5,000 keys), a run of VC_PROBE (32) taken slots is common
 * enough that a record's probe runs out: the main sky's records, which come
 * last, made no entry for a vertex now and then, and every polygon of its
 * fan was missed. Such a record now makes its entry in the overflow, apart
 * from the slots, so every slot holds what it held before (a later key's
 * probe ends where it did). An overflow entry takes no place in the frame's
 * order (#183), is worked out at once (not kept, #179) and is no
 * hand-over's source (those look in the slots). The walk looks there for a
 * vertex with no entry in the slots, and only in a frame that has one there.
 * Until #379 it did so for SkyDraw's polygons alone: another's vertex whose
 * key was there was taken for one the grid had moved (derive), and found in
 * an order its own projection is not in, so at a neighbour's place: a wall's
 * corner 142 pixels off (Stone Hill at 2x). */
static int s_ov = 1;
void psx_vcache_set_overflow(int on) { s_ov = on != 0; }
/* #228: the exact repeats whose maths was skipped, per kind of frame (each
 * added by the one thread recording that kind; the report reads) */
static unsigned s_rp_hits[2], s_rp_tried[2];
static unsigned s_rp_lz_hits; /* ... of the kept ones, as they're worked out (either thread) */

/* the cost line, since the last one */
static void cost_line(void) {
  static unsigned last[2][VCC_N], wlast[2][4];
  unsigned d[2][VCC_N], w[2][4], t, i;
  for (t = 0; t < 2; t++) {
    for (i = 0; i < VCC_N; i++) {
      const unsigned v = (t ? g_vcache_pres_cost : g_vcache_cost)[i];
      d[t][i] = v - last[t][i];
      last[t][i] = v;
    }
    for (i = 0; i < 4; i++) {
      const unsigned v = (t ? g_vcache_pres_work : g_vcache_work)[i];
      w[t][i] = v - wlast[t][i];
      wlast[t][i] = v;
    }
  }
  for (t = 0; t < 2; t++) {
    const unsigned p = w[t][0], v = w[t][2];
#define PER(x, n) (x), (unsigned)((n) ? (x) / (n) : 0), (unsigned)((n) ? 100ull * (x) / (n) % 100 : 0)
    PsyX_Log("vcache cost%s: %u projected: %u divisions (%u.%02u each), %u probes (%u.%02u), "
             "%u table lines (%u.%02u); %u vertices looked up: %u divisions (%u.%02u each), "
             "%u probes (%u.%02u), %u table lines (%u.%02u)",
             t ? " (the presenter's thread)" : " (the game thread)", p,
             PER(d[t][VCC_REC_DIV], p), PER(d[t][VCC_REC_PROBES], p),
             PER(d[t][VCC_REC_LINES], p), v, PER(d[t][VCC_LOOK_DIV], v),
             PER(d[t][VCC_LOOK_PROBES], v), PER(d[t][VCC_LOOK_LINES], v));
#undef PER
  }
  { /* #179: the logic draw's records, the game thread's work and its walk's */
    static unsigned rl[3][VCR_N];
    unsigned r[3][VCR_N];
    for (t = 0; t < 3; t++) /* (#272: [2] the helper's) */
      for (i = 0; i < VCR_N; i++) {
        const unsigned v = __atomic_load_n(&g_vcache_rec[t][i], __ATOMIC_RELAXED);
        r[t][i] = v - rl[t][i];
        rl[t][i] = v;
      }
    PsyX_Log("vcache records: the game thread kept %u projections for later and worked out %u at "
             "once, %u in all (%u divisions, %u probes, %u table lines, %u lines of the store); its "
             "walk worked out %u (%u divisions, %u table lines); %u never needed",
             r[0][VCR_KEPT], r[0][VCR_ONCE], r[0][VCR_WORKED], r[0][VCR_DIV], r[0][VCR_PROBES],
             r[0][VCR_LINES], r[0][VCR_STORE], r[1][VCR_WORKED], r[1][VCR_DIV], r[1][VCR_LINES],
             r[0][VCR_KEPT] + r[0][VCR_ONCE] - r[0][VCR_WORKED] - r[1][VCR_WORKED] -
                 r[2][VCR_WORKED]);
    if (s_vh_mode) /* #272: the helper's line, only with it */
      PsyX_Log("vcache helper: vc_helper=%d; the helper worked out %u projections (%u entries, "
               "%u divisions); the game thread worked out %u at once with the helper behind; "
               "owners took %u entries before the helper (the game thread %u, the walk %u), "
               "%u while it worked on them (its copies dropped) and adopted %u of its copies",
               s_vh_mode, r[2][VCR_WORKED], r[2][VCR_ENTS], r[2][VCR_DIV], r[0][VCR_BEHIND],
               r[0][VCR_STEAL] + r[1][VCR_STEAL], r[0][VCR_STEAL], r[1][VCR_STEAL],
               r[0][VCR_DROP] + r[1][VCR_DROP], r[0][VCR_ADOPT] + r[1][VCR_ADOPT]);
  }
  { /* #228: the exact repeats skipped, since the last line */
    static unsigned hl[2], tl[2];
    unsigned h[2], n[2];
    for (t = 0; t < 2; t++) {
      const unsigned hv = __atomic_load_n(&s_rp_hits[t], __ATOMIC_RELAXED),
                     tv = __atomic_load_n(&s_rp_tried[t], __ATOMIC_RELAXED);
      h[t] = hv - hl[t], n[t] = tv - tl[t];
      hl[t] = hv, tl[t] = tv;
    }
    static unsigned zl;
    const unsigned zv = __atomic_load_n(&s_rp_lz_hits, __ATOMIC_RELAXED);
    PsyX_Log("vcache repeats: the logic draw's %u of %u projections worked out at once by name "
             "were exact repeats of their entry's last, their maths skipped; the presenter's %u "
             "of %u; %u kept ones as they were worked out (rp=%d, #228; 2: in the entry, #259)",
             h[0], n[0], h[1], n[1], zv - zl, s_repeat);
    zl = zv;
  }
  qt_line(); /* #204 */
#if VC_GEN_CHECK
  gc_line(); /* #218 */
#endif
}

static void cx_text(const VCacheStats *s, char *buf, size_t size); /* #211, below */

/* the two kinds' counters added (peak: the larger), and the report's lines */
static void sum_report(const VCacheStats k[2], VCacheStats *out) {
  const unsigned *a = (const unsigned *)&k[0], *b = (const unsigned *)&k[1];
  unsigned *o = (unsigned *)out;
  /* All 16 renderer names and ten-digit counts, plus the exempt breakdown.
   * The entire derived line still fits both platforms' 1024-byte log buffers. */
  char cx[640];
  size_t i;
  for (i = 0; i < sizeof *out / sizeof(unsigned); i++)
    o[i] = a[i] + b[i];
  out->peak = k[0].peak > k[1].peak ? k[0].peak : k[1].peak;
  cost_line();
  cx_text(out, cx, sizeof cx);
  /* #183: the quads' vertices with no entry found again from their polygon;
   * #211: those left, missed or exempt by their renderer context */
  PsyX_Log("vcache derived: %u vertices with no entry drawn with their polygon's depth (%u at the "
           "projection recorded before the renderer moved them, %u at their key); %u left with no "
           "entry (%s); %u at that projection with its own depth, the plane giving none (#202)",
           out->derived, out->der_snap, out->derived - out->der_snap, out->miss_none, cx,
           out->der_own);
  /* #181: ambiguous keys' vertices found again from the frame's order */
  PsyX_Log("vcache resolved: %u vertices with an ambiguous key drawn with a depth from its "
           "projections near their polygon's others (%u where the order left one point, %u with "
           "their quad's vertex with no entry derived); %u left ambiguous: %u with a vertex with "
           "no entry, %u with an invalid vertex, %u with a place-only hand-over, %u an invalid "
           "projection near, %u a clamped point among several, %u depths 4x apart, %u log full, "
           "%u on a polygon of one point (#318)",
           out->resolved, out->res_order, out->res_der, out->miss_ambiguous,
           out->res_why[RW_NONE], out->res_why[RW_INVALID], out->res_why[RW_FLAT],
           out->res_why[RW_INV_NEAR], out->res_why[RW_CLAMP_SEV], out->res_why[RW_SPREAD],
           out->res_why[RW_FULL], s_opv[OP_ONE_SPYRO] + s_opv[OP_ONE_OTHER]);
  /* #189: the renderers' hand-overs */
  PsyX_Log("vcache hooked: %u vertices with no entry found from their renderer's hand-over "
           "(shadows %u, sky clip %u, glows %u, world splits %u, Spyro's clip %u, particles %u, moby "
           "sprites %u); %u "
           "hand-overs, "
           "%u kept, %u with a source not usable, %u placed differently, %u not kept (full); %u "
           "merged with another cut at their edge's pixel, %u an ambiguous key's alias or offset "
           "(%u vertices found so, from the frame's order) (#202)",
           out->hooked[VCD_SHADOWS] + out->hooked[VCD_SKY_CLIP] + out->hooked[VCD_GLOWS] +
               out->hooked[VCD_ENV_SPLIT] + out->hooked[VCD_PETE_CLIP] + out->hooked[VCD_PARTICLES] +
               out->hooked[VCD_MOBY_SPRITE],
           out->hooked[VCD_SHADOWS], out->hooked[VCD_SKY_CLIP], out->hooked[VCD_GLOWS],
           out->hooked[VCD_ENV_SPLIT], out->hooked[VCD_PETE_CLIP], out->hooked[VCD_PARTICLES],
           out->hooked[VCD_MOBY_SPRITE],
           out->hk_calls, out->hk_kept,
           out->hk_nosrc, out->hk_conflict, out->hk_full, out->hk_merged,
           out->hk_ambsrc, out->res_alias);
  /* #215 */
  PsyX_Log("vcache cut fraction: %u vertices with no entry found at their cut's own fraction; "
           "%u cuts placed so, %u with an end not usable or more than 8 pixels off (#215); "
           "fallbacks: %u places kept, %u from a cut of a cut, %u vertices found so (#230)",
           out->hk_frac, out->fr_kept, out->fr_nosrc, out->fa_kept, out->fa_seed, out->fa_found);
  /* #216 */
  PsyX_Log("vcache own points: %u vertices found from their renderer's own point (%u "
           "of them at an ambiguous key, and %u found ones of their polygons drawn at theirs); "
           "%u own points kept, %u with no source, %u not kept (full) (#216)",
           out->own_found, out->own_amb, out->own_over, out->own_kept, out->own_nosrc,
           out->own_full);
  /* #217 */
  PsyX_Log("vcache world: %u derived vertices at their key with a depth the order's projections "
           "named, the plane giving none; %u world splits placed from their ends' own points, "
           "%u not placed with an end behind the eye (#217)",
           out->der_named, out->hk_own, out->hk_noproj);
  /* #266 */
  PsyX_Log("vcache world no projection: %u vertices with no entry exempt because their world "
           "polygon has a corner with no projection (drawn affine at its keys) (#266)",
           out->np_poly);
  /* #229 */
  PsyX_Log("vcache world own: %u vertices found from their piece's own split point or moved "
           "corner; %u kept, %u not kept (full); %u split points paired across 4x depths, %u "
           "corners the grid moved; %u world polygons found from their own points drawn affine, "
           "their depths 4x apart; %u ambiguous corners resolved with them, %u moved corners "
           "found where they weren't (the polygon affine) (#229)",
           out->sp_found, out->sp_kept, out->sp_full, out->sp_wide, out->sp_moved, out->sp_spread,
           out->sp_res, out->sp_part);
  /* #221 */
  PsyX_Log("vcache overflow: %u projections recorded in the overflow, their probe past %u slots "
           "(none recorded before); %u vertices found there; %u not recorded "
           "(table and overflow full) (ov=%d, #221, #379)",
           out->ov_kept, VC_PROBE, out->ov_found, out->full, s_ov);
  /* #242 */
  PsyX_Log("vcache Spyro and shadows own: %u vertices found from their polygon's own clip point "
           "of Spyro's; %u kept, %u not kept (full); %u shadow corners' own points from their "
           "corner's projection, the source's dead (#242); %u shadow centres found from their "
           "own point under their own anchor, their own under the centre's dead (#226)",
           out->pk_found, out->pk_kept, out->pk_full, out->own_corner, out->own_centre);
  /* #237 */
  PsyX_Log("vcache order past the log: %u projections of frames whose order log was full "
           "(%u) placed past it, for the own points' names only; %u with no place (#237)",
           out->ord_x, VC_LOG, out->ord_lost);
  /* #245 */
  PsyX_Log("vcache HUD: %u polygons of the HUD OT (%u vertices) not looked up, drawn at their "
           "integer places (#245)",
           out->hud_polys, out->hud_verts);
  /* #296 */
  PsyX_Log("vcache far: far_full %u: candidates and clamped places out of an int16's range not "
           "kept, a frame's far (%u) or lfar (%u) array full (#296)",
           out->far_full, VC_FAR, VC_LFAR);
}

/* #302: the vertices with a clamped point among several near ones that
 * resolve placed (res_several), by way, per kind of frame (each written by
 * its frame's own thread only); not in VCacheStats, so a line of their own:
 * the run's at exit, the window's in a report */
static unsigned s_sev[2][2];
#ifndef VC_CLBOX
#define VC_CLBOX 4.0f /* res_several's box, pixels (#302) */
#endif

static void sev_count(int pres, const int *amb, const int *sev, int n) {
  int i;
  for (i = 0; i < n; i++)
    if (amb[i] && sev[i])
      __atomic_fetch_add(&s_sev[pres][sev[i] - 1], 1u, __ATOMIC_RELAXED);
}

static void sev_line(int window) {
  static unsigned last[2];
  unsigned v[2], k;
  for (k = 0; k < 2; k++) {
    const unsigned t = __atomic_load_n(&s_sev[0][k], __ATOMIC_RELAXED) +
                       __atomic_load_n(&s_sev[1][k], __ATOMIC_RELAXED);
    v[k] = window ? t - last[k] : t;
    if (window)
      last[k] = t;
  }
  PsyX_Log("vcache clamped among several: %u vertices with a clamped point among several near "
           "ones drawn at their key's places' box's centre (all within %g pixels), %u at the one "
           "point whose depth fits their polygon's (#302)",
           v[0], (double)VC_CLBOX, v[1]);
}

/* #310: the named projections' line, the run's or (window) the window's */
static void nm_line(int window) {
  static unsigned last[NM_N];
  unsigned v[NM_N], f;
  for (f = 0; f < NM_N; f++) {
    const unsigned t = __atomic_load_n(&s_nm[0][f], __ATOMIC_RELAXED) +
                       __atomic_load_n(&s_nm[1][f], __ATOMIC_RELAXED);
    v[f] = window ? t - last[f] : t;
    if (window)
      last[f] = t;
  }
  PsyX_Log("vcache named: %u vertices found at the saturated projection their renderer named "
           "(%u polygons of %u looked at); %u projections named, %u not their key's last; %u "
           "drawn vertices kept, %u with no name usable, %u not kept (full), %u a second within "
           "%g pixels of the first; left a clamped point among several: MobyDraw %u, SpecDraw %u, "
           "SpyroDraw %u, LitDraw %u, other %u (#310); by u/v or colour: %u vertices found (%u "
           "polygons of %u looked at again) (#325)",
           v[NM_FOUND], v[NM_POLYS], v[NM_TRIED], v[NM_NAMED], v[NM_NOSRC], v[NM_KEPT],
           v[NM_NONAME], v[NM_FULL], v[NM_MERGED], (double)NM_NEAR, v[NM_SEV_MOBY],
           v[NM_SEV_SPEC], v[NM_SEV_SPYRO], v[NM_SEV_LIT], v[NM_SEV_OTHER], v[NM_UV_FOUND],
           v[NM_UV_POLYS], v[NM_UV_TRIED]);
}

/* #318: s_opv, the run's or (window) the window's, before sum_report's
 * lines read it */
static void op_take(int window) {
  static unsigned last[OP_N];
  unsigned f;
  for (f = 0; f < OP_N; f++) {
    const unsigned t = __atomic_load_n(&s_op[0][f], __ATOMIC_RELAXED) +
                       __atomic_load_n(&s_op[1][f], __ATOMIC_RELAXED);
    s_opv[f] = window ? t - last[f] : t;
    if (window)
      last[f] = t;
  }
}

static void hand_lines(int window); /* #375 */
static void grid_lines(int window); /* #386 */
static void sky_lines(int window); /* #381 */
static void op_line(void) {
  PsyX_Log("vcache one point: %u vertices left ambiguous on a polygon with every vertex at one "
           "screen point, no area here or on the PS1 (SpyroDraw %u, other %u); left an invalid "
           "projection near: SpyroDraw %u, SpyroShadow %u, DragonRing %u, MobyDraw %u, other %u "
           "(#318)",
           s_opv[OP_ONE_SPYRO] + s_opv[OP_ONE_OTHER], s_opv[OP_ONE_SPYRO], s_opv[OP_ONE_OTHER],
           s_opv[OP_INV_SPYRO], s_opv[OP_INV_SHADOW], s_opv[OP_INV_RING], s_opv[OP_INV_MOBY],
           s_opv[OP_INV_OTHER]);
  PsyX_Log("vcache spread kept: %u polygons found whole with depths 4x apart drawn "
           "perspective-correct: MobyDraw %u (every vertex one candidate), world %u (%u corners "
           "on another point's key, at their own projection) (#312, #397)",
           s_opv[OP_SPR_MOBY] + s_opv[OP_SPR_MOVED], s_opv[OP_SPR_MOBY], s_opv[OP_SPR_MOVED],
           s_opv[OP_SPR_MOVED_V]);
  PsyX_Log("vcache near models: %u polygons with a vertex nearer than H / 2 drawn at the GTE's "
           "capped divide: MobyDraw %u, LitDraw %u, SpecDraw %u, SpyroDraw %u (%u vertices capped, "
           "%u polygons with others past the cap); %u left at their exact places (#336)",
           s_opv[OP_NR_MOBY] + s_opv[OP_NR_LIT] + s_opv[OP_NR_SPEC] + s_opv[OP_NR_SPYRO],
           s_opv[OP_NR_MOBY], s_opv[OP_NR_LIT], s_opv[OP_NR_SPEC], s_opv[OP_NR_SPYRO],
           s_opv[OP_NR_V], s_opv[OP_NR_MIXED], s_opv[OP_NR_OFF]);
}

/* (the host's, on the game thread with no other: the counts of the frame
 * and walk in progress too, #179) */
void psx_vcache_stats_sum(VCacheStats *out) {
  acc_publish(0);
  acc_publish(1);
  op_take(0); /* #318 */
  sum_report(g_vcache_stats, out);
  sev_line(0);
  nm_line(0); /* #310 */
  op_line();  /* #318 */
  hand_lines(0); /* #375 */
  grid_lines(0); /* #386 */
  sky_lines(0); /* #381 */
}

/* #181: the counters are never written by the report's thread (only the
 * peaks, below), so an add on the walk's thread can't undo a reset */
void psx_vcache_stats_take(VCacheStats win[2], VCacheStats *sum) {
  VCacheStats *const base = s_report_base;
  size_t k, i;
  for (k = 0; k < 2; k++) {
    const volatile unsigned *c = (const volatile unsigned *)&g_vcache_stats[k];
    unsigned *b = (unsigned *)&base[k], *w = (unsigned *)&win[k];
    walk_totals(k, w);
    for (i = 0; i < sizeof win[k] / sizeof(unsigned); i++) {
      const unsigned v = i >= WALK_FIRST && i <= WALK_LAST && i != WALK_SKIP ? w[i] : c[i];
      w[i] = v - b[i];
      b[i] = v;
    }
    /* the largest in the window: started again (a frame's own thread may
     * store its larger one meanwhile; then it counts in the next) */
    win[k].peak = g_vcache_stats[k].peak;
    g_vcache_stats[k].peak = 0;
    base[k].peak = 0;
  }
  op_take(1); /* #318 */
  sum_report(win, sum);
  sev_line(1);
  nm_line(1); /* #310 */
  op_line();  /* #318 */
  hand_lines(1); /* #375 */
  grid_lines(1); /* #386 */
  sky_lines(1); /* #381 */
}

static inline uint32_t hash(uint32_t key) { return (key * 0x9E3779B1u) >> (32 - VC_BITS); }

/* The entry for key in r's frame, or a free one for it (gen set, state 0),
 * or -1 when the probe is exhausted. cnt (a constant where it's inlined):
 * the cost model's probes and lines counted (0: the lean record, #259) */
static inline __attribute__((always_inline)) int find_in(Rec *r, int kind, uint32_t key, int add,
                                                         unsigned *probes, Touch *t, int cnt) {
  Entry *const s = r->tab->s;
  const uint32_t gen = r->gen;
  uint32_t i = hash(key), n;
  for (n = 0; n < VC_PROBE; n++, i = (i + 1) & (VC_SIZE - 1)) {
    if (cnt) {
      ++*probes;
      touch(t, i * sizeof(Entry), 8); /* key, tag */
    }
    if (T_GEN(VC_TAG_LD(&s[i])) != gen) {
      if (!add || r->count >= VC_MAX)
        return -1;
      s[i].key = key;
      VC_TAG_ST(&s[i], gen << T_GEN_SHIFT | (kind == VC_PRES ? T_SRC : 0));
      rp_clear(r->tab, (int)i); /* #228: no projection worked out under it yet */
      r->count++;
      return (int)i;
    }
    if (s[i].key == key)
      return (int)i;
  }
  return -1;
}
/* (#259: find_in inlined in the logic draw's native record, find elsewhere) */
static int find(Rec *r, int kind, uint32_t key, int add, unsigned *probes, Touch *t) {
  return find_in(r, kind, key, add, probes, t, 1);
}

/* #221: key's entry in tb's frame gen in the overflow (s[VC_SIZE...]), or
 * (add, kind) a free one made for it, or -1. Only a record whose probe ran
 * out makes one, and only the walk's lookup of a vertex with no entry in
 * the slots (#379: any polygon's) reads one, in such a frame, so a scan of
 * the few each frame. Its last (#183) is VC_NOSEQ until log_index finds its
 * places in the frame's order (#378: it has them, as a slot's entry does). */
static int ov_find(Table *tb, uint32_t gen, uint32_t key, int add, int kind, unsigned *probes) {
  int i, fr = -1;
  for (i = VC_SIZE; i < (int)(VC_SIZE + VC_OV); i++) {
    ++*probes;
    if (T_GEN(VC_TAG_LD(&tb->s[i])) != gen) {
      if (fr < 0)
        fr = i;
    } else if (tb->s[i].key == key)
      return i;
  }
  if (!add || fr < 0)
    return -1;
  tb->s[fr].key = key;
  VC_TAG_ST(&tb->s[fr], gen << T_GEN_SHIFT | (kind == VC_PRES ? T_SRC : 0));
  rp_clear(tb, fr);
  tb->last[fr] = VC_NOSEQ;
  tb->ov_gen = gen;
  return fr;
}

/* psx_vcache_poly's lookup: the entry for key in the frame being walked
 * (pres: the presenter's own, in its frame), and its table */
static inline __attribute__((always_inline)) int look(int pres, uint32_t key, unsigned *probes,
                                                      Touch *t, const Table **tab) {
  uint32_t i = hash(key), n;
  if (pres || !s_rtab) {
    Rec *const r = &s_rec[pres ? VC_PRES : VC_LOGIC];
    *tab = r->tab;
    return find(r, pres ? VC_PRES : VC_LOGIC, key, 0, probes, t);
  }
  *tab = s_rtab;
  for (n = 0; n < VC_PROBE; n++, i = (i + 1) & (VC_SIZE - 1)) {
    const Entry *const e = &s_rtab->s[i];
    ++*probes;
    touch(t, i * sizeof(Entry), 8); /* key, tag */
    if (T_GEN(VC_TAG_LD(e)) != s_rgen)
      return -1;
    if (e->key == key)
      return (int)i;
  }
  return -1;
}

/* x as a float: the host's x87 (i686, no SSE) can keep an expression at
 * long double precision until it's stored, and the answers were float
 * since they went to record() as arguments; elsewhere a float is a float */
#if defined(__i386__) && !defined(__SSE_MATH__)
static inline float flt(float x) {
  volatile float v = x;
  return v;
}
#else
#define flt(x) (x)
#endif

static inline float ratio(float a, float b) { return a > b ? a / b : b / a; }

static inline int16_t fix8(float d) {
  float f = d * 256.0f;
  return (int16_t)(f > 32767.0f ? 32767 : f < -32767.0f ? -32767 : f);
}

/* ratio(a, b) <= 1.02f, the same answer without the division unless the
 * ratio is within 1e-4 of the bound: outside that, how the quotient would
 * be rounded (float, or the host's x87) can't change the comparison. The
 * depths are > 0. */
static inline int same_depth(float a, float b, unsigned *div) {
  const float hi = a > b ? a : b, lo = a > b ? b : a;
  if (hi <= lo * 1.0199f)
    return 1;
  if (hi >= lo * 1.0201f)
    return 0;
  ++*div;
  return ratio(a, b) <= 1.02f;
}

/* candidate c's position in table t, pixels from the pixel centre */
static inline void cand_pos(const Table *t, const Cand *c, float *x, float *y) {
  if (c->dy == FAR_MARK) {
    *x = t->far[(uint16_t)c->dx][0];
    *y = t->far[(uint16_t)c->dx][1];
  } else {
    *x = c->dx * (1.0f / 256);
    *y = c->dy * (1.0f / 256);
  }
}

/* One more projection under slot s's key in rec's table: 0 = kept (or
 * already there), -1 = no room, or the key can't be used (#178: a clamped
 * projection and another point under it). The same point at the same depth
 * is kept once. Its position: dx, dy (1/256 pixel), or dy FAR_MARK and the
 * exact px, py (pixels), which go to the far array when kept. k: where its
 * counts go (#296: the far array full, far_full). */
static int add_cand(Table *tb, Entry *s, int16_t dx, int16_t dy, float px, float py, float w,
                    int clamped, const Sink *k, Touch *t) {
  unsigned *const cost = k->cost;
  Cand *const c = s->c;
  const unsigned n = T_N(VC_TAG_LD(s));
  const int far = dy == FAR_MARK;
  int reuse = -1; /* a far candidate at this position: its index */
  unsigned j;
  if (clamped && (VC_TAG_LD(s) & T_MULTI))
    return -1; /* different points already share the key */
  for (j = 0; j < n; j++) {
    int differ;
    if (!far && c[j].dy != FAR_MARK) {
      int ddx = c[j].dx - dx, ddy = c[j].dy - dy;
      differ = ddx > 32 || ddx < -32 || ddy > 32 || ddy < -32;
    } else {
      float ax, ay;
      cand_pos(tb, &c[j], &ax, &ay);
      if (c[j].dy == FAR_MARK)
        touch(t, offsetof(Table, far) + (size_t)(uint16_t)c[j].dx * sizeof tb->far[0],
              sizeof tb->far[0]);
      differ = !(ax - px <= 0.125f && ax - px >= -0.125f && ay - py <= 0.125f && ay - py >= -0.125f);
      if (!differ && far && c[j].dy == FAR_MARK)
        reuse = (uint16_t)c[j].dx;
    }
    if (differ) { /* more than 1/8 pixel apart: not one point */
      if (clamped || (VC_TAG_LD(s) & T_CLAMP))
        return -1; /* a clamped point's key: the prims can't be told apart (#178) */
      VC_TAG_ST(s, VC_TAG_LD(s) | T_MULTI);
    } else if (same_depth(w, c[j].w, &cost[VCC_REC_DIV])) {
      if (clamped)
        VC_TAG_ST(s, VC_TAG_LD(s) | T_CLAMP);
      return 0;
    }
  }
  if (n == VC_CANDS)
    return -1;
  if (far && reuse < 0) {
    /* #296 (D270): a slot by a relaxed fetch_add, as #272's helper and the
     * walk may take them in one table at once; its contents are written by
     * the thread that took it before the entry is handed on. The count may
     * run past the cap, which reads as full until the table's reset. */
    const unsigned f = __atomic_fetch_add(&tb->nfar, 1u, __ATOMIC_RELAXED);
    if (f >= VC_FAR) {
      CK_ROOM(0, "a far place");
      k->st->far_full++;
      return -1;
    }
    reuse = (int)f;
    tb->far[reuse][0] = px;
    tb->far[reuse][1] = py;
    touch(t, offsetof(Table, far) + (size_t)reuse * sizeof tb->far[0], sizeof tb->far[0]);
  }
  c[n].dx = far ? (int16_t)reuse : dx;
  c[n].dy = dy;
  c[n].w = w;
  VC_TAG_ST(s, VC_TAG_LD(s) + (1u << 2)); /* n + 1 */
  if (clamped)
    VC_TAG_ST(s, VC_TAG_LD(s) | T_CLAMP);
  return 0;
}

static inline void set_state(Entry *s, unsigned state) {
  VC_TAG_ST(s, (VC_TAG_LD(s) & ~3u) | state);
}

/* A projection's own answer at its log place q (Table lc, #181). A clamped
 * one's too (#192), flagged LOG_CL: its exact position as a candidate's, or
 * dy FAR_MARK and dx its index in lfar (px, py), so resolve can tell it
 * from the key's other points by the frame's order (w 0 when lfar is
 * full). k: where its counts go.
 *
 * #296 (D270): the place's word is written by the entry's holder only, a
 * relaxed load and store (not |=), and an lfar slot is taken by a relaxed
 * fetch_add, as add_cand's far slots: the count may run past the cap, which
 * reads as full (far_full) until the table's reset. */
static void xlog_answer(Table *tb, int q, unsigned state, int clamped, int16_t fx, int16_t fy,
                        float px, float py, float w, float w_alt, unsigned *cost);
/* (#259: cnt, a constant: the cost model's lines counted; 0 in the lean
 * record, FR_LEAN, which takes it inlined; log_answer, below, elsewhere) */
/* (#272 attempt 2: its answer into l and its log word's flags into lw,
 * which it returns; the place's word is written by the caller:
 * log_answer_in, or the helper's stage, stg_answer) */
static inline __attribute__((always_inline)) unsigned ans_in(Table *tb, Cand *l, unsigned lw,
                                                         unsigned state, int clamped, int16_t fx,
                                                         int16_t fy, float px, float py, float w,
                                                         float w_alt, const Sink *k, int cnt) {
  unsigned *const cost = k->cost;
  int keep = state == E_VALID;
  if (keep && fy == FAR_MARK) {
    const unsigned f = __atomic_fetch_add(&tb->nlfar, 1u, __ATOMIC_RELAXED);
    if (f < VC_LFAR) {
      tb->lfar[f][0] = px;
      tb->lfar[f][1] = py;
      fx = (int16_t)f;
      if (cnt)
        cost[VCC_REC_LINES]++; /* a model: a line each */
    } else {
      CK_ROOM(0, "a far place");
      k->st->far_full++;
      keep = 0;
    }
  }
  if (keep) {
    if (clamped)
      lw |= LOG_CL;
    l->dx = fx;
    l->dy = fy;
    l->w = w_alt > 0 ? -w : w;
  } else {
    l->dx = l->dy = 0;
    l->w = 0;
  }
  return lw;
}
static inline __attribute__((always_inline)) void log_answer_in(Table *tb, int q, unsigned state,
                                                              int clamped, int16_t fx, int16_t fy,
                                                              float px, float py, float w,
                                                              float w_alt, const Sink *k, int cnt) {
  unsigned *const cost = k->cost;
  if (__builtin_expect(q >= (int)VC_LOG, 0)) { /* #237: a place past the log */
    xlog_answer(tb, q, state, clamped, fx, fy, px, py, w, w_alt, cost);
    return;
  }
  VC_LOG_ST(tb, q,
            ans_in(tb, &tb->lc[q], VC_LOG_LD(tb, q) | LOG_LC, state, clamped, fx, fy, px, py, w,
                   w_alt, k, cnt));
  if (cnt && (unsigned)q / 4 + 1 != *k->lc_line) { /* a model: written in order, 4 a line */
    *k->lc_line = (unsigned)q / 4 + 1;
    cost[VCC_REC_LINES]++;
  }
}
/* rtp_apply_in's: inlined and uncounted in the lean record, called as
 * before elsewhere (the compiler kept it out of line before #259's lean
 * record: noinline keeps it so) */
#define LOG_ANSWER(cnt, ...) ((cnt) ? log_answer(__VA_ARGS__) : log_answer_in(__VA_ARGS__, 0))
static __attribute__((noinline)) void log_answer(Table *tb, int q, unsigned state, int clamped,
                                                 int16_t fx, int16_t fy, float px, float py,
                                                 float w, float w_alt, const Sink *k) {
  log_answer_in(tb, q, state, clamped, fx, fy, px, py, w, w_alt, k, 1);
}

/* #237: log_answer at a place past the log, in xl: its own lc and far
 * places, so the log's (and lfar's, whatever order the lazy store works
 * them out in) are as they were */
static void xlog_answer(Table *tb, int q, unsigned state, int clamped, int16_t fx, int16_t fy,
                        float px, float py, float w, float w_alt, unsigned *cost) {
  Xlog *const x = tb->xl;
  const unsigned r = (unsigned)q - VC_LOG;
  Cand *const l = &x->lc[r];
  x->log[r] |= LOG_LC;
  CK_ROOM(state != E_VALID || fy != FAR_MARK || tb->nxlfar < VC_XLFAR, "a far place past the log");
  if (state == E_VALID && (fy != FAR_MARK || tb->nxlfar < VC_XLFAR)) {
    if (clamped)
      x->log[r] |= LOG_CL;
    if (fy == FAR_MARK) {
      x->lfar[tb->nxlfar][0] = px;
      x->lfar[tb->nxlfar][1] = py;
      fx = (int16_t)tb->nxlfar++;
      cost[VCC_REC_LINES]++;
    }
    l->dx = fx;
    l->dy = fy;
    l->w = w_alt > 0 ? -w : w;
  } else {
    l->dx = l->dy = 0;
    l->w = 0;
  }
  if (r / 4 + 1 != tb->xlc_line) {
    tb->xlc_line = r / 4 + 1;
    cost[VCC_REC_LINES]++;
  }
}

/* #237: entry i's projection a place past the log (Xlog), made the first
 * time the table's log fills; -1 none (both full, or no memory: counted in
 * nlost, as every projection past a full log was before) */
/* (#378: i LOG_NONE, a projection with no entry) */
static int xlog_put(Table *tb, int i, unsigned *cost) {
  unsigned r;
  if (!tb->xl && !tb->xl_tried) {
    tb->xl_tried = 1;
    tb->xl = malloc(sizeof *tb->xl);
  }
  if (!tb->xl || tb->nx >= VC_XLOG || VH_MUTANT(30)) { /* (30: the test's, no memory) */
    CK_ROOM(0, "a place in the order");
    tb->nlost++;
    if (!VH_MUTANT(31) && i != (int)LOG_NONE)
      tb->last[i] = VC_NOSEQ; /* #378: (log_index sets it if i has a place; else it held an earlier frame's) */
    return -1;
  }
  r = tb->nx++;
  tb->xl->log[r] = (LogW)i;
  cost[VCC_REC_LINES] += (r & 15) == 0; /* written in order: a line every 16 */
  return (int)(VC_LOG + r);
}

/* PsyX_GTE.cpp's VX/VY/VZ for idx 0-2 */
#define V_X(n) (gteRegs.CP2D.p[(n) << 1].sw.l)
#define V_Y(n) (gteRegs.CP2D.p[(n) << 1].sw.h)
#define V_Z(n) (gteRegs.CP2D.p[((n) << 1) + 1].sw.l)

/* One projection: the vertex, what the GTE gave (key = SXY2, sz = SZ3) and
 * the registers it read, proj = R11-R33, TRX-TRZ, OFX, OFY, H (PROJ_*). */
enum { PROJ_TR = 9, PROJ_OFX = 12, PROJ_OFY = 13, PROJ_H = 14, PROJ_N = 15 };

/* What a projection's maths reads (#205): the 44-bit sums the GTE shifts
 * into MAC1-3, the vertex (for the x16 precision test), whether there is a
 * translation, and OFX, OFY and H. A native projection's sums are the GTE
 * emulation's own (gte_native.h NgteRtp m1-m3), with its registers read
 * where they are (pt_ngte); until #205 its 15 registers were copied for the
 * value hook and its sums worked out again here. The register file's, the
 * sky's and a kept projection's are summed from their words (pt_words), in
 * the GTE's own expression: the same sums. */
typedef struct {
  int64_t mx, my, mz;
  int vx, vy, vz;
  int tr; /* the translation isn't 0 */
  int ofx, ofy, h;
} Pt;

/* #336: the registers of a projection whose divide overflowed, for near_model */
static __attribute__((noinline)) void near_note(Table *tb, const Pt *a) {
  __atomic_store_n(&tb->nr_ofx, a->ofx, __ATOMIC_RELAXED);
  __atomic_store_n(&tb->nr_ofy, a->ofy, __ATOMIC_RELAXED);
  __atomic_store_n(&tb->nr_h, a->h, __ATOMIC_RELAXED);
}

static inline void pt_words(Pt *a, const int *proj, int vx, int vy, int vz) {
  const int *rm = proj, *tr = proj + PROJ_TR;
  a->mx = ((int64_t)tr[0] << 12) + (int64_t)(rm[0] * vx) + (rm[1] * vy) + (rm[2] * vz);
  a->my = ((int64_t)tr[1] << 12) + (int64_t)(rm[3] * vx) + (rm[4] * vy) + (rm[5] * vz);
  a->mz = ((int64_t)tr[2] << 12) + (int64_t)(rm[6] * vx) + (rm[7] * vy) + (rm[8] * vz);
  a->vx = vx, a->vy = vy, a->vz = vz;
  a->tr = tr[0] || tr[1] || tr[2];
  a->ofx = proj[PROJ_OFX], a->ofy = proj[PROJ_OFY], a->h = proj[PROJ_H];
}

/* a native projection's sums from its registers, as pt_words from the
 * words: a record that passed none (NGTE_NO_SUMS, the sky's, #213) */
static inline void pt_np(Pt *a, const NgteProj *p, int vx, int vy, int vz) {
  a->mx = ((int64_t)p->trx << 12) + (int64_t)(p->r11 * vx) + (p->r12 * vy) + (p->r13 * vz);
  a->my = ((int64_t)p->try_ << 12) + (int64_t)(p->r21 * vx) + (p->r22 * vy) + (p->r23 * vz);
  a->mz = ((int64_t)p->trz << 12) + (int64_t)(p->r31 * vx) + (p->r32 * vy) + (p->r33 * vz);
  a->vx = vx, a->vy = vy, a->vz = vz;
  a->tr = p->trx || p->try_ || p->trz;
  a->ofx = p->ofx, a->ofy = p->ofy, a->h = p->h;
}

static inline void pt_ngte(Pt *a, const NgteProj *p, const NgteRtp *o, int vx, int vy, int vz) {
  a->mx = o->m1, a->my = o->m2, a->mz = o->m3;
  a->vx = vx, a->vy = vy, a->vz = vz;
  a->tr = p->trx || p->try_ || p->trz;
  a->ofx = p->ofx, a->ofy = p->ofy, a->h = p->h;
}

/* #272 attempt 2: the helper's copy of the entry it is working on, and
 * where its log answers go (rtp_apply_in's stg: NULL elsewhere; the stage,
 * LzHelp, below) */
typedef struct VhStg {
  Entry *e;
  struct LzHelp *h;
  unsigned r; /* the record's index */
} VhStg;
static void stg_answer(Table *tb, const VhStg *g, unsigned state, int clamped, int16_t fx,
                       int16_t fy, float px, float py, float w, float w_alt);

/* The projection's work once its entry (slot i of table tb) and its place
 * in the frame's order (q, -1: none) are known: the exact point, and the
 * entry's candidates and state (rtp_point, or lz_flush, #193, #179). k: where
 * its counts go. tp: the lines it touches, which the caller adds to the
 * cost. Returns whether the projection was clamped (its answer's, for the
 * repeat's record, #228). cnt (a constant): the cost model's counts (0:
 * the lean record, #259; every answer the same). stg (#272 attempt 2): NULL,
 * or the helper's copy of the entry, which it works on in place of slot i,
 * and its stage, which takes the log answers (a constant NULL elsewhere:
 * their code as before). */
static inline __attribute__((always_inline)) int rtp_apply_in(Table *tb, const Sink *k,
                                                              const Pt *a, uint32_t key, int sz,
                                                              int sf, int i, int q, Touch *tp,
                                                              int cnt, const VhStg *stg) {
  unsigned *const cost = k->cost, *const work = k->work;
  VCacheStats *const st = k->st;
  const int sx = (short)(key & 0xFFFF), sy = (short)(key >> 16), h = a->h;
  const int vx = a->vx, vy = a->vy, vz = a->vz;
  const int64_t mx = a->mx, my = a->my, mz = a->mz; /* the 44-bit sums (Pt) */
  float x, y, z, r, iz, isz, ox, oy, ex, ey, gx, gy, qd, px = 0, py = 0, w = 0, w_alt = 0;
  Entry *const s = stg ? stg->e : &tb->s[i];
  const unsigned prev = T_STATE(VC_TAG_LD(s));
  unsigned state = E_INVALID;
  int16_t fx = 0, fy = 0;
  int ix, iy, clamped = 0, amb;

  /* A key already ambiguous stays so, but since #181 its projections are
   * still worked out, for the lookup's log of answers (its counters are
   * left as they were: only the answer is kept). */
  amb = prev == E_AMBIGUOUS;
#define RTP_ANSWER()                                                                               \
  do {                                                                                             \
    if (stg)                                                                                       \
      stg_answer(tb, stg, state, clamped, fx, fy, px, py, w, w_alt);                               \
    else                                                                                           \
      LOG_ANSWER(cnt, tb, q, state, clamped, fx, fy, px, py, w, w_alt, k);                         \
  } while (0)
  if (cnt && k->rec)
    k->rec[VCR_WORKED]++;
  /* Spyro's renderers always set sf. A depth of 0 or less (the GTE's SZ3
   * or the exact one) has no projection. */
  if (!sf || sz <= 0) {
    st->inv_depth += !amb;
    goto done;
  }
  /* (the 12 low bits as an int: the same value, and no 64-bit
   * conversion, a library call on the A9) */
  x = (float)(int32_t)(mx >> 12) + (float)(int32_t)(mx & 0xFFF) * (1.0f / 4096);
  y = (float)(int32_t)(my >> 12) + (float)(int32_t)(my & 0xFFF) * (1.0f / 4096);
  z = (float)(int32_t)(mz >> 12) + (float)(int32_t)(mz & 0xFFF) * (1.0f / 4096);
  ox = (float)a->ofx * (1.0f / 65536);
  oy = (float)a->ofy * (1.0f / 65536);
  if (z <= 0) {
    st->inv_depth += !amb;
    goto done;
  }
  r = (float)h / (z * sz); /* one division for h / sz and h / z */
  if (cnt)
    cost[VCC_REC_DIV]++;
  isz = r * z;
  iz = r * sz;
  /* The GTE's own answer from the same inputs (truncated x, y and SZ3) and
   * its clamps (#178): IR1/IR2 saturated to 16 bits, the quotient to
   * 0x1FFFF (divide overflow, H >= 2 SZ3), SX/SY to 11 bits. Off by more
   * than its rounding: the key isn't this projection's. */
  ix = (mx >> 12) > 0x7FFF ? 0x7FFF : (mx >> 12) < -0x8000 ? -0x8000 : (int)(mx >> 12);
  iy = (my >> 12) > 0x7FFF ? 0x7FFF : (my >> 12) < -0x8000 ? -0x8000 : (int)(my >> 12);
  qd = h >= 2 * sz ? (float)0x1FFFF * (1.0f / 65536) : isz;
  gx = ox + (float)ix * qd;
  gy = oy + (float)iy * qd;
  clamped = ix != (mx >> 12) || iy != (my >> 12) || h >= 2 * sz || (mz >> 12) > 0xFFFF ||
            gx < -1024 || gx >= 1024 || gy < -1024 || gy >= 1024;
  ex = (gx < -1024 ? -1024 : gx > 1023 ? 1023 : gx) - sx;
  ey = (gy < -1024 ? -1024 : gy > 1023 ? 1023 : gy) - sy;
  if (ex < -1.5f || ex > 2.5f || ey < -1.5f || ey > 2.5f) {
    st->inv_key += !amb;
    goto done;
  }
  if (__builtin_expect(h >= 2 * sz, 0))
    near_note(tb, a); /* #336 */
  /* Maybe r_environment's x16 precision path: no translation, every
   * coordinate times 16 within +-4096. The grids' (env_hand.c GridVertex)
   * put x << 4 and y << 20 in one word, so a negative x borrows 1 from y:
   * there VY is 16 y - 1 (#181: until then those points had no second
   * depth, and their big close quads, mixing scales, were drawn affine). */
  if (!a->tr && !((vx | vz) & 15) &&
      ((vy & 15) == 0 || (vx < 0 && (vy & 15) == 15)) && vx >= -4096 && vx < 4096 &&
      vy >= -4097 && vy < 4096 && vz >= -4096 && vz < 4096)
    w_alt = flt(z * (1.0f / 16));
  /* The exact point, relative to the pixel centre the PS1 draws the vertex
   * at: unbiased against vertices drawn at their integer position. In 1/256
   * pixel when it fits an int16, else in the far array (#178). */
  px = flt(ox + x * iz - sx - 0.5f);
  py = flt(oy + y * iz - sy - 0.5f);
  if (px * 256.0f > 32767.0f || px * 256.0f < -32767.0f || py * 256.0f > 32767.0f ||
      py * 256.0f < -32767.0f) {
    fy = FAR_MARK;
    clamped = 1; /* the key is that far from the point: the GTE's answer was clamped */
  } else {
    fx = fix8(px);
    fy = fix8(py);
  }
  w = flt(z);
  state = E_VALID;
done:
  if (amb) { /* #181: only its answer */
    if (q >= 0)
      RTP_ANSWER();
    return clamped;
  }
  if (state == E_INVALID)
    work[VCW_INVALID]++;
  else if (clamped) {
    work[VCW_CLAMPED]++;
    st->clamped++;
  }
  if (prev == 0) {
    set_state(s, state);
    if (state == E_INVALID) {
      st->invalid++;
      return clamped;
    }
  } else if (prev != state || state != E_VALID) {
    /* a clamped projection and another one under the same key: the prims
     * that use it can't be told apart */
    if (!(prev == E_INVALID && state == E_INVALID)) {
      st->ambiguous++;
      set_state(s, E_AMBIGUOUS);
    }
    if (q >= 0) /* #181 */
      RTP_ANSWER();
    return clamped;
  }
  /* Another projection under this key: the same point again (shared by
   * several polygons), the same point at another scale, or a different
   * point on the same pixel. Each is a candidate; each polygon picks. */
  if (cnt)
    touch(tp, (size_t)i * sizeof(Entry) + offsetof(Entry, c),
          sizeof(Cand) * (T_N(VC_TAG_LD(s)) < VC_CANDS ? T_N(VC_TAG_LD(s)) + 1u : VC_CANDS));
  if (add_cand(tb, s, fx, fy, px, py, w, clamped, k, tp) ||
      (w_alt > 0 && add_cand(tb, s, fx, fy, px, py, w_alt, clamped, k, tp))) {
    st->ambiguous++;
    set_state(s, E_AMBIGUOUS);
  }
  /* #181: a key with different points (or none usable) keeps each
   * projection's own answer after its first; under any other, every
   * projection is the first's point at one of the candidates' depths */
  if (prev != 0 && q >= 0 && (T_STATE(VC_TAG_LD(s)) != E_VALID || (VC_TAG_LD(s) & T_MULTI)))
    RTP_ANSWER();
  return clamped;
#undef RTP_ANSWER
}
/* (#259: rtp_apply_in inlined in the logic draw's native record, rtp_apply
 * elsewhere: the same code) */
static int rtp_apply(Table *tb, const Sink *k, const Pt *a, uint32_t key, int sz, int sf, int i,
                     int q, Touch *tp) {
  return rtp_apply_in(tb, k, a, key, sz, sf, i, q, tp, 1, NULL);
}

/* Projections worked out when they're needed (#193, #179).
 *
 * On Toasty's heavy opening the presenter's thread had no time left at 30 Hz
 * with in-between frames (D179's AP10). Of its projections, a quarter to a
 * third are under keys none of its polygons looks up (backfaces, culled
 * sectors, points a renderer projects and never draws): on Vita3K, 25-34%
 * a 300-vblank window in Artisans (wobble60), 26-35% in Toasty's heavy
 * opening. Their maths and their entries' updates were the presenter's
 * thread's work for nothing.
 *
 * So the presenter's frame records each projection's entry and place in
 * the frame's order at once, as before (the table's count and VC_MAX, the
 * log that derive and resolve read), and keeps its inputs on the entry's
 * list (T_PEND). Whatever reads the entry first works out its list, in the
 * order the projections came: a polygon's lookup, a hand-over's source
 * (hk_src) and a derived point's projection (derive). Every key's
 * candidates and state come out of the same projections in the same order,
 * so every answer is the one the projections would have given at once. The
 * far array's slots go in another order: the places they hold are the same.
 * The counters of what the projections were (invalid, ambiguous, clamped)
 * count only those worked out.
 *
 * The logic draw's frames too (#179), with 60 Hz logic: there the game
 * thread is the bottleneck (D196) and the vertex cache's maths was most of
 * the hand renderers' cost with the fix on (D177, ~0.094 ms per KB of
 * primitives on hardware, D196). The game thread now only finds the entry,
 * logs the place and keeps the inputs; the walk (the parse thread on the
 * Vita, core 1, D71) works them out as it looks the polygons up, and a
 * quarter to a third never are. Each logic table has its own store, so the
 * walk works out frame N's in its table while the game thread records frame
 * N + 1 into the other (D71's turns): each table, its store and its far
 * array have one thread at a time, the handover and the join between them.
 * A projection is kept only while the last frame's walk is done: while
 * it runs, the walk is the thread short of time (Vita3K's owner60 at
 * vblank 6,900, everything kept: the parse thread 3.4 -> 7.5 ms a vblank
 * and the game thread waiting 5.7 ms for it), so the game thread works it
 * out itself. The split finds its own balance: the walk takes what it has
 * time for. Which ones are kept never changes an answer.
 * While the presenter draws in-between frames (30 Hz logic with 60 fps,
 * D164, D167) the logic draw's frames work theirs out at once, as before:
 * there the walk shares core 1 with the presenter's thread, which was the
 * one short of time (D186), and the game thread waits for the walk at the
 * presenter's records_begin anyway (D196). psx_vcache_set_lazy_logic.
 *
 * A projection is worked out at once, after its entry's list, when the
 * frame's order or its table's store is full. psx_vcache_set_lazy(0) turns
 * every deferral off. */
typedef struct {
  int16_t vx, vy, vz; /* the GTE's V0: 16 bits */
  uint16_t sz;        /* SZ3: 16 bits */
  uint16_t q;         /* its place in the frame's order */
  uint16_t next;      /* the entry's one before, + 1 (0: its first; #179: the list is kept
                         newest first and turned round as it's worked out) */
  uint16_t proj;      /* its registers (Lazy proj), LZ_SF: sf set */
  uint16_t ent;       /* #296 (D270): its entry (the table's slot), so the store names it in
                         record order (#272's helper walks rec[] in order) */
} LzRec; /* 16 bytes */
_Static_assert(sizeof(LzRec) == 16, "a kept projection stays 16 bytes (D270)");
#define LZ_SF 0x8000u
#define LZ_PROJ 1024 /* different registers a frame: models, sectors, the sky */
/* a kept projection's registers: their words (PROJ_*) and, last, their
 * generation (gte_native.h NgteProj gen, #205; 0: none), 64 bytes */
#define PROJ_GEN PROJ_N
#define PROJ_ROW (PROJ_N + 1)
typedef struct Lazy {
  LzRec rec[VC_LOG];
  unsigned n, nproj;
  int proj[LZ_PROJ][PROJ_ROW];
  uint16_t head[VC_SIZE + VC_OV]; /* each pending entry's list (its newest), + 1 */
  /* #296 (D270, docs/vcache-core2.md): each entry's records up to cov - 1
   * are worked out (0: none), so a flush stops there (lz_flush). #272's
   * helper (step 2) allocates it with its claim words; until then, and with
   * vc_helper=0, it is NULL: every record is above it, as before. */
  uint16_t *cov;
  /* #272: the helper's words for this table (LzHelp, below), NULL with
   * vc_helper=0 or 2 (lz_add, lz_collect: today's paths); cl its claim
   * words, the same allocation */
  struct LzHelp *h;
  uint16_t *cl;
} Lazy;

/* The core-2 helper (#272, D270; docs/vcache-core2.md, the design and its
 * proofs; tests/vcache/test_vcache_helper.c its model's race test,
 * test_vcache_helper_real.c this code's).
 *
 * In Artisans at 60 Hz the game thread works out most of its projections
 * at once, because the walk on core 1 has no time for more (D261, D264),
 * while core 2 (the render thread's) has some. With vc_helper=1 a thread
 * there works out the logic draw's kept projections while the game thread
 * records, in record order, an entry at a time, on a copy (#272 attempt 2:
 * docs/vcache-core2.md's plan B, so an owner never waits for it):
 *  - the claim word cl[e] (CL_*) says who has entry e: FRESH or Q|idx
 *    (kept records offered up to idx), OWN (the owner side: the game thread
 *    while the frame records, the walk after the handover), W (the helper
 *    is working on its copy), S (its copy, worked out up to scov[e], is
 *    staged for the owner);
 *  - the game thread offers its keeps with relaxed stores and CASes and
 *    publishes the store (pub) with a release store every VH_PUB keeps and
 *    at the frame's end (final);
 *  - the helper takes an entry with a relaxed CAS below the pub it
 *    acquired (-> W), copies it (a seqlock's read: the copy, an acquire
 *    fence, the claim word again, so a copy an owner wrote into is never
 *    used), works out its records from top down to cov[e] oldest first on
 *    the copy with rtp_apply_in (their log answers into the stage, sans and
 *    sflag), and stages it with a release CAS W -> S; it never writes the
 *    entry, its log places or cov;
 *  - an owner takes an entry in lz_collect, never waiting: FRESH/Q -> OWN
 *    (relaxed, the helper then passes it by), W -> OWN (the helper's copy
 *    is dropped: its CAS to S fails), S -> OWN (acquire; the staged copy,
 *    its log answers and its cov adopted, vh_adopt); lz_flush then works
 *    out what is above cov[e];
 *  - before a table records again (done_hook) a seq_cst stop/inside pair
 *    makes the helper leave it.
 * Every projection of an entry is worked out once, in record order, on the
 * entry or on the one copy that is adopted, with the same code: the same
 * answers. The game thread keeps while the helper is less than VH_BACKLOG
 * records behind, or by today's rule, or under an entry the helper is
 * working on; else it works the projection out at once, as today. */
#define CL_FRESH 0u
#define CL_OWN 1u
#define CL_W 2u
#define CL_S 3u
#define CL_Q 0x8000u
#define CL_IDX(c) ((unsigned)(c)&0x1FFFu) /* (VC_LOG: 13 bits) */
#define VH_BACKLOG 512 /* records the helper may be behind before the game thread works out at once */
#define VH_PUB 32      /* keeps a publish */
#define VH_WAKE 32     /* records behind before a publish wakes the helper */
_Static_assert(VC_CHECK == 2 || VC_LOG <= 0x2000u, "a claim word's index is 13 bits"); /* (a kept record's, not a log word's entry) */
_Static_assert(VC_SIZE + VC_OV <= LOG_NONE, "a log word's entry is 14 bits, one of them no entry's");
_Static_assert((VH_PUB & (VH_PUB - 1)) == 0, "VH_PUB a power of two");
#define VH_LINE(name) char name[60]
typedef struct LzHelp {
  unsigned pub, final; /* the game thread's: records published (release), the frame ended */
  VH_LINE(p0);
  unsigned hdone; /* the helper's: its next record (relaxed: the game thread's backlog) */
  VH_LINE(p1);
  unsigned stop; /* the reuse handshake (seq_cst): the game thread's ... */
  VH_LINE(p2);
  unsigned inside; /* ... and the helper's */
  VH_LINE(p3);
  unsigned fseq; /* the frame recording into it + 1 (release; the helper checks it's its frame) */
  Table *tb;     /* its table (constant) */
  VH_LINE(p4);
  uint16_t cl[VC_SIZE + VC_OV];
  uint16_t cov[VC_SIZE + VC_OV];
  /* the stage (#272 attempt 2), written by the helper and read by an owner
   * after its acquire CAS S -> OWN: each staged entry's copy, its records'
   * end (cov once adopted) and its repeat (RP_ARRAY's), and per record (by
   * its index) its log answer (sflag: the log word's LOG_LC | LOG_CL, 0 for
   * none) */
  uint16_t scov[VC_SIZE + VC_OV];
  LogW sflag[VC_LOG];
  Cand sans[VC_LOG];
  Entry se[VC_SIZE + VC_OV];
  Rp srp[VC_SIZE + VC_OV];
} LzHelp;

/* the helper's state: the game thread's frames, the tables they record
 * into, and its sleep */
static struct {
  LzHelp *lz[2];  /* frame f's at [f & 1] (release: written before begun) */
  unsigned begun; /* frames begun (release) */
  unsigned frame; /* the game thread's: frames begun */
  unsigned hd;    /* the game thread's: hdone, read every VH_PUB records */
  unsigned nrec;  /* the game thread's: records, for that */
  char pad0[44];
  unsigned sleeping; /* the helper's sleep (seq_cst exchange, as gpu_thread.c s_rt_sleeping) */
  const PsxVcacheHelperOps *ops;
  char pad1[56];
  unsigned busy_us, hs_wait, hs_max; /* (busy_us the helper's; hs_wait, hs_max the game thread's) */
} s_vh;
static uint16_t s_vh_run[VC_LOG]; /* the helper's: an entry's records, newest first */
static int s_lazy = 1;       /* psx_vcache_set_lazy */
static int s_lazy_logic = 1; /* psx_vcache_set_lazy_logic */
/* the logic draw's frames since the presenter's last (#179), up to 255 */
static unsigned s_since_pres = 255;
/* the logic draw's walk is running on its own thread (#179): set and
 * cleared by the walk (psx_vcache_frame_use), read by the game thread's
 * records; a line of its own */
static struct {
  int busy;
  /* #204: when the last walk began and ended by the walk's clock, and how
   * many have ended (written by the walk, read by the game thread at its
   * frame's end) */
  unsigned ends;
  uint32_t start_us, end_us;
} __attribute__((aligned(64))) s_walk;
#define LZ_QUIET 2 /* ... more than this: no in-between frames */

/* A quota of the logic draw's projections kept for its walk
 * (vc_lazy_logic=3, #204).
 *
 * The idle rule (1, D188) keeps a projection only while the last frame's
 * walk has ended. The walk of frame N runs through the first part of frame
 * N + 1's records, so the walk's time after it ends, up to the game
 * thread's join, is left: in the owner's Stone Hill window the walk was
 * 68% busy and 76% of the projections were still worked out at once on
 * the game thread (D199). Keeping every one (2) overloaded the walk (D188).
 *
 * So the game thread also keeps a frame's first q projections while the
 * walk is still running: kept, then (past q, the walk still running)
 * worked out at once, the entry's kept ones first (lz_need: the same
 * order, so the same answers), then kept again once the walk has ended,
 * as the idle rule does. q comes from the walk's idle time in recent
 * frames: the walk's thread stamps its start and end
 * (psx_vcache_frame_use), the game thread stamps every QT_EVERY records,
 * and at a frame's end (done_hook) the walk that ran beside it was idle
 *   idle = the frame's last stamp - the walk's end
 * before the game thread's last projections. Those come just before its
 * DrawSync, where it joins the walk (D196), so this is the time the walk
 * could still have taken without the game thread waiting; the wait for the
 * vblank after the join isn't counted (a walk running into it would hold
 * the game thread at the join, the `parse N:` line's wait). The idle is
 * kept at a headroom of an eighth of the walk's window (its start to that
 * stamp), at least QT_HEAD_MIN us:
 *  - past the headroom in each of the last QT_HIST frames: q grows by the
 *    lesser over QT_US_UP us a projection (about the walk's maths for a
 *    kept one in Vita3K, 1-1.5 us, a third of them never needed), at most
 *    by half again plus QT_SLACK;
 *  - under it: q falls by the shortfall over QT_US_DOWN us, at most by a
 *    quarter (a late frame, which Vita3K's timing gives one in ten
 *    frames, doesn't empty it).
 * q is held to the frame's records plus QT_SLACK, so a light stretch
 * doesn't leave a quota that overloads the next heavy frame. With no walk
 * on its own thread (in place: the host without --walk-lazy,
 * parse_thread=0) every projection is kept, as the idle rule keeps them
 * there. Which are kept never changes an answer. */
#define LZ_QUOTA 3
#define QT_EVERY 128 /* records a stamp */
#define QT_HIST 2
#define QT_HEAD_MIN 250
#define QT_US_UP 1
#define QT_US_DOWN 1
#define QT_SLACK 256
#define QT_START 256
static inline uint32_t qt_now(void) {
#ifdef __vita__
  return (uint32_t)sceKernelGetProcessTimeLow();
#elif defined(CLOCK_MONOTONIC)
  struct timespec t;
  clock_gettime(CLOCK_MONOTONIC, &t);
  return (uint32_t)t.tv_sec * 1000000u + (uint32_t)(t.tv_nsec / 1000);
#else
  return 0; /* no clock: q only falls */
#endif
}
/* the game thread's */
static struct {
  unsigned q;            /* this frame's quota */
  unsigned n;            /* this frame's records (a stamp every QT_EVERY) */
  uint32_t last;         /* the last stamp */
  unsigned ends;         /* s_walk.ends at the last frame's end */
  int hist[QT_HIST], nh; /* the last frames' idle past the headroom, us */
} s_qt = {QT_START, 0, 0, 0, {0}, 0};
/* What it did, never reset (the game thread adds, the report reads): the
 * frames measured, the sum of their next quotas, their idle us (ended
 * before the last stamp, and after it), the walk still running at the last
 * stamp, the frames with no walk on its own thread. */
enum { QS_FRAMES, QS_Q, QS_IDLE_POS, QS_IDLE_NEG, QS_LATE, QS_NOWALK, QS_N };
static unsigned s_qstat[QS_N];

void psx_vcache_set_lazy(int on) { s_lazy = on != 0; }
/* #228: skip an exact repeat's maths (on by default; 0 works every one out) */
static inline void pend_flush(void);
void psx_vcache_game_recs(unsigned out[4]) {
  pend_flush(); /* #259 (FR_AHEAD): the counts with the record waiting in them */
  out[0] = s_acc[0].work[VCW_PROJ];
  out[1] = s_acc[0].rec[VCR_ONCE];
  out[2] = s_acc[0].rec[VCR_KEPT];
  out[3] = s_rp_hits[VC_LOGIC];
}
void psx_vcache_set_repeat(int mode) {
  s_repeat = mode <= 0 ? RP_OFF : mode == 1 ? RP_ARRAY : RP_ENTRY;
}
void psx_vcache_set_lazy_logic(int mode) { s_lazy_logic = mode < 0 ? 0 : mode > 3 ? 3 : mode; }

/* The game thread, at the end of a frame that kept (done_hook, records:
 * its projections): the next frame's quota, from the walk that ran beside
 * this frame */
static void qt_frame_end(unsigned records) {
  const unsigned ends = __atomic_load_n(&s_walk.ends, __ATOMIC_ACQUIRE);
  unsigned q = s_qt.q, i;
  int idle, window, head, e, emin;
  if (ends == s_qt.ends) { /* no walk ended on its thread: it runs in place */
    s_qt.q = VC_LOG;
    s_qt.nh = 0;
    __atomic_fetch_add(&s_qstat[QS_NOWALK], 1, __ATOMIC_RELAXED);
    return;
  }
  s_qt.ends = ends;
  if (s_qt.n < QT_EVERY) /* no stamp to place the walk's end against */
    return;
  idle = (int)(s_qt.last - s_walk.end_us);
  window = (int)(s_qt.last - s_walk.start_us);
  head = window / 8 > QT_HEAD_MIN ? window / 8 : QT_HEAD_MIN;
  e = idle - head;
  for (i = QT_HIST - 1; i > 0; i--)
    s_qt.hist[i] = s_qt.hist[i - 1];
  s_qt.hist[0] = e;
  if (s_qt.nh < QT_HIST)
    s_qt.nh++;
  emin = e;
  for (i = 1; i < (unsigned)s_qt.nh; i++)
    if (s_qt.hist[i] < emin)
      emin = s_qt.hist[i];
  if (q > records + QT_SLACK) /* (a light frame's: the quota didn't bind) */
    q = records + QT_SLACK;
  if (e < 0) {
    unsigned down = (unsigned)(-e) / QT_US_DOWN;
    if (down > q / 4) /* (a late frame, as Vita3K has now and then: a quarter at most) */
      down = q / 4;
    q -= down;
  } else if (emin > 0 && s_qt.nh == QT_HIST) {
    unsigned up = (unsigned)emin / QT_US_UP;
    if (up > q / 2 + QT_SLACK)
      up = q / 2 + QT_SLACK;
    q += up;
  }
  s_qt.q = q < VC_LOG ? q : VC_LOG;
  __atomic_fetch_add(&s_qstat[QS_FRAMES], 1, __ATOMIC_RELAXED);
  __atomic_fetch_add(&s_qstat[QS_Q], s_qt.q, __ATOMIC_RELAXED);
  if (idle >= 0)
    __atomic_fetch_add(&s_qstat[QS_IDLE_POS], (unsigned)idle, __ATOMIC_RELAXED);
  else {
    __atomic_fetch_add(&s_qstat[QS_IDLE_NEG], (unsigned)-idle, __ATOMIC_RELAXED);
    __atomic_fetch_add(&s_qstat[QS_LATE], 1, __ATOMIC_RELAXED);
  }
}

/* the quota's line (#204), since the last one: with the cost lines */
static void qt_line(void) {
  if (s_lazy_logic == LZ_QUOTA) {
    static unsigned ql[QS_N];
    unsigned d[QS_N], f, i;
    for (i = 0; i < QS_N; i++) {
      const unsigned v = __atomic_load_n(&s_qstat[i], __ATOMIC_RELAXED);
      d[i] = v - ql[i];
      ql[i] = v;
    }
    f = d[QS_FRAMES];
    PsyX_Log("vcache quota: %u frames measured, a quota of %u projections a frame on average kept "
             "while the walk still runs; the "
             "walk ended %u us before the game thread's last projections on average (%u frames "
             "still running then, %u us after on average); %u frames with the walk in place "
             "(vc_lazy_logic=3, #204)",
             f, f ? d[QS_Q] / f : 0, f > d[QS_LATE] ? d[QS_IDLE_POS] / (f - d[QS_LATE]) : 0,
             d[QS_LATE], d[QS_LATE] ? d[QS_IDLE_NEG] / d[QS_LATE] : 0, d[QS_NOWALK]);
  }
}

/* tb's next frame: kept for later or worked out at once (each frame
 * decided as it starts) */
static void lz_next(Table *tb, int lazy) {
  if (lazy && !tb->lz && !tb->lz_tried) { /* its store, once */
    tb->lz_tried = 1;
    tb->lz = malloc(sizeof *tb->lz);
    if (tb->lz) {
      tb->lz->cov = NULL; /* #296: no helper (#272's vh_begin allocates them) */
      tb->lz->h = NULL;
      tb->lz->cl = NULL;
    }
  }
  tb->lazy = lazy && tb->lz;
  if (tb->lz)
    tb->lz->n = tb->lz->nproj = 0;
}

/* the registers the last projection kept had (a model's or a sector's:
 * the translation differs first) */
static inline int same_proj(const int *a, const int *b) {
  int k;
  if (a[PROJ_TR] != b[PROJ_TR] || a[PROJ_TR + 1] != b[PROJ_TR + 1] || a[PROJ_TR + 2] != b[PROJ_TR + 2])
    return 0;
  for (k = 0; k < PROJ_TR; k++)
    if (a[k] != b[k])
      return 0;
  return a[PROJ_OFX] == b[PROJ_OFX] && a[PROJ_OFY] == b[PROJ_OFY] && a[PROJ_H] == b[PROJ_H];
}

/* A native projection's registers (np) are the last ones kept (w), by
 * their generation (#205): one compare where same_proj made up to 15. A
 * generation not seen yet (or none) compares the words once, and when they
 * are the same takes the generation, so the projections after it compare
 * that alone. Which registers are kept, and where, are as with same_proj. */
static inline int same_ngte(int *w, const NgteProj *np) {
  if (np->gen && (unsigned)w[PROJ_GEN] == np->gen)
    return 1;
  /* (#272: the row's generation is the one word of a published row that
   * changes, and the walk or the helper may read it meanwhile: a relaxed
   * store, read relaxed there. Either generation names these registers.) */
  if (w[PROJ_TR] != np->trx || w[PROJ_TR + 1] != np->try_ || w[PROJ_TR + 2] != np->trz ||
      w[0] != np->r11 || w[1] != np->r12 || w[2] != np->r13 || w[3] != np->r21 ||
      w[4] != np->r22 || w[5] != np->r23 || w[6] != np->r31 || w[7] != np->r32 ||
      w[8] != np->r33 || w[PROJ_OFX] != np->ofx || w[PROJ_OFY] != np->ofy || w[PROJ_H] != np->h)
    return 0;
  __atomic_store_n(&w[PROJ_GEN], (int)np->gen, __ATOMIC_RELAXED);
  return 1;
}

/* #272: the helper's primitives (docs/vcache-core2.md, "Memory order on
 * ARMv7 and x86") */
#define VH_LD(p) __atomic_load_n((p), __ATOMIC_RELAXED)
#define VH_ST(p, v) __atomic_store_n((p), (v), __ATOMIC_RELAXED)
#define VH_LDA(p) __atomic_load_n((p), __ATOMIC_ACQUIRE)
#define VH_STR(p, v) __atomic_store_n((p), (v), __ATOMIC_RELEASE)
#define VH_LDS(p) __atomic_load_n((p), __ATOMIC_SEQ_CST)
#define VH_STS(p, v) __atomic_store_n((p), (v), __ATOMIC_SEQ_CST)
#define VH_CAS(p, e, v, mo) __atomic_compare_exchange_n((p), (e), (v), 0, (mo), __ATOMIC_RELAXED)

static inline void vh_relax(void) {
#if defined(__i386__) || defined(__x86_64__)
  __asm__ volatile("rep; nop" ::: "memory"); /* pause */
#elif defined(__arm__) || defined(__aarch64__)
  __asm__ volatile("yield" ::: "memory");
#endif
}
/* a spin's step: the host also yields its slice now and then (qemu-i386
 * runs the threads on fewer cores than it has) */
static inline void vh_spin(unsigned n) {
#if VH_HOST_THREAD
  if ((n & 63) == 63) {
    sched_yield();
    return;
  }
#endif
  (void)n;
  vh_relax();
}

/* the game thread: the helper has work (gpu_thread.c's s_rt_sleeping
 * exchange: whoever clears the flag signals once) */
static void vh_wake(void) {
  if (VH_LDS(&s_vh.sleeping) && __atomic_exchange_n(&s_vh.sleeping, 0u, __ATOMIC_SEQ_CST)) {
    const PsxVcacheHelperOps *const ops = VH_LDA(&s_vh.ops);
    if (ops)
      ops->wake();
  }
}

/* lz_add's end with the helper (#272: docs/vcache-core2.md, "The game
 * thread", Keeping): the record (written) joins entry i's list, then its
 * claim word offers it; every VH_PUB keeps the store is published. The game
 * thread never waits here. */
static __attribute__((noinline)) void vh_offer(Lazy *lz, Entry *s, int i) {
  LzHelp *const h = lz->h;
  uint16_t *const cl = &lz->cl[i];
  const uint32_t tag = VC_TAG_LD(s);
  const unsigned n = lz->n; /* this record */
  lz->head[i] = (uint16_t)(n + 1);
  lz->n = n + 1;
  if (!(tag & T_PEND)) {
    /* the entry's first kept one since it was last worked out: FRESH (none
     * kept yet: its one record is this one) or OWN, and nobody else writes
     * the claim word in either */
    VC_TAG_ST(s, tag | T_PEND);
    if (VH_LD(cl) == CL_OWN)
      VH_ST(cl, (uint16_t)(CL_Q | n));
  } else {
    for (;;) {
      uint16_t c = VH_LD(cl);
      if (c == CL_W || c == CL_S)
        break; /* the helper took the ones before; this one waits above its end */
      if (c == CL_OWN) {
        VH_ST(cl, (uint16_t)(CL_Q | n));
        break;
      }
      if (VH_CAS(cl, &c, (uint16_t)(CL_Q | n), __ATOMIC_RELAXED))
        break; /* FRESH or Q: offered up to this one */
    }
  }
  if (((n + 1) & (VH_PUB - 1)) == 0) {
    VH_STR(&h->pub, n + 1);
    if (n + 1 - s_vh.hd >= VH_WAKE)
      vh_wake();
  }
}

/* the projection kept on tb's slot i's list: 0 when there's no room. Its
 * registers: proj's words, or np's (a native projection, #205; proj NULL).
 * *lines: the store's lines it wrote (a model: the record's, a line each
 * two in order; the registers' two when new; the list's head) */
static int lz_add(Table *tb, int i, int q, const int *proj, const NgteProj *np, int vx, int vy,
                  int vz, int sz, int sf, unsigned *lines) {
  Lazy *const lz = tb->lz;
  Entry *const s = &tb->s[i];
  LzRec *r;
  unsigned p;
  if (q < 0 || lz->n >= VC_LOG || vx != (int16_t)vx || vy != (int16_t)vy || vz != (int16_t)vz ||
      sz != (uint16_t)sz)
    return 0; /* (each fits: the GTE's registers) */
  p = lz->nproj;
  if (p && (np ? same_ngte(lz->proj[p - 1], np) : same_proj(lz->proj[p - 1], proj)))
    p--;
  else if (p < LZ_PROJ) {
    int *const w = lz->proj[lz->nproj++];
    if (np) {
      w[0] = np->r11, w[1] = np->r12, w[2] = np->r13;
      w[3] = np->r21, w[4] = np->r22, w[5] = np->r23;
      w[6] = np->r31, w[7] = np->r32, w[8] = np->r33;
      w[PROJ_TR] = np->trx, w[PROJ_TR + 1] = np->try_, w[PROJ_TR + 2] = np->trz;
      w[PROJ_OFX] = np->ofx, w[PROJ_OFY] = np->ofy, w[PROJ_H] = np->h;
      w[PROJ_GEN] = (int)np->gen;
    } else {
      memcpy(w, proj, sizeof(int) * PROJ_N);
      w[PROJ_GEN] = 0;
    }
    *lines += 2;
  } else
    return 0;
  r = &lz->rec[lz->n];
  r->vx = (int16_t)vx, r->vy = (int16_t)vy, r->vz = (int16_t)vz;
  r->sz = (uint16_t)sz;
  r->q = (uint16_t)q;
  r->next = 0;
  r->proj = (uint16_t)(p | (sf ? LZ_SF : 0));
  r->ent = (uint16_t)i; /* #296 */
  *lines += (lz->n & 1) == 0;
  r->next = VC_TAG_LD(s) & T_PEND ? lz->head[i] : 0;
  if (__builtin_expect(lz->cl != NULL, 0)) { /* #272: with the claim word, and the publish */
    vh_offer(lz, s, i);
  } else {
    VC_TAG_ST(s, VC_TAG_LD(s) | T_PEND);
    lz->head[i] = (uint16_t)++lz->n;
  }
  *lines += 1;
  return 1;
}

/* #228: slot i's projection with registers of generation g (sf set) and
 * vertex vx, vy, vz is an exact repeat of the last one worked out under it
 * (Rp) while the entry is valid with one point: then it would change
 * nothing (rtp_point's note), and only its counts are kept. 1: skipped.
 * mask (#296, D270): the tag's flags that rule a skip out, T_MULTI | T_PEND
 * here (projections still pending); #272's helper passes T_MULTI, as it
 * never clears T_PEND. */
/* (#272 attempt 2: rp_skip_in on entry e and its RP_ARRAY record rpa, the
 * table's or the helper's copies) */
static inline __attribute__((always_inline)) int rp_skip_in(const Table *tb, const Sink *k,
                                                            const Entry *e, const Rp *rpa,
                                                            uint32_t g, int vx, int vy, int vz,
                                                            uint32_t mask) {
  const uint32_t tag = VC_TAG_LD(e);
  int clamped;
  /* (#259: the entry's tag first, which the record has just read) */
  if (!g || T_STATE(tag) != E_VALID || (tag & mask))
    return 0;
  if (s_repeat == RP_ENTRY) { /* its RpE, while T_N <= 3 and g is in the frame's window */
    const RpE *const r = &e->e.rp;
    const uint32_t d = g - tb->rp_g0;
    if (T_N(tag) > 3 || d >= RPE_G || (r->gc & RPE_G) != d + 1 || r->vx != vx || r->vy != vy ||
        r->vz != vz)
      return 0;
    clamped = (r->gc & RPE_CL) != 0;
  } else {
    const Rp *const r = rpa;
    if (r->g != g || r->vx != vx || r->vy != vy || r->vz != vz)
      return 0;
    clamped = r->clamped;
  }
  if (k->rec)
    k->rec[VCR_WORKED]++;
  if (clamped) {
    k->work[VCW_CLAMPED]++;
    k->st->clamped++;
  }
  return 1;
}
static inline int rp_skip(Table *tb, const Sink *k, int i, uint32_t g, int vx, int vy, int vz,
                          uint32_t mask) {
  return rp_skip_in(tb, k, &tb->s[i], &tb->rp[i], g, vx, vy, vz, mask);
}
/* ... and the one worked out, for the next */
static inline __attribute__((always_inline)) void rp_keep_in(const Table *tb, Entry *e, Rp *rpa,
                                                             uint32_t g, int vx, int vy, int vz,
                                                             int clamped) {
  if (s_repeat == RP_ENTRY) {
    const uint32_t d = g - tb->rp_g0;
    if (T_N(VC_TAG_LD(e)) > 3) /* candidate 3 is a candidate: none kept (#259) */
      return;
    /* (past the window: none, so an older one isn't taken for it) */
    e->e.rp.gc = d < RPE_G ? (uint16_t)((d + 1) | (clamped ? RPE_CL : 0)) : 0;
    e->e.rp.vx = (int16_t)vx, e->e.rp.vy = (int16_t)vy, e->e.rp.vz = (int16_t)vz;
  } else {
    Rp *const r = rpa;
    r->g = g;
    r->vx = (int16_t)vx, r->vy = (int16_t)vy, r->vz = (int16_t)vz;
    r->clamped = (uint16_t)clamped;
  }
}
static inline void rp_keep(Table *tb, int i, uint32_t g, int vx, int vy, int vz, int clamped) {
  rp_keep_in(tb, &tb->s[i], &tb->rp[i], g, vx, vy, vz, clamped);
}

/* tb's slot i's projections worked out, in their order (k: where their
 * counts go). The reader has just found the entry, so its first line isn't
 * counted again.
 *
 * #296 (D270): only the records above cov[i] (Lazy cov), the ones nobody
 * has worked out yet: the list is walked from head while a record's index
 * + 1 is above it, not to its end, since below cov the links are the
 * helper's (#272) and may have been turned round. Without cov (NULL, no
 * helper) every record is above 0, so it runs to the end as before. Its
 * own records are still turned round in place: nobody else reads them
 * while the entry is the owner's. */
static void lz_flush(Table *tb, const Sink *k, int i) {
  Lazy *const lz = tb->lz;
  Entry *const s = &tb->s[i];
  /* (#272: cov relaxed, as the helper reads it while passing records) */
  const unsigned cov =
      lz->cov && !VH_MUTANT(3) ? __atomic_load_n(&lz->cov[i], __ATOMIC_RELAXED) : 0;
  unsigned r = lz->head[i], o = 0;
  Touch t = {(uint32_t)((size_t)i * sizeof(Entry) / 32), 0};
  VC_TAG_ST(s, VC_TAG_LD(s) & ~T_PEND);
  if (lz->cov) /* (written here, by the entry's owner) */
    __atomic_store_n(&lz->cov[i], (uint16_t)r, __ATOMIC_RELAXED);
  while (r > cov) { /* oldest first */
    LzRec *const z = &lz->rec[r - 1];
    const unsigned nx = z->next;
    /* (#272 attempt 2: a relaxed store, as the helper may be reading the
     * links of an entry this owner took from it: vh_segment, which drops
     * its copy then. The same strh.) */
    __atomic_store_n(&z->next, (uint16_t)o, __ATOMIC_RELAXED);
    o = r;
    r = nx;
  }
  r = o;
  while (r) {
    const LzRec *const z = &lz->rec[r - 1];
    const int *const w = lz->proj[z->proj & ~LZ_SF];
    /* #228: a native projection's registers kept by generation (lz_add,
     * same_ngte: the words are that generation's); 0 for the words' */
    const uint32_t g =
        s_repeat && (z->proj & LZ_SF) ? (uint32_t)__atomic_load_n(&w[PROJ_GEN], __ATOMIC_RELAXED) : 0;
    if (g && rp_skip(tb, k, i, g, z->vx, z->vy, z->vz, T_MULTI | T_PEND))
      __atomic_fetch_add(&s_rp_lz_hits, 1, __ATOMIC_RELAXED);
    else {
      Pt a;
      int clamped;
      pt_words(&a, w, z->vx, z->vy, z->vz);
      clamped = rtp_apply(tb, k, &a, s->key, z->sz, (z->proj & LZ_SF) != 0, i, z->q, &t);
      if (g)
        rp_keep(tb, i, g, z->vx, z->vy, z->vz, clamped);
    }
    r = z->next;
  }
  k->cost[VCC_REC_LINES] += t.n;
}

/* lz_collect's S: the helper's staged copy of entry e taken in (the owner
 * has it, by its acquire CAS S -> OWN): its records' log answers into their
 * places, the copy into the entry (its key the same; the tag by a relaxed
 * store, as the probes read it), its repeat (RP_ARRAY's) and its end into
 * cov. The records are the entry's list from scov - 1 down to cov, which
 * nobody turned round (the helper reads the links only; an owner's flush
 * turns round only those above cov). */
static void vh_adopt(Table *tb, const Sink *k, int e) {
  Lazy *const lz = tb->lz;
  struct LzHelp *const h = lz->h;
  const unsigned top1 = h->scov[e];
  const unsigned cov = VH_LD(&lz->cov[e]);
  const Entry *const c = &h->se[e];
  Entry *const s = &tb->s[e];
  unsigned r = top1;
  while (r > cov) {
    const LzRec *const z = &lz->rec[r - 1];
    const unsigned f = h->sflag[r - 1];
    if (f) {
      tb->lc[z->q] = h->sans[r - 1];
      VC_LOG_ST(tb, z->q, VC_LOG_LD(tb, z->q) | f);
    }
    r = z->next;
  }
  memcpy(s->c, c->c, sizeof s->c);
  VC_TAG_ST(s, VC_TAG_LD(c));
  if (s_repeat == RP_ARRAY)
    tb->rp[e] = h->srp[e];
  if (!VH_MUTANT(2)) /* (mutant 2: the staged end ignored, so the flush works them out again) */
    VH_ST(&lz->cov[e], (uint16_t)top1);
  if (k->rec)
    k->rec[VCR_ADOPT]++;
}

/* lz_need's slow path (#296, D270): entry e has projections pending. With
 * #272's helper its claim word decides who works them out
 * (docs/vcache-core2.md, "The owner side"), and the owner never waits (#272
 * attempt 2, plan B): an entry not taken yet it takes (FRESH/Q -> OWN, the
 * helper then passes it by), one the helper is working on it takes too (W ->
 * OWN: the helper's copy is dropped, its CAS to S failing), and one the
 * helper staged it adopts (S -> OWN, acquire: vh_adopt); then lz_flush works
 * out what is above cov. Without the helper's arrays (vc_helper=0 or 2) the
 * owner works it out, as before. */
static void lz_collect(Table *tb, const Sink *k, int e) {
  uint16_t *const cl = tb->lz->cl ? &tb->lz->cl[e] : NULL;
  if (!cl) {
    lz_flush(tb, k, e);
    return;
  }
  for (;;) {
    uint16_t c = VH_LD(cl);
    if (c == CL_S) {
      if (!VH_CAS(cl, &c, (uint16_t)CL_OWN, __ATOMIC_ACQUIRE))
        continue;
      vh_adopt(tb, k, e);
    } else if (c != CL_OWN) { /* FRESH, Q or W */
      if (!VH_CAS(cl, &c, (uint16_t)CL_OWN, __ATOMIC_RELAXED))
        continue;
      if (c == CL_W) {
        /* the helper's copy dropped. A seqlock's write: its claim word
         * before this owner's writes to the entry, so a copy that read any
         * of them sees OWN when it checks (vh_segment) */
        __atomic_thread_fence(__ATOMIC_RELEASE);
        if (k->rec)
          k->rec[VCR_DROP]++;
      } else if (k->rec)
        k->rec[VCR_STEAL]++;
    }
    lz_flush(tb, k, e); /* the records above cov, if any */
    return;
  }
}

/* entry e of table tab, read next: its pending projections first (the fast
 * path: T_PEND clear, nothing pending) */
static inline void lz_need(const Table *tab, const Sink *k, int e) {
  if (__builtin_expect((VC_TAG_LD(&tab->s[e]) & T_PEND) != 0, 0))
    lz_collect((Table *)tab, k, e);
}

/* #272: rtp_point's keep rule with vc_helper set, in the logic draw's lazy
 * frames (docs/vcache-core2.md, "Deciding"). 2: every one, while the store
 * has room (lz_add), the walk working them all out. 1: while the helper is
 * less than VH_BACKLOG records behind (hdone read every VH_PUB records), or
 * by today's rule (the walk idle, the vc_lazy_logic=3 quota), or under an
 * entry the helper is working on (so an at-once record doesn't drop its
 * copy); else at once, as today. */
static inline int vh_keep(Table *tb, int i, const Sink *k) {
  Lazy *const lz = tb->lz;
  int today;
  if (s_vh_mode == 2)
    return 1;
  if (s_lazy_logic == LZ_QUOTA) {
    today = lz->n < s_qt.q || !__atomic_load_n(&s_walk.busy, __ATOMIC_RELAXED);
    if ((++s_qt.n & (QT_EVERY - 1)) == 0)
      s_qt.last = qt_now();
  } else
    today = !__atomic_load_n(&s_walk.busy, __ATOMIC_RELAXED);
  if (!lz->cl) /* (its arrays not allocated: no helper on this table) */
    return today;
  if ((++s_vh.nrec & (VH_PUB - 1)) == 0)
    s_vh.hd = VH_LD(&lz->h->hdone);
  if (lz->n - s_vh.hd < VH_BACKLOG || today ||
      ((VC_TAG_LD(&tb->s[i]) & T_PEND) && VH_LD(&lz->cl[i]) == CL_W))
    return 1;
  k->rec[VCR_BEHIND]++;
  return 0;
}

/* #378: a key with no entry (Table drop): noted by the thread that records the
 * table's frame, which also clears them as it starts one (as it does the log); read
 * by that frame's walk, once it is recorded. Two keys on one bit: a moved corner
 * may be left on its pixel */
static inline uint32_t drop_bit(uint32_t key) { return (key * 0x9E3779B1u) >> 16 & (VC_DROP - 1); }
static __attribute__((noinline)) void drop_note(Table *tb, uint32_t key) {
  const uint32_t b = drop_bit(key);
  if (!tb->ndrop++ && !tb->drop && !VH_MUTANT(42) && !VH_MUTANT(43)) /* (42: the test's, no memory; 43: that, and derived) */
    tb->drop = calloc(VC_DROP / 32, sizeof *tb->drop);
  if (tb->drop)
    tb->drop[b / 32] |= 1u << b % 32;
}
/* key may be one of those (no memory for them: any key may be) */
static __attribute__((noinline)) int drop_has(const Table *tb, uint32_t key) {
  const uint32_t b = drop_bit(key);
  if (!tb->drop)
    return !VH_MUTANT(43);
  return (tb->drop[b / 32] >> b % 32 & 1) && !VH_MUTANT(47); /* (47: derived all the same) */
}
/* tb starts a frame */
static inline void drop_reset(Table *tb) {
  if (__builtin_expect(tb->ndrop != 0, 0) && tb->drop)
    memset(tb->drop, 0, VC_DROP / 8);
  tb->ndrop = 0;
}

/* #378: a projection's place in the frame's order (its entry i, or LOG_NONE),
 * in the log (#183) or past it (#237); -1 none left. Every projection takes one:
 * derive_place counts places, so one left out moves every later grid's. */
static inline __attribute__((always_inline)) int ord_put(Table *tb, const Sink *k, int i,
                                                         unsigned *cost, int cnt) {
  int q;
  if (tb->nlog < VC_LOG) {
    q = (int)tb->nlog++;
    VC_LOG_ST(tb, q, i);
    if (cnt)
      cost[VCC_REC_LINES] += (q & 15) == 0; /* written in order: a line every 16 */
    return q;
  }
  q = xlog_put(tb, i, cost); /* #237: the log full, a place past it (worked out at once, as before) */
  if (q >= 0)
    k->st->ord_x++;
  else
    k->st->ord_lost++;
  return q;
}

/* One projection recorded: its registers as words (proj), or a native
 * projection's registers by pointer (np) with the GTE's own sums (o) (#205;
 * proj NULL), or with none (o NULL: the sky's, #213, summed here from np
 * when worked out at once). Inlined into each caller, so each keeps only
 * its own forms. */
static inline __attribute__((always_inline)) void rtp_point(int kind, const Sink *k,
                                                           const int *proj, const NgteProj *np,
                                                           const NgteRtp *o, int vx, int vy,
                                                           int vz, uint32_t key, int sz, int sf,
                                                           int fast, int cnt) {
  unsigned *const cost = k->cost;
  Rec *const rec = &s_rec[kind];
  Table *const tb = rec->tab;
  Touch t = TOUCH0;
  int i, q = -1, ov = 0;

  k->st->records++;
  k->work[VCW_PROJ]++;
  /* The entry first (made if it's new): a key already ambiguous stays so,
   * whatever this projection is, so it needs none of the maths below. */
  i = fast ? find_in(rec, kind, key, 1, &cost[VCC_REC_PROBES], &t, cnt)
           : find(rec, kind, key, 1, &cost[VCC_REC_PROBES], &t);
  if (i < 0 && s_ov && rec->count < VC_MAX &&
      (i = ov_find(tb, rec->gen, key, 1, kind, &cost[VCC_REC_PROBES])) >= 0) {
    /* #221: the probe ran out; its entry in the overflow, worked out at
     * once (never kept for the walk or the helper) */
    k->st->ov_kept++;
    CK_ROOM(0, "a slot");
    ov = 1;
  }
  if (i < 0) {
    k->st->full++;
    CK_ROOM(0, "an entry");
    drop_note(tb, key);
    if (!VH_MUTANT(45)) /* (mutant 45: no place; 46: another's entry) */
      (void)ord_put(tb, k, VH_MUTANT(46) ? (int)(hash(key) & (VC_SIZE - 1)) : (int)LOG_NONE, cost, cnt);
    if (cnt)
      cost[VCC_REC_LINES] += t.n;
    return;
  }
  if (!ov || !VH_MUTANT(44)) /* (mutant 44: the overflow's no place, as before) */
    q = ord_put(tb, k, i, cost, cnt);
  /* #193, #179: the logic draw's kept for its walk only while the walk is
   * idle: with the last frame's walk still running, the walk is the
   * thread short of time, so the game thread works them out itself.
   * #204: and (vc_lazy_logic=3) the frame's first s_qt.q, whatever the
   * walk is doing */
  if (tb->lazy && !ov) { /* (#221: the overflow's at once) */
    int keep;
    if (kind == VC_PRES)
      keep = 1;
    else if (__builtin_expect(s_vh_mode != 0, 0)) /* #272 */
      keep = vh_keep(tb, i, k);
    else if (s_lazy_logic == LZ_QUOTA) {
      keep = tb->lz->n < s_qt.q || !__atomic_load_n(&s_walk.busy, __ATOMIC_RELAXED);
      if ((++s_qt.n & (QT_EVERY - 1)) == 0)
        s_qt.last = qt_now();
    } else
      keep = !__atomic_load_n(&s_walk.busy, __ATOMIC_RELAXED);
    if (keep) {
      unsigned lines = 0;
      if (lz_add(tb, i, q < (int)VC_LOG ? q : -1, proj, np, vx, vy, vz, sz, sf, &lines)) {
        if (cnt)
          cost[VCC_REC_LINES] += t.n; /* (the table's: the store's apart, #179) */
        if (k->rec) {
          k->rec[VCR_KEPT]++;
          if (cnt)
            k->rec[VCR_STORE] += lines;
        }
        return;
      }
    }
    /* no room, or past the quota: the entry's list first, then this one
     * (the idle rule alone never has one here: the walk only ends in a
     * frame, so its kept ones come after) */
    lz_need(tb, k, i);
  }
  if (k->rec)
    k->rec[VCR_ONCE]++;
  /* #228: an exact repeat of the entry's last projection worked out at once
   * (the same registers by generation, the same vertex; so the same key, SZ3
   * and answer). While the entry is valid with one point, that answer is
   * among its candidates (one point: every candidate before it was at its
   * place at another depth, so the repeat stops at the same one), the entry
   * keeps no answer per projection (#181's log is for keys with different
   * points), and so the repeat would change nothing: only its counts. Its
   * registers are kept by generation as the store's (same_ngte, #205). */
  if (np && np->gen && s_repeat) {
    s_rp_tried[kind]++;
    if (rp_skip(tb, k, i, np->gen, vx, vy, vz, T_MULTI | T_PEND)) {
      s_rp_hits[kind]++;
      if (cnt)
        cost[VCC_REC_LINES] += t.n;
      return;
    }
  }
  {
    Pt a;
    int clamped;
    if (np && o)
      pt_ngte(&a, np, o, vx, vy, vz);
    else if (np)
      pt_np(&a, np, vx, vy, vz);
    else
      pt_words(&a, proj, vx, vy, vz);
    clamped = fast ? rtp_apply_in(tb, k, &a, key, sz, sf, i, q, &t, cnt, NULL)
                   : rtp_apply(tb, k, &a, key, sz, sf, i, q, &t);
    if (np && s_repeat) /* #228: the entry's last, for a repeat */
      rp_keep(tb, i, np->gen, vx, vy, vz, clamped);
  }
  if (cnt)
    cost[VCC_REC_LINES] += t.n;
}

/* the logic draw's records: the game thread's block (#179) */
static const Sink k_game = SINK_ACC(0);

/* #259: the logic draw's native records (ngte_vcache, below: every
 * renderer's RTPS and RTPT on the game thread, the 60 Hz frame's bottleneck
 * in Artisans). psx_vcache_set_fast_record's mode, bits:
 *  - FR_INLINE (1, the default, D261): find's and rtp_apply's bodies inlined
 *    (find_in, rtp_apply_in): no call with ten arguments and a Pt built on
 *    the stack for each projection. 0: called, as before D261.
 *  - FR_LEAN (2, attempt 2): the record without the cost model's counts
 *    (D168's divisions, probes and table lines: the touch() loops, the
 *    worked and store counts), which are diagnostics only. What a record
 *    does to the table is the same code; only those counters (vc.div,
 *    vc.probe, vc.lines, vc.rec.div/probe/lines/store/worked of the game
 *    thread's records) stay 0. The counts the draw distance's limiter
 *    reads (VCW_PROJ, records_now in lod.c), the draw vc line's (once,
 *    kept, repeats) and the vcache lines' stay.
 *  - FR_AHEAD (4, attempt 2): each record is done one record late, after
 *    the next one has asked for its entry's lines (a prefetch): the probe
 *    is a random read of a 320 KB table per projection, which the A9's
 *    L1 never holds and its L2 holds only in part beside the other table
 *    and the game, so each record began with a miss; now that miss runs
 *    while the record before is worked out. The record's inputs are kept
 *    (Pend: the registers copied when their generation changes, or have
 *    none; the sums, SXY2, SZ3 and the vertex), and every entry point that
 *    reads or adds to the logic draw's table on the game thread first does
 *    the one waiting (pend_flush: the other records, the hand-overs and
 *    renderer ranges, the HUD's notes, the counts' readers, the frame's
 *    end and hand-over, an in-place walk's lookup, the presenter's
 *    begin, the switches). So the table sees the same records in the same
 *    order, with nothing read in between that a record would have
 *    changed: every answer is the same. Only the walk's idle rule
 *    (whether a record is kept) reads the walk's flag a record later,
 *    which is timing already.
 * Any nonzero mode includes FR_INLINE. */
#define FR_INLINE 1
#define FR_LEAN 2
#define FR_AHEAD 4
static int s_fast_rec = FR_INLINE;

/* FR_AHEAD's record waiting (the game thread's alone) */
typedef struct {
  NgteProj p;   /* its registers (copied when the generation differs, or is 0) */
  NgteRtp o;    /* m1-m3 only: the GTE emulation's sums */
  uint32_t vxy, vz, sxy, sz3;
  int sums;     /* m1-m3 given (not NGTE_NO_SUMS: the sky's, #213) */
  int on;       /* one is waiting */
} Pend;
static Pend s_pend;

/* the record waiting, done */
static __attribute__((noinline)) void pend_run(void) {
  Pend *const d = &s_pend;
  d->on = 0;
  if (s_fast_rec & FR_LEAN)
    rtp_point(VC_LOGIC, &k_game, NULL, &d->p, d->sums ? &d->o : NULL, ngte_vx(d->vxy),
              ngte_vy(d->vxy), ngte_vz(d->vz), d->sxy, (int)d->sz3, 1, 1, 0);
  else
    rtp_point(VC_LOGIC, &k_game, NULL, &d->p, d->sums ? &d->o : NULL, ngte_vx(d->vxy),
              ngte_vy(d->vxy), ngte_vz(d->vz), d->sxy, (int)d->sz3, 1, 1, 1);
}
/* before anything on the game thread reads or adds to the logic draw's
 * table, or its counts (FR_AHEAD) */
static inline void pend_flush(void) {
  if (__builtin_expect(s_pend.on, 0))
    pend_run();
}

/* RTPS/RTPT on the register file: PsyCross's GTE_operator (fast_render=0)
 * and gte_inline.h's commands (the mips2c units and the hand renderers'
 * register-file code at fast_render 1 and 2, D89). */
static void rtp_hook(int idx, int sf) {
  const int proj[PROJ_N] = {C2_R11, C2_R12, C2_R13, C2_R21, C2_R22, C2_R23, C2_R31, C2_R32, C2_R33,
                            C2_TRX, C2_TRY, C2_TRZ, C2_OFX, C2_OFY, (unsigned short)C2_H};
  pend_flush(); /* #259 (FR_AHEAD) */
  rtp_point(VC_LOGIC, &k_game, proj, NULL, NULL, V_X(idx), V_Y(idx), V_Z(idx), C2_SXY2,
            (unsigned short)C2_SZ3, sf, 0, 1);
}

/* The same projection given as values (D89), for whatever calls the value
 * hook. Since #205 gte_native.h's RTPS and RTPT, and since #213 the sky's
 * records (sky_hand.c), call ngte_vcache (below) instead; the hook being
 * set still says that the cache records. */
static void rtp_value_hook(const int *proj, int vx, int vy, int vz, unsigned int sxy, int sz3) {
  pend_flush(); /* #259 (FR_AHEAD) */
  rtp_point(VC_LOGIC, &k_game, proj, NULL, NULL, vx, vy, vz, sxy, sz3, 1, 0, 1);
}

/* The registers' generations (gte_native.h NgteProj gen, #205): the game's
 * renderers' and the presenter's build's (render_ctx_names.h), each counted
 * on its own thread. */
unsigned g_ngte_gen;
unsigned g_pres_ngte_gen;

/* #259: FR_* above (0 to 7; set before the cache records, or between
 * frames: what waits is done first) */
void psx_vcache_set_fast_record(int mode) {
  pend_flush();
  s_fast_rec = mode <= 0 ? 0 : (mode & (FR_LEAN | FR_AHEAD)) | FR_INLINE;
}

/* The hand renderers' native RTPS and RTPT (gte_native.h, fast_render=2,
 * D80, D89; #205): the registers by pointer and the sums and SZ3 the GTE
 * emulation worked out, where gte_ops.c copied 15 registers into the value
 * hook's form for each vertex. Called only while the value hook is set,
 * which is rtp_value_hook then (psx_vcache_enable): the same record. */
void ngte_vcache(const NgteProj *p, unsigned int vxy, unsigned int vz, const NgteRtp *o) {
#if VC_GEN_CHECK /* #218 (host builds) */
  if (__builtin_expect(s_gc != 0, 0))
    gc_check(VC_LOGIC, p, vxy, vz, __builtin_return_address(0));
#endif
  if (s_fast_rec & FR_AHEAD) { /* #259: this one's entry asked for, the one before done */
    Pend *const d = &s_pend;
    const char *const e = (const char *)&s_rec[VC_LOGIC].tab->s[hash(o->sxy)];
    __builtin_prefetch(e);      /* key, tag, the first candidates */
    __builtin_prefetch(e + 32); /* the rest, and the probe's next entries (2.4 a record) */
    __builtin_prefetch(e + 64);
    if (d->on)
      pend_run();
    if (!p->gen || p->gen != d->p.gen)
      d->p = *p; /* (a generation holds one set of registers: gte_native.h, #205) */
    d->sums = !(o->flag & NGTE_NO_SUMS);
    d->o.m1 = o->m1, d->o.m2 = o->m2, d->o.m3 = o->m3;
    d->vxy = vxy, d->vz = vz, d->sxy = o->sxy, d->sz3 = o->sz3;
    d->on = 1;
  } else if (s_fast_rec & FR_LEAN)
    rtp_point(VC_LOGIC, &k_game, NULL, p, (o->flag & NGTE_NO_SUMS) ? NULL : o, ngte_vx(vxy),
              ngte_vy(vxy), ngte_vz(vz), o->sxy, (int)o->sz3, 1, 1, 0);
  else if (s_fast_rec)
    rtp_point(VC_LOGIC, &k_game, NULL, p, (o->flag & NGTE_NO_SUMS) ? NULL : o, ngte_vx(vxy),
              ngte_vy(vxy), ngte_vz(vz), o->sxy, (int)o->sz3, 1, 1, 1);
  else
    rtp_point(VC_LOGIC, &k_game, NULL, p, (o->flag & NGTE_NO_SUMS) ? NULL : o, ngte_vx(vxy),
              ngte_vy(vxy), ngte_vz(vz), o->sxy, (int)o->sz3, 1, 0, 1);
}

/* the presenter's counts: its thread's, or the game thread's inline */
static void pres_sink(Sink *k) {
  k->work = s_pres_async ? g_vcache_pres_work : g_vcache_work;
  k->cost = COST(k->work);
  k->st = &g_vcache_stats[VC_PRES];
  k->rec = NULL;
  k->lc_line = &s_pres_lc_line; /* #296 */
}

/* The presenter's value hook (g_pres_rtp_value_hook): a projection by value
 * into the presenter's own table (#158), on its own thread or inline (#162).
 * The presenter's renderers' native RTPS go through pres_vcache_ngte below
 * (#205); the hook itself is still what they test to know the cache records. */
static void pres_rtp_value_hook(const int *proj, int vx, int vy, int vz, unsigned int sxy, int sz3) {
  Sink k;
  pres_sink(&k);
  rtp_point(VC_PRES, &k, proj, NULL, NULL, vx, vy, vz, sxy, sz3, 1, 0, 1);
}

/* The presenter's renderers' native RTPS and RTPT (its build's ngte_vcache,
 * render_ctx_names.h; #205), as ngte_vcache above into its own table. Called
 * only while g_pres_rtp_value_hook is set, which is pres_rtp_value_hook then
 * (psx_vcache_pres_begin): the same record. */
void pres_vcache_ngte(const NgteProj *p, unsigned int vxy, unsigned int vz, const NgteRtp *o) {
  Sink k;
#if VC_GEN_CHECK /* #218 (host builds) */
  if (__builtin_expect(s_gc != 0, 0))
    gc_check(VC_PRES, p, vxy, vz, __builtin_return_address(0));
#endif
  pres_sink(&k);
  rtp_point(VC_PRES, &k, NULL, p, (o->flag & NGTE_NO_SUMS) ? NULL : o, ngte_vx(vxy),
            ngte_vy(vxy), ngte_vz(vz), o->sxy, (int)o->sz3, 1, 0, 1);
}

/* ratio(a, b) < 4, exactly (depths > 0; times 4 isn't rounded) */
static inline int under4(float a, float b) { return a > b ? a < b * 4.0f : b < a * 4.0f; }
/* ratio(a, b) < 3.999 or so: the quotient, however rounded, is under 4 */
static inline int under3999(float a, float b) { return a > b ? a < b * 3.999f : b < a * 3.999f; }

/* The same two tests on the depths' bits (#206), for the walk's choice. A
 * positive normal float's bits grow with it, and times 4 adds 2 to its
 * exponent exactly: for depths in W_LO..W_HI (4 times one is still normal)
 * a < 4b is ua < ub + 4 << 22, with no float compare (a library call's
 * worth on the host's emulated x87, a VFP compare and a flag move on the
 * A9). Bits apart by less than 0x00FE0000 are at most 3.96875 times apart,
 * so under 3.999 however the product is rounded; past that the float test
 * decides, as before. Any other value takes the float tests. */
#define W_LO 0x00800000u
#define W_HI 0x7E800000u
static inline uint32_t w_bits(const float *w) {
  uint32_t u;
  memcpy(&u, w, sizeof u);
  return u;
}
static inline int w_normal(uint32_t u) { return u - W_LO < W_HI - W_LO; }
static inline int under4b(const float *a, const float *b) {
  const uint32_t ua = w_bits(a), ub = w_bits(b);
  if (__builtin_expect(w_normal(ua) && w_normal(ub), 1))
    return (ua > ub ? ua - ub : ub - ua) < 0x01000000u;
  return under4(*a, *b);
}
/* The host's x87 (i686, no SSE; see flt): the walk's quotients stay on the
 * x87 stack at 64-bit precision (its compiled code compares them there,
 * never stored as floats: #214 for choose_f; #225 for same_depthb's three
 * inlined same_depth, in resolve and poly_full, base aaf2cf8's object),
 * where two different ones never round to one value
 * (24-bit significands: they differ by 2^-50 of themselves or more) and one
 * past a float bound stays past it. There the answers are the real order. */
#if defined(__i386__) && !defined(__SSE_MATH__)
#define RAT_REAL 1
#else
#define RAT_REAL 0
#endif

/* same_depth on the bits (#206, resolve's): bits apart by at most 0x28000
 * are at most 1.01954 times apart (inside 1.0199), by 0x53000 or more at
 * least 1.02068 (past 1.0201). Between, #225: same_depth's answer without
 * dividing. Its two products can't decide otherwise than its quotient
 * (their bounds are over 2^-24 of themselves from 1.02f), so the answer is
 * the quotient x = n / d (n the larger) rounded, against 1.02f = SD_C / 2^23
 * (the exponents differ by 0 or 1 here). A float quotient is at most 1.02f
 * exactly when x < (2 SD_C + 1) / 2^24, the midpoint (x can't equal it: d's
 * significand has no factor 2^24); on the x87 (RAT_REAL) the quotient is
 * compared unrounded, x <= 1.02f. Both are 64-bit integer products of the
 * significands. Any other value: same_depth. */
#define SD_C 0x828F5Cu /* 1.02f's significand (0x3F828F5C), the leading 1 set */
static inline int same_depthb(const float *a, const float *b, unsigned *div) {
  const uint32_t ua = w_bits(a), ub = w_bits(b);
  if (__builtin_expect(w_normal(ua) && w_normal(ub), 1)) {
    const uint32_t un = ua > ub ? ua : ub, ud = ua > ub ? ub : ua, d = un - ud;
    uint64_t n, m;
    if (d <= 0x28000u)
      return 1;
    if (d >= 0x53000u)
      return 0;
    n = (uint64_t)((un & 0x7FFFFFu) | 0x800000u) << ((un >> 23) - (ud >> 23));
    m = (ud & 0x7FFFFFu) | 0x800000u;
    if (RAT_REAL)
      return n << 23 <= m * SD_C;
    return n << 24 < m * (2 * SD_C + 1);
  }
  return same_depth(*a, *b, div);
}
static inline int under3999b(const float *a, const float *b) {
  const uint32_t ua = w_bits(a), ub = w_bits(b);
  if (__builtin_expect(w_normal(ua) && w_normal(ub), 1) &&
      (ua > ub ? ua - ub : ub - ua) < 0x00FE0000u)
    return 1;
  return under3999(*a, *b);
}

/* ------------------------------------------------------------ hand-overs (#189) */

/* key's hand-over in tab's frame gen, or (add) a free one for it (gen set,
 * nothing in it); NULL: none, or the probe is exhausted */
static Hk *hk_slot(Table *tb, uint32_t gen, uint32_t key, int add, unsigned *probes, Touch *t) {
  uint32_t h = hash(key) & (VC_HK - 1), p;
  for (p = 0; p < 8; p++, h = (h + 1) & (VC_HK - 1)) {
    Hk *const e = &tb->hk[h];
    ++*probes;
    touch(t, offsetof(Table, hk) + (size_t)h * sizeof(Hk), 8);
    if (e->gen != gen) {
      if (!add)
        return NULL;
      e->key = key;
      e->gen = gen;
      e->n = e->dead = e->placed = e->taint = e->low = 0;
      e->asrc = 0;
      return e;
    }
    if (e->key == key)
      return e;
  }
  return NULL;
}

/* A hand-over's source in rec's frame: its place on screen (pixels) and
 * depths w[], as a polygon using the key would be given them. A
 * projection's valid entry (its exact place, or the key's pixel centre for
 * different points on it, T_MULTI, whose depths each polygon picks from),
 * or, with no entry, another hand-over (a cut of a cut point; its place,
 * and its depths if it has any). With flat, a key with neither is a 2D
 * point at its pixel centre, without depths (the screen's corners of a
 * portal's face). Returns the depths' count (0: the place only), -1 not
 * usable; *exact: the place came from a projection. */
static int hk_src0(Rec *rec, int kind, const Sink *k, uint32_t key, float *x, float *y, float *w,
                   int flat, int *exact, int *taint, unsigned *cost, Touch *t) {
  Table *const tb = rec->tab;
  const int i = find(rec, kind, key, 0, &cost[VCC_REC_PROBES], t);
  const float kx = (short)(key & 0xFFFF) + 0.5f, ky = (short)(key >> 16) + 0.5f;
  unsigned n, j;
  *exact = 1;
  if (i >= 0) {
    const Entry *const s = &tb->s[i];
    lz_need(tb, k, i); /* #193 */
    n = T_N(s->tag);
    if (T_STATE(s->tag) != E_VALID || !n)
      return -1;
    touch(t, (size_t)i * sizeof(Entry) + offsetof(Entry, c), sizeof(Cand) * n);
    if (s->tag & T_MULTI) /* different points: drawn at the key, as the source is */
      *x = *y = 0;
    else
      cand_pos(tb, &s->c[0], x, y);
    for (j = 0; j < n; j++)
      w[j] = s->c[j].w;
  } else {
    const Hk *h = hk_slot(tb, rec->gen, key, 0, &cost[VCC_REC_PROBES], t);
    int gone;
    if (h && h->low)
      h = NULL; /* #209: a particle quad's corner: as if not there */
    gone = h && h->dead;
    if (h && (h->asrc || (!taint && h->taint)))
      h = NULL; /* #202: placed only from a merged place, or no place: as if not there */
    else if (h && !taint && h->placed > 1)
      gone = 1; /* #202: merged: as before, when two places left it unused */
    if (!h || gone) {
      if (!flat || h)
        return -1;
      *exact = 0; /* 2D */
      *x = *y = 0;
      n = 0;
    } else {
      n = h->n;
      *x = h->dx;
      *y = h->dy;
      if (taint) /* #202 (NULL: neither, above) */
        *taint |= h->placed > 1 || h->taint;
      for (j = 0; j < n; j++)
        w[j] = h->c[j].w;
    }
  }
  *x += kx;
  *y += ky;
  return (int)n;
}

static Ow *own_slot(Table *tb, uint32_t gen, uint32_t key, uint32_t anchor, int add,
                    unsigned *probes, Touch *t);
static int res_place(const Table *tab, const Entry *en, unsigned r, float *x, float *y, float *w,
                     int *alt, int *cl);
static inline int near8(float ax, float ay, float bx, float by);

/* #217: a 3D point's end by its own point under anchor (psx_vcache.h
 * VCD_OWN on VCD_PERSP; the world's pieces split on the last list name
 * their corners as they project them): that projection's own place on
 * screen (pixels; a clamped one's exact place, as a found clamped key is
 * drawn) and depths. Returns the depths' count, -1 none usable. */
static int log_point(Table *tb, const Sink *k, unsigned r, int ox, int oy, float *x, float *y,
                     float *w, Touch *t);
static int own_end(Rec *rec, const Sink *k, uint32_t key, uint32_t anchor, float *x, float *y,
                   float *w, unsigned *cost, Touch *t) {
  Table *const tb = rec->tab;
  const Ow *const o = own_slot(tb, rec->gen, key, anchor, 0, &cost[VCC_REC_PROBES], t);
  if (!o || !o->placed || o->dead || o->r >= ord_n(tb)) /* (#237: past the log too) */
    return -1;
  return log_point(tb, k, o->r, o->ox, o->oy, x, y, w, t);
}

/* #217 (own_end's, #229: and a moved corner's): log place r's own place on
 * screen (pixels), offset (ox, oy), and depths; -1 none usable */
static int log_point(Table *tb, const Sink *k, unsigned r, int ox, int oy, float *x, float *y,
                     float *w, Touch *t) {
  const Entry *en;
  float px, py, wv;
  int e, alt, cl, rk;
  unsigned m, n = 0;
  e = (int)LOG_E(ord_w(tb, r)); /* (#237) */
  if (e == (int)LOG_NONE) /* (#378: own_self counts places back, whatever is there) */
    return -1;
  en = &tb->s[e];
  lz_need(tb, k, e);
  touch(t, (size_t)e * sizeof(Entry) + offsetof(Entry, c), sizeof(Cand) * VC_CANDS);
  rk = res_place(tb, en, r, &px, &py, &wv, &alt, &cl);
  if (!rk)
    return -1;
  if (rk == 2) { /* candidate 0's point: the candidates there (resolve's) */
    for (m = 0; m < T_N(en->tag); m++) {
      const Cand *const cm = &en->c[m];
      if (cm->dy == FAR_MARK || en->c[0].dy == FAR_MARK) {
        float cx, cy;
        cand_pos(tb, cm, &cx, &cy);
        if (!near8(cx, cy, px, py))
          continue;
      } else if (cm->dx - en->c[0].dx > 32 || en->c[0].dx - cm->dx > 32 ||
                 cm->dy - en->c[0].dy > 32 || en->c[0].dy - cm->dy > 32)
        continue;
      w[n++] = cm->w;
    }
  } else {
    w[n++] = wv;
    if (alt)
      w[n++] = flt(wv * (1.0f / 16));
  }
  if (!n)
    return -1;
  *x = flt(px + ((short)(en->key & 0xFFFF) + 0.5f) + (float)ox);
  *y = flt(py + ((short)(en->key >> 16) + 0.5f) + (float)oy);
  return (int)n;
}

/* #229: (key, anchor)'s world point kept as its piece's own in tb's frame
 * gen, or (add) a free one for it */
static Sp *sp_slot(Table *tb, uint32_t gen, uint32_t key, uint32_t anchor, int add,
                   unsigned *probes, Touch *t) {
  uint32_t h = (key * 0x9E3779B1u ^ anchor * 0x85EBCA77u) >> 21 & (VC_SP - 1), pr;
  for (pr = 0; pr < 8; pr++, h = (h + 1) & (VC_SP - 1)) {
    Sp *const o = &tb->sp[h];
    ++*probes;
    touch(t, offsetof(Table, sp) + (size_t)h * sizeof(Sp), sizeof(Sp));
    if (o->gen != gen) {
      if (!add)
        return NULL;
      o->key = key;
      o->anchor = anchor;
      o->gen = gen;
      o->n = o->dead = o->placed = 0;
      return o;
    }
    if (o->key == key && o->anchor == anchor)
      return o;
  }
  return NULL;
}

/* #229: keep key's point under anchor (place dx, dy from its pixel centre,
 * depths w): a second, different one leaves neither; the same one adds its
 * depths. #242: pk, Spyro's clip point (counted apart) */
static void sp_put(Rec *rec, const Sink *k, uint32_t key, uint32_t anchor, float dx, float dy,
                   const float *w, unsigned n, unsigned r, Touch *t, int pk, int back) {
  Sp *const o = sp_slot(rec->tab, rec->gen, key, anchor, 1, &k->cost[VCC_REC_PROBES], t);
  unsigned i, j;
  if (!o) {
    if (pk)
      k->st->pk_full++;
    else
      k->st->sp_full++;
    return;
  }
  if (o->placed) {
    if (o->dead)
      return;
    if (!(o->dx - dx <= 0.125f && o->dx - dx >= -0.125f && o->dy - dy <= 0.125f &&
          o->dy - dy >= -0.125f)) {
      o->dead = 1;
      return;
    }
  } else {
    o->dx = dx;
    o->dy = dy;
    o->r = (uint16_t)r;
    o->back = (uint8_t)back;
    o->placed = 1;
    if (pk)
      k->st->pk_kept++;
    else
      k->st->sp_kept++;
  }
  for (i = 0; i < n; i++) {
    for (j = 0; j < o->n; j++)
      if (same_depth(o->w[j], w[i], &k->cost[VCC_REC_DIV]))
        break;
    if (j == o->n && o->n < VC_CANDS)
      o->w[o->n++] = w[i];
  }
}

/* #229: a split point's end by its piece's own point kept here (a split
 * point of the piece it was split from, or a corner the grid moved): its
 * place on screen (pixels) and depths; -1 none usable */
static int sp_end(Rec *rec, const Sink *k, uint32_t key, uint32_t anchor, float *x, float *y,
                  float *w, unsigned *cost, Touch *t) {
  const Sp *const o = sp_slot(rec->tab, rec->gen, key, anchor, 0, &cost[VCC_REC_PROBES], t);
  unsigned j;
  (void)k;
  if (!o || !o->placed || o->dead || !o->n)
    return -1;
  *x = flt(o->dx + ((short)(key & 0xFFFF) + 0.5f));
  *y = flt(o->dy + ((short)(key >> 16) + 0.5f));
  for (j = 0; j < o->n; j++)
    w[j] = o->w[j];
  return (int)o->n;
}

/* hk_src0 (above); #217: with own, an end it can't use (an ambiguous or
 * invalid key, or none with no hand-over) by its own point under anchor
 * (own_end), which taints what is made from it; #229: own 2, else by its
 * piece's own point kept apart (sp_end) */
static int hk_src(Rec *rec, int kind, const Sink *k, uint32_t key, float *x, float *y, float *w,
                  int flat, int *exact, int *taint, unsigned *cost, Touch *t, int own,
                  uint32_t anchor) {
  int n = hk_src0(rec, kind, k, key, x, y, w, flat, exact, taint, cost, t);
  if (n >= 0 || !own)
    return n;
  n = own_end(rec, k, key, anchor, x, y, w, cost, t);
  if (n <= 0 && own == 2)
    n = sp_end(rec, k, key, anchor, x, y, w, cost, t);
  if (n > 0) {
    *exact = 1;
    if (taint)
      *taint = 1;
  }
  return n > 0 ? n : -1;
}

/* The depths of a point the fraction f of the way from a to b (depths aw,
 * bw): each of a's with b's nearest (one scale), in 3D (persp) or on
 * screen (1/w linear); into w (count returned), and the nearest pair's in
 * *pa, *pb. */
static unsigned hk_pair(const float *aw, int na, const float *bw, int nb, float f, int persp,
                        float *w, float *pa, float *pb, unsigned *cost, int *wide) {
  float best = 4.0f;
  unsigned n = 0, j;
  int i, k;
  for (i = 0; i < na; i++) {
    float rb = 4.0f, wd;
    int jb = -1;
    for (k = 0; k < nb; k++)
      if (under4(aw[i], bw[k])) {
        const float r = ratio(aw[i], bw[k]);
        cost[VCC_REC_DIV]++;
        if (r < rb) {
          rb = r;
          jb = k;
        }
      }
    if (jb < 0)
      continue;
    if (persp)
      wd = flt((1.0f - f) * aw[i] + f * bw[jb]);
    else {
      wd = flt(1.0f / ((1.0f - f) / aw[i] + f / bw[jb]));
      cost[VCC_REC_DIV] += 3;
    }
    if (!(wd > 0))
      continue;
    for (j = 0; j < n; j++)
      if (same_depth(w[j], wd, &cost[VCC_REC_DIV]))
        break;
    if (j == n)
      w[n++] = wd;
    if (rb < best) {
      best = rb;
      *pa = aw[i];
      *pb = bw[jb];
    }
  }
  if (!n && wide && persp) {
    /* #229 (a split point kept as its piece's own only): no pair under 4
     * times apart, the nearest pair however far (a piece from near the
     * eye to far off: each end's one depth) */
    float bwd = 0;
    int ib = -1, kb = -1;
    for (i = 0; i < na; i++)
      for (k = 0; k < nb; k++) {
        const float r = ratio(aw[i], bw[k]);
        cost[VCC_REC_DIV]++;
        if (ib < 0 || r < bwd) {
          bwd = r;
          ib = i;
          kb = k;
        }
      }
    if (ib >= 0 && aw[ib] > 0 && bw[kb] > 0) {
      w[n++] = flt((1.0f - f) * aw[ib] + f * bw[kb]);
      *pa = aw[ib];
      *pb = bw[kb];
      *wide = 1;
    }
  }
  return n;
}

/* A hand-over's place (pixels from its key's pixel centre) and depths w
 * (*no of them) from its sources: 0, or -1 when no source is usable.
 * taint (#202) NULL: the sources as they were before #202 (a merged place
 * not usable, a place made from one not there); else any, and *taint set
 * when a merged place, or one made from it, was read. own (#217): a's and
 * b's own points, under q's corners numbered in how (psx_vcache.h
 * VCD_ENDS), for an end hk_src0 can't use; #229: own 2, else by its
 * piece's own point kept apart (sp_end), and a 3D point's ends paired
 * however far apart their depths are (*widep set when so; only for the
 * point kept as its piece's own, never for hk). */
static int hk_place(Rec *rec, int kind, const Sink *k, int how, uint32_t key, uint32_t a,
                    uint32_t b, int p, int q, int *taint, float *dxo, float *dyo, float *w,
                    unsigned *no, unsigned *cost, Touch *t, int own, int *widep) {
  const int form = how & 15, two = form == VCD_LERP || form == VCD_PERSP, cut = form == VCD_LERP;
  float ax, ay, bx = 0, by = 0, aw[VC_CANDS], bw[VC_CANDS], x, y, dx, dy;
  float lim = 1024, pa = 0, pb = 0;
  int na, nb = 0, ea, eb = 0, wide = 0;
  unsigned n = 0, i;
  na = hk_src(rec, kind, k, a, &ax, &ay, aw, cut, &ea, taint, cost, t, own,
              VCD_CORNER(q, VCD_ENDS_A(how)));
  if (na >= 0 && two)
    nb = hk_src(rec, kind, k, b, &bx, &by, bw, cut, &eb, taint, cost, t, own,
                VCD_CORNER(q, VCD_ENDS_B(how)));
  if (na < 0 || nb < 0 || (form == VCD_PERSP && (!na || !nb)))
    return -1;
  if (form == VCD_LERP) {
    /* where the side a-b crosses the line through keys p and q (the
     * portal's outline edge): each end exact where it has a projection */
    float ex0, ey0, ex1, ey1, ew[VC_CANDS], nx, ny, den, f;
    int e0, e1;
    if (hk_src(rec, kind, k, (uint32_t)p, &ex0, &ey0, ew, 1, &e0, taint, cost, t, 0, 0) < 0 ||
        hk_src(rec, kind, k, (uint32_t)q, &ex1, &ey1, ew, 1, &e1, taint, cost, t, 0, 0) < 0 ||
        !(ea | eb | e0 | e1))
      return -1; /* all four 2D: nothing to place exactly */
    nx = ey0 - ey1;
    ny = ex1 - ex0;
    den = nx * (bx - ax) + ny * (by - ay);
    if (!(den > 1e-6f || den < -1e-6f))
      return -1;
    f = (nx * (ex0 - ax) + ny * (ey0 - ay)) / den;
    cost[VCC_REC_DIV]++;
    x = ax + f * (bx - ax);
    y = ay + f * (by - ay);
    lim = 8; /* the PS1's cut is within a pixel or two of it */
    if (na && nb)
      n = hk_pair(aw, na, bw, nb, f, 0, w, &pa, &pb, cost, NULL);
  } else if (form == VCD_PERSP) {
    /* the 3D point f of the way: the place from the nearest pair (another
     * scale's pair gives the same) */
    const float f = (float)p * (1.0f / 4096);
    float ka, kb, r;
    n = hk_pair(aw, na, bw, nb, f, 1, w, &pa, &pb, cost, own == 2 ? &wide : NULL);
    if (!n)
      return -1;
    ka = (1.0f - f) * pa;
    kb = f * pb;
    r = 1.0f / (ka + kb);
    cost[VCC_REC_DIV]++;
    x = (ax * ka + bx * kb) * r;
    y = (ay * ka + by * kb) * r;
    /* #217: ends named by their projections: a clamped end's exact place
     * may lie far off the screen, and so may the 3D point, far from the
     * PS1's key */
    if (own)
      lim = 16384;
  } else { /* one point: its depths, its place (and the offset) */
    x = ax + (form == VCD_OFFSET ? (float)p : 0.0f);
    y = ay + (form == VCD_OFFSET ? (float)q : 0.0f);
    for (i = 0; i < (unsigned)na; i++)
      w[n++] = aw[i];
  }
  dx = flt(x - ((short)(key & 0xFFFF) + 0.5f));
  dy = flt(y - ((short)(key >> 16) + 0.5f));
  if (!(dx < lim && dx > -lim && dy < lim && dy > -lim)) /* not this key's point */
    return -1;
  *dxo = dx;
  *dyo = dy;
  *no = n;
  if (widep)
    *widep = wide;
  return 0;
}

/* #242: Spyro's clip point (VCD_KEEP) where hk_place's sources give none:
 * an end hk_src0 can't use (two of his vertices on one key) at its own
 * projection, named under VCD_PETE_V(its index, in how's VCD_PETE_ENDS);
 * the 3D point p / 4096 of the way, as hk_place's. 0, or -1 none usable */
static int pk_place(Rec *rec, int kind, const Sink *k, int how, uint32_t key, uint32_t a,
                    uint32_t b, int p, float *dxo, float *dyo, float *w, unsigned *no,
                    unsigned *cost, Touch *t) {
  const float f = (float)p * (1.0f / 4096);
  float ax, ay, bx = 0, by = 0, aw[VC_CANDS], bw[VC_CANDS], pa = 0, pb = 0, ka, kb, r, dx, dy;
  int na, nb = -1, ea, eb, taint = 0;
  unsigned n;
  na = hk_src(rec, kind, k, a, &ax, &ay, aw, 0, &ea, &taint, cost, t, 1,
              VCD_PETE_V(VCD_PETE_ENDS_A(how)));
  if (na > 0)
    nb = hk_src(rec, kind, k, b, &bx, &by, bw, 0, &eb, &taint, cost, t, 1,
                VCD_PETE_V(VCD_PETE_ENDS_B(how)));
  if (na <= 0 || nb <= 0)
    return -1;
  n = hk_pair(aw, na, bw, nb, f, 1, w, &pa, &pb, cost, NULL);
  if (!n)
    return -1;
  ka = (1.0f - f) * pa;
  kb = f * pb;
  r = 1.0f / (ka + kb);
  cost[VCC_REC_DIV]++;
  dx = flt((ax * ka + bx * kb) * r - ((short)(key & 0xFFFF) + 0.5f));
  dy = flt((ay * ka + by * kb) * r - ((short)(key >> 16) + 0.5f));
  if (!(dx < 1024 && dx > -1024 && dy < 1024 && dy > -1024))
    return -1;
  *dxo = dx;
  *dyo = dy;
  *no = n;
  return 0;
}

/* #215: a cut placed at its own fraction (psx_vcache.h VCD_T), kept in the
 * frame's fr, apart from the hand-overs (hk). The PS1 cuts a portal sky
 * triangle's side where it crosses the portal outline's edge, from integer
 * ends. Where the cut through the exact edge's line leaves the key with no
 * place, the side's own fraction still gives one. Tagged on host route P,
 * those keys were:
 *  - the cut far from its key (8 to 64 pixels, half of them past the side's
 *    ends): the outline is an arc of edges a few pixels long, nearly in
 *    line, so a cut on one edge's line just past its end is still inside
 *    the next, and the exact ends' line, extended, runs pixels away from
 *    the integer one;
 *  - the side's outer end an ambiguous key (sky sectors' copies of a
 *    border vertex, a fraction of a pixel apart);
 *  - two cuts at one key more than HK_MERGE apart.
 * t of the way between the side's exact ends is on the side the
 * neighbouring sky triangles draw, within a pixel or so of the PS1's cut
 * (the ends are each within half a pixel of their keys), and needs no edge.
 * So that every polygon found before stays as it was, such a place is no
 * source for a hand-over (hk_src never reads fr), is made only where the
 * hand-overs leave the key with none, and a polygon takes it only for a
 * vertex nothing else finds (psx_vcache_poly). */

#define FR_NEAR 256 /* the log places an ambiguous end is looked for in: a sector's (resolve's VC_NEAR) */

/* key's place in tab's frame gen, or (add) a free one for it */
static Hk *fr_slot(Table *tb, uint32_t gen, uint32_t key, int add, unsigned *probes, Touch *t) {
  uint32_t h = hash(key) & (VC_FR - 1), p;
  for (p = 0; p < 8; p++, h = (h + 1) & (VC_FR - 1)) {
    Hk *const e = &tb->fr[h];
    ++*probes;
    touch(t, offsetof(Table, fr) + (size_t)h * sizeof(Hk), 8);
    if (e->gen != gen) {
      if (!add)
        return NULL;
      e->key = key;
      e->gen = gen;
      e->n = e->dead = e->placed = e->taint = e->low = 0;
      e->asrc = 0;
      return e;
    }
    if (e->key == key)
      return e;
  }
  return NULL;
}

static int res_place(const Table *tab, const Entry *en, unsigned r, float *x, float *y, float *w,
                     int *alt, int *cl);

/* A cut's end in rec's frame: its place on screen (pixels) and depths, as
 * the walk would draw the key. A valid entry (as hk_src); an ambiguous
 * key's last projection in the frame's order (the sky's clipper cuts a
 * sector's triangles right after projecting its vertices, so the last
 * projection under the key is this sector's own); with no entry, the
 * hand-over the walk takes for the key, else this frame's fr place, else
 * (#230) its fallback place (*alt set).
 * Returns the depths' count, 0 or less: not usable. */
static int fr_src(Rec *rec, int kind, const Sink *k, uint32_t key, float *x, float *y, float *w,
                  unsigned *cost, Touch *t, int *alt) {
  Table *const tb = rec->tab;
  const int i = find(rec, kind, key, 0, &cost[VCC_REC_PROBES], t);
  unsigned n = 0, j;
  if (i >= 0) {
    const Entry *const s = &tb->s[i];
    lz_need(tb, k, i);
    n = T_N(s->tag);
    touch(t, (size_t)i * sizeof(Entry) + offsetof(Entry, c), sizeof(Cand) * (n ? n : 1));
    if (T_STATE(s->tag) == E_VALID && n) {
      if (s->tag & T_MULTI)
        *x = *y = 0;
      else
        cand_pos(tb, &s->c[0], x, y);
      for (j = 0; j < n; j++)
        w[j] = s->c[j].w;
    } else if (T_STATE(s->tag) == E_AMBIGUOUS && tb->nlog && tb->nlog < VC_LOG) {
      const unsigned lo = tb->nlog > FR_NEAR ? tb->nlog - FR_NEAR : 0;
      unsigned r = tb->nlog;
      float wv;
      int alt, cl;
      while (r > lo && LOG_E(VC_LOG_LD(tb, --r)) != (unsigned)i)
        ;
      cost[VCC_REC_LINES] += (tb->nlog - r) / 16 + 1; /* a model: the log read backwards */
      if (LOG_E(VC_LOG_LD(tb, r)) != (unsigned)i || !res_place(tb, s, r, x, y, &wv, &alt, &cl) || cl)
        return -1;
      if (wv > 0) { /* its own answer */
        n = 0;
        w[n++] = wv;
        if (alt)
          w[n++] = flt(wv * (1.0f / 16));
      } else /* the first projection's point: at its candidates' depths */
        for (j = 0; j < n; j++)
          w[j] = s->c[j].w;
    } else
      return -1;
  } else {
    const Hk *h = hk_slot(tb, rec->gen, key, 0, &cost[VCC_REC_PROBES], t);
    if (!h || h->dead || !h->placed) /* the walk's next look (psx_vcache_poly) */
      h = fr_slot(tb, rec->gen, key, 0, &cost[VCC_REC_PROBES], t);
    if (!h || h->dead || !h->placed || h->asrc || h->low || !h->n) {
      /* #230: else its fallback place (fa_put), which makes what is made
       * from it a fallback too */
      h = fr_slot(tb, rec->gen, FR_ALT(key), 0, &cost[VCC_REC_PROBES], t);
      if (!h || !h->placed || !h->n)
        return -1;
      *alt = 1;
    }
    n = h->n;
    *x = h->dx;
    *y = h->dy;
    for (j = 0; j < n; j++)
      w[j] = h->c[j].w;
  }
  *x += (short)(key & 0xFFFF) + 0.5f;
  *y += (short)(key >> 16) + 0.5f;
  return (int)n;
}

/* #230: a cut's fallback place, in fr under FR_ALT(key), apart from its
 * fr place: the walk takes it only where hk and fr give the key none, for
 * the same polygons as an fr place (psx_vcache_poly). Tagged on host
 * routes P, Pf, S and the 60 Hz stone60 route, the portal sky's vertices
 * that D213 left were:
 *  - a cut of a cut on one pixel: a triangle cut on one outline edge is cut
 *    again on the next, a fraction of a pixel from the first cut, whose
 *    point is the side's end. The PS1 draws both at one integer point, but
 *    the second's exact place (the next edge's line, nearly along the side)
 *    lies pixels from the first's, so hk drops both, and the second's own
 *    fraction has no end: that end is the key hk has just dropped. So the
 *    place hk held is the key's fallback (fa_seed, derive_hand), and the
 *    cut's own fraction from it is too;
 *  - a cut whose end is such a key (its fraction made from the fallback);
 *  - two cuts' own fractions more than HK_MERGE apart, on sides from a
 *    far sky vertex (the fraction's error grows with the side): fr drops
 *    both, as before, and the fallback keeps the one nearer the key's
 *    pixel, since the PS1 rounded each to that pixel;
 *  - ends whose depths are 4 times apart or more: the nearest pair; and a
 *    cut hk placed with no depths so is a fallback end at hk's place with
 *    the nearest pair's depth (derive_hand), for a cut made from it.
 * Every place hk and fr held before stays as it was: the fallback is no
 * hand-over's source, fr's own places are made exactly as before, and the
 * walk reads it only for a vertex they leave with none. Two places at one
 * key: the same point (depths added), within HK_MERGE their mean, else the
 * one nearer the key's pixel centre (never neither). */
static void fa_put(Rec *rec, VCacheStats *st, uint32_t key, float dx, float dy, const float *w,
                   unsigned n, unsigned *cost, Touch *t) {
  Hk *const h = fr_slot(rec->tab, rec->gen, FR_ALT(key), 1, &cost[VCC_REC_PROBES], t);
  unsigned i, j;
  if (!h) {
    st->hk_full++;
    return;
  }
  touch(t, offsetof(Table, fr) + (size_t)(h - rec->tab->fr) * sizeof(Hk), sizeof(Hk));
  if (h->placed && !(h->dx - dx <= 0.125f && h->dx - dx >= -0.125f && h->dy - dy <= 0.125f &&
                     h->dy - dy >= -0.125f)) {
    if (h->placed < 255 && h->dx - dx <= HK_MERGE && dx - h->dx <= HK_MERGE &&
        h->dy - dy <= HK_MERGE && dy - h->dy <= HK_MERGE) {
      h->sx += dx;
      h->sy += dy;
      h->placed++;
      h->dx = flt(h->sx / h->placed);
      h->dy = flt(h->sy / h->placed);
      cost[VCC_REC_DIV] += 2;
    } else if (dx * dx + dy * dy < h->dx * h->dx + h->dy * h->dy)
      h->placed = h->n = 0; /* the nearer: this one, alone */
    else
      return;
  }
  if (!h->placed) {
    h->dx = h->sx = dx;
    h->dy = h->sy = dy;
    h->who = VCD_SKY_CLIP;
    h->placed = 1;
    h->n = 0;
  }
  for (i = 0; i < n; i++) {
    for (j = 0; j < h->n; j++)
      if (same_depth(h->c[j].w, w[i], &cost[VCC_REC_DIV]))
        break;
    if (j == h->n && h->n < VC_CANDS) {
      h->c[h->n].dx = h->c[h->n].dy = 0;
      h->c[h->n++].w = w[i];
    }
  }
  st->fa_kept++;
}

/* A VCD_LERP cut at its own fraction t / 4096 from a to b, into rec's fr
 * (derive_hand, where the hand-overs leave key with no place): both ends
 * need depths; the depth there is 1/w's on screen (hk_pair). Two places at
 * one key: as hand-overs, the same point (depths added), within HK_MERGE
 * their mean, else neither. #230: a place made from an end's fallback, or
 * with no depth pair under 4 times apart, or that fr drops, goes to the
 * key's fallback instead (fa_put); at (not NULL): hk placed the key with no
 * depths, at that place: its depths, at it, go to the fallback only. */
static void frac_hand(int kind, const Sink *k, unsigned who, uint32_t key, uint32_t a, uint32_t b,
                      int tf, const float *at) {
  unsigned *const cost = k->cost;
  Rec *const rec = &s_rec[kind];
  VCacheStats *const st = k->st;
  float ax, ay, bx, by, aw[VC_CANDS], bw[VC_CANDS], w[VC_CANDS], pa = 0, pb = 0, f, dx, dy;
  int na, nb;
  unsigned n, i, j;
  Touch t = TOUCH0;
  Hk *h;
  int alt = 0; /* #230 */
  na = fr_src(rec, kind, k, a, &ax, &ay, aw, cost, &t, &alt);
  nb = na > 0 ? fr_src(rec, kind, k, b, &bx, &by, bw, cost, &t, &alt) : 0;
  if (na <= 0 || nb <= 0)
    goto nosrc;
  f = (float)tf * (1.0f / 4096);
  n = hk_pair(aw, na, bw, nb, f, 0, w, &pa, &pb, cost, NULL);
  dx = flt(flt(ax + f * (bx - ax)) - ((short)(key & 0xFFFF) + 0.5f));
  dy = flt(flt(ay + f * (by - ay)) - ((short)(key >> 16) + 0.5f));
  if (at) { /* #230 */
    dx = at[0];
    dy = at[1];
    alt = 1;
  }
  if (!(dx < 8 && dx > -8 && dy < 8 && dy > -8))
    goto nosrc;
  if (!n) {
    /* #230: ends 4 times apart or more: the nearest pair, as a fallback */
    float bd = 0;
    int ib = -1, jb = -1, ii, jj;
    for (ii = 0; ii < na; ii++)
      for (jj = 0; jj < nb; jj++)
        if (aw[ii] > 0 && bw[jj] > 0) {
          const float r = ratio(aw[ii], bw[jj]);
          cost[VCC_REC_DIV]++;
          if (ib < 0 || r < bd)
            bd = r, ib = ii, jb = jj;
        }
    if (ib < 0)
      goto nosrc;
    w[0] = flt(1.0f / ((1.0f - f) / aw[ib] + f / bw[jb]));
    cost[VCC_REC_DIV] += 3;
    if (!(w[0] > 0))
      goto nosrc;
    n = 1;
    alt = 1;
  }
  if (alt) { /* #230 */
    fa_put(rec, st, key, dx, dy, w, n, cost, &t);
    goto out;
  }
  h = fr_slot(rec->tab, rec->gen, key, 1, &cost[VCC_REC_PROBES], &t);
  if (!h) {
    st->hk_full++;
    goto out;
  }
  touch(&t, offsetof(Table, fr) + (size_t)(h - rec->tab->fr) * sizeof(Hk), sizeof(Hk));
  if (h->dead) {
    fa_put(rec, st, key, dx, dy, w, n, cost, &t); /* #230 */
    goto out;
  }
  if (h->placed) {
    if (!(h->dx - dx <= 0.125f && h->dx - dx >= -0.125f && h->dy - dy <= 0.125f &&
          h->dy - dy >= -0.125f)) {
      if (h->placed < 255 && h->dx - dx <= HK_MERGE && dx - h->dx <= HK_MERGE &&
          h->dy - dy <= HK_MERGE && dy - h->dy <= HK_MERGE) {
        h->sx += dx;
        h->sy += dy;
        h->placed++;
        h->dx = flt(h->sx / h->placed);
        h->dy = flt(h->sy / h->placed);
        cost[VCC_REC_DIV] += 2;
      } else {
        /* #230: both into the fallback, which keeps the nearer */
        float hw[VC_CANDS];
        for (i = 0; i < h->n; i++)
          hw[i] = h->c[i].w;
        h->dead = 1;
        fa_put(rec, st, key, h->dx, h->dy, hw, h->n, cost, &t);
        fa_put(rec, st, key, dx, dy, w, n, cost, &t);
        goto out;
      }
    }
  } else {
    h->dx = h->sx = dx;
    h->dy = h->sy = dy;
    h->who = (uint8_t)who;
    h->placed = 1;
  }
  for (i = 0; i < n; i++) {
    for (j = 0; j < h->n; j++)
      if (same_depth(h->c[j].w, w[i], &cost[VCC_REC_DIV]))
        break;
    if (j == h->n && h->n < VC_CANDS) {
      h->c[h->n].dx = h->c[h->n].dy = 0;
      h->c[h->n++].w = w[i];
    }
  }
  st->fr_kept++;
  goto out;
nosrc:
  st->fr_nosrc += (unsigned)!at;
out:
  cost[VCC_REC_LINES] += t.n;
}

/* ------------------------------------------------------------ own points (#216) */

/* A glow's or moby shadow's own point (psx_vcache.h VCD_OWN, VCD_SELF).
 * Tagged on host routes S, P and Pf (both draws), the glows' and shadows'
 * vertices left with no entry were:
 *  - a rim or nudged corner whose key another hand-over placed differently,
 *    so neither was kept: a portal sky cut at a glow's rim pixel, or two
 *    mobys' shadow corners nudged onto one pixel;
 *  - a rim or corner whose source key is ambiguous, where #202's
 *    resolution from the frame's order finds no depth (too many under the
 *    key, or 4 times apart);
 *  - a glow behind the eye: its centre's projection is invalid (SZ3 0, the
 *    PS1's place clamped to the screen's limit), so nothing could find it.
 * Each is one point the renderer made from a projection it had just made.
 * So it names that projection by its place in the frame's order (the
 * fan's centre's, a shadow's corner's), and the point is kept under its
 * key and its polygon's first vertex's (the centre, the walk's anchor):
 * another renderer's point, or another moby's, at its pixel is under
 * another anchor. */

/* (key, anchor)'s own point in tab's frame gen, or (add) a free one for it */
static Ow *own_slot(Table *tb, uint32_t gen, uint32_t key, uint32_t anchor, int add,
                    unsigned *probes, Touch *t) {
  uint32_t h = (key * 0x9E3779B1u ^ anchor * 0x85EBCA77u) >> 21 & (VC_OW - 1), pr;
  for (pr = 0; pr < 8; pr++, h = (h + 1) & (VC_OW - 1)) {
    Ow *const o = &tb->ow[h];
    ++*probes;
    touch(t, offsetof(Table, ow) + (size_t)h * sizeof(Ow), sizeof(Ow));
    if (o->gen != gen) {
      if (!add)
        return NULL;
      o->key = key;
      o->anchor = anchor;
      o->gen = gen;
      o->dead = o->placed = 0;
      return o;
    }
    if (o->key == key && o->anchor == anchor)
      return o;
  }
  return NULL;
}

/* key's own point under anchor: from projection r (its place in the
 * frame's order), offset (ox, oy) pixels from it; a second, different one
 * leaves the key with neither. #242: one own_corner gave (placed 2) is as if
 * not there */
static void own_put(int kind, const Sink *k, uint32_t key, uint32_t anchor, unsigned r, int ox,
                    int oy, Touch *t) {
  Rec *const rec = &s_rec[kind];
  Ow *const o = own_slot(rec->tab, rec->gen, key, anchor, 1, &k->cost[VCC_REC_PROBES], t);
  if (!o) {
    k->st->own_full++;
    return;
  }
  if (o->placed == 1) {
    if (o->r != r || o->ox != ox || o->oy != oy)
      o->dead = 1;
    return;
  }
  o->dead = 0;
  o->r = (uint16_t)r;
  o->ox = ox;
  o->oy = oy;
  o->placed = 1;
  k->st->own_kept++;
}

/* The projection a's point comes from under anchor: its own point's (and
 * offset), else a's last projection in the frame's order (the renderer's
 * own, made just before); 0, or -1 when none is usable */
static int own_src(int kind, const Sink *k, uint32_t a, uint32_t anchor, unsigned *r, int *ox,
                   int *oy, Touch *t) {
  Rec *const rec = &s_rec[kind];
  Table *const tb = rec->tab;
  const Ow *const o = own_slot(tb, rec->gen, a, anchor, 0, &k->cost[VCC_REC_PROBES], t);
  int i;
  unsigned q, lo;
  if (o && o->placed == 1) { /* (#242: not own_corner's) */
    if (o->dead)
      return -1;
    *r = o->r;
    *ox = o->ox;
    *oy = o->oy;
    return 0;
  }
  i = find(rec, kind, a, 0, &k->cost[VCC_REC_PROBES], t);
  if (i < 0 || !ord_n(tb)) /* (#237: the order past the log too) */
    return -1;
  lo = ord_n(tb) > FR_NEAR ? ord_n(tb) - FR_NEAR : 0;
  for (q = ord_n(tb); q > lo;)
    if (LOG_E(ord_w(tb, --q)) == (unsigned)i) {
      k->cost[VCC_REC_LINES] += (ord_n(tb) - q) / 16 + 1; /* a model: the log read backwards */
      *r = q;
      *ox = *oy = 0;
      return 0;
    }
  return -1;
}

/* #242: a nudged corner's own point from own_corner (placed 2): kept apart
 * from every other, so every own point kept before is as it was: it gives
 * way to any other own point under key and anchor (own_put replaces it, and
 * it is never put where one is), two different ones leave neither, and no
 * hand-over's source (own_src) nor a found vertex (the walk) reads it */
static void own_put2(int kind, const Sink *k, uint32_t key, uint32_t anchor, unsigned r, Touch *t) {
  Rec *const rec = &s_rec[kind];
  Ow *const o = own_slot(rec->tab, rec->gen, key, anchor, 1, &k->cost[VCC_REC_PROBES], t);
  if (!o) {
    k->st->own_full++;
    return;
  }
  if (o->placed) {
    if (o->placed == 2 && o->r != r)
      o->dead = 1;
    return;
  }
  o->r = (uint16_t)r;
  o->ox = o->oy = 0;
  o->placed = 2;
  k->st->own_corner++;
}

/* #242: a's own point under anchor dead (two different points), and the
 * projection q - 1 back a's: that one's place in the frame's order (*r) */
static int own_corner(int kind, const Sink *k, uint32_t a, uint32_t anchor, unsigned q, unsigned *r,
                      Touch *t) {
  Rec *const rec = &s_rec[kind];
  Table *const tb = rec->tab;
  const Ow *const o = own_slot(tb, rec->gen, a, anchor, 0, &k->cost[VCC_REC_PROBES], t);
  int i;
  if (!o || o->placed != 1 || !o->dead || q > ord_n(tb)) /* (#237: past the log too) */
    return 0;
  i = find(rec, kind, a, 0, &k->cost[VCC_REC_PROBES], t);
  if (i < 0 || LOG_E(ord_w(tb, ord_n(tb) - q)) != (unsigned)i)
    return 0;
  *r = ord_n(tb) - q;
  return 1;
}

/* #386: a grid's corner was moved onto key: its bit, for the walk's first look (grid_named) */
static void gk_note(Table *tb, uint32_t gen, uint32_t key, int kind) {
  const unsigned b = gk_bit(key);
  if (tb->gk_gen != gen) {
    memset(tb->gk, 0, sizeof tb->gk);
    tb->gk_gen = gen;
  }
  tb->gk[b / 32] |= 1u << b % 32;
  __atomic_fetch_add(&g_vc_grid_stats[kind].named, 1, __ATOMIC_RELAXED);
}

/* VCD_SELF: key is the projection made p back (0: the last), by its place
 * in the frame's order. #229: world (a world piece's corner) where that
 * projection is not key's (the grid moved the point after it: no entry at
 * key, or another point's), its place and depths are kept as the piece's
 * own (Sp), apart from the own points, which stay as they were */
static void own_self(int kind, const Sink *k, uint32_t key, uint32_t anchor, int p, int world) {
  Rec *const rec = &s_rec[kind];
  Table *const tb = rec->tab;
  Touch t = TOUCH0;
  const int i = find(rec, kind, key, 0, &k->cost[VCC_REC_PROBES], &t);
  const unsigned no = ord_n(tb); /* #237: the order past the log too */
  if (i >= 0 && p >= 0 && (unsigned)p < no && LOG_E(ord_w(tb, no - 1u - (unsigned)p)) == (unsigned)i)
    own_put(kind, k, key, anchor, no - 1u - (unsigned)p, 0, 0, &t);
  else {
    /* #226: counted with no source only where it isn't kept as a moved
     * corner instead (sp_moved): before, those were 99% of own_nosrc */
    int moved = 0;
    if (world && p >= 0 && (unsigned)p < no && !tb->nlost) { /* (#237: was nlog < VC_LOG) */
      float x, y, w[VC_CANDS], dx, dy;
      const int n = log_point(tb, k, no - 1u - (unsigned)p, 0, 0, &x, &y, w, &t);
      dx = flt(x - ((short)(key & 0xFFFF) + 0.5f));
      dy = flt(y - ((short)(key >> 16) + 0.5f));
      if (n > 0 && dx < 1024 && dx > -1024 && dy < 1024 && dy > -1024) {
        sp_put(rec, k, key, anchor, dx, dy, w, (unsigned)n, no - 1u - (unsigned)p, &t, 0, p & 31);
        if (__builtin_expect(g_vc_grid, 0) && anchor == VCD_MOVED)
          gk_note(tb, rec->gen, key, kind);
        k->st->sp_moved++;
        moved = 1;
      }
    }
    /* #378: a moved corner's own projection has no entry: its key names no single
     * place, whatever else was moved onto it (moved_place) */
    if (!moved && anchor == VCD_MOVED && __builtin_expect(tb->ndrop != 0, 0) && !VH_MUTANT(50))
      drop_note(tb, key);
    k->st->own_nosrc += (unsigned)!moved;
  }
  k->cost[VCC_REC_LINES] += t.n;
}

/* VCD_OWN with an alias or offset: its source's own point, offset. #242:
 * an alias with q non-zero (a moby shadow's nudged corner) whose source's own
 * point is dead (two of its shadow's corners on one key) is the projection
 * q - 1 back, where that projection is the source key's */
static void own_hand(int kind, const Sink *k, int form, uint32_t key, uint32_t a, uint32_t anchor,
                     int p, int q) {
  Touch t = TOUCH0;
  unsigned r;
  int ox, oy;
  if ((form == VCD_ALIAS || form == VCD_OFFSET) &&
      own_src(kind, k, a, anchor, &r, &ox, &oy, &t) == 0)
    own_put(kind, k, key, anchor, r, ox + (form == VCD_OFFSET ? p : 0),
            oy + (form == VCD_OFFSET ? q : 0), &t);
  else if (form == VCD_ALIAS && q > 0 && own_corner(kind, k, a, anchor, (unsigned)q, &r, &t))
    own_put2(kind, k, key, anchor, r, &t);
  else
    k->st->own_nosrc++;
  k->cost[VCC_REC_LINES] += t.n;
}

/* #217: VCD_SELF with VCD_OWN: key's own point under anchor old, if it
 * has one, is its own point under anchor too (a piece the world's last
 * list split again names the corners it keeps by its own first vertex).
 * #229: else (and always for a split point: split) its world point kept
 * under old (Sp), under anchor too */
static void own_move(int kind, const Sink *k, uint32_t key, uint32_t anchor, uint32_t old,
                     int split) {
  Rec *const rec = &s_rec[kind];
  Touch t = TOUCH0;
  const Ow *const o =
      split ? NULL : own_slot(rec->tab, rec->gen, key, old, 0, &k->cost[VCC_REC_PROBES], &t);
  if (o && o->placed) {
    if (!o->dead)
      own_put(kind, k, key, anchor, o->r, o->ox, o->oy, &t);
  } else {
    const Sp *const sp = sp_slot(rec->tab, rec->gen, key, old, 0, &k->cost[VCC_REC_PROBES], &t);
    if (sp && sp->placed && !sp->dead)
      sp_put(rec, k, key, anchor, sp->dx, sp->dy, sp->w, sp->n, sp->r, &t, 0, 0);
  }
  k->cost[VCC_REC_LINES] += t.n;
}

/* #217: a world split point's end with no projection: its key's only
 * projections invalid (behind the eye: the GTE's SXY is the screen's limit,
 * and there is no depth), or its own point's projection invalid, or itself
 * a split point with no projection (below) */
static int end_noproj(Rec *rec, int kind, const Sink *k, uint32_t key, uint32_t anchor,
                      unsigned *cost, Touch *t) {
  Table *const tb = rec->tab;
  const int i = find(rec, kind, key, 0, &cost[VCC_REC_PROBES], t);
  const Ow *o;
  if (i < 0) {
    const Hk *const h = hk_slot(tb, rec->gen, key, 0, &cost[VCC_REC_PROBES], t);
    return h && HK_NOPROJ(h);
  }
  lz_need(tb, k, i);
  if (T_STATE(tb->s[i].tag) == E_INVALID)
    return 1;
  o = own_slot(tb, rec->gen, key, anchor, 0, &cost[VCC_REC_PROBES], t);
  if (o && o->placed && !o->dead && o->r < ord_n(tb)) { /* (#237: past the log too) */
    const int e = (int)LOG_E(ord_w(tb, o->r));
    float x, y, w;
    int alt, cl;
    lz_need(tb, k, e);
    return !res_place(tb, &tb->s[e], o->r, &x, &y, &w, &alt, &cl);
  }
  return 0;
}

/* #217: a 3D point placed from its ends' own points (derive_hand): counted,
 * and tainted */
static inline int own_taken(VCacheStats *st, int *taint) {
  st->hk_own++;
  *taint = 1;
  return 1;
}

/* #310: (key, anchor)'s name or kept vertex in tb's frame gen (VCD_NAMED),
 * or (add) a free place for it: own_slot's, in nm.
 * #331: the probe runs to a free place (nm full only with all VC_NM taken),
 * from a home in the whole table (the hash's top VC_NM_BITS; >> 21 gave 11
 * bits, the lower half's homes only). A moby's names' anchors hold its
 * record's address (moby_hand.c MOBY_NAME): the presenter's records are in
 * its work area (render_ctx.c g_pres_work, .bss), so their homes move with
 * the build's layout, and with a run of 8 probes which names found no place
 * moved with them (route Si: 10 to 14 not kept, polygons 14,963,464 and
 * 14,975,777). Linear probing to a free place finds a name wherever it
 * went, so which are kept no longer depends on where their homes lie */
static Ow *nm_slot(Table *tb, uint32_t gen, uint32_t key, uint32_t anchor, int add,
                   unsigned *probes, Touch *t) {
  uint32_t h = (key * 0x9E3779B1u ^ anchor * 0x85EBCA77u) >> (32 - VC_NM_BITS), pr;
  for (pr = 0; pr < VC_NM; pr++, h = (h + 1) & (VC_NM - 1)) {
    Ow *const o = &tb->nm[h];
    ++*probes;
    touch(t, offsetof(Table, nm) + (size_t)h * sizeof(Ow), sizeof(Ow));
    if (o->gen != gen) {
      if (!add)
        return NULL;
      o->key = key;
      o->anchor = anchor;
      o->gen = gen;
      o->dead = o->placed = 0;
      o->ox = o->oy = 0;
      return o;
    }
    if (o->key == key && o->anchor == anchor)
      return o;
  }
  return NULL;
}

/* #310: projection r (its place in the frame's order) under (key, anchor);
 * a second, different one leaves neither, unless both lie within NM_NEAR
 * pixels (a far moby's neighbouring vertices piled onto one key, in two faces
 * whose keys are all the same: the anchor can't tell them apart), when the
 * first stays */
static void nm_put(int kind, const Sink *k, uint32_t key, uint32_t anchor, unsigned r, Touch *t) {
  Rec *const rec = &s_rec[kind];
  Table *const tb = rec->tab;
  Ow *const o = nm_slot(tb, rec->gen, key, anchor, 1, &k->cost[VCC_REC_PROBES], t);
  if (!o) {
    NM_ADD(kind, NM_FULL, 1);
    return;
  }
  if (o->placed) {
    if (o->r != r && !o->dead) {
      float x0, y0, x1, y1, w[VC_CANDS];
      if (log_point(tb, k, o->r, 0, 0, &x0, &y0, w, t) > 0 &&
          log_point(tb, k, r, 0, 0, &x1, &y1, w, t) > 0 && x0 - x1 <= NM_NEAR &&
          x1 - x0 <= NM_NEAR && y0 - y1 <= NM_NEAR && y1 - y0 <= NM_NEAR)
        NM_ADD(kind, NM_MERGED, 1);
      else
        o->dead = 1;
    }
    return;
  }
  o->r = (uint16_t)r;
  o->placed = 1;
}

/* #310: a VCD_NAMED call (above): a name (b) for the projection p back
 * (0: the frame's last), key's; or (VCD_KEEP) a drawn vertex at key kept
 * under q at the projection its name b names */
static void nm_hand(int kind, const Sink *k, int how, uint32_t key, uint32_t b, int p, int q) {
  Rec *const rec = &s_rec[kind];
  Table *const tb = rec->tab;
  Touch t = TOUCH0;
  if (!(how & VCD_KEEP)) {
    const int i = find(rec, kind, key, 0, &k->cost[VCC_REC_PROBES], &t);
    const unsigned no = ord_n(tb); /* (#237: the order past the log too) */
    if (i >= 0 && p >= 0 && (unsigned)p < no && !tb->nlost &&
        LOG_E(ord_w(tb, no - 1u - (unsigned)p)) == (unsigned)i) {
      nm_put(kind, k, key, b, no - 1u - (unsigned)p, &t);
      NM_ADD(kind, NM_NAMED, 1);
    } else
      NM_ADD(kind, NM_NOSRC, 1);
  } else {
    const Ow *const o = nm_slot(tb, rec->gen, key, b, 0, &k->cost[VCC_REC_PROBES], &t);
    if (o && o->placed && !o->dead) {
      nm_put(kind, k, key, (uint32_t)q, o->r, &t);
      NM_ADD(kind, NM_KEPT, 1);
    } else
      NM_ADD(kind, NM_NONAME, 1);
  }
  k->cost[VCC_REC_LINES] += t.n;
}

/* One hand-over (psx_vcache.h PSX_VC_DERIVE) into rec's frame */
static void derive_hand(int kind, const Sink *k, int how, uint32_t key, uint32_t a, uint32_t b,
                        int p, int q) {
  unsigned *const cost = k->cost;
  Rec *const rec = &s_rec[kind];
  VCacheStats *const st = k->st;
  const int form = how & 15;
  const unsigned who = ((unsigned)how >> 4 & 15) < VCD_WHO_N ? (unsigned)how >> 4 & 15 : 0;
  /* #209: gives way to every other renderer's; #243: a moby's sprite's too */
  const int low = who == VCD_PARTICLES || who == VCD_MOBY_SPRITE;
  float w[VC_CANDS], dx, dy;
  int taint = 0, left = 0; /* left (#215): the key has no usable place after this call */
  int first, placed;
  unsigned n = 0, i, j;
  Touch t = TOUCH0;
  Hk *h;
  if (!rec->tab)
    return;
  if (((unsigned)how >> 4 & 15) == VCD_NAMED) { /* #310: a saturated projection's name */
    if (how & VCD_SELF)
      nm_hand(kind, k, how, key, b, p, q);
    return;
  }
  if ((how & (VCD_SELF | VCD_KEEP)) == (VCD_SELF | VCD_KEEP)) {
    /* #242: a drawn vertex of Spyro's clipped primitive kept as its own
     * (under q) at its own projection (named under b) */
    float x, y;
    const int nn = own_end(rec, k, key, b, &x, &y, w, cost, &t);
    if (nn > 0) {
      dx = flt(x - ((short)(key & 0xFFFF) + 0.5f));
      dy = flt(y - ((short)(key >> 16) + 0.5f));
      if (dx < 1024 && dx > -1024 && dy < 1024 && dy > -1024)
        sp_put(rec, k, key, (uint32_t)q, dx, dy, w, (unsigned)nn, SP_NOR, &t, 1, 0);
    }
    cost[VCC_REC_LINES] += t.n;
    return;
  }
  if (how & VCD_SELF) { /* #216: an own point only; #217: or one moved to another anchor */
    if (how & VCD_OWN)
      own_move(kind, k, key, b, (uint32_t)q, p); /* (#229: p 1, a split point) */
    else
      own_self(kind, k, key, b, p, who == VCD_ENV_SPLIT);
    return;
  }
  st->hk_calls++;
  /* #202: the sources as before first; a merged place only where they
   * give none; #217: then a 3D point's ends' own points, where neither
   * gives one (tainted, as a merged place: it counts only where nothing
   * else placed the key) */
  first = hk_place(rec, kind, k, how, key, a, b, p, q, NULL, &dx, &dy, w, &n, cost, &t, 0, NULL) == 0;
  placed = first ||
           hk_place(rec, kind, k, how, key, a, b, p, q, &taint, &dx, &dy, w, &n, cost, &t, 0,
                    NULL) == 0 ||
           (form == VCD_PERSP && (how & VCD_OWN) &&
            hk_place(rec, kind, k, how, key, a, b, p, q, &taint, &dx, &dy, w, &n, cost, &t, 1,
                     NULL) == 0 &&
            own_taken(st, &taint));
  if (form == VCD_PERSP && (how & VCD_KEEP)) {
    /* #242: Spyro's clip point kept as its polygon's own too, under q (its
     * primitive's anchor and its place in it), apart from hk: as hk has it,
     * so two clip points on one pixel, each its own polygon's, stay apart;
     * where hk's sources give none, from its ends' own projections */
    float kw[VC_CANDS], kdx, kdy;
    unsigned kn = 0;
    if (placed && n)
      sp_put(rec, k, key, (uint32_t)q, dx, dy, w, n, SP_NOR, &t, 1, 0);
    else if (pk_place(rec, kind, k, how, key, a, b, p, &kdx, &kdy, kw, &kn, cost, &t) == 0 && kn)
      sp_put(rec, k, key, (uint32_t)q, kdx, kdy, kw, kn, SP_NOR, &t, 1, 0);
  }
  if (form == VCD_PERSP && (how & VCD_OWN)) {
    /* #229: the world's split point kept as its piece's own too, under the
     * piece's anchor and edge (psx_vcache.h VCD_EDGE), apart from hk: from
     * its ends' keys where both give one at once (as hk has it), else from
     * the piece's own ends (a corner's own point, or a split point or moved
     * corner kept so), paired however far apart their depths are, else as
     * hk has it */
    const uint32_t an = VCD_CORNER(q, VCD_EDGE(VCD_ENDS_A(how), VCD_ENDS_B(how)));
    float sw[VC_CANDS], sdx, sdy;
    unsigned sn = 0;
    int st2 = 0, wide = 0;
    if (first)
      sp_put(rec, k, key, an, dx, dy, w, n, SP_NOR, &t, 0, 0);
    else if (hk_place(rec, kind, k, how, key, a, b, p, q, &st2, &sdx, &sdy, sw, &sn, cost, &t, 2,
                      &wide) == 0 &&
             sn) {
      sp_put(rec, k, key, an, sdx, sdy, sw, sn, SP_NOR, &t, 0, 0);
      st->sp_wide += (unsigned)wide;
    } else if (placed)
      sp_put(rec, k, key, an, dx, dy, w, n, SP_NOR, &t, 0, 0);
  }
  if (!placed) {
    if (form == VCD_ALIAS || form == VCD_OFFSET) {
      /* #202: one point's alias or offset whose source key is ambiguous:
       * kept as that key's, for a polygon that finds nothing else to
       * resolve it from the frame's order as an ambiguous vertex of its
       * own (drawn at its own key) */
      const int i0 = find(rec, kind, a, 0, &cost[VCC_REC_PROBES], &t);
      if (i0 >= 0) {
        lz_need(rec->tab, k, i0);
        if (T_STATE(rec->tab->s[i0].tag) == E_AMBIGUOUS) {
          h = hk_slot(rec->tab, rec->gen, key, 1, &cost[VCC_REC_PROBES], &t);
          if (!h) {
            st->hk_full++;
            goto out;
          }
          if (h->placed && h->low != low) { /* #209: a particle's gives way */
            if (low)
              goto out;
            h->n = h->dead = h->placed = h->taint = h->low = 0;
            h->asrc = 0;
          }
          if (!h->placed) {
            h->placed = 1;
            h->taint = 1;
            h->low = (uint8_t)low;
            h->asrc = (uint16_t)(i0 + 1);
            h->n = 0;
            h->dx = h->dy = h->sx = h->sy = 0;
            h->who = (uint8_t)who;
            st->hk_ambsrc++;
            goto out;
          }
          if (h->asrc && h->asrc != (uint16_t)(i0 + 1))
            h->dead = 1; /* two keys: neither */
          goto out;
        }
      }
    }
    if (form == VCD_PERSP && (how & VCD_OWN) &&
        (end_noproj(rec, kind, k, a, VCD_CORNER(q, VCD_ENDS_A(how)), cost, &t) ||
         end_noproj(rec, kind, k, b, VCD_CORNER(q, VCD_ENDS_B(how)), cost, &t))) {
      /* #217: an end with no projection: the key is marked so (no place;
       * any hand-over that places it replaces the mark), and its vertex is
       * exempt */
      h = hk_slot(rec->tab, rec->gen, key, 1, &cost[VCC_REC_PROBES], &t);
      if (h && !h->placed && !h->dead) {
        h->low = 1;
        h->who = (uint8_t)who;
        st->hk_noproj++;
      }
    }
    goto nosrc;
  }
  h = hk_slot(rec->tab, rec->gen, key, 1, &cost[VCC_REC_PROBES], &t);
  if (!h) {
    st->hk_full++;
    left = 1;
    goto out;
  }
  touch(&t, offsetof(Table, hk) + (size_t)(h - rec->tab->hk) * sizeof(Hk), sizeof(Hk));
  /* #209: a particle quad's corner counts only where no other renderer
   * placed the key (even placed it differently, dead), and gives way to
   * any other's: every point placed before #209 stays as it was */
  if (h->placed && h->low != low) {
    if (low) {
      st->hk_kept++;
      goto out;
    }
    h->n = h->dead = h->placed = h->taint = h->low = 0;
    h->asrc = 0;
  }
  /* #202: a hand-over made from a merged place counts only where nothing
   * else placed the key, and gives way to one that isn't (whatever
   * merged places come to, every point placed without them stays as it
   * was) */
  if (h->placed && taint && !h->taint) {
    st->hk_kept++;
    goto out;
  }
  if (h->placed && (h->asrc || (!taint && h->taint))) {
    h->n = h->dead = h->placed = h->taint = 0;
    h->asrc = 0;
  }
  if (h->dead) {
    left = 1;
    goto out;
  }
  if (h->placed) { /* handed over before: the same point (its depths added), or not used */
    if (!(h->dx - dx <= 0.125f && h->dx - dx >= -0.125f && h->dy - dy <= 0.125f &&
          h->dy - dy >= -0.125f)) {
      if (form == VCD_LERP && h->who == who && h->placed < 255 &&
          h->dx - dx <= HK_MERGE && dx - h->dx <= HK_MERGE && h->dy - dy <= HK_MERGE &&
          dy - h->dy <= HK_MERGE) {
        /* #202: another cut at the same edge's pixel: one place, their mean */
        h->sx += dx;
        h->sy += dy;
        h->placed++;
        h->dx = flt(h->sx / h->placed);
        h->dy = flt(h->sy / h->placed);
        cost[VCC_REC_DIV] += 2;
        st->hk_merged++;
        goto depths;
      }
      if (form == VCD_LERP && VCD_HAS_T(how) && (a == key || b == key) && h->who == who &&
          !h->taint && !h->low && !h->asrc && h->n) {
        /* #230: a cut of a cut on one pixel (fa_put): the place hk held is
         * the key's fallback, the cut's own fraction's end */
        float hw[VC_CANDS];
        for (i = 0; i < h->n; i++)
          hw[i] = h->c[i].w;
        fa_put(rec, st, key, h->dx, h->dy, hw, h->n, cost, &t);
        st->fa_seed++;
      }
      h->dead = 1;
      st->hk_conflict++;
      left = 1;
      goto out;
    }
  } else {
    h->dx = h->sx = dx;
    h->dy = h->sy = dy;
    h->who = (uint8_t)who;
    h->placed = 1;
    h->taint = (uint8_t)taint;
    h->low = (uint8_t)low;
  }
depths:
  for (i = 0; i < n; i++) {
    for (j = 0; j < h->n; j++)
      if (same_depth(h->c[j].w, w[i], &cost[VCC_REC_DIV]))
        break;
    if (j == h->n && h->n < VC_CANDS) {
      h->c[h->n].dx = h->c[h->n].dy = 0;
      h->c[h->n++].w = w[i];
    }
  }
  st->hk_kept++;
  goto out;
nosrc:
  st->hk_nosrc++;
  left = 1;
out:
  cost[VCC_REC_LINES] += t.n;
  if (left && form == VCD_LERP && VCD_HAS_T(how)) /* #215 */
    frac_hand(kind, k, who, key, a, b, VCD_T_OF(how), NULL);
  else if (!left && placed && form == VCD_LERP && VCD_HAS_T(how) && !h->dead && h->placed &&
           !h->n && !h->asrc && !h->low) {
    /* #230: hk placed the cut with no depths (its ends' 4 times apart or
     * more): the depths at hk's place, the nearest pair's, as the key's
     * fallback, for a cut made from it (fr_src); the walk still takes hk's
     * place alone */
    const float at[2] = {h->dx, h->dy};
    frac_hand(kind, k, who, key, a, b, VCD_T_OF(how), at);
  }
  if ((how & VCD_OWN) && form != VCD_PERSP) /* #216 (#217: a 3D point's q is its ends' anchor) */
    own_hand(kind, k, form, key, a, b, p, q);
}

PsxVcacheDeriveHook g_psyxRtpDeriveHook;
static PsxVcacheDeriveHook *s_pres_derive; /* the presenter's (render_ctx.c), set with its frame */

/* the game's renderers' (the logic draw's frame) */
static void derive_hook(int how, unsigned int sxy, unsigned int a, unsigned int b, int p, int q) {
  pend_flush(); /* #259 (FR_AHEAD): its sources' entries and the order's places as they were */
  derive_hand(VC_LOGIC, &k_game, how, sxy, a, b, p, q); /* (#179: the game thread's block) */
}

/* the presenter's renderers' (render_ctx.c g_pres_rtp_derive_hook): into
 * its own table, on its own thread or inline, as its projections */
static void pres_derive_hook(int how, unsigned int sxy, unsigned int a, unsigned int b, int p,
                             int q) {
  Sink k;
  pres_sink(&k);
  derive_hand(VC_PRES, &k, how, sxy, a, b, p, q);
}

void psx_vcache_pres_derive_at(PsxVcacheDeriveHook *hook) { s_pres_derive = hook; }

/* PSX_VC_DERIVE's call (the game's renderers) */
void psx_vc_derive(int how, unsigned int sxy, unsigned int a, unsigned int b, int p, int q) {
  g_psyxRtpDeriveHook(how, sxy, a, b, p, q);
}

/* #211: the renderer contexts (psx_vcache.h VCX_*), by their hand C's name */
static const char *const k_cx_names[VCX_N] = {
    "EnvDraw",     "MobyDraw",      "LitDraw",          "SpecDraw",   "SpyroDraw",
    "SpyroShadow", "MobyShadows",   "FlameDraw",        "ParticlesDraw", "GlowsAndSparkles",
    "DragonRing",  "SkyDraw",       "FogSky",           "PortalSkyPlain", "PortalSkyFog",
    "PortalFace",  "other",         "outside",          "unmarked",   "no projection"};
#define CX_EXEMPT(c) ((c) == VCX_PORTAL_FACE || (c) == VCX_OUTSIDE || (c) == VCX_NO_PROJ)

/* name's context: the last pointers seen first (each kind's, written only
 * by the thread its renderers run on), then the names */
static int cx_of_name(int kind, const char *name) {
  static const char *seen[2][VCX_OTHER];
  int i;
  for (i = 0; i < VCX_OTHER; i++)
    if (seen[kind][i] == name)
      return i;
  for (i = 0; i < VCX_OTHER; i++)
    if (!strcmp(k_cx_names[i], name)) {
      seen[kind][i] = name;
      return i;
    }
  return VCX_OTHER;
}

#if VC_GEN_CHECK
/* #218: the generations' check, host builds only (VC_CHECK_GEN=1 in the
 * environment, or psx_vcache_set_check_gen). The record takes a native
 * projection's registers as the same when their generation is (same_ngte,
 * #205; rp_skip, #228), which holds only while every renderer that changes
 * an NgteProj field after a projection takes a new generation (gte_native.h
 * ngte_proj_regen). Every native projection reaches the record through
 * ngte_vcache or pres_vcache_ngte, so the check sits there: it keeps each
 * generation's fields (all but gen) as its first projection had them, a
 * slot for each of the last GC_N generations, and compares every later
 * projection of that generation with them word by word. Each projection
 * whose fields differ counts once (gen_stale), under the renderer context
 * that returns next (psx_vc_ctx: a renderer's projections come before its
 * return), or "not named" if none has by the report; the first GC_LOG are
 * logged with the field and the caller's address (addr2line gives the
 * renderer's line). Each kind (VC_LOGIC, VC_PRES) has its own generations
 * (g_ngte_gen, g_pres_ngte_gen) and slots, written only by the thread its
 * renderers run on. Counts only: no answer changes. */
#define GC_N 8192u
#define GC_W 17
#define GC_LOG 16
typedef struct {
  uint32_t gen;
  int w[GC_W];
} Gc;
static Gc *s_gc_tab[2];
/* per kind: generations seen, projections compared, stale ones not named
 * yet, and the stale ones by context */
static unsigned s_gc_seen[2], s_gc_cmp[2], s_gc_pend[2], s_gc_stale[2][VCX_N];
static unsigned s_gc_logged;
static const char *const k_gc_field[GC_W] = {"r11", "r12", "r13", "r21", "r22", "r23",
                                             "r31", "r32", "r33", "trx", "try", "trz",
                                             "ofx", "ofy", "h",   "dqa", "dqb"};

static void gc_words(const NgteProj *p, int *w) {
  w[0] = p->r11, w[1] = p->r12, w[2] = p->r13;
  w[3] = p->r21, w[4] = p->r22, w[5] = p->r23;
  w[6] = p->r31, w[7] = p->r32, w[8] = p->r33;
  w[9] = p->trx, w[10] = p->try_, w[11] = p->trz;
  w[12] = p->ofx, w[13] = p->ofy, w[14] = p->h;
  w[15] = p->dqa, w[16] = p->dqb;
}

static __attribute__((noinline)) void gc_check(int kind, const NgteProj *p, unsigned vxy,
                                               unsigned vz, const void *from) {
  Gc *t, *e;
  int w[GC_W], f;
  if (s_gc < 0) { /* the environment's, once (before either thread records) */
    const char *const v = getenv("VC_CHECK_GEN");
    s_gc = v && atoi(v) > 0;
  }
  if (!s_gc || !p->gen)
    return; /* (0: no generation, the words compared each time) */
  t = s_gc_tab[kind];
  if (!t && !(t = s_gc_tab[kind] = calloc(GC_N, sizeof(Gc))))
    return;
  e = &t[p->gen & (GC_N - 1)];
  gc_words(p, w);
  if (e->gen != p->gen) { /* its first projection (or its slot's older one gone) */
    e->gen = p->gen;
    memcpy(e->w, w, sizeof w);
    s_gc_seen[kind]++;
    return;
  }
  s_gc_cmp[kind]++;
  for (f = 0; f < GC_W && e->w[f] == w[f]; f++)
    ;
  if (f == GC_W)
    return;
  s_gc_pend[kind]++;
  if (__atomic_fetch_add(&s_gc_logged, 1, __ATOMIC_RELAXED) < GC_LOG)
    PsyX_Log("vcache gen check: stale generation %u (%s): %s was %d, now %d; vertex %d %d %d; "
             "called from %p (#218)",
             p->gen, kind == VC_PRES ? "the presenter's" : "the logic draw's", k_gc_field[f],
             e->w[f], w[f], ngte_vx(vxy), ngte_vy(vxy), ngte_vz(vz), from);
}

/* the stale ones since the last renderer returned, under name's context */
static inline void gc_name(int kind, const char *name) {
  if (__builtin_expect(s_gc_pend[kind] != 0, 0)) {
    s_gc_stale[kind][cx_of_name(kind, name)] += s_gc_pend[kind];
    s_gc_pend[kind] = 0;
  }
}

/* each kind's count, by context (-1: all; VCX_N: not named yet) */
static unsigned gc_count(int kind, int cx) {
  unsigned n = 0;
  int c;
  if (cx >= 0)
    return __atomic_load_n(cx == VCX_N ? &s_gc_pend[kind] : &s_gc_stale[kind][cx],
                           __ATOMIC_RELAXED);
  for (c = 0; c <= VCX_N; c++)
    n += gc_count(kind, c);
  return n;
}

/* the report's line, the totals since the start (only while the check is on) */
static void gc_line(void) {
  char b[2][256];
  int k, c, n, first;
  if (s_gc <= 0)
    return;
  for (k = 0; k < 2; k++) {
    const unsigned all = gc_count(k, -1);
    n = snprintf(b[k], sizeof b[k], "gen_stale %u", all);
    for (c = 0, first = 1; c <= VCX_N && all && n > 0 && (size_t)n < sizeof b[k]; c++) {
      const unsigned v = gc_count(k, c);
      if (v) {
        n += snprintf(b[k] + n, sizeof b[k] - (size_t)n, "%s%s %u", first ? " (" : ", ",
                      c == VCX_N ? "not named" : k_cx_names[c], v);
        first = 0;
      }
    }
    if (all && n > 0 && (size_t)n < sizeof b[k])
      snprintf(b[k] + n, sizeof b[k] - (size_t)n, ")");
  }
  PsyX_Log("vcache gen check: the logic draw's %u generations, %u projections compared with "
           "their generation's first, %s; the presenter's %u, %u, %s (VC_CHECK_GEN=1, #218)",
           s_gc_seen[0], s_gc_cmp[0], b[0], __atomic_load_n(&s_gc_seen[1], __ATOMIC_RELAXED),
           __atomic_load_n(&s_gc_cmp[1], __ATOMIC_RELAXED), b[1]);
}

void psx_vcache_set_check_gen(int on) { s_gc = on != 0; }

unsigned psx_vcache_gen_stale(int kind, int cx) {
  return kind == VC_LOGIC || kind == VC_PRES ? gc_count(kind, cx) : 0;
}
#endif

/* #222: where the counters (#244: and the placement's gates) look for a
 * primitive at a: its offset in the
 * game's memory (psx_arena.h), whether the walk reads it there or in
 * walk.c's copy (copy, the game walk's; 0: none); anything else (present.c's
 * narrowed HUD copies, a buffer of the presenter's own) by its whole
 * address, which is above every offset. In the arena build both
 * blocks are 16 MB-aligned, so an offset is the low 24 bits; in the native
 * build (the Vita's) neither is, so only the offset finds a primitive the
 * walk reads from the copy (the PS1 primitives: the portals' sky and faces).
 * #366: until then anything else went by its low 24 bits, which start again
 * at a 16 MB boundary, so a range over one could not be kept. */
static uintptr_t cx_ofs(uintptr_t a, uintptr_t copy) {
  if (a - g_psx_arena_base < PSX_MEM_SIZE)
    return a - g_psx_arena_base;
  if (copy && a - copy < PSX_MEM_SIZE)
    return a - copy;
  return a;
}

static void cx_add(Table *t, int cx, uintptr_t lo, uintptr_t hi, int pb, int ok) {
  if (t->ncx < VC_CX) {
    Cx *const c = &t->cx[t->ncx++];
    c->lo = lo;
    c->hi = hi;
    c->cx = (uint8_t)cx;
    c->pb = (uint8_t)pb;
    c->ok = (uint8_t)ok;
  }
}

/* a renderer's primitives in the frame kind records (psx_vc_ctx) */
static void vc_ctx(int kind, const char *name, uintptr_t p0, uintptr_t p1, uintptr_t n0,
                   uintptr_t n1, uintptr_t nb) {
  Rec *const r = &s_rec[kind];
  Table *const t = r->tab;
  int cx;
#if VC_GEN_CHECK
  gc_name(kind, name); /* #218 */
#endif
  if (!t)
    return;
  if (t->cx_gen != r->gen) {
    t->cx_gen = r->gen;
    t->ncx = 0;
  }
  cx = cx_of_name(kind, name);
  /* the primitive buffer, by its offsets in the game's memory (#222), if
   * both ends are in it or both outside (cx_ofs; #366: a 16 MB boundary
   * between them doesn't matter). The HUD's mobys are drawn from the
   * buffer's top: no forward move */
  if (p1 > p0 && p1 - p0 < 0x100000u) {
    const uintptr_t o0 = cx_ofs(p0, 0);
    cx_add(t, cx, o0, o0 + (p1 - p0), 1, cx_ofs(p1 - 1, 0) - o0 == p1 - 1 - p0);
  }
  /* native_draw's records: the cursor's move, or from the start of a pool
   * begun in the call */
  if (n1 > n0 && n1 - n0 < 0x1000000u)
    cx_add(t, cx, n0, n1, 0, 1);
  else if (n1 != n0 && nb && n1 > nb)
    cx_add(t, cx, nb, n1, 0, 1);
}

void psx_vc_ctx(const char *name, uintptr_t p0, uintptr_t p1, uintptr_t n0, uintptr_t n1,
                uintptr_t nb) {
  if (g_psyxRtpDeriveHook) {
    pend_flush(); /* #259 (FR_AHEAD) */
    vc_ctx(VC_LOGIC, name, p0, p1, n0, n1, nb);
  }
}

void pres_vc_ctx(const char *name, uintptr_t p0, uintptr_t p1, uintptr_t n0, uintptr_t n1,
                 uintptr_t nb) {
  vc_ctx(VC_PRES, name, p0, p1, n0, n1, nb);
}

/* #245: a HUD OT primitive in the frame kind records (psx_vcache_note_hud):
 * its words [prim, prim + its tag's length + 1), by address in order (they
 * come nearly in order: an insertion). Whole addresses: the walk's copy's
 * map back to the game's (hud_poly). */
static void hud_note(int kind, const void *prim) {
  Rec *const r = &s_rec[kind];
  Table *const t = r->tab;
  const uintptr_t lo = (uintptr_t)prim;
  uintptr_t hi;
  unsigned j;
  if (!t || !prim)
    return;
  if (t->hud_gen != r->gen) {
    t->hud_gen = r->gen;
    t->nhud = 0;
  }
  if (t->nhud >= VC_HUD)
    return;
  hi = lo + 4u * (1u + (((const uint32_t *)prim)[0] >> 24));
  for (j = t->nhud; j > 0 && t->hud[j - 1][0] >= lo; j--)
    if (t->hud[j - 1][0] == lo) { /* (linked twice) */
      if (t->hud[j - 1][1] < hi)
        t->hud[j - 1][1] = hi;
      goto span;
    }
  memmove(&t->hud[j + 1], &t->hud[j], (t->nhud - j) * sizeof t->hud[0]);
  t->hud[j][0] = lo;
  t->hud[j][1] = hi;
  t->nhud++;
span:
  if (t->nhud == 1 || lo < t->hud_lo)
    t->hud_lo = lo;
  if (t->nhud == 1 || hi > t->hud_hi)
    t->hud_hi = hi;
}

void psx_vcache_note_hud(const void *prim) {
  if (g_psyxRtpDeriveHook) {
    pend_flush(); /* #259 (FR_AHEAD) */
    hud_note(VC_LOGIC, prim);
  }
}

void pres_vcache_note_hud(const void *prim) { hud_note(VC_PRES, prim); }

/* the narrowed copies' pools (present.c): [base, base + size) */
static uintptr_t s_hud_pool[2][2];
void psx_vcache_hud_pool(int which, const void *pool, size_t bytes) {
  if (which == 0 || which == 1) {
    s_hud_pool[which][0] = (uintptr_t)pool;
    s_hud_pool[which][1] = bytes;
  }
}

#if !defined(__vita__) && !defined(SPYRO_NATIVE_MEM)
/* PsyCross splits a packet into temporary commands on the stack. All
 * commands in a packet belong to one renderer. Use its first XY address
 * for range tests only. Native records each get their own packet. */
/* A later quad can supply a place for a key an earlier quad missed.
 * Each comparison needs the same starting set, and only the actual walk
 * may teach the game new places. Copy lazily as most packets never derive.
 * A per-packet check can run inside a per-renderer sequence. */
typedef struct {
  uintptr_t xy;
  const Table *tab;
  Der der[VC_DER];
} CheckWalk;
static _Thread_local CheckWalk s_checks[2];
static _Thread_local int s_depth;
void psx_vcache_check_begin(void) {
  if (s_depth >= (int)(sizeof s_checks / sizeof s_checks[0]))
    abort(); /* only the outer sequence and one packet may nest */
  CheckWalk *const w = &s_checks[s_depth++];
  w->xy = s_depth > 1 ? s_checks[0].xy : 0;
  w->tab = NULL;
}
void psx_vcache_check_end(void) {
  if (!s_depth)
    abort();
  --s_depth;
}
void psx_vcache_check_command(const void *command) {
  if (!s_depth)
    abort();
  CheckWalk *const w = &s_checks[s_depth - 1];
  if (s_depth == 1 || !s_checks[0].xy)
    w->xy = command ? (uintptr_t)command + sizeof(uint32_t) : 0;
}
static uintptr_t check_xy(const void *p) {
  return s_depth && s_checks[s_depth - 1].xy ? s_checks[s_depth - 1].xy : (uintptr_t)p;
}
static Der *check_der(Table *tab) {
  Der *d = tab->der;
  for (int i = 0; i < s_depth; i++) {
    CheckWalk *const w = &s_checks[i];
    if (w->tab != tab) {
      memcpy(w->der, d, sizeof w->der);
      w->tab = tab;
    }
    d = w->der;
  }
  return d;
}
#else
static uintptr_t check_xy(const void *p) { return (uintptr_t)p; }
static Der *check_der(Table *tab) { return tab->der; }
#endif

/* the polygon whose first vertex's x is at p is a HUD OT primitive's, in
 * tab's frame gen (or a narrowed copy's) */
static int hud_poly(const Table *tab, uint32_t gen, const void *p) {
  uintptr_t a = check_xy(p), copy;
  int lo, hi;
  if (a - s_hud_pool[0][0] < s_hud_pool[0][1] || a - s_hud_pool[1][0] < s_hud_pool[1][1])
    return 1;
  if (!tab || tab->hud_gen != gen || !tab->nhud)
    return 0;
  copy = psx_gpu_game_walk()->copy;
  if (copy && a - copy < PSX_MEM_SIZE)
    a = a - copy + g_psx_arena_base;
  if (a < tab->hud_lo || a >= tab->hud_hi)
    return 0;
  lo = 0;
  hi = (int)tab->nhud - 1;
  while (lo < hi) { /* the last primitive starting at or before a */
    const int mid = (lo + hi + 1) >> 1;
    if (tab->hud[mid][0] <= a)
      lo = mid;
    else
      hi = mid - 1;
  }
  return tab->hud[lo][0] <= a && a < tab->hud[lo][1];
}

/* the context of the polygon whose first vertex's x is at p, in tab's
 * frame gen: the smallest range holding it, a record pool's before the
 * primitive buffer's; the primitive buffer's ranges by their offsets in
 * the game's memory, the polygon's in the game walk's copy too (cx_ofs:
 * #222's counters; #244: the placement's gates too, which until then
 * compared the low 24 bits and so, on the Vita, filed a primitive the walk
 * read from the copy, the portals' sky and faces, outside) */
static int cx_find(const Table *tab, uint32_t gen, const void *p) {
  const uintptr_t a = check_xy(p);
  uintptr_t ao, best = ~(uintptr_t)0;
  int cx = VCX_OUTSIDE, rank = 2; /* the best hit's pb (a pool's, 0, first) */
  unsigned i;
  if (!tab || tab->cx_gen != gen || !tab->ncx)
    return VCX_UNMARKED;
  ao = cx_ofs(a, psx_gpu_game_walk()->copy);
  for (i = 0; i < tab->ncx; i++) {
    const Cx *const c = &tab->cx[i];
    const uintptr_t x = c->pb ? ao : a;
    if (!c->ok)
      continue;
    if (x >= c->lo && x < c->hi &&
        (c->pb < rank || (c->pb == rank && c->hi - c->lo < best))) {
      best = c->hi - c->lo;
      cx = c->cx;
      rank = c->pb;
    }
  }
  return cx;
}

/* #211, #247: every nonzero missed class, largest first. Equal counts
 * retain renderer order. Exempt and unmarked vertices stay separate. */
static void cx_text(const VCacheStats *s, char *buf, size_t size) {
  unsigned missed = 0;
  int order[VCX_N], count = 0, c, j, n;
  for (c = 0; c < VCX_N; c++) {
    const unsigned v = s->ne[c];
    if (CX_EXEMPT(c) || c == VCX_UNMARKED || !v)
      continue;
    missed += v;
    for (j = count; j > 0 && v > s->ne[order[j - 1]]; j--)
      order[j] = order[j - 1];
    order[j] = c;
    count++;
  }
  n = snprintf(buf, size, "missed %u (top:", missed);
  for (j = 0; j < count && n > 0 && (size_t)n < size; j++)
    n += snprintf(buf + n, size - (size_t)n, "%s %s %u", j ? "," : "", k_cx_names[order[j]],
                  s->ne[order[j]]);
  if (n > 0 && (size_t)n < size)
    snprintf(buf + n, size - (size_t)n,
             "%s), exempt %u (outside the renderers %u, portal faces %u, no projection %u), "
             "unmarked %u",
             count ? "" : " none",
             s->ne[VCX_OUTSIDE] + s->ne[VCX_PORTAL_FACE] + s->ne[VCX_NO_PROJ], s->ne[VCX_OUTSIDE],
             s->ne[VCX_PORTAL_FACE], s->ne[VCX_NO_PROJ], s->ne[VCX_UNMARKED]);
}

/* a polygon vertex with no entry: its hand-over in tab's frame gen, if one
 * is usable (#189) */
static const Hk *hk_look(const Table *tb, uint32_t gen, uint32_t key, unsigned *probes, Touch *t) {
  uint32_t h = hash(key) & (VC_HK - 1), p;
  for (p = 0; p < 8; p++, h = (h + 1) & (VC_HK - 1)) {
    const Hk *const e = &tb->hk[h];
    ++*probes;
    touch(t, offsetof(Table, hk) + (size_t)h * sizeof(Hk), 8);
    if (e->gen != gen)
      return NULL;
    if (e->key == key) {
      if (e->dead || !e->placed)
        return NULL;
      touch(t, offsetof(Table, hk) + (size_t)h * sizeof(Hk), sizeof(Hk));
      return e;
    }
  }
  return NULL;
}

/* #217: key marked as a world split point with an end behind the eye
 * (HK_NOPROJ) in tb's frame gen */
static int hk_noproj(const Table *tb, uint32_t gen, uint32_t key, unsigned *probes, Touch *t) {
  uint32_t h = hash(key) & (VC_HK - 1), p;
  for (p = 0; p < 8; p++, h = (h + 1) & (VC_HK - 1)) {
    const Hk *const e = &tb->hk[h];
    ++*probes;
    touch(t, offsetof(Table, hk) + (size_t)h * sizeof(Hk), sizeof(Hk));
    if (e->gen != gen)
      return 0;
    if (e->key == key)
      return HK_NOPROJ(e);
  }
  return 0;
}

/* #215: ... else its cut's place at its own fraction (frac_hand) */
static const Hk *fr_look(const Table *tb, uint32_t gen, uint32_t key, unsigned *probes, Touch *t) {
  uint32_t h = hash(key) & (VC_FR - 1), p;
  for (p = 0; p < 8; p++, h = (h + 1) & (VC_FR - 1)) {
    const Hk *const e = &tb->fr[h];
    ++*probes;
    touch(t, offsetof(Table, fr) + (size_t)h * sizeof(Hk), 8);
    if (e->gen != gen)
      return NULL;
    if (e->key == key) {
      if (e->dead || !e->placed)
        return NULL;
      touch(t, offsetof(Table, fr) + (size_t)h * sizeof(Hk), sizeof(Hk));
      return e;
    }
  }
  return NULL;
}

/* The depth choice for the polygon's vertices idx[0..m-1] (all found):
 * each candidate of the first against the closest of every other's; the
 * choice whose worst depth ratio is smallest. Candidates of one point at
 * other scales differ by 4 or 16 times, different points on one pixel by
 * their distance: a polygon's real depths are much closer. 1 when a choice
 * under 4 was found (pick[] set for those vertices), else 0.
 *
 * The same choice with fewer divisions (#159). A ratio of 4 or more (4b <=
 * a, exact: b times 4 isn't rounded) can't be a polygon's: if it were the
 * closest, the worst would be at least 4 and the choice not taken, so such
 * candidates are passed over without dividing. With one candidate for
 * the first vertex, only whether each other vertex's closest ratio is
 * under 4 matters; a vertex with one candidate left is then its own
 * closest, and it's under 4 without dividing when it's under 3.999 (how
 * the quotient would round can't reach 4). Every other ratio is divided
 * as before, so the choice and the depths are the same.
 *
 * Since #214 that division is only the fallback (choose_f below, for
 * depths that aren't positive normal floats); choose compares the ratios
 * without dividing (Ratio). */
static int choose_f(const Cand *const *e, const unsigned *en, const int *idx, int m,
                    unsigned *cost, int *pick) {
  const int f = idx[0];
  int c, i, j, best_c = -1, try_pick[4] = {0, 0, 0, 0};
  float best = 4.0f; /* a polygon's depths are never 4x apart */
  for (c = 0; c < (int)en[f]; c++) {
    const float w0 = e[f][c].w;
    float worst = 1;
    int ok = 1;
    try_pick[f] = c;
    for (i = 1; ok && i < m; i++) {
      const int v = idx[i];
      float r_best = 1e30f;
      int left = 0, last = 0;
      unsigned u4 = 0; /* #206: which are under 4, tested once */
      for (j = 0; j < (int)en[v]; j++)
        if (under4b(&e[v][j].w, &w0)) {
          left++;
          last = j;
          u4 |= 1u << j;
        }
      if (!left) {
        ok = 0;
        break;
      }
      if (left == 1 && en[f] == 1) {
        try_pick[v] = last;
        if (!under3999b(&e[v][last].w, &w0)) {
          const float r = ratio(e[v][last].w, w0);
          cost[VCC_LOOK_DIV]++;
          worst = r > worst ? r : worst;
        }
        continue;
      }
      for (j = 0; j < (int)en[v]; j++)
        if (u4 & 1u << j) {
          const float r = ratio(e[v][j].w, w0);
          cost[VCC_LOOK_DIV]++;
          if (r < r_best) {
            r_best = r;
            try_pick[v] = j;
          }
        }
      worst = r_best > worst ? r_best : worst;
    }
    if (ok && worst < best) {
      best = worst;
      best_c = c;
      memcpy(pick, try_pick, sizeof try_pick);
    }
  }
  return best_c >= 0;
}

/* The polygon's depth choice without dividing (#214). choose_f's ratios
 * are only compared with each other, with 1 and with 4, so each is kept as
 * its two depths' significands and exponents: the larger depth n over the
 * smaller d (choose_f's ratio(a, b), either order). Two ratios compare
 * exactly by cross-multiplying, in 64 bits (24-bit significands). A float
 * quotient is the real one rounded, and rounding keeps order, so the real
 * order is the floats' unless they would round to one value: when the two
 * are within 2^-22 of each other (relative; the floats' half-ulps add up
 * to under 2^-23 of the larger), they are divided and compared as
 * choose_f does. Equal reals are equal floats. Against 4: the float
 * quotient is under 4 exactly when n/d < 4 - 2^-23 (from there it rounds to
 * 4: the tie goes to 4's even significand), an integer test. Against 1:
 * every ratio's float is 1 or more, so the first vertex's ratio is the
 * worst so far without a test. With one candidate for the first vertex
 * (en[f] 1), only whether every vertex's closest ratio is under 4 counts,
 * as choose_f's best stays 4: the choice fails at the first that isn't.
 * Depths that aren't positive normal floats (W_LO..W_HI): choose_f. */
typedef struct {
  float n, d;      /* the larger depth and the smaller */
  uint32_t mn, md; /* their significands, the leading 1 set */
  int e;           /* exponent(n) - exponent(d) */
} Ratio;

/* the ratio of two positive normal depths' bits ua, ub (and the floats) */
static inline void rat_make(Ratio *r, uint32_t ua, uint32_t ub, float a, float b) {
  const uint32_t un = ua > ub ? ua : ub, ud = ua > ub ? ub : ua;
  r->n = ua > ub ? a : b;
  r->d = ua > ub ? b : a;
  r->mn = (un & 0x7FFFFFu) | 0x800000u;
  r->md = (ud & 0x7FFFFFu) | 0x800000u;
  r->e = (int)(un >> 23) - (int)(ud >> 23);
}

/* (RAT_REAL, the host's x87: with same_depthb, above) */

/* choose_f's ratio of a < ratio of b, divided as choose_f does */
static int rat_lt_div(const Ratio *a, const Ratio *b, unsigned *cost) {
  const float ra = a->n / a->d, rb = b->n / b->d;
  cost[VCC_LOOK_DIV] += 2;
  return ra < rb;
}

static inline int rat_lt(const Ratio *a, const Ratio *b, unsigned *cost) {
  uint64_t p = (uint64_t)a->mn * b->md, q = (uint64_t)b->mn * a->md;
  const int s = a->e - b->e;
  if (s > 8 || s < -8) /* (a ratio under 4 has e 0..2) */
    return rat_lt_div(a, b, cost);
  if (s >= 0)
    p <<= s;
  else
    q <<= -s;
  if (RAT_REAL)
    return p < q;
  if (p < q) {
    if (q - p > q >> 22)
      return 1;
  } else if (p > q) {
    if (p - q > p >> 22)
      return 0;
  } else
    return 0;
  return rat_lt_div(a, b, cost);
}

/* the quotient n / d as choose_f has it is under 4: as a float, n/d <
 * (2^25 - 1) / 2^23; on the x87, n/d < 4 */
static inline int rat_under4(const Ratio *r) {
  if (r->e > 8)
    return 0;
  if (RAT_REAL)
    return ((uint64_t)r->mn << r->e) < ((uint64_t)r->md << 2);
  return ((uint64_t)r->mn << (r->e + 23)) < (uint64_t)r->md * ((1u << 25) - 1);
}

static int choose(const Cand *const *e, const unsigned *en, const int *idx, int m, unsigned *cost,
                  int *pick) {
  const int f = idx[0];
  int c, i, j, best_c = -1, hb = 0, try_pick[4] = {0, 0, 0, 0};
  Ratio best;
  for (c = 0; c < (int)en[f]; c++) {
    const float w0 = e[f][c].w;
    const uint32_t u0 = w_bits(&w0);
    Ratio worst;
    int ok = 1, hw = 0;
    try_pick[f] = c;
    for (i = 1; ok && i < m; i++) {
      const int v = idx[i];
      Ratio rb;
      int left = 0, last = 0, have = 0;
      unsigned u4 = 0; /* #206: which are under 4, tested once */
      for (j = 0; j < (int)en[v]; j++)
        if (under4b(&e[v][j].w, &w0)) {
          left++;
          last = j;
          u4 |= 1u << j;
        }
      if (!left) {
        ok = 0;
        break;
      }
      if (!w_normal(u0))
        return choose_f(e, en, idx, m, cost, pick);
      if (left == 1 && en[f] == 1) {
        try_pick[v] = last;
        if (!under3999b(&e[v][last].w, &w0)) {
          const uint32_t ua = w_bits(&e[v][last].w);
          if (!w_normal(ua))
            return choose_f(e, en, idx, m, cost, pick);
          rat_make(&rb, ua, u0, e[v][last].w, w0);
          if (!rat_under4(&rb)) {
            ok = 0;
            break;
          }
        }
        continue;
      }
      for (j = 0; j < (int)en[v]; j++)
        if (u4 & 1u << j) {
          const uint32_t ua = w_bits(&e[v][j].w);
          Ratio r;
          if (!w_normal(ua))
            return choose_f(e, en, idx, m, cost, pick);
          rat_make(&r, ua, u0, e[v][j].w, w0);
          if (!have || rat_lt(&r, &rb, cost)) {
            rb = r;
            have = 1;
            try_pick[v] = j;
          }
        }
      if (en[f] == 1) {
        if (!rat_under4(&rb)) {
          ok = 0;
          break;
        }
      } else if (!hw || rat_lt(&worst, &rb, cost)) {
        worst = rb;
        hw = 1;
      }
    }
    if (!ok)
      continue;
    if (en[f] == 1 || !hw) { /* worst under 4 (1 with none) */
      best_c = c;
      memcpy(pick, try_pick, sizeof try_pick);
      /* (en[f] > 1 and none: m 1, worst 1, smaller than any other) */
      if (!hw)
        break;
    } else if (hb ? rat_lt(&worst, &best, cost) : rat_under4(&worst)) {
      best = worst;
      hb = 1;
      best_c = c;
      memcpy(pick, try_pick, sizeof try_pick);
    }
  }
  return best_c >= 0;
}

/* #378: the place before each under its entry (log_index): prev, or xl's in a
 * frame with places past the log, so that walking a chain costs no more in
 * either. (Mutant 27: the log alone, as before #378.) A chain never leaves its
 * array and always ends: log_index, called first, writes prev for every place
 * the frame has (again when it has more), each below its own place or
 * VC_NOSEQ, and last for every entry with one; an entry with none has
 * VC_NOSEQ (ov_find, xlog_put). */
static inline const uint16_t *ord_prevs(const Table *tb) {
  return __builtin_expect(tb->nx != 0, 0) && !VH_MUTANT(27) ? tb->xl->prev : tb->prev;
}

/* log_index's: every entry's last place and each place's one before it under the
 * same entry. drops (a constant): the frame has places of no entry (#378: on no
 * entry's chain; their prev is never read) */
static inline __attribute__((always_inline)) void index_places(Table *tab, uint16_t *prev,
                                                               unsigned nx, int drops) {
  unsigned r;
  for (r = 0; r < tab->nlog; r++) {
    const unsigned e = LOG_E(VC_LOG_LD(tab, r));
    if (!drops || e != LOG_NONE)
      tab->last[e] = VC_NOSEQ;
  }
  for (r = 0; r < nx && !VH_MUTANT(31); r++) { /* (mutant 31: an entry with places here alone keeps an earlier frame's) */
    const unsigned e = LOG_E(tab->xl->log[r]);
    if (!drops || e != LOG_NONE)
      tab->last[e] = VC_NOSEQ;
  }
  for (r = 0; r < tab->nlog; r++) {
    const unsigned e = LOG_E(VC_LOG_LD(tab, r)); /* (#296: one relaxed load) */
    if (drops && e == LOG_NONE)
      continue;
    prev[r] = tab->last[e];
    tab->last[e] = (uint16_t)r;
  }
  for (r = 0; r < nx; r++) {
    const unsigned e = LOG_E(tab->xl->log[r]);
    if (drops && e == LOG_NONE)
      continue;
    prev[VC_LOG + r] = tab->last[e];
    tab->last[e] = (uint16_t)(VC_LOG + r);
  }
}

/* The frame's order, indexed by entry, once a frame (the walk's first
 * derive or resolve): each entry's last place in the log (VC_NOSEQ: none)
 * and, for each place, the one before it under the same entry. #378: a
 * frame whose log is full, its places past it too (Xlog): they come after
 * the log's, so an entry's chain starts with them. The order is read again if
 * it has grown since (--native-draw-check walks a frame that goes on after
 * it): an entry that is new since has an earlier frame's last, and the chains
 * are in the other array once the log fills. */
#if VH_HOST_THREAD
static int s_resolve_full;
static void resolve_reset(Table *tab);
#endif

static void log_index(Table *tab, uint32_t gen, unsigned *cost) {
  const unsigned nx = VH_MUTANT(27) ? 0 : tab->nx;
  uint16_t *const prev = (uint16_t *)ord_prevs(tab);
  if (tab->idx_gen == gen && (tab->idx_n == ord_n(tab) || VH_MUTANT(32)))
    return; /* (mutant 32: not read again when it has grown since) */
  if (__builtin_expect(tab->ndrop != 0, 0)) /* (#378: the frame's one test for places of no entry) */
    index_places(tab, prev, nx, 1);
  else
    index_places(tab, prev, nx, 0);
#if VH_HOST_THREAD
  if (tab->resolve_cache)
    resolve_reset(tab); /* a new frame or more projections, even across a generation wrap */
#endif
  tab->idx_gen = gen;
  tab->idx_n = ord_n(tab);
  /* a model: the log read twice and prev written in order, an entry's
   * last word apiece (at most the array) */
  cost[VCC_LOOK_LINES] += tab->nlog * 6 / 32 + (tab->nlog < 512 ? tab->nlog : 512) + nx * 6 / 32;
}

/* A quad's vertex with no entry, its three others found (#183). Nearly
 * all of them are the world renderer's subdivision grids' inner points
 * (env_hand.c GridCorrect): projected like every other point, then moved
 * on screen toward the midpoint of two neighbours (the PS1's blend toward
 * its affine look), so no projection was recorded under the key they end
 * up with. The vertex is found again from its polygon.
 *
 * Its place: the projection recorded before the renderer moved it. The
 * grids' points are projected one after another in the grid's order (3x3
 * or 5x5, GridTransform), so with the quad's corners round it (the walk's
 * order, MakeVertexQuad's 0 1 3 2 of the primitive's), the missing one m,
 * the one opposite it o and the two beside it a and b, m's place in the
 * frame's order is a + b - o, as on the grid: a and b are o's neighbours
 * along the grid, one of them 1 on, the other a row (3 or 5) on. Each
 * corner's projections are walked (a point shared with a neighbouring grid
 * was projected once for each; #378: those past a full log too); exactly
 * one such place must come out, and its entry must be valid and a single
 * point, or none is taken. Then the
 * vertex is drawn there (VREF_CLAMP: even without subpixel, as the quad's
 * other points are). Not found: it stays at its key.
 *
 * The place is decided per key for the frame (Table der): a polygon that
 * finds nothing takes the place another found, so the polygons sharing
 * the point don't crack apart (two grids' points moved onto one pixel
 * each find their own).
 *
 * Its depth: the plane's through the other three at that place (1/w is
 * linear on screen over a plane), or, at the recorded projection, that
 * projection's own depth at the scale the polygon's others use.
 *
 * Returns 1 with the vertex's answer in *out and the others' picks in
 * pick[]; else 0, the polygon drawn affine as before, *out still holding
 * the vertex's place (moved when it isn't the key's own). */
/* derive's place (above): the corners' entries slotf[] (each found or,
 * #197, an ambiguous key's), the vertex's place in *out and the projection
 * it is (*slot, entry + 1, 0: none). The key's place for the frame's other
 * polygons goes to *dr when it should be kept there: at once with commit,
 * else the caller keeps it (der_keep) once the polygon is drawn so. */
static int sp_point(const Table *tb, uint32_t gen, uint32_t key, uint32_t anchor, float *dx,
                    float *dy, Cand *c, unsigned *nc, int *ent, unsigned *probes, Touch *t);
/* #378: where a world polygon's corner with no entry goes in a frame with dropped
 * keys: by its key alone, so every polygon drawn with it agrees. There a neighbour
 * may have lost another corner, so that derive never asks for this one (it takes a
 * quad's one missing corner) and leaves it on its pixel: beside a quad that found it
 * the edge tore, up to 5.7 pixels of 960x544 (level 51 at 4x). The renderer names
 * each corner its grid moved under its key before any polygon is drawn (#229,
 * VCD_MOVED; dead when two were moved onto one pixel, and drop_has when one of them
 * has no projection to name), and it is taken as derive_place takes the order's: only
 * from an entry of a single point. 1, its place in at[] and its
 * projection's entry in *ent (-1: none); else 0, on its pixel. */
static __attribute__((noinline)) int moved_place(const Table *tab, uint32_t gen, uint32_t key,
                                                 float at[2], int *ent, const Sink *lk,
                                                 unsigned *cost) {
  Cand c[VC_CANDS];
  Touch t = TOUCH0;
  unsigned nc;
  int r = 0;
  at[0] = at[1] = 0;
  *ent = -1;
  if (!drop_has(tab, key)) {
    r = sp_point(tab, gen, key, VCD_MOVED, &at[0], &at[1], c, &nc, ent, &cost[VCC_LOOK_PROBES],
                 &t) == 1;
    cost[VCC_LOOK_LINES] += t.n;
    if (r && *ent >= 0) {
      uint32_t tag;
      lz_need(tab, lk, *ent); /* #193 */
      tag = tab->s[*ent].tag;
      r = (T_STATE(tag) == E_VALID && T_N(tag) && !(tag & T_MULTI)) || VH_MUTANT(51); /* (mutant 51: of several points too) */
    }
    if (!r) {
      at[0] = at[1] = 0;
      *ent = -1;
    }
  }
  return r;
}
static void derive_place(Table *tab, uint32_t gen, short *const *xy, const uint32_t *slotf, int m,
                         const Sink *lk, unsigned *cost, VCacheVert *out, uint32_t *slot_out,
                         Der **dr_out, int commit, unsigned *named, unsigned *nnamed) {
  static const int k_opp[4] = {2, 3, 0, 1};
  const uint32_t key = (uint16_t)xy[m][0] | (uint32_t)(uint16_t)xy[m][1] << 16;
  const float kx = xy[m][0] + 0.5f, ky = xy[m][1] + 0.5f;
  const int o = k_opp[m];
  int ab[2], nab = 0, i, have = 0;
  float x, y;
  uint32_t slot = 0, h, p;
  Der *dr = NULL, *hd = NULL;
  int bykey = 0; /* #378: a world polygon in a frame with dropped keys (moved_place) */
  for (i = 0; i < 4; i++)
    if (i != m && i != o)
      ab[nab++] = i;
  out->dx = out->dy = 0;
  out->w = 1;
  *dr_out = NULL;
  if (nnamed)
    *nnamed = 0;
  if (__builtin_expect(tab->ndrop != 0, 0)) {
    if (drop_has(tab, key)) { /* #378: projected, with no entry: at its key, not where a grid's point is */
      *slot_out = 0;
      return;
    }
    bykey = cx_find(tab, gen, xy[0]) == VCX_ENV && !VH_MUTANT(49); /* (mutant 49: where the order names it) */
  }
  /* the key's place this frame, if a polygon gave it one */
  Der *const places = check_der(tab);
  h = hash(key) & (VC_DER - 1);
  for (p = 0; p < 8; p++, h = (h + 1) & (VC_DER - 1)) {
    Der *const t = &places[h];
    if (t->gen != gen) {
      dr = t; /* its place, if it gets one */
      break;
    }
    if (t->key == key) {
      hd = t;
      have = 1;
      break;
    }
  }
  {
    /* the place in the frame's order a + b - o */
    const uint32_t so0 = slotf[o], sa0 = slotf[ab[0]], sb0 = slotf[ab[1]];
    unsigned so, sa, sb, no, na, nb, one = VC_NOSEQ;
    int conflict = 0;
    const uint16_t *const prev = ord_prevs(tab);
    log_index(tab, gen, cost);
    for (so = tab->last[so0], no = 0; so != VC_NOSEQ && no < 8; so = prev[so], no++)
      for (sa = tab->last[sa0], na = 0; sa != VC_NOSEQ && na < 8; sa = prev[sa], na++) {
        const unsigned da = sa > so ? sa - so : so - sa;
        if (da != 1 && da != 3 && da != 5)
          continue;
        for (sb = tab->last[sb0], nb = 0; sb != VC_NOSEQ && nb < 8; sb = prev[sb], nb++) {
          const unsigned db = sb > so ? sb - so : so - sb;
          unsigned sm;
          if (!(da == 1 ? db == 3 || db == 5 : db == 1) || sa + sb < so)
            continue;
          sm = sa + sb - so;
          if (sm >= (VH_MUTANT(27) ? tab->nlog : ord_n(tab))) /* (#378: past the log too) */
            continue;
          if (one != VC_NOSEQ && sm != one)
            conflict = 1; /* two places: none is taken */
          one = sm;
          if (nnamed && *nnamed < 4) { /* #217: each place the order names, once */
            unsigned j;
            for (j = 0; j < *nnamed && named[j] != sm; j++)
              ;
            if (j == *nnamed)
              named[(*nnamed)++] = sm;
          }
        }
      }
    /* (#378: a place of no entry: the vertex's own projection is not known, so
     * it stays at its key, or where another polygon found it) */
    if (one != VC_NOSEQ && !conflict && LOG_E(ord_w(tab, one)) != LOG_NONE) {
      const uint32_t k2 = LOG_E(ord_w(tab, one));
      uint32_t tag;
      lz_need(tab, lk, (int)k2); /* #193 */
      tag = tab->s[k2].tag;
      if (nnamed && (k2 == so0 || k2 == sa0 || k2 == sb0 || T_STATE(tag) != E_VALID))
        *nnamed = 0; /* #217: a corner's own projection, or not a usable one */
      if (k2 != so0 && k2 != sa0 && k2 != sb0 && T_STATE(tag) == E_VALID && T_N(tag) &&
          !(tag & T_MULTI)) {
        slot = k2 + 1;
        cand_pos(tab, &tab->s[k2].c[0], &x, &y);
        out->dx = (short)tab->s[k2].key + 0.5f + x - kx;
        out->dy = (short)(tab->s[k2].key >> 16) + 0.5f + y - ky;
      }
    }
    if (bykey) { /* #378: (the projection's own depth only if it is the one the order names) */
      float at[2];
      int ent;
      (void)moved_place(tab, gen, key, at, &ent, lk, cost);
      out->dx = at[0];
      out->dy = at[1];
      if (ent < 0 || slot != (uint32_t)ent + 1)
        slot = 0;
    } else if (!slot && have) { /* not found: the place another polygon found */
      out->dx = hd->dx;
      out->dy = hd->dy;
      slot = hd->slot;
    } else if (slot && dr) { /* for this frame's polygons that find nothing */
      dr->key = key;
      dr->gen = gen;
      dr->dx = out->dx;
      dr->dy = out->dy;
      dr->slot = slot;
      if (!commit) { /* (#197: kept by the caller) */
        dr->gen = gen - 1;
        *dr_out = dr;
      }
    }
  }
  *slot_out = slot;
}

/* the key's place derive_place left to the caller (#197), now kept */
static inline void der_keep(Der *dr, uint32_t gen) {
  if (dr)
    dr->gen = gen;
}

/* derive_depth's depth at the projection's own scale (#202): of the
 * entry's candidates, the one whose ratio to w is the smallest and at most
 * 2 (other scales are 4 or 16 times off; of equal ratios, the last), else
 * w. der_scale_f is how it was found until #225, by dividing: now only for
 * a w or candidate that isn't a positive normal float. Not on the host's
 * x87 (RAT_REAL), where derive_depth divides as before. */
#if !RAT_REAL
static float der_scale_f(const Entry *s2, float w, unsigned *cost) {
  float bw = 0, br = 2.0f;
  int j;
  for (j = 0; j < (int)T_N(s2->tag); j++) {
    const float r = ratio(s2->c[j].w, w);
    cost[VCC_LOOK_DIV]++;
    if (r <= br) {
      br = r;
      bw = s2->c[j].w;
    }
  }
  return bw > 0 ? bw : w;
}

/* #225: the ratio n / d as der_scale_f has it is at most 2 exactly when
 * n/d <= 2: past 2, n/d = mn 2^e / md is at least 2 + 2 / md (e 1 or more,
 * the numerator mn 2^e - 2 md even), over 2 + 2^-23, the midpoint from
 * which a float rounds up */
static inline int rat_le2(const Ratio *r) {
  return r->e <= 8 && ((uint64_t)r->mn << r->e) <= ((uint64_t)r->md << 1);
}

/* der_scale_f's answer without dividing (#225): the ratios as choose's
 * (Ratio, rat_lt), r <= br as !(br < r) */
static float der_scale(const Entry *s2, float w, unsigned *cost) {
  const unsigned n = T_N(s2->tag);
  const uint32_t uw = w_bits(&w);
  Ratio best, r;
  float bw = 0;
  int hb = 0;
  unsigned j;
  if (!w_normal(uw))
    return der_scale_f(s2, w, cost);
  for (j = 0; j < n; j++) {
    const uint32_t uc = w_bits(&s2->c[j].w);
    if (!w_normal(uc))
      return der_scale_f(s2, w, cost);
    rat_make(&r, uc, uw, s2->c[j].w, w);
    if (hb ? !rat_lt(&best, &r, cost) : rat_le2(&r)) {
      best = r;
      hb = 1;
      bw = s2->c[j].w;
    }
  }
  return hb ? bw : w;
}
#endif

/* derive's depth (above), at the place derive_place gave (*out, slot): the
 * other corners' candidates e[], en[]; ov (#197, NULL: none) a corner's
 * place (pixels from its pixel centre) where ov[v][2] is set, in place of
 * its candidate's: a resolved vertex is drawn at its key, or at a clamped
 * point's own place */
static int derive_depth(Table *tab, short *const *xy, const Cand *const *e, const unsigned *en,
                        int m, uint32_t slot, const float (*ov)[3], unsigned *cost, int *pick,
                        VCacheVert *out) {
  const float kx = xy[m][0] + 0.5f, ky = xy[m][1] + 0.5f;
  int idx[3], ni = 0, i, j;
  float sx[4], sy[4], z[4], x, y, w, d, q;
  for (i = 0; i < 4; i++)
    if (i != m)
      idx[ni++] = i;
  if (!choose(e, en, idx, 3, cost, pick))
    return 0;
  for (i = 0; i < 3; i++) {
    const int v = idx[i];
    if (ov && ov[v][2] != 0) {
      x = ov[v][0];
      y = ov[v][1];
    } else
      cand_pos(tab, &e[v][pick[v]], &x, &y);
    sx[v] = xy[v][0] + 0.5f + x;
    sy[v] = xy[v][1] + 0.5f + y;
    z[v] = e[v][pick[v]].w;
  }
  x = kx + out->dx;
  y = ky + out->dy;
  d = (sx[idx[1]] - sx[idx[0]]) * (sy[idx[2]] - sy[idx[0]]) -
      (sx[idx[2]] - sx[idx[0]]) * (sy[idx[1]] - sy[idx[0]]);
  if (!(d > 1e-3f || d < -1e-3f))
    return 0;
  {
    const float q0 = 1 / z[idx[0]], q1 = 1 / z[idx[1]], q2 = 1 / z[idx[2]];
    q = q0 + ((x - sx[idx[0]]) * ((q1 - q0) * (sy[idx[2]] - sy[idx[0]]) -
                                  (q2 - q0) * (sy[idx[1]] - sy[idx[0]])) +
              (y - sy[idx[0]]) * ((q2 - q0) * (sx[idx[1]] - sx[idx[0]]) -
                                  (q1 - q0) * (sx[idx[2]] - sx[idx[0]]))) /
                 d;
    cost[VCC_LOOK_DIV] += 4;
  }
  if (!(q > 0))
    return 0;
  w = 1 / q;
  cost[VCC_LOOK_DIV]++;
  if (slot) { /* the projection's own depth, at the scale the polygon uses */
#if RAT_REAL
    /* The host's x87: w here is 1 / q unrounded (the compiled code keeps it
     * on the x87 stack into this loop; base aaf2cf8's object), which a
     * float's bits can't give, so the ratios are divided as before (#225) */
    const Entry *const s2 = &tab->s[slot - 1];
    float bw = 0, br = 2.0f; /* other scales are 4 or 16 times off */
    for (j = 0; j < (int)T_N(s2->tag); j++) {
      const float r = ratio(s2->c[j].w, w);
      cost[VCC_LOOK_DIV]++;
      if (r <= br) {
        br = r;
        bw = s2->c[j].w;
      }
    }
    if (bw > 0)
      w = bw;
#else
    w = der_scale(&tab->s[slot - 1], w, cost);
#endif
  }
  w = flt(w);
  for (i = 0; i < 3; i++)
    if (!under4b(&w, &z[idx[i]]))
      return 0;
  out->w = w;
  return 1;
}

/* #386: a quad's corner found as the point its grid moved (grid_corner): which corner (-1: none), its
 * place (pixels from its pixel centre), its depths, and the entry of the projection that made it */
typedef struct {
  int i, ent;
  float dx, dy;
  unsigned n;
  Cand c[VC_CANDS];
} GridAt;

static const GridAt k_nogrid = {.i = -1};

/* derive (above): its place, then its depth, the others all found.
 * Returns 1, 2 (#202: the depth the projection's own), 3 (#217: no projection
 * taken, the depth a named one's), or 0. */
static int derive(int pres, Table *tab, uint32_t gen, short *const *xy, const Cand *const *e,
                  const unsigned *en, int m, const Sink *lk, unsigned *cost, int *pick,
                  VCacheVert *out, int *moved, int *snapped, const GridAt *g) {
  float ov[4][3] = {{0}}; /* (#386) */
  uint32_t slotf[4] = {0, 0, 0, 0}, slot;
  unsigned named[4], nnamed;
  Der *dr;
  int i;
  (void)pres;
  for (i = 0; i < 4; i++)
    if (i != m)
      slotf[i] = i == g->i ? (uint32_t)g->ent
                           : (uint32_t)(((const char *)e[i] - (const char *)tab->s) / sizeof(Entry));
  if (g->i >= 0) {
    ov[g->i][0] = g->dx;
    ov[g->i][1] = g->dy;
    ov[g->i][2] = 1;
  }
  derive_place(tab, gen, xy, slotf, m, lk, cost, out, &slot, &dr, 1, named, &nnamed);
  *moved = out->dx != 0 || out->dy != 0;
  *snapped = slot != 0;
  if (derive_depth(tab, xy, e, en, m, slot, g->i >= 0 ? (const float(*)[3])ov : NULL, cost, pick, out))
    return 1;
  if (slot) {
    /* #202: at the projection the order named, but the plane through the
     * other three gives no depth there (behind the eye, or past 4 times
     * theirs: big close quads whose corners the grid moved): that
     * projection's own candidates, chosen with the others' as for any
     * polygon whose every vertex was found */
    static const int k_all4[4] = {0, 1, 2, 3};
    const Cand *e2[4];
    unsigned en2[4];
    const Entry *const s2 = &tab->s[slot - 1];
    for (i = 0; i < 4; i++) {
      e2[i] = e[i];
      en2[i] = en[i];
    }
    e2[m] = s2->c;
    en2[m] = T_N(s2->tag);
    memset(pick, 0, sizeof(int) * 4);
    if (choose(e2, en2, k_all4, 4, cost, pick)) {
      out->w = flt(e2[m][pick[m]].w);
      pick[m] = 0;
      return 2;
    }
  } else if (nnamed) {
    /* #217: the order named projections but none was taken (two places, or
     * one under a key with different points: the grid's point moved onto
     * another's pixel), and the plane through the other three gives no
     * depth at the key (they lie on one line on screen: an edge-on piece;
     * or behind the eye, or past 4 times theirs). The vertex stays at the
     * place it has (the key's, or the one another polygon found, as its
     * neighbours draw it); its depth is a named projection's own, chosen
     * with the others' */
    static const int k_all4[4] = {0, 1, 2, 3};
    const Cand *e2[4];
    unsigned en2[4], nc = 0, j, q;
    Cand c[VC_CANDS];
    for (j = 0; j < nnamed; j++) {
      const unsigned r = named[j], k2 = LOG_E(ord_w(tab, r)); /* (#378: past the log too) */
      const Entry *const s2 = &tab->s[k2 == LOG_NONE ? 0 : k2];
      float x, y, w;
      int alt, cl, rk;
      if (k2 == LOG_NONE)
        continue; /* (#378: a place of no entry) */
      if (k2 == slotf[(m + 2) & 3] || k2 == slotf[(m + 1) & 3] || k2 == slotf[(m + 3) & 3])
        continue; /* a corner's own projection */
      lz_need(tab, lk, (int)k2);
      if (T_STATE(s2->tag) != E_VALID && T_STATE(s2->tag) != E_AMBIGUOUS)
        continue;
      rk = res_place(tab, s2, r, &x, &y, &w, &alt, &cl);
      if (!rk)
        continue;
      for (q = 0; q < (rk == 2 ? T_N(s2->tag) : 1u + (alt != 0)); q++) {
        float wd;
        unsigned d;
        if (rk == 2) { /* candidate 0's point: the candidates there (resolve's) */
          const Cand *const cm = &s2->c[q];
          if (cm->dy == FAR_MARK || s2->c[0].dy == FAR_MARK) {
            float cx, cy;
            cand_pos(tab, cm, &cx, &cy);
            if (!near8(cx, cy, x, y))
              continue;
          } else if (cm->dx - s2->c[0].dx > 32 || s2->c[0].dx - cm->dx > 32 ||
                     cm->dy - s2->c[0].dy > 32 || s2->c[0].dy - cm->dy > 32)
            continue;
          wd = cm->w;
        } else
          wd = q ? flt(w * (1.0f / 16)) : w;
        for (d = 0; d < nc; d++)
          if (same_depthb(&c[d].w, &wd, &cost[VCC_LOOK_DIV]))
            break;
        if (d == nc && nc < VC_CANDS) {
          c[nc].dx = c[nc].dy = 0;
          c[nc++].w = wd;
        }
      }
    }
    if (nc) {
      for (i = 0; i < 4; i++) {
        e2[i] = e[i];
        en2[i] = en[i];
      }
      e2[m] = c;
      en2[m] = nc;
      memset(pick, 0, sizeof(int) * 4);
      if (choose(e2, en2, k_all4, 4, cost, pick)) {
        out->w = flt(c[pick[m]].w);
        pick[m] = 0;
        return 3;
      }
    }
  }
  return 0;
}

/* Ambiguous keys (#181). Different points on one pixel: more than the
 * entry's four candidates (nearly all of them: far mobys, many of whose
 * vertices fall on a few pixels, and far ground, at a long draw distance),
 * so the key was never used and every polygon with such a vertex was drawn
 * affine. Its projections are all in the frame's log (lc holds the answer
 * of each made under the key once it had different points; the others are
 * candidate 0's point at one of its candidates' depths), so a polygon whose
 * other vertices are found takes, for that vertex, the projections under
 * its key near theirs in the frame's order: a renderer projects a model's
 * or a sector's points together and builds its polygons from them, so the
 * vertex's own projection is within the batch its neighbours' are in. Of
 * those, the polygon's depth choice (choose) picks as for any key with
 * several points. The position stays the key's integer one, as for every
 * key with different points (T_MULTI): the same for every polygon using it.
 *
 * Clamped points (#192). A clamped projection's point lies off its pixel
 * (the GTE's saturated SXY: one key for many points), so it can't be drawn
 * at the key. lc holds its own exact place too (LOG_CL; lfar when it
 * doesn't fit a candidate), and when the projections near the polygon's
 * others are all of one point (within 1/8 pixel of each other), the vertex
 * is drawn at that point's place: its oldest projection's, the same for
 * every polygon whose order names it (rx[v], rp[v]). With a clamped point
 * among several near ones it stays ambiguous: no place can be told.
 *
 * With a quad's vertex with no entry (#197, psx_vcache_poly), the
 * projection derive names for it counts as one of the polygon's found
 * vertices' places.
 *
 * Not resolved (the vertex stays ambiguous, the polygon affine): an
 * invalid projection among those near the others (the prim may be that
 * one; #192: one elsewhere in the frame doesn't count), a clamped point
 * among several near ones, more than RC_MAX depths, or a frame whose log is
 * full (with #383 enabled, only if a projection was lost). Before #192 a
 * key with more than 32
 * projections, any clamped or invalid one among them, or a clamped first
 * point stayed ambiguous too.
 *
 * Fills rc[v], rn[v] for each vertex v with amb[v] set (its entry ks[v]):
 * depths only (dx, dy 0), and rx[v] 1 with its place in rp[v] (pixels from
 * the pixel centre) for a clamped point, else 0 (the key's integer
 * position). *one: every such vertex had one point near the others in the
 * order. Returns 1, or 0 not resolved, with *why (RW_*, #197). */
#define RC_MAX 16
#define VC_NEAR 256 /* a batch: a sector's or a model's points (up to 255 a sector) */
#define RC_PTS 32   /* the near points kept to count them (#192: not a limit on projections) */

/* within 1/8 pixel (a candidate's 32/256: exact for those, as add_cand's) */
static inline int near8(float ax, float ay, float bx, float by) {
  return ax - bx <= 0.125f && bx - ax <= 0.125f && ay - by <= 0.125f && by - ay <= 0.125f;
}

/* #225: a place as the frame holds it: dx, dy (1/256 pixel from the pixel
 * centre, as a candidate's), or dy FAR_MARK and x, y (pixels: a far or lfar
 * place; x, y are set only then) */
typedef struct {
  int16_t dx, dy;
  float x, y;
} Pl;
static inline float pl_x(const Pl *p) { return p->dy == FAR_MARK ? p->x : p->dx * (1.0f / 256); }
static inline float pl_y(const Pl *p) { return p->dy == FAR_MARK ? p->y : p->dy * (1.0f / 256); }
/* candidate c's place (cand_pos's) */
static inline void cand_pl(const Table *t, const Cand *c, Pl *p) {
  p->dx = c->dx;
  p->dy = c->dy;
  if (c->dy == FAR_MARK) {
    p->x = t->far[(uint16_t)c->dx][0];
    p->y = t->far[(uint16_t)c->dx][1];
  }
}
/* near8 on two places (#225): neither far, on their 1/256 steps. As floats
 * they are those steps scaled by 2^-8, whose difference (17 bits at most) is
 * exact, so near8 is the same test, |ddx| and |ddy| <= 32. A far one:
 * near8. */
static inline int near8p(const Pl *a, const Pl *b) {
  if (__builtin_expect(a->dy != FAR_MARK && b->dy != FAR_MARK, 1)) {
    const int ddx = a->dx - b->dx, ddy = a->dy - b->dy;
    return ddx <= 32 && ddx >= -32 && ddy <= 32 && ddy >= -32;
  }
  return near8(pl_x(a), pl_y(a), pl_x(b), pl_y(b));
}

/* #237: res_pl (below) at a place past the log, from xl: the same answers
 * from its own lc and far places */
static __attribute__((noinline)) int xres_pl(const Table *tab, const Entry *en, unsigned r, Pl *p,
                                             float *w, int *alt, int *cl) {
  const Xlog *const xl = tab->xl;
  const unsigned xr = r - VC_LOG;
  if (!(xl->log[xr] & LOG_LC)) {
    if (!T_N(en->tag))
      return 0;
    cand_pl(tab, &en->c[0], p);
    *w = 0;
    *alt = 0;
    *cl = (en->tag & T_CLAMP) != 0;
    return 2;
  } else {
    const Cand *const l = &xl->lc[xr];
    const uint32_t u = w_bits(&l->w), mag = u & 0x7FFFFFFFu;
    if (mag - W_LO < 0x7F800000u - W_LO) {
      *alt = (int)(u >> 31);
      memcpy(w, &mag, sizeof mag);
    } else {
      if (l->w == 0)
        return 0;
      *alt = l->w < 0;
      *w = *alt ? -l->w : l->w;
    }
    p->dx = l->dx;
    p->dy = l->dy;
    if (l->dy == FAR_MARK) {
      p->x = xl->lfar[(uint16_t)l->dx][0];
      p->y = xl->lfar[(uint16_t)l->dx][1];
    }
    *cl = (xl->log[xr] & LOG_CL) != 0;
  }
  return 1;
}

/* Log place r under entry en: its point (*p, #225: as the frame holds it;
 * res_place below gives it in pixels from the pixel centre), its depth (0:
 * candidate 0's point, at its candidates' depths there), alt (a
 * maybe-precision depth: w / 16 too) and clamped. 0: no usable answer (an
 * invalid projection, or a first one with no candidate); 2: candidate 0's
 * point (w 0, #214: so the caller needn't compare w), else 1.
 *
 * #214: lc's depth is tested on its bits when it is a normal float (its
 * sign is alt, the rest its size: the float tests' answers), as the
 * float tests before for any other value (0, subnormal, infinite, NaN). */
static int res_pl(const Table *tab, const Entry *en, unsigned r, Pl *p, float *w, int *alt,
                  int *cl) {
  if (__builtin_expect(r >= VC_LOG, 0)) /* #237: a place past the log: xl's */
    return xres_pl(tab, en, r, p, w, alt, cl);
  if (!(VC_LOG_LD(tab, r) & LOG_LC)) { /* the first, or the first's point again */
    if (!T_N(en->tag))
      return 0;
    cand_pl(tab, &en->c[0], p);
    *w = 0;
    *alt = 0;
    *cl = (en->tag & T_CLAMP) != 0;
    return 2;
  } else {
    const Cand *const l = &tab->lc[r];
    const uint32_t u = w_bits(&l->w), mag = u & 0x7FFFFFFFu;
    if (__builtin_expect(mag - W_LO < 0x7F800000u - W_LO, 1)) {
      *alt = (int)(u >> 31);
      memcpy(w, &mag, sizeof mag);
    } else {
      if (l->w == 0)
        return 0;
      *alt = l->w < 0;
      *w = *alt ? -l->w : l->w;
    }
    p->dx = l->dx;
    p->dy = l->dy;
    if (l->dy == FAR_MARK) {
      p->x = tab->lfar[(uint16_t)l->dx][0];
      p->y = tab->lfar[(uint16_t)l->dx][1];
    }
    *cl = (VC_LOG_LD(tab, r) & LOG_CL) != 0;
  }
  return 1;
}

/* res_pl with the point in pixels from the pixel centre (x, y set unless 0) */
static inline int res_place(const Table *tab, const Entry *en, unsigned r, float *x, float *y,
                            float *w, int *alt, int *cl) {
  Pl p;
  const int rk = res_pl(tab, en, r, &p, w, alt, cl);
  if (rk) {
    *x = pl_x(&p);
    *y = pl_y(&p);
  }
  return rk;
}


#if VH_HOST_THREAD
/* #383: anchors are sorted from newest to oldest. Merge their neighborhoods
 * into at most four intervals. More than four just uses the normal walk.
 * Keep the first and last selected places and the two excluded neighbors.
 * A new interval can move between those neighbors without changing which
 * projections it selects. This also covers a gap with no selected place. */
enum { RESOLVE_SLOTS = 1024, RESOLVE_WINDOWS = 4 };
typedef struct {
  int low, high, above, first, last, below;
} ResolveWindow;
typedef struct {
  ResolveWindow w[RESOLVE_WINDOWS];
  unsigned n, pos;
} ResolveSelection;
typedef struct {
  ResolveSelection sel;
  int key, one;
  unsigned n;
  Cand depth[RC_MAX];
} ResolveAnswer;
struct ResolveCache {
  ResolveAnswer slot[RESOLVE_SLOTS];
};

static void resolve_reset(Table *tab) {
  unsigned i;
  for (i = 0; i < RESOLVE_SLOTS; i++)
    tab->resolve_cache->slot[i].n = 0;
}

static int resolve_windows(ResolveSelection *sel, const unsigned *anc, unsigned na) {
  unsigned j;
  sel->n = sel->pos = 0;
  for (j = 0; j < na; j++) {
    const int low = (int)anc[j] - VC_NEAR, high = (int)anc[j] + VC_NEAR;
    if (sel->n && high >= sel->w[sel->n - 1].low - 1) {
      sel->w[sel->n - 1].low = low;
      continue;
    }
    if (sel->n == RESOLVE_WINDOWS)
      return 0;
    sel->w[sel->n++] = (ResolveWindow){low, high, VC_NOSEQ + VC_NEAR, -1, -1, -VC_NEAR - 1};
  }
  /* Without anchors the first pass already takes every projection. */
  if (!na)
    sel->w[sel->n++] = (ResolveWindow){0, VC_NOSEQ, VC_NOSEQ + VC_NEAR, -1, -1, -VC_NEAR - 1};
  return 1;
}

static void resolve_visit(ResolveSelection *sel, int r) {
  unsigned j;
  while (sel->pos < sel->n && r < sel->w[sel->pos].low)
    sel->w[sel->pos++].below = r;
  if (sel->pos < sel->n) {
    ResolveWindow *w = &sel->w[sel->pos];
    if (r > w->high)
      w->above = r;
    else {
      if (w->first < 0)
        w->first = r;
      w->last = r;
    }
    for (j = sel->pos + 1; j < sel->n; j++)
      sel->w[j].above = r;
  }
}

static int resolve_same(const ResolveSelection *old, const ResolveSelection *next) {
  unsigned j;
  if (old->n != next->n)
    return 0;
  for (j = 0; j < old->n; j++) {
    const ResolveWindow *w = &old->w[j], *v = &next->w[j];
    if (v->low <= w->below || v->high >= w->above ||
        (w->first >= 0 && (v->low > w->last || v->high < w->first)))
      return 0;
  }
  return 1;
}
#endif

/* #302: a clamped point among several near ones (resolve, above: until
 * #302 such a vertex stayed ambiguous, its polygon affine and the vertex at
 * its key, which for a saturated projection lies tens of pixels from any of
 * its points). Seen at a long draw distance (the owner's 4x, Dark Hollow):
 * far mobys' vertices whose camera-space x or y saturated the GTE's IR1/IR2
 * (MobyDraw, SpecDraw, a few pixels wide at depths near 52,000), many on one
 * key, and models close to the eye crossing the 16:9 screen's edge (SX clamped
 * at -1024 or 1023; SpyroDraw, the dragons). Two ways a place is given:
 *  1. The key's places in the frame, every one (not only those near in the
 *     order), lie in a box at most VC_CLBOX pixels wide and high: the vertex
 *     is drawn at the box's centre, at most VC_CLBOX / 2 from its own point,
 *     and the same for every polygon this way takes (so they don't crack
 *     apart). Its depths stay those of the projections near the others, of
 *     which the polygon's depth choice picks, as for any ambiguous key.
 *  2. Else, of the points near in the order, exactly one has a depth under
 *     4 times each of the polygon's found vertices' (each has a candidate
 *     so): the vertex is drawn at that point's place (its oldest
 *     projection's, as #192's), with that point's depths only.
 * Otherwise it stays ambiguous (RW_CLAMP_SEV): no place can be told. All its
 * points near the others usually have about the same depth (one far model,
 * or one close one), so 2 rarely decides; what is left needs its renderer to
 * name each vertex's projection (as SpyroDraw does while clipped, #242).
 * Returns 1 or 2 (the way), 0 not placed; rc, rn: the depths (2 sets them),
 * rp the place. pass: resolve's (0: only the places near an anchor). */
#define SEV_PTS 8 /* the points near the others kept for way 2 (more: not placed) */

/* the depths a log place gives (resolve's loop), added to d[] unless already there */
static int sev_depths(const Entry *en, int rk, float x, float y, float w, int alt, const Table *tab,
                      Cand *d, unsigned *nd, unsigned *cost) {
  const Cand *const c = en->c;
  const unsigned nc = T_N(en->tag);
  unsigned m, j;
  for (m = 0; m < (rk == 2 ? nc : 1u + (alt != 0)); m++) {
    float wd;
    if (rk == 2) {
      if (c[m].dy == FAR_MARK || c[0].dy == FAR_MARK) {
        float cx, cy;
        cand_pos(tab, &c[m], &cx, &cy);
        if (!near8(cx, cy, x, y))
          continue;
      } else if (c[m].dx - c[0].dx > 32 || c[0].dx - c[m].dx > 32 || c[m].dy - c[0].dy > 32 ||
                 c[0].dy - c[m].dy > 32)
        continue;
      wd = c[m].w;
    } else
      wd = m ? flt(w * (1.0f / 16)) : w;
    for (j = 0; j < *nd; j++)
      if (same_depthb(&d[j].w, &wd, &cost[VCC_LOOK_DIV]))
        break;
    if (j < *nd)
      continue;
    if (*nd == RC_MAX)
      return 0;
    d[*nd].dx = d[*nd].dy = 0;
    d[*nd].w = wd;
    ++*nd;
  }
  return 1;
}

static int res_several(const Table *tab, const Entry *en, int k, const unsigned *anc, unsigned na,
                       int pass, const Cand *const *fe, const unsigned *fen, const int *amb, int n,
                       Cand *rc, unsigned *rn, float *rp, unsigned *cost, unsigned *seen) {
#if VH_HOST_THREAD
  const uint16_t *const prev = ord_prevs(tab);
#else
  const uint16_t *const prev = tab->prev;
#endif
  struct {
    float x, y, ox, oy;
    unsigned nd;
    Cand d[RC_MAX];
  } g[SEV_PTS];
  float x0 = 0, x1 = 0, y0 = 0, y1 = 0, x, y, w;
  unsigned r, a = 0, ng = 0, have = 0, t, m, fit = 0, gf = 0;
  int alt, cl, rk, j;
  for (r = tab->last[k]; r != VC_NOSEQ; r = prev[r]) { /* 1: the key's box */
    ++*seen;
    if (!res_place(tab, en, r, &x, &y, &w, &alt, &cl))
      continue;
    if (!have++) {
      x0 = x1 = x;
      y0 = y1 = y;
    } else {
      x0 = x < x0 ? x : x0;
      x1 = x > x1 ? x : x1;
      y0 = y < y0 ? y : y0;
      y1 = y > y1 ? y : y1;
    }
  }
  if (have && x1 - x0 <= VC_CLBOX && y1 - y0 <= VC_CLBOX) {
    rp[0] = flt((x0 + x1) * 0.5f);
    rp[1] = flt((y0 + y1) * 0.5f);
    return 1;
  }
  if (!fe)
    return 0;
  for (r = tab->last[k]; r != VC_NOSEQ; r = prev[r]) { /* 2: the points near, by depth */
    ++*seen;
    if (!pass && na) { /* (resolve's walk of the chain and the anchors) */
      while (a < na && anc[a] > r + VC_NEAR)
        a++;
      if (a == na)
        break;
      if (anc[a] + VC_NEAR < r)
        continue;
    }
    if (!(rk = res_place(tab, en, r, &x, &y, &w, &alt, &cl)))
      return 0;
    for (t = 0; t < ng; t++)
      if (near8(g[t].x, g[t].y, x, y))
        break;
    if (t == ng) {
      if (ng == SEV_PTS)
        return 0;
      g[ng].x = x;
      g[ng].y = y;
      g[ng++].nd = 0;
    }
    g[t].ox = x; /* its oldest so far */
    g[t].oy = y;
    if (!sev_depths(en, rk, x, y, w, alt, tab, g[t].d, &g[t].nd, cost))
      return 0;
  }
  for (t = 0; t < ng && fit < 2; t++) {
    int ok = 0;
    for (m = 0; m < g[t].nd && !ok; m++) {
      ok = 1;
      for (j = 0; j < n && ok; j++)
        if (!amb[j] && fe[j] && fen[j]) {
          unsigned q;
          for (q = 0; q < fen[j]; q++)
            if (under4b(&fe[j][q].w, &g[t].d[m].w))
              break;
          ok = q < fen[j];
        }
    }
    if (ok) {
      fit++;
      gf = t;
    }
  }
  if (fit != 1 || !g[gf].nd)
    return 0;
  for (m = 0; m < g[gf].nd; m++)
    rc[m] = g[gf].d[m];
  *rn = g[gf].nd;
  rp[0] = g[gf].ox;
  rp[1] = g[gf].oy;
  for (r = tab->last[k]; r != VC_NOSEQ; r = prev[r], ++*seen) /* its oldest (#192's) */
    if (res_place(tab, en, r, &x, &y, &w, &alt, &cl) && near8(g[gf].x, g[gf].y, x, y)) {
      rp[0] = x;
      rp[1] = y;
    }
  return 2;
}

static int resolve(Table *tab, uint32_t gen, const int *ks, const int *amb, int n,
                   Cand rc[4][RC_MAX], unsigned *rn, float rp[4][2], int *rx, unsigned *cost,
                   int *one, int *why, const Cand *const *fe, const unsigned *fen, int *sev) {
#if VH_HOST_THREAD
  const uint16_t *const prev = ord_prevs(tab);
#else
  const uint16_t *const prev = tab->prev;
#endif
  unsigned anc[32], na = 0, a;
  int i;
  *one = 1;
  *why = RW_FULL;
#if VH_HOST_THREAD
  if (tab->nlost || (tab->nlog >= VC_LOG && !s_resolve_full))
    return 0;
#else
  if (tab->nlog >= VC_LOG)
    return 0;
#endif
  log_index(tab, gen, cost);
  for (i = 0; i < n; i++) /* the places of the polygon's found vertices (#189: not a hand-over's) */
    if (!amb[i] && ks[i] >= 0) {
      unsigned r = tab->last[ks[i]], k;
      for (k = 0; r != VC_NOSEQ && k < 8 && na < 32; r = prev[r], k++) {
        /* #206: kept largest first, for the walk below */
        for (a = na++; a && anc[a - 1] < r; a--)
          anc[a] = anc[a - 1];
        anc[a] = r;
      }
    }
  for (i = 0; i < n; i++) {
    const Entry *const en = &tab->s[amb[i] ? ks[i] : 0]; /* (#189: a hand-over's ks is -1) */
    const Cand *const c = en->c;
    const unsigned nc = T_N(en->tag);
    Pl kp[RC_PTS], f = {0, 0, 0, 0}, p; /* (#225: near8p on the places as held) */
    float w;
    unsigned r, j, k, m, nk, nsel, pts, near = 0, seen = 0;
    int pass, alt, ccl, cl, onept, rk;
    if (!amb[i])
      continue;
    rx[i] = 0;
    sev[i] = 0;
#if VH_HOST_THREAD
    ResolveSelection sel;
    ResolveAnswer *answer = NULL;
    if (tab->nlog >= VC_LOG && resolve_windows(&sel, anc, na)) {
      if (!tab->resolve_tried) {
        tab->resolve_tried = 1;
        tab->resolve_cache = calloc(1, sizeof *tab->resolve_cache);
      }
      if (tab->resolve_cache) {
        answer = &tab->resolve_cache->slot[ks[i] % RESOLVE_SLOTS];
        if (answer->n && answer->key == ks[i] && (VH_MUTANT(83) || resolve_same(&answer->sel, &sel))) {
          if (VH_MUTANT(84)) /* drop a repeated selection */
            return 0;
          *one &= answer->one;
          rn[i] = answer->n;
          memcpy(rc[i], answer->depth, rn[i] * sizeof(Cand));
          continue;
        }
      }
    }
#endif
    /* The projections near the others in the order, or all of them if none
     * is (a second pass). #192: the whole chain, however long; only those
     * taken are kept, and only to count the points. */
    for (pass = 0;; pass++) {
      rn[i] = nk = nsel = pts = 0;
      cl = 0;
      onept = 1;
      a = 0;
      for (r = tab->last[ks[i]]; r != VC_NOSEQ; r = prev[r]) {
        seen++;
#if VH_HOST_THREAD
        if (answer && !pass)
          resolve_visit(&sel, (int)r);
#endif
        if (!pass && na) { /* only whether one is near counts (#193: not the nearest) */
          /* |r - anc[a]| <= VC_NEAR for some a. #206: the chain's places
           * fall and the anchors are largest first, so one walk of both:
           * an anchor past r + VC_NEAR is past every later r too, and the
           * first one left is the nearest above r - VC_NEAR if any is */
          while (a < na && anc[a] > r + VC_NEAR)
            a++;
          if (a == na)
            break; /* (none near the rest of the chain either) */
          if (anc[a] + VC_NEAR < r)
            continue;
        }
        near += !pass;
        if (!(rk = res_pl(tab, en, r, &p, &w, &alt, &ccl))) {
          *why = RW_INV_NEAR;
          return 0; /* invalid: the prim may be that one */
        }
        if (!nsel++)
          f = p;
        else if (!near8p(&f, &p))
          onept = 0;
        cl |= ccl;
        if (pts < 2) { /* one point (as add_cand) counted once (#193: past two, only that it isn't one) */
          for (k = 0; k < nk; k++)
            if (near8p(&kp[k], &p))
              break;
          pts += k == nk;
          if (nk < RC_PTS)
            kp[nk++] = p;
        }
        for (m = 0; m < (rk == 2 ? nc : 1u + (alt != 0)); m++) { /* (#214: rk 2, w 0) */
          float wd;
          if (rk == 2) { /* candidate 0's point: the candidates there */
            if (c[m].dy == FAR_MARK || c[0].dy == FAR_MARK) {
              Pl cp;
              cand_pl(tab, &c[m], &cp);
              if (!near8p(&cp, &p)) /* (p is c[0]'s: a far one, near8's floats) */
                continue;
            } else if (c[m].dx - c[0].dx > 32 || c[0].dx - c[m].dx > 32 ||
                       c[m].dy - c[0].dy > 32 || c[0].dy - c[m].dy > 32)
              continue;
            wd = c[m].w;
          } else
            wd = m ? flt(w * (1.0f / 16)) : w;
          for (j = 0; j < rn[i]; j++)
            if (same_depthb(&rc[i][j].w, &wd, &cost[VCC_LOOK_DIV]))
              break;
          if (j < rn[i])
            continue;
          if (rn[i] == RC_MAX)
            return 0;
          rc[i][rn[i]].dx = rc[i][rn[i]].dy = 0;
          rc[i][rn[i]].w = wd;
          rn[i]++;
        }
      }
      if (pass || !na || near)
        break;
    }
#if VH_HOST_THREAD
    if (answer && !cl) { /* clamped choices can also depend on the other vertices' depths */
      answer->sel = sel;
      answer->key = ks[i];
      answer->one = pts == 1 && near;
      answer->n = rn[i];
      memcpy(answer->depth, rc[i], rn[i] * sizeof(Cand));
    }
#endif
    if (pts != 1 || !near)
      *one = 0;
    if (cl) { /* a clamped point near: drawn at its place, if the order names it alone */
      if (!onept) { /* #302: among several */
        if (!(sev[i] = res_several(tab, en, ks[i], anc, na, pass, fe, fen, amb, n, rc[i], &rn[i],
                                   rp[i], cost, &seen))) {
          *why = RW_CLAMP_SEV;
          return 0;
        }
        rx[i] = 1;
        cost[VCC_LOOK_LINES] += seen;
        continue;
      }
      rx[i] = 1;
      rp[i][0] = pl_x(&f);
      rp[i][1] = pl_y(&f);
      for (r = tab->last[ks[i]]; r != VC_NOSEQ; r = prev[r], seen++) /* its oldest */
        if (res_pl(tab, en, r, &p, &w, &alt, &ccl) && near8p(&f, &p)) {
          rp[i][0] = pl_x(&p);
          rp[i][1] = pl_y(&p);
        }
    }
    cost[VCC_LOOK_LINES] += seen; /* a model: a line each */
  }
  return 1;
}


/* #216: (key, anchor)'s own point in tab's frame gen, if placed */
static const Ow *own_look(const Table *tb, uint32_t gen, uint32_t key, uint32_t anchor,
                          unsigned *probes, Touch *t) {
  uint32_t h = (key * 0x9E3779B1u ^ anchor * 0x85EBCA77u) >> 21 & (VC_OW - 1), pr;
  for (pr = 0; pr < 8; pr++, h = (h + 1) & (VC_OW - 1)) {
    const Ow *const o = &tb->ow[h];
    ++*probes;
    touch(t, offsetof(Table, ow) + (size_t)h * sizeof(Ow), sizeof(Ow));
    if (o->gen != gen)
      return NULL;
    if (o->key == key && o->anchor == anchor)
      return o->placed ? o : NULL;
  }
  return NULL;
}

/* #216: an own point's place (pixels from key's pixel centre) and depths,
 * from the projection it names, as resolve reads a log place: 1; 0 that
 * projection has no answer (the GTE could not give it: behind the eye);
 * -1 not usable (two points, or farther than lim from its key: 1024; #229:
 * 1048576 for a world piece's corner, whose clamped projection's own place
 * may lie far off the screen: a corner nearly level with the eye) */
static int own_point(const Table *tab, const Sink *k, const Ow *o, uint32_t key, float *dx,
                     float *dy, Cand *c, unsigned *nc, float lim) {
  const Entry *en;
  float x, y, w;
  int e, alt, cl, rk;
  unsigned m, n = 0;
  if (o->dead || o->r >= ord_n(tab)) /* (#237: past the log too) */
    return -1;
  e = (int)LOG_E(ord_w(tab, o->r));
  en = &tab->s[e];
  lz_need(tab, k, e);
  rk = res_place(tab, en, o->r, &x, &y, &w, &alt, &cl);
  if (!rk)
    return 0;
  if (rk == 2) { /* candidate 0's point: the candidates there (resolve's) */
    for (m = 0; m < T_N(en->tag); m++) {
      const Cand *const cm = &en->c[m];
      if (cm->dy == FAR_MARK || en->c[0].dy == FAR_MARK) {
        float cx, cy;
        cand_pos(tab, cm, &cx, &cy);
        if (!near8(cx, cy, x, y))
          continue;
      } else if (cm->dx - en->c[0].dx > 32 || en->c[0].dx - cm->dx > 32 ||
                 cm->dy - en->c[0].dy > 32 || en->c[0].dy - cm->dy > 32)
        continue;
      c[n].dx = c[n].dy = 0;
      c[n++].w = cm->w;
    }
  } else {
    c[n].dx = c[n].dy = 0;
    c[n++].w = w;
    if (alt) {
      c[n].dx = c[n].dy = 0;
      c[n++].w = flt(w * (1.0f / 16));
    }
  }
  if (!n)
    return 0;
  x = flt(x + ((short)(en->key & 0xFFFF) + 0.5f) + (float)o->ox - ((short)(key & 0xFFFF) + 0.5f));
  y = flt(y + ((short)(en->key >> 16) + 0.5f) + (float)o->oy - ((short)(key >> 16) + 0.5f));
  if (!(x < lim && x > -lim && y < lim && y > -lim))
    return -1;
  *dx = x;
  *dy = y;
  *nc = n;
  return 1;
}

/* #229: (key, anchor)'s world point kept as its piece's own (Sp) in tab's
 * frame gen: its place (pixels from key's pixel centre) and depths into c:
 * 1; -1 none usable (none, or two different points) */
static int sp_point(const Table *tb, uint32_t gen, uint32_t key, uint32_t anchor, float *dx,
                    float *dy, Cand *c, unsigned *nc, int *ent, unsigned *probes, Touch *t) {
  uint32_t h = (key * 0x9E3779B1u ^ anchor * 0x85EBCA77u) >> 21 & (VC_SP - 1), pr;
  unsigned j;
  for (pr = 0; pr < 8; pr++, h = (h + 1) & (VC_SP - 1)) {
    const Sp *const o = &tb->sp[h];
    ++*probes;
    touch(t, offsetof(Table, sp) + (size_t)h * sizeof(Sp), sizeof(Sp));
    if (o->gen != gen)
      return -1;
    if (o->key == key && o->anchor == anchor) {
      if (!o->placed || o->dead || !o->n)
        return -1;
      *dx = o->dx;
      *dy = o->dy;
      *ent = o->r != SP_NOR && o->r < ord_n(tb) ? (int)LOG_E(ord_w(tb, o->r)) : -1; /* (#237) */
      for (j = 0; j < o->n; j++) {
        c[j].dx = c[j].dy = 0;
        c[j].w = o->w[j];
      }
      *nc = o->n;
      return 1;
    }
  }
  return -1;
}

/* #312: a polygon found whole whose depths no choice brings under 4 times
 * apart (spread: drawn affine next to perspective-correct neighbours). The
 * 4x test is for candidates of one point at other scales and other points
 * on one pixel; two kinds failed it that the data can place:
 *  - (a) MobyDraw, every vertex one candidate (each its own projection, the
 *    entries' only point): large models close to the eye, depths about 220
 *    to 885 a quad (and down to 1 at a clamped near corner, 460 times
 *    apart), strips of them frame after frame: real geometry. The moby renderer mixes no scales (only the world's
 *    precision path does) and with one candidate each there is nothing to
 *    choose: drawn with those depths. Its sprites' corners are hand-overs
 *    (ent), never this.
 *  - (b) EnvDraw: a corner the grid moved (env_hand.c GridCorrect) onto a
 *    key where another point, about 6 times deeper, was projected, so the
 *    corner found that one. Its own projection is kept under (key,
 *    VCD_MOVED) (#229, NameMoved); with it in place of the entry the
 *    choice fits: the corner is drawn there, at its own projection, as a
 *    corner the grid moved onto a key with no entry is (#229).
 * ent: the vertices found at an entry of their own (not a hand-over).
 * Returns 0 (drawn affine, as before) or 0x10, with the vertices placed at
 * a moved corner's own projection in bits 0-3, their places and depths in
 * ov[], the others' picks in pick[]. Only polygons drawn affine before come
 * here, and it reads the table only. */
static __attribute__((noinline)) unsigned spread_fix(int pres, const Table *tab, uint32_t gen,
                                                     short *const *xy, int n,
                                                     const Cand *const *e, const unsigned *en,
                                                     unsigned ent, unsigned *cost, int *pick,
                                                     VCacheVert *ov) {
  static const int k_all[4] = {0, 1, 2, 3};
  const int cx = cx_find(tab, gen, xy[0]);
  int i;
  if (cx == VCX_MOBY && ent == (1u << n) - 1) {
    for (i = 0; i < n && en[i] == 1; i++)
      ;
    if (i < n)
      return 0;
    memset(pick, 0, sizeof(int) * 4);
    OP_ADD(pres, OP_SPR_MOBY, 1);
    return 0x10;
  }
  if (cx == VCX_ENV) {
    const Cand *e2[4];
    unsigned en2[4], m = 0, mv = 0;
    /* #397: SplitLast can put a midpoint on a distant projection's
     * pixel. With another corner already handed over, this triangle
     * reached choose() without needing #229's missing-point lookup.
     * Match the GT3's own keys and UVs before trusting a split point. */
    const int split = n == 3 && ent != 7 &&
                      (uintptr_t)xy[1] - (uintptr_t)xy[0] == 3 * sizeof(uint32_t) &&
                      (uintptr_t)xy[2] - (uintptr_t)xy[1] == 3 * sizeof(uint32_t);
    uint32_t piece = 0;
    if (split)
      for (i = 0; i < 3; i++) {
        const uint32_t key = (uint16_t)xy[i][0] | (uint32_t)(uint16_t)xy[i][1] << 16;
        piece ^= VCD_PIECE_V(key, xy[i][2], i);
      }
    Cand oc[4][VC_CANDS];
    for (i = 0; i < n; i++) {
      const uint32_t key = (uint16_t)xy[i][0] | (uint32_t)(uint16_t)xy[i][1] << 16;
      unsigned nc;
      int r = -1, oent;
      Touch t = TOUCH0;
      e2[i] = e[i];
      en2[i] = en[i];
      if (ent & 1u << i)
        r = sp_point(tab, gen, key, VCD_MOVED, &ov[i].dx, &ov[i].dy, oc[i], &nc, &oent,
                     &cost[VCC_LOOK_PROBES], &t);
      if (split && (ent & 1u << i) && r != 1)
        r = sp_point(tab, gen, key, VCD_CORNER(piece, i), &ov[i].dx, &ov[i].dy, oc[i], &nc, &oent,
                     &cost[VCC_LOOK_PROBES], &t);
      cost[VCC_LOOK_LINES] += t.n;
      if (r == 1) {
        e2[i] = oc[i];
        en2[i] = nc;
        mv |= 1u << i;
        m++;
      }
    }
    if (m && choose(e2, en2, k_all, n, cost, pick)) {
      for (i = 0; i < n; i++)
        if (mv & 1u << i) {
          ov[i].w = oc[i][pick[i]].w;
          pick[i] = 0; /* (not one of the entry's candidates) */
        }
      OP_ADD(pres, OP_SPR_MOVED, 1);
      OP_ADD(pres, OP_SPR_MOVED_V, m);
      return 0x10 | mv;
    }
    memset(pick, 0, sizeof(int) * 4);
  }
  return 0;
}

/* #336: a near model at the GTE's capped divide.
 *
 * Nearer than H / 2 the GTE's quotient H / SZ3 stays at 0x1FFFF / 65536
 * (just under 2; FLAG bit 17), so on the PS1 whatever is nearer is drawn
 * with no more perspective: a vertex at x lands at OFX + x * 2. The moby
 * and Spyro renderers cull their faces (NCLIP) and sort them on those
 * points. The cache draws a clamped vertex at its exact place (#178, D195:
 * the world's big ground quads, which the capped points tear), and for a
 * model that shows faces the game culled for the other places: a gem's
 * front shell without its back, over the ground, and torn mobys.
 *
 * So a model's polygon (MobyDraw, LitDraw, SpecDraw, SpyroDraw) has each
 * vertex nearer than the cap drawn where the GTE put it, before its
 * rounding: with k = z * QD / H (under 1), the exact place P moves to
 * OF + (P - OF) * k, at the depth where H / z is the cap, H / QD. That is
 * the exact projection's with z held at H / QD, so
 *  - place and depth are continuous there (k = 1): nothing jumps as a model
 *    comes nearer;
 *  - a vertex past the cap keeps its exact place and depth, the same in
 *    each of the model's polygons: no cracks between them;
 *  - a vertex with no projection (behind the eye) is drawn at its key, the
 *    capped place too.
 * A vertex clamped in X, Y or Z alone keeps its exact place (D195, D296);
 * so do the world, the shadows and a moby's sprites (sized by their real
 * depth). H, OFX and OFY are the table's (near_note); a polygon with a
 * vertex whose capped place isn't its key's is left alone (OP_NR_OFF: other
 * registers).
 *
 * Only the polygon's answers change, after its lookup: nothing the table
 * holds, no choice and no count. c: the vertices' answers; zd: the depth of
 * each one's place (0: none), own 0 where the place is the key itself (only
 * the depth changes); r: their references, VREF_CLAMP dropped where the key
 * is the capped place's pixel. Returns whether anything changed. */
#define NEAR_QD ((float)0x1FFFF * (1.0f / 65536))
#define NEAR_TOL 4.0f /* pixels from the key's centre (the GTE's x and y truncated, times 2; D289's box) */
static __attribute__((noinline)) int near_model(int pres, const Table *tab, uint32_t gen,
                                                short *const *xy, int n, VCacheVert *c,
                                                const float *zd, const int *own, int persp,
                                                uint32_t *r) {
  const int hi = __atomic_load_n(&tab->nr_h, __ATOMIC_RELAXED);
  const float h = (float)hi, ox = (float)__atomic_load_n(&tab->nr_ofx, __ATOMIC_RELAXED) * (1.0f / 65536),
              oy = (float)__atomic_load_n(&tab->nr_ofy, __ATOMIC_RELAXED) * (1.0f / 65536);
  VCacheVert v[4];
  int i, cx, m = 0, past = 0;
  for (i = 0; i < n; i++)
    m += zd[i] > 0 && zd[i] * NEAR_QD < h;
  if (!m || VH_MUTANT(4))
    return 0;
  cx = cx_find(tab, gen, xy[0]);
  if (cx != VCX_MOBY && cx != VCX_LIT && cx != VCX_SPEC && cx != VCX_SPYRO)
    return 0;
  for (i = 0; i < n; i++) {
    const float k = zd[i] * NEAR_QD / h;
    const int sx = xy[i][0], sy = xy[i][1];
    v[i] = c[i];
    if (!(zd[i] > 0) || !(k < 1.0f)) {
      past += zd[i] > 0;
      continue;
    }
    if (own[i]) {
      const float x0 = (float)sx + 0.5f - ox, y0 = (float)sy + 0.5f - oy;
      const float dx = (x0 + c[i].dx) * k - x0, dy = (y0 + c[i].dy) * k - y0;
      if ((dx > NEAR_TOL && sx < 1023) || (dx < -NEAR_TOL && sx > -1024) ||
          (dy > NEAR_TOL && sy < 1023) || (dy < -NEAR_TOL && sy > -1024)) {
        OP_ADD(pres, OP_NR_OFF, 1);
        return 0;
      }
      v[i].dx = flt(dx);
      v[i].dy = flt(dy);
    }
    if (persp && !VH_MUTANT(5))
      v[i].w = flt(h * (1.0f / NEAR_QD));
  }
  for (i = 0; i < n; i++) {
    if (zd[i] > 0 && zd[i] * NEAR_QD < h && xy[i][0] > -1024 && xy[i][0] < 1023 &&
        xy[i][1] > -1024 && xy[i][1] < 1023)
      r[i] &= ~VREF_CLAMP;
    c[i] = v[i];
  }
  OP_ADD(pres, cx == VCX_MOBY  ? OP_NR_MOBY
               : cx == VCX_LIT  ? OP_NR_LIT
               : cx == VCX_SPEC ? OP_NR_SPEC
                                : OP_NR_SPYRO, 1);
  OP_ADD(pres, OP_NR_V, m);
  if (past)
    OP_ADD(pres, OP_NR_MIXED, 1);
  return 1;
}

int psx_vcache_polys;

/* #386: with grid_corner=1, a world quad's corner its grid moved is found at its own projection,
 * whatever has an entry at its pixel. GridCorrect (env_hand.c) moves the centre of a face's 3x3
 * points, or the four inner ones of its 5x5, on the screen; the entry there, if any, is another
 * point's: a model's vertex (Spyro's tail tip, with handover=0), a neighbour's corner. Only a corner
 * with no entry was asked of the order before (derive), so the ground took the model's point and tore.
 *
 * The renderer named the moved point under its new key (NameMoved, #229), but a key doesn't say
 * whether this polygon's corner is that point or one really projected there. The order does: a grid's
 * points are projected one after another, and its pieces are always written t, t + 1, t + w, t + w + 1
 * (Subdiv2x2Quad, Subdiv4x4Quad; w 3 or 5, by the name's place back: 4 is the 3x3's centre, 6, 8, 16
 * and 18 the 5x5's; NameMoved passes no other, and Sp's five bits of it hold them all), here the
 * walk's corners 0 1 3 2. So each other corner's place in the order is known. Two of the three must
 * have been projected there, and the third not be another point of the same grid: two corners on one
 * pixel are the moved point and its neighbour, and only one fits. A piece has one moved point at
 * most. The triangles along a grid's edge have none (D_8006CF98, D_8006CFC8: points of its rim only).
 *
 * The pieces round a moved point must all find it, or it tears there. They do, each of the three
 * being where the order says: also one the full table had no entry for (level 51: up to 2,109 keys a
 * frame), which counts as in place, since nothing says it isn't. If the new pixel itself is such a
 * key, some other point without an entry lies there and none is taken (moved_place's rule, #378).
 *
 * Two grids' corners moved onto one pixel, each to its own place, leave the name dead: as before. */
static inline int grid_named(const Table *tb, uint32_t gen, short *const *xy) {
  int i;
  if (tb->gk_gen != gen)
    return 0;
  for (i = 0; i < 4; i++) {
    const unsigned b = gk_bit((uint16_t)xy[i][0] | (uint32_t)(uint16_t)xy[i][1] << 16);
    if (tb->gk[b / 32] >> b % 32 & 1)
      return 1;
  }
  return 0;
}

static __attribute__((noinline)) int grid_corner(int pres, short *const *xy, const Sink *lk,
                                                 unsigned *cost, GridAt *g) {
  static const int k_off[3][4] = {{0, 1, 4, 3}, {0, 1, 6, 5}, {0, 1, 3, 4}};
  Table *const tb = (Table *)(pres || !s_rtab ? s_rec[pres ? VC_PRES : VC_LOGIC].tab : s_rtab);
  const uint32_t gen = pres || !s_rtab ? s_rec[pres ? VC_PRES : VC_LOGIC].gen : s_rgen;
  VcGridStats *const gs = &g_vc_grid_stats[pres];
  Touch t = TOUCH0;
  int i, j, ks[4], none[4], asked = 0;
  if (cx_find(tb, gen, xy[0]) != VCX_ENV)
    return 0;
  GS_ADD(gs->quads);
  for (i = 0; i < 4; i++) {
    const uint32_t key = (uint16_t)xy[i][0] | (uint32_t)(uint16_t)xy[i][1] << 16;
    const unsigned b = gk_bit(key);
    const Sp *o;
    const int *off;
    const uint16_t *prev;
    unsigned hits = 0;
    const short *support = NULL;
    int last, bad = 0;
    if (!(tb->gk[b / 32] >> b % 32 & 1))
      continue;
    if (__builtin_expect(tb->ndrop != 0, 0) && drop_has(tb, key) && !VH_MUTANT(65)) /* (65: taken all the same) */
      continue;
    o = sp_slot(tb, gen, key, VCD_MOVED, 0, &cost[VCC_LOOK_PROBES], &t);
    if (!o || !o->placed || o->dead || !o->n || o->r >= ord_n(tb) || LOG_E(ord_w(tb, o->r)) == LOG_NONE)
      continue;
    if (!asked++) { /* the corners' own entries, and the order by entry */
      const Table *lt;
      for (j = 0; j < 4; j++) {
        const uint32_t kj = (uint16_t)xy[j][0] | (uint32_t)(uint16_t)xy[j][1] << 16;
        ks[j] = look(pres, kj, &cost[VCC_LOOK_PROBES], &t, &lt);
        if (ks[j] < 0 && s_ov && tb->ov_gen == gen) /* (#221) */
          ks[j] = ov_find(tb, gen, kj, 0, 0, &cost[VCC_LOOK_PROBES]);
        none[j] = ks[j] < 0 && tb->ndrop && drop_has(tb, kj) && !VH_MUTANT(64); /* (64: counts as not in place) */
      }
      log_index(tb, gen, cost);
      GS_ADD(gs->asked);
    }
    prev = ord_prevs(tb);
    off = k_off[VH_MUTANT(59) ? 2 : o->back != 4 && !VH_MUTANT(61)]; /* (59: the last two the other way round; 61: always a row of 3) */
    last = o->back == 4 ? 8 : 24;
    for (j = 0; j < 4; j++) {
      const int want = off[j] - off[i], first = (int)o->r + o->back - last; /* (the grid's first place) */
      int hit = 0, in = 0, m = 0;
      unsigned q;
      if (j == i)
        continue;
      if (ks[j] < 0 && !none[j])
        continue;
      /* its projections, the last first, down to the grid's: however many models' points or
       * later faces' lie on that pixel (level 51 has nine; mutant 63 stops after eight). They end: ord_prevs (only mutant 31's go round) */
      for (q = none[j] ? VC_NOSEQ : tb->last[ks[j]]; q != VC_NOSEQ && (int)q >= first && !(VH_MUTANT(63) && m == 8) && !(VH_MUTANT(31) && m == 4096); q = prev[q], m++) {
        const int d = (int)q - (int)o->r;
        hit |= d == want;
        in |= d <= o->back; /* a point of this grid */
      }
      bad |= in && !hit;
      /* An edge-on grid can project two corners to one pixel. Check both
       * positions for conflicts, but require two distinct supporting pixels. */
      if (hit || none[j]) {
        if (!support) {
          support = xy[j];
          hits = 1;
        } else if (VH_MUTANT(82) || support[0] != xy[j][0] || support[1] != xy[j][1])
          hits = 2;
      }
    }
    if (hits < (VH_MUTANT(58) ? 1u : 2u) || (bad && !VH_MUTANT(60))) /* (58: one is enough; 60: whatever else is there) */
      continue;
    if (g->i >= 0 && !VH_MUTANT(62)) { /* two: neither (62: the second) */
      g->i = -1;
      GS_ADD(gs->twice);
      break;
    }
    g->i = i;
    g->ent = (int)LOG_E(ord_w(tb, o->r));
    g->dx = o->dx;
    g->dy = o->dy;
    g->n = o->n;
    for (j = 0; j < (int)o->n; j++) {
      g->c[j].dx = g->c[j].dy = 0;
      g->c[j].w = o->w[j];
    }
  }
  cost[VCC_LOOK_LINES] += t.n;
  if (g->i < 0)
    return 0;
  lz_need(tb, lk, g->ent); /* (derive reads its place: #193) */
  GS_ADD(gs->found);
  return 1;
}

/* The whole lookup (psx_vcache_poly's counts of the polygon already made):
 * every polygon until #233; since, those found_fast doesn't take (below) */
static __attribute__((noinline)) void poly_full(void *vertex_, short *const *xy, int n,
                                                VCacheVert *side, const GridAt *g) {
  static const int k_all[4] = {0, 1, 2, 3};
  GrVertex *const vertex = (GrVertex *)vertex_;
  const Cand *e[4];   /* each vertex's candidates, NULL: not found */
  uint32_t et[4];     /* and its slot's tag */
  unsigned en[4];     /* how many */
  uint32_t ref[4], persp = VREF_PERSP;
  const Table *ptab = NULL; /* the table its vertices were looked up in (the same for each) */
  int i, pick[4] = {0, 0, 0, 0};
  int inv = 0, clamp = 0; /* a vertex's key invalid; a clamped vertex found (#178) */
  /* vertices with no entry (#183): the last one, how many; and all not found */
  int none = -1, nnone = 0, nmiss = 0;
  int der = 0, der_moved = 0, der_snap = 0; /* the one with no entry derived (#183) */
  /* vertices whose key is ambiguous (#181): their entries, how many */
  int ks[4] = {0, 0, 0, 0}, amb[4] = {0, 0, 0, 0}, nambig = 0;
  Cand rc[4][RC_MAX];
  unsigned rn[4];
  int res = 0; /* those resolved */
  int rwhy = -1; /* ... why not, when resolve ran (#197, RW_*) */
  /* ... those whose order named a clamped point alone, and its place (#192) */
  float rp[4][2];
  int rx[4] = {0, 0, 0, 0}, sev[4] = {0, 0, 0, 0}; /* (#302: res_several's way) */
  VCacheVert dv = {0, 0, 1};
  /* vertices with no entry their renderer handed over (#189): its
   * hand-over, and those used */
  const Hk *hkc[4] = {NULL, NULL, NULL, NULL}, *hk[4] = {NULL, NULL, NULL, NULL};
  int hkfr[4] = {0, 0, 0, 0}; /* #215: hkc is a cut's place at its own fraction */
  int nflat = 0; /* ... those with a place only */
  int nhk = 0;
  /* #216: vertices with no entry; those found from their renderer's own
   * point, its place and depths; and those whose own point has no
   * projection (exempt) */
  int noent[4] = {0, 0, 0, 0}, ow[4] = {0, 0, 0, 0}, nnp = 0, npv[4] = {0, 0, 0, 0};
  float owp[4][2];
  Cand oc[4][VC_CANDS];
  unsigned mk = 0; /* #378: (a bit each) left with none, drawn where its key says (moved_place) */
  float mkp[4][2];
  int gflat = 0;
  int spown = 0; /* #336: a moby sprite's, found at its own points */
  /* Whose polygon: the presenter's inline (s_pres), the presenter's on its
   * own thread (a vertex outside the game's walk's buffer while one of its
   * frames is open, #162; the logic draw's walk never reads s_pres_async),
   * or the logic draw's */
  const GrVertex *const gvb = s_pres ? NULL : psx_gpu_game_walk()->vb; /* (#206: asked once) */
  const int async = !s_pres && !(vertex >= gvb && vertex < gvb + MAX_VERTEX_BUFFER_SIZE) &&
                    s_pres_async;
  const int pres = s_pres || async;
  VCacheStats *const st = &g_vcache_stats[pres];
  unsigned *const work = async ? g_vcache_pres_work : g_vcache_work;
  unsigned *const cost = COST(work);
  /* where the maths of projections worked out here goes (#179): the
   * presenter's as its lookups', the logic draw's walk's own block (the
   * game thread's when it walks inside DrawOTag) */
  const Sink lk = pres ? (Sink){work, cost, st, NULL, &s_pres_lc_line}
                       : s_rtab ? (Sink)SINK_ACC(1) : (Sink)SINK_ACC(0);

  for (i = 0; i < n; i++) {
    uint32_t key = (uint16_t)xy[i][0] | (uint32_t)(uint16_t)xy[i][1] << 16;
    Touch t = TOUCH0;
    const Table *tab;
    int k;
    uint32_t tag;
    if (i == g->i) { /* #386: the point its grid moved */
      ptab = pres || !s_rtab ? s_rec[pres ? VC_PRES : VC_LOGIC].tab : s_rtab;
      e[i] = g->c;
      en[i] = g->n;
      et[i] = 0;
      ref[i] = VREF_POLY | ((uint32_t)g->ent + 1);
      st->hits++;
      continue;
    }
    k = look(pres, key, &cost[VCC_LOOK_PROBES], &t, &tab);
    if (k < 0 && s_ov &&
        tab->ov_gen == (pres || !s_rtab ? s_rec[pres ? VC_PRES : VC_LOGIC].gen : s_rgen)) {
      /* #221: a vertex with no entry in the slots: its record's in the
       * overflow if its probe ran out (only this reads it, and only in a
       * frame whose records made one). #379: any polygon's, not only
       * SkyDraw's (mutant 28) */
      const uint32_t g = tab->ov_gen;
      if ((!VH_MUTANT(28) || cx_find(tab, g, xy[0]) == VCX_SKY) &&
          (k = ov_find((Table *)tab, g, key, 0, 0, &cost[VCC_LOOK_PROBES])) >= 0)
        st->ov_found++;
    }
    if (k >= 0)
      lz_need(tab, &lk, k); /* the projections kept under it (#193, #179) */
    tag = k >= 0 ? VC_TAG_LD(&tab->s[k]) : 0;
    ptab = tab;
    ref[i] = VREF_POLY;
    if (k >= 0 && T_STATE(tag) == E_VALID && T_N(tag)) {
      touch(&t, (size_t)k * sizeof(Entry) + offsetof(Entry, c), sizeof(Cand) * T_N(tag));
      if (tab->s[k].c[0].dy == FAR_MARK && !(tag & T_MULTI)) /* its position, below */
        touch(&t, offsetof(Table, far) + (size_t)(uint16_t)tab->s[k].c[0].dx * sizeof tab->far[0],
              sizeof tab->far[0]);
      clamp |= (tag & T_CLAMP) != 0;
      e[i] = tab->s[k].c;
      et[i] = tag;
      en[i] = T_N(tag);
      ref[i] |= (uint32_t)k + 1;
      st->hits++;
      if (!(tag & T_SRC) != !pres)
        st->other++;
    } else {
      e[i] = NULL;
      et[i] = 0;
      en[i] = 0;
      persp = 0;
      nmiss++;
      if (k < 0) {
        none = i;
        nnone++;
        noent[i] = 1; /* #216 */
        /* its renderer's hand-over, if any (#189; used below); else its
         * cut's place at its own fraction (#215, fr: hkfr) */
        const uint32_t hgen = pres || !s_rtab ? s_rec[pres ? VC_PRES : VC_LOGIC].gen : s_rgen;
        hkc[i] = hk_look(tab, hgen, key, &cost[VCC_LOOK_PROBES], &t);
        if (!hkc[i] && (hkc[i] = fr_look(tab, hgen, key, &cost[VCC_LOOK_PROBES], &t)) != NULL)
          hkfr[i] = 1;
      } else if (T_STATE(tag) == E_INVALID) {
        work[3]++;
        st->miss_invalid++;
        inv = 1;
      } else { /* counted below, if not resolved */
        ks[i] = k;
        amb[i] = 1;
        nambig++;
      }
    }
    cost[VCC_LOOK_LINES] += t.n;
  }
  if (n == 4 && nnone == 1 && nmiss == 1) {
    /* a quad with one vertex the renderer moved on screen (#183) */
    const uint32_t gen = pres || !s_rtab ? s_rec[pres ? VC_PRES : VC_LOGIC].gen : s_rgen;
    der = derive(pres, (Table *)ptab, gen, xy, e, en, none, &lk, cost, pick, &dv, &der_moved,
                 &der_snap, g);
    if (der) {
      st->der_own += der == 2; /* #202 */
      st->der_named += der == 3; /* #217 */
      der = 1;
      persp = VREF_PERSP;
      st->hits++;
      st->derived++;
      st->der_snap += der_snap != 0;
    } else
      memset(pick, 0, sizeof pick); /* as before: drawn affine */
  }
  if (!der && nnone) {
    /* #189: vertices with no entry that their renderer handed over (after
     * #183's derivation, which keeps its quads): its place and depths, its
     * slot 0 */
    int pass, spr = -1; /* #243: a moby sprite's corners usable here (-1: not asked yet) */
    for (pass = 0; pass < 2; pass++) {
      /* #215: a cut's place at its own fraction after the hand-overs, and
       * only where #197 below wouldn't take the polygon (its one vertex
       * with no entry and its ambiguous ones): every polygon found before
       * is found as it was. Only for the portal sky's polygons (or one the
       * frame names no renderer for: until #244 the Vita's gate filed the
       * sky's there, and a portal face's too, which it then placed): a
       * place is a pixel's, and another renderer's vertex with no entry
       * may share it */
      if (pass && (!nnone || (n == 4 && nambig && nnone == 1 && !nhk && !inv &&
                              nmiss == nambig + 1)))
        break;
      if (pass) { /* and not for another renderer's polygon at the cut's pixel (a glow's) */
        const int cx = cx_find(ptab, pres || !s_rtab ? s_rec[pres ? VC_PRES : VC_LOGIC].gen : s_rgen,
                               xy[0]);
        if (cx != VCX_PORTAL_SKY && cx != VCX_PORTAL_SKY_FOG && cx != VCX_OUTSIDE &&
            cx != VCX_UNMARKED)
          break;
        /* #230: a vertex hk and fr leave with none: its cut's fallback */
        for (i = 0; i < n; i++)
          if (!e[i] && noent[i] && !hkc[i]) {
            const uint32_t key = (uint16_t)xy[i][0] | (uint32_t)(uint16_t)xy[i][1] << 16;
            Touch t = TOUCH0;
            hkc[i] = fr_look(ptab,
                             pres || !s_rtab ? s_rec[pres ? VC_PRES : VC_LOGIC].gen : s_rgen,
                             FR_ALT(key), &cost[VCC_LOOK_PROBES], &t);
            if (hkc[i]) {
              hkfr[i] = 1;
              st->fa_found++;
            }
            cost[VCC_LOOK_LINES] += t.n;
          }
      }
      for (i = 0; i < n; i++)
        if (!e[i] && hkc[i] && !hkc[i]->asrc && hkfr[i] == pass) {
          if (hkc[i]->who == VCD_MOBY_SPRITE && !hkfr[i]) {
            /* #243: a moby sprite's corner only for a MobyDraw or SpecDraw
             * polygon, and not where #197 below would take the polygon
             * (its one vertex with no entry and its ambiguous ones: a
             * sprite a pixel high, found so before): every polygon found
             * before is found as it was */
            if (spr < 0) {
              const int cx = cx_find(
                  ptab, pres || !s_rtab ? s_rec[pres ? VC_PRES : VC_LOGIC].gen : s_rgen, xy[0]);
              spr = (cx == VCX_MOBY || cx == VCX_SPEC) &&
                    !(n == 4 && nambig && nnone == 1 && !nhk && !inv && nmiss == nambig + 1);
            }
            if (!spr)
              continue;
          }
          hk[i] = hkc[i];
          if (hk[i]->n) {
            e[i] = hk[i]->c;
            et[i] = 0;
            en[i] = hk[i]->n;
          } else
            nflat++; /* its place only: the polygon stays affine */
          nhk++;
          nnone--;
          nmiss--;
          st->hits++;
          st->hooked[hk[i]->who]++;
          st->hk_frac += (unsigned)pass;
        }
    }
    if (nhk && !nmiss && !nflat)
      persp = VREF_PERSP;
  }
  if (n == 4 && nambig && nnone == 1 && !nhk && !inv && nmiss == nambig + 1) {
    /* #197: a quad's one vertex with no entry and its ambiguous ones, the
     * rest found. derive's place first (an ambiguous corner's projections
     * are in the order too): the projection it names is one more of the
     * polygon's places in the order for resolve. Then the ambiguous ones'
     * depths (resolve), which give derive's depth its third corner. Kept
     * only when both are found: the place for the frame's other polygons
     * too (der_keep). */
    const uint32_t gen = pres || !s_rtab ? s_rec[pres ? VC_PRES : VC_LOGIC].gen : s_rgen;
    Table *const tab = (Table *)ptab;
    const Cand *e2[4];
    unsigned en2[4];
    uint32_t slotf[4], slot;
    float ov[4][3];
    VCacheVert pv;
    Der *dr;
    int one, ok = 0;
    for (i = 0; i < n; i++) {
      if (!amb[i] && i != none)
        ks[i] = (int)((ref[i] & VREF_SLOT) - 1);
      slotf[i] = i == none ? 0 : (uint32_t)ks[i];
    }
    derive_place(tab, gen, xy, slotf, none, &lk, cost, &pv, &slot, &dr, 0, NULL, NULL);
    ks[none] = slot ? (int)slot - 1 : -1; /* its projection's places: one more of the polygon's */
    if (resolve(tab, gen, ks, amb, n, rc, rn, rp, rx, cost, &one, &rwhy, e, en, sev)) {
      rwhy = RW_SPREAD;
      for (i = 0; i < n; i++) {
        e2[i] = amb[i] ? rc[i] : e[i];
        en2[i] = amb[i] ? rn[i] : en[i];
        ov[i][0] = amb[i] && rx[i] ? rp[i][0] : 0;
        ov[i][1] = amb[i] && rx[i] ? rp[i][1] : 0;
        ov[i][2] = amb[i] ? 1.0f : 0.0f; /* drawn at its key, or a clamped point's place */
        if (i == g->i) { /* (#386) */
          ov[i][0] = g->dx;
          ov[i][1] = g->dy;
          ov[i][2] = 1;
        }
      }
      ok = derive_depth(tab, xy, e2, en2, none, slot, (const float(*)[3])ov, cost, pick, &pv);
    }
    if (ok) {
      der_keep(dr, gen);
      dv = pv;
      der = 1;
      der_moved = pv.dx != 0 || pv.dy != 0;
      der_snap = slot != 0;
      for (i = 0; i < n; i++)
        if (amb[i]) {
          e[i] = rc[i];
          en[i] = rn[i];
          et[i] = rx[i] ? (ptab->s[ks[i]].tag & ~T_MULTI) | T_CLAMP
                        : (ptab->s[ks[i]].tag | T_MULTI) & ~T_CLAMP;
          ref[i] |= (uint32_t)ks[i] + 1;
        }
      persp = VREF_PERSP;
      res = 1;
      st->hits += (unsigned)nambig + 1;
      st->resolved += (unsigned)nambig;
      st->res_order += one ? (unsigned)nambig : 0;
      st->res_der += (unsigned)nambig;
      sev_count(pres, amb, sev, n);
      st->derived++;
      st->der_snap += der_snap != 0;
    } else {
      memset(pick, 0, sizeof pick);
      memset(rx, 0, sizeof rx); /* as before: drawn affine, each vertex at its key */
    }
  } else if (nambig && nambig == nmiss && !nnone && !nflat) {
    /* every vertex not found an ambiguous key's (#181): its depths from
     * the projections under it near the others' */
    const uint32_t gen = pres || !s_rtab ? s_rec[pres ? VC_PRES : VC_LOGIC].gen : s_rgen;
    const Cand *e2[4];
    unsigned en2[4];
    int one;
    for (i = 0; i < n; i++)
      if (!amb[i])
        ks[i] = (int)((ref[i] & VREF_SLOT) - 1);
    if (resolve((Table *)ptab, gen, ks, amb, n, rc, rn, rp, rx, cost, &one, &rwhy, e, en, sev)) {
      rwhy = RW_SPREAD;
      for (i = 0; i < n; i++) {
        e2[i] = amb[i] ? rc[i] : e[i];
        en2[i] = amb[i] ? rn[i] : en[i];
      }
      if (choose(e2, en2, k_all, n, cost, pick)) {
        for (i = 0; i < n; i++)
          if (amb[i]) {
            e[i] = rc[i];
            en[i] = rn[i];
            /* its key's integer position, or a clamped point's own (#192) */
            et[i] = rx[i] ? (ptab->s[ks[i]].tag & ~T_MULTI) | T_CLAMP
                          : (ptab->s[ks[i]].tag | T_MULTI) & ~T_CLAMP;
            ref[i] |= (uint32_t)ks[i] + 1;
          }
        persp = VREF_PERSP;
        res = 1;
        st->hits += (unsigned)nambig;
        st->resolved += (unsigned)nambig;
        st->res_order += one ? (unsigned)nambig : 0;
        sev_count(pres, amb, sev, n);
      } else
        memset(pick, 0, sizeof pick);
    }
  }
  if (!res && !der && nnone && !inv && !nflat) {
    /* #202: the vertices with no entry all an ambiguous key's alias or
     * offset (a shadow's nudged corner, a glow's rim): each resolved as
     * an ambiguous vertex under its source's key, drawn at its own key */
    int na = 0, aal[4] = {0, 0, 0, 0};
    for (i = 0; i < n; i++)
      if (!e[i] && !amb[i] && !hk[i] && hkc[i] && hkc[i]->asrc)
        aal[i] = 1, na++;
    if (na == nnone && nambig + na == nmiss) {
      const uint32_t gen = pres || !s_rtab ? s_rec[pres ? VC_PRES : VC_LOGIC].gen : s_rgen;
      const Cand *e2[4];
      unsigned en2[4];
      int one, ok = 0, why2 = -1;
      for (i = 0; i < n; i++) {
        if (aal[i]) {
          amb[i] = 1;
          ks[i] = (int)hkc[i]->asrc - 1;
        } else if (!amb[i])
          ks[i] = e[i] && !hk[i] ? (int)((ref[i] & VREF_SLOT) - 1) : -1;
      }
      if (resolve((Table *)ptab, gen, ks, amb, n, rc, rn, rp, rx, cost, &one, &why2, e, en, sev)) {
        for (i = 0; i < n; i++) {
          e2[i] = amb[i] ? rc[i] : e[i];
          en2[i] = amb[i] ? rn[i] : en[i];
          if (aal[i] && rx[i])
            break; /* a clamped point's own place: not this vertex's */
        }
        ok = i == n && choose(e2, en2, k_all, n, cost, pick);
      }
      if (ok) {
        for (i = 0; i < n; i++)
          if (amb[i]) {
            e[i] = rc[i];
            en[i] = rn[i];
            et[i] = rx[i] ? (ptab->s[ks[i]].tag & ~T_MULTI) | T_CLAMP
                          : (ptab->s[ks[i]].tag | T_MULTI) & ~T_CLAMP;
            ref[i] |= (uint32_t)ks[i] + 1;
          }
        persp = VREF_PERSP;
        res = 1;
        st->hits += (unsigned)(nambig + na);
        st->resolved += (unsigned)nambig;
        st->res_order += one ? (unsigned)nambig : 0;
        st->res_alias += (unsigned)na;
        sev_count(pres, amb, sev, n);
        nnone = 0;
        none = -1;
      } else {
        for (i = 0; i < n; i++)
          if (aal[i])
            amb[i] = 0;
        memset(pick, 0, sizeof pick);
        memset(rx, 0, sizeof rx);
      }
    }
  }
  if (!res && !der && (nnone || nambig) && !nflat) {
    /* #216: a glow's or moby shadow's polygon nothing above found: each
     * vertex not found (no entry, or an ambiguous key) at its renderer's
     * own point, from the projection that made it, under the polygon's
     * first vertex's key; only when every one has one. Its found vertices
     * with one take theirs too (ow 2), so the depths are all the
     * renderer's own projections'; if those choose none, as found.
     * #217: a world piece's too (the last list's, whose corners the
     * renderer named: a corner the GTE clamped onto a key other points
     * share). #231: a particle's screen-facing quad's too (two quads side by
     * side share a corner's pixel, each at its own place). #243: a moby's
     * screen-facing square's too (MobyDraw's and SpecDraw's sprites). */
    const uint32_t gen = pres || !s_rtab ? s_rec[pres ? VC_PRES : VC_LOGIC].gen : s_rgen;
    const int cx = cx_find(ptab, gen, xy[0]);
    if (cx == VCX_GLOWS || cx == VCX_MOBY_SHADOWS || cx == VCX_ENV || cx == VCX_PARTICLES ||
        ((cx == VCX_MOBY || cx == VCX_SPEC) && n == 4)) { /* (#217: a split piece's) */
      /* (#229: a world piece's, its corners' keys and u/v mixed, as
       * env_hand.c PieceAnchor: each u/v the primitive's halfword after its
       * x/y; a quad's vertices here are its primitive's 0 1 3 2. #243: a
       * particle's or moby sprite's quad, its corners' keys mixed, as
       * psx_vcache.h VCD_QUAD_ANCHOR) */
      static const int k_prim[2][4] = {{0, 1, 2, 3}, {0, 1, 3, 2}};
      uint32_t anchor = (uint16_t)xy[0][0] | (uint32_t)(uint16_t)xy[0][1] << 16;
      if (cx == VCX_ENV) {
        anchor = 0;
        for (i = 0; i < n; i++)
          anchor ^= VCD_PIECE_V((uint16_t)xy[i][0] | (uint32_t)(uint16_t)xy[i][1] << 16, xy[i][2],
                                k_prim[n == 4][i]);
      } else if (n == 4 && cx != VCX_GLOWS && cx != VCX_MOBY_SHADOWS) {
        anchor = 0;
        for (i = 0; i < n; i++)
          anchor ^= VCD_PIECE_V((uint16_t)xy[i][0] | (uint32_t)(uint16_t)xy[i][1] << 16, 0,
                                k_prim[1][i]);
      }
      const Cand *e2[4];
      unsigned en2[4], eo[4];
      int m = 0, all = !inv, ok = 0, spv[4] = {0, 0, 0, 0};
      /* #229: each own point's projection's entry (-1: none named); a world
       * quad's ambiguous corners with none, resolved from the frame's order
       * near the rest (ares) */
      int oent[4] = {-1, -1, -1, -1}, ares[4] = {0, 0, 0, 0}, nares = 0, part = 0;
      /* #242: a found vertex's own point from own_corner (read only after the
       * rest fail), and those whose own point was taken first (ow 2) */
      const Ow *o2[4] = {NULL, NULL, NULL, NULL};
      int had[4] = {0, 0, 0, 0};
      int cen = 0; /* #226: the centre's own point taken under VCD_CENTRE */
      for (i = 0; i < n; i++) {
        const uint32_t key = (uint16_t)xy[i][0] | (uint32_t)(uint16_t)xy[i][1] << 16;
        Touch t = TOUCH0;
        const Ow *o;
        int r;
        e2[i] = e[i];
        en2[i] = en[i];
        if (i == g->i)
          continue; /* #386: its own already */
        if (!e[i] && !noent[i] && !amb[i]) { /* invalid */
          all = 0;
          continue;
        }
        o = own_look(ptab, gen, key, cx == VCX_ENV ? VCD_CORNER(anchor, i) : anchor,
                     &cost[VCC_LOOK_PROBES], &t); /* (#217: a world piece's corner i) */
        if (o && o->placed == 2 && e[i]) { /* #242: own_corner's: a vertex not found's first */
          o2[i] = o;
          o = NULL;
        }
        if (cx == VCX_MOBY_SHADOWS && i == 0 && !e[i] && (!o || o->dead)) {
          /* #226: a shadow's centre not found whose own point under (centre,
           * centre) a corner on its pixel killed: its own under VCD_CENTRE
           * (at base such a polygon was never found here: all 0) */
          const Ow *const c0 =
              own_look(ptab, gen, key, VCD_CENTRE(anchor), &cost[VCC_LOOK_PROBES], &t);
          if (c0) {
            o = c0;
            cen = 1;
          }
        }
        r = o ? own_point(ptab, &lk, o, key, &owp[i][0], &owp[i][1], oc[i], &eo[i],
                          cx == VCX_ENV ? 1048576.0f : 1024.0f)
              : -1;
        if (o && o->r < ord_n(ptab)) /* (#237: past the log too) */
          oent[i] = (int)LOG_E(ord_w(ptab, o->r));
        if (!o && cx == VCX_ENV) { /* #229: its piece's split point or moved corner */
          r = sp_point(ptab, gen, key, VCD_CORNER(anchor, i), &owp[i][0], &owp[i][1], oc[i],
                       &eo[i], &oent[i], &cost[VCC_LOOK_PROBES], &t);
          if (r != 1 && !e[i] && noent[i]) /* ... or its grid's moved point */
            r = sp_point(ptab, gen, key, VCD_MOVED, &owp[i][0], &owp[i][1], oc[i], &eo[i],
                         &oent[i], &cost[VCC_LOOK_PROBES], &t);
          spv[i] = r == 1;
        }
        cost[VCC_LOOK_LINES] += t.n;
        if (r == 1) {
          ow[i] = e[i] ? 2 : 1;
          e2[i] = oc[i];
          en2[i] = eo[i];
          m += !e[i];
        } else if (!e[i]) {
          if (r == -1 && amb[i] && cx == VCX_ENV) {
            ares[i] = 1; /* #229: resolved below, if the rest are found */
            nares++;
            continue;
          }
          all = 0;
          if (r == 0 && noent[i])
            npv[i] = 1, nnp++;
        }
      }
      if (all && m && nares) {
        /* #229: a world quad's corner the grid moved (its own point) and its
         * ambiguous ones (none): those resolved from the frame's order near
         * the polygon's other places, as #197 does with derive's guess, here
         * with the moved corner's own projection */
        int ks2[4], one, why2;
        for (i = 0; i < n; i++)
          ks2[i] = ares[i] ? ks[i] : ow[i] ? oent[i] : e[i] && !hk[i] ? (int)((ref[i] & VREF_SLOT) - 1) : -1;
        if (resolve((Table *)ptab, gen, ks2, ares, n, rc, rn, rp, rx, cost, &one, &why2, NULL, NULL,
                    sev)) {
          for (i = 0; i < n; i++)
            if (ares[i]) {
              e2[i] = rc[i];
              en2[i] = rn[i];
            }
          sev_count(pres, ares, sev, n);
        } else {
          /* none: the moved corner is still found at its own point, and the
           * polygon drawn affine with its ambiguous corners at their keys
           * (as any polygon with an ambiguous vertex left) */
          all = 0;
          part = 1;
          memset(rx, 0, sizeof rx);
        }
      } else if (nares)
        all = 0;
      if (all && m) {
        ok = choose(e2, en2, k_all, n, cost, pick);
        if (!ok) { /* as found, the rest at their own points */
          for (i = 0; i < n; i++)
            if (ow[i] == 2) {
              ow[i] = 0;
              had[i] = 1;
              e2[i] = e[i];
              en2[i] = en[i];
            }
          ok = choose(e2, en2, k_all, n, cost, pick);
        }
        if (!ok && cx == VCX_MOBY_SHADOWS) {
          /* #242: then every found vertex at its own point, own_corner's
           * too (two nudged corners of one far shadow from one key: one found
           * at another point's key); only a polygon found no other way */
          int any = 0;
          for (i = 0; i < n; i++)
            if (had[i] ||
                (o2[i] && own_point(ptab, &lk, o2[i],
                                    (uint16_t)xy[i][0] | (uint32_t)(uint16_t)xy[i][1] << 16,
                                    &owp[i][0], &owp[i][1], oc[i], &eo[i], 1024.0f) == 1)) {
              ow[i] = 2;
              e2[i] = oc[i];
              en2[i] = eo[i];
              any |= o2[i] != NULL;
            }
          ok = any && choose(e2, en2, k_all, n, cost, pick);
          if (!ok)
            for (i = 0; i < n; i++)
              if (ow[i] == 2) {
                ow[i] = 0;
                e2[i] = e[i];
                en2[i] = en[i];
              }
        }
        if (!ok && cx == VCX_ENV) {
          /* #229: a world piece whose depths no choice brings under 4 times
           * apart (a split point between ends 4 times apart or more, kept
           * as its piece's own): found, and drawn affine at those places, as
           * any polygon found whole whose depths are so far apart (spread) */
          memset(pick, 0, sizeof pick);
          ok = 2;
        }
      }
      if (ok) {
        for (i = 0; i < n; i++)
          if (ares[i]) { /* #229 (as #197's) */
            e[i] = rc[i];
            en[i] = rn[i];
            et[i] = rx[i] ? (ptab->s[ks[i]].tag & ~T_MULTI) | T_CLAMP
                          : (ptab->s[ks[i]].tag | T_MULTI) & ~T_CLAMP;
            ref[i] |= (uint32_t)ks[i] + 1;
            amb[i] = 0;
            nambig--;
            nmiss--;
            st->hits++;
            st->resolved++;
            st->sp_res++;
          }
        for (i = 0; i < n; i++)
          if (ow[i]) {
            e[i] = oc[i];
            en[i] = eo[i];
            et[i] = 0;
            if (ow[i] == 2) {
              hk[i] = NULL;
              st->own_over++;
              continue;
            }
            if (amb[i]) {
              amb[i] = 0;
              nambig--;
              st->own_amb++;
            } else
              nnone--;
            nmiss--;
            st->hits++;
            st->own_found++;
            st->sp_found += (unsigned)spv[i];
            st->own_centre += (unsigned)(i == 0 && cen); /* #226 */
          }
        spown = cx == VCX_MOBY || cx == VCX_SPEC; /* #336: (a moby's quad here is a sprite) */
        persp = ok == 2 ? 0 : VREF_PERSP; /* (#229: spread, drawn affine) */
        st->spread += ok == 2;
        st->sp_spread += ok == 2;
        res = 1;
        none = -1;
      } else if (part) { /* #229 (above) */
        for (i = 0; i < n; i++)
          if (ow[i] == 1) {
            e[i] = oc[i];
            en[i] = eo[i];
            et[i] = 0;
            if (amb[i]) {
              amb[i] = 0;
              nambig--;
              st->own_amb++;
            } else
              nnone--;
            nmiss--;
            st->hits++;
            st->own_found++;
            st->sp_found += (unsigned)spv[i];
            st->sp_part++;
          } else
            ow[i] = 0;
        memset(pick, 0, sizeof pick);
      } else {
        memset(ow, 0, sizeof ow);
        memset(pick, 0, sizeof pick);
        if (nares)
          memset(rx, 0, sizeof rx);
      }
    }
  }
  if (!res && !der && (nnone || nambig) && !inv && !nflat) {
    /* #242: a SpyroDraw polygon nothing above found: each vertex not found
     * (no entry, or an ambiguous key) at its polygon's own point (VCD_KEEP:
     * two clip points on one pixel, so the hand-over left the key with none;
     * two of his vertices on one pixel), under the anchor its renderer gave
     * (its vertices' keys and u/v, as #229's world pieces; psx_vcache.h
     * VCD_PIECE_V) and its place in the primitive; only when every one has
     * one. Its found vertices stay as they are. */
    const uint32_t gen = pres || !s_rtab ? s_rec[pres ? VC_PRES : VC_LOGIC].gen : s_rgen;
    if (cx_find(ptab, gen, xy[0]) == VCX_SPYRO) {
      static const int k_prim[2][4] = {{0, 1, 2, 3}, {0, 1, 3, 2}};
      const Cand *e2[4];
      unsigned en2[4], eo[4];
      uint32_t anchor = 0;
      int m = 0, all = 1, ent;
      for (i = 0; i < n; i++)
        anchor ^= VCD_PIECE_V((uint16_t)xy[i][0] | (uint32_t)(uint16_t)xy[i][1] << 16, xy[i][2],
                              k_prim[n == 4][i]);
      for (i = 0; i < n && all; i++) {
        const uint32_t key = (uint16_t)xy[i][0] | (uint32_t)(uint16_t)xy[i][1] << 16;
        Touch t = TOUCH0;
        e2[i] = e[i];
        en2[i] = en[i];
        if (e[i])
          continue;
        if ((noent[i] || amb[i]) &&
            sp_point(ptab, gen, key, VCD_CORNER(anchor, k_prim[n == 4][i]), &owp[i][0], &owp[i][1],
                     oc[i], &eo[i], &ent, &cost[VCC_LOOK_PROBES], &t) == 1) {
          ow[i] = 1;
          e2[i] = oc[i];
          en2[i] = eo[i];
          m++;
        } else
          all = 0;
        cost[VCC_LOOK_LINES] += t.n;
      }
      if (all && m && choose(e2, en2, k_all, n, cost, pick)) {
        for (i = 0; i < n; i++)
          if (ow[i]) {
            e[i] = oc[i];
            en[i] = eo[i];
            et[i] = 0;
            if (amb[i]) {
              amb[i] = 0;
              nambig--;
              st->own_amb++;
            } else
              nnone--;
            nmiss--;
            st->hits++;
            st->own_found++;
            st->pk_found++;
          }
        persp = VREF_PERSP;
        res = 1;
        none = -1;
      } else {
        memset(ow, 0, sizeof ow);
        memset(pick, 0, sizeof pick);
      }
    }
  }
  if (!res && !der && (nnone || nambig) && !inv && !nflat) {
    /* #310: a MobyDraw, SpecDraw or SpyroDraw polygon nothing above found:
     * each vertex not found (no entry, or an ambiguous key: a saturated
     * point among several) at the projection its renderer named for it
     * (VCD_NAMED: kept under its key and VCD_CORNER(its polygon's anchor,
     * its place), the anchor its vertices' keys mixed, with Spyro's u/v, a
     * moby's none); only when every one has one and a depth choice fits.
     * Its found vertices stay as they are. */
    const uint32_t gen = pres || !s_rtab ? s_rec[pres ? VC_PRES : VC_LOGIC].gen : s_rgen;
    const int cx = cx_find(ptab, gen, xy[0]);
    if (cx == VCX_MOBY || cx == VCX_SPEC || cx == VCX_SPYRO) {
      static const int k_prim[2][4] = {{0, 1, 2, 3}, {0, 1, 3, 2}};
      const Cand *e2[4];
      unsigned en2[4], eo[4];
      uint32_t anchor;
      int m, all, uv, dead = 0, ok = 0;
      /* #325: uv 0 the keys alone (a moby's, as before); uv 1, only for a
       * MobyDraw or SpecDraw polygon the first left with a name dead (two
       * under its keys: faces whose keys are all the same), its keys and
       * each vertex's halfword after its x/y (a textured face's u/v, an
       * untextured one's next colour), but the primitive's last vertex's
       * (past an untextured primitive), where moby_hand.c SatKeep kept
       * every face a second time */
      for (uv = 0; uv < 2 && !ok; uv++) {
        if (uv && (cx == VCX_SPYRO || !dead))
          break;
        anchor = 0;
        m = 0;
        all = 1;
        for (i = 0; i < n; i++)
          anchor ^= VCD_PIECE_V((uint16_t)xy[i][0] | (uint32_t)(uint16_t)xy[i][1] << 16,
                                cx == VCX_SPYRO || (uv && k_prim[n == 4][i] != n - 1) ? xy[i][2]
                                                                                       : 0,
                                k_prim[n == 4][i]);
        for (i = 0; i < n && all; i++) {
          const uint32_t key = (uint16_t)xy[i][0] | (uint32_t)(uint16_t)xy[i][1] << 16;
          Touch t = TOUCH0;
          const Ow *o;
          e2[i] = e[i];
          en2[i] = en[i];
          if (e[i])
            continue;
          o = noent[i] || amb[i] ? nm_slot((Table *)ptab, gen, key,
                                           VCD_CORNER(anchor, k_prim[n == 4][i]), 0,
                                           &cost[VCC_LOOK_PROBES], &t)
                                 : NULL;
          if (o && o->placed &&
              own_point(ptab, &lk, o, key, &owp[i][0], &owp[i][1], oc[i], &eo[i], NM_LIM) == 1) {
            ow[i] = 1;
            e2[i] = oc[i];
            en2[i] = eo[i];
            m++;
          } else {
            dead |= o && o->placed && o->dead;
            all = 0;
          }
          cost[VCC_LOOK_LINES] += t.n;
        }
        NM_ADD(pres, uv ? NM_UV_TRIED : NM_TRIED, 1);
        ok = all && m && choose(e2, en2, k_all, n, cost, pick);
        if (!ok) {
          memset(ow, 0, sizeof ow);
          memset(pick, 0, sizeof pick);
        } else if (uv) {
          NM_ADD(pres, NM_UV_FOUND, m);
          NM_ADD(pres, NM_UV_POLYS, 1);
        }
      }
      if (ok) {
        for (i = 0; i < n; i++)
          if (ow[i]) {
            e[i] = oc[i];
            en[i] = eo[i];
            et[i] = 0;
            if (amb[i]) {
              amb[i] = 0;
              nambig--;
              st->own_amb++;
            } else
              nnone--;
            nmiss--;
            st->hits++;
            st->own_found++;
          }
        NM_ADD(pres, NM_FOUND, m);
        NM_ADD(pres, NM_POLYS, 1);
        persp = VREF_PERSP;
        res = 1;
        none = -1;
      } else {
        memset(ow, 0, sizeof ow);
        memset(pick, 0, sizeof pick);
      }
    }
  }
  if (nambig && !res) { /* not found: ambiguous */
    int onept = 1;
    work[3] += (unsigned)nambig;
    st->miss_ambiguous += (unsigned)nambig;
    /* #318: every vertex at one screen point, each drawn there (no
     * clamped point's own place, rx): the polygon has no area, here as on
     * the PS1, so there is nothing to place. Counted apart from the
     * reasons below (Spyro's model behind the eye at Dark Hollow's first
     * dragon talk's end, all at SX = SY = 1023) */
    for (i = 0; i < n && onept; i++)
      onept = !rx[i] && xy[i][0] == xy[0][0] && xy[i][1] == xy[0][1];
    if (onept) {
      const int cx = cx_find(ptab, pres || !s_rtab ? s_rec[pres ? VC_PRES : VC_LOGIC].gen : s_rgen,
                             xy[0]);
      OP_ADD(pres, cx == VCX_SPYRO ? OP_ONE_SPYRO : OP_ONE_OTHER, nambig);
    } else
      /* and why (#197): resolve's, or what kept it from running */
      st->res_why[rwhy >= 0 ? rwhy : nnone ? RW_NONE : inv ? RW_INVALID : RW_FLAT] +=
          (unsigned)nambig;
    if (rwhy == RW_INV_NEAR && !onept) { /* #318: by renderer */
      const int cx = cx_find(ptab, pres || !s_rtab ? s_rec[pres ? VC_PRES : VC_LOGIC].gen : s_rgen,
                             xy[0]);
      OP_ADD(pres,
             cx == VCX_SPYRO          ? OP_INV_SPYRO
             : cx == VCX_SPYRO_SHADOW ? OP_INV_SHADOW
             : cx == VCX_RING         ? OP_INV_RING
             : cx == VCX_MOBY         ? OP_INV_MOBY
                                      : OP_INV_OTHER,
             nambig);
    }
    if (rwhy == RW_CLAMP_SEV && !onept) { /* #310: by renderer */
      const int cx = cx_find(ptab, pres || !s_rtab ? s_rec[pres ? VC_PRES : VC_LOGIC].gen : s_rgen,
                             xy[0]);
      NM_ADD(pres,
             cx == VCX_MOBY    ? NM_SEV_MOBY
             : cx == VCX_SPEC  ? NM_SEV_SPEC
             : cx == VCX_SPYRO ? NM_SEV_SPYRO
             : cx == VCX_LIT   ? NM_SEV_LIT
                               : NM_SEV_OTHER,
             nambig);
    }
  }
  for (i = 0; i < n; i++) /* #192: a clamped point the order named is drawn at its place, as a
                             found clamped key's is (D195), even with the polygon affine */
    if (rx[i])
      clamp = 1;
  if (res || der) {
    /* chosen above */
  } else if (persp) {
    if (!choose(e, en, k_all, n, cost, pick)) {
      /* #312: or drawn perspective-correct after all (spread_fix), a moved
       * corner at its own projection as an own point (ow) */
      const uint32_t gen = pres || !s_rtab ? s_rec[pres ? VC_PRES : VC_LOGIC].gen : s_rgen;
      VCacheVert ov[4];
      unsigned ent = 0, mv;
      for (i = 0; i < n; i++)
        ent |= (unsigned)!hk[i] << i;
      mv = spread_fix(pres, ptab, gen, xy, n, e, en, ent, cost, pick, ov);
      if (!mv) {
        st->spread++;
        persp = 0;
      }
      for (i = 0; i < n; i++)
        if (mv & 1u << i) {
          oc[i][0].dx = oc[i][0].dy = 0;
          oc[i][0].w = ov[i].w;
          owp[i][0] = ov[i].dx;
          owp[i][1] = ov[i].dy;
          e[i] = oc[i];
          en[i] = 1;
          et[i] = 0;
          ow[i] = 1;
        }
    }
  }
  if (nnone && !der) { /* not found: no entry */
    const uint32_t gen = pres || !s_rtab ? s_rec[pres ? VC_PRES : VC_LOGIC].gen : s_rgen;
    const int cx = cx_find(ptab, gen, xy[0]); /* (#222: by offset, the copy's too) */
    st->miss_none += (unsigned)nnone;
    if (cx == VCX_ENV) { /* #217: a world split point with an end behind the eye, exempt too */
      for (i = 0; i < n; i++)
        if (noent[i] && !e[i] && !hk[i] && !hkc[i] && !npv[i]) {
          const uint32_t key = (uint16_t)xy[i][0] | (uint32_t)(uint16_t)xy[i][1] << 16;
          Touch t = TOUCH0;
          if (hk_noproj(ptab, gen, key, &cost[VCC_LOOK_PROBES], &t))
            npv[i] = 1, nnp++;
          cost[VCC_LOOK_LINES] += t.n;
        }
      if (nnp)
        /* #266: and the other vertices with no entry of a world polygon
         * with such a corner: it has no depth there, so it is drawn affine
         * at its keys, as the PS1 draws it, whatever the others find (Toasty's
         * split point whose Sp record lies 2,641 px off its key) */
        for (i = 0; i < n; i++)
          if (noent[i] && !e[i] && !hk[i] && !npv[i]) {
            nnp++;
            st->np_poly++;
          }
      /* #378 (mutant 48: on its pixel, as before). Not beside a corner behind the eye:
       * #266's stays at its key (mutant 52: there too) */
      if (__builtin_expect(ptab->ndrop != 0, 0) && (!nnp || VH_MUTANT(52)) && !VH_MUTANT(48))
        for (i = 0; i < n; i++)
          if (noent[i] && !e[i] && !hk[i]) {
            const uint32_t key = (uint16_t)xy[i][0] | (uint32_t)(uint16_t)xy[i][1] << 16;
            int ent;
            mk |= (unsigned)moved_place(ptab, gen, key, mkp[i], &ent, &lk, cost) << i;
          }
    }
    gflat = nnp != 0; /* (#386: at its key too, as #266's) */
    /* #211: whose polygon; #216: a glow's or shadow's point with no projection, exempt */
    st->ne[cx] += (unsigned)(nnone - nnp);
    st->ne[VCX_NO_PROJ] += (unsigned)nnp;
    work[3] += (unsigned)nnone;
  }
  if (persp)
    st->persp++;
  else if (inv) {
    st->fallback++;
    work[VCW_FALLBACK]++;
  }
  if (clamp) {
    st->clamp_polys++;
    st->clamp_persp += persp != 0;
  }
  for (i = 0; i < n; i++) {
    /* (a resolved vertex's pick is among its key's projections: not one
     * of the entry's candidates) */
    uint32_t r = ref[i] | persp | (uint32_t)(res && amb[i] ? 0 : pick[i]) << VREF_CAND_SHIFT;
    if (et[i] & T_MULTI)
      r |= VREF_NOPOS;
    /* (#189: moved by its renderer; #192: a clamped point the order named) */
    if ((et[i] & T_CLAMP) || (i == none && der_moved) || hk[i] || rx[i] || ow[i] || mk >> i & 1 || i == g->i) /* (#216, #378, #386) */
      r |= VREF_CLAMP;
    memcpy(&vertex[i].tcx, &r, sizeof r);
  }
  /* The walk says where the answers go (D152): g_vcache_side at the
   * polygon's first vertex's index in its own buffer. On its own thread the
   * presenter's go to its own array at the same index (#162), as the logic
   * draw's walk fills g_vcache_side beside it. */
  if (side && async)
    side = s_pres_side ? s_pres_side + (side - g_vcache_side) : NULL;
  {
    /* the walk splits a quad 0 1 2 3 into 0 1 3 / 1 3 2 (TriangulateQuad) */
    static const int k_quad[6] = {0, 1, 3, 1, 3, 2}, k_tri[3] = {0, 1, 2};
    const int *order = n == 4 ? k_quad : k_tri;
    VCacheVert c[4];
    float zd[4]; /* #336: near_model's */
    int own[4], sprite = spown;
    for (i = 0; i < n; i++) {
      c[i].dx = c[i].dy = 0;
      c[i].w = 1;
      zd[i] = e[i] ? e[i][persp ? pick[i] : 0].w : 0;
      own[i] = 1;
      if (rx[i]) { /* #192 */
        c[i].dx = rp[i][0];
        c[i].dy = rp[i][1];
        if (!e[i]) /* (left ambiguous: its projections' depth, its place's own) */
          zd[i] = rc[i][0].w;
      }
      if (e[i]) {
        if (ow[i]) { /* #216 */
          c[i].dx = owp[i][0];
          c[i].dy = owp[i][1];
        } else if (i == g->i) { /* #386 */
          c[i].dx = gflat ? 0 : g->dx;
          c[i].dy = gflat ? 0 : g->dy;
        } else if (hk[i]) { /* #189 */
          c[i].dx = hk[i]->dx;
          c[i].dy = hk[i]->dy;
          sprite |= hk[i]->who == VCD_MOBY_SPRITE;
        } else if (!(et[i] & T_MULTI) && !rx[i])
          cand_pos(ptab, &e[i][0], &c[i].dx, &c[i].dy);
        else if (!rx[i])
          own[i] = 0; /* drawn at its key */
        if (persp)
          c[i].w = e[i][pick[i]].w;
      } else if (hk[i]) { /* #189: a place only */
        c[i].dx = hk[i]->dx;
        c[i].dy = hk[i]->dy;
      } else if (i == none && (der || der_moved)) {
        c[i].dx = dv.dx;
        c[i].dy = dv.dy;
        if (der)
          zd[i] = c[i].w = dv.w;
      } else if (mk >> i & 1) { /* #378: a place only */
        c[i].dx = mkp[i][0];
        c[i].dy = mkp[i][1];
      }
    }
    if (!sprite) { /* #336 */
      uint32_t r[4];
      for (i = 0; i < n; i++)
        memcpy(&r[i], &vertex[i].tcx, sizeof r[i]);
      if (near_model(pres, ptab, pres || !s_rtab ? s_rec[pres ? VC_PRES : VC_LOGIC].gen : s_rgen,
                     xy, n, c, zd, own, persp != 0, r))
        for (i = 0; i < n; i++)
          memcpy(&vertex[i].tcx, &r[i], sizeof r[i]);
    }
    if (side)
      for (i = 0; i < (n == 4 ? 6 : 3); i++)
        side[i] = c[order[i]];
    else if (async)
      st->side_lost += n;
  }
}

/* #233: the walk's lookup of a polygon whose vertices are all found (99% of
 * them: hardware session 7's Toasty, logs/hw-ap18t), on a short path of its
 * own. poly_full keeps every case's state (the hand-overs, derived and
 * ambiguous vertices, own points: some 1.4 KB of stack, set up for each
 * polygon), so on the A9 its found polygons paid that set-up and the tests
 * for each case. Here the lookups come first, as poly_full's loop makes
 * them (look, then the entry's kept projections, lz_need); the first
 * vertex not found valid hands the polygon to poly_full, which looks every
 * vertex up again: the kept projections are worked out once (an entry's
 * list is emptied as it's worked out, and working one entry's out changes
 * no other entry), and the probes and lines counted here are dropped, so
 * poly_full counts each lookup as before. A polygon found whole is then
 * finished as poly_full finishes one: the depth choice, its counts, the
 * vertices' references and the answers at side. */
static int s_found_fast = 2; /* psx_vcache_set_found_fast */
void psx_vcache_set_found_fast(int mode) { s_found_fast = mode < 0 ? 0 : mode > 2 ? 2 : mode; }

static inline __attribute__((always_inline)) void poly_found(void *vertex_, short *const *xy, int n, VCacheVert *side) {
  static const int k_all[4] = {0, 1, 2, 3};
  GrVertex *const vertex = (GrVertex *)vertex_;
  const GrVertex *const gvb = s_pres ? NULL : psx_gpu_game_walk()->vb; /* (as poly_full's) */
  const int async = !s_pres && !(vertex >= gvb && vertex < gvb + MAX_VERTEX_BUFFER_SIZE) &&
                    s_pres_async;
  const int pres = s_pres || async;
  VCacheStats *const st = &g_vcache_stats[pres];
  unsigned *const work = async ? g_vcache_pres_work : g_vcache_work;
  unsigned *const cost = COST(work);
  const Cand *e[4];
  uint32_t et[4], ref[4], persp = VREF_PERSP;
  unsigned en[4], probes = 0, lines = 0, other = 0, mv = 0; /* (#312: spread_fix's) */
  const Table *tab = NULL;
  int i, pick[4] = {0, 0, 0, 0}, clamp = 0;
  VCacheVert ov[4];

  if (!pres && !s_rtab)
    pend_flush(); /* #259 (FR_AHEAD): an in-place walk of the table recording, on its thread */
  st->polys++;
  st->verts += n;
  work[1]++;
  work[2] += (unsigned)n;
  if (!g_psyxRtpHook) { /* tex_filter only: polygons are just marked */
    for (i = 0; i < n; i++) {
      uint32_t r = VREF_POLY;
      memcpy(&vertex[i].tcx, &r, sizeof r);
    }
    return;
  }
  if (hud_poly(pres || !s_rtab ? s_rec[pres ? VC_PRES : VC_LOGIC].tab : s_rtab,
               pres || !s_rtab ? s_rec[pres ? VC_PRES : VC_LOGIC].gen : s_rgen, xy[0])) {
    /* #245: a HUD OT polygon, not looked up: each vertex at its integer
     * place, as one nothing finds */
    for (i = 0; i < n; i++) {
      uint32_t r = VREF_POLY;
      memcpy(&vertex[i].tcx, &r, sizeof r);
    }
    st->hud_polys++;
    st->hud_verts += (unsigned)n;
    if (side && async)
      side = s_pres_side ? s_pres_side + (side - g_vcache_side) : NULL;
    if (side) {
      for (i = 0; i < (n == 4 ? 6 : 3); i++) {
        side[i].dx = side[i].dy = 0;
        side[i].w = 1;
      }
    } else if (async) {
      st->side_lost += n;
    }
    return;
  }
  if (__builtin_expect(g_vc_grid, 0) && n == 4) { /* #386 */
    const Table *const tb = pres || !s_rtab ? s_rec[pres ? VC_PRES : VC_LOGIC].tab : s_rtab;
    if (grid_named(tb, pres || !s_rtab ? s_rec[pres ? VC_PRES : VC_LOGIC].gen : s_rgen, xy)) {
      const Sink lk = pres ? (Sink){work, cost, st, NULL, &s_pres_lc_line}
                           : s_rtab ? (Sink)SINK_ACC(1) : (Sink)SINK_ACC(0);
      GridAt g;
      g.i = -1;
      if (grid_corner(pres, xy, &lk, cost, &g)) {
        poly_full(vertex_, xy, n, side, &g);
        return;
      }
    }
  }
  if (!s_found_fast) {
    poly_full(vertex_, xy, n, side, &k_nogrid);
    return;
  }
  {
    /* where the kept projections' maths goes: poly_full's lk */
    const Sink lk = pres ? (Sink){work, cost, st, NULL, &s_pres_lc_line}
                         : s_rtab ? (Sink)SINK_ACC(1) : (Sink)SINK_ACC(0);
    uint32_t keys[4];
    for (i = 0; i < n; i++)
      keys[i] = (uint16_t)xy[i][0] | (uint32_t)(uint16_t)xy[i][1] << 16;
    if (s_found_fast == 2) {
      /* each vertex's first probe read up front (n is 3 or 4), so a
       * polygon's misses on the table (another core wrote it, a frame ago)
       * can overlap on the A9 instead of each waiting for the one before;
       * nothing is decided here. Vita3K shows no change (#233): only the
       * hardware can tell, hence mode 1 without it. */
      const Table *const lt = pres || !s_rtab ? s_rec[pres ? VC_PRES : VC_LOGIC].tab : s_rtab;
      uint32_t w0, w1, w2, w3 = 0;
      w0 = VC_TAG_LD(&lt->s[hash(keys[0])]);
      w1 = VC_TAG_LD(&lt->s[hash(keys[1])]);
      w2 = VC_TAG_LD(&lt->s[hash(keys[2])]);
      if (n == 4)
        w3 = VC_TAG_LD(&lt->s[hash(keys[3])]);
      __asm__ volatile("" : : "r"(w0), "r"(w1), "r"(w2), "r"(w3));
    }
    for (i = 0; i < n; i++) {
      const uint32_t key = keys[i];
      Touch t = TOUCH0;
      const int k = look(pres, key, &probes, &t, &tab);
      uint32_t tag;
      if (k < 0) {
        poly_full(vertex_, xy, n, side, &k_nogrid);
        return;
      }
      lz_need(tab, &lk, k); /* (#193, #179) */
      tag = VC_TAG_LD(&tab->s[k]);
      if (T_STATE(tag) != E_VALID || !T_N(tag)) {
        poly_full(vertex_, xy, n, side, &k_nogrid);
        return;
      }
      touch(&t, (size_t)k * sizeof(Entry) + offsetof(Entry, c), sizeof(Cand) * T_N(tag));
      if (tab->s[k].c[0].dy == FAR_MARK && !(tag & T_MULTI))
        touch(&t, offsetof(Table, far) + (size_t)(uint16_t)tab->s[k].c[0].dx * sizeof tab->far[0],
              sizeof tab->far[0]);
      clamp |= (tag & T_CLAMP) != 0;
      e[i] = tab->s[k].c;
      et[i] = tag;
      en[i] = T_N(tag);
      ref[i] = VREF_POLY | ((uint32_t)k + 1);
      other += !(tag & T_SRC) != !pres;
      lines += t.n;
    }
  }
  /* found whole: poly_full's counts and its end for such a polygon */
  cost[VCC_LOOK_PROBES] += probes;
  cost[VCC_LOOK_LINES] += lines;
  st->hits += (unsigned)n;
  st->other += other;
  if (!choose(e, en, k_all, n, cost, pick)) {
    /* #312: or drawn perspective-correct after all (spread_fix) */
    mv = spread_fix(pres, tab, pres || !s_rtab ? s_rec[pres ? VC_PRES : VC_LOGIC].gen : s_rgen, xy,
                    n, e, en, (1u << n) - 1, cost, pick, ov);
    if (!mv) {
      st->spread++;
      persp = 0;
    }
  }
  if (persp)
    st->persp++;
  if (clamp) {
    st->clamp_polys++;
    st->clamp_persp += persp != 0;
  }
  for (i = 0; i < n; i++) {
    uint32_t r = ref[i] | persp | (uint32_t)pick[i] << VREF_CAND_SHIFT;
    if (mv & 1u << i) { /* #312: a moved corner's own projection (as poly_full's ow) */
      et[i] = 0;
      r |= VREF_CLAMP;
    }
    if (et[i] & T_MULTI)
      r |= VREF_NOPOS;
    if (et[i] & T_CLAMP)
      r |= VREF_CLAMP;
    memcpy(&vertex[i].tcx, &r, sizeof r);
  }
  if (side && async)
    side = s_pres_side ? s_pres_side + (side - g_vcache_side) : NULL;
  if (side || clamp) {
    static const int k_quad[6] = {0, 1, 3, 1, 3, 2}, k_tri[3] = {0, 1, 2};
    const int *order = n == 4 ? k_quad : k_tri;
    VCacheVert c[4];
    for (i = 0; i < n; i++) {
      c[i].dx = c[i].dy = 0;
      c[i].w = 1;
      if (mv & 1u << i) { /* #312 */
        c[i] = ov[i];
        continue;
      }
      if (!(et[i] & T_MULTI))
        cand_pos(tab, &e[i][0], &c[i].dx, &c[i].dy);
      if (persp)
        c[i].w = e[i][pick[i]].w;
    }
    if (clamp) { /* #336: a near model's (a projection past the cap is a clamped one) */
      float zd[4];
      uint32_t r[4];
      int own[4];
      for (i = 0; i < n; i++) {
        zd[i] = mv & 1u << i ? 0 : e[i][persp ? pick[i] : 0].w;
        own[i] = !(et[i] & T_MULTI);
        memcpy(&r[i], &vertex[i].tcx, sizeof r[i]);
      }
      if (near_model(pres, tab, pres || !s_rtab ? s_rec[pres ? VC_PRES : VC_LOGIC].gen : s_rgen, xy,
                     n, c, zd, own, persp != 0, r))
        for (i = 0; i < n; i++)
          memcpy(&vertex[i].tcx, &r[i], sizeof r[i]);
    }
    if (side)
      for (i = 0; i < (n == 4 ? 6 : 3); i++)
        side[i] = c[order[i]];
  }
  if (!side && async)
    st->side_lost += n;
}

/* ---- terrain_gpu=1's faces (#357, psx_vcache.h) ---- */
VcNotes g_vc_notes[VC_NOTE_SETS], g_pres_vc_notes;
VcNotes *g_vc_note, *g_pres_vc_note;
int g_psx_own_noted; /* gpu_walk.c sets it */
static int s_noted; /* a list has had notes: terrain_gpu=1 */
VcNoteStats g_vc_note_stats, g_pres_vc_note_stats;

static void notes_begin(VcNotes *s, const void *base, size_t bytes, const void *from, const int rows[9], int ofx,
                        int ofy, int h) {
  s->base = (uintptr_t)base, s->bytes = bytes;
  s->lo = s->hi = (uint32_t)((uintptr_t)from - s->base);
  s->nf = s->full = 0;
  memcpy(s->r, rows, sizeof s->r);
  s->ofx = ofx, s->ofy = ofy, s->h = h;
  __atomic_store_n(&s_noted, 1, __ATOMIC_RELAXED);
}

static void notes_end(VcNotes *s, const void *to, VcNoteStats *st) {
  s->hi = (uint32_t)((uintptr_t)to - s->base);
  st->lists++;
  st->faces += s->nf;
  st->full += s->full;
}

void psx_vc_notes_begin(const void *base, size_t bytes, const void *from, const int rows[9], int ofx, int ofy, int h) {
  VcNotes *s = &g_vc_notes[0];
  int i;
  for (i = 0; i < VC_NOTE_SETS && s->base && s->base != (uintptr_t)base; i++)
    s = &g_vc_notes[(i + 1) % VC_NOTE_SETS];
  if (i == VC_NOTE_SETS)
    return; /* a third pool: native_draw has two */
  notes_begin(s, base, bytes, from, rows, ofx, ofy, h);
  g_vc_note = s;
}

void psx_vc_notes_end(const void *to) {
  if (g_vc_note)
    notes_end(g_vc_note, to, &g_vc_note_stats);
  g_vc_note = NULL;
}

void pres_vc_notes_begin(const void *base, size_t bytes, const void *from, const int rows[9], int ofx, int ofy, int h) {
  notes_begin(&g_pres_vc_notes, base, bytes, from, rows, ofx, ofy, h);
  g_pres_vc_note = &g_pres_vc_notes;
}

void pres_vc_notes_end(const void *to) {
  if (g_pres_vc_note)
    notes_end(g_pres_vc_note, to, &g_pres_vc_note_stats);
  g_pres_vc_note = NULL;
}

void psx_vc_notes_line(int pres, char *out, size_t len) {
  VcNoteStats *const s = pres ? &g_pres_vc_note_stats : &g_vc_note_stats;
  const unsigned n = s->lists ? s->lists : 1;
  *out = 0;
  if (pres && !s->lists)
    return;
  snprintf(out, len,
           "terrain1 %sseam: a list: %u faces noted (%u bytes), %u past the room; corners with no place of their own: "
           "%u given it, %u left on the whole pixel",
           pres ? "in-between " : "", s->faces / n, (unsigned)(s->faces * sizeof g_vc_notes[0].f[0] / n), s->full,
           s->fixed / n, s->left / n);
  memset(s, 0, sizeof *s);
}

/* Vertex v's place less the middle of pixel key, as rtp_apply_in works it out
 * from the same registers; 0: it has none (at the eye or behind it, or the
 * GTE clamped it), or key isn't its pixel */
static int note_place(const VcNotes *s, const struct VcNote *f, int c, const short *key, float *dx, float *dy) {
  const int x = (short)f->vxy[c], y = (short)(f->vxy[c] >> 16), z = f->vz[c];
  const float mx = (float)((int64_t)s->r[0] * x + (int64_t)s->r[1] * y + (int64_t)s->r[2] * z) * (1.0f / 4096);
  const float my = (float)((int64_t)s->r[3] * x + (int64_t)s->r[4] * y + (int64_t)s->r[5] * z) * (1.0f / 4096);
  const float mz = (float)((int64_t)s->r[6] * x + (int64_t)s->r[7] * y + (int64_t)s->r[8] * z) * (1.0f / 4096);
  float iz;
  if (mz * 2 <= (float)s->h || mz <= 0 || mx <= -32768 || mx >= 32767 || my <= -32768 || my >= 32767)
    return 0;
  iz = (float)s->h / mz;
  *dx = (float)s->ofx * (1.0f / 65536) + mx * iz - (float)key[0] - 0.5f;
  *dy = (float)s->ofy * (1.0f / 65536) + my * iz - (float)key[1] - 0.5f;
  return *dx > -1.5f && *dx < 1.5f && *dy > -1.5f && *dy < 1.5f;
}

static __attribute__((noinline)) void poly_noted(int pres, GrVertex *vertex, short *const *xy, int n,
                                                VCacheVert *side) {
  VcNoteStats *const st = pres ? &g_pres_vc_note_stats : &g_vc_note_stats;
  static const int k_quad[6] = {0, 1, 3, 1, 3, 2}, k_tri[3] = {0, 1, 2};
  const int *const order = n == 4 ? k_quad : k_tri;
  const VcNotes *s = NULL;
  uintptr_t first = (uintptr_t)xy[0];
  uint32_t at, lo, hi;
  int i, k, none = 0;
  for (i = 0; i < n; i++) {
    uint32_t r;
    memcpy(&r, &vertex[i].tcx, sizeof r);
    if (!(r & VREF_CLAMP) && (!(r & VREF_SLOT) || (r & VREF_NOPOS)))
      none |= 1 << i;
    if ((uintptr_t)xy[i] < first)
      first = (uintptr_t)xy[i];
  }
  if (!none)
    return;
  if (pres && first - g_pres_vc_notes.base < g_pres_vc_notes.bytes)
    s = &g_pres_vc_notes;
  for (i = 0; !pres && i < VC_NOTE_SETS; i++)
    if (g_vc_notes[i].base && first - g_vc_notes[i].base < g_vc_notes[i].bytes)
      s = &g_vc_notes[i];
  if (!s)
    return;
  at = (uint32_t)(first - s->base);
  if (at < s->lo || at >= s->hi)
    return; /* not terrain */
  for (lo = 0, hi = s->nf; lo < hi;) {
    const uint32_t m = (lo + hi) / 2;
    if (s->f[m].at < at)
      lo = m + 1;
    else
      hi = m;
  }
  for (i = 0; i < n; i++) {
    float dx, dy;
    int c = 0;
    if (!(none >> i & 1))
      continue;
    for (k = 0; k < n; k++) /* which of the record's corners: they lie in order */
      c += (uintptr_t)xy[k] < (uintptr_t)xy[i];
    if (lo == s->nf || s->f[lo].at != at || !note_place(s, &s->f[lo], c, xy[i], &dx, &dy)) {
      st->left++;
      continue;
    }
    for (k = 0; k < (n == 4 ? 6 : 3); k++)
      if (order[k] == i && !VH_MUTANT(6)) /* (the test's: left on the whole pixel) */
        side[k].dx = dx, side[k].dy = dy;
    st->fixed++;
  }
}

/* ---- a renderer's own corners (#375, psx_vcache.h) ---- */
static VcHand s_hands[VC_HAND_SETS], s_pres_hand;
VcHandStats g_vc_hand_stats[2];
int g_vc_handover, g_pres_vc_handover, g_vc_hand_pins = 1;
int g_vc_near_split, g_pres_vc_near_split; /* #400 */
static int s_handed; /* either: the walk asks the sets */
void psx_vcache_set_handover(int mode) {
  g_vc_handover = g_pres_vc_handover = mode < 0 ? 0 : mode > 4 ? 4 : mode;
  s_handed = g_vc_handover || g_vc_near_split;
}
void psx_vcache_set_near_split(int on) {
  g_vc_near_split = g_pres_vc_near_split = on != 0;
  s_handed = g_vc_handover || g_vc_near_split;
}
_Static_assert(VC_HAND_VERTS <= 1 << 14, "a name is 14 bits");
#ifdef VH_TEST
static uint32_t s_hand_gen; /* (mutant 10: good in the frame it was written in only) */
#endif

/* #387's counts: each has one writer, and hand_lines may read them (and start
 * the most used again) on another thread meanwhile */
static inline void hand_add(uint32_t *c, uint32_t n) {
  __atomic_store_n(c, __atomic_load_n(c, __ATOMIC_RELAXED) + n, __ATOMIC_RELAXED);
}
static inline void hand_most(uint32_t *c, uint32_t n) {
  if (n > __atomic_load_n(c, __ATOMIC_RELAXED))
    __atomic_store_n(c, n, __ATOMIC_RELAXED);
}

/* whether range i's head is still in the pool: no later list has reached it */
static inline int hand_good(const VcHand *s, int i) {
  const uint32_t *const w = (const uint32_t *)(s->base + s->r[i].lo);
  return (w[0] == VC_HAND_MAGIC && w[1] == VC_HAND_AT(s->r[i].lo)) || VH_MUTANT(7);
}

static VcHand *hand_begin(VcHand *s, VcHandStats *st, const void *base, size_t bytes, uint32_t *from,
                          uint32_t nverts, uint32_t more, size_t words, uint32_t *first) {
  const uint32_t at = (uint32_t)((uintptr_t)from - (uintptr_t)base);
  int no = VCH_N;
  /* Written when a set gets its pool, not each frame: the walk of the other
   * pool's list looks at every set's (poly_handed) while this one is written.
   * A set keeps the pool it got: psx_vc_hand_begin gives one with a pool to that
   * pool alone, and the game's two pools and the presenter's are made once, all of
   * one size. (The host's --render-ctx-check gives the presenter's set another
   * pool, on one thread.) A walk that sees a new set half made finds none of its
   * polygons in it, and it has none there yet. */
  if (s->base != (uintptr_t)base || s->bytes != bytes) {
    __atomic_store_n(&s->bytes, bytes, __ATOMIC_RELAXED);
    __atomic_store_n(&s->base, (uintptr_t)base, __ATOMIC_RELAXED);
  }
  /* the ranges of the pool's last list go, and one written over from here (--native-draw-check) */
  while (s->nr && (s->r[s->nr - 1].hi > at || !hand_good(s, (int)s->nr - 1)))
    s->nr--;
  if (!s->nr)
    s->n = 0;
  if (s->nr == VC_HAND_RANGES)
    no = VH_MUTANT(38) ? VCH_ENTRIES : VCH_RANGES;
  else if (nverts + more > VC_HAND_VERTS - s->n)
    no = VH_MUTANT(37) ? VCH_POOL : VCH_ENTRIES;
  else if (VH_MUTANT(15) ? (words + VC_HAND_HEAD) * 4 > bytes - at : at + (words + VC_HAND_HEAD) * 4 > bytes) /* (at past bytes: a full pool) */
    no = VH_MUTANT(39) ? VCH_ENTRIES : VCH_POOL;
  if (no != VCH_N) {
    st->full++;
    hand_add(&st->no[no], 1);
    return NULL;
  }
  from[0] = VC_HAND_MAGIC;
  from[1] = VC_HAND_AT(at);
  s->r[s->nr].lo = at;
  s->r[s->nr].hi = at + VC_HAND_HEAD * 4;
  if (!VH_MUTANT(80))
    s->r[s->nr].exact = 0;
  s->nr++;
  *first = s->n;
  s->n += nverts;
  s->nverts = nverts;
  s->faces = s->models = s->full = s->tests = s->pins = 0;
  memset(s->no, 0, sizeof s->no);
  s->top = 0;
  s->pin = g_vc_hand_pins;
  s->first = *first, s->mverts = nverts;
  s->npin = s->twins = s->crowded = 0;
  s->twin = g_vc_handover >= 2;
#ifdef VH_TEST
  s_hand_gen = s_rec[VC_LOGIC].gen;
#endif
  return s;
}

static void hand_end(VcHand *s, VcHandStats *st, const void *to) {
  if (s->npin)
    psx_vc_hand_twins(s);
  s->r[s->nr - 1].hi = (uint32_t)((uintptr_t)to - s->base);
  st->draws++;
  st->verts += s->nverts;
  st->faces += s->faces;
  st->models += s->models;
  st->full += s->full;
  st->tests += s->tests;
  st->pins += s->pins;
  st->twins += s->twins;
  st->crowded += s->crowded;
  hand_add(&st->no[VCH_ENTRIES], s->no[VCH_ENTRIES]);
  hand_add(&st->no[VCH_POOL], s->no[VCH_POOL]);
  hand_most(&st->top[VCH_ENTRIES], s->n > s->top ? s->n : s->top);
  hand_most(&st->top[VCH_RANGES], s->nr);
  hand_most(&st->top[VCH_POOL], s->r[s->nr - 1].hi / 4);
}

VcHand *psx_vc_hand_begin(const void *base, size_t bytes, uint32_t *from, uint32_t nverts, uint32_t more,
                          size_t words, uint32_t *first) {
  VcHand *s = &s_hands[0];
  int i;
  for (i = 0; i < VC_HAND_SETS && s->base && s->base != (uintptr_t)base; i++)
    s = &s_hands[(i + 1) % VC_HAND_SETS];
  if (i == VC_HAND_SETS) { /* a third pool: native_draw has two */
    g_vc_hand_stats[0].full++;
    return NULL;
  }
  return hand_begin(s, &g_vc_hand_stats[0], base, bytes, from, nverts, more, words, first);
}

VcHand *pres_vc_hand_begin(const void *base, size_t bytes, uint32_t *from, uint32_t nverts, uint32_t more,
                           size_t words, uint32_t *first) {
  return hand_begin(&s_pres_hand, &g_vc_hand_stats[1], base, bytes, from, nverts, more, words, first);
}

void psx_vc_hand_end(VcHand *s, const void *to, unsigned made) {
  hand_end(s, &g_vc_hand_stats[0], to);
  /* they still count as projections: dd_free's draw distance (lod.c
   * records_now) goes by the frame's work, and stays as with handover=0 */
  s_acc[0].work[VCW_PROJ] += made;
}
void pres_vc_hand_end(VcHand *s, const void *to, unsigned made) {
  (void)made;
  hand_end(s, &g_vc_hand_stats[1], to);
}

/* A polygon whose record names its corners: answered from its set, and 1.
 * Else 0, and it is looked up. The answers are what poly_found gives a
 * polygon found whole, or, with a corner that has no projection, what
 * poly_full gives one with an invalid vertex: no perspective, that corner at
 * its key. */
static int poly_handed(GrVertex *vertex, short *const *xy, int n, VCacheVert *side) {
  static const uint8_t k_prim[4] = {0, 1, 3, 2}, k_quad[6] = {0, 1, 3, 1, 3, 2}, k_tri[3] = {0, 1, 2};
  const GrVertex *const gvb = s_pres ? NULL : psx_gpu_game_walk()->vb; /* (as poly_found's) */
  const int async = !s_pres && !(vertex >= gvb && vertex < gvb + MAX_VERTEX_BUFFER_SIZE) && s_pres_async;
  const int pres = s_pres || async;
  const VcHand *s = pres ? &s_pres_hand : s_hands;
  const VcHand *const end = s + (pres ? 1 : VC_HAND_SETS);
  VcHandStats *const st = &g_vc_hand_stats[pres];
  const uint32_t *w;
  uint32_t at, id[4], persp = VREF_PERSP;
  VCacheVert c[4];
  int i;
  for (; s != end; s++) { /* (hand_begin's stores) */
    const uintptr_t base = __atomic_load_n(&s->base, __ATOMIC_RELAXED);
    if (base && (uintptr_t)xy[0] - base < __atomic_load_n(&s->bytes, __ATOMIC_RELAXED))
      break;
  }
  if (s == end)
    return 0;
  at = (uint32_t)((uintptr_t)xy[0] - s->base);
  for (i = 0; i < (int)s->nr; i++)
    if (at >= s->r[i].lo && at < s->r[i].hi)
      break;
  if (i == (int)s->nr)
    return 0; /* another renderer's */
  if (VH_MUTANT(18) && s->full)
    return 0;
  if (!g_vc_handover && !hand_good(s, i))
    return 0;
  if (!hand_good(s, i)) { /* a later list's words are there: another renderer's record, or theirs without its set */
    const int cur = pres || !s_rtab;
    const int cx = cx_find(cur ? s_rec[pres].tab : s_rtab, cur ? s_rec[pres].gen : s_rgen, xy[0]);
    if (cx == VCX_SPYRO || (g_vc_handover >= 2 && (cx == VCX_MOBY || cx == VCX_SPEC) && !VH_MUTANT(17)) ||
        (g_vc_handover >= 3 && !VH_MUTANT(22) &&
         (cx == VCX_SPYRO_SHADOW || cx == VCX_MOBY_SHADOWS || cx == VCX_GLOWS || cx == VCX_RING)) ||
        (g_vc_handover >= 4 && !VH_MUTANT(24) && cx == VCX_LIT))
      st->stale++;
    return 0;
  }
#ifdef VH_TEST
  if (VH_MUTANT(10) && s_hand_gen != s_rec[VC_LOGIC].gen)
    return 0;
#endif
  if (s->r[i].exact == VC_HAND_DEPTH) { /* #402: GT3/GT4, first x/y at word 3 */
    VCacheVert *dst = side;
    float depth[4];
    int j;
    if (async && side)
      dst = s_pres_side ? s_pres_side + (side - g_vcache_side) : NULL;
    if (!dst || at - s->r[i].lo < (VC_HAND_HEAD + 3u + n) * 4)
      return 0;
    memcpy(depth, (const uint32_t *)xy[0] - 3 - n, n * sizeof(float));
    for (j = 0; j < n; j++)
      if (!(depth[j] > 0)) /* a piece at the eye still needs clipping */
        return 0;
    poly_found(vertex, xy, n, side);
    /* A common scale cancels in perspective interpolation. Preserve the
     * walk's rounding in that case. Only repair affine or mixed-scale
     * pieces. Four is halfway between 1 and 16 on a ratio scale. */
    {
      uint32_t ref;
      int scaled = 0;
      memcpy(&ref, &vertex[0].tcx, sizeof ref);
      if (ref & VREF_PERSP) {
        for (j = 0; j < n; j++) {
          const float w = dst[n == 4 && j == 3 ? 5 : j].w;
          scaled += w > depth[j] * 4;
        }
        if (!scaled || scaled == n)
          return 1;
      }
    }
    for (j = 0; j < n; j++) {
      uint32_t ref;
      memcpy(&ref, &vertex[j].tcx, sizeof ref);
      ref |= VREF_PERSP;
      memcpy(&vertex[j].tcx, &ref, sizeof ref);
    }
    for (j = 0; j < (n == 4 ? 6 : 3); j++)
      dst[j].w = depth[n == 4 ? k_prim[k_quad[j]] : j];
    return 1;
  }
  w = (const uint32_t *)xy[0] - 3 - VC_HAND_NAMES; /* the record's first x/y is its word 3 */
  id[0] = w[0] & 0x3FFF, id[1] = w[0] >> 14 & 0x3FFF;
  id[2] = w[0] >> 28 | (w[1] & 0x3FF) << 4, id[3] = w[1] >> 10 & 0x3FFF;
  if ((w[1] >> 24 != (VC_HAND_AT(s->r[i].lo) & 0xFF) && !VH_MUTANT(11)) || id[0] >= s->n || id[1] >= s->n || id[2] >= s->n || id[3] >= s->n) {
    st->lost++;
    return 0;
  }
  if (s->r[i].exact && !VH_MUTANT(79)) { /* #400 */
    for (i = 0; i < 3; i++) {
      const uint32_t r = VREF_POLY | VREF_PERSP | VREF_CLAMP;
      memcpy(&vertex[i].tcx, &r, sizeof r);
      c[i] = s->v[id[i]];
    }
    goto placed;
  }
  for (i = 0; i < n; i++) {
    c[i] = s->v[id[n == 4 ? k_prim[i] : i]];
    if (c[i].w == 0 && !VH_MUTANT(9)) {
      persp = 0;
      st->none++;
    }
  }
  for (i = 0; i < n; i++) {
    const uint32_t r = VREF_POLY | persp | (c[i].w < 0 ? VREF_CLAMP : 0);
    memcpy(&vertex[i].tcx, &r, sizeof r);
    c[i].w = !persp ? 1 : c[i].w < 0 ? -c[i].w : c[i].w;
  }
placed:
  st->walked++;
  st->corners += (unsigned)n;
  if (side && async)
    side = s_pres_side ? s_pres_side + (side - g_vcache_side) : NULL;
  if (side)
    for (i = 0; i < (n == 4 ? 6 : 3); i++)
      side[i] = c[n == 4 ? k_quad[i] : k_tri[i]];
  else if (async)
    g_vcache_stats[pres].side_lost += (unsigned)n;
  return 1;
}

/* them, for the log, and back to 0 (nothing with handover=0) */
/* the run's counts, or the window's: what was added since the last window
 * (the counters are never written here: the walk's thread may be adding to
 * them, as psx_vcache_stats_take's, #181) */
static void hand_lines(int window) {
  static VcHandStats base[2]; /* (top: the most in a window before) */
  int k;
  size_t i;
  for (k = 0; k < 2; k++) {
    const uint32_t *const c = (const uint32_t *)&g_vc_hand_stats[k];
    uint32_t *const b = (uint32_t *)&base[k], *const top = g_vc_hand_stats[k].top;
    VcHandStats s;
    for (i = 0; i < offsetof(VcHandStats, top) / sizeof(uint32_t); i++) {
      const uint32_t v = __atomic_load_n(&c[i], __ATOMIC_RELAXED);
      ((uint32_t *)&s)[i] = window ? v - b[i] : v;
      if (window)
        b[i] = v;
    }
    /* (#387) the most, started again with each window (in one step: a draw's
     * that ends meanwhile counts in this window or the next); the run's is the
     * largest of its windows' */
    for (i = 0; i < VCH_N; i++) {
      s.top[i] = window && !VH_MUTANT(40) ? __atomic_exchange_n(&top[i], 0, __ATOMIC_RELAXED)
                                          : __atomic_load_n(&top[i], __ATOMIC_RELAXED);
      if (base[k].top[i] < s.top[i])
        base[k].top[i] = s.top[i];
      if (!window)
        s.top[i] = base[k].top[i];
    }
    if (s.draws | s.full | s.walked | s.lost | s.stale)
      PsyX_Log("vcache handover%s: %u draws handed over (%u vertices, %u faces named), %u without room; the walk: "
               "%u polygons answered (%u corners, %u with no projection), %u with names that don't fit, %u with their corners written over (#375); %u models; %u triangles dropped without area, %u pinned (#376), "
               "%u vertices pinned as another's twin, %u models too large for that (#382); the most in a set: %u of "
               "%u entries, %u of %u ranges, %u of %u pool words; refused for lack of entries %u, ranges %u, pool words "
               "%u (#387)",
               k ? " in-between" : "", s.draws, s.verts, s.faces, s.full, s.walked, s.corners, s.none,
               s.lost, s.stale, s.models, s.tests, s.pins, s.twins, s.crowded, s.top[VCH_ENTRIES],
               (unsigned)VC_HAND_VERTS, s.top[VCH_RANGES], (unsigned)VC_HAND_RANGES, s.top[VCH_POOL],
               (unsigned)(__atomic_load_n(&(k ? &s_pres_hand : s_hands)->bytes, __ATOMIC_RELAXED) / 4),
               s.no[VCH_ENTRIES], s.no[VCH_RANGES], s.no[VCH_POOL]);
  }
}

/* ---- #381: a portal's sky, and #404: its face, from the clipper's own lists (psx_sky_cut.h) ---- */

/* the id of the list being walked, for psx_vcache_frame_use's walk; the game
 * thread's walk in place and the presenter's take it from their own cursor */
static uint32_t s_rsky;

void psx_vcache_set_sky_cut(int mode) {
  s_sky_want = mode > 0;
  if (!s_sky_want || g_psyxRtpHook || VH_MUTANT(74)) /* (else psx_vcache_enable: no memory while nothing is recorded) */
    psx_sky_cut_set(s_sky_want);
}
int psx_vcache_sky_cut(void) { return g_sky_cut != NULL; }

void psx_vcache_rules_line(char *out, size_t len) {
  snprintf(out, len, "wobble fix: grid_corner=%d (%s; #386), sky_cut=%d (%s; #381)%s", g_vc_grid,
           g_vc_grid ? "the ground's corners its grids moved are drawn at their own points" : "off", s_sky_want,
           !s_sky_want ? "off"
           : g_psyxRtpHook && !g_sky_cut && !VH_MUTANT(76) ? "no memory for its lists: off"
                                                           : "portal sky and face use clipper positions with subpixel on",
           g_psyxRtpHook ? "" : ": not used, the wobble fix is off");
}

/* A triangle of a portal's sky or of its face: answered as poly_handed answers, and
 * 1. Else 0, and it is looked up. A face's corners have a place and no depth (w 0),
 * so it is drawn flat, as before. The mark is of the three words the walk reads (out
 * of walk.c's copy, when it walks one) */
static __attribute__((noinline)) int poly_sky(GrVertex *vertex, short *const *xy, VCacheVert *side) {
  const PsxGpuWalk *const g = psx_gpu_game_walk();
  const GrVertex *const gvb = s_pres ? NULL : g->vb; /* (as poly_found's) */
  const int async = !s_pres && !(vertex >= gvb && vertex < gvb + MAX_VERTEX_BUFFER_SIZE) && s_pres_async;
  const int pres = s_pres || async;
  SkyCut *const s = pres && !VH_MUTANT(71) ? g_pres_sky_cut : g_sky_cut;
  const SkyCutPoly *p;
  uint32_t id, k[3], persp = VREF_PERSP;
  int i;
  if (!s)
    return 0;
  /* (a walk on its own thread doesn't look at s->id, which the game thread writes) */
  id = !pres && s_rtab && !VH_MUTANT(66) ? s_rsky : !s->id ? 0 : pres ? *s->id : psx_sky_cut_linked(*s->id);
  if (!id) /* no portal yet */
    return 0;
  for (i = 0; i < 3; i++)
    memcpy(&k[i], xy[i], sizeof k[i]);
  p = psx_sky_cut_find(s, id, psx_sky_cut_at((uintptr_t)xy[0], pres || VH_MUTANT(67) ? 0 : g->copy),
                       psx_sky_cut_mark(k[0], k[1], k[2]));
  if (!p)
    return 0;
  for (i = 0; i < 3; i++)
    if (p->v[i].w == 0 && !VH_MUTANT(68)) /* behind the eye, or a face's */
      persp = 0;
  if (p->v[0].w == 0 && p->v[1].w == 0 && p->v[2].w == 0 && VH_MUTANT(81)) /* (as before #404: by their pixels) */
    return 0;
  if (async && !VH_MUTANT(70))
    side = side && s_pres_side ? s_pres_side + (side - g_vcache_side) : NULL;
  for (i = 0; i < 3; i++) {
    const float w = p->v[i].w;
    const uint32_t r = VREF_POLY | persp | (w < 0 ? VREF_CLAMP : 0);
    memcpy(&vertex[i].tcx, &r, sizeof r);
    if (side) {
      side[i] = p->v[i];
      side[i].w = !persp ? 1 : w < 0 && !VH_MUTANT(69) ? -w : w;
    }
  }
  if (async && !side)
    g_vcache_stats[pres].side_lost += 3;
  return 1;
}

/* its counts, for the log: the run's or the window's (as hand_lines': never
 * written back; the most in a list is the run's) */
static void sky_lines(int window) {
  static SkyCutMade made[2];
  static SkyCutRead read[2];
  char line[640];
  int k;
  for (k = 0; k < 2; k++) {
    const SkyCut *const s = k ? g_pres_sky_cut : g_sky_cut;
    SkyCutMade m;
    SkyCutRead r;
    if (!s)
      continue;
    psx_sky_cut_counts(s, &m, &r, window ? &made[k] : NULL, window ? &read[k] : NULL);
    psx_sky_cut_line(&m, &r, line, sizeof line);
    if (*line)
      PsyX_Log("vcache %s%s (#381)", k ? "in-between " : "", line);
  }
}

#if VC_CHECK
/* a polygon's answers to VC_CHECK_OUT.0 (the logic draw's) or .1 (the
 * in-between's), a header where a frame starts: tools/vcache_check.c reads it */
extern int host_vblank_count(void);
extern int g_LevelId;
#ifdef LOG_NONE
static int ck_keys(const Table *t) {
  int n = 0, i;
  for (i = 0; t && t->ndrop && t->drop && i < (int)(VC_DROP / 32); i++)
    n += __builtin_popcount(t->drop[i]);
  return n;
}
#define CK_KEYS(t) ck_keys(t)
#else
#define CK_KEYS(t) 0
#endif
static void ck_poly(const GrVertex *v, short *const *xy, int n, const VCacheVert *side) {
  static const int o4[4] = {0, 1, 5, 2};
  static FILE *f[2];
  static uint32_t last[2];
  const int k = s_pres;
  const uint32_t gen = k || !s_rtab ? s_rec[k].gen : s_rgen;
  struct { int n, vb, level, persp; } h = {-1, host_vblank_count(), g_LevelId, CK_KEYS(s_pres || !s_rtab ? s_rec[k].tab : s_rtab)};
  struct { float x, y, w; short kx, ky; } c[4];
  uint32_t ref;
  int i;
  if (!f[k]) {
    const char *const e = getenv("VC_CHECK_OUT");
    char name[1024];
    if (!e)
      return;
    snprintf(name, sizeof name, "%s.%d", e, k);
    if (!(f[k] = fopen(name, "wb")))
      abort();
  }
  if (gen != last[k]) /* (its persp: the keys with no entry) */
    fwrite(&h, sizeof h, 1, f[k]);
  last[k] = gen;
  memcpy(&ref, &v[0].tcx, sizeof ref);
  h.n = n, h.persp = (ref & VREF_PERSP) != 0;
  memset(c, 0, sizeof c);
  for (i = 0; i < n; i++) {
    const VCacheVert *const s = &side[n == 4 ? o4[i] : i];
    c[i].x = xy[i][0] + 0.5f + s->dx, c[i].y = xy[i][1] + 0.5f + s->dy, c[i].w = s->w;
    c[i].kx = xy[i][0], c[i].ky = xy[i][1];
  }
  fwrite(&h, sizeof h, 1, f[k]);
  fwrite(c, sizeof c, 1, f[k]);
}
static void poly_all(void *vertex_, short *const *xy, int n, VCacheVert *side);
void psx_vcache_poly(void *vertex_, short *const *xy, int n, VCacheVert *side) {
  poly_all(vertex_, xy, n, side);
  if (side && g_psyxRtpHook)
    ck_poly((const GrVertex *)vertex_, xy, n, side);
}
static void poly_all(void *vertex_, short *const *xy, int n, VCacheVert *side) {
#else
void psx_vcache_poly(void *vertex_, short *const *xy, int n, VCacheVert *side) {
#endif
  if (__builtin_expect(g_sky_cut != NULL, 0) && (n == 3 || VH_MUTANT(72)) && g_psyxRtpHook &&
      poly_sky((GrVertex *)vertex_, xy, side))
    return;
  if (__builtin_expect(s_handed, 0) && g_psyxRtpHook && poly_handed((GrVertex *)vertex_, xy, n, side))
    return;
  poly_found(vertex_, xy, n, side);
  if (__builtin_expect(s_noted != 0, 0) && side && g_psyxRtpHook) {
    GrVertex *const v = (GrVertex *)vertex_;
    const PsxGpuWalk *const w = psx_gpu_game_walk();
    if (v >= w->vb && v < w->vb + MAX_VERTEX_BUFFER_SIZE) {
      if (w->noted)
        poly_noted(0, v, xy, n, side);
    } else if (g_psx_own_noted) { /* the presenter's walk, on its thread or not */
      if (!s_pres && s_pres_async) /* (poly_found's) */
        side = s_pres_side ? s_pres_side + (side - g_vcache_side) : NULL;
      if (side)
        poly_noted(1, v, xy, n, side);
    }
  }
}

void psx_vcache_poly_ref(void *vertex, short *const *xy, int n) {
  psx_vcache_poly(vertex, xy, n, NULL);
}

static int s_ot_done; /* psx_vcache_enable: mode != 0 */

/* the presenter's next frame (psx_vcache_pres_begin): its table's entries
 * from before are old */
static void pres_next(void) {
  Rec *const r = &s_rec[VC_PRES];
  r->count = 0;
  r->tab->nfar = 0;
  r->tab->nlfar = 0;
  r->tab->nlog = 0;
  drop_reset(r->tab); /* #378 */
  r->tab->idx_gen = 0;
  s_pres_lc_line = 0; /* #296: the presenter's Sink lc_line, as the table's was */
  r->tab->nx = r->tab->nlost = r->tab->xlc_line = r->tab->nxlfar = 0; /* #237 */
  lz_next(r->tab, s_lazy); /* #193 */
  r->tab->rp_g0 = g_pres_ngte_gen; /* #259: RpE's origin */
  s_since_pres = 0;        /* (#179: the logic draw's then work theirs out at once) */
  if (++r->gen == VC_GEN_END) {
    table_clear(r->tab);
    r->gen = 1;
  }
}

/* ---- #272: the core-2 helper (docs/vcache-core2.md; LzHelp, above) ---- */

static const Sink k_help = SINK_ACC(2); /* the helper's counts */

/* rtp_apply_in's log answer for the helper's record g->r: into the stage
 * (sans, sflag), as log_answer_in would write its place (an owner writes it
 * there as it adopts the copy, vh_adopt). An lfar slot is taken here, as
 * there: a copy dropped leaves its slots unused until the table's reset. */
static void stg_answer(Table *tb, const VhStg *g, unsigned state, int clamped, int16_t fx,
                       int16_t fy, float px, float py, float w, float w_alt) {
  g->h->sflag[g->r] = (LogW)ans_in(tb, &g->h->sans[g->r], LOG_LC, state, clamped, fx, fy, px,
                                       py, w, w_alt, &k_help, 1);
}

/* entry e's records from top down to cov[e], worked out oldest first on a
 * copy of the entry (lz_flush's work, with the repeat skip's mask T_MULTI:
 * T_PEND stays set in the copy), and the copy staged (W -> S) unless an
 * owner took the entry meanwhile (W -> OWN: the copy dropped). The helper
 * has it in W. Never writes the entry, its log places or cov (#272 attempt
 * 2, plan B: docs/vcache-core2.md). */
static void vh_segment(Table *tb, int e, unsigned top) {
  Lazy *const lz = tb->lz;
  struct LzHelp *const h = lz->h;
  const unsigned w0 = s_acc[2].rec[VCR_WORKED];
  unsigned m = 0, r = top + 1, cov, hits = 0;
  Touch t = {(uint32_t)((size_t)e * sizeof(Entry) / 32), 0};
  Entry cp;
  Rp crp;
  VhStg g;
  uint16_t c;
  /* the copy and the run: a seqlock's read. An owner that takes the entry
   * (W -> OWN) writes to it, and turns its list round (lz_flush), only
   * after a release fence (lz_collect), so if anything read here is one of
   * its writes, the claim word read after this acquire fence is no longer
   * W, and the copy is dropped. Until then a link may be one turned round:
   * the run stops at one that doesn't point down. (The entry's words are
   * read plainly, as its owners write them: a race ThreadSanitizer
   * reports, by design; the links and cov are relaxed atomics.) */
  memcpy(&cp, &tb->s[e], sizeof cp);
  if (s_repeat == RP_ARRAY)
    crp = tb->rp[e];
  cov = VH_LD(&lz->cov[e]);
  while (r > cov) { /* (the list's links, read only: no reversal) */
    const unsigned nx = VH_LD(&lz->rec[r - 1].next);
    s_vh_run[m++] = (uint16_t)r;
    if (nx >= r)
      break; /* (turned round under it: the check below fails) */
    r = nx;
  }
  VH_PAUSE(0);
  __atomic_thread_fence(__ATOMIC_ACQUIRE);
  if (VH_LD(&h->cl[e]) != CL_W) {
    k_help.rec[VCR_DROP]++; /* (the helper's own count of copies dropped) */
    return;
  }
  g.e = &cp;
  g.h = h;
  while (m) {
    const unsigned ri = s_vh_run[--m] - 1u;
    const LzRec *const z = &lz->rec[ri];
    const int *const w = lz->proj[z->proj & ~LZ_SF];
    const uint32_t gn =
        s_repeat && (z->proj & LZ_SF) ? (uint32_t)__atomic_load_n(&w[PROJ_GEN], __ATOMIC_RELAXED) : 0;
    VH_DELAY();
    h->sflag[ri] = 0; /* (no answer unless rtp_apply_in logs one) */
    if (gn && rp_skip_in(tb, &k_help, &cp, &crp, gn, z->vx, z->vy, z->vz, T_MULTI))
      hits++;
    else {
      Pt a;
      int clamped;
      pt_words(&a, w, z->vx, z->vy, z->vz);
      g.r = ri;
      clamped = rtp_apply_in(tb, &k_help, &a, cp.key, z->sz, (z->proj & LZ_SF) != 0, e, z->q, &t,
                             1, &g);
      if (gn)
        rp_keep_in(tb, &cp, &crp, gn, z->vx, z->vy, z->vz, clamped);
    }
  }
  memcpy(&h->se[e], &cp, sizeof cp);
  if (s_repeat == RP_ARRAY)
    h->srp[e] = crp;
  h->scov[e] = (uint16_t)(top + 1);
  VH_PAUSE(1);
  c = CL_W;
  if (VH_MUTANT(1)) /* (staged whatever the claim: an owner's take lost) */
    VH_STR(&h->cl[e], (uint16_t)CL_S);
  else if (!VH_CAS(&h->cl[e], &c, (uint16_t)CL_S, __ATOMIC_RELEASE)) {
    /* an owner took it while it was worked out: the copy dropped, and its
     * projections not counted as worked out (the owner counts them) */
    s_acc[2].rec[VCR_WORKED] = w0;
    k_help.rec[VCR_DROP]++;
    return;
  }
  if (hits)
    __atomic_fetch_add(&s_rp_lz_hits, hits, __ATOMIC_RELAXED);
  k_help.cost[VCC_REC_LINES] += t.n;
  k_help.rec[VCR_ENTS]++;
}

/* the published records of h's table not yet passed (docs: "The helper");
 * 1 when its frame is finished. *moved: it passed one. An entry the helper
 * staged (S) or an owner has (OWN) it passes by: their later records are
 * the owner's (#272 attempt 2: the helper takes no entry twice) */
static int vh_table(LzHelp *h, int *moved) {
  Table *const tb = h->tb;
  Lazy *const lz = tb->lz;
  const unsigned fin = VH_LDA(&h->final);
  const unsigned p = VH_LDA(&h->pub);
  unsigned i = VH_LD(&h->hdone);
  *moved = 0;
  while (i < p) {
    const int e = lz->rec[i].ent;
    unsigned top = ~0u;
    uint16_t c;
    if (VH_LD(&h->stop))
      return 0;
    c = VH_LD(&h->cl[e]);
    if (c == CL_FRESH)
      top = i; /* its one kept record */
    else if ((c & CL_Q) && CL_IDX(c) < p)
      top = CL_IDX(c); /* everything offered, all published */
    if (top != ~0u && VH_CAS(&h->cl[e], &c, (uint16_t)CL_W, __ATOMIC_RELAXED))
      vh_segment(tb, e, top);
    VH_ST(&h->hdone, ++i);
    *moved = 1;
  }
  return fin && i == p;
}

/* is there a published record it hasn't passed, or a frame it hasn't
 * served (before it sleeps: a wake lost meanwhile costs one timeout) */
static int vh_work(unsigned hf) {
  const unsigned begun = VH_LDA(&s_vh.begun);
  const LzHelp *h;
  if (hf + 1 < begun)
    return 1;
  if (hf >= begun)
    return 0;
  h = VH_LDA(&s_vh.lz[hf & 1]);
  return h && VH_LD(&h->fseq) == hf + 1 &&
         (VH_LD(&h->pub) > VH_LD(&h->hdone) || VH_LD(&h->final));
}

static void vh_idle(const PsxVcacheHelperOps *ops, unsigned hf, unsigned us) {
  VH_STS(&s_vh.sleeping, 1u);
  if (!vh_work(hf))
    ops->sleep(us);
  VH_ST(&s_vh.sleeping, 0u);
}

/* The helper's thread: the oldest frame with published records it hasn't
 * passed, its table's tail before the frame being recorded */
void psx_vcache_helper_loop(const PsxVcacheHelperOps *ops) {
  unsigned hf = 0; /* the frame it serves */
  int dirty = 0;   /* counts not published yet */
  VH_STR(&s_vh.ops, ops);
  for (;;) {
    const unsigned begun = VH_LDA(&s_vh.begun);
    LzHelp *h;
    int fin, moved;
    uint32_t t0;
    const int mode = VH_LD(&s_vh_mode);
    if (mode != 1 || begun == 0 || hf >= begun) { /* nothing to serve */
      if (dirty) { /* its counts (#179's way: by its own thread), before it sleeps */
        acc_publish(2);
        dirty = 0;
      }
      vh_idle(ops, hf, mode != 1 || begun == 0 ? 16000 : 1000);
      continue;
    }
    if (hf + 2 < begun)
      hf = begun - 2; /* the tables of the frames before went to newer ones */
    h = VH_LDA(&s_vh.lz[hf & 1]);
    if (!h) {
      hf++;
      continue;
    }
    VH_STS(&h->inside, 1u);
    if (VH_LDS(&h->stop) || VH_LDA(&h->fseq) != hf + 1) { /* reused: the next */
      VH_STR(&h->inside, 0u);
      hf++;
      continue;
    }
    t0 = qt_now();
    fin = vh_table(h, &moved);
    VH_STR(&h->inside, 0u);
    if (moved) {
      VH_ST(&s_vh.busy_us, s_vh.busy_us + (unsigned)(qt_now() - t0));
      dirty = 1;
    }
    if (fin)
      hf++;
    else if (!moved) {
      if (dirty) {
        acc_publish(2);
        dirty = 0;
      }
      vh_idle(ops, hf, 1000);
    }
  }
}

/* the game thread, done_hook: the frame recorded into tb ended; its store
 * published whole */
static void vh_end(Table *tb) {
  LzHelp *const h = tb->lz ? tb->lz->h : NULL;
  if (!h || VH_LD(&h->fseq) != s_vh.frame)
    return;
  VH_STR(&h->pub, tb->lz->n);
  VH_STR(&h->final, 1u);
  vh_wake();
}

/* ... and before tb records again: the helper leaves it (Dekker's pair:
 * docs, "The table's reuse"; each wait at most one entry's work) */
static void vh_stop(Table *tb) {
  LzHelp *const h = tb->lz ? tb->lz->h : NULL;
  unsigned spins = 0;
  uint32_t t0 = 0;
  if (!h)
    return;
  VH_STS(&h->stop, 1u);
  while (VH_LDS(&h->inside)) {
    if (!spins)
      t0 = qt_now();
    vh_spin(++spins);
  }
  if (spins) { /* (#272 attempt 2: and the longest, which a preempted helper makes) */
    const unsigned us = (unsigned)(qt_now() - t0);
    VH_ST(&s_vh.hs_wait, s_vh.hs_wait + 1);
    if (us > s_vh.hs_max)
      VH_ST(&s_vh.hs_max, us);
  }
}

/* ... then, its counts reset and its store's next frame decided (lz_next):
 * its claim words cleared and its frame begun. A table recording at once
 * this frame is published empty and final, so the helper passes it. */
static void vh_begin(Table *tb) {
  Lazy *const lz = tb->lz;
  LzHelp *h;
  if (!lz)
    return;
  h = lz->h;
  if (!h) { /* its words, once (line-aligned; never freed) */
    char *const p = calloc(1, sizeof(LzHelp) + 63);
    if (!p)
      return; /* (no helper on this table: today's paths) */
    h = (LzHelp *)(((uintptr_t)p + 63) & ~(uintptr_t)63);
    h->tb = tb;
    lz->h = h;
    lz->cl = h->cl;
    lz->cov = h->cov;
  } else {
    memset(h->cl, 0, sizeof h->cl); /* FRESH */
    memset(h->cov, 0, sizeof h->cov);
  }
  VH_ST(&h->pub, 0u);
  VH_ST(&h->hdone, 0u);
  VH_ST(&h->final, tb->lazy ? 0u : 1u);
  VH_STS(&h->stop, 0u);
  s_vh.hd = 0;
  VH_STR(&h->fseq, ++s_vh.frame);
  VH_STR(&s_vh.lz[(s_vh.frame - 1) & 1], h);
  VH_STR(&s_vh.begun, s_vh.frame);
  vh_wake();
}

void psx_vcache_set_helper(int mode) {
  pend_flush();
  /* (relaxed: the helper's loop reads it on its own thread) */
  __atomic_store_n(&s_vh_mode, mode < 0 ? 0 : mode > 2 ? 2 : mode, __ATOMIC_RELAXED);
}
int psx_vcache_helper_mode(void) { return s_vh_mode; }

void psx_vcache_helper_stats(PsxVcacheHelperStats *out) {
  const unsigned *const g = g_vcache_rec[0], *const w = g_vcache_rec[1], *const x = g_vcache_rec[2];
#define R(a, i) __atomic_load_n(&(a)[i], __ATOMIC_RELAXED)
  out->worked = R(x, VCR_WORKED);
  out->ents = R(x, VCR_ENTS);
  out->busy_us = VH_LD(&s_vh.busy_us);
  out->kept = R(g, VCR_KEPT);
  out->behind = R(g, VCR_BEHIND);
  out->steal = R(g, VCR_STEAL) + R(w, VCR_STEAL);
  out->drop = R(g, VCR_DROP) + R(w, VCR_DROP);
  out->adopt = R(g, VCR_ADOPT) + R(w, VCR_ADOPT);
#undef R
  out->hs_wait = VH_LD(&s_vh.hs_wait);
  out->hs_max_us = VH_LD(&s_vh.hs_max);
  out->far_full = __atomic_load_n(&g_vcache_stats[0].far_full, __ATOMIC_RELAXED) +
                  __atomic_load_n(&g_vcache_stats[1].far_full, __ATOMIC_RELAXED);
}

#if VH_HOST_THREAD
/* the host's helper thread (VC_HELPER=1; qemu-i386 runs it as the host's
 * --walk-lazy runs its walk) */
static pthread_mutex_t s_vh_mx = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t s_vh_cv = PTHREAD_COND_INITIALIZER;
static int s_vh_sig;
static void vh_host_sleep(unsigned us) {
  struct timespec ts;
  clock_gettime(CLOCK_REALTIME, &ts);
  ts.tv_nsec += (long)us * 1000;
  ts.tv_sec += ts.tv_nsec / 1000000000;
  ts.tv_nsec %= 1000000000;
  pthread_mutex_lock(&s_vh_mx);
  if (!s_vh_sig)
    pthread_cond_timedwait(&s_vh_cv, &s_vh_mx, &ts);
  s_vh_sig = 0;
  pthread_mutex_unlock(&s_vh_mx);
}
static void vh_host_wake(void) {
  pthread_mutex_lock(&s_vh_mx);
  s_vh_sig = 1;
  pthread_cond_signal(&s_vh_cv);
  pthread_mutex_unlock(&s_vh_mx);
}
static void *vh_host_main(void *arg) {
  static const PsxVcacheHelperOps ops = {vh_host_sleep, vh_host_wake};
  (void)arg;
  psx_vcache_helper_loop(&ops);
  return NULL;
}
static void vh_host_start(void) {
  static int started;
  pthread_t t;
  if (started)
    return;
  if (pthread_create(&t, NULL, vh_host_main, NULL) != 0) {
    PsyX_Log("vcache helper: no thread: vc_helper=0 (#272)");
    psx_vcache_set_helper(0);
    return;
  }
  pthread_detach(t);
  started = 1;
}
#endif

static void done_hook(void) {
  Rec *const r = &s_rec[s_pres];
  VCacheStats *const st = &g_vcache_stats[s_pres];
  if (!s_pres)
    pend_flush(); /* #259 (FR_AHEAD): the frame's last record, before its count and end */
  st->frames++;
  if (r->count > st->peak)
    st->peak = r->count;
  if (s_pres) { /* the presenter's: its next frame begins at psx_vcache_pres_begin */
    s_pres = 0;
    return;
  }
  acc_publish(0); /* the game thread's counts of this frame (#179) */
  if (s_lazy_logic == LZ_QUOTA) { /* #204: the next frame's quota */
    if (r->tab->lazy)
      qt_frame_end(s_qt.n);
    else { /* (beside in-between frames: worked out at once) */
      s_qt.q = QT_START;
      s_qt.nh = 0;
      s_qt.ends = __atomic_load_n(&s_walk.ends, __ATOMIC_ACQUIRE);
    }
    s_qt.n = 0;
  }
  if (s_vh_mode == 1) /* #272: the frame's store published whole, for the helper's tail */
    vh_end(r->tab);
  r->count = 0;
  if (s_tab1) /* the other table records the next frame (D71) */
    r->tab = r->tab == &s_tab0 ? s_tab1 : &s_tab0;
  if (++r->gen == VC_GEN_END) { /* came round: no old entry may look current */
    s_tab0.stale = 1;
    if (s_tab1)
      s_tab1->stale = 1;
    r->gen = 1;
  }
  if (s_vh_mode == 1) /* #272: the helper leaves the table before anything in it is reset */
    vh_stop(r->tab);
  /* each table is cleared as it starts recording, not while the other
   * frame's walk may still read it */
  if (r->tab->stale)
    table_clear(r->tab);
  r->tab->nfar = 0;
  r->tab->nlfar = 0;
  r->tab->nlog = 0;
  drop_reset(r->tab); /* #378 */
  r->tab->idx_gen = 0;
  s_acc[0].lc_line = 0; /* #296: the game thread's Sink lc_line, as the table's was */
  r->tab->nx = r->tab->nlost = r->tab->xlc_line = r->tab->nxlfar = 0; /* #237 */
  r->tab->rp_g0 = g_ngte_gen; /* #259: RpE's origin */
  /* its projections kept for its walk (#179), unless the presenter draws
   * in-between frames */
  if (s_since_pres < 255)
    s_since_pres++;
  lz_next(r->tab, (s_lazy_logic == 2 || /* not tied to s_lazy (#198) */
                   ((s_lazy_logic == 1 || s_lazy_logic == LZ_QUOTA) && s_since_pres > LZ_QUIET)));
  if (s_vh_mode == 1) /* #272: its claim words cleared, its frame begun */
    vh_begin(r->tab);
}

int psx_vcache_double(void) {
  if (!s_tab1)
    s_tab1 = table_new();
  return s_tab1 ? 0 : -1;
}

void psx_vcache_frame_take(PsxVcacheFrame *f) {
  pend_flush(); /* #259 (FR_AHEAD): every record in the table before the walk has it */
  f->tab = s_rec[VC_LOGIC].tab;
  f->gen = s_rec[VC_LOGIC].gen;
  f->sky = g_sky_cut && g_sky_cut->id ? psx_sky_cut_linked(*g_sky_cut->id) : 0;
}

void psx_vcache_frame_use(const PsxVcacheFrame *f) {
  if (!f && s_rtab)
    acc_publish(1); /* the walk's end: its counts (#179) */
  if (f)
    s_acc[1].lc_line = 0; /* #296: the walk's Sink lc_line, by its own thread as it starts */
  s_rtab = f ? (const Table *)f->tab : NULL;
  if (s_lazy_logic == LZ_QUOTA) { /* #204: the quota's clock, on the walk's thread */
    if (f)
      s_walk.start_us = qt_now();
    else {
      s_walk.end_us = qt_now();
      __atomic_fetch_add(&s_walk.ends, 1, __ATOMIC_RELEASE);
    }
  }
  __atomic_store_n(&s_walk.busy, f != NULL, __ATOMIC_RELAXED); /* #179 */
  s_rgen = f ? f->gen : 0;
  s_rsky = f ? f->sky : 0;
}

void psx_vcache_set_grid_corner(int on) { g_vc_grid = on != 0; }

/* its counts, for the log (as hand_lines': never written back) */
static void grid_lines(int window) {
  static VcGridStats base[2];
  int k;
  for (k = 0; k < 2; k++) {
    const VcGridStats *const c = &g_vc_grid_stats[k];
    const VcGridStats v = {__atomic_load_n(&c->named, __ATOMIC_RELAXED), __atomic_load_n(&c->quads, __ATOMIC_RELAXED),
                           __atomic_load_n(&c->asked, __ATOMIC_RELAXED), __atomic_load_n(&c->found, __ATOMIC_RELAXED),
                           __atomic_load_n(&c->twice, __ATOMIC_RELAXED)};
    const VcGridStats b = window ? base[k] : (VcGridStats){0};
    if (window)
      base[k] = v;
    if (v.named != b.named || v.quads != b.quads)
      PsyX_Log("vcache grid corners%s: %u moved corners named; %u of the world's quads with a corner on such a pixel, "
               "%u asked of the order, %u drawn at their own point, %u with two (#386)",
               k ? " in-between" : "", v.named - b.named, v.quads - b.quads, v.asked - b.asked, v.found - b.found,
               v.twice - b.twice);
  }
}

int psx_vcache_get(uint32_t ref, VCacheVert *out) {
  uint32_t slot = ref & VREF_SLOT, d = (ref >> VREF_CAND_SHIFT) & 3;
  const Table *t = s_rec[VC_LOGIC].tab;
  if (!slot || slot > VC_SIZE + VC_OV) /* (#221: the overflow's too) */
    return 0;
  if (d >= T_N(t->s[slot - 1].tag))
    d = 0;
  cand_pos(t, &t->s[slot - 1].c[0], &out->dx, &out->dy); /* the same for every polygon */
  out->w = t->s[slot - 1].c[d].w;
  return 1;
}

void psx_vcache_enable(int mode) {
#if VH_HOST_THREAD
  const char *const full = getenv("VC_RESOLVE_FULL");
  s_resolve_full = full && !strcmp(full, "1");
#endif
  pend_flush(); /* #259 (FR_AHEAD) */
#ifndef __vita__
  { /* #221: VC_OVERFLOW=0, the probe's 32 slots as before (host builds) */
    const char *const v = getenv("VC_OVERFLOW");
    if (v && v[0] == '0')
      psx_vcache_set_overflow(0);
  }
  { /* #259: VC_REPEAT=0/1/2 and VC_FAST_REC=0-7 (FR_*), the switches, and
     * VC_LAZY_LOGIC=0-3 (the host keeps every logic projection for its walk
     * in place: 0 works each out at once on the record, as the Vita's game
     * thread mostly does at 60 Hz) (host builds) */
    const char *const r = getenv("VC_REPEAT"), *const f = getenv("VC_FAST_REC"),
                      *const l = getenv("VC_LAZY_LOGIC");
    if (l && l[0] >= '0' && l[0] <= '3')
      psx_vcache_set_lazy_logic(l[0] - '0');
    if (r && r[0] >= '0' && r[0] <= '2')
      psx_vcache_set_repeat(r[0] - '0');
    if (f && f[0] >= '0' && f[0] <= '7')
      psx_vcache_set_fast_record(f[0] - '0');
  }
  { /* #375, #376, #329, #380: VC_HANDOVER=0 to 4, handover= (host builds) */
    const char *const o = getenv("VC_HANDOVER");
    if (o && *o)
      psx_vcache_set_handover(atoi(o));
    if (getenv("VC_HANDOVER_PINS"))
      g_vc_hand_pins = atoi(getenv("VC_HANDOVER_PINS")) != 0;
  }
  { /* #400: VC_NEAR_SPLIT=0/1, near_split= (host builds) */
    const char *const o = getenv("VC_NEAR_SPLIT");
    if (o && *o)
      psx_vcache_set_near_split(atoi(o));
  }
  { /* #386: VC_GRID_CORNER=0/1, grid_corner= (host builds) */
    const char *const o = getenv("VC_GRID_CORNER");
    if (o && *o)
      psx_vcache_set_grid_corner(atoi(o));
  }
  { /* #381: VC_SKY_CUT=0/1, sky_cut= (host builds) */
    const char *const o = getenv("VC_SKY_CUT");
    if (o && *o)
      psx_vcache_set_sky_cut(atoi(o));
  }
  { /* #272: VC_HELPER=0/1/2 (psx_vcache_set_helper), 1 with its thread here */
    const char *const h = getenv("VC_HELPER");
    if (h && h[0] >= '0' && h[0] <= '2') {
      psx_vcache_set_helper(h[0] - '0');
#if VH_HOST_THREAD
      if (s_vh_mode == 1)
        vh_host_start();
#else
      if (s_vh_mode == 1) {
        PsyX_Log("vcache helper: no helper thread in this build: vc_helper=0 (#272)");
        psx_vcache_set_helper(0);
      }
#endif
    }
  }
#endif
  if (VH_MUTANT(73))
    g_vc_grid = s_sky_want = 1;
  if (mode >= 2 && !VH_MUTANT(75)) /* #401: before the hooks, which the clipper asks */
    psx_sky_cut_set(s_sky_want);
  g_psyxRtpHook = mode >= 2 ? rtp_hook : NULL;
  g_psyxRtpValueHook = mode >= 2 ? rtp_value_hook : NULL;
  g_psyxRtpDeriveHook = mode >= 2 ? derive_hook : NULL; /* #189 */
  psx_vcache_polys = mode != 0;
  s_ot_done = mode != 0;
}

void psx_vcache_ot_done(void) {
  if (s_ot_done)
    done_hook();
}

static PsxVcacheValueHook pres_begin(int walks) {
  Rec *const r = &s_rec[VC_PRES];
  pend_flush(); /* #259 (FR_AHEAD): the logic draw's last record before the presenter's frame */
  s_pres = 0;
  s_pres_async = 0; /* (the last one ended at its buffer's close, before the join) */
  if (!s_ot_done)
    return NULL;
  if (g_psyxRtpValueHook && !r->tab) { /* recording: the presenter's table, once */
    r->tab = table_new(); /* (its projections' store, #193: lz_next) */
    /* and its answers' array for its frames on its own thread (#162),
     * "not found" where its walk hasn't written (integer, affine) */
    if (r->tab && !s_pres_side) {
      VCacheVert *const side = malloc(sizeof(VCacheVert) * (MAX_VERTEX_BUFFER_SIZE + 6));
      int i;
      if (side) {
        for (i = 0; i < MAX_VERTEX_BUFFER_SIZE + 6; i++) {
          side[i].dx = side[i].dy = 0;
          side[i].w = 1;
        }
        s_pres_side = side;
      }
    }
  }
  if (!r->tab) /* tex_filter only (polygons just marked), or no memory: as before #158 */
    return NULL;
  pres_next();
  s_pres = walks != 0;
  return s_pres && g_psyxRtpValueHook ? pres_rtp_value_hook : NULL;
}

/* the presenter's derive hook (#189) on with its value hook */
PsxVcacheValueHook psx_vcache_pres_begin(int walks) {
  const PsxVcacheValueHook h = pres_begin(walks);
  if (s_pres_derive)
    *s_pres_derive = h ? pres_derive_hook : NULL;
  return h;
}

/* The presenter's frame on its own thread (#162) */
int psx_vcache_pres_async_ok(void) {
  return g_psyxRtpValueHook && s_rec[VC_PRES].tab && s_pres_side;
}

void psx_vcache_pres_detach(void) {
  if (s_pres) {
    s_pres = 0;
    s_pres_async = 1;
  }
}

void psx_vcache_pres_end(void) {
  const Rec *const r = &s_rec[VC_PRES];
  VCacheStats *const st = &g_vcache_stats[VC_PRES];
  if (!s_pres_async)
    return;
  st->frames++; /* done_hook's, for the presenter's frame */
  if (r->count > st->peak)
    st->peak = r->count;
  s_pres_async = 0;
}

const VCacheVert *psx_vcache_pres_side(void) { return s_pres_side; }
