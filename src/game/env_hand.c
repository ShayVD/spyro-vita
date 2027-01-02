/* The environment renderer, func_800258F0 (asm/renderers/r_environment.s,
 * hand-written asm in the original), written by hand from the asm as C
 * (decisions D72, the D33 method; sky_hand.c is the worked example), and
 * since D124 as readable C (render_hand.h). It replaces the mips2c
 * translation (render_hand.h HAND_RENDERER); fast_render=0 runs the
 * translation, linked as func_800258F0_gen. Checked against the
 * translation by --fast-render-check and the oracle replay's shadow, which
 * run it beside every call, and against PCSX-Redux by the oracle replay
 * (docs/translation-log.md).
 *
 * What it does, in the asm's order:
 *  1. Sector culling (800258F0): each sector's bounding sphere against the
 *     camera's view frustum (MVMVA on the view matrix). A visible sector
 *     goes on the low-poly list (D_8006FCF4+0x2000) when its far edge is past
 *     the LOD distance, on the high-poly list (+0x1C00) when its near edge is
 *     inside it, flagged "close" when that edge is within 0x100. Its geometry
 *     animations (vertex and colour frames, blended with INTPL/DPCS) are
 *     applied for the level of detail it is drawn at.
 *  2. The low-poly pass (80026228): untextured Gouraud quads and triangles.
 *  3. The high-poly pass (800267E4): textured quads and triangles, faded to
 *     the far colours with depth (DPCS). Polygons close to the camera go to
 *     two lists instead: 2x2 subdivision (+0x2000) and 4x4 (+0x1E00).
 *  4. The 2x2 pass (800276B4), the 4x4 quad pass (80028590) and the 4x4
 *     triangle pass (80029500): each polygon is cut into a grid in the
 *     scratchpad, transformed again, and drawn as smaller polygons, with
 *     triangles along the edges shared with less-subdivided neighbours.
 *     4x4 pieces still too large on screen go to a last list.
 *  5. The last list (8002A0B0): each primitive there is split in place into
 *     four (quads) or four (triangles) GT3s, which can queue again.
 *
 * Everything the asm leaves in RAM is the same, the stores it makes before
 * it rejects a polygon too (they land in the next primitive's space). The
 * GTE commands are native maths on values (gte_native.h; D80 made them so
 * for the sector culling's MVMVA, the vertex loops' RTPS, the polygons'
 * NCLIP and the depth fades' DPCS, D124 for the rest), with the control
 * registers moved as the
 * asm moves them (the matrices, the camera offset the high-poly pass keeps
 * in the back colour, and the far colour each colour command uses: the
 * flushes write the last one's). The working values the asm keeps in the
 * scratchpad (the projected vertices, the subdivision grid, the last
 * list's end) go to the renderers' working memory, which nothing reads
 * after a call (D124's audit), and the subdivision tables' scratchpad
 * addresses are taken as offsets into it. */
#define RENDER_READABLE 1 /* render_hand.h: no GTE data registers, scratchpad or spill area (D124) */
#include "render_hand.h"
#include "native_draw.h"
#include "lod.h" /* port_lod_terrain_begin, _end (#360) */
#include "present.h" /* port_present_hidden (#404) */
#include "psx_vcache.h" /* PSX_VC_DERIVE (#189) */
#include "terrain_fill.h"
#include "../platform/common/psx_arena.h" /* PSX_MEM_SIZE */
#include "../platform/common/psx_terrain.h"
#include "../platform/common/psx_vcache.h"

/* #400: the last list's pieces hand their corners to the walk (SplitLast) */
#if RENDER_PRES
#define psx_vc_hand_begin pres_vc_hand_begin
#define psx_vc_hand_end pres_vc_hand_end
#define g_vc_near_split g_pres_vc_near_split
#endif

extern char g_Camera[];
extern char g_Environment[];
extern char g_EnvironmentAnimations[];
extern char g_SkipLowPolyWorld[];
extern char g_WorldOT[];
extern int g_GameTick, g_LevelId, g_LoadStage, g_Gamestate;
extern int g_terrain_gpu; /* gpu_walk.c */
extern int g_nd_ab;
extern char D_8006FCF4[]; /* the sector and polygon lists, polygon flags */
extern char D_80075780[]; /* the primitive buffer's end */
extern char D_800757B0[]; /* the primitive buffer's next free byte */
extern char D_800771C8[]; /* a byte per sector, 0xFF when it was visible */
/* Subdivision tables (asm/data/math.data.s). The words holding scratchpad
 * addresses are relocated to the arena's scratchpad at start (port.c). */
extern char D_8006CF48[]; /* 2x2: the four quads' first grid points */
extern char D_8006CF58[]; /* 4x4: the sixteen quads' first grid points */
extern char D_8006CF98[]; /* 2x2 quad: edge triangles, 4 x 12 bytes */
extern char D_8006CFC8[]; /* 4x4 quad: edge triangles, 4 x 36 bytes */
extern char D_8006D058[]; /* texture corner adjustments */
extern char D_8006D0D8[]; /* 4x4 quad: the four inner points to correct */
extern char D_8006D0E8[]; /* 2x2 triangle: the four triangles */
extern char D_8006D0F8[]; /* 4x4 triangle: the sixteen triangles */
extern char D_8006D138[]; /* 2x2 triangle: edge triangles per rotation */
extern char D_8006D1C8[]; /* 4x4 triangle: edge triangles per rotation */
extern char D_8006D378[]; /* 2x2 triangle: UV pair offsets per rotation */
extern char D_8006D388[]; /* 4x4 triangle: UV pair offsets per rotation */
extern char D_8006D3C8[]; /* triangle UV offsets */
extern char D_8006D5C8[]; /* last list, triangle: seven GT3s */
extern char D_8006D5E4[]; /* last list, quad: twelve GT3s */

#define ADDR(sym) ((u32)(uintptr_t)P32_ENC(sym))
#define LISTS ADDR(D_8006FCF4)
#define LIST_HIGH (LISTS + 0x1C00) /* high-poly sectors */
#define LIST_4X4 (LISTS + 0x1E00)  /* polygons for 4x4 subdivision */
#define LIST_LOW (LISTS + 0x2000)  /* low-poly sectors; then 2x2; then last */
#define SC(off) (SCRATCH_BASE + (u32)(off))
/* A subdivision table's word: a scratchpad address (port.c relocates them
 * to the game's scratchpad); at fast_render=3 its offset into the working
 * memory. */
#define SC_TABLE(w) SC((w) & 0x3FFu)
#define SC_LAST_END 0x3FC /* scratchpad word: the last list's end */

/* GTE registers (data, then control) */
enum {
  VXY0 = 0, VZ0 = 1, RGBC = 6, IR0 = 8, IR1 = 9, IR2 = 10, IR3 = 11,
  SXY0 = 12, SXY1 = 13, SXY2 = 14, SZ3 = 19, RGB2 = 22,
  MAC0 = 24, MAC1 = 25, MAC2 = 26, MAC3 = 27,
};
enum { C_RBK = 13, C_GBK = 14, C_BBK = 15, C_RFC = 21, C_GFC = 22, C_BFC = 23, C_FLAG = 31 };
#define gte_mvmva_rt_ir() m2c_gte_0x49E012() /* MVMVA sf=1 RT*IR, no translation */
#define gte_intpl() m2c_gte_0x980011()
#define gte_dpcs() m2c_gte_0x780010()
#define gte_gpf0() m2c_gte_0x190003D()

/* The drawing passes' projection (EnvDraw), read once from the GTE. */
static NgteProj s_proj;

/* A sector (byte offsets). */
enum {
  SEC_SPHERE = 0x0,     /* bounding sphere centre x << 16 | y */
  SEC_SPHERE_Z = 0x4,   /* centre z << 16 | kind (0xE000) | radius (0x1FFF) */
  SEC_ORIGIN = 0x8,     /* geometry origin x << 16 | y */
  SEC_ORIGIN_Z = 0xC,   /* origin z << 16 | first polygon's flag index */
  SEC_LOW = 0x10,       /* low-poly counts: polygons, colours, vertices */
  SEC_HIGH = 0x14,      /* high-poly counts; top byte: the low-poly size */
  SEC_ANIMS = 0x18,     /* four animation indices, 0xFF none */
  SEC_DATA = 0x1C,      /* low-poly data, then high-poly data */
};
/* SEC_SPHERE_Z kinds */
#define SEC_NO_LOW 0x2000u
#define SEC_NO_HIGH 0x4000u
#define SEC_ALWAYS_LOW 0x8000u

/* The OT slots hold the last primitive (+0) and the first (+4) of a chain;
 * a new one goes on the end. */
static inline void OtAppend(u32 slot, u32 prim) {
  u32 tail = AT32(slot);
  AT32(slot) = prim;
  if (tail) {
    u32 t = MIPS_KUSEG(tail);
    AT16(t) = (u16)prim;
    AT8(t + 2) = (u8)(prim >> 16);
  } else {
    AT32(slot + 4) = prim;
  }
}

/* native_draw=1 (decisions D82, native_draw.h): the primitive just built at
 * fp goes into the slot as the vertices PsyCross would have made of it. */
#define ND_OT(kind, slot, fp) (g_nd.on ? nd_##kind(slot, fp) : OtAppend(slot, fp))

/* The asm's screen clip flags, below a vertex's SXY shifted left 5. */
static inline u32 ClipLowFlags(u32 sxy, u32 right) {
  u32 f = sxy << 5;
  if ((s32)(sxy - 0x10000u) <= 0)
    f += 1; /* above */
  if ((s32)(sxy - 0x1000000u) >= 0)
    f += 2; /* below */
  if (sxy & 0xFE00)
    f += right; /* x outside 0..511 */
  return f;
}

/* ===================================================================== */
/* 1. Sector culling and geometry animations                              */
/* ===================================================================== */

/* An animation record: the current frame (u8 at +2), the frame size (u16
 * at +6), the frames' offset (+8) and a table of 8-byte frame pairs (+0xC:
 * blend at +4, frame a at +5, frame b at +6). */
typedef struct {
  u32 a, b, size, blend;
} AnimFrames;

static inline AnimFrames AnimCurrent(u32 list_field, u32 index) {
  AnimFrames f;
  u32 list = MIPS_KUSEG(AT32(ADDR(g_EnvironmentAnimations) + list_field));
  u32 rec = MIPS_KUSEG(AT32(list + index * 4));
  u32 pair = rec + 0xC + AT8(rec + 2) * 8;
  u32 data = rec + AT32(rec + 8);
  f.blend = AT8(pair + 4);
  f.size = AT16(rec + 6);
  f.a = data + AT8(pair + 5) * f.size;
  f.b = data + AT8(pair + 6) * f.size;
  return f;
}

static void AnimCopy(u32 src, u32 size, u32 dst) {
  u32 end = src + size;
  do {
    AT32(dst) = AT32(src);
    src += 4;
    dst += 4;
  } while (src != end);
}

/* Packed vertices (11:11:10), blended between two frames with INTPL. The
 * asm loads a word past each frame's end, and the IR registers keep it. */
static void AnimBlendVertices(const AnimFrames *f, u32 dst) {
  u32 a = f->a, b = f->b, end = f->a + f->size + 4, wa, wb;
  u32 fc;
  wa = AT32(a);
  a += 4;
  wb = AT32(b);
  b += 4;
  {
    /* native but for the last three steps (three INTPL refill the colour
     * FIFO); IR1-3 then get the vertex the last native step moved there.
     * fast_render=3: every step, and the far colour the last one took */
    const int ir0 = (s16)(f->blend << 4);
    const u32 code = 0;
    fc = wb; /* (a frame of no vertices: the game has none) */
    while (end != a) {
      NgteCol o;
      fc = wb;
      o = ngte_intpl(wa >> 21, (wa >> 10) & 0x7FF, wa & 0x3FF, ir0, wb >> 21, (wb >> 10) & 0x7FF, wb & 0x3FF,
                     code);
      wa = AT32(a);
      wb = AT32(b);
      dst += 4;
      a += 4;
      b += 4;
      AT32(dst - 4) = ((u32)o.mac1 << 21) + ((u32)o.mac2 << 10) + (u32)o.mac3;
    }
  }
  CTC2(fc >> 21, C_RFC);
  CTC2((fc >> 10) & 0x7FF, C_GFC);
  CTC2(fc & 0x3FF, C_BFC);
}

/* Colours with a step (the top byte, a word count) to the next one written. */
static void AnimCopyColours(u32 src, u32 size, u32 dst) {
  u32 end = src + size;
  do {
    u32 w = AT32(src);
    src += 4;
    dst += (w >> 22) & 0x3FC;
    AT32(dst) = w & 0xFFFFFF;
  } while (src != end);
}

static inline void LoadFarColour(u32 w) {
  CTC2((w << 4) & 0xFF0, C_RFC);
  CTC2((w >> 4) & 0xFF0, C_GFC);
  CTC2((w >> 12) & 0xFF0, C_BFC);
}

static void AnimBlendColours(const AnimFrames *f, u32 dst) {
  u32 a = f->a, b = f->b, end = f->a + f->size, wa, wb;
  u32 fc;
  wa = AT32(a);
  wb = AT32(b);
  {
    /* native but for the last three DPCS (fast_render=3: all of them, and
     * the far colour the last one took) */
    const int ir0 = (s16)(f->blend << 4);
    fc = wb; /* (no colours: the game has none) */
    while (end != a) {
      const u32 step = (wa >> 22) & 0x3FC;
      fc = wb;
      const u32 rgb = ngte_dpcs(wa & 0xFFFFFF, ir0, (wb << 4) & 0xFF0, (wb >> 4) & 0xFF0, (wb >> 12) & 0xFF0).rgb2;
      wa = AT32(a + 4);
      wb = AT32(b + 4);
      a += 4;
      b += 4;
      dst += step;
      AT32(dst) = rgb;
    }
  }
  LoadFarColour(fc);
}

/* High-poly colours: a near and a far colour per step, into the two tables. */
static void AnimCopyColourPairs(u32 src, u32 size, u32 sec) {
  u32 end = src + size, counts = AT32(sec + SEC_HIGH), near, far;
  near = sec + SEC_DATA + ((counts >> 22) & 0x3FC) + ((counts << 2) & 0x3FC);
  far = near + ((counts >> 6) & 0x3FC);
  do {
    u32 w0 = AT32(src), w1 = AT32(src + 4), step;
    src += 8;
    step = (w0 >> 22) & 0x3FC;
    near += step;
    far += step;
    AT32(near) = w0 & 0xFFFFFF;
    AT32(far) = w1;
  } while (src != end);
}

static void AnimBlendColourPairs(const AnimFrames *f, u32 sec) {
  u32 a = f->a, b = f->b, end, counts, near, far, w0, w1;
  u32 fc;
  end = f->a + f->size;
  counts = AT32(sec + SEC_HIGH);
  near = sec + SEC_DATA + ((counts >> 22) & 0x3FC);
  w0 = AT32(a);
  near += (counts << 2) & 0x3FC;
  w1 = AT32(b);
  far = near + ((counts >> 6) & 0x3FC);
  {
    /* native but for the last two steps (four DPCS; fast_render=3: all of
     * them, and the far colour the last one took) */
    const int ir0 = (s16)(f->blend << 4);
    fc = w1; /* (no colours: the game has none) */
    while (a != end) {
      const u32 step = (w0 >> 22) & 0x3FC;
      u32 rgb = ngte_dpcs(w0 & 0xFFFFFF, ir0, (w1 << 4) & 0xFF0, (w1 >> 4) & 0xFF0, (w1 >> 12) & 0xFF0).rgb2;
      w0 = AT32(a + 4);
      w1 = AT32(b + 4);
      near += step;
      AT32(near) = rgb;
      fc = w1;
      rgb = ngte_dpcs(w0, ir0, (w1 << 4) & 0xFF0, (w1 >> 4) & 0xFF0, (w1 >> 12) & 0xFF0).rgb2;
      a += 8;
      b += 8;
      w0 = AT32(a);
      w1 = AT32(b);
      far += step;
      AT32(far) = rgb;
    }
  }
  LoadFarColour(fc);
}

/* g_EnvironmentAnimations' lists for the four kinds a sector can name. */
enum { ANIM_LOW_POLY = 0x14, ANIM_LOW_COLOUR = 0x1C, ANIM_HIGH_POLY = 0x24, ANIM_HIGH_COLOUR = 0x2C };

static void SectorAnimate(u32 sec, u32 anims) {
  AnimFrames f;
  if ((s32)(anims << 24) >= 0) {
    AT8(sec + SEC_ANIMS) = 0xFF;
    f = AnimCurrent(ANIM_LOW_POLY, anims & 0xFF);
    if ((s32)f.blend > 0)
      AnimBlendVertices(&f, sec + SEC_DATA);
    else
      AnimCopy(f.a, f.size, sec + SEC_DATA);
  }
  if ((s32)(anims << 16) >= 0) {
    u32 dst;
    AT8(sec + SEC_ANIMS + 1) = 0xFF;
    f = AnimCurrent(ANIM_LOW_COLOUR, (anims >> 8) & 0xFF);
    dst = sec + SEC_DATA + AT8(sec + SEC_LOW) * 4;
    if ((s32)f.blend > 0)
      AnimBlendColours(&f, dst);
    else
      AnimCopyColours(f.a, f.size, dst);
  }
  if ((s32)(anims << 8) >= 0) {
    u32 dst;
    AT8(sec + SEC_ANIMS + 2) = 0xFF;
    f = AnimCurrent(ANIM_HIGH_POLY, (anims >> 16) & 0xFF);
    dst = sec + SEC_DATA + AT8(sec + SEC_HIGH + 3) * 4;
    if ((s32)f.blend > 0)
      AnimBlendVertices(&f, dst);
    else
      AnimCopy(f.a, f.size, dst);
  }
  if ((s32)anims >= 0) {
    AT8(sec + SEC_ANIMS + 3) = 0xFF;
    f = AnimCurrent(ANIM_HIGH_COLOUR, anims >> 24);
    if ((s32)f.blend > 0)
      AnimBlendColourPairs(&f, sec);
    else
      AnimCopyColourPairs(f.a, f.size, sec);
  }
}

/* The camera, in the units the passes use */
typedef struct {
  s32 x, y, z; /* g_Camera's position >> 4 */
} CamPos;

/* The last culling MVMVA, until it goes to the register file: its inputs as
 * moved into IR3, IR1, IR2, and whether the code read IR2 after it (MFC2 of
 * an IR register rewrites its high half). */
typedef struct {
  u32 ir3, ir1, ir2;
  int read_ir2, pending;
} CullMvmva;

static void CullFlush(CullMvmva *m) {
  (void)m; /* fast_render=3: nothing to replay */
}

#if RENDER_PRES
/* The presenter build (stage 7d, D123; render_ctx_names.h). The game's draw
 * applies a visible sector's pending animations into the level's data
 * (SectorAnimate) and marks them done in the sector's header (SEC_ANIMS):
 * a write to data the game shares. The presenter takes the four bytes from
 * its own copy instead (g_pres_sec_anims, by sector), and animates a copy
 * of the sector in its area (pres_sector_copy), which the sector
 * lists then point at; the copy's bytes go back to its own. */
extern u32 g_pres_sec_anims[];
void pres_sectors_reset(void);
u32 pres_sector_copy(u32 sec);
u32 pres_sector_room(u32 sec);
void pres_draw_pool(const uint32_t **w, uint32_t *cap); /* pres_draw.h */
#define SEC_ANIMS_OF(sec, seen) g_pres_sec_anims[(seen) - ADDR(D_800771C8)]
#else
#define SEC_ANIMS_OF(sec, seen) AT32((sec) + SEC_ANIMS)
#endif

/* Longer draw distance (lod.c): some land has only a low-poly model, and its
 * faces keep the original's distance (the fill rule, #354, terrain_fill.h).
 * fill is NULL at 1x and nothing here changes. low_sector is beside the
 * low-poly list: its sectors' numbers, and LOW_ONLY_FILL where the sector is
 * there for those faces alone. */
