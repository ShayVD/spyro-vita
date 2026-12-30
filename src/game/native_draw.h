/* Native draw lists (decisions D82, D86, D91; docs/native-plan.md stage 2).
 *
 * A hand renderer still takes each PS1 primitive's space where it always
 * did (so the primitive buffer's pointer and every bound check are
 * unchanged), but instead of linking the primitive into its OT bucket for
 * PsyCross to parse, it writes the primitive's words as a record into the
 * list's record pool. Into the bucket goes a marker in the primitive's own
 * space:
 *
 *   tag     len 2, the 24-bit link (OtAppend's, as for any primitive)
 *   word 1  ND_MAGIC | pool << 11 | the list's serial (11 bits)
 *   word 2  the word offset of its first record in that pool
 *
 * Both words have a zero top byte, GP0 NOPs to anything that doesn't know
 * the marker. A primitive appended to a bucket whose tail is a marker of
 * this list joins that marker's records instead (the last record's link),
 * so a marker stands for every primitive the renderers put in a row into
 * one bucket. When the OT walk reaches it (gpu_walk.c calls nd_packet, D117;
 * PsyCross's patch 0010 hooked it in before), it emits the records as
 * PsyCross's Process*Poly would have emitted the primitives: the same
 * splits (psx_gpu_add_split with the same flags under the same draw state)
 * and the same vertices, in the OT's own order: buckets, FIFO within a
 * bucket, the HUD chain last.
 *
 * A record (D91): the next record's offset (ND_END: none), the kind
 * (ND_K_*), then the primitive's words after its tag as the PS1 primitive
 * holds them (the colour word with the code byte, then each vertex's
 * colour, x/y and texture word as the kind has them). The renderers store
 * no more than the primitive's own words; the walk, on the parse thread
 * (D71), turns them into the walk's GrVertex (MakeVertex*'s order, a quad's
 * 0, 1, 3, 2) and adds the draw offset, the draw environment's dither
 * flag, the vertex cache's hook and a quad's split into two triangles.
 *
 * The hottest sites (D86) write the record straight from the values they
 * would have stored (nd_open, nd_mk_*, then nd_put, nd_chain_rec or the
 * face loops' LinkRec), and skip the PS1 primitive's stores.
 *
 * Joins are found in a side table (D91), not by reading the tail packet and
 * the marker's first record back: nothing on the game thread reads a pool.
 * The records of everything appended between two OT links (func_80016784,
 * order_table.c, which every DrawOTag in the game is given) are one list's;
 * the two pools take turns per list, so the walk of a list reads its pool
 * while the game writes the next list's. A full pool, or native_draw off,
 * leaves the primitive linked as it is. */
#ifndef NATIVE_DRAW_H
#define NATIVE_DRAW_H

#include "mips2c_rt.h"
#include "psx_mem.h"

#include <stddef.h>
#include <string.h>

#define AT32_ND(a) (*(u32 *)P32_DEC((uintptr_t)(u32)P32_ENC(a)))
#define ADDR_ND(sym) ((u32)(uintptr_t)P32_ENC(sym))

/* config: native_draw=1 (host --native-draw): the renderers' records, which
 * need fast_render=2. native_draw=2 (host --native-draw 2, D92): the
 * renderers build their PS1 primitives as with 0, and the walk parses them
 * with the records' converter (nd_packet). With 1 and 2 the walk also parses
 * the other producers' polygon packets so (the particles, shadows, flame,
 * HUD), unless nd_fast=0. */
extern int g_native_draw;
extern int g_nd_fast;
/* host --native-draw-check: each converted renderer's call runs both ways */
extern int g_nd_check;
/* config nd_ab=1 (D91, D92, diagnostic): native_draw 0, 1 and 2 take turns
 * by blocks of lists, each timed on its own (nd_ab_slot) */
extern int g_nd_ab;

enum {
  ND_MAGIC = 0x4E4000u, /* bits 12-23 */
  ND_POOLS = 2,
  ND_SERIAL = 0x7FFu, /* word 1's serial bits */
  ND_MAXW = 14u,      /* the longest record (a GT4) */
};
#define ND_END 0xFFFFFFFFu /* a record's next: none */

