/* terrain_gpu=2 and 3 (#355, docs/terrain-gpu.md): random lists built with
 * the real order_table.c, walked by the real gpu_walk.c, and drawn two ways
 * on a small grid: in the walk's order (the PS1's, terrain_gpu=0's), and as
 * a renderer with the depth keys draws them: the opaque terrain first with
 * the depth test and write, then the rest in order with the test only.
 *
 * Mode 2 must give the same picture always. Mode 3 must too, except where a
 * semi-transparent terrain triangle has an opaque one after it in its own
 * slot: two terrain faces sharing a slot, whose order an OT slot doesn't say.
 *
 * It stands in for the records' converter (triangles only), the renderers
 * and the game's memory. TERRAIN_MUTANT: the renderer's test is "less", so
 * what shares the terrain's depth is lost; both modes' keys must be such
 * that only mode 3's ties notice, and the test must fail. */
#include "native_draw.h"
#include "psx_arena.h"
#include "psx_gpu.h"
#include "psx_walk.h"

#include <stdio.h>
#include <stdlib.h>

/* ---- what order_table.c and gpu_walk.c link to ---- */
uintptr_t g_psx_arena_base;
P32F(u32 *) g_WorldOT;
P32F(u32 *) g_HudOT;
NdCursor g_nd;
NdSide g_nd_side[ND_SIDE_N];
NdPool g_nd_pool[ND_POOLS];
int g_nd_walk, g_psx_walk_nd, g_cfg_bilinearFiltering;
TextureID g_whiteTexture = 1, g_vramTexture = 2;
void *func_80016784(int size);
void func_800168A0(void *prim, int slot);
void func_800168DC(void *prim);
void port_present_note_2d(void *p) { (void)p; }
void nd_list_linked(void) { g_psx_walk_nd = 1; }
int psx_walk_nd(void) { return g_psx_walk_nd; }
int nd_packet(PsxGpuWalk *w, uintptr_t p) { return (void)w, (void)p, 0; }
char PsyX_BeginScene(void) { return 0; }
void PsyX_Log(const char *f, ...) { (void)f; }
void PsyX_Log_Error(const char *f, ...) { (void)f; }
int ClearImage(RECT16 *r, u_char a, u_char b, u_char c) { return (void)r, (void)a, (void)b, (void)c, 0; }
int MoveImage(RECT16 *r, int x, int y) { return (void)r, (void)x, (void)y, 0; }
int LoadImage(RECT16 *r, u_long *p) { return (void)r, (void)p, 0; }
void GR_SetStencilMode(int a) { (void)a; }
void GR_SetTexture(TextureID a, TexFormat b) { (void)a, (void)b; }
void GR_SetOverrideTextureSize(int a, int b) { (void)a, (void)b; }
void GR_SetupClipMode(const RECT16 *r, int e) { (void)r, (void)e; }
void GR_SetOffscreenState(const RECT16 *r, int e) { (void)r, (void)e; }
void GR_SetBlendMode(BlendMode b) { (void)b; }
void GR_DrawTriangles(int s, int n) { (void)s, (void)n; }
void GR_UpdateVertexBuffer(const GrVertex *v, int n) { (void)v, (void)n; }
void GR_ClearVRAM(int x, int y, int w, int h, unsigned char r, unsigned char g, unsigned char b) {
  (void)x, (void)y, (void)w, (void)h, (void)r, (void)g, (void)b;
}
void GR_PushDebugLabel(const char *l) { (void)l; }
void GR_PopDebugLabel(void) {}

/* A flat triangle or quad: the colour word (its low 24 bits the test's:
 * who made it), then xy */
void nd_poly(PsxGpuWalk *w, const u32 *c) {
  static const int quad[6] = {0, 1, 3, 3, 1, 2};
  const int n = c[0] >> 24 & 8 ? 6 : 3;
  int i;
  psx_gpu_add_split_in(w, (c[0] >> 25 & 1) != 0, 0);
  for (i = 0; i < n; i++) {
    const u32 xy = c[1 + (n == 6 ? quad[i] : i)];
    GrVertex *const v = &w->vb[w->nv++];
    memset(v, 0, sizeof *v);
    v->x = (short)xy, v->y = (short)(xy >> 16);
    v->r = (u_char)c[0], v->g = (u_char)(c[0] >> 8), v->b = (u_char)(c[0] >> 16);
    v->a = 255;
  }
}

