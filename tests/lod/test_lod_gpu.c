/* The distance of the GPU's terrain (terrain_gpu=1, #360): src/game/lod.c,
 * with its mutants.
 *
 *   test_lod_gpu limits [-m MUTANT]
 *     the limiter alone, given what each draw cost: what the terrain's scale
 *     and the mobys' do, a draw at a time.
 *   test_lod_gpu levels WAD.WAD [-m MUTANT]
 *     func_800258F0 (src/game/env_hand.c) for real over every level of the
 *     user's disc, from cameras put at random, with the GPU's side played by
 *     the test: it claims every sector, or takes the packet and claims none.
 *     Exit 77 without the file.
 *
 * lod.c and env_hand.c are compiled here again (CMakeLists.txt): the first
 * with LOD_TEST, the second with the GPU's calls renamed to the ones below. */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "mips2c_rt.h"
#include "buffers.h"
#include "gamepad.h"
#include "graphics.h"
#include "lod.h"
#include "native_draw.h"
#include "psx_arena.h"
#include "psx_mem.h"
#include "psx_terrain.h"
#include "terrain_fill.h"
#include "tick60.h"
#include "../terrain/wad.h"

extern int g_lod_mutant;
void lod_test_set(int k, int tk);

/* the presenter's copy of lod.c (lod_pres.c) */
extern int g_pres_lod_k;
void pres_lod_state_set(const unsigned char *p);
#undef port_lod_terrain_begin
void pres_lod_terrain_begin(int gpu);
const TerrainFill *pres_terrain_fill(void);

extern char g_Camera[], g_Environment[], D_8006FCF4[];
extern int g_terrain_gpu, g_native_draw, g_fast_render, g_LevelId, g_LoadStage, g_Gamestate, g_DemoMode;
extern P32F(uint32_t *) s1_scratch_relocs[];
void CameraUpdateMatrices(void);
void SetGeomOffset(int ofx, int ofy);
void SetGeomScreen(int h);
u32 func_800258F0(u32, u32, u32, u32, u32, u32, u32, u32);

#define W(p, off) (*(u32 *)((char *)(p) + (off)))
#define ADDR(p) ((u32)(uintptr_t)P32_ENC(p))
#define AT(a) ((void *)P32_DEC(a))

/* overlay space, all of it free here */
enum { AT_LEVEL = 0x80090000u, AT_PRIMS = 0x80180000u, AT_OT = 0x801F0000u, SLOTS = 2048,
       ROOM = 0x38000 - 0x600 /* a draw's primitives, up to the HUD's (lod.c draw_room) */,
       AFTER = 0x7B74 /* the most a draw writes after the world: lod.c ENV_MARGIN */ };
#define KB 1024
#define X(k) ((k) / 256.0)

static int s_bad, s_checks;
#define CHECK(ok, ...)                                                         \
  do {                                                                         \
    s_checks++;                                                                \
    if (!(ok) && s_bad++ < 20)                                                 \
      printf("lod gpu FAIL: "), printf(__VA_ARGS__), printf("\n");             \
  } while (0)