/* The primitive kinds the renderers build, by their GP0 layout: a record's
 * word 1, and the words after its tag (ND_BODY) */
enum { ND_K_F3, ND_K_F4, ND_K_G3, ND_K_G4, ND_K_FT3, ND_K_FT4, ND_K_GT3, ND_K_GT4, ND_K_E1 };
#define ND_BODY(kind)                                                          \
  ((kind) == ND_K_F3    ? 4u                                                   \
   : (kind) == ND_K_F4  ? 5u                                                   \
   : (kind) == ND_K_G3  ? 6u                                                   \
   : (kind) == ND_K_G4  ? 8u                                                   \
   : (kind) == ND_K_FT3 ? 7u                                                   \
   : (kind) == ND_K_FT4 ? 9u                                                   \
   : (kind) == ND_K_GT3 ? 9u                                                   \
   : (kind) == ND_K_GT4 ? 12u                                                  \
                        : 1u)

typedef struct {
  u32 *w;
  u32 n, cap; /* words (n: what its last list used) */
} NdPool;

extern NdPool g_nd_pool[ND_POOLS];
extern u32 g_nd_cur; /* the pool being written */

/* What a record site touches, in one place (D91: under -fno-strict-aliasing
 * every store makes the compiler reload these; one base address serves
 * them all) */
typedef struct {
  u32 *wp, *lim, *base; /* the pool being written: the next free word, the
                           last start a record fits at, its start */
  u32 key;              /* the side table's high bits: the list's serial << 21 */
  u32 id;               /* word 1 of this list's markers: ND_MAGIC, pool, serial */
  int on;               /* the renderer running now emits records (nd_begin) */
} NdCursor;
extern NdCursor g_nd;

/* At a converted renderer's start and end. */
void nd_begin(void);
void nd_end(void);
/* func_80016784: the OT is linked and handed to DrawOTag. */
void nd_list_linked(void);
/* At start-up (after the config): the walk gives nd_packet each packet
 * from then on (g_nd_walk), when native_draw or its check is on. */
void nd_init(void (*log)(const char *fmt, ...));
extern int g_nd_walk;
/* The walk's (gpu_walk.c): a packet with a nonzero length, 1 if it emitted
 * it (a marker's records, or nd_fast's parse of a whole packet), else 0
 * and the walk parses it. */
struct PsxGpuWalk; /* psx_gpu.h */
int nd_packet(struct PsxGpuWalk *w, uintptr_t packet);
/* The walk's: one polygon command it parses itself (PsyCross's polygon
 * parsers before D117), as they made it. w: the walk whose vertex buffer,
 * splits, draw environment and direct ranges they go to (D122). */
void nd_poly(struct PsxGpuWalk *w, const u32 *c);
/* A log line with the counts since the last call (prefix: "native draw N:") */
void nd_report(int vblank);
/* host --native-draw-check: the call both ways (native_draw_check.c) */
typedef u32 (*NdFn)(u32, u32, u32, u32);
u32 nd_check(const char *name, NdFn fn, u32 a0, u32 a1, u32 a2, u32 a3);
void nd_check_began(void); /* nd_begin, for the check */
void nd_check_set_log(void (*log)(const char *fmt, ...));
void nd_check_report(void);
int nd_check_failed(void);
/* host --native-draw-parse-check (D92): a packet nd_packet parses, parsed
 * by PsyCross's walk too (the reference library's, SPYRO_PSYCROSS_REF) from
 * the same state and compared; fast's answer */
extern int g_nd_pcheck;
int nd_pcheck_packet(struct PsxGpuWalk *w, const u32 *m,
                     int (*fast)(struct PsxGpuWalk *w, const u32 *m));
void nd_pcheck_report(void);

/* The side table (D91): this list's markers by their address, each with
 * its last record, so a join reads neither the tail packet (in the arena)
 * nor the marker's records (in the pool). The key is the marker's 21-bit
 * arena offset and the list's serial; a marker whose entry another took is
 * only not joined again (a new marker, the same triangles). */