#define LOW_ONLY_FILL 0x100u
enum { LOW_SECTORS = TF_SECTORS + 1 };

/* terrain_gpu=1 (#357, docs/terrain-gpu.md section 4): the GPU draws a sector's
 * opaque faces from the level's buffers (terrain_mesh.c), and the ones near
 * the camera cut up as here (#359). gpu is this draw's packet, or NULL: everything here
 * then goes as it always did. SectorLists decides which sectors may go, in
 * low_sector and in high_sector, beside the high-poly list; the two passes
 * put each in the packet where they would have drawn it, and leave out just
 * those faces. A sector stays the CPU's when its faces aren't those the
 * buffers were built from, or when the packet has no room for its near ones. One the game animates goes with
 * its vertices and colours as this frame has them (#358). The in-between
 * frame claims its own the same way, on the presenter's thread. */
#define LOW_GPU 0x200u
/* where the corners of the terrain the CPU still draws come from
 * (psx_vcache.h) */
#if RENDER_PRES
#define NOTES(gpu) ((gpu) ? g_pres_vc_note : NULL)
#define GPU_STAT(field) ((void)g_pres_terrain_stats.field++)
#define GPU_ON(gpu) ((gpu) != NULL)
#define terrain_claim pres_terrain_claim
#define terrain_sector_moved pres_terrain_sector_moved
#define terrain_frame_end pres_terrain_frame_end
#define psx_vc_notes_begin pres_vc_notes_begin
#define psx_vc_notes_end pres_vc_notes_end
#else
#define NOTES(gpu) ((gpu) ? g_vc_note : NULL)
#define GPU_STAT(field) ((void)g_terrain_stats.field++)
#define GPU_ON(gpu) (g_terrain_gpu == 1) /* (a draw without a packet moves the level's sectors too) */
#endif
#define HIGH_GPU 0x200u
#define HIGH_SKIP 0x400u /* nobody looks at its faces' flags */
enum { HIGH_SECTORS = 0x200 / 4 };

/* The block of memory sec lies in: the arena, or the presenter's copies of
 * the sectors it animates. */
static TerrainLevel GpuLevel(u32 sec) {
  const u32 env = ADDR(g_Environment);
  TerrainLevel lv;
  lv.mem = (const u8 *)g_psx_arena_base;
  lv.addr = ADDR(lv.mem);
  lv.size = PSX_MEM_SIZE;
#if RENDER_PRES
  if (pres_sector_room(sec)) {
    lv.mem = HPTR(const u8, sec);
    lv.addr = sec;
    lv.size = pres_sector_room(sec);
  }
#else
  (void)sec;
#endif
  lv.sectors = AT32(env + 0x0);
  lv.count = AT32(env + 0x4);
  lv.tiles = AT32(env + 0x20); /* m_TextureCount */
  lv.hq = AT32(env + 0x1C);    /* m_HQTexturePointer */
  return lv;
}

/* After the sector's animations, so that its data is this frame's:
 * may the GPU draw its low-poly faces, and its high-poly ones? low, high: its
 * places in the two lists, or -1. */
static void GpuSector(TerrainPacket *gpu, u32 num, u32 depth, u32 data, u16 *low, u16 *high) {
  const TerrainLevel lv = GpuLevel(data);
  uint32_t reach;
  if (low && terrain_claim(gpu, &lv, data, num, 1, (s32)depth, &reach) == TERRAIN_CLAIMED)
    *low |= LOW_GPU;
  /* the flags (whole, 2x2, 4x4) are for the edges of the faces cut up on the
   * CPU beside it: in a level with semi-transparent ones they have to be the
   * game's. Elsewhere only a sector the packet has no room for reads them,
   * and "whole" then closes every edge. */
  if (high && terrain_claim(gpu, &lv, data, num, 0, (s32)depth, &reach) == TERRAIN_CLAIMED)
    *high |= HIGH_GPU | ((s32)(depth - reach) >= TERRAIN_NEAR_DEPTH || !gpu->mesh->n.hp_semi ? HIGH_SKIP : 0);
}

static void SectorLists(s32 group, const CamPos *cam, u16 *low_sector, u16 *high_sector, TerrainPacket *gpu) {
  const u32 env = ADDR(g_Environment);
  const TerrainFill *const fill = port_terrain_fill();
  const u32 lod = PORT_LOD_ENV(AT32(env + 0x24)) >> 4; /* m_LodDistance */
  const u32 lod1 = AT32(env + 0x24) >> 4;              /* the original's */
  const u32 sectors = AT32(env + 0x0);                    /* m_SectorPointer */
  u32 low = LIST_LOW, high = LIST_HIGH;
  u32 i = 0, n4 = AT32(env + 0x4) << 2; /* m_SectorCount */
  const u8 *group_list = 0;
  int s;
  const NgteMat view = ngte_rot_get(); /* EnvDraw's view matrix, no translation */
  CullMvmva mv = {0, 0, 0, 0, 0};

  for (s = 0; s < 0x100; s += 4)
    AT32(ADDR(D_800771C8) + s) = 0;
#if RENDER_PRES
  pres_sectors_reset();
#endif
  if (group >= 0)
    group_list = HPTR(const u8, AT32(MIPS_KUSEG(AT32(env + 0x8)) + (u32)group * 4));

  for (;;) {
    u32 raw, sec, w0, w1, kind, r, ra, rb, rc, rd, depth, sx, sy, v, anims, entry, seen, mask;
    u16 *gpu_low = NULL, *gpu_high = NULL;
    u32 data; /* where its data is, for the GPU's */
#if RENDER_PRES
    const u32 low_at = low, high_at = high; /* the list slots this sector may take */
#endif
    if (group >= 0) {
      u32 idx = *group_list++;
      if (idx == 0xFF)
        break;
      raw = AT32(MIPS_KUSEG(sectors + idx * 4));
      seen = ADDR(D_800771C8) + idx;
    } else {
      if (i == n4)
        break;
      raw = AT32(MIPS_KUSEG(sectors + i));
      seen = ADDR(D_800771C8) + (i >> 2);
      i += 4;
    }
    sec = MIPS_KUSEG(raw);
    data = raw;
    w0 = AT32(sec + SEC_SPHERE);
    w1 = AT32(sec + SEC_SPHERE_Z);
    entry = raw | 1; /* "clip against the screen" */
    {
      NgteVec o;
      mv.ir3 = (w0 >> 16) - (u32)cam->x;
      mv.ir1 = (u32)cam->y - (w0 & 0xFFFF);
      mv.ir2 = (u32)cam->z - (w1 >> 16);
      mv.read_ir2 = 0;
      mv.pending = 1;
      o = ngte_mvmva(&view, 0, 0, 0, (s16)mv.ir1, (s16)mv.ir2, (s16)mv.ir3);
      depth = (u32)o.ir3;
      sx = (u32)o.ir1;
      sy = (u32)o.ir2;
    }
    kind = w1 & 0xE000;
    r = w1 & 0x1FFF;
    ra = (r >> 1) + (r >> 2) + (r >> 5);
    rb = (r >> 1) + (r >> 4) + (r >> 5);
    if ((s32)(depth + r) <= 0)
      continue; /* behind the camera */
    if ((s32)sx < 0)
      sx = -sx;
    v = depth + rb;
    if ((s32)(((sx - ra) << 2) - (v + (v << 1))) >= 0)
      continue; /* off the side */
    rc = r - (r >> 3);
    rd = (r >> 1) - (r >> 4);
    mv.read_ir2 = 1;
    v = depth + rd;
    if ((s32)sy < 0)
      sy = -sy;
    if ((s32)(((sy - rc) << 5) - (v + (v << 4))) >= 0)
      continue; /* off the top or bottom */
    anims = SEC_ANIMS_OF(sec, seen);
    if ((s32)(depth - r) > 0) {
      v = depth - rb;
      if ((s32)(((sx + ra) << 2) - (v + (v << 1))) < 0) {
        v = depth - rd;
        if ((s32)(((sy + rc) << 5) - (v + (v << 4))) < 0)
          entry ^= 1; /* wholly inside the view */
      }
    }

    mask = 0xFFFFFFFFu; /* which animations to skip: low halves, high halves */
    AT8(seen) = 0xFF;
    if (!(kind & SEC_NO_LOW)) {
      /* the asm stores the entry before it tests the distance */
      AT32(low) = entry;
      int far = (kind & SEC_ALWAYS_LOW) || (s32)(lod - (depth + r + 0x100)) < 0;
      if (fill) {
        const u32 num = seen - ADDR(D_800771C8), at = (low - LIST_LOW) >> 2;
        if (at < LOW_SECTORS)
          low_sector[at] = (u16)(num | (far ? 0 : LOW_ONLY_FILL));
        far = far || (tf_sector(fill, num) && (s32)(lod1 - (depth + r + 0x100)) < 0);
      }
      if (gpu && far) {
        const u32 num = seen - ADDR(D_800771C8), at = (low - LIST_LOW) >> 2;
        if (at < LOW_SECTORS) {
          gpu_low = &low_sector[at];
          if (!fill)
            *gpu_low = (u16)num;
        }
      }
      if (far) {
        low += 4;
        mask <<= 16;
      }
    }
    if (!(kind & SEC_NO_HIGH)) {
      u32 near_edge = depth - r;
      if ((s32)(lod - near_edge) > 0) {
        mask &= 0xFFFF;
        if ((s32)(near_edge - 0x100) < 0)
          entry += 2; /* close: subdivide */
        if (!PORT_LOD_NEAR_FULL(high)) {
          if (gpu) {
            const u32 at = (high - LIST_HIGH) >> 2;
            if (at < HIGH_SECTORS) {
              gpu_high = &high_sector[at];
              *gpu_high = (u16)(seen - ADDR(D_800771C8));
            }
          }
          AT32(high) = entry;
          high += 4;
        }
      }
    }
    anims |= mask;
    if (anims != 0xFFFFFFFFu) {
      CullFlush(&mv);
#if RENDER_PRES
      {
        const u32 copy = pres_sector_copy(sec);
        if (copy) { /* else (no room) the sector as it is, counted */
          if (!(kind & SEC_NO_LOW))
            AT32(low_at) = copy | (AT32(low_at) & 3u);
          if (high != high_at)
            AT32(high_at) = copy | (AT32(high_at) & 3u);
          AT32(copy + SEC_ANIMS) = SEC_ANIMS_OF(sec, seen);
          SectorAnimate(copy, anims);
          SEC_ANIMS_OF(sec, seen) = AT32(copy + SEC_ANIMS);
          data = copy;
        } else { /* the logic draw may be writing it at this moment */
          gpu_low = gpu_high = NULL;
        }
      }
#else
      SectorAnimate(sec, anims);
#endif
      if (GPU_ON(gpu))
        terrain_sector_moved(seen - ADDR(D_800771C8), anims);
    }
    if (gpu_low || gpu_high)
      GpuSector(gpu, seen - ADDR(D_800771C8), depth, data, gpu_low, gpu_high);
  }
  CullFlush(&mv);
  PORT_LOD_ENV_LISTS(high);
  AT32(low) = 0;
  AT32(high) = 0;
}

/* ===================================================================== */
/* 2. The low-poly pass: untextured quads and triangles                   */
/* ===================================================================== */

/* A low-poly vertex (z 11 bits, x 11, y 10, relative to the sector's
 * origin) into V0. */
static inline u32 LowVZ(u32 w, u32 oz) { return (w >> 21) + oz; }
static inline u32 LowVXY(u32 w, u32 ox, u32 oy) {
  return ox - ((w >> 10) & 0x7FF) + ((oy - (w & 0x3FF)) << 16);
}

/* A face the CPU draws whole beside the GPU's (NOTES): its corners in its
 * record's order */
static void NoteLow(VcNotes *note, const u32 *r, u32 sec, u32 w0, int n, u32 ox, u32 oy, u32 oz) {
  struct VcNote *const f = psx_vc_note_face(note, r + 3);
  int k;
  for (k = 0; f && k < n; k++) {
    const u32 w = AT32(sec + SEC_DATA + ((w0 >> (24 - 6 * k)) & 0xFC));
    f->vxy[k] = LowVXY(w, ox, oy);
    f->vz[k] = (s16)LowVZ(w, oz);
  }
}

/* The 3-word primitive that sets a semi-transparent polygon's blend mode
 * (the tpage bits from the polygon's colour word), before the polygon. */
static inline u32 EmitBlendMode(u32 fp, u32 slot, u32 w1) {
  AT32(fp) = 0x2000000;
  AT32(fp + 8) = 0;
  AT16(fp + 4) = (u16)(((w1 << 5) & 0x7F) | 0x600);
  AT16(fp + 6) = 0xE100;
  ND_OT(e1, slot, fp);
  return fp + 0xC;
}

/* A sector listed for its marked faces alone (#368): those faces' numbers,
 * and the vertices they name (used, a bit each), so that nothing else in it
 * is transformed or looked at. Not the GPU's (claimed: its opaque ones).
 * Returns how many. */
static u32 MarkedFaces(const u32 mark[8], u32 face0, int claimed, u8 pick[255], u32 used[2]) {
  u32 n = 0, k, m;
  used[0] = used[1] = 0;
  for (k = 0; k < 8; k++)
    for (m = mark[k]; m; m &= m - 1) {
      const u32 f = k * 32 + (u32)__builtin_ctz(m), w0 = AT32(face0 + f * 8);
      int c;
      if (claimed && !(AT32(face0 + f * 8 + 4) & 4))
        continue;
      for (c = 8 + 6 * TF_MUTANT(TF_MUT_VERTEX); c <= 26; c += 6)
        used[w0 >> (c + 5) & 1] |= 1u << (w0 >> c & 31);
      pick[n++] = (u8)f;
    }
  if (TF_MUTANT(TF_MUT_ALL))
    used[0] = used[1] = ~0u;
  return n;
}

/* Vertex w into the scratchpad at scr: SXY, or clipping SXY << 5 | flags, and
 * SZ. Returns the flags, or ~0 without. */
static inline u32 LowVertex(const NgteProj *P, u32 w, u32 ox, u32 oy, u32 oz, u32 clip, u32 scr) {
  const NgteRtp t = ngte_rtps_w(P, LowVXY(w, ox, oy), LowVZ(w, oz));
  const u32 f = clip ? ClipLowFlags(t.sxy, 4) : t.sxy;
  AT32(scr + 4) = t.sz3;
  AT32(scr) = f;
  return f;
}

/* Low-poly polygon (8 bytes): word 0 the four vertices (6 bits each, x8 in
 * the scratchpad), double-sided (0x80) and a depth bias (0x1F); word 1 the
 * four colours (6 bits each, x4), an OT bias (0xF8), semi-transparent (4)
 * and its blend mode (3). Quads are POLY_G4, triangles POLY_G3. */
