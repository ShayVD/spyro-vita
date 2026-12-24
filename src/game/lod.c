/* Longer draw distance (decisions D49, docs/presentation.md "Draw
 * distance"): optional, off by default. What the game draws at a distance is
 * decided by three render-side numbers, scaled here as the hand-written
 * renderers read them (tools/mips2c/hints.yaml `before`, the PORT_LOD_*
 * macros in mips2c_rt.h):
 *
 *  - the world's high-detail distance, g_Environment.m_LodDistance (0x8000,
 *    initialization.c). func_800258F0 puts each sector in the near
 *    (textured, high-poly) or far (low-poly) list by it, and the far and
 *    near draws fade between the two around it. Nothing but r_environment
 *    reads it. A low-poly face with no high-poly one in its place keeps the
 *    original's distance (the fill rule, #354, terrain_fill.h);
 *  - each moby's detail distance, (m_Renderer & 0x3F) << 8 (r_moby
 *    func_8001F158/func_800208FC): it only goes into the draw record
 *    (+0x2E), which picks the model's detail and its animation blending;
 *  - each moby's draw distance, the camera box of m_RenderRadius << 10 that
 *    r_moby's three culling loops test (func_8001F158, func_800208FC,
 *    func_80022A2C). Those loops also set m_WasDrawn, which the logic reads
 *    (func_80051FEC updates every moby drawn last frame, and enemies check
 *    it), so it is never widened in place: the loops run first exactly as on
 *    the PS1, then once more over the same list ("pass 2") for the mobys only
 *    the longer box takes in, appending draw records without touching
 *    m_WasDrawn or the shadow lists, and stopping where the record space
 *    ends. Pass 2's mobys take the low-detail model (moby_cull_hand.c,
 *    #180): they are past the original's draw distance, and the high one
 *    there cost draw calls for no detail that shows.
 *
 * The renderers check no buffer bounds, so more geometry could overrun the
 * primitive space or the near-sector list (128 entries before the next list,
 * D_8006FCF4+0x1C00). With the option on, every draw starts at the lower
 * buffer and spans both, up to 0x600 under the HUD OT, where the HUD's
 * mobys and the sky and particle limit are (D54, D61, present.c
 * PortPolySpace): 0x37A00 bytes, 0x25A00 in reduced-space levels
 * (draw_room). Four guards, all only with the option on:
 *  - hard bounds: r_environment's six sector-list loops end their list early
 *    once the primitive pointer is within ENV_MARGIN of that top (a frame
 *    may then lack some scenery, never write past it), and r_moby's draw
 *    loops stop at the first record pass 2 added once the original's one
 *    buffer is MOBY_SHARE% full (the mobys draw before the world, which
 *    keeps the rest); the near list stops taking sectors one short of its
 *    end;
 *  - a limiter: after every shown draw the bytes used are measured and the
 *    scale backs off before the span or the world's bound gets close, and
 *    with 60 Hz logic in play before the draw passes a work budget
 *    (g_lod.budget, #180; off with the Vita's dd_budget=0 or the host's
 *    --lod-budget 0);
 *  - a new level or gamestate starts again at 1x, then grows;
 *  - while a level loads in a level's gamestate (the balloon ride) every
 *    draw is at 1x: the load rule, level_loading (D283).
 * (The first whole-game run had only the limiter and crashed entering
 * level 40 at 2x: one frame went past the buffer into the world OT.) Until
 * #203 the bound and the limiter kept to one buffer's size, as before D54:
 * a world over 65% of that bound's room (Stone Hill's 52 KB of 66) held 2x
 * at 1x even with the budget off. Only drawn pictures use the longer
 * distances: the hidden 4:3 logic draw of attract demos keeps the original
 * ones, and so do the presenter's 16:9 frames of those demos (the demo
 * rule in port_lod_draw_begin, D224, #236). */
#include "lod.h"

#include "mips2c_rt.h"
#include "present.h"

#include <assert.h> /* PsyCross headers use C11 static_assert */
#include <stdio.h>
#include <string.h>

#include "buffers.h"
#include "common.h"
#include "environment.h"
#include "gamepad.h"
#include "graphics.h"
#include "loaders.h" /* g_LoadStage: the load rule (D283) */
#include "moby.h"
#ifndef RENDER_PRES
#include "psx_arena.h" /* the game's copy only (the fog rule's scan, #334) */
#include "psx_vcache.h" /* the game's copy only (records, dd_free #271) */
#define TERRAIN_FILL_BUILD 1 /* the game's copy only (the fill rule's marks, #354) */
#include "tick60.h" /* the game's copy only (logic60) */
#endif
#include "terrain_fill.h"

extern char D_8006FCF4[];

/* dd_free's default (#271): on; a build with -DSPYRO_DD_FREE_DEFAULT=0
 * starts with it off (the A/B checks of dd_free=0 on every target) */
#ifndef SPYRO_DD_FREE_DEFAULT
#define SPYRO_DD_FREE_DEFAULT 1
#endif
LodConfig g_lod = {LOD_ONE, 0, 0, LOD_BUDGET_60, SPYRO_DD_FREE_DEFAULT, 0, 0, LOD_GPU_OWN, LOD_GPU_VERTS};
int g_lod_k = LOD_ONE; /* this draw's scale */
int g_lod_pass;        /* r_moby's pass 2 is running */
int g_lod_stats;       /* this draw collects statistics */

#define MAX_EXT 1024 /* level mobys with a hysteresis bit */
#define GRACE 0x200  /* as r_moby gives a moby drawn last frame (in /4 units) */
#define POLY_TOP 0x1BA00 /* the HUD's mobys above (draw.c func_8001A40C...) */
#define NEAR_LIST 0x1C00
#define NEAR_END 0x1E00
/* Room left under the span's top when r_environment stops: one near
 * sector's primitives (5,868 bytes at most) plus everything drawn
 * after the world (the sky, particles, HUD: 31,604 at most), both measured
 * over the whole-game tour at 2x (port_lod_report "largest sector", "after
 * the world"; D49, measured again with the span as the room, #203), and
 * about 7.5 KB to spare. At 4x throughout (#261, --lod-guards-only) the
 * largest sector was 6,008 bytes and the most after the world 30,852: 8 KB
 * to spare. The far (low-poly) loop's sectors can be far
 * bigger (57 KB for a background sector at 1x), but with the option on it
 * writes no more than at 1x: polygons inside the longer distance are skipped,
 * and sectors wholly inside it aren't listed, but for the faces the fill rule
 * keeps (#354), which 1x draws too. */
#define ENV_MARGIN 0xB000
#define FAIRY_CARD_BUF 0x600 /* the span's top under the HUD OT: present.c PortPolySpace (D61) */
#define MOBY_SHARE 60 /* pass 2's mobys are drawn while the buffer is under this % */
/* Pass 2's box at most (#261): r_moby rotates the moby's offset from the
 * camera, /4, as 16-bit values (the asm's IR1-3), so a box past 0x7FFF lets
 * in a moby whose offset wraps there and is drawn somewhere else. The
 * original's own boxes never get there in play; the longer one could, at
 * 2x already where an occlusion group puts m_CullingDistance at 0x28000. */