enum { ND_SIDE_N = 1024 };
typedef struct {
  u32 key, last;
} NdSide;
extern NdSide g_nd_side[ND_SIDE_N];
#define ND_SIDE_AT(p) (&g_nd_side[((p) >> 2) & (ND_SIDE_N - 1)])
#define ND_SIDE_KEY(p) (((p) & 0x1FFFFFu) | g_nd.key)

/* Direct vertices (D99, src/platform/common/psx_lean.h). config
 * nd_direct=1 (host --nd-direct), with native_draw 1 or 2: each triangle
 * the walk makes (em_prim: the records and the polygon packets it parses)
 * that the PS1 GPU doesn't skip leaves the walk in the GPU renderer's lean
 * form (its UV box in the vertex's spare bytes), and its vertices are
 * listed (nd_direct_ranges), so the renderer draws them as they are.
 * nd_direct=2 (the Vita's check): the walk lists them but leaves them as
 * before, and the renderer converts them itself and compares. The platform
 * says whether its renderer takes them now (g_nd_direct_ok: the Vita's lean
 * GL path; the host's software rasterizer, which doesn't read those bytes),
 * and a list is walked direct only then: the mode goes to the walk with the
 * list (g_psx_walk_nd's ND_WALK_* bits). */
extern int g_nd_direct;
extern int g_nd_direct_ok;
enum { ND_WALK_DIRECT = 0x10, ND_WALK_RANGES = 0x20 };
/* The direct triangles of the vertex buffer the game thread's walk is
 * filling: n ranges of vertex indices, [r[2i], r[2i + 1]), ascending, whole
 * triangles. They go when the walk empties the buffer (its ndr, D122), so
 * read them at GR_UpdateVertexBuffer. */
enum { ND_DR_MAX = 2048 };
int nd_direct_ranges(const u32 **r);
/* the walk whose ranges nd_direct_ranges gives (NULL: the game thread's) */
extern struct PsxGpuWalk *g_nd_ranges_walk;
/* host --nd-direct-check: every packet the walk parses itself both ways
 * from the same state, the direct triangles compared with the reference's
 * after psx_lean.h's rule (native_draw.c) */
extern int g_nd_dcheck;
void nd_dcheck_report(void);

/* nd_ab=1: native_draw 0, 1 or 2, the one the list being built now is
 * counted under, or -1 (a block's first lists, or nd_ab off) */
enum { ND_AB_VARIANTS = 3 };
int nd_ab_slot(void);
/* the lists counted under each since the last call */
void nd_ab_take(unsigned lists[ND_AB_VARIANTS]);

/* a pool full: primitives left as they are (nd_report) */
extern unsigned g_nd_fallback;

/* OtAppend: the bucket's tail (+0) and head (+4), new primitives on the end */
static inline void nd_ot_append(u32 slot, u32 prim) {
  u32 tail = AT32_ND(slot);
  AT32_ND(slot) = prim;
  if (tail) {
    u32 t = MIPS_KUSEG(tail);
    *(u16 *)P32_DEC((uintptr_t)t) = (u16)prim;
    *(u8 *)P32_DEC((uintptr_t)(t + 2)) = (u8)(prim >> 16);
  } else {
    AT32_ND(slot + 4) = prim;
  }
}

/* Room for a record in the current pool, or NULL (none, or full). */
static inline u32 *nd_reserve(void) {
  u32 *const r = g_nd.wp;
  return r < g_nd.lim ? r : NULL;
}

/* The records of a primitive, from the words it would hold (c0: the colour
 * word with the code byte; uvN: texture words, uv0's high half the CLUT,
 * uv1's the tpage), in the primitive's order. r: nd_reserve's; each takes
 * its room (the game thread never reads a record back). */
#define ND_REC(r, kind) ((r)[0] = ND_END, (r)[1] = (kind))

static inline void nd_mk_f(u32 *r, int quad, u32 c0, u32 xy0, u32 xy1, u32 xy2, u32 xy3) {
  ND_REC(r, quad ? ND_K_F4 : ND_K_F3);
  r[2] = c0;
  r[3] = xy0;
  r[4] = xy1;
  r[5] = xy2;
  if (quad)
    r[6] = xy3;
  g_nd.wp = r + 2 + (quad ? 5 : 4);
}