static u32 DrawLowSectors(u32 fp, u32 ot, const CamPos *cam, const u16 *low_sector, TerrainPacket *gpu) {
  const u32 env = ADDR(g_Environment);
  const u32 cull = AT32(env + 0x28) >> 7; /* m_CullingDistance */
  const u32 lod = (PORT_LOD_ENV(AT32(env + 0x24)) >> 7) - 0x20;
  const u32 lod1 = (AT32(env + 0x24) >> 7) - 0x20; /* the original's */
  const TerrainFill *const fill = port_terrain_fill();
  VcNotes *const note = NOTES(gpu);
  u32 list = LIST_LOW;
  const NgteProj P = s_proj;
  NgteSync sync;
  ngte_sync_init(&sync);
  TF_ADD(draws, 1);

  for (;;) {
    u32 entry, clip, sec, w, oz, ox, oy, counts, nv, all, cols, face0, faces, k;
    u32 num = 0; /* the sector's number, when it has faces that stay (#354) */
    u32 mark[8], used[2]; /* and its marks; only: the vertices they name, */
    u8 pick[255];         /* and their faces */
    int filled = 0, only = 0, claimed = 0; /* claimed: its opaque faces are the GPU's */
    const u32 at = (list - LIST_LOW) >> 2;
    entry = AT32(list);
    list += 4;
    if (PORT_LOD_ENV_FULL(fp, 0))
      entry = 0;
    if (!entry)
      break;
    if (fill && at < LOW_SECTORS) {
      num = low_sector[at];
      only = (num & LOW_ONLY_FILL) != 0;
      num &= 0xFF;
      filled = tf_sector(fill, num);
    }
    if (gpu && at < LOW_SECTORS && (low_sector[at] & LOW_GPU) && gpu->nlp < TERRAIN_SECTORS) {
      const u32 s = low_sector[at] & 0xFF;
      gpu->lp_only[gpu->nlp] = only != 0;
      gpu->lp[gpu->nlp++] = (u8)s;
      if (!gpu->mesh->m.sec[s].lp_semi.count) {
        GPU_STAT(whole);
        continue;
      }
      claimed = 1;
    }
    clip = entry & 1;
    sec = MIPS_KUSEG(entry ^ clip);
    w = AT32(sec + SEC_ORIGIN);
    oz = (w >> 16) - (u32)cam->x;
    ox = (u32)cam->y - (w & 0xFFFF);
    oy = (u32)cam->z - AT16(sec + SEC_ORIGIN_Z + 2);
    counts = AT32(sec + SEC_LOW);

    nv = counts & 0xFF;
    faces = counts >> 16 & 0xFF;
    cols = sec + SEC_DATA + nv * 4;
    face0 = cols + ((counts >> 6) & 0x3FC);
    if (filled)
      tf_row(fill, num, faces, mark);

    /* Transform the vertices into the scratchpad, 8 bytes each: SXY (or,
     * clipping, SXY << 5 | flags) and SZ. Vertex k is the word at
     * SEC_DATA + 4k. */
    all = ~0u;
    TF_ADD(sectors, 1), TF_ADD(only_sectors, only);
    if (only) {
      faces = MarkedFaces(mark, face0, claimed, pick, used);
      TF_ADD(faces, faces), TF_ADD(only_faces, faces);
      for (k = 0; k < 2; k++)
        for (w = used[k]; w; w &= w - 1) {
          const u32 v = k * 32 + (u32)__builtin_ctz(w);
          all &= LowVertex(&P, AT32(sec + SEC_DATA + v * 4), ox, oy, oz, clip, SCRATCH_BASE + v * 8);
          TF_ADD(verts, 1), TF_ADD(only_verts, 1);
        }
    } else {
      for (k = 0; k < nv; k++)
        all &= LowVertex(&P, AT32(sec + SEC_DATA + k * 4), ox, oy, oz, clip, SCRATCH_BASE + k * 8);
      TF_ADD(verts, nv);
    }
    if (clip && (all & 0xF))
      continue;

    for (k = 0; k < faces; k++) {
      const u32 poly = face0 + (only ? pick[k] : k) * 8;
      const u32 w0 = AT32(poly), w1 = AT32(poly + 4);
      const u32 p0 = SC((w0 >> 23) & 0x1F8), p1 = SC((w0 >> 17) & 0x1F8);
      const u32 i2 = (w0 >> 11) & 0x1F8, i3 = (w0 >> 5) & 0x1F8;
      const u32 two_sided = w0 & 0x80, bias8 = (w0 & 0x1F) << 3;
      u32 xy0, xy1, xy2, z0, z1, z2, depth, fade, c0, slot, code;
      u32 near = lod;
      TF_ADD(faces, !only);
      if (claimed && !(w1 & 4))
        continue;
      if (only ? !TF_MUTANT(TF_MUT_NEAR) : filled && (mark[k >> 5] >> (k & 31) & 1) && !TF_MUTANT(TF_MUT_BOTH))
        near = lod1; /* nothing stands in for this face */
      xy0 = AT32(p0);
      xy1 = AT32(p1);
      xy2 = AT32(SC(i2));
      if (i2 != i3) {
        /* a quad */
        u32 xy3 = AT32(SC(i3)), z3, zsum, area, back = 0;
        if (clip) {
          if ((s32)(xy0 & xy1 & xy2 & xy3 & 0xF) > 0)
            continue;
          xy0 = (u32)((s32)xy0 >> 5);
          xy1 = (u32)((s32)xy1 >> 5);
          xy2 = (u32)((s32)xy2 >> 5);
          xy3 = (u32)((s32)xy3 >> 5);
        }
        {
          s32 a2 = 0;
          ngte_sxy(&sync, xy0, xy1, xy2);
          area = (u32)ngte_nclip_s(&sync);
          ngte_sxy0(&sync, xy3);
          if ((s32)area <= 0) {
            a2 = ngte_nclip_s(&sync);
            back = !two_sided;
          }
          z0 = AT32(p0 + 4);
          z1 = AT32(p1 + 4);
          z2 = AT32(SC(i2) + 4);
          z3 = AT32(SC(i3) + 4);
          zsum = z0 + z1 + z2 + z3;
          depth = zsum >> 5;
          if ((s32)(depth - cull) >= 0)
            continue;
          if (back && a2 >= 0)
            continue;
        }
        fade = bias8 + depth - near;
        if ((s32)fade < 0) {
          u32 d;
          if ((s32)(fade + 0x20) <= 0)
            continue;
          d = (near - bias8) << 3;
          if ((s32)((z0 - d) & (z1 - d) & (z2 - d) & (z3 - d)) < 0)
            continue;
        }
        c0 = AT32(cols + ((w1 >> 24) & 0xFC));
        {
          u32 c1 = AT32(cols + ((w1 >> 18) & 0xFC));
          u32 c2 = AT32(cols + ((w1 >> 12) & 0xFC));
          u32 c3 = AT32(cols + ((w1 >> 6) & 0xFC));
          slot = ot + (((depth + (w1 & 0xF8)) + 0x40) << 3);
          TF_ADD(prims, 1), TF_ADD(only_prims, only);
          code = 0x38000000;
          if (w1 & 4) {
            code += 0x2000000;
            fp = EmitBlendMode(fp, slot, w1);
          }
          {
            u32 *r = nd_open(4);
            if (r) { /* D86: the record from the values, the stores skipped */
              if (note)
                NoteLow(note, r, sec, w0, 4, ox, oy, oz);
              nd_mk_g4(r, c0 + code, xy0, c1, xy1, c2, xy2, c3, xy3);
              nd_put(r, slot, fp);
              fp += 0x24;
              continue;
            }
          }
          AT32(fp) = 0x8000000;
          AT32(fp + 0x4) = c0 + code;
          AT32(fp + 0x8) = xy0;
          AT32(fp + 0xC) = c1;
          AT32(fp + 0x10) = xy1;
          AT32(fp + 0x14) = c2;
          AT32(fp + 0x18) = xy2;
          AT32(fp + 0x1C) = c3;
          AT32(fp + 0x20) = xy3;
          ND_OT(g4, slot, fp);
          fp += 0x24;
        }
      } else {
        /* a triangle */
        u32 area;
        if (clip) {
          if ((s32)(xy0 & xy1 & xy2 & 0x1F) > 0)
            continue;
          xy0 = (u32)((s32)xy0 >> 5);
          xy1 = (u32)((s32)xy1 >> 5);
          xy2 = (u32)((s32)xy2 >> 5);
        }
        ngte_sxy(&sync, xy0, xy1, xy2);
        area = (u32)ngte_nclip_s(&sync) + (two_sided << 23);
        z0 = AT32(p0 + 4);
        z1 = AT32(p1 + 4);
        if ((s32)area <= 0)
          continue;
        z2 = AT32(SC(i2) + 4);
        depth = (z0 + z1 + z2 + z2) >> 5;
        if ((s32)(depth - cull) >= 0)
          continue;
        c0 = AT32(cols + ((w1 >> 24) & 0xFC));
        fade = bias8 + depth - near;
        if ((s32)fade < 0) {
          u32 d;
          if ((s32)(fade + 0x20) <= 0)
            continue;
          d = (near - bias8) << 3;
          if ((s32)((z0 - d) & (z1 - d) & (z2 - d)) < 0)
            continue;
        }
        {
          u32 c1 = AT32(cols + ((w1 >> 18) & 0xFC));
          u32 c2 = AT32(cols + ((w1 >> 12) & 0xFC));
          slot = ot + (((depth + (w1 & 0xF8)) + 0x40) << 3);
          TF_ADD(prims, 1), TF_ADD(only_prims, only);
          code = 0x30000000;
          if (w1 & 4) {
            code += 0x2000000;
            fp = EmitBlendMode(fp, slot, w1);
          }
          {
            u32 *r = nd_open(3);
            if (r) {
              if (note)
                NoteLow(note, r, sec, w0, 3, ox, oy, oz);
              nd_mk_g3(r, c0 + code, xy0, c1, xy1, c2, xy2);
              nd_put(r, slot, fp);
              fp += 0x1C;
              continue;
            }
          }
          AT32(fp) = 0x6000000;
          AT32(fp + 0x4) = c0 + code;
          AT32(fp + 0x8) = xy0;
          AT32(fp + 0xC) = c1;
          AT32(fp + 0x10) = xy1;
          AT32(fp + 0x14) = c2;
          AT32(fp + 0x18) = xy2;
          ND_OT(g3, slot, fp);
          fp += 0x1C;
        }
      }
    }
  }
  ngte_flush(&sync);
  return fp;
}

/* ===================================================================== */
/* 3. The high-poly pass: textured quads and triangles                    */
/* ===================================================================== */

/* A high-poly vertex (z, x 11 bits x4, y 10 bits x4, relative to the
 * sector's origin x4, which the GTE's background colour holds). */
static inline u32 HighVertexZ(u32 w, u32 ox) { return ((w >> 19) & 0x1FFC) + ox; }
static inline u32 HighVertexXY(u32 w, u32 oy, u32 oz) {
  u32 x = oy - ((w >> 8) & 0x1FFC);
  u32 y = oz - ((w << 2) & 0xFFC);
  return x + (y << 16);
}
/* NoteLow's for a high-poly face: a quad's record has corners 0, 1, 3, 2 */
static void NoteHigh(VcNotes *note, const u32 *r, u32 sec, u32 counts, u32 w0, int n, u32 ox, u32 oy, u32 oz) {
  const u32 vbase = sec + SEC_DATA + ((counts >> 22) & 0x3FC);
  struct VcNote *const f = psx_vc_note_face(note, r + 3);
  int k;
  for (k = 0; f && k < n; k++) {
    const int c = n == 4 && k > 1 ? 5 - k : k;
    const u32 w = AT32(vbase + (w0 >> (24 - 8 * c) & 0xFF) * 4);
    f->vxy[k] = HighVertexXY(w, oy, oz);
    f->vz[k] = (s16)HighVertexZ(w, ox);
  }
}

/* A vertex's colour faded from its near colour to its far one: F is 0x1000
 * at full near colour (DPCS: far + (near - far) * F). */
static inline u32 FadeColourN(NgteSync *s, u32 near_addr, u32 far_addr, u32 f) {
  u32 near = AT32(near_addr), far, rfc, gfc, bfc;
  if ((s32)(f - 0x1000) >= 0)
    return near;
  far = AT32(far_addr);
  if ((s32)f <= 0)
    return far;
  rfc = (near << 4) & 0xFF0;
  gfc = (near >> 4) & 0xFF0;
  bfc = near >> 12;
  ngte_dpcs_rec(s, far, f, rfc, gfc, bfc);
  return ngte_dpcs(far, (s16)f, (s32)rfc, (s32)gfc, (s32)bfc).rgb2;
}
#define FadeColour(n, f, z) FadeColourN(&sync, n, f, z)

/* The two subdivision lists the high-poly pass fills: a sector's address
 * >> 2 (positive), then its polygons' addresses | 1 (a vertex's projection
 * overflowed) | 2 (a triangle). psx_mem.h MEM_SUBDIV_* (D100): the native
 * build's arena may be below 2 GB, so its header is the sector's offset. */
typedef struct {
  u32 l2x2, l4x4;
} SubdivLists;

/* High-poly polygon (16 bytes): word 0 the four vertices (8 bits each, x4
 * in the scratchpad), word 1 the four colours (x4), word 2 the texture
 * (signed byte; -1 none; bit 7 semi-transparent), the UV rotation (0x300)
 * and two neighbours (12-bit signed polygon-flag offsets), word 3 no fade
 * (1), reversed winding (2), double-sided (4), an OT bias (0x38), "2x2 at
 * most" (0x40), never subdivided (0x80) and two more neighbours. */
/* native_draw=1 (decisions D86): what the high-poly pass's quad would store
 * from "draw it" on (POLY_GT4, or POLY_G4 without a texture), as a record at
 * r (nd_open's), in the same order of fades. The primitive's space is still
 * taken; only a marker may be written into it. Returns the next primitive. */
static inline u32 HighQuadRecord(NgteSync *sp, u32 *r, u32 fp, u32 slot, u32 poly, u32 pf, u32 w1,
                                 u32 w3p, u32 lod, u32 zavg, u32 lqtex, u32 near_t, u32 far_t,
                                 u32 xy0, u32 xy1, u32 xy2, u32 xy3, u32 z0, u32 z1, u32 z2,
                                 u32 z3) {
  u32 fbase = lod >> 2, ci, c0, c1, c2, c3, b, t0, texbase, tex, uv0;
  if (w3p & 1)
    fbase += 0x2000;
  ci = (w1 >> 22) & 0x3FC;
  c0 = FadeColourN(sp, near_t + ci, far_t + ci, fbase - z0) | 0x3C000000;
  ci = (w1 >> 14) & 0x3FC;
  c1 = FadeColourN(sp, near_t + ci, far_t + ci, fbase - z1);
  ci = (w1 >> 6) & 0x3FC;
  c2 = FadeColourN(sp, near_t + ci, far_t + ci, fbase - z2);
  ci = (w1 << 2) & 0x3FC;
  c3 = FadeColourN(sp, near_t + ci, far_t + ci, fbase - z3);
  b = (u32)(s32)(s8)AT8(poly + 8);
  t0 = (zavg << 5) - fbase + 0x1000;
  texbase = lqtex;
  if ((s32)t0 > 0) {
    t0 >>= 8;
  } else {
    t0 = 0;
    texbase += 8;
  }
  AT8(pf) = 1;
  if ((s32)b < 0) {
    if (b == 0xFFFFFFFFu) {
      nd_mk_g4(r, (c0 & 0xFFFFFFu) | 0x38000000u, xy0, c1, xy1, c3, xy3, c2, xy2);
      nd_put(r, slot, fp);
      /* the GT4 layout's stores past the shorter POLY_G4 stay */
      AT32(fp + 0x28) = c2;
      AT32(fp + 0x2C) = xy2;
      return fp + 0x24;
    }
    c0 = (c0 & 0xFFFFFFu) | 0x3E000000u;
  }
  tex = MIPS_KUSEG(texbase + ((b & 0x7F) << 4));
  uv0 = AT32(tex) + (t0 << 22);
  nd_mk_gt4(r, c0, xy0, uv0, c1, xy1, AT32(tex + 4), c3, xy3, uv0 + 0x1F00, c2, xy2,
            uv0 + 0x1F00 + 0x1F);
  nd_put(r, slot, fp);
  return fp + 0x34;
}

/* The same for the triangle (POLY_GT3, or POLY_G3) */
static inline u32 HighTriRecord(NgteSync *sp, u32 *r, u32 fp, u32 slot, u32 poly, u32 pf, u32 w1,
                                u32 w3p, u32 lod, u32 zavg, u32 lqtex, u32 near_t, u32 far_t,
                                u32 xy0, u32 xy1, u32 xy2, u32 z0, u32 z1, u32 z2) {
  u32 fbase = lod >> 2, ci, c0, c1, c2, w2, t0, texbase, tex, uv0, uv1, rot, ua, ub, uc;
  if (w3p & 1)
    fbase += 0x2000;
  ci = (w1 >> 22) & 0x3FC;
  c0 = FadeColourN(sp, near_t + ci, far_t + ci, fbase - z0) | 0x34000000;
  ci = (w1 >> 14) & 0x3FC;
  c1 = FadeColourN(sp, near_t + ci, far_t + ci, fbase - z1);
  ci = (w1 >> 6) & 0x3FC;
  c2 = FadeColourN(sp, near_t + ci, far_t + ci, fbase - z2);
  w2 = AT32(poly + 8);
  t0 = (zavg << 5) - fbase + 0x1000;
  texbase = lqtex;
  if ((s32)t0 > 0) {
    t0 >>= 8;
  } else {
    t0 = 0;
    texbase += 8;
  }
  AT8(pf) = 1;
  if ((s32)(w2 << 24) < 0) {
    if ((w2 & 0xFF) == 0xFF) {
      nd_mk_g3(r, (c0 & 0xFFFFFFu) | 0x30000000u, xy0, c1, xy1, c2, xy2);
      nd_put(r, slot, fp);
      /* the GT3 layout's stores past the shorter POLY_G3 stay */
      AT32(fp + 0x1C) = c2;
      AT32(fp + 0x20) = xy2;
      return fp + 0x1C;
    }
    c0 = (c0 & 0xFFFFFFu) | 0x36000000u;
  }
  tex = MIPS_KUSEG(texbase + ((w2 & 0x7F) << 4));
  uv0 = AT32(tex) + (t0 << 22);
  uv1 = AT32(tex + 4);
  rot = w2 & 0x300;
  if (rot == 0) {
    ua = uv0, ub = uv1, uc = uv0 + 0x1F00;
  } else if (rot == 0x100) {
    ua = uv0 + 0x1F, ub = uv1 + 0x1F00, uc = uv0;
  } else if (rot == 0x200) {
    ua = uv0 + 0x1F1F, ub = uv1 + 0x1EE1, uc = uv1;
  } else {
    ua = uv0 + 0x1F00, ub = uv1 - 0x1F, uc = uv0 + 0x1F1F;
  }
  nd_mk_gt3(r, c0, xy0, ua, c1, xy1, ub, c2, xy2, uc);
  nd_put(r, slot, fp);
  return fp + 0x28;
}

/* A face the GPU draws in a claimed sector: an opaque one */
#define GPU_FACE(poly) (AT8((poly) + 8) < 0x80 || AT8((poly) + 8) == 0xFF)

