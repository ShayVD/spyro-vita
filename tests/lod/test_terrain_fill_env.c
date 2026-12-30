/* The fill rule (#354) in the game's renderer: func_800258F0
 * (src/game/env_hand.c) run for real over every level of the user's disc, all
 * its sectors, from cameras put at random among the level's vertices, with
 * lod.c's own marks. Only the low-poly pass is drawn (no sector has a
 * high-poly model here once the marks are made). What it stored, each face
 * with its ordering-table slot, must be:
 *
 *   at 1x                      the same with the marks made or not
 *   at 4x, every face marked   exactly 1x's
 *   at 4x, lod.c's marks       some of 1x's, in the same order; every face
 *                              drawn with no marks, and some that isn't
 *   at 4x, no marks            the faces past the longer distance alone
 *
 * And what it did for it (#368, TF_COUNT): the vertices and faces of the draw
 * without marks, and past them the marked faces and the vertices those name.
 * env_hand.c is compiled here again for that; the lists it reads are lod.c's.
 *
 *   test_terrain_fill_env WAD.WAD [-m MUTANT]
 * Exit 77 without the file. Mutants: 1 the marks thrown away, 2 every face
 * marked; from 5 on terrain_fill.h's own (TF_MUT_ROW and on). */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "mips2c_rt.h"
#include "buffers.h"
#include "graphics.h"
#include "lod.h"
#include "psx_arena.h"
#include "psx_mem.h"
#include "terrain_fill.h"
#include "../terrain/wad.h"

int g_tf_mutant;
TfCount g_tf_count;

extern char g_Camera[], g_Environment[];
extern int g_native_draw, g_fast_render, g_LevelId, g_LoadStage;
extern P32F(uint32_t *) s1_scratch_relocs[];
void CameraUpdateMatrices(void);
void SetGeomOffset(int ofx, int ofy);
void SetGeomScreen(int h);
u32 func_800258F0(u32, u32, u32, u32, u32, u32, u32, u32);

#define W(p, off) (*(u32 *)((char *)(p) + (off)))
#define ADDR(p) ((u32)(uintptr_t)P32_ENC(p))
#define AT(a) ((void *)P32_DEC(a))

/* overlay space, all of it free here */
enum { AT_LEVEL = 0x80090000u, AT_PRIMS = 0x80180000u, AT_OT = 0x801F0000u, SLOTS = 2048 };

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
  SetGeomOffset(256, 120);
  SetGeomScreen(341);
  P32_SET(g_Buffers.m_LowerPolyBuffer, PSX_ARENA(AT_PRIMS));
  P32_SET(g_Buffers.m_HigherPolyBuffer, (char *)PSX_ARENA(AT_PRIMS) + 0x1C000);
  P32_SET(g_Buffers.m_HudOTStart, (char *)PSX_ARENA(AT_PRIMS) + 0x38000);
  P32_SET(g_DB[0].m_PolyBuf, PSX_ARENA(AT_PRIMS));
  P32_SET(g_DB[1].m_PolyBuf, PSX_ARENA(AT_PRIMS));
}

/* A drawn face: its primitive without the link, and its slot */
typedef struct {
  u32 w[9], slot;
} Face;
enum { MOST = 8192 };
typedef struct {
  Face f[MOST];
  int n;
  TfCount did;
} Faces;
static Faces s_one, s_one_marked, s_all, s_keep, s_none;

static short s_slot[0x38000 / 4];