/* ---- the lists ---- */
enum { SIZE = 2048, W = 40, H = 30, TERRAIN = 1, HUD = 2 };
static unsigned s_seed = 1;
static unsigned rnd(unsigned n) {
  s_seed = s_seed * 1103515245u + 12345u;
  return (s_seed >> 8) % n;
}
static u32 *s_fp;

/* a packet of one or two polygons; kind in the colour word's low byte */
static u32 *prim(int kind, int semi) {
  u32 *const p = s_fp;
  const int two = rnd(6) == 0;
  int k, i, n = 1;
  for (k = 0; k <= two; k++) {
    const int quad = (int)rnd(2);
    p[n++] = (quad ? 0x28000000u : 0x20000000u) | (semi ? 0x02000000u : 0) | (u32)kind;
    for (i = 0; i < 3 + quad; i++)
      p[n++] = rnd(W + 8) | rnd(H + 8) << 16;
  }
  p[0] = (u32)(n - 1) << 24;
  s_fp += n;
  return p;
}

static void objects(int n, int slots) {
  while (n-- > 0)
    func_800168A0(prim(0, rnd(4) == 0), (int)rnd((unsigned)slots));
}

/* ---- the two ways to draw what was walked ---- */
typedef struct {
  int terrain, semi, slot;
} Tri;

static int inside(const GrVertex *v, int px, int py) {
  int i, neg = 0, pos = 0;
  for (i = 0; i < 3; i++) {
    const GrVertex *a = &v[i], *b = &v[(i + 1) % 3];
    const int d = (b->x - a->x) * (2 * py + 1 - 2 * a->y) - (b->y - a->y) * (2 * px + 1 - 2 * a->x);
    neg |= d < 0, pos |= d > 0;
  }
  return pos != neg;
}

static int s_bad, s_differ, s_pixels;

static void compare(PsxGpuWalk *w, int mode, int semi_terrain) {
  static unsigned char semi[MAX_VERTEX_BUFFER_SIZE / 3];
  const int nt = w->nv / 3;
  int x, y, t, i, pass;
  for (t = 0; t < nt; t++) {
    for (i = w->ns; i > 1 && w->splits[i].startVertex > t * 3; i--)
      ;
    semi[t] = w->splits[i].blendMode != BM_NONE;
    if (PSX_KEY_TERRAIN(&w->vb[t * 3]) != (w->vb[t * 3].r == TERRAIN && !semi[t])) {
      if (s_bad++ < 4)
        printf("terrain_gpu %d: triangle %d of %d: kind %d semi %d has key %04x\n", mode, t, nt,
               w->vb[t * 3].r, semi[t], PSX_KEY_OF(&w->vb[t * 3]));
    }
  }
  for (y = 0; y < H; y++)
    for (x = 0; x < W; x++) {
      /* what the pixel shows: the last opaque triangle and the blends since */
      unsigned want = 0, got = 0, depth = 0, key, faces = 0;
      for (t = 0; t < nt; t++)
        if (inside(&w->vb[t * 3], x, y)) {
          want = semi[t] ? want * 31 + (unsigned)t + 1 : (unsigned)t + 1;
          faces += w->vb[t * 3].r == TERRAIN && semi[t];
        }
      for (pass = 1; pass >= 0; pass--)
        for (t = 0; t < nt; t++) {
          key = PSX_KEY_OF(&w->vb[t * 3]);
          if (!(key & 1) != pass || !inside(&w->vb[t * 3], x, y))
            continue;
#ifdef TERRAIN_MUTANT
          if (key / 2 <= depth / 2)
            continue;
#else
          if (key < depth)
            continue;
#endif
          if (pass)
            depth = key;
          got = semi[t] ? got * 31 + (unsigned)t + 1 : (unsigned)t + 1;
        }
      s_pixels++;
      if (got == want)
        continue;
      if (mode == 3 && semi_terrain && faces)
        s_differ++; /* two terrain faces in a slot */
      else if (s_bad++ < 4)
        printf("terrain_gpu %d: pixel %d,%d differs (%08x, the walk's %08x)\n", mode, x, y, got,
               want);
    }
}