static u32 DrawHighSectors(u32 fp, u32 ot, SubdivLists *lists, const u16 *high_sector, TerrainPacket *gpu) {
  const u32 env = ADDR(g_Environment);
  const u32 lod = PORT_LOD_ENV(AT32(env + 0x24));
  const u32 lqtex = AT32(env + 0x18); /* m_LQTexturePointer */
  u32 list = LIST_HIGH, l2x2 = LIST_LOW, l4x4 = LIST_4X4;
  const NgteProj P = s_proj;
  VcNotes *const note = NOTES(gpu);
  NgteSync sync;
  ngte_sync_init(&sync);
  {
    const u32 cam = ADDR(g_Camera);
    CTC2(AT32(cam + 0x28) >> 2, C_RBK);
    CTC2(AT32(cam + 0x2C) >> 2, C_GBK);
    CTC2(AT32(cam + 0x30) >> 2, C_BBK);
  }

  for (;;) {
    u32 entry, mode, sraw, sec, kdelta, w, w3, ox, oy, oz, pf, counts, vp, vend, next, all, vz, vxy;
    u32 scr, sz16, near_t, far_t, poly, pend;
    int clip_tests = 1, claimed = 0; /* claimed: its opaque faces are the GPU's */
    u32 *r;
    const u32 at = (list - LIST_HIGH) >> 2;
    entry = AT32(list);
    list += 4;
    if (PORT_LOD_ENV_FULL(fp, 1))
      entry = 0;
    if (!entry)
      break;
    mode = entry & 3; /* 1: clip, 2: close */
    sraw = entry ^ mode;
    sec = MIPS_KUSEG(sraw);
    kdelta = sec - sraw;
    w = AT32(sec + SEC_ORIGIN);
    w3 = AT32(sec + SEC_ORIGIN_Z);
    ox = (w >> 14) - CFC2(C_RBK);
    oy = CFC2(C_GBK) - ((w & 0xFFFF) << 2);
    oz = CFC2(C_BBK) - (w3 >> 14);
    pf = LISTS + (w3 & 0xFFFF); /* this sector's polygon flags */
    counts = AT32(sec + SEC_HIGH);
    if (gpu && at < HIGH_SECTORS && (high_sector[at] & HIGH_GPU) && gpu->nhp < TERRAIN_SECTORS) {
      const u32 s = high_sector[at] & 0xFF;
      if ((high_sector[at] & HIGH_SKIP) && !gpu->mesh->m.sec[s].hp_semi.count) {
        gpu->hp[gpu->nhp++] = (u8)s;
        memset((void *)(uintptr_t)P32_DEC(pf), 1, counts >> 16 & 0xFF); /* drawn whole: their neighbours' edges look here */
        GPU_STAT(whole);
        continue;
      }
      claimed = 1;
    }

    /* Transform: SXY (or flags) to the scratchpad's words, SZ to its
     * halves from 0x2A8. */
    scr = SCRATCH_BASE;
    sz16 = SC(0x2A8);
    all = ~0u;
    {
      /* counts & 0xFF vertices from vbase; V0 is left holding the next word.
       * Close sectors project a vertex near the view axis again at 16x. */
      const u32 nv = counts & 0xFF, vbase = sec + SEC_DATA + ((counts >> 22) & 0x3FC);
      u32 k;
      ngte_rtps_run(&sync, nv);
      for (k = 0; k < nv; k++) {
        const u32 wk = AT32(vbase + k * 4), cz = HighVertexZ(wk, ox), cxy = HighVertexXY(wk, oy, oz);
        const NgteRtp t = ngte_rtps_w(&P, cxy, cz);
        u32 sxy = t.sxy, sz = t.sz3, f;
        ngte_rtps_rec(&sync, cxy, cz, NGTE_RD_SZ3);
        if (mode & 2) {
          if ((s32)(sz - 0x600) >= 0) {
            f = ClipLowFlags(sxy, 0xC);
          } else {
            u32 flag = t.flag;
            if ((s32)(sz - 0x100) < 0) {
              const u32 m1 = (u32)t.mac1, m2 = (u32)t.mac2;
              if ((s32)(m1 + 0x100) > 0 && (s32)(m1 - 0x100) < 0 && (s32)(m2 + 0x100) > 0 &&
                  (s32)(m2 - 0x100) < 0) {
                /* MFC2 VZ0 gives the low half sign-extended, VXY0 the word */
                const u32 pz = (u32)(s32)(s16)cz << 4, pxy = (cxy << 4) & 0xFFF0FFF0u;
                const NgteRtp t2 = ngte_rtps_w(&P, pxy, pz);
                ngte_rtps_rec(&sync, pxy, pz, 0);
                sxy = t2.sxy;
                flag = t2.flag;
              }
            }
            f = sxy << 5;
            if ((s32)flag < 0)
              f += 0x10;
            if ((s32)(sxy - 0x10000u) <= 0)
              f += 1;
            if ((s32)(sxy - 0x1000000u) >= 0)
              f += 2;
            if ((s32)(sxy << 16) <= 0)
              f += 4;
            if ((s32)((sxy << 16) - 0x2000000u) >= 0)
              f += 8;
          }
          AT16(sz16) = (u16)sz;
          all &= f;
          AT32(scr) = f;
        } else if (mode & 1) {
          f = ClipLowFlags(sxy, 0xC);
          AT16(sz16) = (u16)sz;
          all &= f;
          AT32(scr) = f;
        } else {
          AT32(scr) = sxy;
          AT16(sz16) = (u16)sz;
        }
        scr += 4;
        sz16 += 2;
      }
      w = AT32(vbase + nv * 4);
      ngte_v0(&sync, HighVertexXY(w, oy, oz), HighVertexZ(w, ox));
      vend = vbase + nv * 4 + 8;
      if (mode & 3) {
        if (all & 0xF)
          continue;
      } else {
        clip_tests = 0;
      }
    }
    if (claimed)
      gpu->hp[gpu->nhp++] = (u8)high_sector[at];

    near_t = vend - 8;
    far_t = near_t + ((counts >> 6) & 0x3FC);
    poly = far_t + ((counts >> 6) & 0x3FC);
    pend = poly + ((counts >> 12) & 0xFF0);
    sz16 = SC(0x2A8);
    for (; poly != pend; poly += 16, pf++) {
      const u32 w0 = AT32(poly);
      const u32 i0 = (w0 >> 22) & 0x3FC, i1 = (w0 >> 14) & 0x3FC;
      const u32 i2 = (w0 >> 6) & 0x3FC, i3 = (w0 << 2) & 0x3FC;
      const u32 w3p = AT32(poly + 12);
      u32 xy0 = AT32(SC(i0)), xy1 = AT32(SC(i1)), xy2 = AT32(SC(i2)), err = 0;
      u32 z0, z1, z2, zsum, zavg, slot, w1, fbase, t0, texbase, tri = 0;
      if (i2 != i3) {
        /* a quad, POLY_GT4 in the order 0, 1, 3, 2 */
        u32 xy3 = AT32(SC(i3)), z3;
        if (clip_tests) {
          if ((s32)(xy0 & xy1 & xy2 & xy3 & 0xF) > 0)
            continue;
          err = (xy0 | xy1 | xy2 | xy3) & 0x10;
          xy0 = (u32)((s32)xy0 >> 5);
          xy1 = (u32)((s32)xy1 >> 5);
          xy2 = (u32)((s32)xy2 >> 5);
          xy3 = (u32)((s32)xy3 >> 5);
        }
        ngte_sxy(&sync, xy0, xy1, xy3);
        {
          const s32 m = ngte_nclip_s(&sync);
          if (!err && ((w3p & 2) ? -m : m) < 0) {
            s32 b;
            ngte_sxy0(&sync, xy2);
            b = ngte_nclip_s(&sync);
            if (!(w3p & 4) && ((w3p & 2) ? b < 0 : b > 0))
              continue; /* back-facing */
          }
        }
        z0 = AT16(sz16 + (i0 >> 1));
        z1 = AT16(sz16 + (i1 >> 1));
        z2 = AT16(sz16 + (i2 >> 1));
        z3 = AT16(sz16 + (i3 >> 1));
        zsum = z0 + z1 + z2 + z3;
        if ((s32)(lod - zsum) <= 0)
          continue;
        if ((s32)(zsum - 0x2000) < 0 && !(w3p & 0x80)) {
          int very = (s32)(z0 - 0x140) < 0 || (s32)(z1 - 0x140) < 0 || (s32)(z2 - 0x140) < 0 ||
                     (s32)(z3 - 0x140) < 0;
          if (very) {
            if (zsum == 0)
              continue;
            if (w3p & 0x40)
              goto queue_2x2;
            goto queue_4x4;
          }
          if (!(w3p & 0x40))
            goto queue_2x2;
        }
        /* draw it */
        if (claimed && GPU_FACE(poly)) {
          AT8(pf) = 1;
          GPU_STAT(faces);
          continue;
        }
        w1 = AT32(poly + 4);
        zavg = zsum >> 7;
        slot = ((zavg + ((w3p & 0x38) >> 1)) << 3);
        if ((r = nd_open(4)) != NULL) {
          /* native_draw (D86): the record from the values below, in the
           * primitive's vertex order (0, 1, 3, 2); its stores skipped */
          if (note)
            NoteHigh(note, r, sec, counts, w0, 4, ox, oy, oz);
          fp = HighQuadRecord(&sync, r, fp, ot + slot, poly, pf, w1, w3p, lod, zavg, lqtex, near_t,
                              far_t, xy0, xy1, xy2, xy3, z0, z1, z2, z3);
          continue;
        }
        AT32(fp + 0x8) = xy0;
        AT32(fp + 0x14) = xy1;
        AT32(fp + 0x20) = xy3;
        AT32(fp + 0x2C) = xy2;
        fbase = lod >> 2;
        if (w3p & 1)
          fbase += 0x2000;
        {
          u32 ci, c3, b;
          ci = (w1 >> 22) & 0x3FC;
          AT32(fp + 0x4) = FadeColour(near_t + ci, far_t + ci, fbase - z0) | 0x3C000000;
          ci = (w1 >> 14) & 0x3FC;
          AT32(fp + 0x10) = FadeColour(near_t + ci, far_t + ci, fbase - z1);
          ci = (w1 >> 6) & 0x3FC;
          AT32(fp + 0x28) = FadeColour(near_t + ci, far_t + ci, fbase - z2);
          ci = (w1 << 2) & 0x3FC;
          c3 = FadeColour(near_t + ci, far_t + ci, fbase - z3);
          b = (u32)(s32)(s8)AT8(poly + 8);
          t0 = (zavg << 5) - fbase + 0x1000;
          texbase = lqtex;
          if ((s32)t0 > 0) {
            t0 >>= 8;
          } else {
            t0 = 0;
            texbase += 8; /* the texture's far half */
          }
          AT8(pf) = 1;
          AT32(fp + 0x1C) = c3;
          if ((s32)b < 0) {
            AT8(fp + 7) = 0x3E;
            if (b == 0xFFFFFFFFu) {
              /* no texture: POLY_G4 */
              u32 a = AT32(fp + 0x14), bb = AT32(fp + 0x20), c = AT32(fp + 0x2C);
              u32 d = AT32(fp + 0x10), e = AT32(fp + 0x1C), f = AT32(fp + 0x28);
              AT32(fp + 0x10) = a;
              AT32(fp + 0x18) = bb;
              AT32(fp + 0x20) = c;
              AT32(fp + 0xC) = d;
              AT32(fp + 0x14) = e;
              AT32(fp + 0x1C) = f;
              AT8(fp + 7) = 0x38;
              AT32(fp) = 0x8000000;
              ND_OT(g4, ot + slot, fp);
              fp += 0x24;
              continue;
            }
          }
          {
            u32 tex = MIPS_KUSEG(texbase + ((b & 0x7F) << 4));
            u32 uv0 = AT32(tex) + (t0 << 22), uv1 = AT32(tex + 4);
            AT32(fp + 0xC) = uv0;
            AT32(fp + 0x18) = uv1;
            AT32(fp + 0x24) = uv0 + 0x1F00;
            AT32(fp + 0x30) = uv0 + 0x1F00 + 0x1F;
            AT32(fp) = 0xC000000;
            ND_OT(gt4, ot + slot, fp);
            fp += 0x34;
          }
        }
        continue;
      }

      /* a triangle, POLY_GT3 */
      tri = 2;
      if (clip_tests) {
        if ((s32)(xy0 & xy1 & xy2 & 0xF) > 0)
          continue;
        err = (xy0 | xy1 | xy2) & 0x10;
        xy0 = (u32)((s32)xy0 >> 5);
        xy1 = (u32)((s32)xy1 >> 5);
        xy2 = (u32)((s32)xy2 >> 5);
      }
      ngte_sxy(&sync, xy0, xy1, xy2);
      {
        const s32 m = ngte_nclip_s(&sync);
        if (!(w3p & 4) && !err && ((w3p & 2) ? -m : m) < 0)
          continue;
      }
      z0 = AT16(sz16 + (i0 >> 1));
      z1 = AT16(sz16 + (i1 >> 1));
      z2 = AT16(sz16 + (i2 >> 1));
      zsum = z0 + z1 + z2 + z2;
      if ((s32)(lod - zsum) <= 0)
        continue;
      if ((s32)(zsum - 0x2000) < 0 && !(w3p & 0x80)) {
        int very = (s32)(z0 - 0x140) < 0 || (s32)(z1 - 0x140) < 0 || (s32)(z2 - 0x140) < 0;
        if (very) {
          if (zsum == 0)
            continue;
          if (w3p & 0x40)
            goto queue_2x2;
          goto queue_4x4;
        }
        if (!(w3p & 0x40))
          goto queue_2x2;
      }
      if (claimed && GPU_FACE(poly)) {
        AT8(pf) = 1;
        GPU_STAT(faces);
        continue;
      }
      w1 = AT32(poly + 4);
      zavg = zsum >> 7;
      slot = ((zavg + ((w3p & 0x38) >> 1)) << 3);
      if ((r = nd_open(3)) != NULL) {
        if (note)
          NoteHigh(note, r, sec, counts, w0, 3, ox, oy, oz);
        fp = HighTriRecord(&sync, r, fp, ot + slot, poly, pf, w1, w3p, lod, zavg, lqtex, near_t,
                           far_t, xy0, xy1, xy2, z0, z1, z2);
        continue;
      }
      AT32(fp + 0x8) = xy0;
      AT32(fp + 0x14) = xy1;
      AT32(fp + 0x20) = xy2;
      fbase = lod >> 2;
      if (w3p & 1)
        fbase += 0x2000;
      {
        u32 ci, c2, w2, uv0, uv1, tex, rot;
        ci = (w1 >> 22) & 0x3FC;
        AT32(fp + 0x4) = FadeColour(near_t + ci, far_t + ci, fbase - z0) | 0x34000000;
        ci = (w1 >> 14) & 0x3FC;
        AT32(fp + 0x10) = FadeColour(near_t + ci, far_t + ci, fbase - z1);
        ci = (w1 >> 6) & 0x3FC;
        c2 = FadeColour(near_t + ci, far_t + ci, fbase - z2);
        w2 = AT32(poly + 8);
        t0 = (zavg << 5) - fbase + 0x1000;
        texbase = lqtex;
        if ((s32)t0 > 0) {
          t0 >>= 8;
        } else {
          t0 = 0;
          texbase += 8;
        }
        AT8(pf) = 1;
        AT32(fp + 0x1C) = c2;
        if ((s32)(w2 << 24) < 0) {
          AT8(fp + 7) = 0x36;
          if ((w2 & 0xFF) == 0xFF) {
            /* no texture: POLY_G3 */
            u32 a = AT32(fp + 0x14), b = AT32(fp + 0x20), c = AT32(fp + 0x10), d = AT32(fp + 0x1C);
            AT32(fp + 0x10) = a;
            AT32(fp + 0x18) = b;
            AT32(fp + 0xC) = c;
            AT32(fp + 0x14) = d;
            AT8(fp + 7) = 0x30;
            AT32(fp) = 0x6000000;
            ND_OT(g3, ot + slot, fp);
            fp += 0x1C;
            continue;
          }
        }
        tex = MIPS_KUSEG(texbase + ((w2 & 0x7F) << 4));
        uv0 = AT32(tex) + (t0 << 22);
        uv1 = AT32(tex + 4);
        rot = w2 & 0x300;
        if (rot == 0) {
          AT32(fp + 0xC) = uv0;
          AT32(fp + 0x18) = uv1;
          AT32(fp + 0x24) = uv0 + 0x1F00;
        } else if (rot == 0x100) {
          AT32(fp + 0xC) = uv0 + 0x1F;
          AT32(fp + 0x18) = uv1 + 0x1F00;
          AT32(fp + 0x24) = uv0;
        } else if (rot == 0x200) {
          AT32(fp + 0xC) = uv0 + 0x1F1F;
          AT32(fp + 0x18) = uv1 + 0x1EE1;
          AT32(fp + 0x24) = uv1;
        } else {
          AT32(fp + 0xC) = uv0 + 0x1F00;
          AT32(fp + 0x18) = uv1 - 0x1F;
          AT32(fp + 0x24) = uv0 + 0x1F1F;
        }
        AT32(fp) = 0x9000000;
        ND_OT(gt3, ot + slot, fp);
        fp += 0x28;
      }
      continue;

    queue_2x2:
      if (claimed && GPU_FACE(poly)) {
        AT8(pf) = 2;
        GPU_STAT(faces);
        continue;
      }
      if (!(sraw & 1))
        AT32(l2x2) = MEM_SUBDIV_HDR(sraw), l2x2 += 4;
      sraw |= 1;
      AT32(l2x2) = ((poly - kdelta) + (err >> 4)) | tri;
      l2x2 += 4;
      AT8(pf) = 2;
      continue;
    queue_4x4:
      if (claimed && GPU_FACE(poly)) {
        AT8(pf) = 4;
        GPU_STAT(faces);
        continue;
      }
      if (!(sraw & 2))
        AT32(l4x4) = MEM_SUBDIV_HDR(sraw), l4x4 += 4;
      sraw |= 2;
      AT32(l4x4) = ((poly - kdelta) + (err >> 4)) | tri;
      l4x4 += 4;
      AT8(pf) = 4;
      continue;
    }
  }
  ngte_flush(&sync);
  lists->l2x2 = l2x2;
  lists->l4x4 = l4x4;
  return fp;
}

/* ===================================================================== */
/* 4. Subdivision: grids in the scratchpad                                */
/* ===================================================================== */

/* A grid point, 16 bytes at SC(k * 0x10): the vertex's z, x, y (halves at
 * +0, +2, +4) and its colour (+8); after the transform, SXY (+0) and SZ with
 * clip flags above it (+4: 0x1000 above, 0x2000 below, 0x4000 left, 0x8000
 * right of the screen; 0xF000 behind the camera, in the 4x4 grids). */
#define GRID(k) SC((k) * 0x10)
#define GRID_C(k, c) AT16(GRID(k) + (c) * 2)
#define GRID_COLOUR(k) AT32(GRID(k) + 8)
#define COLOUR_HALF_MASK 0xFFFEFEFFu /* so two colours add without carries */

static inline u32 Mid(u32 a, u32 b) { return (u32)((s32)(a + b) >> 1); }
static inline u32 CMid(u32 a, u32 b) { return (a + b) >> 1; }

/* A sector's header in a subdivision list: the origin (x4, against the
 * GTE's background colour, which holds the camera), its high-poly vertices
 * and colours, and the polygon its flag index 0 stands for. */
typedef struct {
  u32 oz, ox, oy;         /* the asm's s7, t8, t9 */
  u32 verts, cols, pbase; /* s4, s5, s6 */
} SubdivSector;

static inline void SubdivHeader(u32 entry, SubdivSector *h) {
  u32 sec = MEM_SUBDIV_SEC(entry);
  u32 w = AT32(sec + SEC_ORIGIN), w3 = AT32(sec + SEC_ORIGIN_Z), counts;
  h->oz = (w >> 14) - CFC2(C_RBK);
  h->ox = CFC2(C_GBK) - ((w & 0xFFFF) << 2);
  counts = AT32(sec + SEC_HIGH);
  h->oy = CFC2(C_BBK) - (w3 >> 14);
  h->verts = sec + SEC_DATA + ((counts >> 22) & 0x3FC);
  h->cols = h->verts + ((counts << 2) & 0x3FC);
  h->pbase = h->cols + ((counts >> 5) & 0x7F8) - ((w3 & 0xFFFF) << 4);
}

#ifdef SPLIT_TEST /* tests/terrain/test_split_last.c: its deliberate errors, words past the end it looks at */
extern int g_split_mutant;
#define SPLIT_MUTANT(n) (g_split_mutant == (n))
#define SPLIT_GUARD 8
int split_env_full(u32 fp);
#undef PORT_LOD_ENV_FULL
#define PORT_LOD_ENV_FULL(fp, tex) split_env_full(fp)
#else
#define SPLIT_MUTANT(n) 0
#define SPLIT_GUARD 0
#endif

/* #400: near_split=1: the bytes of the game's primitive memory that the pieces
 * taken back use in this draw (NearPiece). The draw distance's bound leaves
 * them out, so it cuts the lists where it does without them. */
static u32 s_lost;
#define SUBDIV_FULL(fp) PORT_LOD_ENV_FULL((fp) - (SPLIT_MUTANT(18) ? 0 : s_lost), 1)

/* The next polygon entry of a subdivision list (after any sector header,
 * which a polygon always follows), or 0 at its end. */
static inline u32 SubdivNext(u32 *list, u32 fp, SubdivSector *h) {
  u32 e = AT32(*list);
  *list += 4;
  if (SUBDIV_FULL(fp))
    e = 0;
  if (!e)
    return 0;
  if (MEM_SUBDIV_IS_HDR(e)) {
    SubdivHeader(e, h);
    e = AT32(*list);
    *list += 4;
  }
  return e;
}

/* A high-poly vertex's grid coordinates */
static inline u32 SubZ(u32 w, const SubdivSector *h) { return ((w >> 19) & 0x1FFC) + h->oz; }
static inline u32 SubX(u32 w, const SubdivSector *h) { return h->ox - ((w >> 8) & 0x1FFC); }
static inline u32 SubY(u32 w, const SubdivSector *h) { return h->oy - ((w << 2) & 0xFFC); }

/* 3x3 from four corners (0, 2, 6, 8), one coordinate */
static void Grid3x3(u32 c, u32 p0, u32 p1, u32 p2, u32 p3) {
  u32 m02 = Mid(p0, p2), m13 = Mid(p1, p3);
  GRID_C(0, c) = (u16)p0;
  GRID_C(2, c) = (u16)p1;
  GRID_C(6, c) = (u16)p2;
  GRID_C(8, c) = (u16)p3;
  GRID_C(1, c) = (u16)Mid(p0, p1);
  GRID_C(7, c) = (u16)Mid(p2, p3);
  GRID_C(3, c) = (u16)m02;
  GRID_C(5, c) = (u16)m13;
  GRID_C(4, c) = (u16)Mid(m02, m13);
}

/* A triangle's 6 points from three corners (0, 2, 5) */
static void GridTri2(u32 c, u32 p0, u32 p1, u32 p2) {
  GRID_C(0, c) = (u16)p0;
  GRID_C(2, c) = (u16)p1;
  GRID_C(5, c) = (u16)p2;
  GRID_C(1, c) = (u16)Mid(p0, p1);
  GRID_C(3, c) = (u16)Mid(p0, p2);
  GRID_C(4, c) = (u16)Mid(p1, p2);
}

/* 5x5 from four corners (0, 4, 20, 24), in the asm's order of halvings */
static void Grid5x5(u32 c, u32 a, u32 b, u32 d, u32 e) {
  u32 t1, t2, t3;
  GRID_C(0, c) = (u16)a;
  GRID_C(4, c) = (u16)b;
  GRID_C(20, c) = (u16)d;
  GRID_C(24, c) = (u16)e;
  t1 = Mid(a, b);
  GRID_C(2, c) = (u16)t1;
  GRID_C(1, c) = (u16)Mid(a, t1);
  GRID_C(3, c) = (u16)Mid(b, t1);
  t1 = Mid(d, e);
  GRID_C(22, c) = (u16)t1;
  GRID_C(21, c) = (u16)Mid(d, t1);
  GRID_C(23, c) = (u16)Mid(e, t1);
  t1 = Mid(a, d);
  GRID_C(10, c) = (u16)t1;
  t2 = Mid(b, e);
  GRID_C(14, c) = (u16)t2;
  t3 = Mid(t1, t2);
  GRID_C(12, c) = (u16)t3;
  GRID_C(11, c) = (u16)Mid(t1, t3);
  GRID_C(13, c) = (u16)Mid(t2, t3);
  a = Mid(a, t1);
  GRID_C(5, c) = (u16)a;
  b = Mid(b, t2);
  GRID_C(9, c) = (u16)b;
  d = Mid(d, t1);
  GRID_C(15, c) = (u16)d;
  e = Mid(e, t2);
  GRID_C(19, c) = (u16)e;
  t1 = Mid(a, b);
  GRID_C(7, c) = (u16)t1;
  GRID_C(6, c) = (u16)Mid(a, t1);
  GRID_C(8, c) = (u16)Mid(b, t1);
  t1 = Mid(d, e);
  GRID_C(17, c) = (u16)t1;
  GRID_C(16, c) = (u16)Mid(d, t1);
  GRID_C(18, c) = (u16)Mid(e, t1);
}