/* as tests/terrain/test_terrain_env.c */
#if SPYRO_PSX_LAYOUT
typedef struct {
  uint32_t psx_addr;
  const void *image;
  uint32_t image_size, psx_span;
} PsxImage;
extern const PsxImage s1_psx_image[];
#endif
static void start(void) {
  P32F(uint32_t *) *r;
  psx_arena_init();
#if SPYRO_PSX_LAYOUT
  for (const PsxImage *p = s1_psx_image; p->psx_addr; p++)
    memcpy(PSX_ARENA(p->psx_addr), p->image, p->image_size < p->psx_span ? p->image_size : p->psx_span);
#endif
  for (r = s1_scratch_relocs; P32_GET(*r); r++)
#if SPYRO_NATIVE_MEM
    *P32_GET(*r) = ADDR(g_psx_scratch + (*P32_GET(*r) & 0x3FFu));
#else
    **r = ADDR((char *)PSX_ARENA(0x80000000u) + (**r & 0x3FFu));
  g_mips_sp = ADDR(PSX_ARENA(0x80020000u));
#endif
  g_native_draw = 0;
  g_fast_render = 3;
  g_terrain_gpu = 1;
  SetGeomOffset(256, 120);
  SetGeomScreen(341);
  P32_SET(g_Buffers.m_LowerPolyBuffer, PSX_ARENA(AT_PRIMS));
  P32_SET(g_Buffers.m_HigherPolyBuffer, (char *)PSX_ARENA(AT_PRIMS) + 0x1C000);
  P32_SET(g_Buffers.m_HudOTStart, (char *)PSX_ARENA(AT_PRIMS) + 0x38000);
  P32_SET(g_DB[0].m_PolyBuf, PSX_ARENA(AT_PRIMS));
  P32_SET(g_DB[1].m_PolyBuf, PSX_ARENA(AT_PRIMS));
  P32_SET(g_CurDB, &g_DB[0]);
  W(g_Environment, 0x24) = 0x8000; /* initialization.c */
  W(g_Environment, 0x28) = 0x28000;
}

/* ---- the limiter ---- */

static int s_k, s_tk; /* what the last draw had: the mobys', the terrain's */

/* A shown draw: the terrain's of the GPU, the CPU's (0) or none (-1); the
 * bytes all of it wrote (`more` more a 1x past 1x, by the mobys' scale), the terrain's among them,
 * the GPU's vertices, the near list's sectors */
static void one(int gpu, int used, int more, int tbytes, int verts, int near) {
  const u32 base = ADDR(PSX_ARENA(AT_PRIMS));
  port_lod_draw_begin(1);
  s_k = s_tk = g_lod_k;
  used += (s_k - LOD_ONE) * more / LOD_ONE;
  if (gpu >= 0) {
    port_lod_terrain_begin(gpu);
    s_tk = g_lod_k;
    if (near)
      port_lod_near_full(ADDR(D_8006FCF4) + 0x1C00 + (u32)(near - 1) * 4);
    port_lod_env_end(base + (u32)used);
    port_lod_terrain_end((unsigned)tbytes, (unsigned)verts);
    CHECK(g_lod_k == s_k, "the terrain's scale x%.2f left behind for the mobys (x%.2f)", X(g_lod_k), X(s_k));
  }
  W(&D_800757B0, 0) = base + (u32)used;
  port_lod_draw_end(1);
}

static void fresh(int scale, int budget_kb, int logic60) {
  static int level = 100;
  g_lod.scale = scale;
  g_lod.budget = budget_kb * KB;
  g_lod.guards_only = 0;
  g_lod.gpu_own = 1;
  g_lod.gpu_verts = LOD_GPU_VERTS;
  g_tick60_mode = logic60;
  g_LevelId = ++level; /* a new level: 1x, and 60 draws there */
  g_Gamestate = 0;     /* GS_Playing */
  g_LoadStage = -1;
  g_DemoMode = 0;
  W(g_Environment, 0x4) = 0;
}