#define BOX_MAX 0x7FFF
/* Past 2x the near list is the first bound a longer distance meets (#261:
 * the whole-game tour fills its 127 at 2.5x in level 60, at 3x in level 35,
 * at 4x in 42 and 43, while at 2x it peaks at 125). So above 2x the limiter
 * also keeps the list's fill: the scale grows past 2x only while the last
 * draw's list is under NEAR_GROW sectors, and the part above 2x halves when
 * it is over NEAR_HIGH, before the bound drops a sector. At 2x and below
 * nothing changes. */
#define NEAR_GROW 104
#define NEAR_HIGH 116

static int s_k = LOD_ONE; /* the limiter's scale for the next draw */
static int s_hold;        /* draws before it may grow again */
static uint32_t s_ext[2][MAX_EXT / 32]; /* level mobys drawn by pass 2 */
static int s_ext_cur;
static int s_level = -1, s_gamestate = -1;
static int s_loaded; /* a save state was loaded: the next draw at full scale */
static int s_demo_shown; /* the game's last draw was a shown attract-demo draw
                            (port_lod_draw_end): the limiter measures the demo */
static int s_logic60; /* the last shown draw followed a 60 Hz update (logic60) */
static int s_near; /* this draw's near-list sectors (with the option on) */
/* dd_free (#271, g_lod.grow_free): the last 1x draw's work with a 60 Hz
 * budget (the bytes of primitives it wrote and the vertex-cache records the
 * game thread made in it), valid in s_ref_ok until a new level, gamestate
 * or save state; and this draw's record count at its start (the game's copy
 * only: the presenter's never measures). */
static int s_ref_bytes, s_ref_ok;
static unsigned s_ref_recs, s_rec_mark;

/* tests/lod/test_lod_gpu.c: one deliberate error at a time */
#ifdef LOD_TEST
int g_lod_mutant;
void lod_test_set(int k, int tk);
#define MUTANT(n) (g_lod_mutant == (n))
#else
#define MUTANT(n) 0
#endif

/* The GPU's terrain (terrain_gpu=1, #360, docs/terrain-gpu.md 5f) writes no
 * primitives, so the bytes that hold the mobys back say nothing about it: in
 * a draw whose terrain the GPU has, all of that terrain takes a scale of its
 * own, s_tk (limit_terrain). s_tnow is this draw's; s_mk keeps the mobys'
 * while EnvDraw reads the terrain's from g_lod_k. */
enum { ENV_NONE, ENV_CPU, ENV_GPU };
static int s_tk = LOD_ONE, s_thold, s_tnow = LOD_ONE, s_mk = LOD_ONE;
static int s_env, s_last_gpu; /* who had this draw's terrain (ENV_*); the GPU had the last one's */
static unsigned s_tbytes, s_tverts;
static int s_late; /* frames over their time in a row (lod_set_budget) */

/* The most the limiter's scale may reach (#261): the player's scale where
 * a 60 Hz budget measures the draws (60 Hz logic in play and g_lod.budget
 * on; on the Vita, dd_budget=auto, the time the game thread took), else at
 * most 2x, the most that was ever drawn unmeasured (the title, 30 Hz). The
 * hard bounds hold either way; --lod-guards-only (tests) takes the scale. */
static int scale_top(void) {
  if (g_lod.guards_only || g_lod.scale <= LOD_TWO || (s_logic60 && g_lod.budget > 0))
    return g_lod.scale;
  return LOD_TWO;
}

/* this draw's primitive buffer (draw_begin) */
static u32 s_poly_lo, s_env_limit, s_moby_limit, s_env_last, s_env_end;
static u32 s_rec2 = ~0u; /* the first draw record pass 2 wrote */

static struct {
  unsigned draws, cuts, near_full, near_cuts, env_cuts, moby_cuts, budget_cuts, budget_held;
  unsigned free_ok, free_cuts; /* dd_free (#271): draws over the budget let
                                  through, and back-offs past the 1x draw */
  unsigned loading, loading_far; /* the load rule (D283): draws while a level
                                    loads, and those beyond 1x */
  unsigned fog, fog_far; /* the fog rule (#334): draws in a fog level, and
                            those beyond 1x */
  unsigned gpu, gpu_held, gpu_cuts, gpu_verts, gpu_k_min; /* the GPU's terrain (#360): its draws,
                            those whose vertices kept the distances from growing, its back-offs, the
                            most vertices and the shortest distance */
  unsigned long long gpu_k;
  unsigned long long recs; /* ... and the records of the draws limit() saw */
  unsigned long long used, k, extra;
  unsigned used_max, cap, k_min, near_max, records_max, sector_max, after_env_max;
} s_st;

/* dd_budget=auto (#212): the last shown draw, for the platform
 * (lod_last_draw), and the budgets it set since the last report with the
 * frame times they came from (lod_set_budget): their sums, the frames over
 * the target, and (#224) the lowest and highest budget and the longest frame.
 * Empty on the host. */
static int s_last_bytes, s_last_60;
static struct {
  unsigned n, over, target, lo, hi, worst;
  unsigned long long used, budget;
} s_bt;

/* The game's primitive buffer: 0x1C000 bytes (0x13000 in reduced-space
 * levels), up to where the HUD's mobys start. */
static int buffer_cap(void) {
  int cap = (int)((char *)P32_GET(g_Buffers.m_HigherPolyBuffer) - (char *)P32_GET(g_Buffers.m_LowerPolyBuffer));
  return cap <= 0 || cap > POLY_TOP ? POLY_TOP : cap;
}

/* The room a draw starting at lo has. With the option on, PortPolySpace
 * (D54) starts every draw at the lower buffer and lets it run to 0x600 under
 * the HUD OT: 0x37A00 bytes, 0x25A00 in reduced-space levels, the real
 * buffer (#203). With it off (statistics only) the draw's own buffer, as
 * before. */
static int draw_room(u32 lo) {
  const u32 top = (u32)(uintptr_t)P32_ENC(P32_GET(g_Buffers.m_HudOTStart)) - FAIRY_CARD_BUF;
  const int cap = buffer_cap();
  if (g_lod.scale <= LOD_ONE || top <= lo || top - lo < (u32)cap || top - lo > 2 * 0x1C000)
    return cap;
  return (int)(top - lo);
}

static int cull_distance(void) {
  int c = g_Environment.m_CullingDistance;
  return c > 0 ? c : 0x14000;
}

static int moby_index(u32 moby) {
  u32 base = (u32)(uintptr_t)P32_ENC(P32_GET(g_LevelMobys)), i;
  if (!P32_GET(g_LevelMobys) || moby < base)
    return -1;
  i = (moby - base) / sizeof(Moby);
  return i < MAX_EXT && base + i * sizeof(Moby) == moby ? (int)i : -1;
}

/* ---- called by the renderers (mips2c_rt.h) ---- */

/* r_environment: m_LodDistance as each of its three reads gets it, before
 * the shift. Kept within the far geometry's own cull distance, so the near
 * draw never goes deeper than the game already draws. */
u32 port_lod_env(u32 d) {
  u32 s = (u32)(((uint64_t)d * (u32)g_lod_k) >> 8), c = (u32)cull_distance();
  if (s > c)
    s = c > d ? c : d;
  return s;
}