/* A triangle's 15 points (rows of 5, 4, 3, 2, 1) from corners 0, 4, 14 */
static void GridTri4(u32 c, u32 a, u32 b, u32 d) {
  u32 m01, m02, m12;
  GRID_C(0, c) = (u16)a;
  GRID_C(4, c) = (u16)b;
  GRID_C(14, c) = (u16)d;
  m01 = Mid(a, b);
  GRID_C(2, c) = (u16)m01;
  GRID_C(1, c) = (u16)Mid(a, m01);
  GRID_C(3, c) = (u16)Mid(b, m01);
  m02 = Mid(a, d);
  GRID_C(9, c) = (u16)m02;
  GRID_C(5, c) = (u16)Mid(a, m02);
  GRID_C(12, c) = (u16)Mid(d, m02);
  m12 = Mid(b, d);
  GRID_C(11, c) = (u16)m12;
  GRID_C(8, c) = (u16)Mid(b, m12);
  GRID_C(13, c) = (u16)Mid(d, m12);
  GRID_C(6, c) = (u16)Mid(a, m12);
  GRID_C(7, c) = (u16)Mid(b, m02);
  GRID_C(10, c) = (u16)Mid(d, m01);
}

/* A grid point into V0's form. Points within +-0x100 are scaled by 16 for
 * precision (their SZ is scaled back). */
static inline int GridVertex(u32 p, u32 *vz, u32 *vxy) {
  s32 z = (s16)AT16(p), x = (s16)AT16(p + 2), y = (s16)AT16(p + 4);
  if ((((z >> 8) + 1) >> 1) == 0 && (((x >> 8) + 1) >> 1) == 0 && (((y >> 8) + 1) >> 1) == 0) {
    *vz = (u32)z << 4;
    *vxy = ((u32)x << 4) + ((u32)y << 20);
    return 1;
  }
  *vz = (u32)z;
  *vxy = (u32)x + ((u32)y << 16);
  return 0;
}

/* #400: near_split=1 (psx_vcache.h). A 4x4 grid's points as the GTE's matrix
 * left them, before its divide: the camera's x, y and z in the scale of 1, 16
 * fraction bits (GridVertex's points are 16 times theirs, and nothing is
 * translated: the world's grids are counted from the camera). */
static int s_near;
static long long s_grid_at[25][3];

/* #402: whole 4x4 pieces keep the walk's screen positions. Prepend just
 * their depths in primitive order, in GridTransform's common scale. This
 * range uses no entries from the set SplitLast needs. End it before the
 * first record without room so the ordinary walk handles the rest. */
static VcHand *s_whole;
static void WholeDepth(u32 a, u32 b, u32 c, u32 d, u32 n) {
  const u32 at[4] = {a, b, c, d};
  u32 i;
  if (g_nd.lim - g_nd.wp < (int)n + 2 + (int)ND_BODY(ND_K_GT4)) {
    psx_vc_hand_end(s_whole, g_nd.wp, 0);
    s_whole = NULL;
    return;
  }
  for (i = 0; i < n; i++) {
    const float z = (float)s_grid_at[(at[i] - GRID(0)) >> 4][2] * (1.0f / 65536);
    memcpy(g_nd.wp + i, &z, sizeof z);
  }
  g_nd.wp += n;
}

/* Transform N grid points in place. The asm clears point N's first word
 * and loads it into V0 after the last (its y half is whatever was there). */
static void GridTransform(u32 n, int behind_flag) {
  u32 p = GRID(1), end = GRID(n + 1), vz, vxy;
  int small, was;
  AT32(end - 0x10) = 0;
  small = GridVertex(GRID(0), &vz, &vxy);
  {
    /* every point (n is 6 or more) */
    const NgteProj P = s_proj;
    while (p != end) {
      const NgteRtp t = ngte_rtps_w(&P, vxy, vz);
      const u32 sxy = t.sxy;
      u32 f = t.sz3;
      was = small;
      small = GridVertex(p, &vz, &vxy);
      p += 0x10;
      if (__builtin_expect(s_near, 0) && behind_flag) {
        long long *const at = s_grid_at[(p - GRID(2)) >> 4];
        const int up = was && !SPLIT_MUTANT(11) ? 0 : 4;
        at[0] = t.m1 << up, at[1] = t.m2 << up, at[2] = t.m3 << up;
      }
      if (was)
        f >>= 4;
      if (behind_flag && (s32)f <= 0)
        f |= 0xF000;
      if ((s32)(sxy - 0x10000u) <= 0)
        f |= 0x1000;
      if ((s32)(sxy - 0x1000000u) >= 0)
        f |= 0x2000;
      if ((s32)(sxy << 16) <= 0)
        f |= 0x4000;
      AT32(p - 0x20) = sxy;
      if ((s32)((sxy << 16) - 0x2000000u) >= 0)
        f |= 0x8000;
      AT32(p - 0x1C) = f;
    }
  }
}

/* A point's screen position moved toward the average of two others (GPF
 * twice, weights W_OUT and W_IN out of 0x100): the asm's correction for the
 * perspective error of interpolated points close to the camera. */
static void GridCorrect(u32 g, u32 w_out, u32 w_in, u32 pa_addr, u32 pb_addr) {
  u32 xy = AT32(g), pa, pb, m1, m2, n1, n2, x, y;
  NgteCol o;
  pa = AT32(pa_addr);
  pb = AT32(pb_addr);
  o = ngte_gpf0((s16)xy, (s16)((s32)xy >> 16), 0, (s16)w_out, 0);
  m1 = (u32)o.mac1;
  m2 = (u32)o.mac2;
  o = ngte_gpf0((s16)((s32)(s16)pa + (s32)(s16)pb), (s16)(((s32)pa >> 16) + ((s32)pb >> 16)), 0, (s16)w_in, 0);
  n1 = (u32)o.mac1;
  n2 = (u32)o.mac2;
  x = (u32)((s32)(m1 + n1) >> 8);
  y = (u32)((s32)(m2 + n2) >> 8);
  AT32(g) = (x & 0xFFFF) + (y << 16);
}

/* #229: grid point G, which GridCorrect moved from OLD, named for the
 * vertex cache by the projection that made it, P projections back (nothing
 * is projected between GridTransform and the correction), under VCD_MOVED
 * (psx_vcache.h): a quad drawn with it then still finds its corner where
 * the order names no single projection for it. Nothing the game reads
 * changes. */
static inline void NameMoved(u32 g, u32 old, u32 p) {
  const u32 xy = AT32(g);
  if (xy != old)
    PSX_VC_DERIVE(VCD(VCD_PERSP, VCD_ENV_SPLIT) | VCD_SELF, xy, xy, VCD_MOVED, (int)p, 0);
}

/* The 3x3 grid's centre, when the centre is within 0x700..0x800 deep */
static void Grid3x3Centre(void) {
  u32 f = AT32(GRID(4) + 4), z, old;
  if (f & 0xF000)
    return;
  z = (f & 0xFFF) - 0x700;
  if ((s32)z <= 0)
    return;
  old = AT32(GRID(4));
  GridCorrect(GRID(4), 0x100 - z, z >> 1, GRID(2), GRID(6));
  NameMoved(GRID(4), old, 8 - 4); /* (#229: 9 points) */
}

/* The 5x5 grid's four inner points, by the nearest corner's depth */
static void Grid5x5Inner(void) {
  u32 a = (AT32(GRID(0) + 4) & 0xFFF) - 0x40, b = (AT32(GRID(4) + 4) & 0xFFF) - 0x40;
  u32 c = (AT32(GRID(20) + 4) & 0xFFF) - 0x40, d = (AT32(GRID(24) + 4) & 0xFFF) - 0x40, m, k;
  if ((s32)a <= 0 || (s32)b <= 0 || (s32)c <= 0 || (s32)d <= 0)
    return;
  m = a;
  if ((s32)(b - m) < 0)
    m = b;
  if ((s32)(c - m) < 0)
    m = c;
  if ((s32)(d - m) < 0)
    m = d;
  for (k = 0; k < 16; k += 4) {
    u32 g = SC_TABLE(AT32(ADDR(D_8006D0D8) + k)), old;
    if (AT32(g + 4) & 0xF000)
      continue;
    old = AT32(g);
    GridCorrect(g, 0x100 - m, m >> 1, g - 0x40, g + 0x40);
    NameMoved(g, old, 24 - ((g - GRID(0)) >> 4)); /* (#229: 25 points) */
  }
}

/* The neighbours a polygon shares its edges with (12-bit signed offsets in
 * the flag bytes), their flags & BITS packed a byte each. */
static inline u32 NeighbourByte(u32 pf, u32 field, u32 bits) {
  return AT8(pf + (u32)((s32)field >> 20)) & bits;
}

/* A GT3 along an edge shared with a less subdivided neighbour: an entry of
 * three words (two grid offsets, one grid offset and a UV offset, two UV
 * offsets). CODE_SUB turns the quads' GT4 code into GT3's. */
static u32 EdgeTriangle(u32 fp, u32 ot, u32 e, u32 tex, u32 w3, u32 code_sub) {
  u32 e0 = AT32(e), e1 = AT32(e + 4), e2, pa, pb, pc, fa, fb, fc, uvb, zs, slot, x;
  pa = SC(e0 >> 16);
  pb = SC(e0 & 0xFFFF);
  pc = SC(e1 >> 16);
  fa = AT32(pa + 4);
  fb = AT32(pb + 4);
  fc = AT32(pc + 4);
  e2 = AT32(e + 8);
  if (fa & fb & fc & 0xF000)
    return fp;
  uvb = AT32(tex);
  if (__builtin_expect(s_whole != NULL, 0))
    WholeDepth(pa, pb, pc, 0, 3);
  zs = (fa & 0xFFF) + (fb & 0xFFF) + (fc & 0xFFF) + (fc & 0xFFF);
  {
    u32 *r = nd_open(3);
    if (r) { /* D86: the record from the values, the triangle's stores skipped */
      nd_mk_gt3(r, AT32(pa + 8) - code_sub, AT32(pa), (e1 & 0xFFFF) + uvb, AT32(pb + 8), AT32(pb),
                (u32)((s32)e2 >> 16) + AT32(tex + 4), AT32(pc + 8), AT32(pc), (e2 & 0xFFFF) + uvb);
      nd_put(r, ot + (((zs >> 7) + ((w3 & 0x38) >> 1)) << 3), fp);
      return fp + 0x28;
    }
  }
  AT32(fp + 0x8) = AT32(pa);
  AT32(fp + 0x14) = AT32(pb);
  AT32(fp + 0x20) = AT32(pc);
  AT32(fp + 0x4) = AT32(pa + 8) - code_sub;
  AT32(fp + 0x10) = AT32(pb + 8);
  AT32(fp + 0x1C) = AT32(pc + 8);
  slot = ((zs >> 7) + ((w3 & 0x38) >> 1)) << 3;
  x = AT32(tex + 4);
  AT32(fp + 0xC) = (e1 & 0xFFFF) + uvb;
  AT32(fp + 0x18) = (u32)((s32)e2 >> 16) + x;
  AT32(fp + 0x24) = (e2 & 0xFFFF) + uvb;
  AT32(fp) = 0x9000000;
  ND_OT(gt3, ot + slot, fp);
  return fp + 0x28;
}

/* Back-face test of a piece, done only when a vertex of the polygon
 * overflowed (the polygon passed it as a whole otherwise). 1 = drop it. */
static inline int PieceBack(u32 w3, u32 xy0, u32 xy1, u32 xy2) {
  s32 a;
  if (w3 & 4)
    return 0;
  a = ngte_nclip(xy0, xy1, xy2);
  if (w3 & 2)
    a = -a;
  return a < 0;
}

/* A quad piece's back-face test: both halves (0, 1, 2) and (3, 2, 1). */
static inline int PieceQuadBack(u32 w3, u32 xy0, u32 xy1, u32 xy2, u32 xy3) {
  s32 a;
  if (!PieceBack(w3, xy0, xy1, xy2))
    return 0;
  a = ngte_nclip(xy3, xy2, xy1);
  if (w3 & 2)
    a = -a;
  return a < 0;
}

/* A quad piece's UVs: the texture's (u, v) pair, its far corners at +31 (or
 * +15), optionally adjusted (D_8006D058, by the second word's top bits). */
static inline void PieceQuadUVsTo(u32 uv[4], u32 uvw0, u32 uvw1, u32 far2, u32 far3) {
  u32 r = uvw1 >> 25;
  uv[0] = uvw0, uv[1] = uvw1, uv[2] = uvw0 + far2, uv[3] = uvw0 + far3;
  if (r) {
    u32 adj = ADDR(D_8006D058) + r, a1 = AT32(adj + 4), a0 = AT32(adj);
    uv[2] = uvw0 + (a1 & 0xFFFF);
    uv[3] = uvw0 + (a1 >> 16);
    uv[0] = uvw0 + (a0 & 0xFFFF);
    uv[1] = uvw1 + (u32)((s32)a0 >> 16);
  }
}
static inline void PieceQuadUVs(u32 fp, u32 uvw0, u32 uvw1, u32 far2, u32 far3) {
  u32 uv[4];
  PieceQuadUVsTo(uv, uvw0, uvw1, far2, far3);
  AT32(fp + 0xC) = uv[0];
  AT32(fp + 0x18) = uv[1];
  AT32(fp + 0x24) = uv[2];
  AT32(fp + 0x30) = uv[3];
}

static inline u32 PieceSlot(u32 zs, u32 w3) { return ((zs >> 7) + ((w3 & 0x38) >> 1)) << 3; }

/* The polygon's four corners from its vertex word (0, 1, then the low
 * byte's, then the third byte's) and colours, the same way. */
static inline u32 CornerOffset(u32 w, int k) {
  switch (k) {
  case 0:
    return (w >> 22) & 0x3FC;
  case 1:
    return (w >> 14) & 0x3FC;
  case 2:
    return (w << 2) & 0x3FC;
  default:
    return (w >> 6) & 0x3FC;
  }
}
static inline u32 PolyVertex(const SubdivSector *h, u32 w0, int k) { return AT32(h->verts + CornerOffset(w0, k)); }
static inline u32 PolyColour(const SubdivSector *h, u32 w1, int k) { return AT32(h->cols + CornerOffset(w1, k)); }

/* 2x2 subdivision of a quad: four GT4s, plus GT3s along the edges whose
 * neighbour was drawn whole (flag 1). */
static u32 Subdiv2x2Quad(u32 fp, u32 ot, u32 poly, u32 err, const SubdivSector *h, u32 hqtex) {
  const u32 w0 = AT32(poly), w1 = AT32(poly + 4);
  u32 v0, v1, v2, v3, w2, w3, code, c0, c1, c2, c3, pf, mask, tex, e, k;
  v0 = PolyVertex(h, w0, 0);
  v1 = PolyVertex(h, w0, 1);
  v2 = PolyVertex(h, w0, 2);
  v3 = PolyVertex(h, w0, 3);
  w2 = AT32(poly + 8);
  w3 = AT32(poly + 12);
  Grid3x3(0, SubZ(v0, h), SubZ(v1, h), SubZ(v2, h), SubZ(v3, h));
  Grid3x3(1, SubX(v0, h), SubX(v1, h), SubX(v2, h), SubX(v3, h));
  Grid3x3(2, SubY(v0, h), SubY(v1, h), SubY(v2, h), SubY(v3, h));
  code = 0x3C000000;
  if (w2 & 0x80)
    code += 0x2000000;
  c3 = PolyColour(h, w1, 3) + code;
  c2 = PolyColour(h, w1, 2) + code;
  c1 = PolyColour(h, w1, 1) + code;
  c0 = PolyColour(h, w1, 0) + code;
  GRID_COLOUR(8) = c3;
  GRID_COLOUR(6) = c2;
  GRID_COLOUR(2) = c1;
  GRID_COLOUR(0) = c0;
  c0 &= COLOUR_HALF_MASK;
  c1 &= COLOUR_HALF_MASK;
  c2 &= COLOUR_HALF_MASK;
  c3 &= COLOUR_HALF_MASK;
  GRID_COLOUR(1) = CMid(c0, c1);
  GRID_COLOUR(7) = CMid(c2, c3);
  GRID_COLOUR(3) = CMid(c0, c2);
  GRID_COLOUR(5) = CMid(c1, c3);
  GRID_COLOUR(4) = CMid(c1, c2);
  GridTransform(9, 0);
  Grid3x3Centre();

  pf = LISTS + ((poly - h->pbase) >> 4);
  mask = NeighbourByte(pf, w2, 1) | NeighbourByte(pf, w2 << 12, 1) << 8 |
         NeighbourByte(pf, w3, 1) << 16 | NeighbourByte(pf, w3 << 12, 1) << 24;
  tex = MIPS_KUSEG(hqtex + (w2 & 0x7F) * 0xA8);
  for (e = ADDR(D_8006CF98); mask; mask >>= 8) {
    u32 b = mask & 0xFF;
    e += 0xC;
    if (b)
      fp = EdgeTriangle(fp, ot, e - 0xC, tex, w3, 0x8000000);
  }

  for (k = 0; k < 4; k++) {
    const u32 g = SC_TABLE(AT32(ADDR(D_8006CF48) + k * 4)), uvp = tex + 8 + k * 8;
    u32 f0 = AT32(g + 0x4), f1 = AT32(g + 0x14), f2 = AT32(g + 0x34), f3 = AT32(g + 0x44);
    u32 uvw0 = AT32(uvp), uvw1, zs, xy0, xy1, xy2, xy3;
    if (f0 & f1 & f2 & f3 & 0xF000)
      continue;
    uvw1 = AT32(uvp + 4);
    zs = (f0 & 0xFFF) + (f1 & 0xFFF) + (f2 & 0xFFF) + (f3 & 0xFFF);
    xy0 = AT32(g);
    xy1 = AT32(g + 0x10);
    xy2 = AT32(g + 0x30);
    xy3 = AT32(g + 0x40);
    if (err && PieceQuadBack(w3, xy0, xy1, xy2, xy3)) {
      AT32(fp + 0x8) = xy0; /* the asm's store in the branch's delay slot */
      continue;
    }
    {
      u32 *r = nd_open(4), uv[4];
      if (r) { /* D86: the record from the values, the piece's stores skipped */
        PieceQuadUVsTo(uv, uvw0, uvw1, 0x1F00, 0x1F1F);
        nd_mk_gt4(r, AT32(g + 0x8), xy0, uv[0], AT32(g + 0x18), xy1, uv[1], AT32(g + 0x38), xy2,
                  uv[2], AT32(g + 0x48), xy3, uv[3]);
        nd_put(r, ot + PieceSlot(zs, w3), fp);
        fp += 0x34;
        continue;
      }
    }
    AT32(fp + 0x8) = xy0;
    AT32(fp + 0x14) = xy1;
    AT32(fp + 0x20) = xy2;
    AT32(fp + 0x2C) = xy3;
    AT32(fp + 0x4) = AT32(g + 0x8);
    AT32(fp + 0x10) = AT32(g + 0x18);
    AT32(fp + 0x1C) = AT32(g + 0x38);
    AT32(fp + 0x28) = AT32(g + 0x48);
    PieceQuadUVs(fp, uvw0, uvw1, 0x1F00, 0x1F1F);
    AT32(fp) = 0xC000000;
    ND_OT(gt4, ot + PieceSlot(zs, w3), fp);
    fp += 0x34;
  }
  return fp;
}

/* A triangle piece's UVs: a UV pair of the texture record picked by the
 * piece and the polygon's rotation, plus per-corner offsets. The asm writes
 * them before it tests the piece. */