static inline void nd_mk_g3(u32 *r, u32 c0, u32 xy0, u32 c1, u32 xy1, u32 c2, u32 xy2) {
  ND_REC(r, ND_K_G3);
  r[2] = c0;
  r[3] = xy0;
  r[4] = c1;
  r[5] = xy1;
  r[6] = c2;
  r[7] = xy2;
  g_nd.wp = r + 2 + 6;
}

static inline void nd_mk_g4(u32 *r, u32 c0, u32 xy0, u32 c1, u32 xy1, u32 c2, u32 xy2, u32 c3,
                            u32 xy3) {
  ND_REC(r, ND_K_G4);
  r[2] = c0;
  r[3] = xy0;
  r[4] = c1;
  r[5] = xy1;
  r[6] = c2;
  r[7] = xy2;
  r[8] = c3;
  r[9] = xy3;
  g_nd.wp = r + 2 + 8;
}

/* FT3/FT4; an FT3 with every vertex at -1 (SCE's tpage-only hack) sets the
 * tpage only (the walk sees it) */
static inline void nd_mk_ft(u32 *r, int quad, u32 c0, u32 xy0, u32 uv0, u32 xy1, u32 uv1,
                            u32 xy2, u32 uv2, u32 xy3, u32 uv3) {
  ND_REC(r, quad ? ND_K_FT4 : ND_K_FT3);
  r[2] = c0;
  r[3] = xy0;
  r[4] = uv0;
  r[5] = xy1;
  r[6] = uv1;
  r[7] = xy2;
  r[8] = uv2;
  if (quad) {
    r[9] = xy3;
    r[10] = uv3;
  }
  g_nd.wp = r + 2 + (quad ? 9 : 7);
}

static inline void nd_mk_gt3(u32 *r, u32 c0, u32 xy0, u32 uv0, u32 c1, u32 xy1, u32 uv1, u32 c2,
                             u32 xy2, u32 uv2) {
  ND_REC(r, ND_K_GT3);
  r[2] = c0;
  r[3] = xy0;
  r[4] = uv0;
  r[5] = c1;
  r[6] = xy1;
  r[7] = uv1;
  r[8] = c2;
  r[9] = xy2;
  r[10] = uv2;
  g_nd.wp = r + 2 + 9;
}

static inline void nd_mk_gt4(u32 *r, u32 c0, u32 xy0, u32 uv0, u32 c1, u32 xy1, u32 uv1, u32 c2,
                             u32 xy2, u32 uv2, u32 c3, u32 xy3, u32 uv3) {
  ND_REC(r, ND_K_GT4);
  r[2] = c0;
  r[3] = xy0;
  r[4] = uv0;
  r[5] = c1;
  r[6] = xy1;
  r[7] = uv1;
  r[8] = c2;
  r[9] = xy2;
  r[10] = uv2;
  r[11] = c3;
  r[12] = xy3;
  r[13] = uv3;
  g_nd.wp = r + 2 + 12;
}

/* The primitive at prim (built and about to be linked) as a record in the
 * current pool, or NULL if it's full. KIND is a constant at every call, so
 * the copy unrolls. */
static inline __attribute__((always_inline)) u32 *nd_rec(int kind, u32 prim) {
  u32 *r = nd_reserve(), i;
  if (!r)
    return NULL;
  ND_REC(r, (u32)kind);
  for (i = 0; i < ND_BODY(kind); i++)
    r[2 + i] = AT32_ND(prim + 4 + i * 4);
  g_nd.wp = r + 2 + ND_BODY(kind);
  return r;
}

/* The record just built at r: its word offset in the current pool. */
static inline u32 nd_at(const u32 *r) { return (u32)(r - g_nd.base); }

/* A marker at prim for the record at word `at`, its first and last */
static inline void nd_mark(u32 prim, u32 at) {
  NdSide *const e = ND_SIDE_AT(prim);
  e->key = ND_SIDE_KEY(prim);
  e->last = at;
  AT32_ND(prim) = 0x2000000u;
  AT32_ND(prim + 4) = g_nd.id;
  AT32_ND(prim + 8) = at;
}