/* r_moby: (m_Renderer & 0x3F) << 8; the record keeps (that - Z) in 16 bits */
u32 port_lod_moby_detail(u32 d) {
  u32 s = (d * (u32)g_lod_k) >> 8;
  return s > 0x7D00 ? 0x7D00 : s;
}

/* pass 2: a moby the first pass drew (m_WasDrawn 1, as that pass left it:
 * the loop cleared it just now) is put back as it was and skipped */
int port_lod_moby_skip(u32 a0, u32 moby) {
  if (a0 & 0x100) {
    M_U8(moby + 0x51) = 1;
    return 1;
  }
  return 0;
}

/* pass 2: the box half-size, m_RenderRadius << 8 in the renderers' /4
 * units, longer; GRACE for a moby pass 2 drew last frame, as the game gives
 * its own */
u32 port_lod_moby_box(u32 t4, u32 moby) {
  int i = moby_index(moby);
  u32 s = (u32)(((uint64_t)t4 * (u32)g_lod_k) >> 8), c = (u32)cull_distance() >> 2;
  if (s > c)
    s = c > t4 ? c : t4;
  if (i >= 0 && (s_ext[s_ext_cur ^ 1][i >> 5] >> (i & 31) & 1))
    s += GRACE;
  if (s > BOX_MAX)
    s = t4 > BOX_MAX ? t4 : BOX_MAX;
  return s;
}

/* pass 2 drew this moby: what goes into m_WasDrawn (0, as the first pass
 * left it) */
u32 port_lod_moby_drawn(u32 moby) {
  int i = moby_index(moby);
  if (i >= 0)
    s_ext[s_ext_cur][i >> 5] |= 1u << (i & 31);
  s_st.extra++;
  return 0;
}

/* At a culling loop's end: 1 = start pass 2 now (there is room for a
 * record); 0 = return (pass 2 just ended, or none). */
int port_lod_moby_pass2(int room, u32 records_end) {
  u32 used = records_end - ((u32)(uintptr_t)P32_ENC(D_8006FCF4) + 0x1600);
  if (used / 0x38 > s_st.records_max && used < 0x1000)
    s_st.records_max = used / 0x38;
  if (g_lod_pass) {
    g_lod_pass = 0;
    return 0;
  }
  if (records_end) /* the lit loop has no records */
    s_rec2 = g_lod_k > LOD_ONE && room ? records_end : ~0u;
  if (g_lod_k > LOD_ONE && room) {
    g_lod_pass = 1;
    return 1;
  }
  return 0;
}

/* r_moby's two record-draw loops (func_8001F798, func_80020F34), at each
 * record (hi: the primitive pointer): 1 = stop, at a pass-2 record once the
 * buffer is MOBY_SHARE% full. The lit loop draws as it culls: its pass 2
 * stops the same way. */
int port_lod_records_full(u32 record, u32 prim) {
  if (record < s_rec2 || prim <= s_moby_limit)
    return 0;
  s_st.moby_cuts++;
  return 1;
}

int port_lod_lit_full(void) {
  if ((u32)(uintptr_t)P32_ENC(P32_GET(D_800757B0)) <= s_moby_limit)
    return 0;
  s_st.moby_cuts++;
  return 1;
}

/* r_environment's sector-list loops, before each next sector (fp: the
 * primitive pointer; textured: 0 for the far, low-poly loop): 1 = end the
 * list here. */
static void sector_size(u32 fp) {
  if (s_env_last && fp >= s_env_last && fp - s_env_last > s_st.sector_max)
    s_st.sector_max = fp - s_env_last;
  s_env_last = fp;
}

int port_lod_env_full(u32 fp, int textured) {
  if (g_lod_stats) {
    if (!textured)
      s_env_last = 0; /* the far loop isn't measured */
    sector_size(fp);
  }
  if (g_lod_k <= LOD_ONE || fp <= s_env_limit)
    return 0;
  s_st.env_cuts++;
  s_k = s_tk = LOD_ONE; /* and back to the original distances */
  s_hold = s_thold = 300;
  return 1;
}

/* r_environment done: what follows is the HUD */
void port_lod_env_end(u32 fp) {
  sector_size(fp);
  s_env_end = fp;
}

/* func_800258F0, before a sector goes into the near list: 1 = the list is
 * one entry short of the next one, leave it out */
int port_lod_near_full(u32 t7) {
  const int n = (int)((t7 - ((u32)(uintptr_t)P32_ENC(D_8006FCF4) + NEAR_LIST)) / 4) + 1;
  if (n > s_near && n <= 0x80)
    s_near = n;
  if (t7 < (u32)(uintptr_t)P32_ENC(D_8006FCF4) + NEAR_END - 4)
    return 0;
  s_st.near_full++;
  s_k = s_tk = LOD_ONE; /* and back to the original distances at once */
  s_hold = s_thold = 300;
  return 1;
}

/* func_800258F0, sector loop done: t7 is the near list's end */
void port_lod_env_lists(u32 t7) {
  u32 n = (t7 - ((u32)(uintptr_t)P32_ENC(D_8006FCF4) + NEAR_LIST)) / 4;
  if (n > s_st.near_max && n < 0x400)
    s_st.near_max = n;
}

#ifdef LOD_TEST
void lod_test_set(int k, int tk) { s_k = k, s_tk = tk, s_hold = s_thold = 0; }
#endif

/* ---- around the terrain (env_hand.c EnvDraw, #360) ---- */

void port_lod_terrain_begin(int gpu) {
  s_mk = g_lod_k;
  if (gpu || s_env == ENV_NONE)
    s_env = gpu ? ENV_GPU : ENV_CPU;
  if ((gpu && !MUTANT(10)) || MUTANT(1))
    g_lod_k = s_tnow;
}

void port_lod_terrain_end(unsigned bytes, unsigned verts) {
  g_lod_k = s_mk;
  s_tbytes += bytes;
  s_tverts += verts;
}

/* ---- around each draw (present.c) ---- */

#ifndef RENDER_PRES
static void (*s_budget_hook)(void); /* lod_set_budget_hook (#212) */
void lod_set_budget_hook(void (*fn)(void)) { s_budget_hook = fn; }

/* dd_free (#271): the vertex-cache records the game thread has made, a
 * count that only grows: those published at each frame's end
 * (g_vcache_work's projections, never reset) plus the frame's so far
 * (psx_vcache_game_recs' recorded, which a frame's end moves into the
 * other), so a draw's records are the difference across it wherever the
 * frame's end falls. Only the game thread records (the walk works out what
 * it kept; the presenter's records go to its own counters). With no vertex
 * cache both stay 0 and only the bytes compare. */
static unsigned records_now(void) {
  unsigned r[4];
  psx_vcache_game_recs(r);
  return __atomic_load_n(&g_vcache_work[VCW_PROJ], __ATOMIC_RELAXED) + r[0];
}
#endif