static inline void PieceTriUVs(u32 fp, u32 w, u32 rot, u32 rtab, u32 wmask, u32 uvp) {
  u32 q = uvp + (u32)(s32)(s8)AT8(rtab + rot + (w & wmask));
  u32 q1 = AT32(q + 4), pt, q0, pw, ph;
  pt = ((((rot + w) & 3) << 7) + ((q1 >> 25) & 0x78)) + ADDR(D_8006D3C8);
  q0 = AT32(q);
  pw = AT32(pt);
  ph = (u32)(s32)(s16)AT16(pt + 4);
  AT32(fp + 0xC) = (pw & 0xFFFF) + q0;
  AT32(fp + 0x18) = (u32)((s32)pw >> 16) + q1;
  AT32(fp + 0x24) = ph + q0;
}

/* 2x2 subdivision of a triangle: four GT3s, plus edge GT3s. */
static u32 Subdiv2x2Tri(u32 fp, u32 ot, u32 poly, u32 err, const SubdivSector *h, u32 hqtex) {
  const u32 w0 = AT32(poly), w1 = AT32(poly + 4);
  u32 v0, v1, v2, w2, w3, code, c0, c1, c2, pf, mask, tex, e, k, rot, uvp;
  v0 = PolyVertex(h, w0, 0);
  v1 = PolyVertex(h, w0, 1);
  v2 = PolyVertex(h, w0, 2);
  w2 = AT32(poly + 8);
  w3 = AT32(poly + 12);
  GridTri2(0, SubZ(v0, h), SubZ(v1, h), SubZ(v2, h));
  GridTri2(1, SubX(v0, h), SubX(v1, h), SubX(v2, h));
  GridTri2(2, SubY(v0, h), SubY(v1, h), SubY(v2, h));
  code = 0x34000000;
  if (w2 & 0x80)
    code += 0x2000000;
  c2 = PolyColour(h, w1, 2) + code;
  c1 = PolyColour(h, w1, 1) + code;
  c0 = PolyColour(h, w1, 0) + code;
  GRID_COLOUR(5) = c2;
  GRID_COLOUR(2) = c1;
  GRID_COLOUR(0) = c0;
  c0 &= COLOUR_HALF_MASK;
  c1 &= COLOUR_HALF_MASK;
  c2 &= COLOUR_HALF_MASK;
  GRID_COLOUR(1) = CMid(c0, c1);
  GRID_COLOUR(3) = CMid(c0, c2);
  GRID_COLOUR(4) = CMid(c1, c2);
  GridTransform(6, 0);

  pf = LISTS + ((poly - h->pbase) >> 4);
  mask = NeighbourByte(pf, w2, 1) | NeighbourByte(pf, w3 << 12, 1) << 8 |
         NeighbourByte(pf, w3, 1) << 16;
  tex = MIPS_KUSEG(hqtex + (w2 & 0x7F) * 0xA8);
  rot = (w2 >> 8) & 3;
  for (e = ADDR(D_8006D138) + ((w2 & 0x300) >> 3) + ((w2 & 0x300) >> 6); mask; mask >>= 8) {
    u32 b = mask & 0xFF;
    e += 0xC;
    if (b)
      fp = EdgeTriangle(fp, ot, e - 0xC, tex, w3, 0);
  }

  uvp = tex + 8;
  for (k = 0; k < 16; k += 4) {
    const u32 w = AT32(ADDR(D_8006D0E8) + k);
    const u32 pa = SC((w >> 20) & 0xFF0), pb = SC((w >> 12) & 0xFF0), pc = SC((w >> 4) & 0xFF0);
    u32 fa, fb, fc, zs, xya, xyb, xyc;
    PieceTriUVs(fp, w, rot, ADDR(D_8006D378), 0xC, uvp);
    fa = AT32(pa + 4);
    fb = AT32(pb + 4);
    fc = AT32(pc + 4);
    if (fa & fb & fc & 0xF000)
      continue;
    zs = (fa & 0xFFF) + (fb & 0xFFF) + (fc & 0xFFF) + (fc & 0xFFF);
    xya = AT32(pa);
    xyb = AT32(pb);
    xyc = AT32(pc);
    if (err && PieceBack(w3, xya, xyb, xyc)) {
      AT32(fp + 0x8) = xya;
      continue;
    }
    AT32(fp + 0x8) = xya;
    AT32(fp + 0x14) = xyb;
    AT32(fp + 0x20) = xyc;
    AT32(fp + 0x4) = AT32(pa + 8);
    AT32(fp + 0x10) = AT32(pb + 8);
    AT32(fp + 0x1C) = AT32(pc + 8);
    AT32(fp) = 0x9000000;
    ND_OT(gt3, ot + PieceSlot(zs, w3), fp);
    fp += 0x28;
  }
  return fp;
}

static u32 Subdiv2x2Pass(u32 fp, u32 ot) {
  const u32 hqtex = AT32(ADDR(g_Environment) + 0x1C); /* m_HQTexturePointer */
  u32 list = LIST_LOW, e;
  SubdivSector h = {0, 0, 0, 0, 0, 0};
  while ((e = SubdivNext(&list, fp, &h)) != 0) {
    u32 poly = MIPS_KUSEG((e >> 2) << 2);
    if (e & 2)
      fp = Subdiv2x2Tri(fp, ot, poly, e & 1, &h, hqtex);
    else
      fp = Subdiv2x2Quad(fp, ot, poly, e & 1, &h, hqtex);
  }
  return fp;
}

/* ===================================================================== */
/* 4x4 subdivision                                                        */
/* ===================================================================== */

/* -LIM < A - B < LIM */
static inline int Within(u32 a, u32 b, u32 lim) {
  return (s32)(a - b - lim) < 0 && (s32)(a - b - lim + 2 * lim) > 0;
}
static inline u32 GridY(u32 g) { return (u32)(s32)(s16)AT16(g + 2); }
static inline u32 GridX(u32 g) { return (u32)(s32)(s16)AT16(g); }

/* A piece still too large on screen goes on the last list (the asm writes
 * the list's next word even when it then drops a piece of depth 0). */
static inline int QueueLast(u32 fp, u32 zs) {
  u32 q = AT32(SC(SC_LAST_END));
  AT32(MIPS_KUSEG(q)) = fp;
  if (!zs)
    return 0;
  AT32(SC(SC_LAST_END)) = q + 4;
  return 1;
}

/* #229: a world piece's anchor for the vertex cache, from its primitive at
 * PRIM (a GT3, or with N 4 a GT4): its corners' keys and u/v mixed
 * (psx_vcache.h VCD_PIECE_V), as the cache's walk mixes them */
static inline u32 PieceAnchor(u32 prim, u32 n) {
  u32 a = VCD_PIECE_V(AT32(prim + 0x8), AT16(prim + 0xC), 0) ^
          VCD_PIECE_V(AT32(prim + 0x14), AT16(prim + 0x18), 1) ^
          VCD_PIECE_V(AT32(prim + 0x20), AT16(prim + 0x24), 2);
  if (n == 4)
    a ^= VCD_PIECE_V(AT32(prim + 0x2C), AT16(prim + 0x30), 3);
  return a;
}

/* #217: a piece queued for the last list names each corner I for the
 * vertex cache by the projection that made it, P projections back (its
 * grid's points are projected in order, and nothing is projected after
 * them before the piece is queued), under the piece's first vertex's key
 * and I (psx_vcache.h VCD_SELF, VCD_CORNER). SplitMid's points then still
 * find their ends where a corner's key names no single point: the GTE
 * clamps a corner far off screen to the screen's limit, a key other
 * clamped points share. #229: a corner GridCorrect moved (no entry at its
 * key, or another point's) is named by that projection too, apart from the
 * hand-overs (psx_vcache.h VCD_EDGE). Nothing the game reads changes. */
static inline void NameCorner(u32 xy, u32 anchor, u32 i, u32 p) {
  PSX_VC_DERIVE(VCD(VCD_PERSP, VCD_ENV_SPLIT) | VCD_SELF, xy, xy, VCD_CORNER(anchor, i), (int)p, 0);
}

/* The last list's words (its pieces) end with D_8006FCF4's space (the original's symbol map) */
#define LISTS_SIZE 0x31A0
#define LAST_MAX ((LISTS_SIZE - 0x2000) / 4)

/* #400: a queued piece's corners in 3D, by its place in the list: the grid's
 * points, and a split point the mean of its edge's two. Past LAST_MAX (the
 * asm has no bound) a piece's corners are looked up. The renderer's own, as
 * s_last_off.
 *
 * A piece with a corner behind the eye is split there too, however small it
 * looks: that corner's pixel is the GTE's limit, not its place, so drawn
 * whole it would leave a gap beside a piece that is handed over. The asm also
 * drops pieces beside the eye that are in view (NearSeen), a gap too: those are
 * taken back. Neither is on the asm's list, so they have their own (s_eye), not
 * D_8006FCF4's room, which the asm's pieces need, and their records hang from
 * their own primitive (SplitChain). A piece the asm draws has that primitive
 * already; one taken back needs it, 0x34 or 0x28 bytes of the game's primitive
 * memory (s_lost), EYE_MAX a draw at most and only while the buffer has room
 * (LostRoom). Without room there, here, in the record pool or in the hand-over
 * set each is what it is in the asm: drawn whole, or dropped. */
enum { EYE_MAX = 32, NEAR_NONE = -1 };
static u32 s_eye[EYE_MAX + SPLIT_GUARD], s_eyes;
static float s_last_at[LAST_MAX + EYE_MAX][4][3];

/* Room for a piece taken back: what the frame may still write after it stays
 * free, as much as the draw distance's bound leaves (lod.c ENV_MARGIN: the rest
 * of a sector, and the most measured after the world). The asm has no bound. */
enum { LOST_LEAVE = 0xB000 };
static int LostRoom(u32 fp) {
  const u32 end = AT32(ADDR(D_80075780));
  return SPLIT_MUTANT(17) || (end > fp && end - fp >= 0x34 + LOST_LEAVE);
}

/* The piece at fp, queued (!small) or small, eye: 0, 1 a corner has depth 0, or
 * the packet's bytes: the asm drops it. Its place in s_last_at, or NEAR_NONE */
static inline int NearPiece(u32 fp, int small, u32 eye) {
  if (__builtin_expect(!s_near, 1))
    return NEAR_NONE;
  if (!small) {
    const u32 n = (AT32(SC(SC_LAST_END)) - 4 - LIST_LOW) >> 2;
    return n < LAST_MAX ? (int)n : NEAR_NONE;
  }
  if (!eye || (s_eyes >= EYE_MAX && !SPLIT_MUTANT(8)))
    return NEAR_NONE;
  if (SPLIT_MUTANT(7))
    QueueLast(fp, 1);
  s_eye[s_eyes] = fp | (eye > 1);
  s_lost += eye > 1 ? eye : 0;
  return (int)(LAST_MAX + s_eyes++);
}

/* 1 if a piece the asm drops can be in view: grid points g. The asm goes by
 * pixels: it counts a point behind the eye as off every side of the screen,
 * and takes the piece's winding from the GTE's limit pixels. Here both come
 * from the points in 3D: all beyond one plane through the eye and an edge of
 * the screen, or all behind the eye; and the sign of their volume with the
 * eye, which for points before it is that of their pixels' winding (w3: the
 * polygon's flags, as PieceBack's). */
static __attribute__((noinline)) int NearSeen(const u32 *g, u32 n, u32 w3) {
  const double h = s_proj.h, ox = s_proj.ofx / 65536.0, oy = s_proj.ofy / 65536.0;
  double p[4][3];
  u32 off = 31, k, c;
  for (k = 0; k < n; k++) {
    double x, y, z;
    for (c = 0; c < 3; c++)
      p[k][c] = (double)s_grid_at[g[k]][c];
    z = p[k][2], x = p[k][0] * h + ox * z, y = p[k][1] * h + oy * z;
    off &= SPLIT_MUTANT(15) && z <= 0 ? 31 : (u32)(x <= 0) | (u32)(x >= 512 * z) << 1 | (u32)(y <= 0) << 2 | (u32)(y >= 256 * z) << 3 |
           (u32)(z <= 0) << 4;
  }
  if (off)
    return 0;
  if (w3 & 4)
    return 1;
  for (k = 0; k + 3 <= n; k++) { /* a quad's halves are (0, 1, 2) and (3, 2, 1) */
    const double *const a = p[k ? 3 : 0], *const b = p[k ? 2 : 1], *const d = p[k ? 1 : 2];
    const double side = SPLIT_MUTANT(16) && (a[2] <= 0) != ((b[2] <= 0) != (d[2] <= 0)) ? -1 : 1;
    const double v = a[0] * (b[1] * d[2] - b[2] * d[1]) - a[1] * (b[0] * d[2] - b[2] * d[0]) +
                     a[2] * (b[0] * d[1] - b[1] * d[0]);
    if ((w3 & 2 ? v < 0 : v > 0) != (side < 0))
      return 1;
  }
  return 0;
}
static inline void NearCorner(int at, u32 i, u32 g) {
  u32 c;
  for (c = 0; c < 3; c++) {
    const long long v = s_grid_at[g][c];
    s_last_at[at][i][c] = (float)(s32)(v >> 16) + (float)(s32)(v & 0xFFFF) * (1.0f / 65536);
  }
}

static int QuadSeen(u32 fp, u32 g, u32 w3) {
  const u32 k = (g - GRID(0)) >> 4, at[4] = {k, k + 1, k + 5, k + 6};
  return LostRoom(fp) && NearSeen(at, 4, w3);
}

static u32 Subdiv4x4Quad(u32 fp, u32 ot, u32 poly, u32 err, const SubdivSector *h, u32 hqtex) {
  const u32 w0 = AT32(poly), w1 = AT32(poly + 4);
  u32 v0, v1, v2, v3, w2, w3, code, c0, c1, c2, c3, cc, m, pf, mask, tex, e, k;
  v0 = PolyVertex(h, w0, 0);
  v1 = PolyVertex(h, w0, 1);
  v2 = PolyVertex(h, w0, 2);
  v3 = PolyVertex(h, w0, 3);
  w2 = AT32(poly + 8);
  w3 = AT32(poly + 12);
  Grid5x5(0, SubZ(v0, h), SubZ(v1, h), SubZ(v2, h), SubZ(v3, h));
  Grid5x5(1, SubX(v0, h), SubX(v1, h), SubX(v2, h), SubX(v3, h));
  Grid5x5(2, SubY(v0, h), SubY(v1, h), SubY(v2, h), SubY(v3, h));
  code = 0x3C000000;
  if (w2 & 0x80)
    code += 0x2000000;
  c3 = PolyColour(h, w1, 3) + code;
  c2 = PolyColour(h, w1, 2) + code;
  c1 = PolyColour(h, w1, 1) + code;
  c0 = PolyColour(h, w1, 0) + code;
  GRID_COLOUR(24) = c3;
  GRID_COLOUR(20) = c2;
  GRID_COLOUR(4) = c1;
  GRID_COLOUR(0) = c0;
  c3 &= COLOUR_HALF_MASK;
  c2 &= COLOUR_HALF_MASK;
  c1 &= COLOUR_HALF_MASK;
  c0 &= COLOUR_HALF_MASK;
  cc = CMid(c1, c2);
  GRID_COLOUR(12) = cc;
  cc &= COLOUR_HALF_MASK;
  m = CMid(c0, c1);
  GRID_COLOUR(2) = m;
  m &= COLOUR_HALF_MASK;
  GRID_COLOUR(1) = CMid(c0, m);
  GRID_COLOUR(3) = CMid(c1, m);
  GRID_COLOUR(7) = CMid(cc, m);
  m = CMid(c0, c2);
  GRID_COLOUR(10) = m;
  m &= COLOUR_HALF_MASK;
  GRID_COLOUR(5) = CMid(c0, m);
  GRID_COLOUR(15) = CMid(c2, m);
  GRID_COLOUR(11) = CMid(cc, m);
  m = CMid(c1, c3);
  GRID_COLOUR(14) = m;
  m &= COLOUR_HALF_MASK;
  GRID_COLOUR(9) = CMid(c1, m);
  GRID_COLOUR(19) = CMid(c3, m);
  GRID_COLOUR(13) = CMid(cc, m);
  m = CMid(c2, c3);
  GRID_COLOUR(22) = m;
  m &= COLOUR_HALF_MASK;
  GRID_COLOUR(21) = CMid(c2, m);
  GRID_COLOUR(23) = CMid(c3, m);
  GRID_COLOUR(17) = CMid(cc, m);
  GRID_COLOUR(6) = CMid(c0, cc);
  GRID_COLOUR(8) = CMid(c1, cc);
  GRID_COLOUR(16) = CMid(c2, cc);
  GRID_COLOUR(18) = CMid(c3, cc);
  GridTransform(25, 1);
  Grid5x5Inner();

  pf = LISTS + ((poly - h->pbase) >> 4);
  mask = NeighbourByte(pf, w2, 3) | NeighbourByte(pf, w2 << 12, 3) << 8 |
         NeighbourByte(pf, w3, 3) << 16 | NeighbourByte(pf, w3 << 12, 3) << 24;
  tex = MIPS_KUSEG(hqtex + (w2 & 0x7F) * 0xA8);
  for (e = ADDR(D_8006CFC8); mask; mask >>= 8) {
    u32 b = mask & 0xFF;
    e += 0x24;
    if (!b)
      continue;
    fp = EdgeTriangle(fp, ot, e - 0x24, tex, w3, 0x8000000);
    fp = EdgeTriangle(fp, ot, e - 0x18, tex, w3, 0x8000000);
    if (b & 1)
      fp = EdgeTriangle(fp, ot, e - 0xC, tex, w3, 0x8000000);
  }

  for (k = 0; k < 16; k++) {
    const u32 g = SC_TABLE(AT32(ADDR(D_8006CF58) + k * 4)), uvp = tex + 0x28 + k * 8;
    u32 f0 = AT32(g + 0x4), f1 = AT32(g + 0x14), f2 = AT32(g + 0x54), f3 = AT32(g + 0x64);
    u32 uvw0 = AT32(uvp), uvw1, zs, xy0, xy1, xy2, xy3;
    int small, near;
    u32 lost = 0; /* #400: its bytes: the asm drops it, though it can be in view */
    if (f0 & f1 & f2 & f3 & 0xF000) {
      if (__builtin_expect(!s_near, 1) || !err || !QuadSeen(fp, g, w3))
        continue;
      lost = 0x34;
    }
    uvw1 = AT32(uvp + 4);
    zs = (f0 & 0xFFF) + (f1 & 0xFFF) + (f2 & 0xFFF) + (f3 & 0xFFF);
    AT32(fp + 0x4) = AT32(g + 0x8);
    AT32(fp + 0x10) = AT32(g + 0x18);
    AT32(fp + 0x1C) = AT32(g + 0x58);
    AT32(fp + 0x28) = AT32(g + 0x68);
    PieceQuadUVs(fp, uvw0, uvw1, 0xF00, 0xF0F);
    xy0 = AT32(g);
    xy1 = AT32(g + 0x10);
    xy2 = AT32(g + 0x50);
    xy3 = AT32(g + 0x60);
    if (err && !lost && PieceQuadBack(w3, xy0, xy1, xy2, xy3)) {
      if (__builtin_expect(!s_near, 1) || !QuadSeen(fp, g, w3)) {
        AT32(fp + 0x8) = xy0;
        continue;
      }
      lost = 0x34;
    }
    AT32(fp + 0x8) = xy0;
    AT32(fp + 0x14) = xy1;
    AT32(fp + 0x20) = xy2;
    AT32(fp + 0x2C) = xy3;
    {
      const u32 ya = GridY(g), yb = GridY(g + 0x10), yc = GridY(g + 0x50), yd = GridY(g + 0x60);
      const u32 xa = GridX(g), xb = GridX(g + 0x10), xc = GridX(g + 0x50), xd = GridX(g + 0x60);
      small = Within(ya, yb, 0x200) && Within(ya, yc, 0x200) && Within(yb, yc, 0x200) &&
              Within(yb, yd, 0x200) && Within(yc, yd, 0x200) && Within(xa, xb, 0x400) &&
              Within(xa, xc, 0x400) && Within(xb, xc, 0x400) && Within(xb, xd, 0x400) &&
              Within(xc, xd, 0x400);
      small |= lost != 0; /* (the game's list is for the asm's own pieces) */
      if (small ? !zs : !QueueLast(fp, zs))
        continue;
    }
    if (!small) { /* #217: its corners, grid points gi, gi + 1, gi + 5, gi + 6 of 25 */
      const u32 gi = (g - GRID(0)) >> 4, an = PieceAnchor(fp, 4); /* (#229) */
      NameCorner(xy0, an, 0, 24 - gi);
      NameCorner(xy1, an, 1, 23 - gi);
      NameCorner(xy2, an, 2, 19 - gi);
      NameCorner(xy3, an, 3, 18 - gi);
    }
    /* #400 */
    near = NearPiece(fp, small, lost ? lost : !(f0 & 0xFFF) || !(f1 & 0xFFF) || !(f2 & 0xFFF) || !(f3 & 0xFFF));
    if (__builtin_expect(lost, 0) && near == NEAR_NONE)
      continue;
    if (__builtin_expect(near != NEAR_NONE, 0)) {
      const u32 gi = (g - GRID(0)) >> 4;
      NearCorner(near, 0, gi);
      NearCorner(near, 1, gi + 1);
      NearCorner(near, 2, gi + 5);
      NearCorner(near, 3, gi + 6);
    }
    AT32(fp) = 0xC000000;
    /* a piece SplitLast splits stays a primitive: it reads it back */
    if (small && near == NEAR_NONE) {
      if (__builtin_expect(s_whole != NULL, 0))
        WholeDepth(g, g + 0x10, g + 0x50, g + 0x60, 4);
      ND_OT(gt4, ot + PieceSlot(zs, w3), fp);
    } else
      OtAppend(ot + PieceSlot(zs, w3), fp);
    fp += 0x34;
  }
  return fp;
}