int main(int argc, char **argv) {
  const int lists = argc > 1 ? atoi(argv[1]) : 400;
  PsxGpuWalk *const w = psx_gpu_game_walk();
  PsxTerrainStats st;
  int mode, i, expect[2] = {0, 0};
  /* in the image, for the offset model (p32.h) */
  static char block[(2u << 24) + PSX_RAM_SIZE];
  void *mem = block;
  u32 *ot;
  while ((uintptr_t)mem & 0xFF)
    mem = (char *)mem + 1;
#if SPYRO_NATIVE_MEM /* the packets on both sides of where 24-bit links wrap */
  mem = (char *)mem + ((0xEB0000u - (u32)(uintptr_t)P32_ENC(mem)) & 0xFFFF00u);
#else
  mem = (char *)mem + (-(uintptr_t)mem & 0xFFFFFFu);
#endif
  g_psx_arena_base = (uintptr_t)mem;
  *(u32 *)PSX_OT_TERMINATOR = 0xFFFFFF;
  ot = (u32 *)((char *)mem + 0x100000);
  P32_SET(g_WorldOT, ot);
  P32_SET(g_HudOT, ot + SIZE * 2);
  w->env->clip.w = W, w->env->clip.h = H;

  if (psx_terrain_gpu(1) != 0 || psx_terrain_gpu(0) != 0 || g_ot_slots[0]) {
    printf("terrain_gpu 0, 1: on\n");
    return 1;
  }
  for (mode = 2; mode <= 3; mode++) {
    if (psx_terrain_gpu(mode) != mode)
      return 2;
    for (i = 0; i < lists; i++) {
      /* few slots, so many share one; a list may have no terrain (every
       * 8th), no world (every 32nd) or no HUD */
      const int slots = i % 5 == 0 ? SIZE : 1 + (int)rnd(12), semi_terrain = i % 2;
      const int world = i % 32 != 31, terrain = world && i % 8 != 7;
      int n;
      void *head;
      s_fp = (u32 *)((char *)mem + 0x120000 + (i & 1) * 0x40000);
      if (world)
        objects((int)rnd(12), slots);
      if (terrain) {
        const u32 from = (u32)(uintptr_t)P32_ENC(s_fp);
        ot_slots_terrain_begin();
        for (n = 1 + (int)rnd(20); n > 0; n--)
          func_800168A0(prim(TERRAIN, semi_terrain && rnd(4) == 0), (int)rnd((unsigned)slots));
        ot_slots_terrain_end(from, (u32)(uintptr_t)P32_ENC(s_fp));
        objects((int)rnd(12), slots);
      }
      for (n = (int)rnd(4); n > 0 || !world; n--) {
        func_800168DC(prim(HUD, rnd(2) != 0));
        if (n <= 0)
          break;
      }
      psx_gpu_clear_splits();
      if (rnd(3) == 0) { /* a primitive on its own before the list (DrawPrim) */
        u32 *const p = prim(0, 0);
        psx_gpu_walk((u_long *)p, 1, NULL);
      }
      head = func_80016784(SIZE);
      if (head != PSX_OT_TERMINATOR)
        psx_gpu_walk((u_long *)head, 0, NULL), expect[mode - 2]++;
      if (rnd(3) == 0) /* and after it */
        psx_gpu_walk((u_long *)prim(0, rnd(2) != 0), 1, NULL);
      if (rnd(8) == 0 && head != PSX_OT_TERMINATOR) { /* the same list again, over itself */
        psx_gpu_walk((u_long *)head, 0, NULL);
        for (n = 0; n + 2 < w->nv; n += 3)
          if (w->vb[n].r == TERRAIN && !PSX_KEY_TERRAIN(&w->vb[n]))
            w->vb[n].r = w->vb[n + 1].r = w->vb[n + 2].r = 0;
      }
      if (w->nv && w->keyed)
        compare(w, mode, semi_terrain);
    }
    psx_terrain_stats_take(&st);
    if ((int)st.lists != expect[mode - 2] || st.ties) {
      printf("terrain_gpu %d: %u of %d lists keyed, %u ties\n", mode, st.lists, expect[mode - 2],
             st.ties);
      s_bad++;
    }
    printf("terrain_gpu %d: %u lists, %u opaque terrain triangles, %u semi-transparent, %u "
           "others; %d pixels where two terrain faces share a slot\n",
           mode, st.lists, st.terrain, st.semi, st.other, s_differ);
  }
  printf("terrain_gpu: %d pixels, %d wrong (#355): %s\n", s_pixels, s_bad, s_bad ? "FAILED" : "ok");
  return s_bad != 0;
}