/* The load rule (D283): a level is loading in one of the level's own
 * gamestates. The balloonist's ride (GS_Balloonist) draws through
 * LoadLevel's stages 10 to 12 (balloonist.c state 5): the new level's
 * models are in g_Models from stage 10, but g_LevelMobys is still the scene
 * buffer the CD reads the new scene into at stage 11, set up only at stage
 * 13. The original draws none of those mobys from up by the balloon, beyond
 * its distance; pass 2's longer box took the far ones in, their face lists
 * were garbage, and MobyDrawRecord's face loop ran off the end of the heap
 * (the owner's Vita, PAL, Artisans to Peace Keepers at MAX; logs
 * hw-crash-balloon-1032, run5 to run8). The title, the cutscenes and the
 * credits (GS_TitleScreen on) aren't covered: LoadCutscene leaves
 * g_LoadStage at 10 through all of them, and their draws keep the longer
 * distance (D282). The presenter's copy reads its snapshot's g_LoadStage
 * and g_Gamestate (pres_snap_names.h). */
static int level_loading(void) {
  return g_LoadStage >= 0 && g_Gamestate < GS_TitleScreen;
}

/* The fog rule (#334). Where a level's distance is fog, the original's
 * distances are part of its look: the near draw fades the world into its
 * far colours over m_LodDistance (env_hand.c FadeColourN and the texture's
 * CLUT row), the mobys fade into the fog past their detail distance
 * (moby_hand.c PickFaces, with g_SkipLowPolyWorld), and in Beast Makers and
 * Misty Bog nothing is drawn past the near draw at all (loaders.c). A longer
 * distance moves all of that out: the fog thins, the world past the
 * original's distance shows its own colours, and pass 2's mobys, which take
 * no fog, stand out of it. So in a fog level every draw is at 1x; past the
 * original's distance there is only fog to draw.
 *
 * Which levels: the colours themselves, by the method of OpenPete's
 * terrain.c (commit 2de42e8, terrain_heavy_fog_refresh and tn_hf_*; MIT,
 * D306), written again here. Over every sector's high-poly colour pairs
 * (near, far; the sector's counts word at +0x14: vertices, colours, and the
 * low-poly words before them), the far colours' lower median per channel;
 * a pair is pulled when its far colour is within FOG_SPREAD of that median
 * on every channel and its near colour is not: the fade carries the vertex
 * into one colour, not to a darker copy of itself. A fog level has at least
 * FOG_PULLED_PCT% of its pairs pulled (OpenPete's measure over the three
 * games: members from 50.6%, the highest other level 41.7%, Terrace
 * Village). In this game: Beast Makers, Misty Bog and Jacques (40, 42, 54).
 * Scanned once a level (its id, sector table, count and first sector; never
 * while it loads), by the game's copy on the game thread; the presenter's
 * copy takes the verdict with the rest of the state. */
#define FOG_SPREAD 24
#define FOG_PULLED_PCT 45
#define FOG_SECTORS_MAX 4096
static int s_fog;        /* the level is a fog level */
static int s_fog_pct;    /* its pairs pulled, in percent (the lod line) */
static u32 s_fog_sig[4]; /* the level it was found for */

#ifndef RENDER_PRES
/* A word of PS1 memory the level's tables point at, or NULL outside the
 * arena (a table mid-load). */
static const u32 *fog_words(u32 a, u32 n) {
  const uintptr_t p = (uintptr_t)P32_DEC((uintptr_t)MIPS_KUSEG(a));
  if (p < g_psx_arena_base || n > PSX_MEM_SIZE / 4 || p - g_psx_arena_base > PSX_MEM_SIZE - n * 4)
    return NULL;
  return (const u32 *)p;
}

static int fog_near(u32 c, u32 med) {
  int k;
  for (k = 0; k < 24; k += 8) {
    const int d = (int)((c >> k) & 0xFF) - (int)((med >> k) & 0xFF);
    if (d > FOG_SPREAD || d < -FOG_SPREAD)
      return 0;
  }
  return 1;
}

static void fog_scan(void) {
  const u32 table = (u32)(uintptr_t)P32_ENC(P32_GET(g_Environment.m_SectorPointer));
  const u32 n = (u32)g_Environment.m_SectorCount;
  const u32 *sectors = n && n <= FOG_SECTORS_MAX ? fog_words(table, n) : NULL;
  u32 sig[4], hist[3][256], med = 0, pairs = 0, pulled = 0, i;
  int pass, k;
  sig[0] = (u32)g_LevelId, sig[1] = table, sig[2] = n, sig[3] = sectors ? sectors[0] : 0;
  if (!memcmp(sig, s_fog_sig, sizeof sig))
    return;
  memset(hist, 0, sizeof hist);
  for (pass = 0; pass < 2 && sectors; pass++) {
    if (pass) {
      for (k = 0; k < 3; k++) { /* the lower median */
        u32 acc = 0, v = 0;
        while (v < 255 && (acc += hist[k][v]) * 2 < pairs)
          v++;
        med |= v << (k * 8);
      }
    }
    for (i = 0; i < n; i++) {
      const u32 *h = fog_words(sectors[i], 6), *cols;
      u32 nc, c;
      if (!h)
        continue;
      nc = (h[5] >> 8) & 0xFF; /* +0x14: vertices, colours, ..., low-poly words */
      cols = fog_words(sectors[i] + 0x1Cu + ((h[5] >> 24) + (h[5] & 0xFF)) * 4u, nc * 2);
      if (!cols)
        continue;
      for (c = 0; c < nc; c++) {
        const u32 far = cols[nc + c] & 0xFFFFFF;
        if (!pass) {
          for (k = 0; k < 3; k++)
            hist[k][(far >> (k * 8)) & 0xFF]++;
          pairs++;
        } else if (fog_near(far, med) && !fog_near(cols[c] & 0xFFFFFF, med)) {
          pulled++;
        }
      }
    }
  }
  if (!pairs)
    return; /* no colours (a table mid-load): look again next draw */
  memcpy(s_fog_sig, sig, sizeof sig);
  s_fog_pct = (int)((unsigned long long)pulled * 100 / pairs);
  s_fog = pulled * 100 >= pairs * FOG_PULLED_PCT;
}
#endif

/* The fill rule (#354, terrain_fill.h): the low-poly faces no high-poly face
 * stands in for keep the original's distance, or their land vanishes when a
 * longer one drops them. Which faces: worked out from the level's data once a
 * level, by the game's copy on the game thread. That takes a while, so it is
 * spread over FILL_DRAWS draws, which a new level spends at 1x anyway (its
 * hold is 60); a draw that is already past 1x (a save state, a scene change
 * within a gamestate, --lod-guards-only) finishes it first.
 *
 * Two tables in turn, so the presenter can still draw the last level's while
 * the next one's is written. The renderers' hook reads the finished one
 * through s_fill, a handle, which the presenter's copy gets with the rest of
 * the state: the table's distance from the arena, in 64s, with the top four
 * bits set so that pres_draw.c lod_begin never takes it for an address in the
 * primitive buffers and moves it. */
static u32 s_fill; /* this draw's marks, 0 none */

const TerrainFill *port_terrain_fill(void) {
  if ((MUTANT(12) ? s_mk : g_lod_k) <= LOD_ONE || !s_fill)
    return NULL;
  return (const TerrainFill *)(g_psx_arena_base + (uintptr_t)((intptr_t)(s32)(s_fill << 4) >> 4 << 6));
}

#ifndef RENDER_PRES
#define FILL_DRAWS 48
static struct {
  TerrainFill t[2];
  int cur;    /* the one in use, or being made */
  u32 sig[6]; /* the level it is for */
  TfWork work;
} s_mark; /* not in LOD_STATE: whatever a presenter frame's draw_begin makes stays made */