static void limits(void) {
  enum { X1 = LOD_ONE, X2 = LOD_TWO, X4 = 4 * LOD_ONE };
  static unsigned char state[LOD_STATE_MAX];
  int i, was, k, most = 0, least = 0, first = -1;

  /* the mobys' bytes hold the mobys, and the terrain goes on to 4x */
  fresh(X4, 48, 1);
  for (i = 0; i < 400; i++) {
    was = s_tk;
    one(1, 30 * KB, 10 * KB, 0, 5000, 20);
    CHECK(i >= 60 || s_tk == X1, "own: x%.2f in the level's draw %d", X(s_tk), i);
    if (i && s_tk - was > most)
      most = s_tk - was;
  }
  CHECK(s_tk == X4, "own: the terrain stops at x%.2f", X(s_tk));
  CHECK(s_k > X1 && s_k < 3 * X1, "own: the mobys are at x%.2f", X(s_k));
  CHECK(most <= X1 / 32, "steps: up by x%.2f in a draw", X(most));

  /* the presenter's frame takes both from the state it is handed */
  port_lod_draw_begin(1);
  assert(port_lod_state_size() <= sizeof state);
  port_lod_state_get(state);
  pres_lod_state_set(state);
  CHECK(g_pres_lod_k == g_lod_k, "presenter: the mobys' x%.2f, not x%.2f", X(g_pres_lod_k), X(g_lod_k));
  pres_lod_terrain_begin(1);
  CHECK(g_pres_lod_k == X4, "presenter: the terrain's x%.2f, not x4", X(g_pres_lod_k));

  /* the GPU has stopped: the CPU's terrain is at the mobys' distance in the
   * same draw, and the GPU's starts from there */
  k = s_k;
  one(0, 30 * KB, 10 * KB, 20 * KB, 0, 20);
  CHECK(s_tk <= k + X1 / 32, "stopped: the CPU's terrain at x%.2f, the mobys at x%.2f", X(s_tk), X(k));
  k = s_k;
  one(1, 30 * KB, 10 * KB, 0, 5000, 20);
  CHECK(s_tk <= k + X1 / 32, "stopped: the GPU's terrain back at x%.2f", X(s_tk));

  /* a pause has no world and changes nothing; a new gamestate of the level
   * doesn't either, for the terrain; a new level is at 1x */
  lod_test_set(X2, X4);
  one(1, 30 * KB, 0, 0, 5000, 20);
  g_Gamestate = 2;
  one(-1, 10 * KB, 0, 0, 0, 0);
  one(-1, 10 * KB, 0, 0, 0, 0);
  g_Gamestate = 0;
  one(1, 30 * KB, 0, 0, 5000, 20);
  CHECK(s_tk == X4 && s_k == X1, "pause: the terrain at x%.2f, the mobys at x%.2f", X(s_tk), X(s_k));
  g_LevelId++;
  one(1, 30 * KB, 0, 0, 5000, 20);
  CHECK(s_tk == X1, "level: x%.2f in a new one", X(s_tk));

  /* a budget no draw can meet: the mobys give way first, then the terrain,
   * step by step, to 1x */
  fresh(X4, 48, 1);
  one(1, 30 * KB, 0, 0, 5000, 20);
  lod_test_set(X4, X4);
  for (i = least = 0; i < 200; i++) {
    was = s_tk;
    one(1, 60 * KB, 10 * KB, 0, 5000, 20);
    if (i && s_tk < was) {
      if (first < 0)
        first = s_k;
      if (s_tk - was < least)
        least = s_tk - was;
    }
  }
  CHECK(first == X1, "time: the terrain came back first, with the mobys at x%.2f", X(first));
  CHECK(s_tk == X1, "time: the terrain is still at x%.2f", X(s_tk));
  CHECK(s_k <= X1 + X1 / 32, "time: the mobys are at x%.2f", X(s_k));
  CHECK(least >= -X1 / 16, "steps: down by x%.2f in a draw", X(-least));
  /* a little over: the mobys alone come back while they have distance to give */
  lod_test_set(X1, X4);
  one(1, 30 * KB, 0, 0, 5000, 20); /* (dd_free's reference) */
  lod_test_set(X4, X4);
  one(1, 44 * KB, 2 * KB, 0, 5000, 20);
  one(1, 44 * KB, 0, 0, 5000, 20);
  CHECK(s_k < X4 && s_tk == X4, "time: a draw 2 KB over left the mobys at x%.2f, the terrain at x%.2f", X(s_k), X(s_tk));
  /* also where dd_free lets the mobys through, longer ones being no dearer */
  lod_test_set(X1, X4);
  for (i = 0; i < 200; i++)
    one(1, 60 * KB, 0, 0, 5000, 20);
  CHECK(s_tk == X1, "time: dd_free kept the terrain at x%.2f", X(s_tk));

  /* the Vita's budget comes from the frame's time (lod_time.c). A draw whose
   * terrain is the GPU's may write little and be late all the same */
  fresh(X4, 48, 1);
  one(1, 25 * KB, 0, 0, 5000, 20);
  lod_test_set(X4, X4);
  for (i = 0; i < 200; i++) {
    one(1, 25 * KB, 2 * KB, 0, 5000, 20);
    lod_set_budget((int)(25LL * KB * 14500 / 20000), 20000, 14500);
  }
  CHECK(s_tk == X1, "late: x%.2f with every frame 5 ms over", X(s_tk));
  /* (on time again, the budget grows from where it is: no jump to 48 KB) */
  CHECK(lod_set_budget(10 * KB, 10000, 14500) == 10 * KB, "late: the budget jumped");
  /* one hitch changes nothing */
  fresh(X4, 48, 1);
  one(1, 25 * KB, 0, 0, 5000, 20);
  lod_test_set(X4, X4);
  for (i = 0; i < 60; i++) {
    one(1, 25 * KB, 2 * KB, 0, 5000, 20);
    CHECK(s_tk == X4 && s_k == X4, "hitch: the terrain at x%.2f, the mobys at x%.2f", X(s_tk), X(s_k));
    if (i % 20 == 5)
      lod_set_budget(25 * KB * 14 / 100, 100000, 14500);
    else
      lod_set_budget(g_lod.budget, 10000, 14500);
  }
  one(0, 60 * KB, 0, 40 * KB, 0, 20);
  for (i = 0; i < 9; i++)
    lod_set_budget(1, 20000, 14500);
  CHECK(lod_set_budget(1, 20000, 14500) == LOD_BUDGET_60, "late: under 48 KB for terrain the CPU draws");

  /* the vertices: from 7/8 of the number on nothing grows, over it all comes
   * back; at 1x there is nothing left to take */
  fresh(X4, 1024, 1);
  for (i = 0; i < 400; i++)
    one(1, 30 * KB, 0, 0, 7000 * s_tk / X1, 20);
  CHECK(s_tk > X2 && 7000 * s_tk / X1 <= LOD_GPU_VERTS, "vertices: grown to x%.2f, %d of them", X(s_tk), 7000 * s_tk / X1);
  fresh(X4, 1024, 1);
  for (i = 0; i < 400; i++)
    one(1, 30 * KB, 0, 0, LOD_GPU_VERTS - 100, 20);
  CHECK(s_tk == X1, "vertices: the terrain grew to x%.2f", X(s_tk));
  CHECK(s_k == X1, "vertices: the mobys grew to x%.2f on the bytes the GPU saves", X(s_k));
  lod_test_set(X4, X4);
  for (i = 0; i < 100; i++)
    one(1, 30 * KB, 0, 0, 9000 * s_tk / X1, 20);
  CHECK(9000 * s_tk / X1 <= LOD_GPU_VERTS && s_tk > X2, "vertices: x%.2f, %d of them", X(s_tk), 9000 * s_tk / X1);
  CHECK(s_k <= s_tk, "vertices: the mobys stayed at x%.2f", X(s_k));

  /* terrain the CPU has to draw after all fills the buffer: 1x at once; the
   * same bytes with none of the terrain's: step by step */
  fresh(X4, 0, 1);
  g_lod.budget = 1024 * KB;
  one(1, 30 * KB, 0, 0, 5000, 20);
  lod_test_set(X1, X4);
  one(1, 215 * KB, 0, 150 * KB, 5000, 20);
  one(1, 30 * KB, 0, 0, 5000, 20);
  CHECK(s_tk == X1, "buffer: x%.2f after a draw that filled it", X(s_tk));
  lod_test_set(X1, X4);
  one(1, 215 * KB, 0, 0, 5000, 20);
  one(1, 30 * KB, 0, 0, 5000, 20);
  CHECK(s_tk < X4 && s_tk > X2, "buffer: x%.2f after a draw the mobys filled it with", X(s_tk));

  /* the near list: no growth past 2x from 104 sectors on, back from 117 */
  fresh(X4, 1024, 1);
  for (i = 0; i < 400; i++)
    one(1, 30 * KB, 0, 0, 5000, 110);
  CHECK(s_tk == X2, "near list: x%.2f with 110 sectors", X(s_tk));
  CHECK(s_k == X4, "near list: the mobys at x%.2f", X(s_k));
  lod_test_set(X4, X4);
  for (i = 0; i < 20; i++)
    one(1, 30 * KB, 0, 0, 5000, 120);
  CHECK(s_tk < X2 + 8 && s_tk >= X2, "near list: x%.2f with 120 sectors", X(s_tk));

  /* 30 Hz logic: nothing measures the time a draw takes, so 2x (scale_top) */
  fresh(X4, 48, 0);
  for (i = 0; i < 400; i++)
    one(1, 30 * KB, 0, 0, 5000, 20);
  CHECK(s_tk == X2, "30 Hz: x%.2f", X(s_tk));
  /* and from 4x step by step, when it starts in the level (a dialogue) */
  lod_test_set(X1, X4);
  for (i = least = 0; i < 60; i++) {
    was = i ? s_tk : X4;
    one(1, 30 * KB, 0, 0, 5000, 20);
    if (s_tk - was < least)
      least = s_tk - was;
  }
  CHECK(s_tk == X2 && least >= -X1 / 16, "30 Hz: x%.2f, by x%.2f in a draw", X(s_tk), X(-least));

  /* a level that loads, and an attract demo's hidden draws: 1x */
  fresh(X4, 48, 1);
  one(1, 30 * KB, 0, 0, 5000, 20);
  lod_test_set(X4, X4);
  g_LoadStage = 3;
  one(1, 30 * KB, 0, 0, 5000, 20);
  CHECK(s_tk == X1, "load: x%.2f", X(s_tk));
  g_LoadStage = -1;

  /* tied to the mobys' distance again, in one place */
  fresh(X4, 48, 1);
  g_lod.gpu_own = 0;
  for (i = 0; i < 400; i++) {
    one(1, 30 * KB, 10 * KB, 0, 5000, 20);
    CHECK(s_tk == s_k, "tied: the terrain at x%.2f, the mobys at x%.2f", X(s_tk), X(s_k));
  }
  CHECK(s_k > X1, "tied: nothing grew");

  /* a fog level (#334): one sector whose colours all fade into one */
  fresh(X4, 1024, 1);
  {
    u32 *const table = PSX_ARENA(AT_LEVEL), *const sec = table + 4;
    memset(table, 0, 0x100);
    table[0] = ADDR(sec);
    sec[5] = 4u << 8; /* four colours, no vertices, no LP */
    for (i = 0; i < 4; i++)
      sec[7 + i] = 0x101010u * (unsigned)(i & 1 ? 15 : 1), sec[7 + 4 + i] = 0x808080;
    W(g_Environment, 0x0) = ADDR(table);
    W(g_Environment, 0x4) = 1;
    one(1, 30 * KB, 0, 0, 5000, 20);
    lod_test_set(X4, X4);
    one(1, 30 * KB, 0, 0, 5000, 20);
    CHECK(s_tk == X1 && s_k == X1, "fog: the terrain at x%.2f, the mobys at x%.2f", X(s_tk), X(s_k));
    W(g_Environment, 0x4) = 0;
  }
}