/* 1 if the packet at p (a bucket's tail) is a marker of this list (the
 * check's; the renderers ask the side table) */
static inline int nd_is_mark(u32 p) {
  const u32 t = MIPS_KUSEG(p);
  return AT32_ND(t) >> 24 == 2 && AT32_ND(t + 4) == g_nd.id;
}

/* The record just built at r, for the primitive whose space is prim, about
 * to go on the end of a bucket whose tail is `tail`: 1 if it joined the
 * marker at that tail (no link to make); 0 if prim is now a marker of its
 * own, which the caller links as it would the primitive. */
static inline __attribute__((always_inline)) int nd_commit(u32 *r, u32 tail, u32 prim) {
  const u32 at = nd_at(r);
  if (tail) {
    NdSide *const e = ND_SIDE_AT(tail);
    if (e->key == ND_SIDE_KEY(tail)) {
      g_nd.base[e->last] = at; /* the last record's next */
      e->last = at;
      return 1;
    }
  }
  nd_mark(prim, at);
  return 0;
}

/* The primitive just built at prim, about to go on the end of a bucket
 * whose tail is `tail`: nd_commit's answer, or 0 with the primitive left as
 * it is when the pool is full. */
static inline __attribute__((always_inline)) int nd_take(int kind, u32 tail, u32 prim) {
  u32 *r = nd_rec(kind, prim);
  if (!r) {
    g_nd_fallback++;
    return 0;
  }
  return nd_commit(r, tail, prim);
}

/* A site that builds its record from values (D86): room for a record when
 * native_draw is on, else NULL, and the caller builds the primitive as it
 * always did (whose link then counts a full pool's fallback). Then an
 * nd_mk_* and nd_put, nd_chain_rec or the face loops' LinkRec. nv: the
 * vertices (the room is always a GT4's). */
static inline __attribute__((always_inline)) u32 *nd_open(u32 nv) {
  (void)nv;
  return g_nd.on ? nd_reserve() : NULL;
}

/* nd_commit into an OT slot (OtAppend's: tail +0, head +4) */
static inline __attribute__((always_inline)) void nd_put(u32 *r, u32 slot, u32 prim) {
  if (!nd_commit(r, AT32_ND(slot), prim))
    nd_ot_append(slot, prim);
}

/* OtAppend with the primitive as a record (env's slots) */
static inline __attribute__((always_inline)) void nd_append(int kind, u32 slot, u32 prim) {
  if (!nd_take(kind, AT32_ND(slot), prim))
    nd_ot_append(slot, prim);
}

#define nd_g3(slot, prim) nd_append(ND_K_G3, slot, prim)
#define nd_g4(slot, prim) nd_append(ND_K_G4, slot, prim)
#define nd_gt3(slot, prim) nd_append(ND_K_GT3, slot, prim)
#define nd_gt4(slot, prim) nd_append(ND_K_GT4, slot, prim)
#define nd_e1(slot, prim) nd_append(ND_K_E1, slot, prim)

/* A chain the code links by hand and puts into a bucket whole (the sky):
 * records join the marker at its end. */
typedef struct {
  u32 head, tail; /* 0: empty */
} NdChain;

static inline void nd_chain_link(NdChain *c, u32 prim) {
  if (c->tail) {
    const u32 t = MIPS_KUSEG(c->tail);
    *(u16 *)P32_DEC((uintptr_t)t) = (u16)prim;
    *(u8 *)P32_DEC((uintptr_t)(t + 2)) = (u8)(prim >> 16);
  } else {
    c->head = prim;
  }
  c->tail = prim;
}

/* The primitive just built at prim (kind), on the chain's end: as a record,
 * or itself (len words after its tag) when the pool is full */
static inline __attribute__((always_inline)) void nd_chain(NdChain *c, int kind, u32 prim, u32 len) {
  if (nd_take(kind, c->tail, prim))
    return;
  if (AT32_ND(prim + 4) != g_nd.id)
    AT32_ND(prim) = len << 24; /* not a marker: the primitive, link 0 */
  nd_chain_link(c, prim);
}