static void fill_build(int now) {
  const u32 at = (u32)(uintptr_t)P32_ENC(P32_GET(g_Environment.m_SectorPointer));
  const u32 n = (u32)g_Environment.m_SectorCount;
  const u32 *const table = n && n <= TF_SECTORS ? fog_words(at, n) : NULL;
  const u32 *const a = table ? fog_words(table[0], 6) : NULL, *const b = table ? fog_words(table[n - 1], 6) : NULL;
  TerrainFill *t;
  u32 sig[6], k;
  if (!a || !b)
    return; /* a table mid-load: look again next draw */
  sig[0] = (u32)g_LevelId, sig[1] = at, sig[2] = n, sig[3] = table[0], sig[4] = a[5], sig[5] = b[5];
  if (memcmp(sig, s_mark.sig, sizeof sig)) {
    memcpy(s_mark.sig, sig, sizeof sig);
    s_mark.cur ^= 1;
    memset(&s_mark.t[s_mark.cur], 0, sizeof s_mark.t[0]);
  }
  t = &s_mark.t[s_mark.cur];
  for (k = now ? n : (n + FILL_DRAWS - 1) / FILL_DRAWS; k && t->n < n; k--)
    tf_step(t, &s_mark.work, fog_words, table, n);
  if (t->n == n)
    s_fill = 0xF0000000u | ((u32)(((uintptr_t)t - g_psx_arena_base) >> 6) & 0x0FFFFFFFu);
}
#endif

void port_lod_draw_begin(int shown) {
  const DB *db = P32_GET(g_CurDB) == &g_DB[0] ? &g_DB[1] : &g_DB[0]; /* GamestateDraw's */
  u32 lo = (u32)(uintptr_t)P32_ENC(port_poly_start(P32_GET(db->m_PolyBuf))); /* D54 */
  int cap = buffer_cap(), room = draw_room(lo);
  g_lod_pass = 0;
  g_lod_k = LOD_ONE;
  g_lod_stats = shown && g_lod.stats;
  s_poly_lo = lo;
  s_env_limit = lo + (u32)room - ENV_MARGIN;
  s_moby_limit = lo + (u32)(cap / 100 * MOBY_SHARE);
  s_env_last = 0; /* the world's first loop head starts the measure */
  s_env_end = 0;
  s_rec2 = ~0u;
  s_near = 0;
  s_tnow = LOD_ONE;
  s_env = ENV_NONE;
  s_tbytes = s_tverts = 0;
#ifndef RENDER_PRES
  if (s_budget_hook && shown && g_lod.scale > LOD_ONE)
    s_budget_hook(); /* the Vita's dd_budget=auto (lod_time.c, #212) */
#endif
  if (g_lod.scale <= LOD_ONE || !shown)
    return;
#ifndef RENDER_PRES
  if (g_lod.grow_free)
    s_rec_mark = records_now(); /* dd_free (#271) */
#endif
  if (g_lod.guards_only || s_loaded) {
    s_k = s_tk = scale_top();
    s_hold = s_thold = 0;
    s_level = g_LevelId;
    s_gamestate = g_Gamestate;
    s_loaded = 0;
    s_ref_ok = 0;
  } else if (g_LevelId != s_level || g_Gamestate != s_gamestate) {
    if (g_LevelId != s_level) { /* in the same level the GPU's terrain stays where it is: a new
                                   gamestate's draw costs it no more (#360) */
      s_tk = LOD_ONE;
      s_thold = 60;
    }
    s_level = g_LevelId;
    s_gamestate = g_Gamestate;
    s_k = LOD_ONE;
    s_hold = 60;
    s_ref_ok = 0;
  }
  /* The load rule (D283): while a level loads in a level's gamestate
   * (level_loading) every draw is at 1x, and the hold starts again each
   * time. */
  if (level_loading() && !g_lod.load_rule_off) {
    s_k = s_tk = LOD_ONE;
    s_hold = s_thold = 60;
  }
#ifndef RENDER_PRES
  if (!level_loading())
    fog_scan();
#endif
  /* The fog rule (#334): a fog level keeps the original's distances. */
  if (s_fog && !g_lod.fog_rule_off) {
    s_k = LOD_ONE;
    if (!MUTANT(2))
      s_tk = LOD_ONE;
  }
  if (s_k > scale_top() || s_k < LOD_ONE)
    s_k = s_k < LOD_ONE ? LOD_ONE : scale_top();
  if (s_tk > (MUTANT(11) ? scale_top() : g_lod.scale)) /* (to scale_top step by step: limit_terrain) */
    s_tk = MUTANT(11) ? scale_top() : g_lod.scale;
#ifndef RENDER_PRES
  /* The demo rule (D224, #236): an attract demo at 16:9 draws its
   * presenter frames at 1x. There the game's own draws are the hidden 4:3
   * logic draws, so the limiter never measures a draw and can't keep these
   * frames within the buffer or the time a tick has; 2x would cost about
   * 18% more a demo frame (D224), on frames already over the tick on the
   * hardware. The presenter takes this state through pres_draw.c lod_begin
   * (port_lod_draw_begin(1), then the game's state put back). Until #236 the
   * 1x came only from the hold the last shown draw left (a new level's 60),
   * which nothing counts down while the draws are hidden. So in a demo every
   * draw is at 1x until the game's last draw is one of the demo's own shown
   * draws: also the demo's first tick, whose 16:9 frame comes before its
   * first (hidden) logic draw. A demo whose logic draw is shown (4:3,
   * ws_logic, no presenter) keeps the limiter after that first draw, which
   * a new gamestate puts at 1x anyway. */
  if (g_DemoMode != DEMO_MODE_NONE && !s_demo_shown)
    s_k = s_tk = LOD_ONE;
#endif
  s_fill = 0;
#ifndef RENDER_PRES
  if (!level_loading() && (!s_fog || g_lod.fog_rule_off))
    fill_build(s_k > LOD_ONE || (s_tk > LOD_ONE && !MUTANT(13))); /* the fill rule (#354) */
#endif
  g_lod_k = s_k;
  s_tnow = s_tk;
  memset(s_ext[s_ext_cur], 0, sizeof s_ext[0]);
}

void port_lod_reset(void) {
  s_loaded = 1;
  memset(s_ext, 0, sizeof s_ext);
}

/* This draw follows a 60 Hz update: tick60.c's wants_60 (play, not an
 * attract demo); elsewhere the logic and its draw keep 30 Hz. The game's
 * copy decides it on the game thread as each shown draw ends, before the
 * limiter (port_lod_draw_end), and keeps it in s_logic60, part of the state.
 * The presenter's copy (lod_pres.c) never reads tick60's state, which is
 * the game thread's (D164, D167; tests/render_ctx link_check.sh, #194): it
 * has only the game's last decision, in the state it is handed. */
#ifndef RENDER_PRES
static int logic60(void) {
  return g_tick60_mode && tick60_built() && g_Gamestate == GS_Playing &&
         g_DemoMode == DEMO_MODE_NONE;
}
#endif

