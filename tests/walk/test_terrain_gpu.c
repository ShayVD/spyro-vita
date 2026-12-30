/* terrain_gpu=1, 2 and 3 (#355, #357, docs/terrain-gpu.md): random lists built with
 * the real order_table.c, walked by the real gpu_walk.c, and drawn two ways
 * on a small grid: in the walk's order (the PS1's, terrain_gpu=0's), and as
 * a renderer with the depth keys draws them: the opaque terrain first with
 * the depth test and write, then the rest in order with the test only.
 *
 * Mode 2 must give the same picture always. Mode 3 must too, except where a
 * semi-transparent terrain triangle has an opaque one after it in its own
 * slot: two terrain faces sharing a slot, whose order an OT slot doesn't say.
 *
 * Mode 1: some of a list's opaque terrain is left out, as the game leaves out
 * what the GPU draws, and drawn at its marker with the shader's depth for its
 * slot. The picture must be the whole list's, except where two terrain faces
 * share a slot. TERRAIN_MUTANT draws that part a slot nearer.
 *
 * A list with none of its terrain left out must go out as with mode 0 (#404,
 * plain1; the mutant is gpu_walk.c's, GPU_WALK_PLAIN_MUTANT).
 *
 * It stands in for the records' converter (triangles only), the renderers
 * and the game's memory. TERRAIN_MUTANT: the renderer's test is "less", so
 * what shares the terrain's depth is lost; both modes' keys must be such
 * that only mode 3's ties notice, and the test must fail. */
#include "native_draw.h"
#include "psx_arena.h"
#include "psx_gpu.h"
#include "psx_walk.h"
#include "psx_terrain.h"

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
void psx_vcache_walk_complete(int own) { (void)own; } /* no vertex cache in this harness */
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
static u32 s_id; /* a primitive's number in its list, in its g and b */
TerrainStats g_terrain_stats;
int g_psx_own_noted;