/* ---- the renderer ---- */

/* what env_hand.c calls, built as it is here: the GPU's side */
static TerrainPacket s_packet;
static TerrainLevelMesh s_mesh;
static OtSlots s_slots;
static int s_gpu; /* 0 no packet, 1 every sector claimed, 2 none */
static int s_claims;

void test_nd_begin(void) { g_nd.on = 1; /* GpuBegin asks */ }
TerrainPacket *test_terrain_frame(const TerrainLevel *lv, uint32_t textures, int level, int tick, int *claim) {
  (void)lv, (void)textures, (void)level, (void)tick;
  g_nd.on = 0; /* plain packets */
  if (!s_gpu)
    return NULL;
  *claim = 1;
  s_packet.nhp = s_packet.nlp = 0;
  s_packet.mesh = &s_mesh;
  return &s_packet;
}
int test_terrain_claim(TerrainPacket *p, const TerrainLevel *lv, uint32_t at, uint32_t s, int lp, int32_t depth,
                       uint32_t *reach) {
  (void)p, (void)lv, (void)at, (void)lp, (void)depth;
  *reach = s_mesh.m.sec[s].radius;
  s_claims++;
  return s_gpu == 1 ? TERRAIN_CLAIMED : TERRAIN_CPU;
}
void test_terrain_sector_moved(uint32_t s, uint32_t anims) { (void)s, (void)anims; }
static const TerrainFill *s_filled; /* the marks the packet got (#354) */
uint32_t test_terrain_frame_end(TerrainPacket *p) {
  s_filled = p->fill;
  return p->verts = 1000;
}