/* The bytes of primitives a draw wrote, against the room it has (the span,
 * draw_room), or the world's against the room its bound leaves it (the
 * span less ENV_MARGIN: what is drawn after the world, one sector and some
 * to spare), whichever is fuller: above 80% the extra distance halves,
 * above 90% it goes; under 65% it grows back by 1/32 of 1x per draw. So the
 * bound stays a backstop. (Until #203 both were one buffer's: Stone Hill's
 * world alone, 52 KB at 1x, was 78% of its bound's 66 KB, and 2x never grew
 * there even with the budget off.)
 *
 * With 60 Hz logic (in play) a tick's draw has half the time, and the
 * cost of a draw follows its primitives (the owner's hardware log, #180:
 * about 0.2 ms of logic draw a KB; every picture shown up to about 47 KB,
 * pictures lost from about 52 KB). So the longer distance also keeps to a
 * budget there (g_lod.budget, `work` the bytes the draw wrote): above it
 * the extra distance halves, above 9/8 of it it goes, and it grows only
 * under 7/8 of it. Where the original's own draw is over the budget, 2x
 * draws as 1x: it spends only the time the scene leaves. The host's budget
 * is fixed (--lod-budget); the Vita's dd_budget=auto (#212) moves it every
 * logic frame from the game thread's measured time (lod_time.c, through
 * lod_set_budget), and the rule here stays the same.
 *
 * dd_free (#271, g_lod.grow_free, on by default; the owner's decision of
 * 2026-11-26: MAX draws at least 1x and farther wherever it can). Where the
 * original's own draw is over the budget, the budget alone holds 1x, even
 * where a longer distance writes no more: in Artisans at 60 Hz the 1x frame
 * is over the Vita's 14.5 ms, and on the host, with the budget off, 2x
 * writes 62-74 KB a draw against 59-77 KB at 1x and records as many
 * projections (D261), the record being what the game thread's time follows
 * (D261: 2.5-2.8 us a projection worked out at once). So a draw over the
 * budget is compared with the last 1x draw instead (k the drawn scale,
 * `recs` the vertex-cache records the game thread made in it): a 1x draw
 * becomes the reference and is let through; a longer one writing no more
 * bytes and no more records than the reference is let through too, so the
 * scale grows (by the rules above: the buffer's, the near list's, the hold,
 * 1/32 a draw); one writing more of either backs off at once as if over the
 * budget, with the reference as the budget (over it the extra halves, over
 * 9/8 of it, in bytes or records, it goes and the next 1x draw is the new
 * reference). A draw under the budget takes the budget's rules alone. With
 * no reference yet (a save state loaded at full scale) the budget's rules
 * hold. 0 is the rule before #271. */
/* The GPU's terrain in this draw is within 1/8 of the vertices it may have,
 * or past them: no distance grows, the mobys' neither, whatever bytes and
 * time that terrain saves the CPU (#360) */
static int gpu_full(void) { return s_env == ENV_GPU && s_tverts > g_lod.gpu_verts / 8 * 7; }

static void limit(int used, int cap, int work, int budget, int near, int k, unsigned recs) {
  int over = budget > 0 && work > budget, far_over = over && work > budget + budget / 8;
  int room = (budget <= 0 || work < budget - budget / 8) &&
             (s_k < LOD_TWO || near < NEAR_GROW) && !(gpu_full() && !MUTANT(3)); /* past 2x: the near list too */
  if (g_lod.grow_free && budget > 0) {
    s_st.recs += recs;
    if (k <= LOD_ONE) { /* the reference: the last 1x draw */
      s_ref_bytes = work;
      s_ref_recs = recs;
      s_ref_ok = 1;
    }
    if (over && s_ref_ok) {
      if (k <= LOD_ONE || (work <= s_ref_bytes && recs <= s_ref_recs)) {
        over = far_over = 0; /* let through: no more than 1x writes */
        room = (s_k < LOD_TWO || near < NEAR_GROW) && !(gpu_full() && !MUTANT(3));
        s_st.free_ok++;
      } else { /* past the 1x draw: back off, the reference as the budget */
        far_over = work > s_ref_bytes + s_ref_bytes / 8 || recs > s_ref_recs + s_ref_recs / 8;
        s_st.free_cuts++;
      }
    }
  }
  /* The budget's back-offs: over it while the buffer (or the world's bound)
   * is at most 80% full, so only the budget backs off. At 1x already (#200)
   * there is nothing left to take: the budget holds the longer distance at
   * 1x there, and that draw is counted in budget_held as well. */
  if (over && used <= cap / 10 * 8) {
    s_st.budget_cuts++;
    if (s_k <= LOD_ONE)
      s_st.budget_held++;
  }
  if (used > cap / 10 * 9 || far_over) {
    s_k = LOD_ONE;
    s_hold = 60;
    s_st.cuts++;
  } else if (used > cap / 10 * 8 || over) {
    s_k = LOD_ONE + (s_k - LOD_ONE) / 2;
    s_hold = 30;
    s_st.cuts++;
  } else if (s_k > LOD_TWO && near > NEAR_HIGH) {
    s_k = LOD_TWO + (s_k - LOD_TWO) / 2; /* the near list (#261) */
    s_hold = 30;
    s_st.cuts++;
    s_st.near_cuts++;
  } else if (s_hold > 0) {
    s_hold--;
  } else if (used < cap / 100 * 65 && room && s_k < scale_top()) {
    s_k += LOD_ONE / 32;
  }
}

/* The GPU's terrain (#360), after limit() has settled the mobys' scale (it
 * was `was` in this draw). It grows as that one does, 1/32 a draw up to
 * scale_top (2x where nothing measures the time a draw takes: its sectors
 * are still visited, claimed and compared on the game thread). What holds it:
 *  - the budget, which stands for the game thread's time, and the buffer. The
 *    mobys give way first: only in a draw over either that didn't bring them
 *    nearer (they are at 1x, or dd_free let them through as no dearer than
 *    that) does the terrain come back, under the mobys' distance if need be. While they are past 1x it may grow in any draw within
 *    the budget, after that only in one under 7/8 of it;
 *  - the GPU: over g_lod.gpu_verts vertices the mobys come back with it, and
 *    near them nothing grows (gpu_full);
 *  - the near list, which the GPU's sectors pass through as well: limit()'s
 *    own rule.
 * It comes back 1/16 a draw, not by halves, so the land doesn't jump; so too
 * to scale_top, when 30 Hz logic starts in the same level (a dialogue). What
 * the CPU still draws of it (semi-transparent faces, a sector the packet had
 * no room for) is at the same scale, or water and glass would end before the
 * land around them; if that alone fills the buffer the terrain is at 1x at
 * once, as limit() does. Terrain that is all the CPU's is at the mobys' scale,
 * and the GPU's starts from there after it. */