/* a packet of one or two polygons; kind in the colour word's low byte */
static u32 *prim(int kind, int semi) {
  u32 *const p = s_fp;
  const int two = rnd(6) == 0;
  int k, i, n = 1;
  s_id++;
  for (k = 0; k <= two; k++) {
    const int quad = (int)rnd(2);
    p[n++] = (quad ? 0x28000000u : 0x20000000u) | (semi ? 0x02000000u : 0) | (s_id & 0xFFFF) << 8 | (u32)kind;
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

/* ---- mode 1 ---- */
typedef struct {
  GrVertex v[3];
  int semi, slot; /* slot: a terrain face's, or -1 */
} Face;
enum { FACES = 512 };
static short s_slot[FACES]; /* by s_id: the slot a primitive went to */
static Face s_ref[FACES], s_cpu[FACES], s_gpu[FACES];
static int s_ngpu, s_ties1, s_claimed;

/* A world's list. claim: a part of its opaque terrain goes to s_gpu instead,
 * under this packet's number */
static void *list1(void *mem, int claim, int slots, u32 packet) {
  static PsxGpuWalk g;
  static GrVertex vb[64];
  static PsxGpuSplit splits[8];
  u32 from;
  int n, k;
  s_fp = (u32 *)((char *)mem + 0x120000), s_id = 0, s_ngpu = 0;
  objects((int)rnd(12), slots);
  from = (u32)(uintptr_t)P32_ENC(s_fp);
  ot_slots_terrain_begin();
  for (n = 1 + (int)rnd(20); n > 0; n--) {
    const int semi = rnd(8) == 0, slot = (int)rnd((unsigned)slots);
    u32 *const p = prim(TERRAIN, semi);
    s_slot[s_id] = (short)slot;
    if (claim && !semi && s_id * 7 % 3) { /* the GPU's */
      const u32 *c = p + 1, *const end = c + (p[0] >> 24);
      for (; c != end; c += c[0] >> 24 & 8 ? 5 : 4) {
        memset(&g, 0, sizeof g);
        g.vb = vb, g.splits = splits, g.env = psx_gpu_game_walk()->env, g.disp = psx_gpu_game_walk()->disp;
        nd_poly(&g, c);
        for (k = 0; k < g.nv; k += 3, s_ngpu++) {
          memcpy(s_gpu[s_ngpu].v, vb + k, 3 * sizeof *vb);
          s_gpu[s_ngpu].semi = 0, s_gpu[s_ngpu].slot = slot;
        }
      }
      s_claimed++;
    } else {
      func_800168A0(p, slot);
    }
  }
  ot_slots_terrain_end(from, (u32)(uintptr_t)P32_ENC(s_fp), claim ? packet : 0);
  objects((int)rnd(12), slots);
  for (n = (int)rnd(3); n > 0; n--)
    func_800168DC(prim(HUD, rnd(2) != 0));
  return func_80016784(SIZE);
}

static unsigned blend(unsigned at, const Face *f) {
  const unsigned id = (unsigned)f->v[0].g | (unsigned)f->v[0].b << 8;
  return f->semi ? at * 31 + id : id;
}

/* the walk's triangles from first on */
static int collect(const PsxGpuWalk *w, int first, Face *out) {
  int t, i;
  for (t = first; t < w->nv / 3; t++, out++) {
    const GrVertex *const v = &w->vb[t * 3];
    for (i = w->ns; i > 1 && w->splits[i].startVertex > t * 3; i--)
      ;
    memcpy(out->v, v, sizeof out->v);
    out->semi = w->splits[i].blendMode != BM_NONE;
    out->slot = v->r == TERRAIN ? s_slot[v->g | v->b << 8] : -1;
  }
  return w->nv / 3 - first;
}

static void mode1(PsxGpuWalk *w, void *mem, int lists) {
  int i, markers = 0;
  const int bad = s_bad;
  for (i = 0; i < lists; i++) {
    const int slots = i % 5 == 0 ? SIZE : 1 + (int)rnd(12);
    const u32 packet = 1 + rnd(0xFFFFFF);
    const unsigned seed = s_seed;
    void *head;
    int x, y, t, n, nref;
    psx_terrain_gpu(3); /* the whole list, for reference */
    head = list1(mem, 0, slots, 0);
    psx_gpu_clear_splits();
    psx_gpu_walk((u_long *)head, 0, NULL);
    nref = collect(w, 0, s_ref);
    psx_terrain_gpu(1);
    s_seed = seed;
    head = list1(mem, 1, slots, packet);
    if (head == PSX_OT_TERMINATOR)
      continue;
    psx_gpu_clear_splits();
    psx_gpu_walk((u_long *)head, 0, NULL);
    if (i % 8 == 0) /* again, over itself: the first goes out before */
      psx_gpu_walk((u_long *)head, 0, NULL);
    /* the marker: first, with the packet's number, in a split of its own */
    if (w->nv < 3 || w->splits[1].textureId != PSX_TERRAIN_TEXTURE || w->splits[1].numVerts != 3 ||
        PSX_TERRAIN_ID(w->vb) != packet || !PSX_KEY_TERRAIN(w->vb)) {
      if (s_bad++ < 4)
        printf("terrain_gpu 1: list %d: no marker first\n", i);
      continue;
    }
    markers++;
    n = collect(w, 1, s_cpu);
    for (y = 0; y < H; y++)
      for (x = 0; x < W; x++) {
        unsigned want = 0, got = 0, depth = 0;
        int in[FACES], faces = 0, tie = 0, k, pass;
        for (t = 0; t < nref; t++)
          if (inside(s_ref[t].v, x, y)) {
            want = blend(want, &s_ref[t]);
            if (s_ref[t].slot < 0)
              continue;
            for (k = 0; k < faces; k++)
              tie |= in[k] == s_ref[t].slot;
            in[faces++] = s_ref[t].slot;
          }
        for (t = 0; t < s_ngpu; t++) {
          unsigned key = 2 * (TERRAIN_KEY_SLOT0 - (unsigned)s_gpu[t].slot);
#ifdef TERRAIN_MUTANT
          key += 2;
#endif
          if (inside(s_gpu[t].v, x, y) && key >= depth)
            depth = key, got = blend(got, &s_gpu[t]);
        }
        for (pass = 1; pass >= 0; pass--)
          for (t = 0; t < n; t++) {
            const unsigned key = PSX_KEY_OF(&w->vb[3 + t * 3]);
            if (!(key & 1) != pass || !inside(s_cpu[t].v, x, y) || key < depth)
              continue;
            if (pass)
              depth = key;
            got = blend(got, &s_cpu[t]);
          }
        s_pixels++;
        if (got == want)
          continue;
        if (tie)
          s_ties1++;
        else if (s_bad++ < 4)
          printf("terrain_gpu 1: list %d pixel %d,%d differs (%08x, the walk's %08x)\n", i, x, y, got, want);
      }
  }
  if (!markers || !s_claimed || g_terrain_stats.lost) {
    printf("terrain_gpu 1: %d markers, %d claimed, %u lost\n", markers, s_claimed, (unsigned)g_terrain_stats.lost);
    s_bad++;
  }
  printf("terrain_gpu 1: %d lists with the GPU's terrain, %d packets left to it; %d pixels where two terrain faces "
         "share a slot, %d wrong\n", markers, s_claimed, s_ties1, s_bad - bad);
}

/* A list with none of its terrain the GPU's, in mode 1 (#404: the wobble fix
 * off, a load, the title, a cutscene): its triangles and splits must be mode
 * 0's byte for byte, on its own, after a list with the GPU's terrain (its
 * keys: over it) and before one (under it), in the game's walk and in one of
 * its own (the presenter's). A renderer draws what isn't keyed as terrain in
 * the list's own order, so that is mode 0's picture. */
static GrVertex s_ovb[2048];
static PsxGpuSplit s_osplits[1024];
static PsxGpuWalk s_own = {.splits = s_osplits, .vb = s_ovb, .own = 1};

static void walk_one(PsxGpuWalk *w, void *head) {
  const int i = g_psx_walk_nd >> ND_WALK_SLOTS;
  if (w->own && i) /* the presenter's table (its order_table.c fills it) */
    *g_pres_ot_slots = *g_ot_slots[i - 1];
  w->nd = i ? 1 | 3 << ND_WALK_SLOTS : 0;
  psx_gpu_walk_in(w, (u_long *)head, 0, NULL);
}

/* what a renderer reads of a triangle: its vertices and its split's state */
typedef struct {
  GrVertex v[3];
  int state[4]; /* blend mode, texture format, texture, primitive on its own */
} Out;

static int outs(const PsxGpuWalk *w, int first, Out *o) {
  int t, i, sp[8];
  for (t = first; t < w->nv / 3; t++, o++) {
    for (i = w->ns; i > 1 && w->splits[i].startVertex > t * 3; i--)
      ;
    psx_gpu_split_get_in(w, i, sp);
    memcpy(o->v, &w->vb[t * 3], sizeof o->v), memcpy(o->state, sp, sizeof o->state);
  }
  return w->nv / 3 - first;
}

static void plain1(void *mem, int lists) {
  static const char *const name[3] = {"alone", "after a keyed list", "before a keyed list"};
  static Out ref[FACES], got[FACES];
  int i, own, step, n[3] = {0, 0, 0};
  const int bad = s_bad;
  s_own.env = psx_gpu_game_walk()->env, s_own.disp = psx_gpu_game_walk()->disp;
  for (i = 0; i < lists; i++)
    for (own = 0; own < 2; own++) {
      PsxGpuWalk *const w = own ? &s_own : psx_gpu_game_walk();
      const int slots = i % 5 == 0 ? SIZE : 1 + (int)rnd(12);
      const unsigned plain = s_seed, keyed = rnd(1u << 24);
      int nt, ns, first, k, ok;
      psx_terrain_gpu(0);
      s_seed = plain;
      psx_gpu_clear_splits_in(w), walk_one(w, list1(mem, 0, slots, 0));
      nt = outs(w, 0, ref), ns = w->ns;
      psx_terrain_gpu(1);
      for (step = 0; step < 3; step++) {
        unsigned most = 0;
        psx_gpu_clear_splits_in(w);
        if (step == 1) {
          s_seed = keyed, walk_one(w, list1(mem, 1, slots, 7));
          for (k = 0; k < w->nv; k++)
            most = PSX_KEY_OF(&w->vb[k]) > most ? PSX_KEY_OF(&w->vb[k]) : most;
        }
        first = w->nv / 3, ok = w->keyed == (step == 1);
        s_seed = plain, walk_one(w, list1(mem, 0, slots, 0));
        ok = ok && w->keyed == (step == 1) && w->nv / 3 == first + nt && (step == 1 || w->ns == ns);
        if (ok && step == 2) {
          s_seed = keyed, walk_one(w, list1(mem, 1, slots, 7));
          ok = w->keyed && w->nv / 3 > nt && w->vb[nt * 3].g == 0 && PSX_KEY_TERRAIN(&w->vb[nt * 3]);
        }
        if (ok)
          outs(w, first, got);
        for (k = 0; k < nt * 3 && ok; k++) {
          GrVertex *const g = &got[k / 3].v[k % 3], *const r = &ref[k / 3].v[k % 3];
          const unsigned key = PSX_KEY_OF(g);
          if (step == 0) { /* every byte */
            ok = !memcmp(g, r, sizeof *g);
          } else { /* over the first list, under the second; but for the key the same */
            GrVertex a = *g, b = *r;
            a.dither = b.dither = 0, a.a = b.a = 0;
            ok = !memcmp(&a, &b, sizeof a) && (key & 1) && (step == 1 ? key >= most : key == 3);
          }
          ok = ok && !memcmp(got[k / 3].state, ref[k / 3].state, sizeof ref->state);
        }
        n[step]++;
        if (!ok && s_bad++ < 4)
          printf("terrain_gpu 1: a list without the GPU's terrain, walk %d, %s: not mode 0's\n", own, name[step]);
      }
    }
  printf("terrain_gpu 1: %d, %d and %d lists without the GPU's terrain against mode 0, alone, after and before a keyed "
         "one: %d wrong (#404)\n", n[0], n[1], n[2], s_bad - bad);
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
#if SPYRO_NATIVE_MEM /* every list starts 512 bytes before 24-bit links wrap */
  mem = (char *)mem + ((0xEDFE00u - (u32)(uintptr_t)P32_ENC(mem)) & 0xFFFF00u);
#else
  mem = (char *)mem + (-(uintptr_t)mem & 0xFFFFFFu);
#endif
  g_psx_arena_base = (uintptr_t)mem;
  *(u32 *)PSX_OT_TERMINATOR = 0xFFFFFF;
  ot = (u32 *)((char *)mem + 0x100000);
  P32_SET(g_WorldOT, ot);
  P32_SET(g_HudOT, ot + SIZE * 2);
  w->env->clip.w = W, w->env->clip.h = H;

  if (psx_terrain_gpu(4) != 0 || psx_terrain_gpu(0) != 0 || g_ot_slots[0]) {
    printf("terrain_gpu 0, 4: on\n");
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
      s_fp = (u32 *)((char *)mem + 0x120000);
      if (world)
        objects((int)rnd(12), slots);
      if (terrain) {
        const u32 from = (u32)(uintptr_t)P32_ENC(s_fp);
        ot_slots_terrain_begin();
        for (n = 1 + (int)rnd(20); n > 0; n--)
          func_800168A0(prim(TERRAIN, semi_terrain && rnd(4) == 0), (int)rnd((unsigned)slots));
        ot_slots_terrain_end(from, (u32)(uintptr_t)P32_ENC(s_fp), 0);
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
  mode1(w, mem, lists);
  plain1(mem, lists);
  printf("terrain_gpu: %d pixels, %d wrong (#355): %s\n", s_pixels, s_bad, s_bad ? "FAILED" : "ok");
  return s_bad != 0;
}