/* A drawn face: its primitive without the link, and its slot */
typedef struct {
  u32 w[13], slot;
} Face;
enum { MOST = 16384 };
typedef struct {
  Face f[MOST];
  int n;
  u32 end; /* bytes from the buffer's start */
} Faces;
static Faces s_a, s_b;

/* The world alone, at the scales the limiter's state has, after `before`
 * bytes of mobys */
static void world(Faces *o, int gpu, u32 before) {
  u32 *const ot = PSX_ARENA(AT_OT);
  const u32 base = ADDR(PSX_ARENA(AT_PRIMS)), from = base + before;
  u32 end, p;
  int i, k;
  s_gpu = gpu;
  memset(&s_slots, 0, sizeof s_slots);
  g_ot_slots[0] = g_ot_slots[1] = &s_slots;
  port_lod_draw_begin(1);
  W(&D_800757B0, 0) = from;
  func_800258F0((u32)-1, 0, 0, 0, 0, 0, 0, 0);
  end = W(&D_800757B0, 0);
  o->end = end - base;
  o->n = 0;
  for (i = 0; i < SLOTS; i++) { /* the list's: subdivided faces leave gaps in the buffer */
    const u32 last = ot[i * 2];
    for (p = ot[i * 2 + 1]; last; p = ADDR((void *)MEM_OT_NEXT(*(u32 *)AT(p)))) {
      const u32 *const q = AT(p);
      Face *const f = &o->f[o->n++];
      k = (int)(q[0] >> 24);
      if (p < from || p >= end || k > 13 || o->n == MOST) {
        printf("lod gpu FAIL: not a primitive: %08x at %d of %u bytes, face %d\n", q[0], (int)(p - from), end - from, o->n);
        exit(1);
      }
      memset(f, 0, sizeof *f);
      memcpy(f->w, q + 1, (size_t)k * 4);
      f->slot = (u32)i;
      if (!k)
        o->n--; /* a face its pieces replaced (SplitLast) */
      if (p == last)
        break;
    }
    ot[i * 2] = ot[i * 2 + 1] = 0;
  }
}
static int same(const Faces *a, const Faces *b) {
  return a->n == b->n && !memcmp(a->f, b->f, (size_t)a->n * sizeof *a->f);
}
static void semi_only(Faces *o) {
  int i, n = 0;
  for (i = 0; i < o->n; i++)
    if (o->f[i].w[0] >> 25 & 1 /* the command's semi-transparent bit */ || o->f[i].w[0] >> 24 == 0xE1 /* its mode */)
      o->f[n++] = o->f[i];
  o->n = n;
}