static void limit_terrain(int used, int cap, int work, int budget, int near, int was) {
  const int over = ((budget > 0 && work > budget) || used > cap / 10 * 8) && (s_k >= was || MUTANT(4)) && !MUTANT(5);
  const int least = s_k > LOD_ONE ? budget : budget - budget / 8;
  const int room = (budget <= 0 || work <= least) && (!s_tbytes || used < cap / 100 * 65) && !gpu_full();
  const int top_over = s_tk > scale_top();
  const int verts_over = s_env == ENV_GPU && s_tverts > g_lod.gpu_verts && !MUTANT(6);
  if (s_env == ENV_NONE)
    return; /* no world in this draw (the pause screen) */
  if (s_env == ENV_CPU) {
    s_tk = s_k;
    s_thold = s_hold;
    return;
  }
  s_st.gpu_held += gpu_full();
  if (s_tbytes && used > cap / 10 * 9 && !MUTANT(7)) {
    s_tk = LOD_ONE;
    s_thold = 60;
    s_st.gpu_cuts++;
  } else if (over || verts_over || top_over) {
    s_tk = MUTANT(8) ? LOD_ONE + (s_tk - LOD_ONE) / 2 : s_tk - LOD_ONE / 16;
    s_thold = 30;
    s_st.gpu_cuts++;
    if (verts_over && s_k > s_tk)
      s_k = s_tk > LOD_ONE ? s_tk : LOD_ONE;
  } else if (s_tk > LOD_TWO && near > NEAR_HIGH) {
    s_tk = LOD_TWO + (s_tk - LOD_TWO) / 2;
    s_thold = 30;
    s_st.gpu_cuts++;
    s_st.near_cuts++;
  } else if (s_thold > 0) {
    s_thold--;
  } else if (room && s_tk < scale_top() && (s_tk < LOD_TWO || near < NEAR_GROW)) {
    s_tk += LOD_ONE / 32;
  }
  if (s_tk < LOD_ONE)
    s_tk = LOD_ONE;
  if (!g_lod.gpu_own)
    s_tk = s_k; /* tied to the mobys' */
}

/* With stats and the option off, only measured. */
void port_lod_draw_end(int shown) {
  int used, cap, k = g_lod_k, on = g_lod.scale > LOD_ONE;
  const int gpu = s_env == ENV_GPU, tk = gpu ? s_tnow : k;
  g_lod_pass = 0;
  g_lod_k = LOD_ONE;
  g_lod_stats = 0;
  s_last_60 = 0;
  s_last_gpu = gpu;
  s_demo_shown = shown && g_DemoMode != DEMO_MODE_NONE; /* the game's draws only:
                                     the presenter's never end here */
  if (!shown || !P32_GET(g_CurDB) || !(on || g_lod.stats))
    return;
  s_ext_cur ^= 1;
  used = (int)((u32)(uintptr_t)P32_ENC(P32_GET(D_800757B0)) - s_poly_lo);
  cap = draw_room(s_poly_lo); /* the span with the option on (#203) */
  if (used < 0 || used > 0x100000)
    return;
  if (on) {
    /* the world's share of the room its bound leaves, as a share of the span */
    int world = s_env_end > s_poly_lo ? (int)(s_env_end - s_poly_lo) : 0, room = cap - ENV_MARGIN;
    int world_eff = room > 0 ? (int)((long long)world * cap / room) : cap;
#ifndef RENDER_PRES
    s_logic60 = logic60();
#endif
    unsigned recs = 0; /* the vertex cache's records in this draw (dd_free, #271) */
#ifndef RENDER_PRES
    if (g_lod.grow_free)
      recs = records_now() - s_rec_mark;
#endif
    const int full = world_eff > used ? world_eff : used, budget = s_logic60 ? g_lod.budget : 0, was = s_k;
    limit(full, cap, used, budget, gpu && g_lod.gpu_own ? 0 : s_near /* (the terrain's) */, k, recs);
    limit_terrain(full, cap, used, budget, s_near, was);
    s_last_bytes = used;
    s_last_60 = s_logic60 && g_lod.budget > 0;
  }
  if (s_env_end && (u32)(uintptr_t)P32_ENC(P32_GET(D_800757B0)) >= s_env_end &&
      (u32)(uintptr_t)P32_ENC(P32_GET(D_800757B0)) - s_env_end > s_st.after_env_max)
    s_st.after_env_max = (u32)(uintptr_t)P32_ENC(P32_GET(D_800757B0)) - s_env_end;
  s_st.draws++;
  if (level_loading()) {
    s_st.loading++;
    s_st.loading_far += tk > LOD_ONE;
  }
  if (s_fog) {
    s_st.fog++;
    s_st.fog_far += tk > LOD_ONE;
  }
  if (on && gpu) {
    s_st.gpu++;
    s_st.gpu_k += (unsigned)tk;
    if (!s_st.gpu_k_min || (unsigned)tk < s_st.gpu_k_min)
      s_st.gpu_k_min = (unsigned)tk;
    if (s_tverts > s_st.gpu_verts)
      s_st.gpu_verts = s_tverts;
  }
  s_st.used += (unsigned)used;
  s_st.k += (unsigned)k;
  if ((unsigned)used > s_st.used_max)
    s_st.used_max = (unsigned)used;
  s_st.cap = (unsigned)cap;
  if (!s_st.k_min || (unsigned)k < s_st.k_min)
    s_st.k_min = (unsigned)k;
}

#ifndef RENDER_PRES
int lod_last_draw(int *bytes, int *budget) {
  *bytes = s_last_bytes;
  *budget = g_lod.budget;
  return s_last_60;
}

/* The platform's budget (dd_budget=auto, #212): never under the fixed
 * default, never over the room the draw has (the limiter backs off at 80%
 * of it anyway). */
int lod_set_budget(int bytes, int used_us, int target_us) {
  const int top = draw_room(s_poly_lo);
  if (bytes > top)
    bytes = top;
  /* the least: 48 KB, or with the GPU's terrain LOD_BUDGET_GPU after
   * LOD_LATE_FRAMES, until it has grown past 48 KB again (#360) */
  s_late = used_us > target_us ? s_late + 1 : 0;
  if (bytes < LOD_BUDGET_60) {
    const int low = s_last_gpu && !MUTANT(9) &&
                    (s_late >= LOD_LATE_FRAMES || g_lod.budget < LOD_BUDGET_60 || MUTANT(14));
    bytes = !low ? LOD_BUDGET_60 : bytes < LOD_BUDGET_GPU ? LOD_BUDGET_GPU : bytes;
  }
  g_lod.budget = bytes;
  if (used_us < 0)
    used_us = 0;
  s_bt.n++;
  s_bt.over += used_us > target_us;
  s_bt.used += (unsigned)used_us;
  s_bt.target = (unsigned)target_us;
  s_bt.budget += (unsigned)bytes;
  if (s_bt.n == 1 || (unsigned)bytes < s_bt.lo)
    s_bt.lo = (unsigned)bytes;
  if ((unsigned)bytes > s_bt.hi)
    s_bt.hi = (unsigned)bytes;
  if ((unsigned)used_us > s_bt.worst)
    s_bt.worst = (unsigned)used_us;
  return bytes;
}
#endif

/* tenths of a millisecond, as "12.4" */
#define MS10(us) (unsigned)((us) / 1000), (unsigned)((us) % 1000 / 100)

/* The auto budget's part of the lod line (#212): why it backed off and what
 * the budget was. The Vita's line buffer (picture.c) is 640 bytes since #223
 * (D214); the rest of the line takes up to about 350 and this part up to
 * about 110, so the line stays under 600 (#224). Held at 1x for most draws:
 * the window's average frame time against the target, its longest frame, and
 * the budget's range; otherwise the average budget, its range (lowest to
 * highest, #224), the longest frame, the time the average frame left under
 * the target (or over it), and the frames over it, each of which cut the
 * budget at once. */