/* nd_chain for a record built from values (r: nd_open's) */
static inline __attribute__((always_inline)) void nd_chain_rec(NdChain *c, u32 *r, u32 prim) {
  if (!nd_commit(r, c->tail, prim))
    nd_chain_link(c, prim);
}

/* terrain_gpu=1, 2 and 3 (#355, #357, docs/terrain-gpu.md): what the walk
 * needs to give the list's triangles a depth. Per list, filled only when the mode is
 * on: the 24-bit link of each bucket's first packet with the bucket's slot,
 * in the walk's order (func_80016784), the HUD chain's first packet, and
 * the primitive space the environment renderer took (EnvDraw), whose
 * packets are the terrain's. The game's two tables take turns per list as
 * the record pools do; the presenter has its own. The table goes to the
 * walk with the list: its number in the records' mode, from bit
 * ND_WALK_SLOTS up (0: none). */
enum { ND_WALK_SLOTS = 8, OT_SLOTS_MAX = 2048 };
typedef struct {
  int linked;       /* its list is linked: the next one starts it again */
  int bad;          /* terrain in two places: the list is drawn as with 0 */
  u32 lo, hi;       /* the terrain's packets: [lo, hi), from the game's
                       memory on (MEM_OT_OFS: links can wrap in their 24
                       bits where that isn't 16 MB-aligned) */
  u32 hud;          /* the HUD chain's first, if has_hud */
  u32 gpu;          /* terrain_gpu=1: the packet of the terrain the GPU draws
                       in this list (psx_terrain.h), 0 none. lo and hi are
                       then its place in the list, empty or not. */
  int has_hud, n;   /* buckets that aren't empty */
  struct {
    u32 head, slot;
  } b[OT_SLOTS_MAX];
} OtSlots;
/* NULL with terrain_gpu 0 (gpu_walk.c psx_terrain_gpu) */
extern OtSlots *g_ot_slots[2], *g_pres_ot_slots;
extern int g_ot_slots_cur;
#ifdef RENDER_PRES
#define OT_SLOTS_NOW() g_pres_ot_slots
#else
#define OT_SLOTS_NOW() g_ot_slots[g_ot_slots_cur]
#endif

/* EnvDraw's start and end: no terrain record joins another renderer's
 * marker, nor another's a terrain marker, so a packet is all terrain or
 * none. The end gives the primitive space it took, and the packet of what
 * the GPU draws. With one, terrain drawn into the list a second time is
 * keyed as anything else: over the first, in the walk's order. */
static inline void ot_slots_terrain_begin(void) {
  if (OT_SLOTS_NOW())
    memset(g_nd_side, 0, sizeof(NdSide) * ND_SIDE_N);
}
static inline void ot_slots_terrain_end(u32 from, u32 to, u32 gpu) {
  OtSlots *const t = OT_SLOTS_NOW();
  if (!t)
    return;
  memset(g_nd_side, 0, sizeof(NdSide) * ND_SIDE_N);
  if (t->linked)
    t->linked = t->bad = 0, t->lo = t->hi = t->gpu = 0;
  if (t->gpu || (from == to && !gpu))
    return;
  from = (u32)MEM_OT_OFS(from);
  to = (u32)MEM_OT_OFS(to);
  t->gpu = gpu;
  if (from > to || (t->lo != t->hi && t->hi != from))
    t->bad = 1;
  else if (t->lo == t->hi)
    t->lo = from, t->hi = to;
  else
    t->hi = to;
}

/* A GT3 the code chains by hand (env's last list): its record, and a marker
 * of its own in its place, tag len 2 and link 0 as `AT32(prim) = 0x9000000`
 * would leave it. 0 if the pool is full (the primitive stays as it is). */
static inline int nd_gt3_chained(u32 prim) {
  u32 *r = nd_rec(ND_K_GT3, prim);
  if (!r) {
    g_nd_fallback++;
    return 0;
  }
  nd_mark(prim, nd_at(r));
  return 1;
}

#endif