static uint32_t s_seed = 360;
static int rnd(int n) { /* 0..n-1 */
  s_seed = s_seed * 1103515245u + 12345u;
  return (int)((s_seed >> 8) % (uint32_t)n);
}

static unsigned s_draws, s_semi, s_farther;
static u32 s_most, s_most_1x, s_stops;

static void level(FILE *f, int li, int cameras) {
  enum { MOBYS = 0x1BA00 / 100 * 60 }; /* what they may write before a longer distance's stop (MOBY_SHARE) */
  const int id = wad_level_id(li);
  WadLevel l;
  TerrainLevel lv;
  TerrainCounts n;
  uint8_t *data;
  u32 *table, i;
  static unsigned char state[LOD_STATE_MAX];
  const TerrainFill *marks;
  unsigned semi = 0;
  int c, a;
  if (!wad_level(f, li, &l) || l.size > AT_PRIMS - AT_LEVEL) {
    CHECK(0, "level %d: not read", id);
    return;
  }
  data = memcpy(PSX_ARENA(AT_LEVEL), l.data, l.size);
  free(l.data);
  wad_patch(data, &l, ADDR(data));
  table = (u32 *)(void *)(data + l.table);
  W(g_Environment, 0x0) = ADDR(table);
  W(g_Environment, 0x4) = l.count;
  W(g_Environment, 0x18) = ADDR(data + l.textures);
  W(g_Environment, 0x1C) = ADDR(data + l.textures + 16 * l.tiles);
  W(g_Environment, 0x20) = l.tiles;
  W(&g_WorldOT, 0) = ADDR(PSX_ARENA(AT_OT));
  W(&g_SkipLowPolyWorld, 0) = 0;
  g_LoadStage = -1;
  g_Gamestate = 0;
  g_LevelId = id;
  g_lod.scale = 4 * LOD_ONE;
  g_lod.guards_only = 0;
  g_lod.gpu_own = 1;
  g_tick60_mode = 1;
  g_lod.budget = 1024 * KB;
  for (i = 0; i < l.count; i++)
    W(AT(table[i]), 0x18) = 0xFFFFFFFFu; /* no animation */

  /* the mesh, for its sectors' semi-transparent faces */
  lv.mem = data, lv.addr = ADDR(data), lv.size = l.size;
  lv.sectors = ADDR(table), lv.count = l.count, lv.tiles = l.tiles, lv.hq = 0;
  memset(&s_mesh, 0, sizeof s_mesh);
  CHECK(terrain_mesh_count(&lv, &n) == TERRAIN_OK, "level %d: no mesh", id);
  s_mesh.n = n;
  s_mesh.m.hp = calloc(n.hp_verts + 1, sizeof *s_mesh.m.hp);
  s_mesh.m.lp = calloc(n.lp_verts + 1, sizeof *s_mesh.m.lp);
  s_mesh.m.idx = calloc(n.indices + 1, sizeof *s_mesh.m.idx);
  s_mesh.m.semi = calloc(n.semi + 1, 1);
  s_mesh.m.sec = calloc(n.sectors + 1, sizeof *s_mesh.m.sec);
  CHECK(terrain_mesh_build(&lv, &n, &s_mesh.m) == TERRAIN_OK, "level %d: no mesh", id);

  one(0, 0, 0, 0, 0, 0); /* a new level's 1x; and 60 Hz logic, or 2x is the most (scale_top) */
  lod_test_set(LOD_ONE, 4 * LOD_ONE);
  port_lod_draw_begin(1);
  port_lod_terrain_begin(1);
  a = g_lod_k > LOD_ONE;
  marks = port_terrain_fill();
  assert(port_lod_state_size() <= sizeof state);
  port_lod_state_get(state);
  port_lod_terrain_end(0, 0);
  CHECK(!!marks == a, "level %d: fill: %s marks in the terrain's first draw past 1x", id, marks ? "" : "no");
  CHECK(!a || !port_terrain_fill(), "level %d: fill: marks for the mobys' 1x", id);
  pres_lod_state_set(state); /* the presenter's frame, handed the state in the middle of a draw */
  CHECK(pres_terrain_fill() == marks, "level %d: fill: other marks in the presenter's frame", id);
  if (id == 40 || id == 42 || id == 54)
    CHECK(!a, "level %d: a fog level past 1x", id);
  for (c = 0; a && c < cameras; c++) {
    const uint8_t *const sec = AT(table[rnd((int)l.count)]);
    const u32 xy = W(sec, 8), z = W(sec, 12) >> 16;
    u32 at1;
    W(g_Camera, 0x28) = (xy >> 16) * 16 + (u32)rnd(8000);
    W(g_Camera, 0x2C) = (xy & 0xFFFF) * 16 + (u32)rnd(8000);
    W(g_Camera, 0x30) = z * 16 + 500 + (u32)rnd(8000);
    *(short *)(g_Camera + 0x4C) = 0;
    *(short *)(g_Camera + 0x4E) = (short)((rnd(500) - 100) & 0xFFF);
    *(short *)(g_Camera + 0x50) = (short)rnd(4096);
    CameraUpdateMatrices();

    /* the GPU has stopped, with its terrain at 4x and the mobys at 1x: what
     * the CPU draws is 1x's */
    lod_test_set(LOD_ONE, LOD_ONE);
    world(&s_a, 0, 0);
    at1 = s_a.end;
    lod_test_set(LOD_ONE, 4 * LOD_ONE);
    world(&s_b, 0, 0);
    CHECK(same(&s_a, &s_b), "level %d: stopped: %d faces, 1x has %d", id, s_b.n, s_a.n);

    /* a packet, and every sector of it back to the CPU, behind as much as the
     * mobys write: the picture of 4x, and room for all that comes after */
    lod_test_set(4 * LOD_ONE, 4 * LOD_ONE);
    world(&s_a, 0, MOBYS);
    lod_test_set(LOD_ONE, 4 * LOD_ONE);
    world(&s_b, 2, MOBYS);
    CHECK(same(&s_a, &s_b), "level %d: all back: %d faces, 4x has %d", id, s_b.n, s_a.n);
    CHECK(s_b.end + AFTER <= ROOM, "level %d: all back: %u bytes, %d left after the world", id, s_b.end, (int)(ROOM - s_b.end));
    if (at1 > s_most_1x)
      s_most_1x = at1;

    /* every sector the GPU's: what is left for the CPU is 4x's
     * semi-transparent faces, as far as the land around them (4x's with no
     * mobys before it, or the hard stop cuts it short) */
    lod_test_set(4 * LOD_ONE, 4 * LOD_ONE);
    world(&s_a, 0, 0);
    if (s_a.end > s_most)
      s_most = s_a.end;
    s_stops += s_b.end - MOBYS < s_a.end;
    semi_only(&s_a);
    lod_test_set(LOD_ONE, 4 * LOD_ONE);
    world(&s_b, 1, MOBYS);
    CHECK(s_filled == marks, "level %d: fill: the packet has no marks", id);
    CHECK(same(&s_a, &s_b), "level %d: water: %d faces, 4x has %d", id, s_b.n, s_a.n);
    semi += (unsigned)s_b.n;
    s_draws += 6;
  }
  CHECK(!a || !!semi == !!n.semi, "level %d: %u semi-transparent faces drawn, %u in the level", id, semi, (unsigned)n.semi);
  s_semi += semi;
  s_farther += (unsigned)a;
  free(s_mesh.m.hp), free(s_mesh.m.lp), free(s_mesh.m.idx), free(s_mesh.m.semi), free(s_mesh.m.sec);
}

int main(int argc, char **argv) {
  const int levels = argc > 2 && !strcmp(argv[1], "levels"), m = 2 + levels;
  int i;
  if (argc < 2 || (!levels && strcmp(argv[1], "limits")))
    return 2;
  if (argc > m + 1 && !strcmp(argv[m], "-m"))
    g_lod_mutant = atoi(argv[m + 1]);
  if (levels) {
    FILE *f = fopen(argv[2], "rb");
    if (!f) {
      printf("lod gpu: no %s, skipped\n", argv[2]);
      return 77;
    }
    start();
    for (i = 0; i < WAD_LEVELS; i++)
      level(f, i, 30);
    fclose(f);
    CHECK(s_farther == 32, "%u levels past 1x, not 32", s_farther);
    printf("lod gpu: %u draws; the world wrote %u bytes at the most at 4x, %u at 1x; behind %d bytes of mobys the hard "
           "stop ended %u; %u semi-transparent faces\n", s_draws, s_most, s_most_1x, 0x1BA00 / 100 * 60, s_stops, s_semi);
  } else {
    start();
    limits();
  }
  printf("lod gpu %s: %d checks, %d failed\n", argv[1], s_checks, s_bad);
  return s_bad != 0;
}