static int budget_report(char *out, unsigned len) {
  const unsigned n = s_bt.n, avg = (unsigned)(s_bt.used / n), t = s_bt.target;
  if (s_st.budget_held * 2 > s_st.draws)
    return snprintf(out, len, "; budget held at 1x: %u.%u ms used of %u.%u, worst %u.%u ms (%u-%u KB)",
             MS10(avg), MS10(t), MS10(s_bt.worst), s_bt.lo / 1024, s_bt.hi / 1024);
  return snprintf(out, len, "; budget %u KB (auto, %u-%u KB, worst %u.%u ms, %u.%u ms %s; %u over)",
             (unsigned)(s_bt.budget / n / 1024), s_bt.lo / 1024, s_bt.hi / 1024,
             MS10(s_bt.worst), MS10(avg > t ? avg - t : t - avg), avg > t ? "over" : "left",
             s_bt.over);
}

void port_lod_report(char *out, unsigned len) {
  unsigned d = s_st.draws ? s_st.draws : 1, cap = s_st.cap ? s_st.cap : 1;
  int n = 0;
  if (!len)
    return;
  out[0] = 0;
  if (s_st.draws)
    n = snprintf(out, len,
             "%u draws at x%u.%02u average (lowest x%u.%02u); primitives %u KB average, "
             "%u KB peak of %u KB (%u%%); %u back-offs (%u for the budget, of them %u held at 1x); "
             "%u.%u extra mobys per draw; "
             "near sectors peak %u of 127 (%u times full, %u back-offs); moby records peak %u of 53; "
             "largest sector %u bytes, after the world %u bytes; stopped early: world %u, "
             "mobys %u",
             s_st.draws, (unsigned)(s_st.k / d / 256),
             (unsigned)(s_st.k / d % 256 * 100 / 256), s_st.k_min / 256,
             s_st.k_min % 256 * 100 / 256, (unsigned)(s_st.used / d / 1024),
             s_st.used_max / 1024, cap / 1024, s_st.used_max * 100 / cap, s_st.cuts, s_st.budget_cuts, s_st.budget_held,
             (unsigned)(s_st.extra / d), (unsigned)(s_st.extra * 10 / d % 10), s_st.near_max,
             s_st.near_full, s_st.near_cuts, s_st.records_max, s_st.sector_max, s_st.after_env_max,
             s_st.env_cuts, s_st.moby_cuts);
  if (s_bt.n && n > 0 && (unsigned)n + 1 < len) { /* (no strlen: render_ctx_link) */
    const int b = budget_report(out + n, len - (unsigned)n);
    n = b > 0 ? n + b : n;
  }
  /* dd_free (#271): only in a window where it let a draw over the budget
   * through or backed off past the 1x draw, so dd_free=0's lines (and a
   * window with no draw over the budget) are as before. F of the draws were
   * over the budget and let through (no more than the last 1x draw wrote),
   * P backed off past it; then that reference's bytes and records, and the
   * window's records a draw. About 70 bytes: the line stays under 600
   * (budget_report). */
  if ((s_st.free_ok || s_st.free_cuts) && n > 0 && (unsigned)n + 1 < len) {
    const int f = snprintf(out + n, len - (unsigned)n, "; free %u, past 1x %u (1x %u KB %u rec; %u rec/draw)",
             s_st.free_ok, s_st.free_cuts, (unsigned)s_ref_bytes / 1024, s_ref_recs,
             (unsigned)(s_st.recs / d));
    n = f > 0 ? n + f : n;
  }
  /* the GPU's terrain (#360): only in a window with draws whose terrain the
   * GPU had (about 90 bytes) */
  if (s_st.gpu && n > 0 && (unsigned)n + 1 < len) {
    const unsigned g = (unsigned)(s_st.gpu_k / s_st.gpu);
    const int t = snprintf(out + n, len - (unsigned)n,
             "; GPU terrain x%u.%02u (lowest x%u.%02u), %u of %u vertices, held %u, back-offs %u",
             g / 256, g % 256 * 100 / 256, s_st.gpu_k_min / 256, s_st.gpu_k_min % 256 * 100 / 256,
             s_st.gpu_verts, g_lod.gpu_verts, s_st.gpu_held, s_st.gpu_cuts);
    n = t > 0 ? n + t : n;
  }
  /* the load rule (D283): only in a window with draws while a level loads
   * (level_loading),
   * so other lines are as before; L of them, F beyond 1x (0 with the rule;
   * about 40 bytes, the line stays under 600) */
  if (s_st.loading && n > 0 && (unsigned)n + 1 < len) {
    const int l = snprintf(out + n, len - (unsigned)n, "; loading %u draws, %u beyond 1x",
             s_st.loading, s_st.loading_far);
    n = l > 0 ? n + l : n;
  }
  /* the fog rule (#334): only in a window with draws in a fog level, so
   * other lines are as before; F of them, B beyond 1x (0 with the rule),
   * and the level's pulled pairs (about 50 bytes) */
  if (s_st.fog && n > 0 && (unsigned)n + 1 < len)
    snprintf(out + n, len - (unsigned)n, "; fog level (%d%% pulled) %u draws, %u beyond 1x",
             s_fog_pct, s_st.fog, s_st.fog_far);
  memset(&s_st, 0, sizeof s_st);
  memset(&s_bt, 0, sizeof s_bt);
}

/* ---- the presenter's copy (lod_pres.c, stage 7d, D123) ----
 * The same file compiled again on the presenter's names: its own state,
 * which --render-ctx-check sets to the game's before each renderer call and
 * compares after. All of this file's state, in one block. */
#define LOD_STATE(X)                                                           \
  X(g_lod) X(g_lod_k) X(g_lod_pass) X(g_lod_stats) X(s_k) X(s_hold) X(s_ext)   \
  X(s_ext_cur) X(s_level) X(s_gamestate) X(s_loaded) X(s_demo_shown)        \
  X(s_poly_lo) X(s_env_limit) X(s_moby_limit) X(s_env_last) X(s_env_end)      \
  X(s_rec2) X(s_st) X(s_logic60) X(s_near) X(s_last_bytes) X(s_last_60) X(s_bt)  \
  X(s_ref_bytes) X(s_ref_ok) X(s_ref_recs) X(s_rec_mark) X(s_fog) X(s_fog_pct)  \
  X(s_fog_sig) X(s_fill) X(s_tk) X(s_thold) X(s_tnow) X(s_mk) X(s_env) X(s_last_gpu)          \
  X(s_tbytes) X(s_tverts) X(s_late)
#define LOD_SIZE(v) + sizeof v
/* D282: the presenter's copies (pres_draw.c lod_begin) hold LOD_STATE_MAX */
static_assert(0 LOD_STATE(LOD_SIZE) <= LOD_STATE_MAX, "lod.c's state outgrew LOD_STATE_MAX (lod.h)");
#define LOD_GET(v) memcpy(p, &v, sizeof v), p += sizeof v;
#define LOD_SET(v) memcpy(&v, p, sizeof v), p += sizeof v;
unsigned port_lod_state_size(void) { return 0 LOD_STATE(LOD_SIZE); }
void port_lod_state_get(unsigned char *p) { LOD_STATE(LOD_GET) }
void port_lod_state_set(const unsigned char *p) { LOD_STATE(LOD_SET) }