static void draw(Faces *o, int scale) {
  u32 *const ot = PSX_ARENA(AT_OT);
  const u32 base = ADDR(PSX_ARENA(AT_PRIMS));
  u32 end, p;
  int i, k;
  g_lod_k = scale;
  W(&D_800757B0, 0) = base;
  memset(&g_tf_count, 0, sizeof g_tf_count);
  func_800258F0((u32)-1, 0, 0, 0, 0, 0, 0, 0);
  g_lod_k = LOD_ONE;
  o->did = g_tf_count;
  end = W(&D_800757B0, 0);
  memset(s_slot, 0xFF, sizeof s_slot);
  for (i = 0; i < SLOTS; i++) {
    const u32 last = ot[i * 2];
    for (p = ot[i * 2 + 1]; last; p = ADDR((void *)MEM_OT_NEXT(*(u32 *)AT(p)))) {
      s_slot[(p - base) / 4] = (short)i;
      if (p == last)
        break;
    }
    ot[i * 2] = ot[i * 2 + 1] = 0;
  }
  o->n = 0;
  for (p = base; p != end; p += (u32)(k + 1) * 4) {
    const u32 *const q = AT(p);
    Face *const f = &o->f[o->n++];
    k = (int)(q[0] >> 24);
    if (p > end || k > 9 || !k || o->n == MOST) {
      printf("terrain fill env FAIL: not a primitive\n");
      exit(1);
    }
    memset(f, 0, sizeof *f);
    memcpy(f->w, q + 1, (size_t)k * 4);
    f->slot = (u32)s_slot[(p - base) / 4];
  }
}

static int same(const Faces *a, const Faces *b) {
  return a->n == b->n && !memcmp(a->f, b->f, (size_t)a->n * sizeof *a->f);
}
/* a's faces are all in b, in b's order */
static int within(const Faces *a, const Faces *b) {
  int i, j;
  for (i = j = 0; i < a->n && j < b->n; j++)
    i += !memcmp(&a->f[i], &b->f[j], sizeof *a->f);
  return i == a->n;
}

static uint32_t s_seed = 354;
static int rnd(int n) { /* 0..n-1 */
  s_seed = s_seed * 1103515245u + 12345u;
  return (int)((s_seed >> 8) % (uint32_t)n);
}

static int s_bad, s_mutant;
static unsigned s_draws, s_faces, s_kept, s_dropped, s_levels;
static TfCount s_did;
#define CHECK(ok, what)                                                        \
  do {                                                                         \
    if (!(ok) && s_bad++ < 20)                                                 \
      printf("terrain fill env FAIL: level %d: %s\n", id, what);               \
  } while (0)