static int TriSeen(u32 fp, u32 pa, u32 pb, u32 pc, u32 w3) {
  const u32 at[3] = {(pa - GRID(0)) >> 4, (pb - GRID(0)) >> 4, (pc - GRID(0)) >> 4};
  return LostRoom(fp) && NearSeen(at, 3, w3);
}

static u32 Subdiv4x4Tri(u32 fp, u32 ot, u32 poly, u32 err, const SubdivSector *h, u32 hqtex) {
  const u32 w0 = AT32(poly), w1 = AT32(poly + 4);
  u32 v0, v1, v2, w2, w3, code, c0, c1, c2, m01, m02, m12, pf, mask, tex, e, k, rot, uvp;
  v0 = PolyVertex(h, w0, 0);
  v1 = PolyVertex(h, w0, 1);
  v2 = PolyVertex(h, w0, 2);
  w2 = AT32(poly + 8);
  w3 = AT32(poly + 12);
  GridTri4(0, SubZ(v0, h), SubZ(v1, h), SubZ(v2, h));
  GridTri4(1, SubX(v0, h), SubX(v1, h), SubX(v2, h));
  GridTri4(2, SubY(v0, h), SubY(v1, h), SubY(v2, h));
  code = 0x34000000;
  if (w2 & 0x80)
    code += 0x2000000;
  c2 = PolyColour(h, w1, 2) + code;
  c1 = PolyColour(h, w1, 1) + code;
  c0 = PolyColour(h, w1, 0) + code;
  GRID_COLOUR(14) = c2;
  GRID_COLOUR(4) = c1;
  GRID_COLOUR(0) = c0;
  c2 &= COLOUR_HALF_MASK;
  c1 &= COLOUR_HALF_MASK;
  c0 &= COLOUR_HALF_MASK;
  m01 = CMid(c0, c1);
  GRID_COLOUR(2) = m01;
  m01 &= COLOUR_HALF_MASK;
  GRID_COLOUR(1) = CMid(c0, m01);
  GRID_COLOUR(3) = CMid(c1, m01);
  m02 = CMid(c0, c2);
  GRID_COLOUR(9) = m02;
  m02 &= COLOUR_HALF_MASK;
  GRID_COLOUR(5) = CMid(c0, m02);
  GRID_COLOUR(12) = CMid(c2, m02);
  m12 = CMid(c1, c2);
  GRID_COLOUR(11) = m12;
  m12 &= COLOUR_HALF_MASK;
  GRID_COLOUR(8) = CMid(c1, m12);
  GRID_COLOUR(13) = CMid(c2, m12);
  GRID_COLOUR(6) = CMid(c0, m12);
  GRID_COLOUR(7) = CMid(c1, m02);
  GRID_COLOUR(10) = CMid(c2, m01);
  GridTransform(15, 1);

  pf = LISTS + ((poly - h->pbase) >> 4);
  mask = NeighbourByte(pf, w2, 3) | NeighbourByte(pf, w3 << 12, 3) << 8 |
         NeighbourByte(pf, w3, 3) << 16;
  tex = MIPS_KUSEG(hqtex + (w2 & 0x7F) * 0xA8);
  for (e = ADDR(D_8006D1C8) + ((w2 & 0x300) >> 8) * 0x6C; mask; mask >>= 8) {
    u32 b = mask & 0xFF;
    e += 0x24;
    if (!b)
      continue;
    fp = EdgeTriangle(fp, ot, e - 0x24, tex, w3, 0);
    fp = EdgeTriangle(fp, ot, e - 0x18, tex, w3, 0);
    if (b & 1)
      fp = EdgeTriangle(fp, ot, e - 0xC, tex, w3, 0);
  }

  rot = (w2 >> 8) & 3;
  uvp = tex + 0x28;
  for (k = 0; k < 64; k += 4) {
    const u32 w = AT32(ADDR(D_8006D0F8) + k);
    const u32 pa = SC((w >> 20) & 0xFF0), pb = SC((w >> 12) & 0xFF0), pc = SC((w >> 4) & 0xFF0);
    u32 fa, fb, fc, zs, xya, xyb, xyc;
    int small, near;
    u32 lost = 0;
    PieceTriUVs(fp, w, rot, ADDR(D_8006D388), 0x3C, uvp);
    fa = AT32(pa + 4);
    fb = AT32(pb + 4);
    fc = AT32(pc + 4);
    if (fa & fb & fc & 0xF000) {
      if (__builtin_expect(!s_near, 1) || !err || !TriSeen(fp, pa, pb, pc, w3))
        continue;
      lost = 0x28; /* #400 */
    }
    AT32(fp + 0x4) = AT32(pa + 8);
    AT32(fp + 0x10) = AT32(pb + 8);
    AT32(fp + 0x1C) = AT32(pc + 8);
    zs = (fa & 0xFFF) + (fb & 0xFFF) + (fc & 0xFFF) + (fc & 0xFFF);
    xya = AT32(pa);
    xyb = AT32(pb);
    xyc = AT32(pc);
    if (err && !lost && PieceBack(w3, xya, xyb, xyc)) {
      if (__builtin_expect(!s_near, 1) || !TriSeen(fp, pa, pb, pc, w3)) {
        AT32(fp + 0x8) = xya;
        continue;
      }
      lost = 0x28;
    }
    AT32(fp + 0x8) = xya;
    AT32(fp + 0x14) = xyb;
    AT32(fp + 0x20) = xyc;
    {
      const u32 ya = GridY(pa), yb = GridY(pb), yc = GridY(pc);
      const u32 xa = GridX(pa), xb = GridX(pb), xc = GridX(pc);
      small = Within(ya, yb, 0x200) && Within(ya, yc, 0x200) && Within(yb, yc, 0x200) &&
              Within(xa, xb, 0x400) && Within(xa, xc, 0x400) && Within(xb, xc, 0x400);
      small |= lost != 0;
      if (small ? !zs : !QueueLast(fp, zs))
        continue;
    }
    if (!small) { /* #217: its corners, of the grid's 15 points */
      const u32 an = PieceAnchor(fp, 3); /* (#229) */
      NameCorner(xya, an, 0, 14 - ((pa - GRID(0)) >> 4));
      NameCorner(xyb, an, 1, 14 - ((pb - GRID(0)) >> 4));
      NameCorner(xyc, an, 2, 14 - ((pc - GRID(0)) >> 4));
    }
    /* #400 */
    near = NearPiece(fp, small, lost ? lost : !(fa & 0xFFF) || !(fb & 0xFFF) || !(fc & 0xFFF));
    if (__builtin_expect(lost, 0) && near == NEAR_NONE)
      continue;
    if (__builtin_expect(near != NEAR_NONE, 0)) {
      NearCorner(near, 0, (pa - GRID(0)) >> 4);
      NearCorner(near, 1, (pb - GRID(0)) >> 4);
      NearCorner(near, 2, (pc - GRID(0)) >> 4);
    }
    AT32(fp) = 0x9000000;
    if (small && near == NEAR_NONE) {
      if (__builtin_expect(s_whole != NULL, 0))
        WholeDepth(pa, pb, pc, 0, 3);
      ND_OT(gt3, ot + PieceSlot(zs, w3), fp);
    } else
      OtAppend(ot + PieceSlot(zs, w3), fp);
    fp += 0x28;
  }
  return fp;
}

/* The 4x4 list holds both: quads in one pass, then triangles in another. */
static u32 Subdiv4x4Pass(u32 fp, u32 ot, int triangles) {
  const u32 hqtex = AT32(ADDR(g_Environment) + 0x1C);
  u32 list = LIST_4X4, e;
  SubdivSector h = {0, 0, 0, 0, 0, 0};
  while ((e = SubdivNext(&list, fp, &h)) != 0) {
    u32 poly;
    if (!(e & 2) != !triangles)
      continue;
    poly = MIPS_KUSEG((e >> 2) << 2);
    if (triangles)
      fp = Subdiv4x4Tri(fp, ot, poly, e & 1, &h, hqtex);
    else
      fp = Subdiv4x4Quad(fp, ot, poly, e & 1, &h, hqtex);
  }
  return fp;
}

/* ===================================================================== */
/* 5. The last list: split each primitive in place                        */
/* ===================================================================== */

static inline u32 ScreenFlags(u32 sxy) {
  u32 f = 0;
  if ((s32)(sxy - 0x10000u) <= 0)
    f |= 1;
  if ((s32)(sxy - 0x1000000u) >= 0)
    f |= 2;
  if ((s32)(sxy << 16) <= 0)
    f |= 4;
  if ((s32)((sxy << 16) - 0x2000000u) >= 0)
    f |= 8;
  return f;
}

/* Grid points here: SXY (+0), colour (+4), UV (+8, half), flags (+0xF).
 * #189: the midpoint's texture coordinates are the corners' halfway, which
 * belong to the 3D midpoint; the vertex cache is told so and draws the
 * vertex there. #217: ANCHOR, the primitive's first vertex's key, under
 * which its corners were named (NameCorner; VCD_OWN), IA and IB the ends'
 * corner numbers. #400: a piece of s_eye's isn't named (NAME 0): its corners
 * are handed over, or it isn't split. */
static inline void SplitMid(int name, u32 k, u32 xya, u32 xyb, u32 ca, u32 cb, u32 anchor, u32 ia, u32 ib) {
  const u16 mx = (u16)Mid((u32)(s32)(s16)xya, (u32)(s32)(s16)xyb);
  const u16 my = (u16)Mid((u32)((s32)xya >> 16), (u32)((s32)xyb >> 16));
  GRID_C(k, 0) = mx;
  GRID_C(k, 1) = my;
  AT32(GRID(k) + 4) = CMid(ca & COLOUR_HALF_MASK, cb & COLOUR_HALF_MASK);
  if (name)
    PSX_VC_DERIVE(VCD(VCD_PERSP, VCD_ENV_SPLIT) | VCD_OWN | VCD_ENDS(ia, ib), (u32)mx | (u32)my << 16,
                  xya, xyb, 2048, (int)anchor);
}
static inline void SplitMidUV(u32 k, u32 ua, u32 ub) {
  AT16(GRID(k) + 8) = (u16)(((ua & 0xFF00) + (ub & 0xFF00)) >> 1);
  AT8(GRID(k) + 8) = (u8)(((ua & 0xFF) + (ub & 0xFF)) >> 1);
}

/* #217: a split primitive's grid points' corner numbers; #229: a split
 * point's its edge's (VCD_EDGE: 4 and up), as SplitMid passes them */
static const u8 k_corner4[9] = {0, VCD_EDGE(0, 1), 1, VCD_EDGE(0, 2), VCD_EDGE(1, 2),
                                VCD_EDGE(1, 3), 2, VCD_EDGE(2, 3), 3};
static const u8 k_corner3[6] = {0, VCD_EDGE(0, 1), 1, VCD_EDGE(0, 2), VCD_EDGE(1, 2), 2};

/* #399: which sides of the screen a split primitive's grid points are off
 * (ScreenFlags), with the wobble fix on. The cache draws a split point at its
 * edge's middle in 3D (#189), which can be on the screen where the middle of
 * the edge's pixels, the asm's, is off it: dropped by that, a piece in view
 * was missing. So a split point is off a side only when both ends of its edge
 * are; a corner's sides are its pixel's, as before.
 *
 * No piece in view is dropped then. Off a side, a corner lies beyond the
 * plane through the eye and that edge of the screen. That holds behind the
 * camera and close to it too: the GTE's quotient h / z stops just under 2
 * there, so the pixel is the screen's centre plus twice the point's x or y,
 * and off a side only when the point itself is out on that side. The middle
 * of two points beyond a plane is beyond it, and so is all between three.
 * (The asm counts pixel 0 as off, so a piece can still miss its last pixel at
 * the left or the top, as in every pass.)
 *
 * A GT3 queued again keeps its corners' sides here, by its place in the list:
 * its keys no longer tell which of them were split points. The list's words
 * end with D_8006FCF4's space; past that (the asm has no bound) a piece's
 * corners count as on the screen. Its own memory, nothing the game reads, and
 * the presenter's build has its own. */
static u16 s_last_off[LAST_MAX + SPLIT_GUARD]; /* 4 bits a corner */

static void SplitSides(u32 n, u32 at, u32 queued) {
  static const u8 k_ends4[5][3] = {{1, 0, 2}, {3, 0, 6}, {4, 2, 6}, {5, 2, 8}, {7, 6, 8}};
  static const u8 k_ends3[3][3] = {{1, 0, 2}, {3, 0, 5}, {4, 2, 5}};
  const u8(*e)[3] = n == 9 ? k_ends4 : k_ends3;
  u32 k;
  if (at >= queued && !SPLIT_MUTANT(4)) { /* SplitLast's own, a GT3 */
    const u32 off = at < LAST_MAX ? s_last_off[at] : 0;
    AT8(GRID(0) + 0xF) = (u8)(off & 15);
    AT8(GRID(2) + 0xF) = (u8)(off >> 4 & 15);
    AT8(GRID(5) + 0xF) = (u8)(off >> 8 & 15);
  }
  for (k = 0; k < (n == 9 ? 5u : 3u); k++) {
    const u8 a = AT8(GRID(e[k][1]) + 0xF), b = AT8(GRID(e[k][2]) + 0xF);
    AT8(GRID(e[k][0]) + 0xF) = (u8)(SPLIT_MUTANT(2) ? 0 : SPLIT_MUTANT(3) ? a | b : a & b);
    if (SPLIT_MUTANT(6) && (GridX(GRID(e[k][1])) + 1023u > 2045u || GridX(GRID(e[k][2])) + 1023u > 2045u))
      AT8(GRID(e[k][0]) + 0xF) = 15; /* an end at the GTE's limit taken as off every side */
  }
}

/* #400: the split primitive's grid in 3D (pt), from its place in s_last_at,
 * and, handed over, its entries from FIRST on */
static void SplitPlaces(VcHand *hand, u32 at, u32 n, float pt[9][3], u32 first) {
  static const u8 k_ends4[5][3] = {{1, 0, 2}, {3, 0, 6}, {4, 2, 6}, {5, 2, 8}, {7, 6, 8}};
  static const u8 k_ends3[3][3] = {{1, 0, 2}, {3, 0, 5}, {4, 2, 5}};
  static const u8 k_own4[4] = {0, 2, 6, 8}, k_own3[3] = {0, 2, 5};
  const u8(*e)[3] = n == 9 ? k_ends4 : k_ends3;
  const u8 *const own = n == 9 ? k_own4 : k_own3;
  u32 k, c;
  for (k = 0; k < (n == 9 ? 4u : 3u); k++)
    memcpy(pt[own[k]], s_last_at[at][k], sizeof pt[0]);
  for (k = 0; k < (n == 9 ? 5u : 3u); k++)
    for (c = 0; c < 3; c++)
      pt[e[k][0]][c] = (pt[e[k][1]][c] + pt[e[k][SPLIT_MUTANT(12) ? 1 : 2]][c]) * 0.5f;
  for (k = 0; hand && k < n; k++)
    psx_vc_hand_eye(hand, first + k, pt[k], AT32(GRID(k)));
}

/* #400: the record just built at r hangs from the primitive at p, after the
 * one at *last: p keeps its place in its slot's chain, as the marker of them all */
static inline void SplitChain(u32 p, u32 *r, u32 *last) {
  const u32 at = nd_at(r);
  if (*last == ND_END) {
    const u32 link = AT32(p) & 0xFFFFFF;
    nd_mark(p, at);
    AT32(p) |= SPLIT_MUTANT(13) ? 0 : link;
  } else {
    g_nd.base[*last] = at;
    if (ND_SIDE_AT(p)->key == ND_SIDE_KEY(p))
      ND_SIDE_AT(p)->last = at;
  }
  *last = at;
}

static u32 SplitLast(u32 fp, u32 ot) {
  u32 list = LIST_LOW, end = AT32(SC(SC_LAST_END));
  const u32 low = list, queued0 = (end - list) >> 2;
  const int wobble_fix = __builtin_expect(g_psyxRtpDeriveHook != 0, 0) && !SPLIT_MUTANT(1);
  VcHand *hand = NULL;
  u32 eyes = 0;
  int room = 1; /* #400: from the first primitive without room on, none is handed over */
  if (__builtin_expect(s_near, 0) && (end != list || s_eyes)) {
    u32 first;
    hand = psx_vc_hand_begin(g_nd.base, (size_t)(g_nd.lim - g_nd.base) * sizeof(u32), g_nd.wp, 0, 0, 0, &first);
    if (hand) {
      g_nd.wp += VC_HAND_HEAD;
      psx_vc_hand_proj(hand, s_proj.ofx, s_proj.ofy, s_proj.h);
      psx_vc_hand_exact(hand);
    }
  }
  for (;;) {
    float pt[9][3];
    u32 entry = 0, at, last = ND_END;
    int named = 0, eye = 0;
    u32 graw, p, t3raw, t4, tbl, tend, clut, tpage, k, n;
    u32 anchor; /* #217: its first vertex's key; #229: its corners' keys and u/v mixed (PieceAnchor) */
    const u8 *corner; /* #217: each grid point's corner number (#229: a split point's edge's) */
    s32 len;
    if (!eyes && SUBDIV_FULL(fp))
      end = list;
    if (list != end) {
      at = (list - low) >> 2;
      graw = AT32(list);
      list += 4;
    } else {
      if (eyes == s_eyes)
        break;
      at = LAST_MAX + eyes; /* #400: then the pieces of s_eye */
      graw = s_eye[eyes++];
      eye = 1 + (graw & 1);
      graw &= ~1u;
    }
    if (__builtin_expect(hand != NULL, 0)) {
      const int quad = AT8(MIPS_KUSEG(graw) + 3) == 0xC;
      if (at >= LAST_MAX && !eye)
        room = 0;
      named = (room || SPLIT_MUTANT(9)) &&
              psx_vc_hand_model(hand, g_nd.wp, quad ? 9 : 6, 0,
                                (quad ? 12 : 7) * (VC_HAND_NAMES + 2 + ND_BODY(ND_K_GT3)), &entry);
      if (!named) {
        room = 0;
        psx_vc_hand_full(hand);
      }
    }
    if (__builtin_expect(eye && !named && !(SPLIT_MUTANT(10) && hand), 0)) { /* without room */
      if (eye == 2 && !SPLIT_MUTANT(14))
        AT8(MIPS_KUSEG(graw) + 3) = 0; /* dropped, as the asm does */
      continue; /* whole, as the asm draws it */
    }
    p = MIPS_KUSEG(graw);
    len = (s8)AT8(p + 3);
    AT8(p + 3) = 0;
    if (len == 0xC) {
      /* a GT4 into a 3x3 grid (0, 2, 6, 8 its corners) */
      const u32 xy0 = AT32(p + 0x8), xy1 = AT32(p + 0x14), xy2 = AT32(p + 0x20), xy3 = AT32(p + 0x2C);
      const u32 c0 = AT32(p + 0x4) - 0x8000000, c1 = AT32(p + 0x10) - 0x8000000;
      const u32 c2 = AT32(p + 0x1C) - 0x8000000, c3 = AT32(p + 0x28) - 0x8000000;
      const u32 u0 = AT32(p + 0xC), u1 = AT32(p + 0x18), u2 = AT32(p + 0x24), u3 = AT32(p + 0x30);
      anchor = PieceAnchor(p, 4); /* (#229) */
      corner = k_corner4;
      SplitMid(!eye, 1, xy0, xy1, c0, c1, anchor, 0, 1);
      SplitMid(!eye, 3, xy0, xy2, c0, c2, anchor, 0, 2);
      SplitMid(!eye, 4, xy1, xy2, c1, c2, anchor, 1, 2);
      SplitMid(!eye, 5, xy1, xy3, c1, c3, anchor, 1, 3);
      SplitMid(!eye, 7, xy2, xy3, c2, c3, anchor, 2, 3);
      AT32(GRID(0)) = xy0;
      AT32(GRID(2)) = xy1;
      AT32(GRID(6)) = xy2;
      AT32(GRID(8)) = xy3;
      AT32(GRID(0) + 4) = c0;
      AT32(GRID(2) + 4) = c1;
      AT32(GRID(6) + 4) = c2;
      AT32(GRID(8) + 4) = c3;
      clut = (u0 >> 16) << 16;
      tpage = (u1 >> 16) << 16;
      AT16(GRID(0) + 8) = (u16)u0;
      AT16(GRID(2) + 8) = (u16)u1;
      AT16(GRID(6) + 8) = (u16)u2;
      AT16(GRID(8) + 8) = (u16)u3;
      SplitMidUV(1, u0, u1);
      SplitMidUV(3, u0, u2);
      SplitMidUV(4, u1, u2);
      SplitMidUV(5, u1, u3);
      SplitMidUV(7, u2, u3);
      n = 9;
      tbl = ADDR(D_8006D5E4);
      tend = tbl + 0x30;
    } else {
      /* a GT3 into 6 points (0, 2, 5 its corners) */
      const u32 xy0 = AT32(p + 0x8), xy1 = AT32(p + 0x14), xy2 = AT32(p + 0x20);
      const u32 c0 = AT32(p + 0x4), c1 = AT32(p + 0x10), c2 = AT32(p + 0x1C);
      const u32 u0 = AT32(p + 0xC), u1 = AT32(p + 0x18), u2 = AT32(p + 0x24);
      anchor = PieceAnchor(p, 3); /* (#229) */
      corner = k_corner3;
      SplitMid(!eye, 1, xy0, xy1, c0, c1, anchor, 0, 1);
      SplitMid(!eye, 3, xy0, xy2, c0, c2, anchor, 0, 2);
      SplitMid(!eye, 4, xy1, xy2, c1, c2, anchor, 1, 2);
      AT32(GRID(0)) = xy0;
      AT32(GRID(2)) = xy1;
      AT32(GRID(5)) = xy2;
      AT32(GRID(0) + 4) = c0;
      AT32(GRID(2) + 4) = c1;
      AT32(GRID(5) + 4) = c2;
      clut = (u0 >> 16) << 16;
      tpage = (u1 >> 16) << 16;
      AT16(GRID(0) + 8) = (u16)u0;
      AT16(GRID(2) + 8) = (u16)u1;
      AT16(GRID(5) + 8) = (u16)u2;
      SplitMidUV(1, u0, u1);
      SplitMidUV(3, u0, u2);
      SplitMidUV(4, u1, u2);
      n = 6;
      tbl = ADDR(D_8006D5C8);
      tend = tbl + 0x1C;
    }
    for (k = 0; k < n; k++)
      AT8(GRID(k) + 0xF) = (u8)ScreenFlags(AT32(GRID(k)));
    if (wobble_fix)
      SplitSides(n, eye ? 0 : at, eye ? 1 : queued0);
    if (__builtin_expect(s_near, 0) && (at < LAST_MAX || eye))
      SplitPlaces(named ? hand : NULL, at, n, pt, entry);

    /* GT3s chained after the original (now a 0-length primitive), then
     * whatever followed it */
    t4 = AT32(p);
    t3raw = graw;
    for (; tbl != tend; tbl += 4) {
      const u32 t2 = AT32(tbl);
      const u32 a = SC(t2 >> 24), b = SC((t2 >> 16) & 0xFF), c = SC((t2 >> 8) & 0xFF);
      u32 t3, queued = 0;
      if (((s32)(s8)AT8(a + 0xF) & (s32)(s8)AT8(b + 0xF) & (s32)(s8)AT8(c + 0xF)) > 0)
        continue;
      if (__builtin_expect(eye, 0)) { /* #400: no larger than the piece, so never queued again */
        u32 *r = g_nd.wp;
        psx_vc_hand_name(hand, r, entry + ((a - GRID(0)) >> 4), entry + ((b - GRID(0)) >> 4),
                         entry + ((c - GRID(0)) >> 4), 0);
        r += VC_HAND_NAMES;
        nd_mk_gt3(r, AT32(a + 4), AT32(a), AT16(a + 8) + clut, AT32(b + 4), AT32(b), AT16(b + 8) + tpage,
                  AT32(c + 4), AT32(c), AT16(c + 8));
        SplitChain(p, r, &last);
        continue;
      }
      AT32(fp + 0x4) = AT32(a + 4);
      AT32(fp + 0x10) = AT32(b + 4);
      AT32(fp + 0x1C) = AT32(c + 4);
      AT32(fp + 0xC) = AT16(a + 8) + clut;
      AT32(fp + 0x18) = AT16(b + 8) + tpage;
      AT32(fp + 0x24) = AT16(c + 8);
      if (!(t2 & 1)) {
        int small = Within(GridY(a), GridY(b), 0x200) && Within(GridY(a), GridY(c), 0x200) &&
                    Within(GridY(b), GridY(c), 0x200) && Within(GridX(a), GridX(b), 0x400) &&
                    Within(GridX(a), GridX(c), 0x400) && Within(GridX(b), GridX(c), 0x400);
        if (!small) {
          if (wobble_fix && ((end - low) >> 2 < LAST_MAX || SPLIT_MUTANT(5)))
            s_last_off[(end - low) >> 2] =
                (u16)(AT8(a + 0xF) | AT8(b + 0xF) << 4 | AT8(c + 0xF) << 8);
          if (__builtin_expect(s_near, 0) && (end - low) >> 2 < LAST_MAX) {
            float(*const to)[3] = s_last_at[(end - low) >> 2];
            memcpy(to[0], pt[(a - GRID(0)) >> 4], sizeof to[0]);
            memcpy(to[1], pt[(b - GRID(0)) >> 4], sizeof to[0]);
            memcpy(to[2], pt[(c - GRID(0)) >> 4], sizeof to[0]);
          }
          AT32(MIPS_KUSEG(end)) = fp;
          end += 4;
          queued = 1;
        }
      }
      AT32(fp + 0x8) = AT32(a);
      AT32(fp + 0x14) = AT32(b);
      AT32(fp + 0x20) = AT32(c);
      { /* #217: the corners it keeps named under its own anchor too, for its
         * split (queued) or its drawing (the cache's walk); #229: and its
         * split points (p 1) */
        const u32 g3[3] = {a, b, c}, xya = PieceAnchor(fp, 3); /* (#229) */
        u32 v;
        for (v = 0; v < 3; v++) {
          const u32 cn = corner[(g3[v] - GRID(0)) >> 4];
          PSX_VC_DERIVE(VCD(VCD_PERSP, VCD_ENV_SPLIT) | VCD_SELF | VCD_OWN, AT32(g3[v]),
                        AT32(g3[v]), VCD_CORNER(xya, v), cn >= 4, (int)VCD_CORNER(anchor, cn));
        }
      }
      if (__builtin_expect(hand != NULL, 0) && !queued && g_nd.wp < g_nd.lim) {
        if (named)
          psx_vc_hand_name(hand, g_nd.wp, entry + ((a - GRID(0)) >> 4), entry + ((b - GRID(0)) >> 4),
                           entry + ((c - GRID(0)) >> 4), 0);
        else
          psx_vc_hand_unnamed(hand, g_nd.wp);
        g_nd.wp += VC_HAND_NAMES;
      }
      if (!(g_nd.on && !queued && nd_gt3_chained(fp)))
        AT32(fp) = 0x9000000;
      t3 = MIPS_KUSEG(t3raw);
      AT16(t3) = (u16)fp;
      AT8(t3 + 2) = (u8)(fp >> 16);
      t3raw = fp;
      fp += 0x28;
    }
    if (__builtin_expect(eye, 0))
      continue; /* its place in the slot is its own */
    if (t4) {
      u32 t3 = MIPS_KUSEG(t3raw);
      AT16(t3) = (u16)t4;
      AT8(t3 + 2) = (u8)(t4 >> 16);
    } else {
      /* it ended its OT slot's chain: the last GT3 does now */
      u32 slot = ot;
      while (AT32(slot) != graw)
        slot += 8;
      AT32(slot) = t3raw;
    }
  }
  if (hand)
    psx_vc_hand_end(hand, g_nd.wp, 0);
  return fp;
}

/* ===================================================================== */

/* This draw's packet for the GPU, or NULL (terrain_gpu=1). A list takes one:
 * a second EnvDraw into it is the CPU's. Not while a level loads, and not in
 * the title, cutscenes and credits: those stay as they are. The buffers are
 * built from the level as it is here, before SectorLists animates it. The
 * in-between frame's rule is the same, and looked at before its thread starts
 * (pres_draw.c). */
static TerrainPacket *GpuBegin(int *claim) {
  const OtSlots *const t = OT_SLOTS_NOW();
  *claim = 0;
  if (!t || (!t->linked && (t->gpu || t->lo != t->hi)) || !g_nd.on)
    return NULL;
#if RENDER_PRES
  return pres_terrain_frame(claim);
#else
  if (g_terrain_gpu != 1 || g_nd_ab || g_LoadStage >= 0 || g_Gamestate >= 13 /* GS_TitleScreen, common.h */)
    return NULL;
  {
    const TerrainLevel lv = GpuLevel(0);
    const u32 textures = AT32(ADDR(g_Environment) + 0x18);
    if (port_present_hidden() && !terrain_frame_hidden(&lv, textures, g_LevelId, g_GameTick))
      return NULL;
    return terrain_frame(&lv, textures, g_LevelId, g_GameTick, claim);
  }
#endif
}

/* The camera, before the sectors are claimed: their near faces go by it */
static void GpuCamera(TerrainPacket *gpu) {
  const u32 cam = ADDR(g_Camera), env = ADDR(g_Environment);
  const NgteProj P = ngte_proj_get(); /* (the offset and the distance; the matrix is still the view's) */
  TerrainCamera *const c = &gpu->cam;
  int k;
  for (k = 0; k < 9; k++) /* what EnvDraw loads for the drawing */
    c->r[k / 3][k % 3] = (int16_t)AT16(cam + (u32)k * 2);
  for (k = 0; k < 3; k++) {
    const s32 p = (s32)AT32(cam + 0x28 + (u32)k * 4);
    c->pos[k] = (float)(p >> 2);
    gpu->lp_pos[k] = (float)((p >> 4) * 4);
  }
  c->ofx = (float)P.ofx * (1.0f / 65536.0f);
  c->ofy = (float)P.ofy * (1.0f / 65536.0f);
  c->h = (float)P.h;
  c->lod = (s32)PORT_LOD_ENV(AT32(env + 0x24));
  c->lod1 = (s32)AT32(env + 0x24);
  c->cull = (s32)AT32(env + 0x28);
}

/* The marks, and the packet's number for the list */
static u32 GpuEnd(TerrainPacket *gpu) {
  gpu->fill = port_terrain_fill();
  return terrain_frame_end(gpu);
}

static u32 EnvDraw(u32 a0, u32 a1, u32 a2, u32 a3) {
  const u32 cam = ADDR(g_Camera);
  u32 r1112 = AT32(cam + 0x14), r1321 = AT32(cam + 0x18);
  const u32 r2223 = AT32(cam + 0x1C), r3132 = AT32(cam + 0x20), r33 = AT32(cam + 0x24);
  u32 fp, fp0, ot;
  CamPos pos;
  SubdivLists lists;
  u16 low_sector[LOW_SECTORS], high_sector[HIGH_SECTORS];
  int claim;
  TerrainPacket *packet, *gpu;
  (void)a1;
  (void)a2;
  (void)a3;

  nd_begin();
  packet = GpuBegin(&claim);
  gpu = claim ? packet : NULL;
  port_lod_terrain_begin(gpu != NULL); /* the GPU's terrain has a distance of its own (#360) */
  if (packet)
    GpuCamera(packet);
  /* the view matrix, no translation: for the sector culling */
  CTC2(r1112, 0);
  PORT_WS_VIEW_ROW0(r1112, r1321);
  CTC2(r1321, 1);
  CTC2(r2223, 2);
  CTC2(r3132, 3);
  CTC2(r33, 4);
  CTC2(0u, 5);
  CTC2(0u, 6);
  CTC2(0u, 7);
  pos.x = (s32)AT32(cam + 0x28) >> 4;
  pos.y = (s32)AT32(cam + 0x2C) >> 4;
  pos.z = (s32)AT32(cam + 0x30) >> 4;
  SectorLists((s32)a0, &pos, low_sector, high_sector, gpu);

  /* the projection matrix for drawing */
  CTC2(AT32(cam + 0x0), 0);
  CTC2(AT32(cam + 0x4), 1);
  CTC2(AT32(cam + 0x8), 2);
  CTC2(AT32(cam + 0xC), 3);
  CTC2(AT32(cam + 0x10), 4);
  s_proj = ngte_proj_get();
  fp = fp0 = AT32(ADDR(D_800757B0));
  ot = MIPS_KUSEG(AT32(ADDR(g_WorldOT)));
  ot_slots_terrain_begin(); /* terrain_gpu=1, 2, 3 (#355) */
  if (packet) { /* without a claim too: the pool's last notes are of another list */
#if RENDER_PRES
    const uint32_t *base;
    uint32_t cap;
#else
    const u32 *const base = g_nd_pool[g_nd_cur].w;
    const u32 cap = g_nd_pool[g_nd_cur].cap;
#endif
    const int rows[9] = {s_proj.r11, s_proj.r12, s_proj.r13, s_proj.r21, s_proj.r22,
                         s_proj.r23, s_proj.r31, s_proj.r32, s_proj.r33};
#if RENDER_PRES
    pres_draw_pool(&base, &cap);
#endif
    psx_vc_notes_begin(base, cap * sizeof *base, g_nd.wp, rows, s_proj.ofx, s_proj.ofy, s_proj.h);
  }
  if (!AT32(ADDR(g_SkipLowPolyWorld)))
    fp = DrawLowSectors(fp, ot, &pos, low_sector, gpu);
  fp = DrawHighSectors(fp, ot, &lists, high_sector, gpu);
  AT32(lists.l2x2) = 0;
  AT32(lists.l4x4) = 0;
  fp = Subdiv2x2Pass(fp, ot);
  AT32(SC(SC_LAST_END)) = LIST_LOW;
  s_near = g_vc_near_split && g_nd.on && g_nd.base && g_psyxRtpDeriveHook; /* #400 */
  s_eyes = 0;
  if (__builtin_expect(s_near, 0) && AT32(LIST_4X4)) {
    u32 first;
    s_whole = psx_vc_hand_begin(g_nd.base, (size_t)(g_nd.lim - g_nd.base) * sizeof(u32), g_nd.wp, 0, 0, 0, &first);
    if (s_whole) {
      g_nd.wp += VC_HAND_HEAD;
      s_whole->r[s_whole->nr - 1].exact = VC_HAND_DEPTH;
    }
  }
  fp = Subdiv4x4Pass(fp, ot, 0);
  fp = Subdiv4x4Pass(fp, ot, 1);
  if (__builtin_expect(s_whole != NULL, 0)) {
    psx_vc_hand_end(s_whole, g_nd.wp, 0);
    s_whole = NULL;
  }
  fp = SplitLast(fp, ot);
  s_near = 0;
  s_lost = 0;
  PORT_LOD_ENV_END(fp);
  psx_vc_notes_end(g_nd.wp);
  ot_slots_terrain_end(AT32(ADDR(D_800757B0)), fp, packet ? GpuEnd(packet) : 0);
  port_lod_terrain_end(fp - fp0, gpu ? gpu->verts : 0);
  AT32(ADDR(D_800757B0)) = fp;
  nd_end();
  return 0; /* v0 is dead at every caller (tools/oracle/ignore_ranges.txt) */
}

HAND_RENDERER(func_800258F0, EnvDraw)

#ifdef SPLIT_TEST
u32 split_last_test(u32 fp, u32 ot, u32 n) { /* n primitives on the last list */
  AT32(SC(SC_LAST_END)) = LIST_LOW + n * 4;
  return SplitLast(fp, ot);
}
u16 *split_last_off(u32 *max) {
  *max = LAST_MAX;
  return s_last_off;
}
/* #400: near_split=1 between here and the next split_near_test: the projection from the GTE's registers, no piece yet */
void split_near_begin(void) {
  s_proj = ngte_proj_get();
  s_near = 1;
  s_eyes = s_lost = 0;
  AT32(SC(SC_LAST_END)) = LIST_LOW;
}
int split_near_piece(u32 fp, int small, u32 eye) { return NearPiece(fp, small, eye); }
int split_near_queue(u32 fp) { return QueueLast(fp, 1) ? NearPiece(fp, 0, 0) : NEAR_NONE; }
u32 split_near_end(void) { return (AT32(SC(SC_LAST_END)) - LIST_LOW) / 4; }
u32 split_near_test(u32 fp, u32 ot) {
  fp = SplitLast(fp, ot);
  s_near = 0;
  s_lost = 0;
  return fp;
}
float (*split_near_at(void))[4][3] { return s_last_at; }
u32 *split_near_eyes(u32 *max, u32 *n) {
  *max = EYE_MAX, *n = s_eyes;
  return s_eye;
}
/* the asm's fraction bits, as GridTransform's */
int split_near_seen(u32 fp, const float (*at)[3], u32 n, u32 w3) {
  static const u32 g[4] = {0, 1, 2, 3};
  u32 i, c;
  s_proj = ngte_proj_get();
  for (i = 0; i < n; i++)
    for (c = 0; c < 3; c++)
      s_grid_at[i][c] = (long long)(at[i][c] * 65536);
  return LostRoom(fp) && NearSeen(g, n, w3);
}
/* n points (z, x, y) through GridTransform */
void split_near_grid(const s16 (*zxy)[3], u32 n, float (*at)[3]) {
  u32 i, c;
  for (i = 0; i < n; i++)
    for (c = 0; c < 3; c++)
      GRID_C(i, c) = (u16)zxy[i][c];
  GridTransform(n, 1);
  for (i = 0; i < n; i++) {
    NearCorner(LAST_MAX, 0, i);
    memcpy(at[i], s_last_at[LAST_MAX][0], sizeof at[i]);
  }
}
#endif