static void level(FILE *f, int li, int cameras) {
  const int id = wad_level_id(li);
  WadLevel l;
  uint8_t *data;
  u32 *table, i;
  TerrainFill *fill;
  static TerrainFill keep;
  unsigned kept = 0, marked = 0;
  int c, a;
  if (!wad_level(f, li, &l) || l.size > AT_PRIMS - AT_LEVEL) {
    CHECK(0, "not read");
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
  W(g_Environment, 0x24) = 0x8000; /* initialization.c */
  W(g_Environment, 0x28) = 0x28000;
  W(&g_WorldOT, 0) = ADDR(PSX_ARENA(AT_OT));
  W(&g_SkipLowPolyWorld, 0) = 0;
  g_LevelId = id;
  g_LoadStage = -1;

  /* the marks, as a draw at 4x makes them (a fog level gets none) */
  g_lod.scale = 4 * LOD_ONE;
  g_lod.guards_only = 1;
  port_lod_draw_begin(1);
  fill = (TerrainFill *)(uintptr_t)port_terrain_fill();
  if (g_lod_k <= LOD_ONE) {
    CHECK(id == 40 || id == 42 || id == 54, "drawn at 1x, and not a fog level");
    CHECK(!fill, "marks at 1x");
    return;
  }
  CHECK(id != 40 && id != 42 && id != 54, "a fog level drawn past 1x");
  if (!fill) {
    CHECK(0, "no marks");
    return;
  }
  s_levels++;
  if (s_mutant == 1)
    memset(fill->any, 0, sizeof fill->any);
  if (s_mutant == 2)
    memset(fill->any, 0xFF, sizeof fill->any), memset(fill->keep, 0xFF, sizeof fill->keep);
  keep = *fill;
  for (i = 0; i < l.count; i++) {
    u32 k;
    for (k = 0; tf_sector(fill, i) && k < 255; k++)
      marked += (unsigned)tf_face(fill, i, k);
  }
  for (i = 0; i < l.count; i++) { /* the low-poly pass alone; no animation */
    uint8_t *const sec = AT(table[i]);
    W(sec, 4) |= 0x4000;
    W(sec, 0x18) = 0xFFFFFFFFu;
  }

  for (c = 0; c < cameras; c++) {
    const uint8_t *const sec = AT(table[rnd((int)l.count)]);
    const u32 xy = W(sec, 8), z = W(sec, 12) >> 16;
    W(g_Camera, 0x28) = (xy >> 16) * 16 + (u32)rnd(8000);
    W(g_Camera, 0x2C) = (xy & 0xFFFF) * 16 + (u32)rnd(8000);
    W(g_Camera, 0x30) = z * 16 + 500 + (u32)rnd(8000);
    *(short *)(g_Camera + 0x4C) = 0;
    *(short *)(g_Camera + 0x4E) = (short)((rnd(500) - 100) & 0xFFF);
    *(short *)(g_Camera + 0x50) = (short)rnd(4096);
    CameraUpdateMatrices();
    *fill = keep;
    draw(&s_one_marked, LOD_ONE);
    draw(&s_keep, 4 * LOD_ONE);
    memset(fill->any, 0xFF, sizeof fill->any), memset(fill->keep, 0xFF, sizeof fill->keep);
    draw(&s_all, 4 * LOD_ONE);
    memset(fill->any, 0, sizeof fill->any), memset(fill->keep, 0, sizeof fill->keep);
    draw(&s_none, 4 * LOD_ONE);
    draw(&s_one, LOD_ONE);
    CHECK(same(&s_one, &s_one_marked), "1x differs with the marks made");
    CHECK(same(&s_all, &s_one), "every face marked isn't 1x's picture");
    CHECK(within(&s_none, &s_keep), "a face past the longer distance is lost, or out of order");
    CHECK(within(&s_keep, &s_one), "a face 1x doesn't draw, or out of order");
    CHECK(!s_one.did.only_sectors && !memcmp(&s_one.did, &s_one_marked.did, sizeof s_one.did), "1x does more with the marks made");
    CHECK(s_keep.did.faces - s_keep.did.only_faces == s_none.did.faces &&
              s_keep.did.verts - s_keep.did.only_verts == s_none.did.verts,
          "the marks cost more than the sectors there for them");
    CHECK(s_keep.did.only_faces <= marked, "work: more faces looked at than are marked");
    CHECK(s_keep.did.only_verts <= s_keep.did.only_faces * 4, "work: vertices no marked face names");
    s_did.verts += s_keep.did.verts, s_did.faces += s_keep.did.faces, s_did.only_sectors += s_keep.did.only_sectors;
    s_did.only_verts += s_keep.did.only_verts, s_did.only_faces += s_keep.did.only_faces;
    s_draws += 5, s_faces += (unsigned)s_one.n;
    kept += (unsigned)(s_keep.n - s_none.n);
    s_dropped += (unsigned)(s_one.n - s_keep.n);
  }
  *fill = keep;
  s_kept += kept;
  CHECK(kept, "no marked face was kept from any camera");
}

int main(int argc, char **argv) {
  FILE *f;
  int i;
  if (argc < 2)
    return 2;
  if (argc > 3 && !strcmp(argv[2], "-m"))
    s_mutant = g_tf_mutant = atoi(argv[3]);
  f = fopen(argv[1], "rb");
  if (!f) {
    printf("terrain fill env: no %s, skipped\n", argv[1]);
    return 77;
  }
  start();
  for (i = 0; i < WAD_LEVELS; i++)
    level(f, i, 40);
  fclose(f);
#define id 0
  CHECK(s_levels == 32, "not every level that isn't fog was drawn");
  CHECK(s_dropped > s_kept, "the faces with a high-poly model weren't dropped");
#undef id
  printf("terrain fill env: %u levels, %u draws; LP faces at 1x %u, at 4x %u kept and %u dropped\n", s_levels, s_draws,
         s_faces, s_kept, s_dropped);
  printf("terrain fill env: work at 4x: %u faces, %u vertices; for the marks alone %u sectors, %u faces, %u vertices\n", s_did.faces,
         s_did.verts, s_did.only_sectors, s_did.only_faces, s_did.only_verts);
  printf("terrain fill env: %s\n", s_bad ? "FAILED" : "ok");
  return s_bad != 0;
}
