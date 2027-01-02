/* Vita GPU renderer (gpu=1, decisions D35): PsyCross's GR_* interface on
 * vitaGL. The OT walk (gpu_walk.c) hands us the same GrVertex triangles and
 * splits as the software rasterizer (src/platform/linux32/gpu_soft.c); here
 * they are drawn by the GPU at the screen's resolution.
 *
 *   - s_vram is the PS1 VRAM as the CPU sees it (LoadImage, ClearImage,
 *     StoreImage). It is also the texture every textured prim samples: the
 *     shaders read the 16-bit words themselves (4/8-bit CLUT lookup, 15-bit,
 *     texel 0 transparent, STP), as PsyX_render.cpp's shaders do.
 *   - Each draw area the game draws into (Spyro: its two 512x224 buffers) is
 *     a "target": an FBO covering that VRAM rect at a higher resolution
 *     (config.txt res=: the screen's pixels by default, decisions D40).
 *     Inside its rect a target is newer than s_vram; LoadImage/MoveImage into
 *     it are drawn into it too (a MoveImage from another target at the
 *     targets' resolution), ClearImage clears both.
 *   - s_vram gets a target's pixels back only when something reads that
 *     VRAM: StoreImage (the pause and inventory background), MoveImage from
 *     it, a textured prim whose page overlaps it, a screenshot, a 24-bit
 *     display. Each target logs draws since its last full clear. By default
 *     we replay that log in software unless it contains terrain (#412).
 *     For terrain we first try a 1x GPU copy and replay on blank RGB555.
 *     Mode 1 always replays complete logs. Mode 0 and incomplete logs
 *     use glReadPixels without a fallback.
 *   - The present draws the displayed VRAM rect from s_vram, then the targets
 *     on top, 4:3 into the 960x544 screen: its 224 drawn lines (shown_top).
 * Semi-transparency follows the PS1: only texels with STP set blend (one
 * premultiplied pass for average/add/quarter, two passes for subtract).
 * Not modelled (as in gpu_soft.c): mask bit, texture window, dithering.
 * Optional (decisions D39, all off by default): tex_filter= filters textures
 * after the palette lookup; persp= and subpixel= use the GTE's exact
 * projections (src/platform/common/vcache.c) for perspective-correct
 * textures and sub-pixel vertices. Any of them switches to an expanded
 * vertex (XVertex); with all off the draws are as before. */
#include "vita.h"
#include "draw_limit.h"
#include "readback.h"

#include <assert.h> /* PsyCross headers use static_assert */
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <vitaGL.h>
#include <vitashark.h>
#include <psp2/gxm.h>
#include <psp2/io/dirent.h>
#include <psp2/io/fcntl.h>
#include <psp2/io/stat.h>
#include <psp2/kernel/processmgr.h>
#include <psp2/kernel/sysmem.h>

#include "psx_gpu.h"
#include "../../game/present.h"
#include "psx_fill.h"
#include "psx_lean.h"
#include "psx_terrain.h"
#include "psx_vcache.h"
#include "gpu_rt.h"
#include "encore/platform.h"
/* the GL calls below count themselves (issue #160, D165) */
#define VITA_PC_GL
#include "vita_pc.h"

/* src/game/native_draw.c: direct vertices (D99) */
extern int g_nd_direct, g_nd_direct_ok;
/* gpu_soft.c, config.txt's gpu_clear= (D111): 0 the clears as before D111;
 * 1 their VRAM rect and the log's replays filled row by row (psx_fill.h)
 * and a whole clear's log base kept as its colour; 2 also, a clear of a
 * target whole leaves s_vram to the target's read-back; 3, 2's audit: those
 * pixels get CLEAR_POISON instead, which shows wherever something reads
 * them without the read-back. The same pixels with 0, 1 and 2. */
extern int g_gpu_clear;
#define CLEAR_POISON 0xFC1F /* STP set, red and blue full, no green */
int nd_direct_ranges(const uint32_t **r);

#define VW 1024
#define VH 512
#define SCREEN_W 960
#define SCREEN_H 544
/* The 4:3 picture's width on the screen (and at res=native the targets'):
 * 224 lines shown as 544 (shown_top), so 544 * 4 / 3 * 240 / 224 = 777.1.
 * Even, as a 725-wide render target lost its last column (black in every
 * Vita3K capture) and 726 filled it. */
#define AREA43_W 778
#define MAX_TARGETS 8
#define MAX_PENDING 64

uint8_t *host_display_rgb(int *pw, int *ph); /* linux32/png.c */
int host_png_write(const char *path, const uint8_t *rgb, int w, int h);

static uint16_t s_vram[VW * VH];
static int s_vram_dirty = 1; /* s_vram newer than the GPU's copy */
static int s_aflush = 1;     /* s_vram changed: the decoded atlas starts over (D41) */

typedef struct { /* the walk's PsxGpuSplit starts like this (psx_gpu.h, gpu_soft.c) */
  DRAWENV drawenv;
  DISPENV dispenv;
} SplitHead;

/* What has been drawn into a target since its log began (when it was made,
 * or last cleared whole). Replayed through the software rasterizer, it gives
 * s_vram the target's pixels as the PS1 (and gpu=0) would have drawn them,
 * with no GPU readback (which Vita3K can't do; decisions D35). */
enum { LOG_DRAW, LOG_COPY, LOG_CLEAR, LOG_TERRAIN /* terrain_gpu=1's: a TerrainPacket */ };
typedef struct {
  int kind;
  SplitHead head;   /* LOG_DRAW: the split's environments */
  int enable;       /* LOG_DRAW: GR_SetupClipMode's enable */
  TextureID tex;
  TexFormat fmt;
  BlendMode blend;
  int x, y, w, h;   /* LOG_COPY, LOG_CLEAR: VRAM rect */
  uint16_t color;   /* LOG_CLEAR */
  int n;            /* LOG_DRAW: vertices */
  unsigned part;    /* LOG_DRAW, LOG_TERRAIN: those of one part share a depth */
  size_t off;       /* LOG_DRAW, LOG_COPY: into data */
} LogEntry;
#define LOG_MAX_DATA (8 << 20)

typedef struct {
  uint16_t *base;   /* the target's rect when the log began */
  int solid;        /* gpu_clear>=1 (D111): base is all of color, not written */
  uint16_t color;
  LogEntry *ents;
  int nents, capents;
  uint8_t *data;
  size_t ndata, capdata;
  int ok;           /* the log has everything since base */
} TargetLog;

typedef struct {
  int x, y, w, h;  /* VRAM rect */
  int pw, ph;      /* texture size */
  GLuint tex, fbo;
  int cpu_stale;   /* drawn since s_vram last got its pixels */
  int tex_stale;   /* s_vram changed in its rect (a clear) without an upload */
  unsigned used;   /* last use, for eviction */
  int cdram;       /* tex is in CDRAM (tex_cdram) */
  /* dynres (D75): drawn into the dpw x dph texels at the texture's origin
   * (the VRAM rect's top-left corner, as copy_into maps it), at
   * sx x sy target pixels per VRAM pixel; pm is that scale per mille, set
   * at the target's whole clear. pm 1000: dpw, dph = pw, ph and sx, sy =
   * s_sx, s_sy, exactly as without dynres. */
  int pm, dpw, dph;
  float sx, sy;
  TargetLog log;
} Target;

/* the software rasterizer (gpu_soft.c, soft_ names): replays the logs */
uint16_t *soft_host_vram(void);
void soft_GR_SetupClipMode(const RECT16 *rect, int enable);
void soft_GR_SetTexture(TextureID texture, TexFormat texFormat);
void soft_GR_SetBlendMode(BlendMode blendMode);
void soft_GR_UpdateVertexBuffer(const GrVertex *vertices, int count);
void soft_GR_DrawTriangles(int start_vertex, int triangles);

static Target s_targets[MAX_TARGETS];
static int s_ntargets;
static float s_sx, s_sy; /* target pixels per VRAM pixel */

/* Every write into a target's pixels calls this first (gpu_direct, D69):
 * presentation pictures still shown from that target get their own copy,
 * or, whole: the target is about to be cleared whole, its texture. */
static int s_npsrc; /* presentation slots waiting on a target */
static void pres_touch(Target *t, int whole);

typedef struct {
  Target *t;
  int x, y, w, h;
} Pending; /* VRAM rects LoadImage/MoveImage wrote inside a target */
static Pending s_pending[MAX_PENDING];
static int s_npending;

enum { P_UNTEX, P_T4, P_T8, P_T16, P_VRAM15, P_TEX, P_COUNT, P_TERRAIN /* terrain_gl.c's */ };
typedef struct {
  GLuint prog;
  GLint xf, semi, vram, tex, atlas;
} Prog;
static Prog s_prog[P_COUNT];

/* The primitive programs (P_UNTEX..P_T16) of each picture option set: off;
 * expanded vertex, nearest texel from VRAM; nearest texel from the atlas
 * (tex_cache); bilinear by hand (tex_filter=1's blended draws, which need
 * STP per texel); 3-point (tex_filter=2); the GPU's bilinear (tex_filter=1's
 * opaque draws, D43). Only the configured set (and what it falls back to)
 * is built, or all of them for bench= (D41). */
enum { V_PLAIN, V_X0, V_A0, V_FB, V_F3, V_HB, V_AO, V_AU, V_COUNT };
static Prog s_vprog_x[V_COUNT][P_T16 + 1], s_vprog_l[V_COUNT][P_T16 + 1];
/* the set for the vertex in use: s_vprog_l with the lean vertex (D70) */
static Prog (*s_vprog)[P_T16 + 1] = s_vprog_x;
static Prog s_dprog[3]; /* the atlas's decode pass, per texture format */

static GLuint s_vram_tex, s_vbo, s_rgb_tex, s_down_tex, s_down_fbo;
static int s_down_w, s_down_h;

/* the split being drawn (GR_SetupClipMode .. GR_DrawTriangles) */
static Target *s_cur;
static int s_org_x, s_org_y;
static int s_clip_x0, s_clip_y0, s_clip_x1, s_clip_y1; /* VRAM, exclusive end */
static int s_texmode = P_UNTEX; /* P_UNTEX..P_T16, or -1: not drawn */
static BlendMode s_blend;
static GLuint s_bound_fbo = (GLuint)-1;
/* terrain_gpu=2, 3 (#355): the bound target's depth buffer holds nothing
 * but this vertex buffer's terrain (s_dok), or nothing at all (s_dclean) */
static int s_dok, s_dclean;
/* terrain_gpu=1 (#404): the ground is its list's first draw and the rest is
 * tested against its depth, so the two belong in one part. s_gsent: 0 while
 * this vertex buffer's ground isn't sent, then 1 + what sent it, then -1 once
 * more of the buffer went out after it, counted in s_cut by what sent it.
 * s_nodepth: buffers of which something went out when that depth was gone */
enum { CUT_OTHER, CUT_SHOWN, CUT_LATE, CUT_IDLE, CUT_UPLOAD, CUT_FULL, CUT_COUNT };
static int s_why, s_gsent, s_lost; /* s_lost: this buffer is in s_nodepth */
static unsigned s_part = 1; /* for the logs: the draws that share one depth */
static unsigned s_cut[CUT_COUNT], s_nodepth;
int g_gl_show_why; /* gpu_thread.c: who shows a frame: 1 rt_look, 2 an idle moment, 0 another */
unsigned g_gl_kept; /* gpu_thread.c: display vblanks at which 1 or 2 would have shown a frame but for such a list */
static unsigned s_gen, s_use;

/* ---- GL state shadow (issue #169, D171) ----
 *
 * What gpu_gl.c last set, so a call that would set it again is skipped:
 * the program in use, each program's u_xf and u_semi values, the array
 * buffer bound, the attribute arrays enabled and their pointers, the active
 * texture unit and the texture bound to each unit, and the blend state. A
 * cache of what was set, never a reordering: every call that changes
 * something is made as before, in the same order, so the GL state at each
 * draw (and the pixels) is the same. vitaGL itself skips none of these (a
 * glUseProgram or glUniform marks the program's uniforms for a new copy at
 * the next draw; vitaGL.md item 9). Skipped calls aren't made, so the work
 * counters (vita_pc.h, D165) don't count them.
 *
 * Every GL call in the port is in this file, or in terrain_gl.c, after which
 * the shadow forgets (terrain_gpu=1, #357). What the shadow can't see:
 * vitaGL's own work at the swap (gs_forget after each vglSwapBuffers), a
 * deleted texture's name (gs_tex_deleted), and the option changes that
 * build programs (gl_set_options) or remake the targets (gl_rescale), which
 * forget everything. Attribute pointers into client memory (buffer 0, the
 * quads) are always set: their arrays are on the stack.
 * Uniform values belong to their program (GL keeps them across
 * glUseProgram), so they are forgotten only with the programs. */
#define GS_ATTRS 8
#define GS_PROGS 96
#define GS_UNIS 4 /* (the terrain's are set by terrain_gl.c, not through here) */
typedef struct {
  GLint loc;
  int n;
  float v[4];
} GsUni;
typedef struct {
  GLuint prog;
  int nuni;
  GsUni uni[GS_UNIS];
} GsProg;
typedef struct {
  int ok; /* the fields below are what is set */
  GLuint buf;
  GLint size;
  GLenum type;
  GLboolean norm;
  GLsizei stride;
  const void *ptr;
} GsAttr;
static struct {
  int prog_ok;
  GLuint prog;
  GsProg *cur; /* prog's values, or NULL (the table is full) */
  int nprogs;
  GsProg progs[GS_PROGS];
  int buf_ok;
  GLuint buf;
  unsigned attr_known, attr_on; /* a bit per attribute array */
  GsAttr attr[GS_ATTRS];
  int unit;         /* active texture unit, -1 unknown */
  int tex_ok[2];
  GLuint tex[2];    /* bound per unit (0 and 1, the only ones used) */
  int blend;        /* GL_BLEND: 0, 1, -1 unknown */
  int beq_ok, bfn_ok;
  GLenum beq, bsrc, bdst;
} s_gs = {.unit = -1, .blend = -1};

/* the bindings and enables forgotten (the uniform values are kept) */
static void gs_forget(void) {
  int i;
  s_gs.prog_ok = 0;
  s_gs.cur = NULL;
  s_gs.buf_ok = 0;
  s_gs.attr_known = 0;
  for (i = 0; i < GS_ATTRS; i++)
    s_gs.attr[i].ok = 0;
  s_gs.unit = -1;
  s_gs.tex_ok[0] = s_gs.tex_ok[1] = 0;
  s_gs.blend = -1;
  s_gs.beq_ok = s_gs.bfn_ok = 0;
}

/* everything forgotten, the programs' uniform values too */
static void gs_reset(void) {
  gs_forget();
  s_gs.nprogs = 0;
}

static GsProg *gs_prog_of(GLuint prog) {
  int i;
  for (i = 0; i < s_gs.nprogs; i++)
    if (s_gs.progs[i].prog == prog)
      return &s_gs.progs[i];
  if (s_gs.nprogs == GS_PROGS)
    return NULL;
  s_gs.progs[s_gs.nprogs].prog = prog;
  s_gs.progs[s_gs.nprogs].nuni = 0;
  return &s_gs.progs[s_gs.nprogs++];
}

static void gs_use_program(GLuint prog) {
  if (s_gs.prog_ok && s_gs.prog == prog)
    return;
  glUseProgram(prog);
  s_gs.prog_ok = 1;
  s_gs.prog = prog;
  s_gs.cur = gs_prog_of(prog);
}

/* 1: uniform loc of the program in use has the n values v already; else
 * they are noted as set (the caller sets them) */
static int gs_uniform_same(GLint loc, int n, const float *v) {
  GsProg *p = s_gs.prog_ok ? s_gs.cur : NULL;
  int i;
  if (!p)
    return 0;
  for (i = 0; i < p->nuni && p->uni[i].loc != loc; i++)
    ;
  if (i == p->nuni) {
    if (i == GS_UNIS)
      return 0;
    p->nuni++;
    p->uni[i].loc = loc;
    p->uni[i].n = 0;
  }
  if (p->uni[i].n == n && !memcmp(p->uni[i].v, v, (size_t)n * sizeof *v))
    return 1;
  p->uni[i].n = n;
  memcpy(p->uni[i].v, v, (size_t)n * sizeof *v);
  return 0;
}

static void gs_uniform3f(GLint loc, float a, float b, float c) {
  const float v[3] = {a, b, c};
  if (loc == -1 || gs_uniform_same(loc, 3, v))
    return; /* -1: no such uniform, GL ignores it */
  glUniform3f(loc, a, b, c);
}

static void gs_uniform4f(GLint loc, float a, float b, float c, float d) {
  const float v[4] = {a, b, c, d};
  if (loc == -1 || gs_uniform_same(loc, 4, v))
    return;
  glUniform4f(loc, a, b, c, d);
}

static void gs_bind_buffer(GLuint buf) {
  if (s_gs.buf_ok && s_gs.buf == buf)
    return;
  glBindBuffer(GL_ARRAY_BUFFER, buf);
  s_gs.buf_ok = 1;
  s_gs.buf = buf;
}

static void gs_attr_on(int i) {
  const unsigned bit = 1u << i;
  if ((s_gs.attr_known & bit) && (s_gs.attr_on & bit))
    return;
  glEnableVertexAttribArray(i);
  s_gs.attr_known |= bit;
  s_gs.attr_on |= bit;
}

static void gs_attr_off(int i) {
  const unsigned bit = 1u << i;
  if ((s_gs.attr_known & bit) && !(s_gs.attr_on & bit))
    return;
  glDisableVertexAttribArray(i);
  s_gs.attr_known |= bit;
  s_gs.attr_on &= ~bit;
}

/* attribute i from buffer buf (bound first, if it isn't) at ptr */
static void gs_attr_ptr(int i, GLuint buf, GLint size, GLenum type, GLboolean norm, GLsizei stride,
                        const void *ptr) {
  GsAttr *a = &s_gs.attr[i];
  if (buf && a->ok && a->buf == buf && a->size == size && a->type == type && a->norm == norm &&
      a->stride == stride && a->ptr == ptr)
    return;
  gs_bind_buffer(buf);
  glVertexAttribPointer(i, size, type, norm, stride, ptr);
  a->ok = buf != 0; /* client memory: set every time */
  a->buf = buf, a->size = size, a->type = type, a->norm = norm, a->stride = stride, a->ptr = ptr;
}

static void gs_active(int unit) {
  if (s_gs.unit == unit)
    return;
  glActiveTexture(GL_TEXTURE0 + unit);
  s_gs.unit = unit;
}

/* texture tex on the active unit (made known first) */
static void gs_bind_tex(GLuint tex) {
  if (s_gs.unit < 0)
    gs_active(0); /* what the unit is isn't known: made 0, as vitaGL starts */
  if (s_gs.tex_ok[s_gs.unit] && s_gs.tex[s_gs.unit] == tex)
    return;
  glBindTexture(GL_TEXTURE_2D, tex);
  s_gs.tex_ok[s_gs.unit] = 1;
  s_gs.tex[s_gs.unit] = tex;
}

/* glDeleteTextures(1, &tex): a unit that had it bound is no longer known */
static void gs_tex_deleted(GLuint tex) {
  int i;
  for (i = 0; i < 2; i++)
    if (s_gs.tex[i] == tex)
      s_gs.tex_ok[i] = 0;
}

static void gs_blend(int on) {
  if (s_gs.blend == on)
    return;
  if (on)
    glEnable(GL_BLEND);
  else
    glDisable(GL_BLEND);
  s_gs.blend = on;
}

static void gs_blend_eq(GLenum m) {
  if (s_gs.beq_ok && s_gs.beq == m)
    return;
  glBlendEquation(m);
  s_gs.beq_ok = 1;
  s_gs.beq = m;
}

static void gs_blend_fn(GLenum s, GLenum d) {
  if (s_gs.bfn_ok && s_gs.bsrc == s && s_gs.bdst == d)
    return;
  glBlendFunc(s, d);
  s_gs.bfn_ok = 1;
  s_gs.bsrc = s;
  s_gs.bdst = d;
}

static SplitHead s_head; /* the split's envs, for the target's log */
static int s_head_enable;
static TextureID s_texid;
static TexFormat s_texfmt;

static GrVertex s_vbuf[MAX_VERTEX_BUFFER_SIZE];
static const GrVertex *s_vorig; /* PsyX's own buffer as it was given, or the
                                   render thread's copy of it (D63) */
static const VCacheVert *s_side; /* g_vcache_side, or the render thread's copy */
static int s_nverts;

/* The expanded vertex (D39, D43): PsyX's own vertex, copied whole, then
 * what the options add. g.tcx/g.tcy (the vcache's bytes in PsyX's buffer)
 * become "filtered from the atlas" and "wraps within its tile". dxy and w
 * are the vcache's offset from the integer position (pixels) and depth:
 * the GPU divides by w when it interpolates (w = 1 is the PS1's affine
 * mapping). Since #178 dxy are floats, as a clamped vertex's exact position
 * can be far off the screen, and the box is in bytes (texels 0..255, as
 * gpu_lean's), so the vertex is still 40 bytes; the sub-pixel offsets are
 * the same values (multiples of 1/256) the shader made of int16 before. */
typedef struct {
  GrVertex g;
  uint8_t box[4]; /* u0, v0, u1, v1: page texels the filter may read */
  int16_t off[2]; /* atlas texel minus page texel, for the triangle (D41) */
  float dxy[2];   /* then w: one attribute (a_qw) */
  float w;
} XVertex;
_Static_assert(sizeof(XVertex) == 40, "XVertex grew");
static XVertex s_xbuf[MAX_VERTEX_BUFFER_SIZE];
/* gpu_lean=1 (D70): XVertex without what only persp and subpixel use (dxy,
 * w) and with the box in bytes (texels 0..255): 28 bytes, not 40. Drawn by
 * the same programs compiled with LEAN; the same values reach the shaders. */
typedef struct {
  GrVertex g;
  uint8_t box[4];
  int16_t off[2];
} LVertex;
static LVertex s_lbuf[MAX_VERTEX_BUFFER_SIZE];
/* per triangle: 0 nearest texel from VRAM, 1 nearest from the atlas,
 * 2 filtered from the atlas, 3 as 1 with no transparent or STP texel
 * (gpu_opaque, D65) */
static uint8_t s_tkind[MAX_VERTEX_BUFFER_SIZE / 3 + 1];
static uint8_t s_tfmt[MAX_VERTEX_BUFFER_SIZE / 3 + 1]; /* per triangle: its draw's P_T* (D74) */
static int s_xmode;    /* any of the three below: draws use s_xbuf */
static int s_xattr;    /* attribute arrays 3-6 are enabled */
static int s_filter;   /* tex_filter=: 0 off, 1 bilinear, 2 3-point (D43) */
static int s_persp;    /* persp=1 */
static int s_subpixel; /* subpixel=1 */
static int s_cache;    /* tex_cache=1: unfiltered textures from the atlas too (D41) */
static int s_vc;       /* persp or subpixel: the vcache records and is read (D43) */
static int s_lean;     /* gpu_lean and s_xmode without s_vc: draws use s_lbuf (D70) */

static int lean_for(int xmode, int vc) { return g_vita_opts.gpu_lean && xmode && !vc; }

/* nd_direct (D99, psx_lean.h): the vertex buffer is drawn from the vertices
 * as they came (the walk's lean form, the UV box in their last 4 bytes),
 * and what depends on the atlas and the options per vertex from a side
 * stream: the atlas offset, then the flags gpu_lean keeps in tcx, tcy. The
 * same values reach the same attributes as from s_lbuf. */
typedef struct {
  int16_t off[2];
  uint8_t tc[2];
  uint8_t pad[2];
} DSide;
static DSide s_dside[MAX_VERTEX_BUFFER_SIZE];
static GLuint s_vbo_side;
static int s_direct; /* this vertex buffer: the slab's vertices with s_dside */
static struct {
  unsigned bufs, tris, conv, other;
  unsigned cbufs;           /* nd_direct=2: vertex buffers compared */
  uint64_t cverts, cbad;    /* ... their vertices, and those that differ */
  unsigned ctkind;          /* ... triangles whose kind differs */
} s_dst;

/* terrain_gpu=2, 3 (#355): the parts drawn in two passes, their runs of one
 * state, depth clears of their own, ranges of vertices sent */
static struct {
  unsigned parts, runs, clears, ranges;
} s_dst3;
/* Whether the walk may leave a list direct (native_draw.c reads it when the
 * list is linked): the lean vertex in gpu_fused's one pass. Set where the
 * options change, which the game thread waits for (gpu_thread.c's sync). */
static void direct_mode(void) { g_nd_direct_ok = s_lean && g_vita_opts.gpu_fused == 1; }

/* per 300-vblank report */
static struct {
  unsigned draws, tris, uploads, readbacks, replays, copies, moves, presents;
  unsigned terrain_direct, terrain_retry, terrain_replays;
  unsigned longest_draw, draw_splits;
  uint64_t terrain_replay_us;
  uint64_t upload_us, readback_us, expand_us;
  unsigned gl_draws;  /* glDrawArrays for the game's triangles (gpu_time=2) */
  unsigned sub_joins; /* untextured subtract draws joined (gpu_fused, D92) */
  uint64_t vbo_bytes, vbo_us; /* their glBufferData (gpu_time=2) */
  /* where the GL side's time goes (D99, the "gpu parts" line): vertex
   * buffers (expand_us is part of it), the draws' work before their batch,
   * the target logs' copies, and the batches' GL calls */
  uint64_t verts_us, pre_us, log_us, issue_us;
  /* D105: the whole of each entry point the layer's time is (prof.c's
   * "raster" on the game thread), and the GL calls inside the draws */
  uint64_t draw_us, draw_issue_us, clear_us, copy_us, read_us;
  /* D111: GR_ClearVRAM's parts (gpu_parts=1): the batch it sends first, its
   * VRAM rect in s_vram, the uploads and copies it sends (flush_pending),
   * and per target the log, the presentation slots, the bind and the
   * glClear; how many clears and pixels, and those left to the read-back */
  uint64_t clr_flush_us, clr_soft_us, clr_pend_us, clr_log_us, clr_pres_us, clr_bind_us,
      clr_gl_us, clr_px, clr_left;
  unsigned clears;
  unsigned captures, pres_copies, pres_late, pres_handed, pres_direct; /* presentation pictures (D69) */
  unsigned decodes;   /* atlas decode passes (each a scene on the 2048x2048 atlas) */
} s_st;

static uint64_t now_us(void) { return sceKernelGetProcessTimeWide(); }
/* gpu_parts=1 (D99): the clock for the "gpu parts" line's timers, else 0.
 * Off, they cost nothing: on hardware they added 0.17 ms per vblank (Y1). */
static inline uint64_t parts_us(void) { return g_vita_opts.gpu_parts ? now_us() : 0; }

/* prof.c's parts are the game thread's: on the render thread (D63) its
 * own report in gpu_thread.c counts this time instead */
static void gprof_enter(int part) {
  if (!g_rt_active)
    prof_enter(part);
}

static void gprof_leave(void) {
  if (!g_rt_active)
    prof_leave();
}

/* One frame per report is timed on the GPU: glFinish before its first draw
 * (the GPU is idle from there) and again before its swap. "frame" is from
 * that first draw to the GPU being done, CPU work included; "tail" is how
 * long the GPU still worked after the CPU had sent everything. A small tail
 * means the GPU keeps up with the CPU at this resolution.
 * gpu_time=2 (measurement only, docs/fps-plan.md) also does a glFinish at
 * that frame's capture, right after its last draw: the GPU only starts a
 * scene's pixels once the scene ends, so "scene" is about the GPU's own time
 * for the game's picture, apart from the CPU's. The tail then holds the
 * capture and present passes. */
static struct {
  int state; /* 0 idle, 1 armed, 2 timing */
  uint64_t t0;
  unsigned frame_us, tail_us, n, seq, taken;
  int scene_wait;    /* gpu_time=2: the next capture times the scene */
  unsigned scene_us; /* -1u: the timed frame had no capture */
} s_sample;

/* bench= (D41): time the next picture too, and read the last one timed */
void gl_arm_sample(void) {
  if (!s_sample.state)
    s_sample.state = 1;
}

/* From the game thread while the render thread may be timing the next one
 * (D63): seq is odd while frame_us and tail_us are written. */
int gl_take_sample(unsigned *frame_us, unsigned *tail_us) {
  unsigned seq = __atomic_load_n(&s_sample.seq, __ATOMIC_ACQUIRE);
  if ((seq & 1) || seq == s_sample.taken)
    return 0;
  *frame_us = s_sample.frame_us;
  *tail_us = s_sample.tail_us;
  __atomic_thread_fence(__ATOMIC_ACQUIRE);
  if (__atomic_load_n(&s_sample.seq, __ATOMIC_RELAXED) != seq)
    return 0;
  s_sample.taken = seq;
  return 1;
}

uint32_t g_gl_finish_us; /* in the timed frame's glFinish calls (gpu_thread.c leaves it out) */

static void batch_flush(void); /* gpu_join's held draws, to the GPU (D74) */

static void sample_begin(void) {
  if (s_sample.state == 1) {
    uint64_t t;
    batch_flush();
    t = now_us();
    glFinish();
    s_sample.t0 = now_us();
    g_gl_finish_us += (uint32_t)(s_sample.t0 - t);
    s_sample.state = 2;
    s_sample.scene_wait = g_vita_opts.gpu_time == 2 || g_vita_opts.gpu_bench;
    s_sample.scene_us = -1u;
  }
}

static void bench_sample(unsigned us);

/* gpu_time=2: the timed frame's scene, from its last draw to the GPU done */
static void sample_scene(void) {
  if (s_sample.state == 2 && s_sample.scene_wait) {
    uint64_t t = now_us();
    glFinish();
    s_sample.scene_us = (unsigned)(now_us() - t);
    g_gl_finish_us += s_sample.scene_us;
    s_sample.scene_wait = 0;
    if (g_vita_opts.gpu_bench)
      bench_sample(s_sample.scene_us);
  }
}

static int s_vgl_up; /* vglInitExtended has run */

/* Encore's GLES mode (#251 step 2, #283; ENC_GFX_GLES in encore/platform.h):
 * vitaGL keeps the GPU, the display queue and the swap (core_swaps 0: this
 * file calls vglSwapBuffers between enc_video_gpu_begin and _present), and
 * the backend paces. Its source is the 960x544 picture this file composes
 * (the 4:3 box of the 224 drawn lines and the 16:9 frame are its own, D67),
 * so the box is the whole screen. Its rate is the display's 60 Hz, never
 * the game's (50 Hz for PAL at its own timing): the render thread shows each
 * frame at its due display vblank (present_due=1, D112, D148), as the PC
 * opens at the display's rate so its backend never paces (G11). At 60 Hz
 * the backend's pacing is the display's vblank, which vitaGL's swap already
 * waits for (vglWaitVblankStart below): no wait of its own. Every video
 * call comes from the thread that runs vitaGL (the render thread, or the
 * game thread with render_thread=0), one GL context there and no second
 * one (the PC's G6). */
static int s_enc_open, s_enc_errs;
static uint32_t s_swaps; /* vglSwapBuffers calls: how far the pictures on their way are (psx_terrain.h) */

static void enc_err(const char *call, int r) {
  if (s_enc_errs++ < 4)
    vita_log("gpu: %s: %s (Encore's GLES mode, #283)", call, enc_error_name(r));
}

static int enc_open(void) {
  EncVideoConfig cfg = {0};
  EncGpu g;
  int r;
  cfg.source_width = SCREEN_W;
  cfg.source_height = SCREEN_H;
  cfg.refresh_hz = 60;
  cfg.aspect = ENC_ASPECT_STRETCH;
  cfg.vsync = 1;
  cfg.gfx = ENC_GFX_GLES;
  r = enc_video_open(&cfg);
  if (r == ENC_OK)
    r = enc_video_gpu(&g);
  if (r != ENC_OK) {
    enc_err("enc_video_open", r);
    return -1;
  }
  if (g.core_swaps) { /* the GLES mode's contract: the game swaps */
    vita_log("gpu: Encore's GLES mode swaps itself (core_swaps %d): not what vitaGL needs",
             g.core_swaps);
    return -1;
  }
  s_enc_open = 1;
  vita_log("gpu: video through Encore's platform interface: GLES %d.%d, vitaGL swaps "
           "(core_swaps 0), the backend paces at the display's 60 Hz (#283)", g.major, g.minor);
  return 0;
}

/* before a picture is drawn into the default framebuffer */
static void enc_begin(void) {
  EncGpuFrame f;
  int r = enc_video_gpu_begin(&f);
  if (r != ENC_OK)
    enc_err("enc_video_gpu_begin", r);
}

/* after its vglSwapBuffers */
static void enc_present(void) {
  int r = enc_video_gpu_present();
  if (r != ENC_OK)
    enc_err("enc_video_gpu_present", r);
}

/* Before the app's own exit (vita_gpu_stop, D120): no scene left on the GPU
 * and no flip in the display queue, so nothing of vitaGL's is under way
 * when the process goes. */
void gl_quit(void) {
  if (!s_vgl_up)
    return;
  glFinish();
  sceGxmDisplayQueueFinish();
  if (s_enc_open)
    enc_video_close();
  s_enc_open = 0;
}

/* every swap goes through here */
static void swap(void) {
  if (s_sample.state == 2) {
    uint64_t t1 = now_us(), t2;
    glFinish();
    t2 = now_us();
    g_gl_finish_us += (uint32_t)(t2 - t1);
    __atomic_store_n(&s_sample.seq, s_sample.seq + 1, __ATOMIC_RELAXED);
    __atomic_thread_fence(__ATOMIC_RELEASE);
    s_sample.frame_us = (unsigned)(t2 - s_sample.t0);
    s_sample.tail_us = (unsigned)(t2 - t1);
    s_sample.n++;
    __atomic_store_n(&s_sample.seq, s_sample.seq + 1, __ATOMIC_RELEASE);
    s_sample.state = 0;
  }
  vita_gpu_meter_display(1); /* this scene's time isn't the GPU's work (gpu_meter.c, D75) */
  vglSwapBuffers(GL_FALSE);
  s_swaps++;
  vita_gpu_meter_display(0);
  gs_forget(); /* vitaGL's own work at the swap (D171) */
  s_dok = s_dclean = 0;
  enc_present();
}

/* ---- shaders (GLSL ES 1.00, run through vitaGL's translator) ---- */

/* No divisions and no mod(): Vita3K's shader recompiler mishandles some
 * (a floor() result divided by a constant vector, as a texture coordinate,
 * stops the frame). Every divisor here is a power of two, so multiplying by
 * its reciprocal is exact, and md(x, n) is mod() for n = 2^k. */
#define GLSL_MD                                                                \
  "float md(float qv, float qn, float qinv) { return qv - qn * floor(qv * qinv); }\n"

/* terrain_gpu=2, 3 (#355) compiles the primitives' vertex shaders with
 * DEPTH: the depth is the triangle's key (psx_gpu.h PSX_KEY_OF: the dither
 * byte, then a), 1 - key / 65536, the same over the whole triangle whatever
 * its w. Without it, 0 as before, and nothing tests it. */
#define VS_DEPTH                                                               \
  "#ifdef DEPTH\n"                                                             \
  "  float qz = 1.0 - (a_tex.w * 256.0 + floor(a_col.w * 255.0 + 0.5)) * (1.0 / 65536.0);\n" \
  "#else\n"                                                                    \
  "  const float qz = 0.0;\n"                                                  \
  "#endif\n"
static const char k_vs_depth_def[] = "#define DEPTH 1\n";
static const char k_vs_lean_depth_def[] = "#define LEAN 1\n#define DEPTH 1\n";

static const char k_vs_prim[] =
    "attribute vec4 a_pos;\n" /* x, y, tpage, clut (shorts) */
    "attribute vec4 a_tex;\n" /* u, v, bright, dither (bytes) */
    "attribute vec4 a_col;\n" /* r, g, b, a (normalised) */
    "uniform vec4 u_xf;\n"    /* xy: offset to target pixels, zw: 2 / size */
    "varying vec2 v_uv;\n"
    "varying vec4 v_col;\n"
    "varying vec4 v_pc;\n"    /* page x, y; clut x, y (VRAM words) */
    GLSL_MD
    "void main() {\n"
    VS_DEPTH
    "  gl_Position = vec4((a_pos.xy + u_xf.xy) * u_xf.zw - 1.0, qz, 1.0);\n"
    "  v_uv = a_tex.xy;\n"
    "  v_col = a_col;\n"
    "  float qpage = md(a_pos.z, 65536.0, 1.0 / 65536.0);\n"
    "  float qclut = md(a_pos.w, 65536.0, 1.0 / 65536.0);\n"
    "  v_pc = vec4(md(qpage, 16.0, 0.0625) * 64.0, md(floor(qpage * 0.0625), 2.0, 0.5) * 256.0,\n"
    "              md(qclut, 64.0, 0.015625) * 16.0, md(floor(qclut * 0.015625), 512.0, 1.0 / 512.0));\n"
    "}\n";

/* k_vs_prim for the expanded vertex (D39). Clip coordinates times w: the
 * same picture for w = 1, perspective-correct varyings otherwise. */
/* gpu_lean=1 (D70) compiles it with LEAN: without persp and subpixel the
 * vertex has no sub-pixel offset and no w (the expansion wrote 0 and 1:
 * the same position), so it drops them, and the box comes as bytes. */
static const char k_vs_lean_def[] = "#define LEAN 1\n";
static const char k_vs_prim_x[] =
    "attribute vec4 a_pos;\n"   /* x, y, tpage, clut (shorts), as k_vs_prim */
    "attribute vec4 a_tex;\n"   /* u, v, bright, dither (bytes) */
    "attribute vec4 a_col;\n"
    "attribute vec4 a_box;\n"   /* u0, v0, u1, v1: page texels the filter may read */
    "attribute vec2 a_offd;\n"  /* atlas minus page texel */
    "#ifndef LEAN\n"
    "attribute vec3 a_qw;\n"    /* offset from the integer position (pixels), w */
    "#endif\n"
    "attribute vec2 a_flags;\n" /* filtered from the atlas, wraps (bytes) */
    "uniform vec4 u_xf;\n"
    "varying vec2 v_uv;\n"
    "varying vec4 v_col;\n"
    "varying vec4 v_pc;\n"
    "varying vec4 v_box;\n"
    "varying vec2 v_filt;\n"
    "varying vec2 v_off;\n"
    GLSL_MD
    "void main() {\n"
    VS_DEPTH
    "#ifdef LEAN\n"
    "  gl_Position = vec4((a_pos.xy + u_xf.xy) * u_xf.zw - 1.0, qz, 1.0);\n"
    "#else\n"
    "  vec2 qxy = a_pos.xy + a_qw.xy;\n"
    "  gl_Position = vec4(((qxy + u_xf.xy) * u_xf.zw - 1.0) * a_qw.z, qz * a_qw.z, a_qw.z);\n"
    "#endif\n"
    "  v_uv = a_tex.xy;\n"
    "  v_filt = a_flags;\n"
    "  v_box = a_box;\n"
    "  v_off = a_offd.xy;\n"
    "  v_col = a_col;\n"
    "  float qpage = md(a_pos.z, 65536.0, 1.0 / 65536.0);\n"
    "  float qclut = md(a_pos.w, 65536.0, 1.0 / 65536.0);\n"
    "  v_pc = vec4(md(qpage, 16.0, 0.0625) * 64.0, md(floor(qpage * 0.0625), 2.0, 0.5) * 256.0,\n"
    "              md(qclut, 64.0, 0.015625) * 16.0, md(floor(qclut * 0.015625), 512.0, 1.0 / 512.0));\n"
    "}\n";

/* VRAM word (qx, qy) as its low and high byte, 0..255. The texture is
 * 512x512 RGBA8: texel i holds words 2i (r, g) and 2i+1 (b, a). Names are
 * q-prefixed: vitaGL's translator adds its own (a 'y' among them). */
#define FS_VRAM                                                                \
  GLSL_MD                                                                      \
  "uniform sampler2D s_vram;\n"                                                \
  "vec2 vram(float qx, float qy) {\n"                                          \
  "  float qwx = md(qx, 1024.0, 1.0 / 1024.0);\n"                              \
  "  float qwy = md(qy, 512.0, 1.0 / 512.0);\n"                                \
  "  float qhalf = floor(qwx * 0.5);\n"                                        \
  "  vec4 qtex = texture2D(s_vram, vec2(qhalf + 0.5, qwy + 0.5) * (1.0 / 512.0));\n" \
  "  vec2 qbytes = mix(qtex.xy, qtex.zw, qwx - qhalf * 2.0);\n"                \
  "  return floor(qbytes * 255.0 + 0.5);\n"                                    \
  "}\n"                                                                        \
  "vec3 rgb15(vec2 qc) {\n"                                                    \
  "  float qgreen = floor(qc.x * 0.03125) + md(qc.y, 4.0, 0.25) * 8.0;\n"      \
  "  return vec3(md(qc.x, 32.0, 0.03125), qgreen, md(floor(qc.y * 0.25), 32.0, 0.03125)) * (8.0 / 255.0);\n" \
  "}\n"

/* The texel quv of the page qpc (VRAM words: page x, y; clut x, y) as its
 * 16-bit colour qc (low, high byte), for FMT 0 (4-bit), 1 (8-bit), 2 (15-bit) */
#define TEX_DECODE                                                             \
  "#if FMT == 0\n"                                                             \
  "  vec2 qword = vram(qpc.x + floor(quv.x * 0.25), qpc.y + quv.y);\n"         \
  "  float qn = md(quv.x, 4.0, 0.25);\n"                                       \
  "  float qbyte = mix(qword.x, qword.y, step(2.0, qn));\n"                    \
  "  float qhi = floor(qbyte * 0.0625);\n"                                     \
  "  float qidx = mix(qbyte - qhi * 16.0, qhi, md(qn, 2.0, 0.5));\n"           \
  "  vec2 qc = vram(qpc.z + qidx, qpc.w);\n"                                   \
  "#elif FMT == 1\n"                                                           \
  "  vec2 qword = vram(qpc.x + floor(quv.x * 0.5), qpc.y + quv.y);\n"          \
  "  vec2 qc = vram(qpc.z + mix(qword.x, qword.y, md(quv.x, 2.0, 0.5)), qpc.w);\n" \
  "#else\n"                                                                    \
  "  vec2 qc = vram(qpc.x + quv.x, qpc.y + quv.y);\n"                          \
  "#endif\n"

/* u_semi: x = colour scale and y = alpha for blended pixels (the blend is
 * ONE, ONE_MINUS_SRC_ALPHA); z = 1: draw only STP=0 texels, 2: only STP=1. */
static const char k_fs_prim_head[] =
    "varying vec2 v_uv;\n"
    "varying vec4 v_col;\n"
    "varying vec4 v_pc;\n"
    "uniform vec3 u_semi;\n" FS_VRAM;

static const char k_fs_untex[] =
    "void main() {\n"
    "  gl_FragColor = vec4(v_col.xyz * u_semi.x, u_semi.y);\n"
    "}\n";

static const char k_fs_tex_body[] =
    "void main() {\n"
    "  vec2 quv = floor(v_uv + 0.002);\n"
    "  quv = quv - 256.0 * floor(quv * (1.0 / 256.0));\n"
    "  vec4 qpc = floor(v_pc + 0.5);\n"
    "#if FMT == 0\n"
    "  vec2 qword = vram(qpc.x + floor(quv.x * 0.25), qpc.y + quv.y);\n"
    "  float qn = md(quv.x, 4.0, 0.25);\n"
    "  float qbyte = mix(qword.x, qword.y, step(2.0, qn));\n"
    "  float qhi = floor(qbyte * 0.0625);\n"
    "  float qidx = mix(qbyte - qhi * 16.0, qhi, md(qn, 2.0, 0.5));\n"
    "  vec2 qc = vram(qpc.z + qidx, qpc.w);\n"
    "#elif FMT == 1\n"
    "  vec2 qword = vram(qpc.x + floor(quv.x * 0.5), qpc.y + quv.y);\n"
    "  vec2 qc = vram(qpc.z + mix(qword.x, qword.y, md(quv.x, 2.0, 0.5)), qpc.w);\n"
    "#else\n"
    "  vec2 qc = vram(qpc.x + quv.x, qpc.y + quv.y);\n"
    "#endif\n"
    "  if (qc.x + qc.y == 0.0) discard;\n"
    "  float qstp = step(128.0, qc.y);\n"
    "  if ((u_semi.z == 1.0 && qstp > 0.5) || (u_semi.z == 2.0 && qstp < 0.5)) discard;\n"
    "  vec3 qrgb = rgb15(qc) * v_col.xyz * (255.0 / 128.0);\n"
    "  gl_FragColor = mix(vec4(qrgb, 1.0), vec4(qrgb * u_semi.x, u_semi.y), qstp);\n"
    "}\n";

/* tex_filter= (D39, D41): textured polygons are filtered from the decoded
 * atlas (v_filt.x), where each texel is already RGB with its kind in alpha:
 * 0 transparent, 1 opaque, 0.5 opaque with STP. The filter (FILTER 1:
 * N64-style 3-point, 2: bilinear) reads texels clamped to the triangle's UV
 * box, so neighbouring textures never bleed in, or wrapped within its
 * 32x32 tile (v_filt.y; expand() says which). Transparent texels get no
 * weight and the colour is renormalised over the rest, so cut-out edges
 * don't darken; a pixel is drawn where at least half the weight is opaque.
 * STP is the weighted majority, the same in both subtract passes.
 * Everything else (sprites, tiles, anything not in the atlas) is drawn by
 * the persp/subpixel-only programs, which sample the nearest texel from
 * VRAM: draw() splits a draw into runs of each. One shader with both paths
 * behind a branch drew nothing in Vita3K (texture reads in a dynamic
 * branch), so there is no branch. */
static const char k_fs_filt_body[] =
    "varying vec4 v_box;\n"
    "varying vec2 v_filt;\n"
    "varying vec2 v_off;\n"
    "uniform sampler2D s_atlas;\n"
    /* rgb; w: 0 transparent, 1 opaque, 2 opaque with STP; q in the page */
    "vec4 qtap(vec2 q) {\n"
    "  vec4 qt = texture2D(s_atlas, (q + floor(v_off + 0.5) + 0.5) * (1.0 / 2048.0));\n"
    "  return vec4(qt.xyz, step(0.5, qt.w) * (1.0 + step(qt.w, 0.998)));\n"
    "}\n"
    "void main() {\n"
    "  vec3 qrgb;\n"
    "  float qstp;\n"
    "  {\n"
    "    vec4 qbox = floor(v_box + 0.5);\n"
    "    float qwrap = step(0.5, v_filt.y);\n"
    "    vec2 qf = v_uv - 0.5;\n"
    "    vec2 qb = floor(qf);\n"
    "    vec2 qfr = qf - qb;\n"
    "    vec2 qr0 = qb - qbox.xy, qr1 = qr0 + 1.0;\n"
    "    vec2 q0 = mix(clamp(qb, qbox.xy, qbox.zw), qbox.xy + qr0 - 32.0 * floor(qr0 * 0.03125), qwrap);\n"
    "    vec2 q1 = mix(clamp(qb + 1.0, qbox.xy, qbox.zw), qbox.xy + qr1 - 32.0 * floor(qr1 * 0.03125), qwrap);\n"
    "    vec4 qt10 = qtap(vec2(q1.x, q0.y));\n"
    "    vec4 qt01 = qtap(vec2(q0.x, q1.y));\n"
    "#if FILTER == 1\n"
    "    float qlo = step(qfr.x + qfr.y, 1.0);\n"
    "    vec4 qta = qtap(mix(q1, q0, qlo));\n"
    "    vec3 qw = mix(vec3(qfr.x + qfr.y - 1.0, 1.0 - qfr.y, 1.0 - qfr.x),\n"
    "                  vec3(1.0 - qfr.x - qfr.y, qfr.x, qfr.y), qlo);\n"
    "    vec4 qtb = vec4(0.0);\n"
    "    float qwb = 0.0;\n"
    "#else\n"
    "    vec4 qta = qtap(q0);\n"
    "    vec4 qtb = qtap(q1);\n"
    "    vec3 qw = vec3((1.0 - qfr.x) * (1.0 - qfr.y), qfr.x * (1.0 - qfr.y), (1.0 - qfr.x) * qfr.y);\n"
    "    float qwb = qfr.x * qfr.y;\n"
    "#endif\n"
    "    vec4 qcode = vec4(qta.w, qt10.w, qt01.w, qtb.w);\n"
    "    vec4 qa = vec4(qw, qwb) * min(qcode, 1.0);\n"
    "    float qsum = qa.x + qa.y + qa.z + qa.w;\n"
    "    if (qsum < 0.5) discard;\n"
    "    qrgb = (qta.xyz * qa.x + qt10.xyz * qa.y + qt01.xyz * qa.z + qtb.xyz * qa.w) / qsum;\n"
    "    qstp = step(0.5 * qsum, dot(qa, step(1.5, qcode)));\n"
    "  }\n"
    "  if ((u_semi.z == 1.0 && qstp > 0.5) || (u_semi.z == 2.0 && qstp < 0.5)) discard;\n"
    "  qrgb = qrgb * v_col.xyz * (255.0 / 128.0);\n"
    "  gl_FragColor = mix(vec4(qrgb, 1.0), vec4(qrgb * u_semi.x, u_semi.y), qstp);\n"
    "}\n";

/* tex_cache= (D41): the nearest texel, from the decoded atlas: one fetch
 * instead of k_fs_tex_body's index and CLUT reads, the same pixels. The
 * page coordinates are interpolated as k_fs_tex_body's are and the atlas
 * offset added after: atlas coordinates (up to 1023) interpolated lost
 * enough precision to pick the neighbouring texel at a few pixels. */
static const char k_fs_atlas_body[] =
    "varying vec4 v_box;\n"
    "varying vec2 v_off;\n"
    "uniform sampler2D s_atlas;\n"
    "void main() {\n"
    "  vec4 qbox = floor(v_box + 0.5);\n"
    "  vec2 q = clamp(floor(v_uv + 0.002), qbox.xy, qbox.zw) + floor(v_off + 0.5);\n"
    "  vec4 qt = texture2D(s_atlas, (q + 0.5) * (1.0 / 2048.0));\n"
    "  if (qt.w < 0.5) discard;\n"
    "  float qstp = step(qt.w, 0.998);\n"
    "  if ((u_semi.z == 1.0 && qstp > 0.5) || (u_semi.z == 2.0 && qstp < 0.5)) discard;\n"
    "  vec3 qrgb = qt.xyz * v_col.xyz * (255.0 / 128.0);\n"
    "  gl_FragColor = mix(vec4(qrgb, 1.0), vec4(qrgb * u_semi.x, u_semi.y), qstp);\n"
    "}\n";

/* gpu_opaque=1 (D65): k_fs_atlas_body for a triangle whose atlas blocks
 * hold no transparent texel and none with STP (known when the block is
 * decoded, atlas_find): nothing is discarded and nothing blends by texel, so
 * the same pixels come out of fewer instructions, with no discard. */
static const char k_fs_atlas_plain_body[] =
    "varying vec4 v_box;\n"
    "varying vec2 v_off;\n"
    "uniform sampler2D s_atlas;\n"
    "void main() {\n"
    "  vec4 qbox = floor(v_box + 0.5);\n"
    "  vec2 q = clamp(floor(v_uv + 0.002), qbox.xy, qbox.zw) + floor(v_off + 0.5);\n"
    "  vec4 qt = texture2D(s_atlas, (q + 0.5) * (1.0 / 2048.0));\n"
    "  gl_FragColor = vec4(qt.xyz * v_col.xyz * (255.0 / 128.0), 1.0);\n"
    "}\n";

/* gpu_uber=1 (D74): k_fs_atlas_plain_body that also draws the untextured
 * triangles of an opaque draw (expand() marks them with flags.x = 2), so a
 * draw where textured and untextured triangles alternate is one program
 * instead of a switch at each change. An untextured pixel's colour is
 * selected, not computed: v_col exactly, as k_fs_untex's v_col * 1.0. It
 * reads a texel it doesn't use. */
static const char k_fs_atlas_uber_body[] =
    "varying vec4 v_box;\n"
    "varying vec2 v_filt;\n"
    "varying vec2 v_off;\n"
    "uniform sampler2D s_atlas;\n"
    "void main() {\n"
    "  vec4 qbox = floor(v_box + 0.5);\n"
    "  vec2 q = clamp(floor(v_uv + 0.002), qbox.xy, qbox.zw) + floor(v_off + 0.5);\n"
    "  vec4 qt = texture2D(s_atlas, (q + 0.5) * (1.0 / 2048.0));\n"
    "  vec3 qrgb = qt.xyz * v_col.xyz * (255.0 / 128.0);\n"
    "  gl_FragColor = vec4(v_filt.x > 1.5 ? v_col.xyz : qrgb, 1.0);\n"
    "}\n";

/* tex_filter=1 on opaque draws (D43): the atlas sampled with the GPU's own
 * bilinear filter, one fetch. The manual taps above cost the hardware about
 * as much as the old palette decode (13 ms of GPU a frame at native
 * resolution). Transparent texels are black with alpha 0, so the fetched
 * colour is already weighted by coverage: dividing by alpha renormalises
 * it, and a pixel is drawn where at least half the weight is opaque, as in
 * k_fs_filt_body. The UV is clamped half a texel inside the box, so the
 * neighbour block gets no weight, or wrapped within the tile, whose atlas
 * entry has a 16-texel margin decoded from the tile's other side. STP plays
 * no part in an opaque draw. */
static const char k_fs_hw_body[] =
    "varying vec4 v_box;\n"
    "varying vec2 v_filt;\n"
    "varying vec2 v_off;\n"
    "uniform sampler2D s_atlas;\n"
    "void main() {\n"
    "  vec4 qbox = floor(v_box + 0.5);\n"
    "  vec2 qr = v_uv - qbox.xy;\n"
    "  vec2 qp = mix(clamp(v_uv, qbox.xy + 0.5, qbox.zw + 0.5),\n"
    "                qbox.xy + qr - 32.0 * floor(qr * 0.03125), step(0.5, v_filt.y));\n"
    "  vec4 qt = texture2D(s_atlas, (qp + floor(v_off + 0.5)) * (1.0 / 2048.0));\n"
    "  if (qt.w < 0.5) discard;\n"
    "  gl_FragColor = vec4(qt.xyz * (1.0 / qt.w) * v_col.xyz * (255.0 / 128.0), 1.0);\n"
    "}\n";

/* The atlas's decode pass (D41, D43): one texel of a page -> RGB, and in
 * alpha 0 transparent (black), 1 opaque, 254/255 opaque with STP. v_src is
 * the texel relative to v_org.xy, wrapped every v_org.z texels (32: a tile
 * with its margin; 256: no wrap); v_org.w = 1 / v_org.z. */
static const char k_vs_decode[] =
    "attribute vec2 a_ndc;\n"
    "attribute vec2 a_src;\n" /* texel from the origin (centres at +0.5) */
    "attribute vec2 a_pc;\n"  /* tpage, clut */
    "attribute vec4 a_org;\n" /* origin in the page, period, 1 / period */
    "varying vec2 v_src;\n"
    "varying vec4 v_pc;\n"
    "varying vec4 v_org;\n"
    GLSL_MD
    "void main() {\n"
    "  gl_Position = vec4(a_ndc, 0.0, 1.0);\n"
    "  v_src = a_src;\n"
    "  v_org = a_org;\n"
    "  float qpage = md(a_pc.x, 65536.0, 1.0 / 65536.0);\n"
    "  float qclut = md(a_pc.y, 65536.0, 1.0 / 65536.0);\n"
    "  v_pc = vec4(md(qpage, 16.0, 0.0625) * 64.0, md(floor(qpage * 0.0625), 2.0, 0.5) * 256.0,\n"
    "              md(qclut, 64.0, 0.015625) * 16.0, md(floor(qclut * 0.015625), 512.0, 1.0 / 512.0));\n"
    "}\n";

static const char k_fs_decode[] =
    "varying vec2 v_src;\n"
    "varying vec4 v_pc;\n"
    "varying vec4 v_org;\n" FS_VRAM
    "void main() {\n"
    "  vec2 qs = floor(v_src);\n"
    "  vec2 quv = floor(v_org.xy + 0.5) + qs - v_org.z * floor(qs * v_org.w + 0.001);\n"
    "  vec4 qpc = floor(v_pc + 0.5);\n"
    TEX_DECODE
    "  gl_FragColor = vec4(rgb15(qc), step(0.5, qc.x + qc.y) * mix(1.0, 254.0 / 255.0, step(128.0, qc.y)));\n"
    "}\n";

static const char k_vs_quad[] =
    "attribute vec2 a_ndc;\n"
    "attribute vec2 a_src;\n"
    "varying vec2 v_src;\n"
    "void main() {\n"
    "  gl_Position = vec4(a_ndc, 0.0, 1.0);\n"
    "  v_src = a_src;\n"
    "}\n";

static const char k_fs_vram15[] = /* v_src: VRAM coordinates */
    "varying vec2 v_src;\n" FS_VRAM
    "void main() {\n"
    "  vec2 qp = floor(v_src + 0.002);\n"
    "  gl_FragColor = vec4(rgb15(vram(qp.x, qp.y)), 1.0);\n"
    "}\n";

static const char k_fs_tex[] = /* v_src: texture coordinates */
    "varying vec2 v_src;\n"
    "uniform sampler2D s_tex;\n"
    "void main() {\n"
    "  gl_FragColor = vec4(texture2D(s_tex, v_src).xyz, 1.0);\n"
    "}\n";

/* vitaGL reports GL_COMPILE_STATUS true even when its shader compiler failed
 * (and the program then can't be used), so the compiler's own messages are
 * what tells: an error during a compile fails it. */
static int s_shark_errors;

static void shark_log(const char *msg, shark_log_level level, int line) {
  vita_log("gpu: shader compiler %s, line %d: %s",
           level == SHARK_LOG_ERROR ? "error" : level == SHARK_LOG_WARNING ? "warning" : "info",
           line, msg);
  if (level == SHARK_LOG_ERROR)
    s_shark_errors++;
}

static GLuint compile(GLenum type, const char *const *src, int n, const char *what) {
  GLuint s = glCreateShader(type);
  GLint ok = 0;
  int errors = s_shark_errors;
  glShaderSource(s, n, src, NULL);
  glCompileShader(s);
  glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
  if (!ok || s_shark_errors != errors) {
    char info[1024] = "";
    glGetShaderInfoLog(s, sizeof info, NULL, info);
    vita_log("gpu: %s %s shader does not compile: %s", what,
             type == GL_VERTEX_SHADER ? "vertex" : "fragment", info);
    glDeleteShader(s);
    return 0;
  }
  return s;
}

/* ---- the program cache (#201) ----
 * Compiling is what the start-up's seconds are (10 s on hardware for the
 * default's programs): vitaGL's runtime compiler, libshacccg, runs for every
 * shader. The installed vitaGL is built without HAVE_SHADER_CACHE (its
 * vglSetShaderCachePath is an empty function), but it has program binaries:
 * glGetProgramBinary gives a linked program's GXP code, uniforms' matrix
 * list and attribute bindings, and glProgramBinary links a program from
 * them without the compiler. So each program linked here is written to
 * ux0:data/spyro/shader_cache/KEY.bin and read back at later starts.
 * KEY hashes everything the binary depends on: the program's sources and
 * attribute bindings, and the stamp: this format's version, the compiler's
 * options, the vitaGL and vitashark libraries linked (their SHA-1 at
 * configure time, SPYRO_VGL_ID from CMakeLists.txt) and the compiler module
 * found (size and date of each libshacccg.suprx place). The stamp is also
 * in the folder's "stamp" file: a different one (a new vitaGL, compiler or
 * format) empties the folder first, so old binaries never pile up. Each
 * file carries its key, length and a checksum; one that doesn't match, or
 * doesn't link, is removed and the program compiled. shader_cache=0: no
 * cache, everything compiled, as before. */
#ifndef SPYRO_VGL_ID
#define SPYRO_VGL_ID "unknown"
#endif
/* ux0:data/spyro/shader_cache: in the data folder Encore's enc_path names
 * (main.c's paths_init, #287), not the backend's cache/ (gap G20); set at
 * sc_init */
static char s_sc_dir[96]; /* "ux0:data/spyro/shader_cache" */
#define SC_MAGIC 0x43535053u /* "SPSC" */
#define SC_VERSION 1u
#define SC_MAX_BYTES (1u << 20)
/* vglSetupRuntimeShaderCompiler's arguments: exact float maths (D65) */
#define SC_OPT SHARK_OPT_DEFAULT
#define SC_FASTMATH 0
#define SC_FASTPREC 0
#define SC_FASTINT 0

typedef struct {
  uint32_t magic, version;
  uint64_t key;
  uint32_t len, sum; /* payload bytes, FNV-1a 32 of them */
} ScHead;

typedef struct {
  GLuint index;
  const char *name;
} Bind;

static int s_sc_on;
static uint64_t s_sc_stamp;
static struct {
  int programs, hits, misses, written, dropped, write_fail;
  uint64_t hit_us, miss_us;
} s_sc;

static uint64_t sc_fnv64(uint64_t h, const void *p, size_t n) {
  const uint8_t *b = p;
  while (n--) {
    h ^= *b++;
    h *= 0x100000001b3ull;
  }
  return h;
}

static uint32_t sc_fnv32(const void *p, size_t n) {
  const uint8_t *b = p;
  uint32_t h = 0x811c9dc5u;
  while (n--) {
    h ^= *b++;
    h *= 0x01000193u;
  }
  return h;
}

static uint64_t sc_str(uint64_t h, const char *s) { return sc_fnv64(h, s, strlen(s) + 1); }

static void sc_path(char *out, size_t n, uint64_t key, const char *ext) {
  snprintf(out, n, "%s/%016llx.%s", s_sc_dir, (unsigned long long)key, ext);
}

/* Once, before the first program: the stamp, and the folder emptied when
 * its stamp file names another. */
static void sc_init(void) {
  char own[160], stamp[192];
  const char *const shacc[3] = {"ur0:data/libshacccg.suprx", "ur0:data/external/libshacccg.suprx",
                                own};
  const uint32_t opts[5] = {SC_VERSION, SC_OPT, SC_FASTMATH, SC_FASTPREC, SC_FASTINT};
  uint64_t h = 0xcbf29ce484222325ull;
  char line[32] = "", buf[64];
  int i, removed = 0;
  SceUID fd;
  snprintf(own, sizeof own, "%s/libshacccg.suprx", vita_data_dir());
  snprintf(s_sc_dir, sizeof s_sc_dir, "%s/shader_cache", vita_data_dir());
  snprintf(stamp, sizeof stamp, "%s/stamp", s_sc_dir);
  if (!g_vita_opts.shader_cache) {
    vita_log("gpu: shader cache off (shader_cache=0): every program compiled (#201)");
    return;
  }
  h = sc_fnv64(h, opts, sizeof opts);
  h = sc_str(h, SPYRO_VGL_ID);
  for (i = 0; i < 3; i++) {
    SceIoStat st;
    int32_t ok = sceIoGetstat(shacc[i], &st) >= 0;
    h = sc_fnv64(h, &ok, sizeof ok);
    if (ok) {
      h = sc_fnv64(h, &st.st_size, sizeof st.st_size);
      h = sc_fnv64(h, &st.st_mtime, sizeof st.st_mtime);
    }
  }
  s_sc_stamp = h;
  sceIoMkdir(s_sc_dir, 0777);
  if ((fd = sceIoOpen(stamp, SCE_O_RDONLY, 0)) >= 0) {
    int n = sceIoRead(fd, line, sizeof line - 1);
    line[n > 0 ? n : 0] = 0;
    sceIoClose(fd);
  }
  snprintf(buf, sizeof buf, "%016llx\n", (unsigned long long)h);
  if (strcmp(line, buf)) {
    SceUID d = sceIoDopen(s_sc_dir);
    if (d >= 0) {
      SceIoDirent e;
      while (sceIoDread(d, &e) > 0) {
        size_t n = strlen(e.d_name);
        char path[300];
        if (n > 4 && (!strcmp(e.d_name + n - 4, ".bin") || !strcmp(e.d_name + n - 4, ".tmp"))) {
          snprintf(path, sizeof path, "%s/%s", s_sc_dir, e.d_name);
          if (sceIoRemove(path) >= 0)
            removed++;
        }
      }
      sceIoDclose(d);
    }
    if ((fd = sceIoOpen(stamp, SCE_O_WRONLY | SCE_O_CREAT | SCE_O_TRUNC, 0777)) < 0 ||
        sceIoWrite(fd, buf, (SceSize)strlen(buf)) != (int)strlen(buf)) {
      vita_log("gpu: shader cache: %s/stamp can't be written (%08x): cache off", s_sc_dir,
               (unsigned)fd);
      if (fd >= 0)
        sceIoClose(fd);
      return;
    }
    sceIoClose(fd);
    vita_log("gpu: shader cache %s, stamp %016llx: new (%s; %d old files removed) (#201)", s_sc_dir,
             (unsigned long long)h, line[0] ? "the vitaGL, compiler or format changed" : "none before",
             removed);
  } else {
    vita_log("gpu: shader cache %s, stamp %016llx (#201)", s_sc_dir, (unsigned long long)h);
  }
  s_sc_on = 1;
}

static uint64_t sc_key(const char *const *vs, int nvs, const char *const *fs, int nfs,
                       const Bind *b, int nb) {
  uint64_t h = s_sc_stamp;
  int i;
  for (i = 0; i < nvs; i++)
    h = sc_str(h, vs[i]);
  h = sc_str(h, "\x01fragment");
  for (i = 0; i < nfs; i++)
    h = sc_str(h, fs[i]);
  h = sc_str(h, "\x01bindings");
  for (i = 0; i < nb; i++) {
    h = sc_fnv64(h, &b[i].index, sizeof b[i].index);
    h = sc_str(h, b[i].name);
  }
  return h;
}

/* The program from the cache: 1 = linked, 0 = not there (or dropped). */
static int sc_load(Prog *p, uint64_t key) {
  char path[128];
  ScHead hd;
  uint8_t *buf;
  GLint ok = 0;
  SceUID fd;
  int r;
  sc_path(path, sizeof path, key, "bin");
  if ((fd = sceIoOpen(path, SCE_O_RDONLY, 0)) < 0)
    return 0;
  r = sceIoRead(fd, &hd, sizeof hd);
  if (r != (int)sizeof hd || hd.magic != SC_MAGIC || hd.version != SC_VERSION || hd.key != key ||
      hd.len == 0 || hd.len > SC_MAX_BYTES) {
    sceIoClose(fd);
    goto drop;
  }
  buf = malloc(hd.len);
  r = buf ? sceIoRead(fd, buf, hd.len) : -1;
  sceIoClose(fd);
  if (r != (int)hd.len || sc_fnv32(buf, hd.len) != hd.sum) {
    free(buf);
    goto drop;
  }
  p->prog = glCreateProgram();
  glProgramBinary(p->prog, 0, buf, (GLsizei)hd.len);
  free(buf);
  glGetProgramiv(p->prog, GL_LINK_STATUS, &ok);
  if (ok)
    return 1;
  glDeleteProgram(p->prog);
  p->prog = 0;
drop:
  vita_log("gpu: shader cache: %s doesn't match or link: removed, compiling", path);
  sceIoRemove(path);
  s_sc.dropped++;
  return 0;
}

/* A program just linked, to the cache (written to .tmp, then renamed, so a
 * file cut off by a power-off is never a .bin); the bytes written, or 0. */
static unsigned sc_save(GLuint prog, uint64_t key) {
  char path[128], tmp[128];
  GLint len = 0;
  GLsizei got = 0;
  GLenum fmt = 0;
  ScHead hd = {SC_MAGIC, SC_VERSION, key, 0, 0};
  uint8_t *buf;
  SceUID fd;
  int ok;
  glGetProgramiv(prog, GL_PROGRAM_BINARY_LENGTH, &len);
  if (len <= 0 || (unsigned)len > SC_MAX_BYTES)
    goto fail;
  /* glGetProgramBinary doesn't check bufSize: room past the length it gave */
  if (!(buf = malloc((size_t)len + 4096)))
    goto fail;
  glGetProgramBinary(prog, len, &got, &fmt, buf);
  if (got <= 0 || got > len) {
    free(buf);
    goto fail;
  }
  hd.len = (uint32_t)got;
  hd.sum = sc_fnv32(buf, (size_t)got);
  sc_path(path, sizeof path, key, "bin");
  sc_path(tmp, sizeof tmp, key, "tmp");
  fd = sceIoOpen(tmp, SCE_O_WRONLY | SCE_O_CREAT | SCE_O_TRUNC, 0777);
  ok = fd >= 0 && sceIoWrite(fd, &hd, sizeof hd) == (int)sizeof hd &&
       sceIoWrite(fd, buf, (SceSize)got) == (int)got;
  if (fd >= 0)
    sceIoClose(fd);
  free(buf);
  if (!ok || sceIoRename(tmp, path) < 0) {
    sceIoRemove(tmp);
    goto fail;
  }
  s_sc.written++;
  return (unsigned)(sizeof hd + (unsigned)got);
fail:
  if (!s_sc.write_fail++)
    vita_log("gpu: shader cache: a program can't be written to %s (length %d)", s_sc_dir, (int)len);
  return 0;
}

static int link(Prog *p, const char *const *vs, int nvs, const char *const *fs, int nfs,
                int quad, const char *what) {
  Bind b[8];
  int nb = 0, i, hit = 0;
  unsigned bytes = 0;
  uint64_t key = 0, t0 = now_us(), us;
  GLint ok = 0;
  if (quad) {
    b[nb++] = (Bind){0, "a_ndc"};
    b[nb++] = (Bind){1, "a_src"};
    if (vs[0] == k_vs_decode) {
      b[nb++] = (Bind){3, "a_pc"};
      b[nb++] = (Bind){4, "a_org"};
    }
  } else if (what[0] == 't' && !strncmp(what, "terrain", 7)) { /* gl_terrain_link's */
    b[nb++] = (Bind){TERRAIN_A_POS, "a_pos"};
    b[nb++] = (Bind){TERRAIN_A_CENTRE, "a_centre"};
    b[nb++] = (Bind){TERRAIN_A_NEAR, "a_near"};
    b[nb++] = (Bind){TERRAIN_A_TILE, "a_tile"};
    b[nb++] = (Bind){TERRAIN_A_FAR, "a_far"};
    b[nb++] = (Bind){TERRAIN_A_UV, "a_uv"};
    b[nb++] = (Bind){6, "a_at"}; /* terrain_check=1's */
  } else {
    b[nb++] = (Bind){0, "a_pos"};
    b[nb++] = (Bind){1, "a_tex"};
    b[nb++] = (Bind){2, "a_col"};
    if (vs[nvs - 1] == k_vs_prim_x) {
      b[nb++] = (Bind){3, "a_box"};
      b[nb++] = (Bind){4, "a_offd"};
      if (vs[0] != k_vs_lean_def && vs[0] != k_vs_lean_depth_def)
        b[nb++] = (Bind){5, "a_qw"};
      b[nb++] = (Bind){6, "a_flags"};
    }
  }
  if (s_sc_on) {
    key = sc_key(vs, nvs, fs, nfs, b, nb);
    hit = sc_load(p, key);
  }
  if (!hit) {
    GLuint v = compile(GL_VERTEX_SHADER, vs, nvs, what);
    GLuint f = compile(GL_FRAGMENT_SHADER, fs, nfs, what);
    if (!v || !f)
      return -1;
    p->prog = glCreateProgram();
    glAttachShader(p->prog, v);
    glAttachShader(p->prog, f);
    for (i = 0; i < nb; i++)
      glBindAttribLocation(p->prog, b[i].index, b[i].name);
    glLinkProgram(p->prog);
    glGetProgramiv(p->prog, GL_LINK_STATUS, &ok);
    if (!ok) {
      char info[1024] = "";
      glGetProgramInfoLog(p->prog, sizeof info, NULL, info);
      vita_log("gpu: %s program does not link: %s", what, info);
      return -1;
    }
    if (s_sc_on)
      bytes = sc_save(p->prog, key);
  }
  us = now_us() - t0;
  s_sc.programs++;
  if (hit) {
    s_sc.hits++;
    s_sc.hit_us += us;
  } else {
    s_sc.misses += s_sc_on;
    s_sc.miss_us += us;
  }
  /* one line a program: which take the time (#201) */
  vita_log("gpu: program %d (%s): %s in %u.%03u ms%s", s_sc.programs, what,
           hit ? "loaded from the shader cache (hit)" : s_sc_on ? "compiled (cache miss)" : "compiled",
           (unsigned)(us / 1000), (unsigned)(us % 1000),
           bytes ? ", written to the cache" : "");
  p->xf = glGetUniformLocation(p->prog, "u_xf");
  p->semi = glGetUniformLocation(p->prog, "u_semi");
  p->vram = glGetUniformLocation(p->prog, "s_vram");
  p->tex = glGetUniformLocation(p->prog, "s_tex");
  p->atlas = glGetUniformLocation(p->prog, "s_atlas");
  gs_use_program(p->prog);
  if (p->vram >= 0)
    glUniform1i(p->vram, 0);
  if (p->tex >= 0)
    glUniform1i(p->tex, 1);
  if (p->atlas >= 0) /* unit 1, s_tex's: vitaGL ignored a third unit (D41) */
    glUniform1i(p->atlas, 1);
  return 0;
}

unsigned gl_terrain_link(const char *const *vs, int nvs, const char *fs, const char *what) { /* terrain_gl.c */
  Prog p;
  memset(&p, 0, sizeof p);
  return link(&p, vs, nvs, &fs, 1, 0, what) ? 0 : p.prog;
}

static int variant_of(int filter, int cache, int xmode) {
  return filter == 1 ? V_FB : filter == 2 ? V_F3 : cache ? V_A0 : xmode ? V_X0 : V_PLAIN;
}

/* The primitive programs of option set v; 0 = ok. */
static int build_variant(int v) {
  static const char *const fmt_def[3] = {"#define FMT 0\n", "#define FMT 1\n", "#define FMT 2\n"};
  static const char *const filt_def[3] = {"", "#define FILTER 1\n", "#define FILTER 2\n"};
  const char *const body = v == V_PLAIN ? k_vs_prim : k_vs_prim_x;
  const int lean = v != V_PLAIN && s_vprog == s_vprog_l;
  const char *const def = lean ? g_terrain_gpu ? k_vs_lean_depth_def : k_vs_lean_def
                               : g_terrain_gpu ? k_vs_depth_def : NULL;
  const char *vs[2] = {def ? def : body, body};
  int nvs = def ? 2 : 1;
  const char *fs[4];
  /* FILTER 1 in k_fs_filt_body is 3-point, 2 bilinear */
  int i, filter = v == V_F3 ? 1 : v == V_FB ? 2 : 0;
  int atlas = filter || v == V_A0 || v == V_HB || v == V_AO;
  if (v == V_AU) { /* one program (D74) */
    if (s_vprog[v][P_T16].prog)
      return 0;
    fs[0] = fmt_def[2];
    fs[1] = k_fs_prim_head;
    fs[2] = k_fs_atlas_uber_body;
    return link(&s_vprog[v][P_T16], vs, nvs, fs, 3, 0, "plain and untextured");
  }
  if (s_vprog[v][P_UNTEX].prog)
    return 0;
  /* what the atlas doesn't hold, the sprites, and tex_filter=1's opaque draws */
  if (atlas && (build_variant(V_X0) || (v != V_A0 && v != V_AO && build_variant(V_A0)) ||
                (v == V_FB && build_variant(V_HB)) ||
                (v != V_AO && g_vita_opts.gpu_opaque && build_variant(V_AO)) ||
                (v != V_AO && (g_vita_opts.gpu_uber || g_vita_opts.gpu_bench) &&
                 build_variant(V_AU))))
    return -1;
  fs[0] = k_fs_prim_head;
  fs[1] = k_fs_untex;
  if (link(&s_vprog[v][P_UNTEX], vs, nvs, fs, 2, 0, "untextured"))
    return -1;
  for (i = 0; i < 3; i++) {
    fs[0] = fmt_def[i];
    fs[1] = k_fs_prim_head;
    fs[2] = k_fs_tex_body;
    if (filter) {
      fs[2] = filt_def[filter];
      fs[3] = k_fs_filt_body;
    } else if (v == V_HB) {
      fs[2] = k_fs_hw_body;
    } else if (v == V_AO) {
      fs[2] = k_fs_atlas_plain_body;
    } else if (atlas) {
      fs[2] = k_fs_atlas_body;
    }
    if (link(&s_vprog[v][P_T4 + i], vs, nvs, fs, filter ? 4 : 3, 0,
             i == 0 ? "4-bit" : i == 1 ? "8-bit" : "15-bit"))
      return -1;
  }
  if (atlas && !s_dprog[0].prog) {
    const char *dvs[1] = {k_vs_decode};
    for (i = 0; i < 3; i++) {
      fs[0] = fmt_def[i];
      fs[1] = k_fs_decode;
      if (link(&s_dprog[i], dvs, 1, fs, 2, 1, "atlas decode"))
        return -1;
    }
  }
  return 0;
}

/* 0 = ok. The blit alone is enough to show the software rasterizer's
 * picture: if only the others fail, *present_only is set. */
static int build_programs(int *present_only) {
  const char *qvs[1] = {k_vs_quad};
  const char *fs[1];
  int v;
  fs[0] = k_fs_tex;
  if (!s_prog[P_TEX].prog && link(&s_prog[P_TEX], qvs, 1, fs, 1, 1, "blit"))
    return -1;
  *present_only = 1;
  fs[0] = k_fs_vram15;
  if (!s_prog[P_VRAM15].prog && link(&s_prog[P_VRAM15], qvs, 1, fs, 1, 1, "vram15"))
    return 0;
  for (v = 0; v < V_COUNT; v++)
    if (v != V_AU && (g_vita_opts.bench || v == variant_of(s_filter, s_cache, s_xmode)) &&
        build_variant(v))
      return 0;
  memcpy(s_prog, s_vprog[variant_of(s_filter, s_cache, s_xmode)], sizeof s_vprog[0]);
  *present_only = 0;
  return 0;
}

/* ---- textures and targets ---- */

static GLuint new_tex(int w, int h, const void *rgba) {
  GLuint t;
  glGenTextures(1, &t);
  gs_bind_tex(t);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
  glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, rgba);
  return t;
}

/* 1 if texture tex (bound here, on the active unit) is in CDRAM, 0 if in
 * main RAM, -1 unknown: vitaGL takes CDRAM while its pool lasts (and frees
 * a deleted texture only once the GPU is done with it), and the GPU's loads
 * and stores of a target are slower in main RAM (D69) */
static int tex_cdram(GLuint tex) {
  SceKernelMemBlockInfo info = {.size = sizeof info};
  void *p;
  gs_bind_tex(tex);
  p = vglGetTexDataPointer(GL_TEXTURE_2D);
  if (!p || sceKernelGetMemBlockInfoByAddr(p, &info) < 0)
    return -1;
  return info.type == SCE_KERNEL_MEMBLOCK_TYPE_USER_CDRAM_RW;
}

/* the GPU meter's kind for scenes drawing into tex (D75) */
static void tex_meter(GLuint tex, int kind) {
  gs_bind_tex(tex);
  vita_gpu_meter_surface(vglGetTexDataPointer(GL_TEXTURE_2D), kind);
}

static void fill_end(void);
static void fill_buffer(void);

static void bind_fbo(GLuint fbo) {
  if (s_bound_fbo != fbo) {
    s_dok = s_dclean = 0; /* a new scene: the depth isn't kept (#355) */
    if (g_vita_opts.gpu_fill)
      fill_end();
    glBindFramebuffer(GL_FRAMEBUFFER, fbo);
    s_bound_fbo = fbo;
  }
}

/* s_vram -> the GPU, whole (1 MB). glTexImage2D gives the texture fresh
 * storage each time, so draws already queued keep sampling the old VRAM and
 * vitaGL frees it once the GPU is done. (Pointing the texture at our own
 * block with vglOverloadTexDataPointer was cheaper, but in Vita3K only the
 * first block was ever sampled.) */
static void upload_vram(void) {
  uint64_t t0;
  int i;
  if (!s_vram_dirty)
    return;
  s_why = CUT_UPLOAD;
  batch_flush();
  s_why = CUT_OTHER;
  t0 = now_us();
  gs_active(0);
  gs_bind_tex(s_vram_tex);
  glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, VW / 2, VH, 0, GL_RGBA, GL_UNSIGNED_BYTE, s_vram);
  s_vram_dirty = 0;
  for (i = 0; i < s_ntargets; i++)
    s_targets[i].tex_stale = 0;
  s_st.uploads++;
  s_st.upload_us += now_us() - t0;
}

static void quad(const float ndc[4], const float src[4]) {
  /* two triangles: x0,y0 x1,y0 x0,y1 / x1,y0 x1,y1 x0,y1 */
  float p[12], s[12];
  static const int ix[6] = {0, 2, 0, 2, 2, 0}, iy[6] = {1, 1, 3, 1, 3, 3};
  int i;
  for (i = 0; i < 6; i++) {
    p[i * 2] = ndc[ix[i]];
    p[i * 2 + 1] = ndc[iy[i]];
    s[i * 2] = src[ix[i]];
    s[i * 2 + 1] = src[iy[i]];
  }
  gs_bind_buffer(0);
  gs_attr_on(0);
  gs_attr_on(1);
  gs_attr_off(2);
  if (s_xattr) {
    gs_attr_off(3);
    gs_attr_off(4);
    gs_attr_off(5);
    gs_attr_off(6);
    s_xattr = 0;
  }
  gs_attr_ptr(0, 0, 2, GL_FLOAT, GL_FALSE, 0, p);
  gs_attr_ptr(1, 0, 2, GL_FLOAT, GL_FALSE, 0, s);
  glDrawArrays(GL_TRIANGLES, 0, 6);
}

static void no_blend(void) {
  gs_blend(0);
  glDisable(GL_SCISSOR_TEST);
}

/* Draw VRAM rect (x, y, w, h) from s_vram into target t. */
static void copy_into(Target *t, int x, int y, int w, int h) {
  float ndc[4], src[4];
  if (s_npsrc)
    pres_touch(t, 0);
  bind_fbo(t->fbo);
  glViewport(0, 0, t->dpw, t->dph);
  no_blend();
  gs_use_program(s_prog[P_VRAM15].prog);
  gs_active(0);
  gs_bind_tex(s_vram_tex);
  ndc[0] = (float)(x - t->x) / t->w * 2 - 1;
  ndc[1] = (float)(y - t->y) / t->h * 2 - 1;
  ndc[2] = (float)(x + w - t->x) / t->w * 2 - 1;
  ndc[3] = (float)(y + h - t->y) / t->h * 2 - 1;
  src[0] = (float)x;
  src[1] = (float)y;
  src[2] = (float)(x + w);
  src[3] = (float)(y + h);
  quad(ndc, src);
  s_st.copies++;
}

/* VRAM rect (x, y, w, h) of target t from target src's pixels at (x + dx,
 * y + dy): a MoveImage between targets (the game-over and credits freeze
 * frames) keeps the targets' resolution. s_vram got the same move. */
static void move_into(Target *t, const Target *src, int x, int y, int w, int h, int dx, int dy) {
  float ndc[4], uv[4];
  if (s_npsrc)
    pres_touch(t, 0);
  bind_fbo(t->fbo);
  glViewport(0, 0, t->dpw, t->dph);
  no_blend();
  gs_use_program(s_prog[P_TEX].prog);
  gs_active(1);
  gs_bind_tex(src->tex);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
  gs_active(0);
  ndc[0] = (float)(x - t->x) / t->w * 2 - 1;
  ndc[1] = (float)(y - t->y) / t->h * 2 - 1;
  ndc[2] = (float)(x + w - t->x) / t->w * 2 - 1;
  ndc[3] = (float)(y + h - t->y) / t->h * 2 - 1;
  uv[0] = (float)(x + dx - src->x) / src->w;
  uv[1] = (float)(y + dy - src->y) / src->h;
  uv[2] = (float)(x + w + dx - src->x) / src->w;
  uv[3] = (float)(y + h + dy - src->y) / src->h;
  if (src->pm < 1000) { /* the part of its texture it's drawn in (D75) */
    uv[0] *= (float)src->dpw / src->pw, uv[2] *= (float)src->dpw / src->pw;
    uv[1] *= (float)src->dph / src->ph, uv[3] *= (float)src->dph / src->ph;
  }
  quad(ndc, uv);
  s_st.copies++;
  s_st.moves++;
}

static void flush_pending(void) {
  int i;
  if (!s_npending)
    return;
  batch_flush();
  upload_vram();
  for (i = 0; i < s_npending; i++)
    copy_into(s_pending[i].t, s_pending[i].x, s_pending[i].y, s_pending[i].w, s_pending[i].h);
  s_npending = 0;
}

static int overlap(int ax, int ay, int aw, int ah, int bx, int by, int bw, int bh) {
  return ax < bx + bw && bx < ax + aw && ay < by + bh && by < ay + ah;
}

/* ---- decoded-texture atlas (tex_filter, D41) ----
 *
 * The filter reads 3 or 4 texels a pixel. Decoding each one from VRAM
 * (index fetch, nibble or byte, CLUT fetch, 15-bit unpack) made the
 * filtered shader several times the SGX's budget on hardware. So each
 * texture block a filtered polygon uses (format, page, CLUT, and the 32x32
 * texel blocks its UV box covers) is decoded once, by a GPU pass, into a
 * 1024x1024 RGBA8 atlas, and kept there while VRAM stays as it is (in
 * gameplay it does: no VRAM uploads for minutes). Any change to s_vram
 * starts over, in the other of two atlases, so draws already queued keep
 * theirs. Blocks over a target (a page or CLUT the game draws into) are
 * never cached: those polygons take the nearest texel from VRAM, as do
 * sprites and anything once the atlas is full. A repeating 32x32 tile
 * (wrap) takes 64x64: the tile with a 16-texel margin from its other
 * sides, so the GPU's own bilinear filter crosses its edges (D43). 2048x2048:
 * at 16:9 the 1024 atlas was 824-900 blocks full on hardware already. */
#define ATLAS 2048
#define ACELL 32 /* texels per block side */
#define AGRID (ATLAS / ACELL)
#define AMAP 4096
#define AMAXNEW 512 /* blocks decoded per vertex buffer */

typedef struct {
  uint32_t k0, k1, gen;
  uint16_t ax, ay; /* atlas texel of the entry's first block */
  uint8_t plain;   /* no transparent texel, none with STP (gpu_opaque, D65) */
} AEntry;
static AEntry s_amap[AMAP];
/* expand_lean's memo (D92): atlas_find's answer for a triangle's page,
 * CLUT and blocks (expand's k0, k1) in atlas generation gen, which can't
 * change until atlas_reset starts a new one. A frame's textured triangles
 * use a few dozen, so most look-ups are one compare. A miss isn't kept: it
 * asks atlas_find again, as before. */
enum { AMEMO = 64 };
static struct {
  uint32_t k0, k1, gen;
  int16_t ax, ay;
  uint8_t plain;
} s_amemo[AMEMO];
static uint32_t s_agen = 1;
static GLuint s_atex[2], s_afbo[2];
static int s_acur;
static int s_ax, s_ay, s_ah; /* shelf allocator, in blocks */
static int s_afull;
/* decode quads per format, as packed client arrays (like quad()'s) */
static float s_aq_ndc[3][AMAXNEW * 12], s_aq_src[3][AMAXNEW * 12], s_aq_pc[3][AMAXNEW * 12];
static float s_aq_org[3][AMAXNEW * 24];
static int s_alin[2]; /* the atlas's GL filter is GL_LINEAR now */
static int s_aqn[3];
/* atlas_cpu (D79): the same blocks as records, decoded on the CPU straight
 * into the atlas texture's memory instead of by the pass. vitaGL keeps a
 * texture where the CPU can write it: linear RGBA8 rows (checked when the
 * atlases are made; anything else keeps the pass). */
typedef struct {
  uint16_t px, py, clut; /* page origin in VRAM words; the CLUT as the GPU has it */
  uint16_t ax, ay;       /* atlas texel of the entry (its margin included) */
  uint8_t bx0, by0, tw, th, wrap;
} ABlock;
static ABlock s_ab[3][AMAXNEW];
static int s_amode;           /* 0 the pass; 1 the CPU; 2 the pass, checked against the CPU */
static uint32_t *s_adata[2];  /* the atlases' texels */
static int s_astride;         /* texels per row */
static SceUID s_awb[2];       /* in cached memory: its block, written back after each row */
static int s_ainuse[2];       /* sampled by a draw since the last glFinish here */
static int s_await;           /* the current atlas may still be read by draws in flight */
static struct {
  unsigned blocks, decoded, misses, used, plain;
  unsigned finds; /* atlas_find calls (the rest of blocks: a memo's answer) */
  unsigned cpu_cells, waits, bad_blocks, bad_texels, checked; /* atlas_cpu (D79) */
  uint64_t cpu_us, wait_us;
} s_ast;

/* atlas_cpu (D79): where the CPU writes the atlases' texels, or the pass
 * if vitaGL's textures aren't the linear RGBA8 rows that needs */
static void atlas_memory(void) {
  int i, ok = g_vita_opts.atlas_cpu != 0;
  unsigned type = 0, stride = 0;
  for (i = 0; i < 2 && ok; i++) {
    SceKernelMemBlockInfo info = {.size = sizeof info};
    const SceGxmTexture *gt;
    gs_bind_tex(s_atex[i]);
    gt = vglGetGxmTexture(GL_TEXTURE_2D);
    s_adata[i] = vglGetTexDataPointer(GL_TEXTURE_2D);
    if (!gt || !s_adata[i] || sceGxmTextureGetFormat(gt) != SCE_GXM_TEXTURE_FORMAT_U8U8U8U8_ABGR ||
        sceGxmTextureGetWidth(gt) != ATLAS) {
      ok = 0;
      break;
    }
    type = sceGxmTextureGetType(gt);
    if (type == SCE_GXM_TEXTURE_LINEAR)
      stride = (ATLAS + 7) & ~7u; /* rows of the width rounded to 8 texels */
    else if (type == SCE_GXM_TEXTURE_LINEAR_STRIDED)
      stride = sceGxmTextureGetStride(gt) / 4;
    else
      ok = 0;
    s_astride = (int)stride;
    /* write-back memory needs its cache lines cleaned for the GPU; CDRAM
     * and vitaGL's uncached RAM don't (the 0x8000 nibble is uncached) */
    s_awb[i] = sceKernelGetMemBlockInfoByAddr(s_adata[i], &info) < 0 ||
                       (info.type & 0xF000) != 0x8000
                   ? sceKernelFindMemBlockByAddr(s_adata[i], 0)
                   : 0;
    if (s_awb[i] < 0)
      ok = 0;
  }
  s_amode = ok ? (g_vita_opts.atlas_cpu == 2 ? 2 : 1) : 0;
  if (!g_vita_opts.atlas_cpu) {
    vita_log("gpu: atlas blocks decoded by the GPU pass (atlas_cpu=0, D79)");
    return;
  }
  vita_log("gpu: atlas blocks decoded %s (atlas_cpu=%d, D79)%s; texture type %08x, %d texels a "
           "row, %s",
           s_amode == 1 ? "on the CPU into the texture" : s_amode == 2 ? "by the GPU pass, each "
           "checked against the CPU's decode" : "by the GPU pass",
           g_vita_opts.atlas_cpu, ok ? "" : ": not a linear RGBA8 texture",
           type, s_astride, s_awb[0] || s_awb[1] ? "cached (written back)" : "uncached");
}

/* atlas_cpu: colour c as the decode pass writes it (k_fs_decode): RGB as
 * 5-bit k * 8, alpha 0 for 0 (transparent black), 254 with STP, else 255;
 * the bytes R, G, B, A of the RGBA8 texel */
static inline uint32_t atexel(uint32_t c) {
  if (!c)
    return 0;
  return (c & 31) << 3 | (c >> 5 & 31) << 11 | (c >> 10 & 31) << 19 |
         (c & 0x8000 ? 254u : 255u) << 24;
}

/* texels u0..u0+n-1 (u0 a multiple of 32) of page row v, decoded with the
 * CLUT's colours lut: the decode pass's (and texels_plain's) addressing */
static void arow(int fmt, const ABlock *b, const uint32_t *lut, int u0, int v, uint32_t *out,
                 int n) {
  const uint16_t *row = s_vram + ((b->py + v) & (VH - 1)) * VW;
  int i;
  if (fmt == 0) {
    const int w0 = b->px + (u0 >> 2);
    for (i = 0; i < n; i += 4) {
      uint32_t w = row[(w0 + (i >> 2)) & (VW - 1)];
      out[i] = lut[w & 15];
      out[i + 1] = lut[w >> 4 & 15];
      out[i + 2] = lut[w >> 8 & 15];
      out[i + 3] = lut[w >> 12];
    }
  } else if (fmt == 1) {
    const int w0 = b->px + (u0 >> 1);
    for (i = 0; i < n; i += 2) {
      uint32_t w = row[(w0 + (i >> 1)) & (VW - 1)];
      out[i] = lut[w & 255];
      out[i + 1] = lut[w >> 8];
    }
  } else {
    for (i = 0; i < n; i++)
      out[i] = atexel(row[(b->px + u0 + i) & (VW - 1)]);
  }
}

/* atlas_cpu=2: an entry's first differing texel: atlas position, the
 * GPU's texel, the CPU's */
static struct {
  int x, y;
  uint32_t gpu, cpu;
} s_afirst;

/* One row of an entry into the atlas at dst, or (check) compared with it:
 * the texels that differ */
static unsigned aput(uint32_t *dst, const uint32_t *src, int n, int check, SceUID wb) {
  unsigned bad = 0;
  int i;
  if (!check) {
    memcpy(dst, src, (size_t)n * 4);
    if (wb)
      sceKernelSyncVMDomain(wb, dst, (SceSize)n * 4);
    return 0;
  }
  for (i = 0; i < n; i++) {
    if (dst[i] == src[i])
      continue;
    if (s_afirst.x < 0) {
      size_t at = (size_t)(dst + i - s_adata[s_acur]);
      s_afirst.x = (int)(at % (size_t)s_astride);
      s_afirst.y = (int)(at / (size_t)s_astride);
      s_afirst.gpu = dst[i];
      s_afirst.cpu = src[i];
    }
    bad++;
  }
  return bad;
}

/* Entry b of format fmt decoded into atlas a, as the pass draws its quad:
 * blocks tw x th of texels from (bx0, by0) * 32, or a repeating tile with
 * its 16-texel margin (atlas texel (x, y) of the 64x64 entry is tile texel
 * ((x - 16) & 31, (y - 16) & 31)). check: compared instead, the differing
 * texels returned (atlas_cpu=2). */
static unsigned ablock(int fmt, const ABlock *b, int a, int check) {
  uint32_t lut[256], line[8 * ACELL], wide[2 * ACELL];
  uint32_t *dst = s_adata[a] + (size_t)b->ay * s_astride + b->ax;
  int n = b->wrap ? ACELL : b->tw * ACELL, rows = b->wrap ? ACELL : b->th * ACELL, r, i;
  SceUID wb = check ? 0 : s_awb[a];
  unsigned bad = 0;
  if (fmt < 2) {
    const uint16_t *cl = s_vram + (b->clut >> 6 & 511) * VW;
    int cx = (b->clut & 63) * 16;
    for (i = 0; i < (fmt ? 256 : 16); i++)
      lut[i] = atexel(cl[(cx + i) & (VW - 1)]);
  }
  for (r = 0; r < rows; r++) {
    arow(fmt, b, lut, b->bx0 * ACELL, b->by0 * ACELL + r, line, n);
    if (!b->wrap) {
      bad += aput(dst + (size_t)r * s_astride, line, n, check, wb);
      continue;
    }
    memcpy(wide, line + ACELL / 2, ACELL / 2 * 4);
    memcpy(wide + ACELL / 2, line, ACELL * 4);
    memcpy(wide + ACELL * 3 / 2, line, ACELL / 2 * 4);
    bad += aput(dst + (size_t)(r + ACELL / 2) * s_astride, wide, 2 * ACELL, check, wb);
    if (r >= ACELL / 2)
      bad += aput(dst + (size_t)(r - ACELL / 2) * s_astride, wide, 2 * ACELL, check, wb);
    else
      bad += aput(dst + (size_t)(r + ACELL * 3 / 2) * s_astride, wide, 2 * ACELL, check, wb);
  }
  return bad;
}

static void atlas_reset(void) {
  int i;
  if (!s_atex[0]) {
    for (i = 0; i < 2; i++) {
      s_atex[i] = new_tex(ATLAS, ATLAS, NULL);
      glGenFramebuffers(1, &s_afbo[i]);
      glBindFramebuffer(GL_FRAMEBUFFER, s_afbo[i]);
      glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, s_atex[i], 0);
      tex_meter(s_atex[i], GPU_K_ATLAS);
    }
    s_bound_fbo = (GLuint)-1;
    atlas_memory();
  }
  s_acur ^= 1;
  /* the CPU writes into what draws of two resets ago may still read: they
   * have to be done first (the pass was ordered behind them by the GPU) */
  s_await = s_amode == 1 && s_ainuse[s_acur];
  s_ax = s_ay = s_ah = 0;
  s_ast.used = 0;
  s_afull = 0;
  s_aflush = 0;
  if (++s_agen == 0) {
    memset(s_amap, 0, sizeof s_amap);
    memset(s_amemo, 0, sizeof s_amemo); /* expand_lean's: its generations too */
    s_agen = 1;
  }
}

/* The atlas texel of page texel (bx0 * 32, by0 * 32) of texture (fmt,
 * page, clut), with blocks up to (bx1, by1) decoded around it (or, wrap,
 * the one tile with its margin), or -1. */
/* gpu_opaque (D65): 1 if page texels (u0..u1, v0..v1) of texture (fmt,
 * page, clut) are all opaque without STP: none is 0, none has bit 15 (the
 * shaders' and the decode pass's rules). s_vram is what the atlas decodes. */
static int texels_plain(int fmt, int page, int clut, int u0, int v0, int u1, int v1) {
  int px = (page & 15) * 64, py = (page >> 4 & 1) * 256;
  const uint16_t *cl = s_vram + (clut >> 6 & 511) * VW;
  int cx = (clut & 63) * 16, u, v;
  for (v = v0; v <= v1; v++) {
    const uint16_t *row = s_vram + ((py + v) & (VH - 1)) * VW;
    for (u = u0; u <= u1; u++) {
      uint16_t c;
      if (fmt == 0)
        c = cl[(cx + (row[(px + (u >> 2)) & (VW - 1)] >> ((u & 3) * 4) & 15)) & (VW - 1)];
      else if (fmt == 1)
        c = cl[(cx + (row[(px + (u >> 1)) & (VW - 1)] >> ((u & 1) * 8) & 255)) & (VW - 1)];
      else
        c = row[(px + u) & (VW - 1)];
      if (c == 0 || (c & 0x8000))
        return 0;
    }
  }
  return 1;
}

static int atlas_find(int fmt, int page, int clut, int bx0, int by0, int bx1, int by1, int wrap,
                      int *ax, int *ay, int *plain) {
  uint32_t k0 = (uint32_t)fmt | (uint32_t)(page & 31) << 2 | (uint32_t)(uint16_t)clut << 7;
  uint32_t k1 = (uint32_t)(bx0 | by0 << 3 | bx1 << 6 | by1 << 9 | wrap << 12);
  uint32_t h = ((k0 * 0x9E3779B1u) ^ (k1 * 0x85EBCA6Bu)) >> 20, n;
  int tw = bx1 - bx0 + 1, th = by1 - by0 + 1; /* blocks of texels */
  int bw = wrap ? 2 : tw, bh = wrap ? 2 : th; /* blocks of the atlas */
  int mg = wrap ? ACELL / 2 : 0, px, py, vx, vw, i;
  AEntry *e = NULL;
  for (n = 0; n < 16; n++) {
    AEntry *f = &s_amap[(h + n) & (AMAP - 1)];
    if (f->gen != s_agen) {
      e = f;
      break;
    }
    if (f->k0 == k0 && f->k1 == k1) {
      *ax = f->ax + mg;
      *ay = f->ay + mg;
      *plain = f->plain;
      return 0;
    }
  }
  if (!e || s_afull || s_aqn[fmt] == AMAXNEW)
    return -1;
  /* not over a target: what the game draws there changes every frame */
  px = (page & 15) * 64;
  py = (page >> 4 & 1) * 256;
  vx = px + (bx0 * ACELL >> (2 - fmt));
  vw = tw * ACELL >> (2 - fmt);
  for (i = 0; i < s_ntargets; i++) {
    const Target *t = &s_targets[i];
    if (overlap(vx, py + by0 * ACELL, vw, th * ACELL, t->x, t->y, t->w, t->h) ||
        (fmt < 2 && overlap((clut & 63) * 16, clut >> 6 & 511, fmt ? 256 : 16, 1, t->x, t->y,
                            t->w, t->h)))
      return -1;
  }
  if (s_ax + bw > AGRID) {
    s_ax = 0;
    s_ay += s_ah;
    s_ah = 0;
  }
  if (s_ay + bh > AGRID) {
    s_afull = 1;
    return -1;
  }
  e->gen = s_agen;
  e->k0 = k0;
  e->k1 = k1;
  e->ax = (uint16_t)(s_ax * ACELL);
  e->ay = (uint16_t)(s_ay * ACELL);
  e->plain = (uint8_t)(g_vita_opts.gpu_opaque &&
                       texels_plain(fmt, page, clut, bx0 * ACELL, by0 * ACELL, bx1 * ACELL + ACELL - 1,
                                    by1 * ACELL + ACELL - 1));
  *plain = e->plain;
  {
    ABlock *b = &s_ab[fmt][s_aqn[fmt]];
    b->px = (uint16_t)px;
    b->py = (uint16_t)py;
    b->clut = (uint16_t)clut;
    b->ax = e->ax;
    b->ay = e->ay;
    b->bx0 = (uint8_t)bx0;
    b->by0 = (uint8_t)by0;
    b->tw = (uint8_t)tw;
    b->th = (uint8_t)th;
    b->wrap = (uint8_t)wrap;
  }
  if (s_amode == 1) {
    s_aqn[fmt]++;
  } else {
    /* the decode quad: atlas rect <- texels from the block origin (centres
     * at +0.5), the margin wrapping within the tile */
    static const int ix[6] = {0, 2, 0, 2, 2, 0}, iy[6] = {1, 1, 3, 1, 3, 3};
    float r[4], t[4], period = wrap ? (float)ACELL : 256.0f;
    float *qn = s_aq_ndc[fmt] + s_aqn[fmt] * 12, *qs = s_aq_src[fmt] + s_aqn[fmt] * 12;
    float *qp = s_aq_pc[fmt] + s_aqn[fmt] * 12, *qo = s_aq_org[fmt] + s_aqn[fmt] * 24;
    r[0] = (float)e->ax / ATLAS * 2 - 1;
    r[2] = (float)(e->ax + bw * ACELL) / ATLAS * 2 - 1;
    r[1] = (float)e->ay / ATLAS * 2 - 1;
    r[3] = (float)(e->ay + bh * ACELL) / ATLAS * 2 - 1;
    t[0] = (float)-mg;
    t[2] = (float)(bw * ACELL - mg);
    t[1] = (float)-mg;
    t[3] = (float)(bh * ACELL - mg);
    for (i = 0; i < 6; i++) {
      qn[i * 2] = r[ix[i]];
      qn[i * 2 + 1] = r[iy[i]];
      qs[i * 2] = t[ix[i]];
      qs[i * 2 + 1] = t[iy[i]];
      qp[i * 2] = (float)(uint16_t)page;
      qp[i * 2 + 1] = (float)(uint16_t)clut;
      qo[i * 4] = (float)(bx0 * ACELL);
      qo[i * 4 + 1] = (float)(by0 * ACELL);
      qo[i * 4 + 2] = period;
      qo[i * 4 + 3] = 1.0f / period;
    }
    s_aqn[fmt]++;
  }
  s_ax += bw;
  if (bh > s_ah)
    s_ah = bh;
  s_ast.decoded += (unsigned)(bw * bh);
  s_ast.used += (unsigned)(bw * bh);
  *ax = e->ax + mg;
  *ay = e->ay + mg;
  return 0;
}

/* atlas_cpu=1 (D79): the new blocks decoded on the CPU into the atlas
 * texture, here in command order (the render thread's, D63), as the pass
 * was. They are entries no draw has read in this atlas's generation, so
 * draws already queued can't see them change; what draws of the atlas's
 * previous generation may still read is waited for first (s_await). */
static void atlas_decode_cpu(void) {
  uint64_t t0 = now_us();
  int fmt, i;
  if (s_await) {
    glFinish(); /* ends the scene: the draws in it are done too */
    s_ainuse[0] = s_ainuse[1] = 0;
    s_await = 0;
    s_ast.waits++;
    s_ast.wait_us += now_us() - t0;
    t0 = now_us();
  }
  for (fmt = 0; fmt < 3; fmt++) {
    for (i = 0; i < s_aqn[fmt]; i++) {
      const ABlock *b = &s_ab[fmt][i];
      ablock(fmt, b, s_acur, 0);
      s_ast.cpu_cells += b->wrap ? 4u : (unsigned)(b->tw * b->th);
    }
    s_aqn[fmt] = 0;
  }
  s_ast.cpu_us += now_us() - t0;
}

/* atlas_cpu=2: after the pass, every block it drew compared with the CPU's
 * decode, from the same s_vram (a glFinish each time: hardware checks only) */
static void atlas_check(int nq[3]) {
  static unsigned s_acheck_logged;
  int fmt, i;
  glFinish();
  for (fmt = 0; fmt < 3; fmt++)
    for (i = 0; i < nq[fmt]; i++) {
      const ABlock *b = &s_ab[fmt][i];
      unsigned bad;
      s_afirst.x = -1;
      bad = ablock(fmt, b, s_acur, 1);
      s_ast.checked++;
      if (!bad)
        continue;
      s_ast.bad_blocks++;
      if (s_acheck_logged++ < 8)
        vita_log("atlas: atlas_cpu=2: %u texels differ in format %d page (%u,%u) clut %04x "
                 "blocks (%u,%u) %ux%u%s at atlas (%u,%u); first at (%d,%d): GPU %08x, CPU %08x",
                 bad, fmt, b->px, b->py, b->clut, b->bx0, b->by0, b->tw, b->th,
                 b->wrap ? " wrapped" : "", b->ax, b->ay, s_afirst.x, s_afirst.y,
                 (unsigned)s_afirst.gpu, (unsigned)s_afirst.cpu);
      s_ast.bad_texels += bad;
    }
}

/* The blocks found new since the last call, decoded into the atlas. */
static void atlas_decode(void) {
  int fmt, nq[3];
  if (!s_aqn[0] && !s_aqn[1] && !s_aqn[2])
    return;
  if (s_amode == 1) {
    atlas_decode_cpu();
    return;
  }
  memcpy(nq, s_aqn, sizeof nq);
  upload_vram();
  bind_fbo(s_afbo[s_acur]);
  glViewport(0, 0, ATLAS, ATLAS);
  no_blend();
  gs_active(0);
  gs_bind_tex(s_vram_tex);
  gs_bind_buffer(0);
  gs_attr_on(0);
  gs_attr_on(1);
  gs_attr_off(2);
  gs_attr_on(3);
  gs_attr_on(4);
  gs_attr_off(5);
  gs_attr_off(6);
  for (fmt = 0; fmt < 3; fmt++) {
    if (!s_aqn[fmt])
      continue;
    gs_use_program(s_dprog[fmt].prog);
    gs_attr_ptr(0, 0, 2, GL_FLOAT, GL_FALSE, 0, s_aq_ndc[fmt]);
    gs_attr_ptr(1, 0, 2, GL_FLOAT, GL_FALSE, 0, s_aq_src[fmt]);
    gs_attr_ptr(3, 0, 2, GL_FLOAT, GL_FALSE, 0, s_aq_pc[fmt]);
    gs_attr_ptr(4, 0, 4, GL_FLOAT, GL_FALSE, 0, s_aq_org[fmt]);
    glDrawArrays(GL_TRIANGLES, 0, s_aqn[fmt] * 6);
    s_aqn[fmt] = 0;
  }
  s_st.decodes++;
  gs_attr_off(3);
  gs_attr_off(4);
  s_xattr = 0;
  if (s_amode == 2)
    atlas_check(nq);
}

/* ---- target logs ---- */

static void log_begin(Target *t, int from_vram, uint16_t color) {
  TargetLog *l = &t->log;
  int i, j;
  if (!l->base)
    l->base = malloc((size_t)t->w * t->h * 2);
  l->solid = !from_vram && g_gpu_clear; /* D111: replay fills it */
  l->color = color;
  if (!l->solid && l->base)
    for (i = 0; i < t->h; i++)
      for (j = 0; j < t->w; j++)
        l->base[i * t->w + j] = from_vram ? s_vram[(t->y + i) * VW + t->x + j] : color;
  l->nents = 0;
  l->ndata = 0;
  l->ok = l->base != NULL;
}

static void log_free(Target *t) {
  free(t->log.base);
  free(t->log.ents);
  free(t->log.data);
  memset(&t->log, 0, sizeof t->log);
}

/* a new entry with `bytes` of data, or NULL (the log is then incomplete) */
static LogEntry *log_add(Target *t, int kind, size_t bytes) {
  TargetLog *l = &t->log;
  LogEntry *e;
  if (!l->ok)
    return NULL;
  if (l->ndata + bytes > LOG_MAX_DATA) {
    l->ok = 0;
    return NULL;
  }
  if (l->nents == l->capents) {
    int cap = l->capents ? l->capents * 2 : 256;
    LogEntry *n = realloc(l->ents, cap * sizeof *n);
    if (!n) {
      l->ok = 0;
      return NULL;
    }
    l->ents = n;
    l->capents = cap;
  }
  if (l->ndata + bytes > l->capdata) {
    size_t cap = l->capdata ? l->capdata : 64 << 10;
    uint8_t *n;
    while (cap < l->ndata + bytes)
      cap *= 2;
    n = realloc(l->data, cap);
    if (!n) {
      l->ok = 0;
      return NULL;
    }
    l->data = n;
    l->capdata = cap;
  }
  e = &l->ents[l->nents++];
  memset(e, 0, sizeof *e);
  e->kind = kind;
  e->off = l->ndata;
  l->ndata += bytes;
  return e;
}

/* s_vram gets target t's pixels by replaying its log in the software
 * rasterizer (its VRAM is free scratch with gpu=1). 0 = done. */
static int replay(Target *t) {
  const TargetLog *l = &t->log;
  uint16_t *sv = soft_host_vram();
  unsigned part = 0;
  int i, j, k;
  if (!l->ok || !g_vita_opts.gpu_readback)
    return -1;
  if (g_terrain_gpu == 1) /* a level's terrain whose buffers, or moving sectors' vertices, are gone */
    for (k = 0; k < l->nents; k++)
      if (l->ents[k].kind == LOG_TERRAIN &&
          (((const TerrainPacket *)(l->data + l->ents[k].off))->serial != terrain_gl_serial() ||
           !terrain_placed((const TerrainPacket *)(l->data + l->ents[k].off))))
        return -1;
  memcpy(sv, s_vram, sizeof s_vram);
  for (i = 0; i < t->h; i++)
    if (l->solid)
      psx_fill16(sv + (t->y + i) * VW + t->x, l->color, t->w);
    else
      memcpy(sv + (t->y + i) * VW + t->x, l->base + i * t->w, (size_t)t->w * 2);
  for (k = 0; k < l->nents; k++) {
    const LogEntry *e = &l->ents[k];
    switch (e->kind) {
    case LOG_DRAW:
      soft_GR_SetupClipMode(&e->head.drawenv.clip, e->enable);
      soft_GR_SetTexture(e->tex, e->fmt);
      soft_GR_SetBlendMode(e->blend);
      soft_GR_UpdateVertexBuffer((const GrVertex *)(l->data + e->off), e->n);
      gpu_soft_depth(part && e->part == part);
      soft_GR_DrawTriangles(0, e->n / 3);
      break;
    case LOG_TERRAIN:
      soft_GR_SetupClipMode(&e->head.drawenv.clip, e->enable);
      {
        const uint64_t start = now_us();
        gpu_soft_terrain((const TerrainPacket *)(l->data + e->off));
        s_st.terrain_replay_us += now_us() - start;
        s_st.terrain_replays++;
      }
      part = e->part;
      break;
    case LOG_COPY:
      for (i = 0; i < e->h; i++)
        memcpy(sv + (e->y + i) * VW + e->x, l->data + e->off + (size_t)i * e->w * 2,
               (size_t)e->w * 2);
      break;
    case LOG_CLEAR:
      for (i = 0; i < e->h; i++)
        if (g_gpu_clear)
          psx_fill16(sv + (e->y + i) * VW + e->x, e->color, e->w);
        else
          for (j = 0; j < e->w; j++)
            sv[(e->y + i) * VW + e->x + j] = e->color;
      break;
    }
  }
  for (i = 0; i < t->h; i++)
    memcpy(s_vram + (t->y + i) * VW + t->x, sv + (t->y + i) * VW + t->x, (size_t)t->w * 2);
  s_st.replays++;
  return 0;
}

/* #412: only bypass a complete log if it would rasterize the ground.
 * Keep the log intact until the GPU copy has proved usable. */
static int direct_terrain(const TargetLog *l) {
  int k;
  if (g_vita_opts.gpu_readback != 2 || !l->ok)
    return 0;
  for (k = 0; k < l->nents; k++)
    if (l->ents[k].kind == LOG_TERRAIN)
      return 1;
  return 0;
}

/* s_vram gets target t's pixels: replayed (above), or else drawn down to 1x
 * (nearest) on the GPU and read back. */
static void readback(Target *t) {
  static uint8_t *buf;
  float ndc[4] = {-1, -1, 1, 1}, src[4] = {0, 0, 1, 1};
  uint64_t t0;
  int i, j;
  if (!t->cpu_stale)
    return;
  batch_flush();
  if (t->pm < 1000) { /* D75 */
    src[2] = (float)t->dpw / t->pw;
    src[3] = (float)t->dph / t->ph;
  }
  t0 = now_us();
  flush_pending();
  const int direct = direct_terrain(&t->log);
  if (!direct && replay(t) == 0)
    goto done;
  if (s_down_w != t->w || s_down_h != t->h) {
    uint8_t *next = realloc(buf, (size_t)t->w * t->h * 4);
    if (!next) {
      if (direct && replay(t) == 0) {
        s_st.terrain_retry++;
        goto done;
      }
      vita_log("gpu: no memory for %dx%d readback", t->w, t->h);
      return;
    }
    buf = next;
    if (s_down_tex) {
      glDeleteTextures(1, &s_down_tex);
      gs_tex_deleted(s_down_tex);
    }
    s_down_tex = new_tex(t->w, t->h, NULL);
    if (!s_down_fbo)
      glGenFramebuffers(1, &s_down_fbo);
    glBindFramebuffer(GL_FRAMEBUFFER, s_down_fbo);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, s_down_tex, 0);
    s_bound_fbo = s_down_fbo;
    s_down_w = t->w;
    s_down_h = t->h;
  }
  bind_fbo(s_down_fbo);
  glViewport(0, 0, t->w, t->h);
  no_blend();
  gs_use_program(s_prog[P_TEX].prog);
  gs_active(1);
  gs_bind_tex(t->tex);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
  gs_active(0);
  quad(ndc, src);
  if (direct)
    memset(buf, 0, (size_t)t->w * t->h * 4);
  glReadPixels(0, 0, t->w, t->h, GL_RGBA, GL_UNSIGNED_BYTE, buf);
  if (direct) {
    /* Vita3K can return zeroes (D35). Ignore alpha. A legitimate fade to
     * black can safely take the slow path too. Don't touch VRAM first. */
    const uint8_t *p = buf, *end = buf + (size_t)t->w * t->h * 4;
    while (p < end && !vita_readback_pixel(p))
      p += 4;
    if (p == end) {
      s_st.terrain_retry++;
      if (replay(t) == 0)
        goto done;
    } else {
      s_st.terrain_direct++;
    }
  }
  for (i = 0; i < t->h; i++) {
    const uint8_t *s = buf + (size_t)i * t->w * 4;
    uint16_t *d = s_vram + ((t->y + i) & (VH - 1)) * VW;
    for (j = 0; j < t->w; j++, s += 4)
      d[(t->x + j) & (VW - 1)] = vita_readback_pixel(s);
  }
done:
  t->cpu_stale = 0;
  s_vram_dirty = s_aflush = 1;
  s_st.readbacks++;
  s_st.readback_us += now_us() - t0;
}

/* s_vram is about to be read in this rect: bring in what targets drew. */
static void sync_rect(int x, int y, int w, int h) {
  int i;
  for (i = 0; i < s_ntargets; i++) {
    Target *t = &s_targets[i];
    if (!overlap(x, y, w, h, t->x, t->y, t->w, t->h))
      continue;
    if (t->cpu_stale)
      readback(t);
    if (t->tex_stale) /* the GPU's VRAM texture is behind there */
      s_vram_dirty = 1; /* inside a target: never in the atlas */
  }
}

/* gpu_direct (D69): a dropped target's texture and FBO, kept for the next
 * target of its size. vitaGL frees a deleted texture's memory only once
 * the GPU is done with it, so targets made again at once (all of them, at a
 * save state) got main RAM, with CDRAM full until then. */
static struct {
  GLuint tex, fbo;
  int pw, ph, cdram;
} s_spare[MAX_TARGETS];
static int s_nspare;

/* Pending copies hold Target pointers: they go out before any target is
 * dropped or moved (the last one moves into slot i). Left behind, they would
 * draw into a deleted FBO, which on the GPU can be memory reused since. */
static void drop_target(int i) {
  flush_pending();
  if (s_npsrc)
    pres_touch(&s_targets[i], 0);
  readback(&s_targets[i]);
  if (s_targets[i].tex_stale)
    s_vram_dirty = 1;
  if (g_vita_opts.gpu_direct && s_nspare < MAX_TARGETS) {
    s_spare[s_nspare].tex = s_targets[i].tex;
    s_spare[s_nspare].fbo = s_targets[i].fbo;
    s_spare[s_nspare].pw = s_targets[i].pw;
    s_spare[s_nspare].ph = s_targets[i].ph;
    s_spare[s_nspare++].cdram = s_targets[i].cdram;
  } else {
    glDeleteFramebuffers(1, &s_targets[i].fbo);
    glDeleteTextures(1, &s_targets[i].tex);
    gs_tex_deleted(s_targets[i].tex);
  }
  log_free(&s_targets[i]);
  s_bound_fbo = (GLuint)-1;
  s_targets[i] = s_targets[--s_ntargets];
}

/* Spyro draws 224 of the display's 240 lines (initialization.c: draw areas
 * 512x224, 8 lines into each 240-line display); the other 16 stay black, in
 * a TV's overscan. The screen shows only the 224 (D67). */
static int shown_top(int dh) { return dh == 240 ? 8 : 0; }

static void set_scale(void) {
  /* the screen's pixels: the display rect fills a 4:3 area 544 lines high,
   * or the whole width with widescreen (presentation frames, D30) */
  int dw = g_gl_env.disp.disp.w > 0 ? g_gl_env.disp.disp.w : 512;
  int dh = g_gl_env.disp.disp.h > 0 ? g_gl_env.disp.disp.h : 240;
  if (g_vita_opts.gpu_res > 0) { /* res=ps1 (1): the PS1's own pixels */
    s_sx = s_sy = (float)g_vita_opts.gpu_res;
  } else { /* res=native */
    s_sx = (float)(g_gl_env.wide ? SCREEN_W : AREA43_W) / dw;
    s_sy = (float)SCREEN_H / (dh - 2 * shown_top(dh));
  }
  vita_log("gpu: targets at %.3f x %.3f the PS1's pixels (display %dx%d)", s_sx, s_sy, dw, dh);
}

/* Target t drawn from now on at dynres's scale (D75), per mille of its
 * texture. Only where nothing drawn before is kept: when it's made, and at
 * a whole clear (the presentation pictures still on it have had theirs,
 * pres_touch). At 1000, every size and scale is what it was without
 * dynres, so the GL calls are the same. */
static void set_tscale(Target *t, int pm) {
  if (g_vita_opts.gpu_res != 0 || pm >= 1000) {
    t->pm = 1000;
    t->dpw = t->pw;
    t->dph = t->ph;
    t->sx = s_sx;
    t->sy = s_sy;
    return;
  }
  t->pm = pm;
  t->dpw = (t->pw * pm + 999) / 1000;
  t->dph = (t->ph * pm + 999) / 1000;
  t->sx = (float)t->dpw / t->w;
  t->sy = (float)t->dph / t->h;
}

/* The target for draw area (x, y, w, h): one that contains it, or a new one
 * (absorbing any it overlaps). */
static Target *target_for(int x, int y, int w, int h) {
  int i, x1 = x + w, y1 = y + h;
  Target *t;
  if (x < 0)
    x = 0;
  if (y < 0)
    y = 0;
  if (x1 > VW)
    x1 = VW;
  if (y1 > VH)
    y1 = VH;
  if (x1 <= x || y1 <= y)
    return NULL;
  for (i = 0; i < s_ntargets; i++) {
    t = &s_targets[i];
    if (x >= t->x && y >= t->y && x1 <= t->x + t->w && y1 <= t->y + t->h) {
      t->used = ++s_use;
      return t;
    }
  }
  batch_flush(); /* targets may go, and a new one is drawn into */
  if (!s_sx)
    set_scale();
  flush_pending();
  for (i = 0; i < s_ntargets;) {
    t = &s_targets[i];
    if (overlap(x, y, x1 - x, y1 - y, t->x, t->y, t->w, t->h)) {
      if (t->x < x) x = t->x;
      if (t->y < y) y = t->y;
      if (t->x + t->w > x1) x1 = t->x + t->w;
      if (t->y + t->h > y1) y1 = t->y + t->h;
      drop_target(i);
      i = 0; /* the union may now overlap others */
    } else {
      i++;
    }
  }
  if (s_ntargets == MAX_TARGETS) { /* evict the least recently used */
    int lru = 0;
    for (i = 1; i < s_ntargets; i++)
      if (s_targets[i].used < s_targets[lru].used)
        lru = i;
    drop_target(lru);
  }
  t = &s_targets[s_ntargets++];
  memset(t, 0, sizeof *t);
  s_aflush = 1; /* atlas blocks decoded from what is now a target's rect */
  t->x = x;
  t->y = y;
  t->w = x1 - x;
  t->h = y1 - y;
  t->pw = (int)(t->w * s_sx + 0.999f);
  t->ph = (int)(t->h * s_sy + 0.999f);
  /* a spare of this size (D69), the others deleted; or a new texture */
  for (i = 0; i < s_nspare;) {
    if (!t->tex && s_spare[i].pw == t->pw && s_spare[i].ph == t->ph) {
      t->tex = s_spare[i].tex;
      t->fbo = s_spare[i].fbo;
      t->cdram = s_spare[i].cdram;
    } else if (s_spare[i].pw == t->pw && s_spare[i].ph == t->ph) {
      i++;
      continue;
    } else {
      glDeleteFramebuffers(1, &s_spare[i].fbo);
      glDeleteTextures(1, &s_spare[i].tex);
      gs_tex_deleted(s_spare[i].tex);
    }
    s_spare[i] = s_spare[--s_nspare];
  }
  if (!t->tex) {
    t->tex = new_tex(t->pw, t->ph, NULL);
    t->cdram = tex_cdram(t->tex);
    tex_meter(t->tex, GPU_K_TARGET);
    glGenFramebuffers(1, &t->fbo);
    glBindFramebuffer(GL_FRAMEBUFFER, t->fbo);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, t->tex, 0);
    if (glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE)
      vita_log("gpu: target FBO %dx%d incomplete", t->pw, t->ph);
  }
  glBindFramebuffer(GL_FRAMEBUFFER, t->fbo);
  s_bound_fbo = t->fbo;
  s_dok = s_dclean = 0;
  t->used = ++s_use;
  set_tscale(t, dynres_scale());
  vita_log("gpu: target %d: VRAM %d,%d %dx%d -> %dx%d (%s)", s_ntargets - 1, t->x, t->y, t->w,
           t->h, t->pw, t->ph, t->cdram > 0 ? "CDRAM" : t->cdram ? "memory unknown" : "main RAM");
  upload_vram();
  copy_into(t, t->x, t->y, t->w, t->h); /* starts as what VRAM holds */
  log_begin(t, 1, 0);
  return t;
}

/* ---- GR_* (called through src/platform/vita/gpu.c) ---- */

void gl_GR_SetupClipMode(const RECT16 *rect, int enable) {
  const SplitHead *sp = (const SplitHead *)rect;
  s_head = *sp;
  s_head_enable = enable;
  if (enable) {
    s_org_x = sp->dispenv.disp.x;
    s_org_y = sp->dispenv.disp.y;
  } else {
    s_org_x = sp->drawenv.ofs[0];
    s_org_y = sp->drawenv.ofs[1];
  }
  s_clip_x0 = rect->x < 0 ? 0 : rect->x;
  s_clip_y0 = rect->y < 0 ? 0 : rect->y;
  s_clip_x1 = rect->x + rect->w > VW ? VW : rect->x + rect->w;
  s_clip_y1 = rect->y + rect->h > VH ? VH : rect->y + rect->h;
  s_cur = target_for(s_clip_x0, s_clip_y0, s_clip_x1 - s_clip_x0, s_clip_y1 - s_clip_y0);
}

void gl_GR_SetOffscreenState(const RECT16 *rect, int enable) {
  (void)rect;
  (void)enable; /* handled in GR_SetupClipMode */
}

void gl_GR_SetTexture(TextureID texture, TexFormat texFormat) {
  s_texid = texture;
  s_texfmt = texFormat;
  if (texture == g_whiteTexture)
    s_texmode = P_UNTEX;
  else if (texture == g_vramTexture)
    s_texmode = texFormat == TF_4_BIT ? P_T4 : texFormat == TF_8_BIT ? P_T8 : P_T16;
  else
    s_texmode = texture == PSX_TERRAIN_TEXTURE ? P_TERRAIN : -1;
}

void gl_GR_SetBlendMode(BlendMode blendMode) { s_blend = blendMode; }
void gl_GR_SetStencilMode(int drawPrim) { (void)drawPrim; }
void gl_GR_SetOverrideTextureSize(int width, int height) {
  (void)width;
  (void)height;
}
void gl_GR_PushDebugLabel(const char *label) { (void)label; }
void gl_GR_PopDebugLabel(void) {}
void gl_GR_UpdateVRAM(void) {}
void gl_GR_ReadFramebufferDataToVRAM(void) {}

/* s_vbuf -> s_xbuf (D39). A polygon's vertices carry the vertex cache's
 * answer (psx_vcache.h): its exact position (subpixel=1), and its depth as w
 * when every vertex of the polygon was found (persp=1). Polygons are
 * filtered (tex_filter=), clamped to each triangle's UV box, its lowest to
 * its highest u and v: Spyro's polygons give their texture's last texel as
 * the far corner (a 32-texel texture is u0..u0+31; logs/run14-host-tridump),
 * and a triangle has two opposite corners of its quad. 88% of the world's
 * textured triangles map one whole aligned 32x32 tile, repeated from polygon
 * to polygon, and subdivided near terrain maps its quarters: those wrap
 * within the tile, so the filter blends across polygon edges as the texture
 * was drawn to. u, v and box stay in page coordinates; off is where the
 * triangle's blocks are in the decoded atlas (D41). */
static void expand(int count) {
  uint64_t t0 = now_us();
  int i, k;
  /* gpu_lean (D70): the last block found, which the next triangle (a quad's
   * other half, the same box) usually asks for again */
  int m_ok = 0, m_ax = 0, m_ay = 0, m_plain = 0;
  uint32_t m_k0 = 0, m_k1 = 0, m_gen = 0;
  if ((s_filter || s_cache) && (s_aflush || s_afull))
    atlas_reset();
  for (i = 0; i < count; i += 3) {
    const GrVertex *v = s_vbuf + i;
    int n = count - i < 3 ? count - i : 3;
    int u0 = 255, v0 = 255, u1 = 0, v1 = 0, wrap = 0, filt = 0, kind = 0, du = 0, dv = 0;
    uint32_t ref0;
    for (k = 0; k < n; k++) {
      u0 = v[k].u < u0 ? v[k].u : u0;
      v0 = v[k].v < v0 ? v[k].v : v0;
      u1 = v[k].u > u1 ? v[k].u : u1;
      v1 = v[k].v > v1 ? v[k].v : v1;
    }
    /* inside one aligned 32x32 tile and at least half of it: a repeating
     * ground tile, or a quarter of one (subdivided near terrain), so the
     * filter wraps within the tile instead of stopping at the edge */
    if ((u0 >> 5) == (u1 >> 5) && (v0 >> 5) == (v1 >> 5) && u1 - u0 >= 15 && v1 - v0 >= 15) {
      wrap = 1;
      u0 &= ~31;
      v0 &= ~31;
      u1 = u0 + 31;
      v1 = v0 + 31;
    }
    /* a textured prim: from its blocks in the atlas, filtered if it is a
     * polygon and tex_filter is on, else the nearest texel (tex_cache, and
     * sprites when filtering) */
    memcpy(&ref0, &v[0].tcx, sizeof ref0);
    wrap = wrap && s_filter; /* the margin is only for the filter */
    if ((s_filter || s_cache) && v[0].bright == 2 && (v[0].page >> 7 & 3) < 3) {
      int ax, ay, plain, miss;
      uint32_t k0 = (uint32_t)(uint16_t)v[0].page | (uint32_t)(uint16_t)v[0].clut << 16;
      uint32_t k1 = (uint32_t)(u0 >> 5 | (v0 >> 5) << 3 | (u1 >> 5) << 6 | (v1 >> 5) << 9 | wrap << 12);
      s_ast.blocks++;
      if (s_lean && m_ok && k0 == m_k0 && k1 == m_k1 && m_gen == s_agen) {
        ax = m_ax, ay = m_ay, plain = m_plain, miss = 0;
      } else {
        s_ast.finds++;
        miss = atlas_find(v[0].page >> 7 & 3, v[0].page, v[0].clut, u0 >> 5, v0 >> 5, u1 >> 5,
                          v1 >> 5, wrap, &ax, &ay, &plain);
        m_ok = !miss;
        m_k0 = k0, m_k1 = k1, m_gen = s_agen;
        m_ax = ax, m_ay = ay, m_plain = plain;
      }
      if (!miss) {
        filt = s_filter && (ref0 & VREF_POLY);
        kind = filt ? 2 : plain ? 3 : 1;
        s_ast.plain += kind == 3;
        du = ax - (u0 & ~31);
        dv = ay - (v0 & ~31);
      } else {
        s_ast.misses++;
      }
    }
    s_tkind[i / 3] = (uint8_t)kind;
    {
      /* each vertex: PsyX's vertex whole, its vcache bytes replaced, then
       * the triangle's box and atlas offset, no offset from its position */
      for (k = 0; s_lean && k < n; k++) {
        LVertex *l = s_lbuf + i + k;
        l->g = v[k];
        l->g.tcx = (char)(v[0].bright == 2 ? filt : 2); /* 2: untextured (gpu_uber) */
        l->g.tcy = (char)(wrap && filt);
        l->box[0] = (uint8_t)u0;
        l->box[1] = (uint8_t)v0;
        l->box[2] = (uint8_t)u1;
        l->box[3] = (uint8_t)v1;
        l->off[0] = (int16_t)du;
        l->off[1] = (int16_t)dv;
      }
      for (k = 0; !s_lean && k < n; k++) {
        XVertex *x = s_xbuf + i + k;
        x->g = v[k];
        x->g.tcx = (char)(v[0].bright == 2 ? filt : 2);
        x->g.tcy = (char)(wrap && filt);
        x->box[0] = (uint8_t)u0;
        x->box[1] = (uint8_t)v0;
        x->box[2] = (uint8_t)u1;
        x->box[3] = (uint8_t)v1;
        x->off[0] = (int16_t)du;
        x->off[1] = (int16_t)dv;
        x->dxy[0] = x->dxy[1] = 0;
        x->w = 1;
      }
    }
    if (s_vc) { /* persp, subpixel: the vcache's answer, in vertex order */
      for (k = 0; k < n; k++) {
        XVertex *x = s_xbuf + i + k;
        const VCacheVert *c = &s_side[i + k];
        uint32_t ref;
        memcpy(&ref, &v[k].tcx, sizeof ref);
        if (!(ref & VREF_POLY))
          continue;
        /* a vertex the GTE clamped is drawn at its exact position (#178) */
        if (s_subpixel || (ref & VREF_CLAMP)) {
          x->dxy[0] = c->dx;
          x->dxy[1] = c->dy;
        }
        if (s_persp)
          x->w = c->w;
      }
    }
  }
  if (s_filter || s_cache)
    atlas_decode();
  s_st.expand_us += now_us() - t0;
}

static int s_fused; /* the vertex buffer went through expand_lean: s_vbuf is stale */
/* this vertex buffer's draws take gpu_fused's way (D92); gpu_fused=2
 * (diagnostic) takes each way in turn, a vertex buffer each, and times them */
static int s_fmode;
static struct {
  unsigned bufs[2], gl[2];
  uint64_t vert_us[2], issue_us[2];
  unsigned turn;
} s_fab;

/* gpu_lean (D70) without the vertex cache, in one pass (D92): PsyX's
 * vertices from src (the render thread's slab) straight into s_lbuf, each
 * copied once; a triangle gl_vertices' rule collapses becomes three copies
 * of its first vertex with its vcache bytes 0, as there; then its UV box,
 * atlas blocks and kind as expand() makes them. The same s_lbuf, s_tkind
 * and atlas as gl_vertices' copy, its collapse pass and expand(); s_vbuf is
 * not written (sync_pages reads s_lbuf's vertices instead). */
static void expand_lean(const GrVertex *src, int count) {
  uint64_t t0 = now_us();
  int i, k;
  if ((s_filter || s_cache) && (s_aflush || s_afull))
    atlas_reset();
  for (i = 0; i < count; i += 3) {
    const GrVertex *const v = src + i;
    LVertex *const l = s_lbuf + i;
    const int n = count - i < 3 ? count - i : 3;
    int u0 = 255, v0 = 255, u1 = 0, v1 = 0, wrap = 0, filt = 0, kind = 0, du = 0, dv = 0;
    int col = 0; /* collapsed: every vertex is v[0], its vcache bytes 0 */
    uint32_t ref0 = 0;
    if (n == 3) {
      for (k = 0; k < 3; k++) {
        int dx = v[k].x - v[(k + 1) % 3].x, dy = v[k].y - v[(k + 1) % 3].y;
        if (dx >= 1024 || dx <= -1024 || dy >= 512 || dy <= -512) {
          col = 1;
          break;
        }
      }
    }
    if (col) {
      u0 = u1 = v[0].u;
      v0 = v1 = v[0].v;
    } else {
      for (k = 0; k < n; k++) {
        u0 = v[k].u < u0 ? v[k].u : u0;
        v0 = v[k].v < v0 ? v[k].v : v0;
        u1 = v[k].u > u1 ? v[k].u : u1;
        v1 = v[k].v > v1 ? v[k].v : v1;
      }
      memcpy(&ref0, &v[0].tcx, sizeof ref0);
    }
    if ((u0 >> 5) == (u1 >> 5) && (v0 >> 5) == (v1 >> 5) && u1 - u0 >= 15 && v1 - v0 >= 15) {
      wrap = 1;
      u0 &= ~31;
      v0 &= ~31;
      u1 = u0 + 31;
      v1 = v0 + 31;
    }
    wrap = wrap && s_filter;
    if ((s_filter || s_cache) && v[0].bright == 2 && (v[0].page >> 7 & 3) < 3) {
      int ax, ay, plain, miss;
      const uint32_t k0 = (uint32_t)(uint16_t)v[0].page | (uint32_t)(uint16_t)v[0].clut << 16;
      const uint32_t k1 =
          (uint32_t)(u0 >> 5 | (v0 >> 5) << 3 | (u1 >> 5) << 6 | (v1 >> 5) << 9 | wrap << 12);
      const uint32_t h = ((k0 * 0x9E3779B1u) ^ (k1 * 0x85EBCA6Bu)) >> 26;
      s_ast.blocks++;
      if (s_amemo[h].gen == s_agen && s_amemo[h].k0 == k0 && s_amemo[h].k1 == k1) {
        ax = s_amemo[h].ax, ay = s_amemo[h].ay, plain = s_amemo[h].plain, miss = 0;
      } else {
        s_ast.finds++;
        miss = atlas_find(v[0].page >> 7 & 3, v[0].page, v[0].clut, u0 >> 5, v0 >> 5, u1 >> 5,
                          v1 >> 5, wrap, &ax, &ay, &plain);
        if (!miss) {
          s_amemo[h].k0 = k0, s_amemo[h].k1 = k1, s_amemo[h].gen = s_agen;
          s_amemo[h].ax = (int16_t)ax, s_amemo[h].ay = (int16_t)ay;
          s_amemo[h].plain = (uint8_t)plain;
        }
      }
      if (!miss) {
        filt = s_filter && (ref0 & VREF_POLY);
        kind = filt ? 2 : plain ? 3 : 1;
        s_ast.plain += kind == 3;
        du = ax - (u0 & ~31);
        dv = ay - (v0 & ~31);
      } else {
        s_ast.misses++;
      }
    }
    s_tkind[i / 3] = (uint8_t)kind;
    for (k = 0; k < n; k++) {
      l[k].g = v[col ? 0 : k];
      if (col)
        l[k].g._p0 = l[k].g._p1 = 0;
      l[k].g.tcx = (char)(v[0].bright == 2 ? filt : 2); /* 2: untextured (gpu_uber) */
      l[k].g.tcy = (char)(wrap && filt);
      l[k].box[0] = (uint8_t)u0;
      l[k].box[1] = (uint8_t)v0;
      l[k].box[2] = (uint8_t)u1;
      l[k].box[3] = (uint8_t)v1;
      l[k].off[0] = (int16_t)du;
      l[k].off[1] = (int16_t)dv;
    }
  }
  if (s_filter || s_cache)
    atlas_decode();
  s_st.expand_us += now_us() - t0;
}

/* expand_lean's atlas look-up for a triangle's page, CLUT and box (u0..v1,
 * wrap), through the memo: 0 and the entry, or 1 (not in the atlas) */
static inline int amemo_find(int page, int clut, int u0, int v0, int u1, int v1, int wrap,
                             int *ax, int *ay, int *plain) {
  const uint32_t k0 = (uint32_t)(uint16_t)page | (uint32_t)(uint16_t)clut << 16;
  const uint32_t k1 =
      (uint32_t)(u0 >> 5 | (v0 >> 5) << 3 | (u1 >> 5) << 6 | (v1 >> 5) << 9 | wrap << 12);
  const uint32_t h = ((k0 * 0x9E3779B1u) ^ (k1 * 0x85EBCA6Bu)) >> 26;
  int miss;
  s_ast.blocks++;
  if (s_amemo[h].gen == s_agen && s_amemo[h].k0 == k0 && s_amemo[h].k1 == k1) {
    *ax = s_amemo[h].ax, *ay = s_amemo[h].ay, *plain = s_amemo[h].plain;
    return 0;
  }
  s_ast.finds++;
  miss = atlas_find(page >> 7 & 3, page, clut, u0 >> 5, v0 >> 5, u1 >> 5, v1 >> 5, wrap, ax, ay,
                    plain);
  if (!miss) {
    s_amemo[h].k0 = k0, s_amemo[h].k1 = k1, s_amemo[h].gen = s_agen;
    s_amemo[h].ax = (int16_t)*ax, s_amemo[h].ay = (int16_t)*ay;
    s_amemo[h].plain = (uint8_t)*plain;
  }
  return miss;
}

/* nd_direct=1 (D99): gpu_fused's pass for a vertex buffer the walk left in
 * the lean form, in place. A triangle in the walk's ranges (dr: ndr pairs
 * of vertex indices) already has its box; any other (PsyCross's own
 * primitives, one the PS1 GPU skips) is converted here first by the same
 * rule (lean_convert). Then, per triangle, what expand_lean adds: the atlas
 * look-up, the kind, and the side stream's offset and flags. Nothing else
 * is copied: the vertices go to the GPU from vb. check (nd_direct=2): the
 * atlas is the one expand_lean just used, never started over here. */
static void expand_direct(GrVertex *vb, int count, const uint32_t *dr, int ndr, int check) {
  uint64_t t0 = now_us();
  int i, k, r = 0;
  if (!check && (s_filter || s_cache) && (s_aflush || s_afull))
    atlas_reset();
  for (i = 0; i < count; i += 3) {
    uint32_t *const t = (uint32_t *)(vb + i);
    const int n = count - i < 3 ? count - i : 3;
    uint32_t box, poly;
    int u0, v0, u1, v1, wrap, filt = 0, kind = 0, du = 0, dv = 0, page, clut, bright;
    DSide d;
    while (r < ndr && dr[2 * r + 1] <= (uint32_t)i)
      r++;
    if (n == 3 && r < ndr && dr[2 * r] <= (uint32_t)i) {
      poly = 1; /* the walk's: a polygon the GPU doesn't skip */
      s_dst.tris++;
    } else {
      poly = lean_convert(t, n) & VREF_POLY;
      s_dst.conv++;
    }
    box = t[4];
    u0 = (int)(box & 0xFF), v0 = (int)(box >> 8 & 0xFF);
    u1 = (int)(box >> 16 & 0xFF), v1 = (int)(box >> 24);
    wrap = s_filter && lean_box_tile(box);
    page = (int16_t)t[1], clut = (int16_t)(t[1] >> 16), bright = (int)(t[2] >> 16 & 0xFF);
    if ((s_filter || s_cache) && bright == 2 && (page >> 7 & 3) < 3) {
      int ax, ay, plain;
      if (!amemo_find(page, clut, u0, v0, u1, v1, wrap, &ax, &ay, &plain)) {
        filt = s_filter && poly;
        kind = filt ? 2 : plain ? 3 : 1;
        s_ast.plain += kind == 3;
        du = ax - (u0 & ~31);
        dv = ay - (v0 & ~31);
      } else {
        s_ast.misses++;
      }
    }
    s_tkind[i / 3] = (uint8_t)kind;
    d.off[0] = (int16_t)du;
    d.off[1] = (int16_t)dv;
    d.tc[0] = (uint8_t)(bright == 2 ? filt : 2); /* 2: untextured (gpu_uber) */
    d.tc[1] = (uint8_t)(wrap && filt);
    d.pad[0] = d.pad[1] = 0;
    for (k = 0; k < n; k++)
      s_dside[i + k] = d;
  }
  if (!check && (s_filter || s_cache))
    atlas_decode();
  s_st.expand_us += now_us() - t0;
}

/* nd_direct=2 (D99, diagnostic): the walk listed its direct triangles but
 * left them as before, and expand_lean has just made s_lbuf and s_tkind of
 * vb. Here a copy of vb is made direct as the walk would (its lane form,
 * D105: the Vita's SIMD instructions against expand_lean's rule),
 * expand_direct runs on it, and every vertex's attributes are compared with
 * s_lbuf's: x to a, the box, the offset, the flags; and each triangle's
 * kind. What is drawn stays expand_lean's. */
static GrVertex *s_dcopy;
static uint8_t s_tkind_ref[MAX_VERTEX_BUFFER_SIZE / 3 + 1];

static void direct_check(const GrVertex *vb, int count, const uint32_t *dr, int ndr) {
  int i, r;
  if (!s_dcopy && !(s_dcopy = malloc(sizeof(GrVertex) * MAX_VERTEX_BUFFER_SIZE)))
    return;
  memcpy(s_dcopy, vb, (size_t)count * sizeof *vb);
  for (r = 0; r < ndr; r++)
    for (i = (int)dr[2 * r]; i + 3 <= (int)dr[2 * r + 1] && i + 3 <= count; i += 3) {
      uint32_t *const t = (uint32_t *)(s_dcopy + i);
      t[4] = t[LEAN_VW + 4] = t[2 * LEAN_VW + 4] = lean_box_lanes(t);
    }
  memcpy(s_tkind_ref, s_tkind, (size_t)(count + 2) / 3);
  expand_direct(s_dcopy, count, dr, ndr, 1);
  s_dst.cbufs++;
  for (i = 0; i < count; i++) {
    const LVertex *l = &s_lbuf[i];
    const uint32_t *d = (const uint32_t *)(s_dcopy + i);
    const DSide *e = &s_dside[i];
    s_dst.cverts++;
    if (memcmp(&l->g, d, 16) || memcmp(l->box, &d[4], 4) || memcmp(l->off, e->off, 4) ||
        (uint8_t)l->g.tcx != e->tc[0] || (uint8_t)l->g.tcy != e->tc[1]) {
      if (s_dst.cbad++ < 8)
        vita_log("gpu: nd_direct=2: vertex %d of %d differs: %08x %08x %08x %08x box %08x off "
                 "%d,%d tc %d,%d / box %08x off %d,%d tc %d,%d (D99)",
                 i, count, d[0], d[1], d[2], d[3], *(const uint32_t *)l->box, l->off[0],
                 l->off[1], (uint8_t)l->g.tcx, (uint8_t)l->g.tcy, d[4], e->off[0], e->off[1],
                 e->tc[0], e->tc[1]);
    }
  }
  for (i = 0; i < (count + 2) / 3; i++)
    s_dst.ctkind += s_tkind[i] != s_tkind_ref[i];
  memcpy(s_tkind, s_tkind_ref, (size_t)(count + 2) / 3);
}

/* gpu_time=2: what the vertex upload cost (t0 0: not measured) */
static void vbo_count(uint64_t t0, size_t bytes) {
  if (!t0)
    return;
  s_st.vbo_us += now_us() - t0;
  s_st.vbo_bytes += bytes;
}

/* The vertices into the VBO (vitaGL gives a fresh buffer per glBufferData).
 * Triangles with an edge >= 1024 x or >= 512 y are collapsed: the PS1 GPU
 * skips them (gpu_soft.c's rule). side: the vcache's answers for them (D39). */
static void vertices_in(const GrVertex *vertices, const VCacheVert *side, int count,
                        const uint32_t *dr, int ndr) {
  uint64_t t0;
  int i, k;
  if (count > MAX_VERTEX_BUFFER_SIZE)
    count = MAX_VERTEX_BUFFER_SIZE;
  s_vorig = vertices;
  s_side = side;
  s_fused = s_xmode && s_lean && s_fmode;
  s_direct = s_fused && g_nd_direct == 1 && g_vita_opts.gpu_fused == 1;
  if (s_direct) { /* D99: the vertices as they came, and the side stream */
    s_nverts = count;
    fill_buffer();
    /* the render thread's slab, or PsyCross's buffer: drawn and logged
     * from here, never read again before it is refilled */
    expand_direct((GrVertex *)(uintptr_t)vertices, count, dr, ndr, 0);
    t0 = g_vita_opts.gpu_time == 2 ? now_us() : 0;
    gs_bind_buffer(s_vbo_side);
    glBufferData(GL_ARRAY_BUFFER, (GLsizeiptr)count * sizeof *s_dside, s_dside, GL_STREAM_DRAW);
    gs_bind_buffer(s_vbo);
    glBufferData(GL_ARRAY_BUFFER, (GLsizeiptr)count * sizeof *vertices, vertices, GL_STREAM_DRAW);
    vbo_count(t0, (size_t)count * (sizeof *s_dside + sizeof *vertices));
    s_dst.bufs++;
    return;
  }
  if (ndr && g_nd_direct == 1) {
    /* walked direct, drawn another way: the options changed between the
     * walk and here, which their sync rules out (D99). Their spare bytes
     * back as the vertex cache's mark leaves them for the filter. */
    const uint32_t ref = s_filter && !s_vc ? VREF_POLY : 0;
    int r;
    for (r = 0; r < ndr; r++)
      for (i = (int)dr[2 * r]; i + 3 <= (int)dr[2 * r + 1] && i + 3 <= count; i += 3) {
        uint32_t *t = (uint32_t *)(uintptr_t)(vertices + i);
        t[4] = t[LEAN_VW + 4] = t[2 * LEAN_VW + 4] = ref;
      }
    s_dst.other++;
  }
  if (s_fused) { /* D92: the copy, the collapse and expand() in one pass */
    s_nverts = count;
    fill_buffer();
    expand_lean(vertices, count); /* may draw into the atlas, with other buffers bound */
    if (g_nd_direct == 2 && ndr)
      direct_check(vertices, count, dr, ndr);
    t0 = g_vita_opts.gpu_time == 2 ? now_us() : 0;
    gs_bind_buffer(s_vbo);
    glBufferData(GL_ARRAY_BUFFER, (GLsizeiptr)count * sizeof *s_lbuf, s_lbuf, GL_STREAM_DRAW);
    vbo_count(t0, (size_t)count * sizeof *s_lbuf);
    return;
  }
  memcpy(s_vbuf, vertices, (size_t)count * sizeof *vertices);
  for (i = 0; i + 2 < count; i += 3) {
    GrVertex *v = s_vbuf + i;
    for (k = 0; k < 3; k++) {
      int dx = v[k].x - v[(k + 1) % 3].x, dy = v[k].y - v[(k + 1) % 3].y;
      if (dx >= 1024 || dx <= -1024 || dy >= 512 || dy <= -512) {
        v[1] = v[2] = v[0];
        memset(&v[0].tcx, 0, 4); /* no vcache offsets: it stays a point */
        memset(&v[1].tcx, 0, 4);
        memset(&v[2].tcx, 0, 4);
        break;
      }
    }
  }
  s_nverts = count;
  fill_buffer();
  if (s_xmode) {
    expand(count); /* may draw into the atlas, with other buffers bound */
    t0 = g_vita_opts.gpu_time == 2 ? now_us() : 0;
    gs_bind_buffer(s_vbo);
    if (s_lean) {
      glBufferData(GL_ARRAY_BUFFER, (GLsizeiptr)count * sizeof *s_lbuf, s_lbuf, GL_STREAM_DRAW);
      vbo_count(t0, (size_t)count * sizeof *s_lbuf);
      return;
    }
    glBufferData(GL_ARRAY_BUFFER, (GLsizeiptr)count * sizeof *s_xbuf, s_xbuf, GL_STREAM_DRAW);
    vbo_count(t0, (size_t)count * sizeof *s_xbuf);
    return;
  }
  t0 = g_vita_opts.gpu_time == 2 ? now_us() : 0;
  gs_bind_buffer(s_vbo);
  glBufferData(GL_ARRAY_BUFFER, (GLsizeiptr)count * sizeof *vertices, s_vbuf, GL_STREAM_DRAW);
  vbo_count(t0, (size_t)count * sizeof *vertices);
}

/* terrain_gpu=2, 3 (#355): per triangle, whether it is opaque terrain by its
 * key (kept: the vertices are the walk's, refilled later) */
static uint8_t s_tterr[MAX_VERTEX_BUFFER_SIZE / 3 + 1];
static int s_nterr;

static void terrain_in(const GrVertex *v, int count) {
  int i;
  s_nterr = 0;
  for (i = 0; i + 3 <= count; i += 3)
    s_nterr += s_tterr[i / 3] = PSX_KEY_TERRAIN(&v[i]);
  if (!s_dclean) /* the depths there are the last vertex buffer's */
    s_dok = 0;
  s_gsent = s_lost = 0;
  s_part++;
}

void gl_vertices(const GrVertex *vertices, const VCacheVert *side, int count,
                 const uint32_t *dr, int ndr) {
  uint64_t t0 = 0, t1;
  batch_flush();
  t1 = parts_us();
  if (g_vita_opts.gpu_fused == 2) {
    s_fmode = (int)(s_fab.turn++ & 1);
    t0 = now_us();
  } else {
    s_fmode = g_vita_opts.gpu_fused != 0;
  }
  vertices_in(vertices, side, count, dr, ndr);
  if (g_terrain_gpu)
    terrain_in(vertices, s_nverts);
  if (t0) {
    s_fab.bufs[s_fmode]++;
    s_fab.vert_us[s_fmode] += now_us() - t0;
  }
  if (t1)
    s_st.verts_us += now_us() - t1;
}

void gl_GR_UpdateVertexBuffer(const GrVertex *vertices, int count) {
  const uint32_t *dr = NULL;
  const int ndr = g_nd_direct ? nd_direct_ranges(&dr) : 0;
  gl_vertices(vertices, g_vcache_side, count, dr, ndr);
}

/* persp or subpixel: the render thread needs the vcache's answers too */
int gl_vcache_side_used(void) { return s_vc; }

/* A textured prim samples VRAM: targets drawn over its pages (or CLUT rows)
 * since the last readback have to come back to s_vram first. */
static void sync_pages(int start, int n) {
  int i, last_page = -1, last_clut = -1;
  for (i = 0; i < n; i += 3) {
    const GrVertex *v = s_direct  ? s_vorig + start + i
                        : s_fused ? &s_lbuf[start + i].g
                                  : s_vbuf + start + i;
    int page = (uint16_t)v->page, clut = (uint16_t)v->clut;
    if (page != last_page) {
      int pw = s_texmode == P_T4 ? 64 : s_texmode == P_T8 ? 128 : 256;
      sync_rect((page & 15) * 64, ((page >> 4) & 1) * 256, pw, 256);
      last_page = page;
    }
    if (s_texmode != P_T16 && clut != last_clut) {
      sync_rect((clut & 63) * 16, (clut >> 6) & 511, s_texmode == P_T4 ? 16 : 256, 1);
      last_clut = clut;
    }
  }
}

static int any_stale(void) {
  int i;
  for (i = 0; i < s_ntargets; i++)
    if (s_targets[i].cpu_stale || s_targets[i].tex_stale)
      return 1;
  return 0;
}

/* gpu_bench=1 (D74): each 300-vblank stats window draws with one of these,
 * in turn, and the GPU's time for the game's scene is sampled every 16th
 * picture (gpu_time=2's measure), so one hardware run standing in one place
 * compares them. The last two change the picture: measurements only. */
enum { GB_MAIN, GB_JOIN, GB_UBER, GB_HALF, GB_ONE, GB_COUNT };
static const char *const k_bench_names[GB_COUNT] = {
    "main's draws (gpu_join=0)", "gpu_join=1", "gpu_join=1 gpu_uber=1",
    "gpu_join=1, half the pixels (diagnostic)",
    "gpu_join=1 gpu_uber=1, one program for every opaque triangle (diagnostic)"};
static struct {
  int cur, half, one;
  unsigned presents;
  uint64_t scene_us[GB_COUNT];
  unsigned n[GB_COUNT];
} s_bench;

static void bench_sample(unsigned us) {
  s_bench.scene_us[s_bench.cur] += us;
  s_bench.n[s_bench.cur]++;
}

static void bench_tick(void) {
  int v = (int)(vita_vblank_count() / 300 % GB_COUNT);
  s_bench.cur = v;
  g_vita_opts.gpu_join = v != GB_MAIN;
  g_vita_opts.gpu_uber = v == GB_UBER || v == GB_ONE;
  s_bench.half = v == GB_HALF;
  s_bench.one = v == GB_ONE;
  if (++s_bench.presents % 16 == 0 && !s_sample.state)
    s_sample.state = 1;
}

/* gpu_fill=1 (D74, diagnostic): what the GPU shades per picture. The SGX
 * defers an opaque fragment until the tile is shaded, and a later opaque
 * fragment at the same pixel replaces it unshaded (hidden surface removal);
 * a triangle that discards or blends makes the tile shade what it holds
 * first, then itself. Counted on 960x544 targets at half resolution (each
 * sample stands for 4 pixels), tiles of 32x32 pixels, per kind of run:
 * plain (the opaque atlas program), discard (any other textured program),
 * blend, untextured. "per tile" flushes the whole tile at a discard or
 * blend triangle; "per pixel" only its pixels (a bound); "ideal" shades
 * each pixel's last opaque fragment once, plus every discard and blend
 * fragment (all opaque drawn first, by depth). The depth test of
 * terrain_gpu=1 to 3 isn't modelled: what it hides is counted as today. */
#define FW (SCREEN_W / 2)
#define FH (SCREEN_H / 2)
#define FT 16 /* tile side in samples */
enum { FK_PLAIN, FK_DISCARD, FK_BLEND, FK_UNTEX, FK_COUNT };
static uint8_t s_fpend[FH][FW]; /* 1: an opaque fragment waits to be shaded */
static uint8_t s_fseen[FH][FW]; /* 1: some opaque fragment landed here this scene */
static struct {
  uint64_t area[FK_COUNT], runs[FK_COUNT], tris[FK_COUNT];
  uint64_t tile, pixel, ideal, naive, scenes, switches;
  uint64_t draws, join_fmt, join_tex; /* game draws; could join the last one: if only the
                                         format differs, if untextured joined too */
} s_fill;
static struct {
  const Target *t;
  int x0, y0, x1, y1, ox, oy, blend, mode, end;
} s_fprev; /* the last game draw, for join_* (end -1: a new vertex buffer) */

static void fill_buffer(void) { s_fprev.end = -1; }
static int s_fill_on, s_fill_last = -1; /* this scene is counted; the last run's kind */

static uint64_t fill_flush_tile(int tx, int ty) {
  uint64_t n = 0;
  int x, y;
  for (y = ty * FT; y < ty * FT + FT && y < FH; y++)
    for (x = tx * FT; x < tx * FT + FT && x < FW; x++)
      if (s_fpend[y][x])
        n++, s_fpend[y][x] = 0;
  return n;
}

/* the pixel-flush bound keeps its own pending set */
static uint8_t s_fpend2[FH][FW];

/* the scene ends: what is still pending gets shaded */
static void fill_end(void) {
  int x, y;
  uint64_t n = 0, n2 = 0, seen = 0;
  if (!s_fill_on)
    return;
  for (y = 0; y < FH; y++)
    for (x = 0; x < FW; x++) {
      n += s_fpend[y][x];
      n2 += s_fpend2[y][x];
      seen += s_fseen[y][x];
    }
  s_fill.tile += n;
  s_fill.pixel += n2;
  s_fill.ideal += seen;
  s_fill.scenes++;
  memset(s_fpend, 0, sizeof s_fpend);
  memset(s_fpend2, 0, sizeof s_fpend2);
  memset(s_fseen, 0, sizeof s_fseen);
  s_fill_on = 0;
  s_fill_last = -1;
}

static void fill_tri(int kind, const float *x, const float *y) {
  int minx, maxx, miny, maxy, px, py, ty, tx;
  float a = (x[1] - x[0]) * (y[2] - y[0]) - (x[2] - x[0]) * (y[1] - y[0]);
  uint64_t cov = 0;
  uint8_t touched[(FH + FT - 1) / FT][(FW + FT - 1) / FT];
  if (a == 0)
    return;
  minx = (int)floorf(fminf(x[0], fminf(x[1], x[2])));
  maxx = (int)ceilf(fmaxf(x[0], fmaxf(x[1], x[2])));
  miny = (int)floorf(fminf(y[0], fminf(y[1], y[2])));
  maxy = (int)ceilf(fmaxf(y[0], fmaxf(y[1], y[2])));
  if (minx < 0) minx = 0;
  if (miny < 0) miny = 0;
  if (maxx > FW) maxx = FW;
  if (maxy > FH) maxy = FH;
  memset(touched, 0, sizeof touched);
  for (py = miny; py < maxy; py++)
    for (px = minx; px < maxx; px++) {
      float cx = px + 0.5f, cy = py + 0.5f;
      float w0 = (x[1] - x[0]) * (cy - y[0]) - (y[1] - y[0]) * (cx - x[0]);
      float w1 = (x[2] - x[1]) * (cy - y[1]) - (y[2] - y[1]) * (cx - x[1]);
      float w2 = (x[0] - x[2]) * (cy - y[2]) - (y[0] - y[2]) * (cx - x[2]);
      if (a < 0)
        w0 = -w0, w1 = -w1, w2 = -w2;
      if (w0 < 0 || w1 < 0 || w2 < 0)
        continue;
      cov++;
      if (kind == FK_PLAIN || kind == FK_UNTEX) {
        s_fpend[py][px] = 1;
        s_fpend2[py][px] = 1;
        s_fseen[py][px] = 1;
      } else {
        touched[py / FT][px / FT] = 1;
        s_fill.pixel += s_fpend2[py][px];
        s_fpend2[py][px] = 0;
      }
    }
  s_fill.area[kind] += cov;
  s_fill.naive += cov;
  if (kind == FK_DISCARD || kind == FK_BLEND) {
    for (ty = 0; ty < (FH + FT - 1) / FT; ty++)
      for (tx = 0; tx < (FW + FT - 1) / FT; tx++)
        if (touched[ty][tx])
          s_fill.tile += fill_flush_tile(tx, ty);
    s_fill.tile += cov; /* shaded at once */
    s_fill.pixel += cov;
    s_fill.ideal += cov;
  }
}

/* triangles t0..t1-1 of the vertex buffer (of list, if there is one), as one
 * run of a kind */
static void fill_run(int kind, const uint16_t *list, int t0, int t1) {
  const Target *t = s_cur;
  int i, k;
  if (!t || t->pw < SCREEN_W)
    return;
  s_fill_on = 1;
  if (s_fill_last != kind && s_fill_last != -1 && (kind == FK_DISCARD || kind == FK_BLEND))
    s_fill.switches++;
  s_fill_last = kind;
  s_fill.runs[kind]++;
  s_fill.tris[kind] += (uint64_t)(t1 - t0);
  for (i = t0; i < t1; i++) {
    float x[3], y[3];
    for (k = 0; k < 3; k++) {
      const GrVertex *v = &s_vorig[(list ? list[i] : i) * 3 + k];
      x[k] = ((float)(v->x + s_org_x - t->x) * t->sx) * 0.5f;
      y[k] = ((float)(v->y + s_org_y - t->y) * t->sy) * 0.5f;
    }
    fill_tri(kind, x, y);
  }
}

/* The level's terrain from the buffers (#357), by the shader's C stage: x, y
 * as terrain_gl_draw's. A triangle that reaches behind the eye isn't counted. */
static void fill_terrain(const TerrainPacket *p, float cx, float cy, float hw, float hh) {
  static uint16_t *idx;
  static uint32_t cap;
  const TerrainLevelMesh *const l = p->mesh;
  TerrainRange cls[2][TERRAIN_DRAWS];
  uint32_t top[2][TERRAIN_DRAWS], i;
  TerrainView view[2];
  int d, j;
  if (cap < TERRAIN_INDICES(l)) {
    free(idx);
    idx = malloc(TERRAIN_INDICES(l) * sizeof *idx);
    cap = idx ? TERRAIN_INDICES(l) : 0;
  }
  if (!idx || !(p->nhp + p->nlp) || !terrain_indices(p, idx, cap, cls, top))
    return;
  terrain_views(p, cx, cy, hw, hh, &view[0], &view[1]);
  s_fill_on = 1;
  for (d = 0; d < 2 * TERRAIN_DRAWS; d++) {
    const int moved = d / TERRAIN_DRAWS, k = d % TERRAIN_DRAWS;
    const TerrainRange r = cls[moved][k];
    const int kind = k >= TERRAIN_HP_FLAT && k != TERRAIN_HP_NEAR ? FK_UNTEX : FK_PLAIN;
    const int sides = k == TERRAIN_HP_TEX_2S || k == TERRAIN_HP_FLAT_2S || k == TERRAIN_LP_2S;
    s_fill.runs[kind] += r.count != 0;
    for (i = 0; i < r.count; i += 3) {
      float x[3], y[3], a;
      TerrainVsOut o;
      for (j = 0; j < 3; j++) {
        const uint32_t n = idx[r.first + i + (uint32_t)j];
        if (TERRAIN_CLASS_IS_LP(k))
          terrain_vs_lp(&view[1], &terrain_lp(p, moved)[n], &o);
        else
          terrain_vs_hp(&view[0], &terrain_hp(p, moved)[n], &o);
        if (o.keep != 1.0f || o.pos[3] < 1.0f)
          break;
        x[j] = (o.pos[0] / o.pos[3] + 1) * (FW * 0.5f);
        y[j] = (o.pos[1] / o.pos[3] + 1) * (FH * 0.5f);
      }
      if (j < 3)
        continue;
      a = (x[1] - x[0]) * (y[2] - y[0]) - (x[2] - x[0]) * (y[1] - y[0]);
      if (!sides && (hh < 0 ? a < 0 : a > 0))
        continue;
      s_fill.tris[kind]++;
      fill_tri(kind, x, y);
    }
  }
  s_fill_last = -1;
}

static void fill_report(int vblank) {
  unsigned p = s_st.presents ? s_st.presents : 1;
  const uint64_t *a = s_fill.area;
#define FK(v) (unsigned)((v) * 4 / p / 1000)
  vita_log("gpu %d: gpu_fill=1: per picture, %u game draws; %u could join the last if the format "
           "didn't split them, %u if untextured didn't either",
           vblank, (unsigned)(s_fill.draws / p), (unsigned)(s_fill.join_fmt / p),
           (unsigned)(s_fill.join_tex / p));
  vita_log("gpu %d: gpu_fill=1: per picture, kilopixels covered: plain %u in %u runs, discard %u "
           "in %u, blend %u in %u, untextured %u in %u; %u discard or blend runs after another "
           "kind; shaded, kilopixels: all %u, as the GPU defers (per tile) %u, (per pixel) %u, "
           "opaque first %u; %u scenes; the screen is %u",
           vblank, FK(a[FK_PLAIN]), (unsigned)(s_fill.runs[FK_PLAIN] / p), FK(a[FK_DISCARD]),
           (unsigned)(s_fill.runs[FK_DISCARD] / p), FK(a[FK_BLEND]),
           (unsigned)(s_fill.runs[FK_BLEND] / p), FK(a[FK_UNTEX]),
           (unsigned)(s_fill.runs[FK_UNTEX] / p), (unsigned)(s_fill.switches / p),
           FK(s_fill.naive), FK(s_fill.tile), FK(s_fill.pixel), FK(s_fill.ideal),
           (unsigned)(s_fill.scenes / p), SCREEN_W * SCREEN_H / 1000);
#undef FK
  memset(&s_fill, 0, sizeof s_fill);
}

static float s_xf[4]; /* this split's u_xf */

/* the kind of a run the program p draws (NULL: the one for all formats) */
static int fill_kind(const Prog *p, float sel) {
  return s_blend != BM_NONE && sel != 1 ? FK_BLEND
         : p ? p == &s_prog[P_UNTEX] ? FK_UNTEX
               : p == &s_vprog[V_AO][P_T16] || p == &s_vprog[V_AU][P_T16] ? FK_PLAIN : FK_DISCARD
         : s_texmode == P_UNTEX ? FK_UNTEX : FK_DISCARD;
}

/* the program for triangle t of the vertex buffer (its kind, s_tkind, and
 * its draw's texture format, s_tfmt). The atlas programs read no format:
 * one is used for all three, so draws joined across formats (gpu_join)
 * stay one run. */
static const Prog *prog_of(int t, float sel) {
  int f = s_tkind[t], fmt = s_tfmt[t];
  int hw = f == 2 && s_filter == 1 && s_blend == BM_NONE, plain;
  /* gpu_uber: plain and untextured triangles of an opaque draw, one program */
  int uber = g_vita_opts.gpu_uber && s_blend == BM_NONE && sel == 0 && s_vprog[V_AU][P_T16].prog;
  if (fmt == P_UNTEX)
    return uber ? &s_vprog[V_AU][P_T16] : &s_prog[P_UNTEX];
  if (s_bench.one && s_vprog[V_AU][P_T16].prog)
    return &s_vprog[V_AU][P_T16]; /* gpu_bench's diagnostic: wrong pixels */
  /* a plain triangle has no STP texel: subtract's second pass (sel 2)
   * draws none of it, which the plain program would draw whole */
  plain = f == 3 && sel != 2 && s_vprog[V_AO][fmt].prog;
  if (f == 1 || f == 3 || hw)
    fmt = P_T16;
  if (plain && uber)
    return &s_vprog[V_AU][P_T16];
  return hw ? &s_vprog[V_HB][fmt] : f == 2 ? &s_prog[fmt]
         : plain ? &s_vprog[V_AO][fmt] : &s_vprog[f ? V_A0 : V_X0][fmt];
}

/* terrain_gpu=2, 3 (#355): the triangles deferred_issue draws now, by their
 * place in the vertex buffer, in order */
static uint16_t s_dtri[MAX_VERTEX_BUFFER_SIZE / 3 + 1];
static int s_ndtri; /* 0: draw() draws its range */

static int draw_count(int requested) {
  const int count = vita_draw_count(requested);
  if ((unsigned)requested > s_st.longest_draw)
    s_st.longest_draw = (unsigned)requested;
  if (count < requested)
    s_st.draw_splits++;
  return count;
}

static void draw_limited_arrays(int start, int n) {
  while (n > 0) {
    const int count = draw_count(n);
    glDrawArrays(GL_TRIANGLES, start, count);
    s_st.gl_draws++;
    s_fab.gl[s_fmode]++;
    start += count;
    n -= count;
  }
}

/* s_dtri[from..to) as ranges of vertices: vitaGL sets the state up once for
 * them all. Not glDrawElements: in Vita3K its triangles came out missing or
 * between the wrong points, with the depth test off and in one pass too (the
 * cause isn't known, nor whether the SGX does it; docs/terrain-gpu.md 5a). */
static void draw_ranges(int from, int to) {
  enum { RANGES = 512 };
  static GLint first[RANGES];
  static GLsizei count[RANGES];
  int i, e, n = 0;
  for (i = from; i < to; i = e) {
    for (e = i + 1; e < to && s_dtri[e] == s_dtri[e - 1] + 1; e++)
      ;
    first[n] = s_dtri[i] * 3;
    count[n] = draw_count((e - i) * 3);
    e = i + count[n++] / 3; /* continue the same run if it was split */
    if (n == RANGES || e == to) {
      glMultiDrawArrays(GL_TRIANGLES, first, count, n);
      vita_pc(VPC_GL_DRAWS, (unsigned)n);
      s_st.gl_draws += (unsigned)n;
      s_dst3.ranges += (unsigned)n;
      n = 0;
    }
  }
  vita_pc(VPC_GL_TRIS, (unsigned)(to - from));
}

/* draw() for the triangles in s_dtri: runs with the same program */
static void draw_list(float scale, float alpha, float sel) {
  const Prog *p = &s_prog[s_texmode];
  int i, e;
  if (!(s_filter || s_cache) || s_texmode == P_UNTEX) {
    if (g_vita_opts.gpu_fill)
      fill_run(fill_kind(NULL, sel), s_dtri, 0, s_ndtri);
    gs_uniform3f(p->semi, scale, alpha, sel);
    draw_ranges(0, s_ndtri);
    return;
  }
  for (i = 0; i < s_ndtri; i = e) {
    const int t = s_dtri[i], f = s_tkind[t];
    const int hw = f == 2 && s_filter == 1 && s_blend == BM_NONE;
    p = prog_of(t, sel);
    for (e = i + 1; e < s_ndtri && prog_of(s_dtri[e], sel) == p; e++)
      ;
    if (f && s_alin[s_acur] != hw) {
      gs_active(1);
      glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, hw ? GL_LINEAR : GL_NEAREST);
      glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, hw ? GL_LINEAR : GL_NEAREST);
      gs_active(0);
      s_alin[s_acur] = hw;
    }
    if (g_vita_opts.gpu_fill)
      fill_run(fill_kind(p, sel), s_dtri, i, e);
    gs_use_program(p->prog);
    gs_uniform4f(p->xf, s_xf[0], s_xf[1], s_xf[2], s_xf[3]);
    gs_uniform3f(p->semi, scale, alpha, sel);
    draw_ranges(i, e);
  }
}

static void draw(int start, int n, float scale, float alpha, float sel) {
  const Prog *p = &s_prog[s_texmode];
  int t, end;
  if (s_ndtri) {
    draw_list(scale, alpha, sel);
    return;
  }
  if (!(s_filter || s_cache) || s_texmode == P_UNTEX) {
    if (g_vita_opts.gpu_fill)
      fill_run(fill_kind(NULL, sel), NULL, start / 3, (start + n) / 3);
    gs_uniform3f(p->semi, scale, alpha, sel);
    draw_limited_arrays(start, n);
    return;
  }
  /* runs of triangles with the same program, in draw order. prog_of reads
   * only a triangle's kind and format (and this draw's state), so with
   * gpu_fused (D92) a triangle like the one before needn't ask it */
  for (t = start / 3, end = (start + n) / 3; t < end;) {
    int f = s_tkind[t], e = t + 1;
    int hw = f == 2 && s_filter == 1 && s_blend == BM_NONE;
    const int same = s_fmode;
    p = prog_of(t, sel);
    while (e < end && ((same && s_tkind[e] == s_tkind[e - 1] && s_tfmt[e] == s_tfmt[e - 1]) ||
                       prog_of(e, sel) == p))
      e++;
    if (f && s_alin[s_acur] != hw) { /* the GPU's bilinear, or exact texels */
      gs_active(1);
      glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, hw ? GL_LINEAR : GL_NEAREST);
      glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, hw ? GL_LINEAR : GL_NEAREST);
      gs_active(0);
      s_alin[s_acur] = hw;
    }
    if (g_vita_opts.gpu_fill)
      fill_run(fill_kind(p, sel), NULL, t, e);
    gs_use_program(p->prog);
    gs_uniform4f(p->xf, s_xf[0], s_xf[1], s_xf[2], s_xf[3]);
    gs_uniform3f(p->semi, scale, alpha, sel);
    draw_limited_arrays(t * 3, (e - t) * 3);
    t = e;
  }
}

/* gpu_join=1 (D74): consecutive game draws with the same target, scissor,
 * drawing offset and blend, whose vertices follow on, go to the GPU as one
 * draw, split only where the program changes (draw()). PsyCross starts a
 * new draw wherever the texture format changes or textured meets
 * untextured; the atlas programs read no format. The same triangles in the
 * same order with the same state: the same pixels. Subtract blending draws
 * a textured batch in two passes, so its draws aren't joined (the passes
 * would interleave differently); an untextured one is one pass, so with
 * gpu_fused (D92) untextured subtract draws (the shadows) join untextured
 * ones. Anything else that reaches the GPU sends the batch first
 * (batch_flush). */
typedef struct {
  Target *t;
  int x0, y0, x1, y1; /* scissor, target pixels */
  int ox, oy;         /* drawing offset */
  float xf[4];
  BlendMode blend;
  int texmode;        /* a textured draw's, or P_UNTEX: all untextured */
  int start, n;       /* vertices */
  const TerrainPacket *terrain; /* terrain_gpu=1's (P_TERRAIN): a batch of its own */
} Batch;
static Batch s_batch;

/* terrain_gpu=1 (#357): the level's terrain the GPU draws, in the first pass */
static void terrain_issue(const Batch *b) {
  const float hw = 1.0f / b->xf[2], hh = 1.0f / b->xf[3]; /* its picture's centre and half size */
  const TerrainStats *const st = terrain_stats_of(b->terrain);
  const uint32_t draws = st->draws, indices = st->indices;
  bind_fbo(b->t->fbo);
  glViewport(0, 0, b->t->dpw, b->t->dph);
  glEnable(GL_SCISSOR_TEST);
  glScissor(b->x0, b->y0, b->x1 - b->x0, b->y1 - b->y0);
  terrain_gl_draw(b->terrain, hw - b->xf[0], hh - b->xf[1], hw, -hh, s_vram);
  if (g_vita_opts.gpu_fill && b->t->pw >= SCREEN_W)
    fill_terrain(b->terrain, hw - b->xf[0], hh - b->xf[1], hw, -hh);
  gs_forget();
  s_xattr = 1; /* arrays 3 to 5 may be on */
  s_gsent = 1 + s_why;
  s_st.gl_draws += st->draws - draws;
  vita_pc(VPC_GL_DRAWS, st->draws - draws);
  vita_pc(VPC_GL_TRIS, (st->indices - indices) / 3);
}

static void batch_issue(const Batch *b) {
  const Prog *p;
  Target *t = b->t, *cur = s_cur;
  int texmode = s_texmode, ox = s_org_x, oy = s_org_y;
  BlendMode blend = s_blend;
  float xf[4];
  if (b->terrain) {
    terrain_issue(b);
    return;
  }
  memcpy(xf, s_xf, sizeof xf);
  s_cur = t, s_texmode = b->texmode, s_blend = b->blend, s_org_x = b->ox, s_org_y = b->oy;
  memcpy(s_xf, b->xf, sizeof s_xf);

  bind_fbo(t->fbo);
  glViewport(0, 0, t->dpw, t->dph); /* the target's part at its dynres scale (D75) */
  glEnable(GL_SCISSOR_TEST);
  glScissor(b->x0, b->y0, s_bench.half ? (b->x1 - b->x0) / 2 : b->x1 - b->x0, b->y1 - b->y0);
  p = &s_prog[s_texmode];
  gs_use_program(p->prog);
  gs_uniform4f(p->xf, s_xf[0], s_xf[1], s_xf[2], s_xf[3]);
  if (s_texmode != P_UNTEX) {
    gs_active(0);
    gs_bind_tex(s_vram_tex);
  }
  gs_bind_buffer(s_vbo);
  gs_attr_on(0);
  gs_attr_on(1);
  gs_attr_on(2);
  if (s_lean && s_direct) { /* D99: the slab's vertices, then the side stream */
    gs_attr_on(3);
    gs_attr_on(4);
    gs_attr_off(5);
    gs_attr_on(6);
    s_xattr = 1;
    gs_attr_ptr(0, s_vbo, 4, GL_SHORT, GL_FALSE, sizeof(GrVertex), (void *)offsetof(GrVertex, x));
    gs_attr_ptr(1, s_vbo, 4, GL_UNSIGNED_BYTE, GL_FALSE, sizeof(GrVertex), (void *)offsetof(GrVertex, u));
    gs_attr_ptr(2, s_vbo, 4, GL_UNSIGNED_BYTE, GL_TRUE, sizeof(GrVertex), (void *)offsetof(GrVertex, r));
    gs_attr_ptr(3, s_vbo, 4, GL_UNSIGNED_BYTE, GL_FALSE, sizeof(GrVertex), (void *)offsetof(GrVertex, tcx));
    gs_attr_ptr(4, s_vbo_side, 2, GL_SHORT, GL_FALSE, sizeof(DSide), (void *)offsetof(DSide, off));
    gs_attr_ptr(6, s_vbo_side, 2, GL_UNSIGNED_BYTE, GL_FALSE, sizeof(DSide), (void *)offsetof(DSide, tc));
    gs_bind_buffer(s_vbo);
    if ((s_filter || s_cache) && s_texmode != P_UNTEX) {
      gs_active(1);
      gs_bind_tex(s_atex[s_acur]);
      gs_active(0);
      s_ainuse[s_acur] = 1;
    }
  } else if (s_lean) {
    gs_attr_on(3);
    gs_attr_on(4);
    gs_attr_off(5);
    gs_attr_on(6);
    s_xattr = 1;
    gs_attr_ptr(0, s_vbo, 4, GL_SHORT, GL_FALSE, sizeof(LVertex), (void *)offsetof(LVertex, g.x));
    gs_attr_ptr(1, s_vbo, 4, GL_UNSIGNED_BYTE, GL_FALSE, sizeof(LVertex), (void *)offsetof(LVertex, g.u));
    gs_attr_ptr(2, s_vbo, 4, GL_UNSIGNED_BYTE, GL_TRUE, sizeof(LVertex), (void *)offsetof(LVertex, g.r));
    gs_attr_ptr(3, s_vbo, 4, GL_UNSIGNED_BYTE, GL_FALSE, sizeof(LVertex), (void *)offsetof(LVertex, box));
    gs_attr_ptr(4, s_vbo, 2, GL_SHORT, GL_FALSE, sizeof(LVertex), (void *)offsetof(LVertex, off));
    gs_attr_ptr(6, s_vbo, 2, GL_UNSIGNED_BYTE, GL_FALSE, sizeof(LVertex), (void *)offsetof(LVertex, g.tcx));
    if ((s_filter || s_cache) && s_texmode != P_UNTEX) {
      gs_active(1);
      gs_bind_tex(s_atex[s_acur]);
      gs_active(0);
      s_ainuse[s_acur] = 1;
    }
  } else if (s_xmode) {
    gs_attr_on(3);
    gs_attr_on(4);
    gs_attr_on(5);
    gs_attr_on(6);
    s_xattr = 1;
    gs_attr_ptr(0, s_vbo, 4, GL_SHORT, GL_FALSE, sizeof(XVertex), (void *)offsetof(XVertex, g.x));
    gs_attr_ptr(1, s_vbo, 4, GL_UNSIGNED_BYTE, GL_FALSE, sizeof(XVertex), (void *)offsetof(XVertex, g.u));
    gs_attr_ptr(2, s_vbo, 4, GL_UNSIGNED_BYTE, GL_TRUE, sizeof(XVertex), (void *)offsetof(XVertex, g.r));
    gs_attr_ptr(3, s_vbo, 4, GL_UNSIGNED_BYTE, GL_FALSE, sizeof(XVertex), (void *)offsetof(XVertex, box));
    gs_attr_ptr(4, s_vbo, 2, GL_SHORT, GL_FALSE, sizeof(XVertex), (void *)offsetof(XVertex, off));
    gs_attr_ptr(5, s_vbo, 3, GL_FLOAT, GL_FALSE, sizeof(XVertex), (void *)offsetof(XVertex, dxy));
    gs_attr_ptr(6, s_vbo, 2, GL_UNSIGNED_BYTE, GL_FALSE, sizeof(XVertex), (void *)offsetof(XVertex, g.tcx));
    if ((s_filter || s_cache) && s_texmode != P_UNTEX) {
      gs_active(1);
      gs_bind_tex(s_atex[s_acur]);
      gs_active(0);
      s_ainuse[s_acur] = 1;
    }
  } else {
    if (s_xattr) { /* bench= switched the options off */
      gs_attr_off(3);
      gs_attr_off(4);
      gs_attr_off(5);
      gs_attr_off(6);
      s_xattr = 0;
    }
    gs_attr_ptr(0, s_vbo, 4, GL_SHORT, GL_FALSE, sizeof(GrVertex), (void *)offsetof(GrVertex, x));
    gs_attr_ptr(1, s_vbo, 4, GL_UNSIGNED_BYTE, GL_FALSE, sizeof(GrVertex), (void *)offsetof(GrVertex, u));
    gs_attr_ptr(2, s_vbo, 4, GL_UNSIGNED_BYTE, GL_TRUE, sizeof(GrVertex), (void *)offsetof(GrVertex, r));
  }

  switch (s_blend) {
  case BM_NONE:
    gs_blend(0);
    draw(b->start, b->n, 1, 1, 0);
    break;
  case BM_SUBTRACT:
    if (s_texmode != P_UNTEX) { /* STP=0 texels opaque, then STP=1 subtract */
      gs_blend(0);
      draw(b->start, b->n, 1, 1, 1);
    }
    gs_blend(1);
    gs_blend_eq(GL_FUNC_REVERSE_SUBTRACT);
    gs_blend_fn(GL_ONE, GL_ONE);
    draw(b->start, b->n, 1, 1, s_texmode != P_UNTEX ? 2 : 0);
    gs_blend_eq(GL_FUNC_ADD);
    break;
  default: /* B/2 + F/2, B + F, B + F/4: premultiplied, ONE, 1 - alpha */
    gs_blend(1);
    gs_blend_eq(GL_FUNC_ADD);
    gs_blend_fn(GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
    if (s_blend == BM_AVERAGE)
      draw(b->start, b->n, 0.5f, 0.5f, 0);
    else if (s_blend == BM_ADD)
      draw(b->start, b->n, 1, 0, 0);
    else
      draw(b->start, b->n, 0.25f, 0, 0);
    break;
  }
  s_cur = cur, s_texmode = texmode, s_blend = blend, s_org_x = ox, s_org_y = oy;
  memcpy(s_xf, xf, sizeof s_xf);
}

/* terrain_gpu=2, 3 (#355): the batches not sent yet, all on one target and
 * from one vertex buffer; the last one is s_batch, which can still grow.
 * What is sent together stands alone: a later part's keys are all nearer
 * than an earlier's, so depths lost between two (a new scene) aren't
 * missed. Not so with terrain_gpu=1, where the ground goes first: there the
 * rest needs the depth it left. A part keeps it over a VRAM upload
 * (deferred_issue), and gpu_thread.c lets no due present in between (#404). */
enum { MAX_DEFERRED = 1024 };
static Batch s_def[MAX_DEFERRED];
static int s_ndef;

/* a and b draw with the same state, so one's triangles can follow the
 * other's (gpu_join's rule; neither need be next to the other) */
static int batch_same(const Batch *a, const Batch *b) {
  return !a->terrain && !b->terrain && a->t == b->t && a->x0 == b->x0 && a->y0 == b->y0 && a->x1 == b->x1 && a->y1 == b->y1 &&
         a->ox == b->ox && a->oy == b->oy && a->blend == b->blend &&
         (a->blend != BM_SUBTRACT || (a->texmode == P_UNTEX && b->texmode == P_UNTEX)) &&
         (a->texmode == b->texmode || s_filter || s_cache);
}

/* one pass over the deferred batches: the opaque terrain (terrain 1), or
 * everything else, each run of batches with one state in one go */
static void deferred_pass(int terrain) {
  int i, j, t;
  for (i = 0; i < s_ndef; i = j) {
    Batch b = s_def[i];
    s_ndtri = 0;
    for (j = i; j < s_ndef; j++) {
      const Batch *const d = &s_def[j];
      const int opaque = d->blend == BM_NONE;
      if (terrain && !opaque)
        continue; /* between two opaque runs: drawn in the other pass */
      if (j > i && s_ndtri && !batch_same(&b, d))
        break;
      if (!s_ndtri)
        b = *d;
      for (t = d->start / 3; t < (d->start + d->n) / 3; t++)
        if ((opaque && s_tterr[t]) == terrain)
          s_dtri[s_ndtri++] = (uint16_t)t;
      if (b.texmode == P_UNTEX)
        b.texmode = d->texmode;
    }
    if (s_ndtri)
      batch_issue(&b);
    s_dst3.runs += s_ndtri > 0;
  }
  s_ndtri = 0;
}

static void deferred_issue(void) {
  int i, t, terrain = 0;
  if (s_gsent) { /* the GPU's ground of this list went out before (#404) */
    bind_fbo(s_def[0].t->fbo);
    if (s_gsent > 0)
      s_cut[s_gsent - 1]++;
    s_gsent = -1;
    if (!s_dok && !s_lost)
      s_nodepth++, s_lost = 1;
    terrain = s_dok; /* still there, as after a VRAM upload: the rest keeps its test */
  }
  if (s_nterr)
    for (i = 0; i < s_ndef && !terrain; i++)
      if (s_def[i].blend == BM_NONE)
        for (t = s_def[i].start / 3; t < (s_def[i].start + s_def[i].n) / 3 && !terrain; t++)
          terrain = s_tterr[t];
  if (!terrain) { /* no depth needed: as with 0 */
    for (i = 0; i < s_ndef; i++)
      batch_issue(&s_def[i]);
    s_ndef = 0;
    return;
  }
  s_dst3.parts++;
  bind_fbo(s_def[0].t->fbo);
  if (!s_dok) {
    glDisable(GL_SCISSOR_TEST);
    glClear(GL_DEPTH_BUFFER_BIT);
    s_dst3.clears++;
  }
  s_dok = 1;
  s_dclean = 0;
  glEnable(GL_DEPTH_TEST);
  deferred_pass(1);
  glDepthMask(GL_FALSE);
  deferred_pass(0);
  glDepthMask(GL_TRUE);
  glDisable(GL_DEPTH_TEST);
  s_ndef = 0;
}


static void batch_flush(void) {
  Batch b = s_batch;
  uint64_t t0;
  if (!b.n && !s_ndef)
    return;
  s_batch.n = 0;
  t0 = g_vita_opts.gpu_parts || g_vita_opts.gpu_fused == 2 ? now_us() : 0;
  if (g_terrain_gpu) {
    if (b.n)
      s_def[s_ndef++] = b;
    deferred_issue();
  } else {
    batch_issue(&b);
  }
  if (!s_gsent || !s_dok) /* else the next draws still test against this one's ground */
    s_part++;
  if (!t0)
    return;
  t0 = now_us() - t0;
  s_st.issue_us += t0;
  if (g_vita_opts.gpu_fused == 2)
    s_fab.issue_us[s_fmode] += t0;
}

void gl_flush_draws(void) { batch_flush(); }

/* The packet's textures lie in VRAM: what a target drew over one comes back
 * first (none does in play). Its mesh is taken up between two pictures, its
 * moved sectors before the log keeps the packet */
static void terrain_ready(TerrainPacket *p) {
  int i, did;
  for (i = 0; i < s_ntargets; i++) {
    const Target *const t = &s_targets[i];
    uint32_t k;
    if (!t->cpu_stale)
      continue;
    for (k = 0; k < p->mesh->tiles && !(p->mesh->used[k] && terrain_tile_in(p->tex[k], t->x, t->y, t->w, t->h)); k++)
      ;
    if (k < p->mesh->tiles) {
      sync_rect(t->x, t->y, t->w, t->h);
      terrain_gl_vram(t->x, t->y, t->w, t->h);
    }
  }
  if (p->serial != terrain_gl_serial() || g_terrain_check == 1)
    batch_flush();
  did = terrain_gl_take(p, s_swaps);
  if (did & TERRAIN_GL_TARGET) {
    s_bound_fbo = ~0u;
    s_dok = s_dclean = 0;
  }
  if (did) {
    gs_forget();
    s_xattr = 1;
  }
}

static void draw_triangles(int start_vertex, int triangles) {
  TerrainPacket *terrain = NULL;
  Target *t = s_cur;
  int n = triangles * 3, x0, y0, x1, y1;
  uint64_t t0;
  if (!t || triangles <= 0 || start_vertex < 0 || start_vertex + n > s_nverts)
    return;
  if (s_texmode < 0) {
    static int warned;
    if (!warned++)
      vita_log("gpu: PsyX custom textures (DR_PSYX_TEX) are not drawn");
    return;
  }
  if (g_vita_opts.gpu_dump && (unsigned)(vita_vblank_count() - g_vita_opts.gpu_dump) < 2) {
    const GrVertex *v = s_vorig + start_vertex;
    vita_log("gpu_dump: target %d mode %d blend %d tris %d org %d,%d clip %d,%d-%d,%d | "
             "xy %d,%d %d,%d %d,%d page %04x clut %04x uv %d,%d rgb %d,%d,%d",
             (int)(t - s_targets), s_texmode, (int)s_blend, triangles, s_org_x, s_org_y,
             s_clip_x0, s_clip_y0, s_clip_x1, s_clip_y1, v[0].x, v[0].y, v[1].x, v[1].y, v[2].x,
             v[2].y, (uint16_t)v[0].page, (uint16_t)v[0].clut, v[0].u, v[0].v, v[0].r, v[0].g,
             v[0].b);
  }
  /* what follows sends the batch first wherever it reaches the GPU */
  t0 = parts_us();
  sample_begin();
  if (s_texmode == P_TERRAIN) {
    terrain = terrain_packet(PSX_TERRAIN_ID(&s_vorig[start_vertex]));
    if (!terrain) {
      __atomic_fetch_add(&g_terrain_stats.lost, 1, __ATOMIC_RELAXED);
      return;
    }
    terrain_ready(terrain);
  } else if (s_texmode != P_UNTEX && any_stale()) {
    sync_pages(start_vertex, n);
  }
  flush_pending();
  if (s_texmode != P_UNTEX && !terrain)
    upload_vram();
  if (s_npsrc)
    pres_touch(t, 0);
  if (t0)
    s_st.pre_us += now_us() - t0;

  /* the target's own scale: s_sx, s_sy unless dynres scaled it (D75); a
   * held batch never spans a change of it (set_tscale runs only after a
   * batch_flush: a new target, a whole clear) */
  x0 = (int)((s_clip_x0 - t->x) * t->sx + 0.5f);
  y0 = (int)((s_clip_y0 - t->y) * t->sy + 0.5f);
  x1 = (int)((s_clip_x1 - t->x) * t->sx + 0.5f);
  y1 = (int)((s_clip_y1 - t->y) * t->sy + 0.5f);
  if (g_vita_opts.gpu_fill && t->pw >= SCREEN_W) {
    int same = s_fprev.t == t && s_fprev.end == start_vertex && s_fprev.x0 == x0 &&
               s_fprev.y0 == y0 && s_fprev.x1 == x1 && s_fprev.y1 == y1 &&
               s_fprev.ox == s_org_x && s_fprev.oy == s_org_y && s_fprev.blend == (int)s_blend;
    int textured = s_texmode != P_UNTEX, was = s_fprev.mode != P_UNTEX;
    s_fill.draws++;
    s_fill.join_fmt += same && textured == was;
    s_fill.join_tex += same;
    s_fprev.t = t, s_fprev.x0 = x0, s_fprev.y0 = y0, s_fprev.x1 = x1, s_fprev.y1 = y1;
    s_fprev.ox = s_org_x, s_fprev.oy = s_org_y, s_fprev.blend = (int)s_blend;
    s_fprev.mode = s_texmode, s_fprev.end = start_vertex + n;
  }

  {
    int i, join;
    float xf[4];
    /* VRAM x = vertex x + org; + half a target pixel: the PS1 samples at
     * the pixel's corner, GL at its centre. (Half a PS1 pixel would shift
     * what is drawn against what LoadImage put there, and leave the
     * target's first rows and columns uncovered, once targets have more
     * pixels than VRAM.) */
    xf[0] = (float)((terrain ? s_head.drawenv.ofs[0] : s_org_x) - t->x) + 0.5f / t->sx;
    xf[1] = (float)((terrain ? s_head.drawenv.ofs[1] : s_org_y) - t->y) + 0.5f / t->sy;
    xf[2] = 2.0f / t->w;
    xf[3] = 2.0f / t->h;
    for (i = start_vertex / 3; i < (start_vertex + n) / 3; i++)
      s_tfmt[i] = (uint8_t)s_texmode;
    join = g_vita_opts.gpu_join && !terrain && !s_batch.terrain && s_batch.n && s_batch.t == t &&
           s_batch.start + s_batch.n == start_vertex && s_batch.x0 == x0 && s_batch.y0 == y0 &&
           s_batch.x1 == x1 && s_batch.y1 == y1 && s_batch.ox == s_org_x &&
           s_batch.oy == s_org_y && s_batch.blend == s_blend &&
           (s_blend != BM_SUBTRACT || (s_fmode && s_batch.texmode == P_UNTEX &&
                                       s_texmode == P_UNTEX)) &&
           (s_batch.texmode == s_texmode || s_filter || s_cache);
    s_st.sub_joins += join && s_blend == BM_SUBTRACT;
    if (join) {
      s_batch.n += n;
      if (s_batch.texmode == P_UNTEX)
        s_batch.texmode = s_texmode;
    } else {
      if (g_terrain_gpu && s_batch.n && s_batch.t == t && s_ndef < MAX_DEFERRED - 1) {
        s_def[s_ndef++] = s_batch; /* kept for its two passes (#355) */
        s_batch.n = 0;
      } else {
        s_why = s_ndef >= MAX_DEFERRED - 1 ? CUT_FULL : CUT_OTHER;
        batch_flush();
        s_why = CUT_OTHER;
      }
      s_batch.t = t, s_batch.x0 = x0, s_batch.y0 = y0, s_batch.x1 = x1, s_batch.y1 = y1;
      s_batch.ox = s_org_x, s_batch.oy = s_org_y, s_batch.blend = s_blend;
      s_batch.texmode = s_texmode, s_batch.start = start_vertex, s_batch.n = n;
      s_batch.terrain = terrain;
      memcpy(s_batch.xf, xf, sizeof xf);
    }
    if (!g_vita_opts.gpu_join && !g_terrain_gpu)
      batch_flush();
  }
  t0 = parts_us();
  if (terrain) {
    LogEntry *e = log_add(t, LOG_TERRAIN, sizeof *terrain);
    if (e) {
      e->head = s_head;
      e->enable = s_head_enable;
      e->part = s_part;
      memcpy(t->log.data + e->off, terrain, sizeof *terrain);
    }
  } else {
    LogEntry *e = log_add(t, LOG_DRAW, (size_t)n * sizeof(GrVertex));
    if (e) {
      e->part = s_part;
      e->head = s_head;
      e->enable = s_head_enable;
      e->tex = s_texid;
      e->fmt = s_texfmt;
      e->blend = s_blend;
      e->n = n;
      memcpy(t->log.data + e->off, s_vorig + start_vertex, (size_t)n * sizeof(GrVertex));
    }
  }
  if (t0)
    s_st.log_us += now_us() - t0;
  t->cpu_stale = 1;
  s_gen++;
  s_st.draws++;
  s_st.tris += triangles;
  vita_pc(VPC_GR_DRAWS, 1);
  vita_pc(VPC_GR_TRIS, (unsigned)triangles);
}

/* gpu_parts=1: each entry point's whole time (D105) */
void gl_GR_DrawTriangles(int start_vertex, int triangles) {
  const uint64_t t0 = parts_us(), i0 = s_st.issue_us;
  draw_triangles(start_vertex, triangles);
  if (t0) {
    s_st.draw_us += now_us() - t0;
    s_st.draw_issue_us += s_st.issue_us - i0;
  }
}

/* ---- VRAM transfers (coordinates wrap like the PS1's) ---- */

/* gl_GR_CopyVRAM's MoveImage, while its source lies inside one target:
 * that target, and source minus destination */
static const Target *s_move_src;
static int s_move_dx, s_move_dy;

/* rect (x, y, w, h) of VRAM changed in s_vram: targets over it get it too */
static void wrote_rect(int x, int y, int w, int h) {
  int i;
  if (g_terrain_gpu == 1)
    terrain_gl_vram(x, y, w, h);
  s_vram_dirty = s_aflush = 1;
  s_gen++;
  for (i = 0; i < s_ntargets; i++) {
    Target *t = &s_targets[i];
    int x0 = x > t->x ? x : t->x, y0 = y > t->y ? y : t->y;
    int x1 = x + w < t->x + t->w ? x + w : t->x + t->w;
    int y1 = y + h < t->y + t->h ? y + h : t->y + t->h;
    if (x0 >= x1 || y0 >= y1)
      continue;
    {
      LogEntry *e = log_add(t, LOG_COPY, (size_t)(x1 - x0) * (y1 - y0) * 2);
      int r;
      if (e) {
        e->x = x0, e->y = y0, e->w = x1 - x0, e->h = y1 - y0;
        for (r = 0; r < e->h; r++)
          memcpy(t->log.data + e->off + (size_t)r * e->w * 2, s_vram + (y0 + r) * VW + x0,
                 (size_t)e->w * 2);
      }
    }
    if (s_move_src && s_move_src != t) {
      flush_pending(); /* in order, and the source's own pending writes first */
      move_into(t, s_move_src, x0, y0, x1 - x0, y1 - y0, s_move_dx, s_move_dy);
      continue;
    }
    if (s_npending == MAX_PENDING)
      flush_pending();
    s_pending[s_npending].t = t;
    s_pending[s_npending].x = x0;
    s_pending[s_npending].y = y0;
    s_pending[s_npending].w = x1 - x0;
    s_pending[s_npending].h = y1 - y0;
    s_npending++;
  }
}

/* fn on the rect, split where it wraps into up to four unwrapped pieces */
static void pieces(int x, int y, int w, int h, void (*fn)(int, int, int, int)) {
  int px = x & (VW - 1), py = y & (VH - 1), k;
  int w0 = px + w > VW ? VW - px : w, h0 = py + h > VH ? VH - py : h;
  for (k = 0; k < 4; k++) {
    int rx = k & 1 ? 0 : px, rw = k & 1 ? w - w0 : w0;
    int ry = k & 2 ? 0 : py, rh = k & 2 ? h - h0 : h0;
    if (rw > 0 && rh > 0)
      fn(rx, ry, rw, rh);
  }
}

static uint16_t s_clear15; /* gl_GR_ClearVRAM's colour, for clear_targets */

/* A clear inside a target (the game's per-frame background clear) needn't
 * reach the GPU's VRAM texture: the target is cleared itself, and whatever
 * later samples or copies from there uploads first (sync_rect). Only clears
 * outside every target make the texture out of date. */
static void clear_dirty(int x, int y, int w, int h) {
  int k;
  for (k = 0; k < s_ntargets; k++) {
    Target *t = &s_targets[k];
    if (x >= t->x && y >= t->y && x + w <= t->x + t->w && y + h <= t->y + t->h) {
      t->tex_stale = 1;
      return;
    }
  }
  s_vram_dirty = s_aflush = 1;
}

static float s_clear_rgb[3]; /* and as GL's clear colour */

/* gpu_parts=1 (D111): the time since *t, into acc; *t moves on. Off, the
 * clock is never read. */
static inline void clr_part(uint64_t *acc, uint64_t *t) {
  if (*t) {
    const uint64_t n = now_us();
    *acc += n - *t;
    *t = n;
  }
}

static void clear_targets(int x, int y, int w, int h) {
  int k;
  for (k = 0; k < s_ntargets; k++) {
    Target *t = &s_targets[k];
    int x0 = x > t->x ? x : t->x, y0 = y > t->y ? y : t->y;
    int x1 = x + w < t->x + t->w ? x + w : t->x + t->w;
    int y1 = y + h < t->y + t->h ? y + h : t->y + t->h;
    int sx0, sy0, sx1, sy1, whole;
    uint64_t t0;
    if (x0 >= x1 || y0 >= y1)
      continue;
    t0 = parts_us();
    whole = x0 == t->x && y0 == t->y && x1 == t->x + t->w && y1 == t->y + t->h;
    if (whole) {
      log_begin(t, 0, s_clear15); /* cleared whole: the log starts again */
    } else {
      LogEntry *e = log_add(t, LOG_CLEAR, 0);
      if (e) {
        e->x = x0, e->y = y0, e->w = x1 - x0, e->h = y1 - y0;
        e->color = s_clear15;
      }
    }
    clr_part(&s_st.clr_log_us, &t0);
    if (s_npsrc)
      pres_touch(t, whole);
    clr_part(&s_st.clr_pres_us, &t0);
    if (whole) /* nothing drawn before is kept: dynres's scale from here (D75) */
      set_tscale(t, dynres_scale());
    sx0 = (int)((x0 - t->x) * t->sx + 0.5f);
    sy0 = (int)((y0 - t->y) * t->sy + 0.5f);
    sx1 = x1 == t->x + t->w ? t->dpw : (int)((x1 - t->x) * t->sx + 0.5f);
    sy1 = y1 == t->y + t->h ? t->dph : (int)((y1 - t->y) * t->sy + 0.5f);
    bind_fbo(t->fbo);
    clr_part(&s_st.clr_bind_us, &t0);
    glClearColor(s_clear_rgb[0], s_clear_rgb[1], s_clear_rgb[2], 1.0f);
    glEnable(GL_SCISSOR_TEST);
    glScissor(sx0, sy0, sx1 - sx0, sy1 - sy0);
    if (g_terrain_gpu && whole) { /* the depth with it (#355) */
      glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
      s_dok = s_dclean = 1;
    } else {
      glClear(GL_COLOR_BUFFER_BIT);
    }
    clr_part(&s_st.clr_gl_us, &t0);
  }
}

/* gpu_clear>=1 (D111): an unwrapped piece of the clear into s_vram, row by
 * row. With 2, a piece that is a target's whole rect isn't written: the
 * target is marked as drawn (cpu_stale), so whatever reads s_vram there
 * first gets the target's pixels back (sync_rect, readback, drop_target),
 * which rewrites its whole rect. This clear restarts the log with the
 * clear colour (clear_targets' log_begin). Only with replay available
 * (gpu_readback=1 or 2), and at full scale (dynres off
 * or 1000 per mille). A log grown past LOG_MAX_DATA before any draw (8 MB
 * of LoadImage into the target) would be read back from the GPU instead,
 * where main read nothing: the clear's colour comes back exact there (a
 * 5-bit value v is v * 8 / 255 to GL, v * 8 in the texture), and so do the
 * copies, drawn nearest at full scale and drawn down nearest.
 * 3: the same, with CLEAR_POISON written there instead (the audit). */
static void clear_piece(int x, int y, int w, int h) {
  int k;
  if (g_gpu_clear >= 2 && g_vita_opts.gpu_readback)
    for (k = 0; k < s_ntargets; k++) {
      Target *t = &s_targets[k];
      if (x == t->x && y == t->y && w == t->w && h == t->h && t->pm == 1000) {
        t->cpu_stale = 1;
        s_st.clr_left += (uint64_t)w * h;
        if (g_gpu_clear == 3)
          psx_fill_rect(s_vram, x, y, w, h, CLEAR_POISON);
        return;
      }
    }
  psx_fill_rect(s_vram, x, y, w, h, s_clear15);
}

static void clear_vram(int x, int y, int w, int h, unsigned char r, unsigned char g,
                       unsigned char b) {
  uint64_t t0 = parts_us();
  const uint64_t i0 = s_st.issue_us;
  batch_flush();
  if (t0) { /* the batch's GL calls, as batch_flush timed them */
    s_st.clr_flush_us += s_st.issue_us - i0;
    t0 = now_us();
  }
  uint16_t c = (uint16_t)((r >> 3) | (g >> 3) << 5 | (b >> 3) << 10);
  int i, j;
  if (w <= 0 || h <= 0)
    return;
  s_st.clears++;
  s_st.clr_px += (uint64_t)w * h;
  if (g_gpu_clear) {
    s_clear15 = c;
    pieces(x, y, w, h, clear_piece);
  } else {
    for (i = 0; i < h; i++) {
      uint16_t *row = s_vram + ((y + i) & (VH - 1)) * VW;
      for (j = 0; j < w; j++)
        row[(x + j) & (VW - 1)] = c;
    }
  }
  clr_part(&s_st.clr_soft_us, &t0);
  pieces(x, y, w, h, clear_dirty);
  if (g_terrain_gpu == 1)
    pieces(x, y, w, h, terrain_gl_vram);
  s_gen++;
  flush_pending();
  clr_part(&s_st.clr_pend_us, &t0);
  s_clear15 = c;
  s_clear_rgb[0] = (r >> 3) * 8 / 255.0f;
  s_clear_rgb[1] = (g >> 3) * 8 / 255.0f;
  s_clear_rgb[2] = (b >> 3) * 8 / 255.0f;
  pieces(x, y, w, h, clear_targets);
  glDisable(GL_SCISSOR_TEST);
}

void gl_GR_ClearVRAM(int x, int y, int w, int h, unsigned char r, unsigned char g,
                     unsigned char b) {
  const uint64_t t0 = parts_us();
  clear_vram(x, y, w, h, r, g, b);
  if (t0)
    s_st.clear_us += now_us() - t0;
}

/* PsyX's GL backend clears the window here; GR_ClearVRAM did the targets. */
void gl_GR_Clear(int x, int y, int w, int h, unsigned char r, unsigned char g,
                 unsigned char b) {
  batch_flush();
  (void)x, (void)y, (void)w, (void)h, (void)r, (void)g, (void)b;
}

/* LoadImage (src = host data, stride w) or MoveImage (src = NULL, VRAM). */
static void copy_vram(unsigned short *src, int x, int y, int w, int h, int dst_x,
                      int dst_y) {
  batch_flush();
  int i, j;
  if (w <= 0 || h <= 0)
    return;
  /* The first grayscale strip of the pause, inventory or flight results
   * replaces level textures (func_8001A40C). StoreImage has synchronized
   * the picture it copied, but the other buffer's log still needs those
   * textures if a state or report drops the targets at the next loop top.
   * Finish both pictures now, before the first strip changes s_vram. */
  if (src && dst_x == 512 && dst_y == 0 && w == 64 && (h == 224 || h == 256))
    sync_rect(0, 0, 512, VH);
  if (!src) {
    static uint16_t tmp[VW * VH];
    pieces(x, y, w, h, sync_rect);
    if (x >= 0 && y >= 0 && x + w <= VW && y + h <= VH && dst_x >= 0 && dst_y >= 0 &&
        dst_x + w <= VW && dst_y + h <= VH) {
      for (i = 0; i < s_ntargets; i++) {
        const Target *t = &s_targets[i];
        if (x >= t->x && y >= t->y && x + w <= t->x + t->w && y + h <= t->y + t->h) {
          s_move_src = t;
          s_move_dx = x - dst_x;
          s_move_dy = y - dst_y;
        }
      }
    }
    for (i = 0; i < h; i++)
      for (j = 0; j < w; j++)
        tmp[i * w + j] = s_vram[((y + i) & (VH - 1)) * VW + ((x + j) & (VW - 1))];
    src = tmp;
    x = y = 0;
  }
  for (i = 0; i < h; i++) {
    const uint16_t *s = (const uint16_t *)src + (y + i) * w + x;
    uint16_t *row = s_vram + ((dst_y + i) & (VH - 1)) * VW;
    for (j = 0; j < w; j++)
      row[(dst_x + j) & (VW - 1)] = s[j];
  }
  pieces(dst_x, dst_y, w, h, wrote_rect);
  s_move_src = NULL;
}

void gl_GR_CopyVRAM(unsigned short *src, int x, int y, int w, int h, int dst_x,
                    int dst_y) {
  const uint64_t t0 = parts_us();
  copy_vram(src, x, y, w, h, dst_x, dst_y);
  if (t0)
    s_st.copy_us += now_us() - t0;
}

static void read_vram(unsigned short *dst, int x, int y, int dst_w, int dst_h) {
  batch_flush();
  int i, j;
  pieces(x, y, dst_w, dst_h, sync_rect);
  for (i = 0; i < dst_h; i++) {
    const uint16_t *row = s_vram + ((y + i) & (VH - 1)) * VW;
    for (j = 0; j < dst_w; j++)
      *dst++ = row[(x + j) & (VW - 1)];
  }
}

void gl_GR_ReadVRAM(unsigned short *dst, int x, int y, int dst_w, int dst_h) {
  const uint64_t t0 = parts_us();
  read_vram(dst, x, y, dst_w, dst_h);
  if (t0)
    s_st.read_us += now_us() - t0;
}

uint16_t *gl_host_vram(void) { return s_vram; }

/* ---- set-up, present, shots ---- */

/* vitaGL's init_gxm (gxm.o) treats a successful sceAppMgrGetBudgetInfo as
 * "this is a system app" and then sets GXM up for one (sceGxmVshInitialize,
 * the budget's memory). A game on a Vita gets an error from it; Vita3K's stub
 * returns success, and then nothing vitaGL draws reaches the screen. This
 * wrapper (-Wl,--wrap=sceAppMgrGetBudgetInfo) gives the game's answer on
 * both. */
int __wrap_sceAppMgrGetBudgetInfo(void *info) {
  (void)info;
  return (int)0x80800001; /* any error: "not a system app" */
}

/* config.txt vdm_ring=KB (D166): GXM's VDM ring for vitaGL's immediate
 * context, in KB (0 or no line: vitaGL's default, SCE_GXM's 128 KB). Read
 * here, not with main.c's options, since it must be set before vglInit*. */
static unsigned vdm_ring_kb(void) {
  char line[96];
  unsigned kb = 0;
  FILE *f;
  snprintf(line, sizeof line, "%s/config.txt", vita_data_dir()); /* the data folder's top (G20) */
  f = fopen(line, "r");
  if (!f)
    return 0;
  while (fgets(line, sizeof line, f))
    if (!strncmp(line, "vdm_ring=", 9))
      kb = (unsigned)strtoul(line + 9, NULL, 10);
  fclose(f);
  if (kb > 16384)
    kb = 16384;
  return kb & ~3u; /* whole 4 KB pages */
}

/* terrain_gpu=1 draws beside the CPU's faces only when those have exact
 * places too, and its texels are never filtered (#357) */
static void terrain_exact(void) {
  const int on = s_subpixel && !s_filter;
  if (g_terrain_gpu == 1 && s_swaps && on != g_terrain_exact) /* (the menu's row, #404) */
    vita_log("gpu: terrain_gpu=1: %s", on ? "on" : "off, it needs subpixel=1 and tex_filter=0");
  g_terrain_exact = on;
}

int gl_gpu_init(void) {
  SceKernelFreeMemorySizeInfo mem = {.size = sizeof mem};
  int present_only = 0;
  unsigned vdm_kb = vdm_ring_kb();
  uint64_t t0;
  sceKernelGetFreeMemorySize(&mem);
  vita_log("gpu: free memory: user %u KB, CDRAM %u KB, phycont %u KB",
           (unsigned)(mem.size_user / 1024), (unsigned)(mem.size_cdram / 1024),
           (unsigned)(mem.size_phycont / 1024));
  vglSetupRuntimeShaderCompiler(SC_OPT, SC_FASTMATH, SC_FASTPREC, SC_FASTINT); /* exact float maths */
  if (vdm_kb) {
    vglSetVDMBufferSize(vdm_kb << 10);
    vita_log("gpu: VDM ring %u KB (vdm_ring=, D166)", vdm_kb);
  }
  /* vitaGL's pools: all free RAM but 32 MB (newlib's heap is already
   * reserved), CDRAM and phycont. The installed vitaGL's return value is not
   * success: it is 1 when the resolution had to be clamped to the display's
   * maximum, 0 otherwise (vgl.o, vglInitWithCustomSizes.part.0), and it
   * initialises either way. */
  if (vglInitExtended(0, SCREEN_W, SCREEN_H, 32 << 20, SCE_GXM_MULTISAMPLE_NONE))
    vita_log("gpu: vitaGL clamped the resolution to the display's");
  s_vgl_up = 1;
  vglWaitVblankStart(GL_TRUE);
  if (enc_open() != 0)
    return -1;
  vita_log("gpu: vitaGL %s, %s; pools KB: RAM %u, VRAM %u, phycont %u",
           (const char *)glGetString(GL_VERSION), (const char *)glGetString(GL_RENDERER),
           (unsigned)(vglMemTotal(VGL_MEM_RAM) >> 10), (unsigned)(vglMemTotal(VGL_MEM_VRAM) >> 10),
           (unsigned)(vglMemTotal(VGL_MEM_PHYCONT) >> 10));
  shark_install_log_cb(shark_log);
  s_filter = g_vita_opts.tex_filter < 0 ? 0 : g_vita_opts.tex_filter > 2 ? 2 : g_vita_opts.tex_filter;
  s_persp = g_vita_opts.persp != 0;
  s_subpixel = g_vita_opts.subpixel != 0;
  s_cache = g_vita_opts.tex_cache != 0;
  s_vc = s_persp || s_subpixel;
  s_xmode = s_filter || s_vc || s_cache;
  s_lean = lean_for(s_xmode, s_vc);
  terrain_exact();
  s_vprog = s_lean ? s_vprog_l : s_vprog_x;
  t0 = now_us();
  sc_init();
  if (build_programs(&present_only) != 0)
    return -1;
  /* seconds on hardware: libshacccg compiles every program here, unless the
   * shader cache has it (#201) */
  vita_log("gpu: shaders compiled in %u ms: %d programs, %d from the shader cache (hit, %u ms), "
           "%d compiled (%s, %u ms) (#201)",
           (unsigned)((now_us() - t0) / 1000), s_sc.programs, s_sc.hits,
           (unsigned)(s_sc.hit_us / 1000), s_sc.programs - s_sc.hits,
           s_sc_on ? "cache miss" : "shader_cache=0", (unsigned)(s_sc.miss_us / 1000));
  if ((s_xmode || g_vita_opts.bench) && present_only) {
    vita_log("gpu: the shaders for tex_filter/persp/subpixel don't compile: drawing without them");
    s_xmode = s_filter = s_persp = s_subpixel = s_cache = s_vc = s_lean = 0;
    terrain_exact();
    s_vprog = s_vprog_x;
    g_vita_opts.bench = 0;
    if (build_programs(&present_only) != 0)
      return -1;
  }
  if (s_xmode) {
    /* projections recorded only for persp/subpixel; polygons marked for the
     * filter; nothing for tex_cache alone (D43) */
    psx_vcache_enable(s_vc ? 2 : s_filter ? 1 : 0);
    vita_log("gpu: tex_filter=%d persp=%d subpixel=%d tex_cache=%d (D39, D41)%s", s_filter, s_persp,
             s_subpixel, s_cache, s_lean ? "; 28-byte vertex (gpu_lean=1, D70)" : "");
  }
  if (g_terrain_gpu == 1) {
    if (present_only || !terrain_gl_init()) {
      vita_log("gpu: terrain_gpu=1: its programs don't build: off (#357)");
      psx_terrain_gpu(0);
    } else if (!g_terrain_exact) {
      vita_log("gpu: terrain_gpu=1 draws the terrain only with subpixel=1 and tex_filter=0 (#357)");
    }
  }
  s_vram_tex = new_tex(VW / 2, VH, NULL);
  s_rgb_tex = new_tex(4, 4, NULL);
  glGenBuffers(1, &s_vbo);
  glGenBuffers(1, &s_vbo_side);
  direct_mode();
  glDisable(GL_DEPTH_TEST);
  if (g_terrain_gpu) { /* #355; the test only on inside deferred_issue */
    glDepthFunc(GL_LEQUAL);
    glClearDepthf(1.0f);
  }
  glDisable(GL_CULL_FACE);
  glDisable(GL_STENCIL_TEST);
  enc_begin();
  bind_fbo(0);
  glViewport(0, 0, SCREEN_W, SCREEN_H);
  glClearColor(0, 0, 0, 1);
  glClear(GL_COLOR_BUFFER_BIT);
  vglSwapBuffers(GL_FALSE);
  s_swaps++;
  gs_forget(); /* D171 */
  enc_present();
  if (present_only) {
    vita_log("gpu: the GPU renderer's shaders don't compile: using the software renderer, "
             "shown through vitaGL (as gpu=0)");
    return 1;
  }
  vita_log("gpu: GPU renderer ready (gpu=1)");
  return 0;
}

/* targets over the display rect -> s_vram (screenshots, 24-bit display) */
void gl_sync_display(void) {
  batch_flush();
  const DISPENV *d = &g_gl_env.disp;
  int w = d->disp.w > 0 ? d->disp.w : 320, h = d->disp.h > 0 ? d->disp.h : 240;
  if (d->isrgb24)
    w = w * 3 / 2;
  pieces(d->disp.x, d->disp.y, w, h, sync_rect);
}

static int s_hd_shot; /* vblank of a pending 960x544 shot, 0 = none */

static void write_hd_shot(void) {
  char path[256];
  uint8_t *rgba = malloc(SCREEN_W * SCREEN_H * 4), *rgb = malloc(SCREEN_W * SCREEN_H * 3);
  int x, y;
  glReadPixels(0, 0, SCREEN_W, SCREEN_H, GL_RGBA, GL_UNSIGNED_BYTE, rgba);
  for (y = 0; y < SCREEN_H; y++) /* GL's row 0 is the bottom */
    for (x = 0; x < SCREEN_W; x++)
      memcpy(rgb + ((size_t)y * SCREEN_W + x) * 3,
             rgba + ((size_t)(SCREEN_H - 1 - y) * SCREEN_W + x) * 4, 3);
  snprintf(path, sizeof path, "%s/shots/shot-%d-hd.png", vita_data_dir(), s_hd_shot);
  if (host_png_write(path, rgb, SCREEN_W, SCREEN_H) == 0)
    vita_log("shot %s", path);
  free(rgba);
  free(rgb);
  s_hd_shot = 0;
}

/* Where the part of target t inside VRAM rect (x, y, w, h) goes in a
 * picture of pw x ph pixels that shows that rect: pos = pixels (x0, y0, x1,
 * y1, top row first), uv = the target's texture rect. When the picture has
 * the target's own scale (res=native, presentation frames) the part starts on
 * a whole pixel and gets one pixel per target pixel, so nothing is resampled
 * (when a rect starts above the drawn lines, as the 240-line display did
 * before D67: 8 lines down is 18.13 of the screen's 544). 0: t isn't inside
 * the rect. */
static int place(const Target *t, int x, int y, int w, int h, int pw, int ph, float pos[4],
                 float uv[4]) {
  int x0 = x > t->x ? x : t->x, y0 = y > t->y ? y : t->y;
  int x1 = x + w < t->x + t->w ? x + w : t->x + t->w;
  int y1 = y + h < t->y + t->h ? y + h : t->y + t->h;
  float kx = (float)pw / w, ky = (float)ph / h;
  float sx = (float)t->dpw / t->w, sy = (float)t->dph / t->h; /* as drawn (D75) */
  float tx0 = (x0 - t->x) * sx, tx1 = (x1 - t->x) * sx;
  float ty0 = (y0 - t->y) * sy, ty1 = (y1 - t->y) * sy;
  if (x0 >= x1 || y0 >= y1)
    return 0;
  pos[0] = (x0 - x) * kx, pos[2] = (x1 - x) * kx;
  pos[1] = (y0 - y) * ky, pos[3] = (y1 - y) * ky;
  if (kx - sx < 0.01f && sx - kx < 0.01f) {
    tx0 = floorf(tx0 + 0.5f);
    tx1 = x1 == t->x + t->w ? t->dpw : floorf(tx1 + 0.5f);
    pos[0] = floorf(pos[0] + 0.5f);
    pos[2] = pos[0] + (tx1 - tx0);
  }
  if (ky - sy < 0.01f && sy - ky < 0.01f) {
    ty0 = floorf(ty0 + 0.5f);
    ty1 = y1 == t->y + t->h ? t->dph : floorf(ty1 + 0.5f);
    pos[1] = floorf(pos[1] + 0.5f);
    pos[3] = pos[1] + (ty1 - ty0);
  }
  uv[0] = tx0 / t->pw, uv[2] = tx1 / t->pw;
  uv[1] = ty0 / t->ph, uv[3] = ty1 / t->ph;
  return 1;
}

/* ---- presentation frames (src/game/present.c: widescreen, 60 fps; D30) ---- */

/* PRESENT_SLOTS textures for present.c's queue, plus a staging one: a
 * presentation pass's picture is copied from the targets on the GPU (no
 * readback, no replay) and filed by swapping handles.
 * gpu_direct=1 (D69): a picture that is one target whole (Spyro's: the draw
 * area's 224 lines) isn't copied. Its slot only notes the target's texture
 * (s_psrc), and the present draws from that, while nothing has drawn into
 * the target since (pres_touch). The game draws into the other draw area
 * next, so at 30 fps the picture is shown from its target. When the game
 * clears that target whole for a later frame (the in-between frame's
 * target, cleared by the same tick's logic pass at 60 fps), the slot takes
 * the target's texture and the target the slot's, with no copy: the clear
 * covers all of it. Any other write copies the picture into the slot first,
 * as the capture did. */
#define STAGING PRESENT_SLOTS
static GLuint s_ptex[PRESENT_SLOTS + 1], s_pfbo[PRESENT_SLOTS + 1];
static int s_pcdram[PRESENT_SLOTS + 1]; /* tex_cdram of s_ptex */
static int s_pw, s_ph;
static struct {
  GLuint tex;     /* the target texture this slot's picture still is, 0: s_ptex holds it */
  int x, y, w, h; /* the VRAM rect captured */
  int dw, dh;     /* dynres (D75): the picture is the dw x dh texels at its
                     texture's origin; 0: all of it */
} s_psrc[PRESENT_SLOTS + 1];

static void pres_alloc(int w, int h) {
  int i, n = 0;
  if (s_pw == w && s_ph == h)
    return;
  memset(s_psrc, 0, sizeof s_psrc); /* the slots start over, as their textures do */
  s_npsrc = 0;
  for (i = 0; i <= PRESENT_SLOTS; i++) {
    if (s_ptex[i]) {
      glDeleteFramebuffers(1, &s_pfbo[i]);
      glDeleteTextures(1, &s_ptex[i]);
      gs_tex_deleted(s_ptex[i]);
    }
    s_ptex[i] = new_tex(w, h, NULL);
    s_pcdram[i] = tex_cdram(s_ptex[i]);
    n += s_pcdram[i] > 0;
    glGenFramebuffers(1, &s_pfbo[i]);
    glBindFramebuffer(GL_FRAMEBUFFER, s_pfbo[i]);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, s_ptex[i], 0);
    s_bound_fbo = s_pfbo[i];
    if (glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE)
      vita_log("gpu: presentation FBO %dx%d incomplete", w, h);
  }
  s_pw = w;
  s_ph = h;
  vita_log("gpu: presentation frames %dx%d (%d of %d in CDRAM)", w, h, n, PRESENT_SLOTS + 1);
}

/* The target that is VRAM rect (x, y, w, h) exactly, at the slots' size, or
 * NULL. Its quad then covers every pixel of a slot. */
static Target *whole_target(int x, int y, int w, int h) {
  int i;
  for (i = 0; i < s_ntargets; i++) {
    Target *t = &s_targets[i];
    if (t->x == x && t->y == y && t->w == w && t->h == h && t->pw == s_pw && t->ph == s_ph)
      return t;
  }
  return NULL;
}

/* VRAM rect (x, y, w, h) -> slot i: every target over it, at the targets'
 * resolution; black elsewhere (Spyro's border lines; no clear when one
 * target covers it all, D69). Inside an FBO the image's top is NDC -1, as in
 * copy_into(). */
static void pres_draw(int slot, int x, int y, int w, int h) {
  float ndc[4], src[4];
  const Target *wt = whole_target(x, y, w, h);
  int i, vw = s_pw, vh = s_ph;
  if (wt && wt->pm < 1000) { /* one target at a dynres scale: copied 1:1 at it (D75) */
    vw = wt->dpw;
    vh = wt->dph;
  }
  s_psrc[slot].dw = vw < s_pw || vh < s_ph ? vw : 0;
  s_psrc[slot].dh = vw < s_pw || vh < s_ph ? vh : 0;
  bind_fbo(s_pfbo[slot]);
  glViewport(0, 0, vw, vh);
  no_blend();
  if (!g_vita_opts.gpu_direct || !wt) {
    glClearColor(0, 0, 0, 1);
    glClear(GL_COLOR_BUFFER_BIT);
  }
  gs_use_program(s_prog[P_TEX].prog);
  for (i = 0; i < s_ntargets; i++) {
    const Target *t = &s_targets[i];
    float pos[4];
    if (!place(t, x, y, w, h, vw, vh, pos, src))
      continue;
    ndc[0] = pos[0] / vw * 2 - 1;
    ndc[2] = pos[2] / vw * 2 - 1;
    ndc[1] = pos[1] / vh * 2 - 1;
    ndc[3] = pos[3] / vh * 2 - 1;
    gs_active(1);
    gs_bind_tex(t->tex);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    gs_active(0);
    quad(ndc, src);
  }
  s_st.pres_copies++;
}

/* The VRAM rect a presentation pass just drew -> staging (gpu_direct: only
 * noted, when it's one target whole). */
void gl_pres_capture(int x, int y, int w, int h) {
  batch_flush();
  Target *t;
  int top = shown_top(h);
  y += top; /* the drawn lines only: the slots fill the screen */
  h -= 2 * top;
  if (!s_sx)
    set_scale();
  flush_pending();
  sample_scene();
  pres_alloc((int)(w * s_sx + 0.999f), (int)(h * s_sy + 0.999f));
  s_st.captures++;
  if (s_psrc[STAGING].tex) { /* staging is drawn or noted again */
    s_psrc[STAGING].tex = 0;
    s_npsrc--;
  }
  if (g_vita_opts.gpu_direct && (t = whole_target(x, y, w, h)) != NULL) {
    s_psrc[STAGING].tex = t->tex;
    s_psrc[STAGING].x = x, s_psrc[STAGING].y = y, s_psrc[STAGING].w = w, s_psrc[STAGING].h = h;
    s_psrc[STAGING].dw = t->pm < 1000 ? t->dpw : 0; /* D75 */
    s_psrc[STAGING].dh = t->pm < 1000 ? t->dph : 0;
    s_npsrc++;
    return;
  }
  pres_draw(STAGING, x, y, w, h);
}

void gl_pres_commit(int slot) {
  batch_flush();
  GLuint t = s_ptex[slot], f = s_pfbo[slot];
  int c = s_pcdram[slot];
  s_ptex[slot] = s_ptex[STAGING];
  s_pfbo[slot] = s_pfbo[STAGING];
  s_pcdram[slot] = s_pcdram[STAGING];
  s_ptex[STAGING] = t;
  s_pfbo[STAGING] = f;
  s_pcdram[STAGING] = c;
  {
    __typeof__(s_psrc[0]) s = s_psrc[slot];
    s_psrc[slot] = s_psrc[STAGING];
    s_psrc[STAGING] = s;
  }
}

/* Target t is about to be drawn into (whole: cleared whole): the slots
 * whose picture is still t get it (D69). The target is unchanged since
 * each was noted, so the copy is what the capture would have drawn. */
static void pres_touch(Target *t, int whole) {
  int i, last = -1;
  for (i = 0; i <= STAGING && s_psrc[i].tex != t->tex; i++)
    ;
  if (i > STAGING)
    return;
  batch_flush(); /* a slot shows this target: copied or handed over below */
  for (i = 0; i <= STAGING; i++) {
    if (s_psrc[i].tex != t->tex)
      continue;
    if (last >= 0) { /* two slots on one picture: all but one copied */
      s_psrc[last].tex = 0;
      s_npsrc--;
      pres_draw(last, s_psrc[last].x, s_psrc[last].y, s_psrc[last].w, s_psrc[last].h);
      s_st.pres_late++;
    }
    last = i;
  }
  if (last < 0)
    return;
  s_psrc[last].tex = 0;
  s_npsrc--;
  /* A target never gets a texture from slower memory than its own. One
   * remade while vitaGL still held the old textures (a save state, a
   * widescreen or resolution change) can be in main RAM: it gets CDRAM back
   * here, and the slots, sampled once a picture, keep the main RAM one. */
  if (whole && t->pw == s_pw && t->ph == s_ph && s_pcdram[last] >= t->cdram) {
    GLuint tex = t->tex, fbo = t->fbo;
    int c = t->cdram;
    t->tex = s_ptex[last];
    t->fbo = s_pfbo[last];
    t->cdram = s_pcdram[last];
    s_ptex[last] = tex;
    s_pfbo[last] = fbo;
    s_pcdram[last] = c;
    s_st.pres_handed++;
  } else {
    pres_draw(last, s_psrc[last].x, s_psrc[last].y, s_psrc[last].w, s_psrc[last].h);
    s_st.pres_late++;
  }
}

/* The options panel (menu.c), drawn 1:1 in the middle over the picture. */
static const uint8_t *s_ovl;
static int s_ovl_w, s_ovl_h, s_ovl_dirty;
static GLuint s_ovl_tex;

void gl_overlay(const uint8_t *rgb, int w, int h) {
  batch_flush();
  s_ovl = rgb;
  s_ovl_w = w;
  s_ovl_h = h;
  s_ovl_dirty = 1;
}

/* Widescreen switched (menu.c): every target drawn again at the new width.
 * Dropping a target first gives VRAM its pixels (drop_target). Save states
 * (D51) do this too, for VRAM as the PS1 has it (gpu_thread.c). */
void gl_rescale(void) {
  batch_flush();
  while (s_ntargets > 0)
    drop_target(0);
  s_cur = NULL; /* the next split finds its target again */
  s_sx = s_sy = 0;
  gs_forget(); /* the targets' textures are gone (D171) */
}

/* A save state was loaded: the caller overwrote s_vram, so it's newer than
 * the GPU's copy and the decoded atlas starts over; targets are made again
 * as the game draws. */
void gl_vram_loaded(void) {
  batch_flush();
  s_vram_dirty = 1;
  s_aflush = 1;
  if (g_terrain_gpu == 1)
    terrain_gl_vram(0, 0, VW, VH);
}

static void draw_overlay(void) {
  float ndc[4], src[4] = {0, 0, 1, 1};
  int x0 = (SCREEN_W - s_ovl_w) / 2, y0 = (SCREEN_H - s_ovl_h) / 2;
  if (!s_ovl)
    return;
  if (!s_ovl_tex)
    s_ovl_tex = new_tex(4, 4, NULL);
  gs_active(1);
  gs_bind_tex(s_ovl_tex);
  if (s_ovl_dirty) {
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGB, s_ovl_w, s_ovl_h, 0, GL_RGB, GL_UNSIGNED_BYTE, s_ovl);
    s_ovl_dirty = 0;
  }
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
  gs_active(0);
  bind_fbo(0);
  glViewport(0, 0, SCREEN_W, SCREEN_H);
  no_blend();
  gs_use_program(s_prog[P_TEX].prog);
  ndc[0] = (float)x0 / SCREEN_W * 2 - 1;
  ndc[2] = (float)(x0 + s_ovl_w) / SCREEN_W * 2 - 1;
  ndc[1] = 1 - (float)y0 / SCREEN_H * 2;
  ndc[3] = 1 - (float)(y0 + s_ovl_h) / SCREEN_H * 2;
  quad(ndc, src);
}

/* Presentation frame `slot` on the screen: full width when widescreen, else
 * 4:3 in the middle. GPU slots (gpu=1) or present.c's pixels (the software
 * rasterizer shown through vitaGL). Whether it's needed was decided on the
 * game thread (gpu_thread.c). */
static void present_slot(int slot, int wide) {
  int area_w = wide ? SCREEN_W : AREA43_W, lin = g_vita_opts.filter;
  int area_x = (SCREEN_W - area_w) / 2;
  float ndc[4], src[4] = {0, 0, 1, 1};
  bind_fbo(0);
  glViewport(0, 0, SCREEN_W, SCREEN_H);
  no_blend();
  if (!g_vita_opts.gpu_direct || area_w < SCREEN_W) { /* else the quad covers it all (D69) */
    glClearColor(0, 0, 0, 1);
    glClear(GL_COLOR_BUFFER_BIT);
  }
  gs_active(1);
  if (g_present_capture) {
    /* the picture's own texture, or the target it still is (D69) */
    gs_bind_tex(s_psrc[slot].tex ? s_psrc[slot].tex : s_ptex[slot]);
    if (s_psrc[slot].tex)
      s_st.pres_direct++;
    if (s_psrc[slot].dw) {
      /* drawn at a dynres scale (D75): its part of the texture, scaled up
       * with the GPU's bilinear filter, half a texel in from the part's
       * edges (the texels past them are older pictures') */
      src[0] = 0.5f / s_pw;
      src[1] = 0.5f / s_ph;
      src[2] = (s_psrc[slot].dw - 0.5f) / s_pw;
      src[3] = (s_psrc[slot].dh - 0.5f) / s_ph;
      lin = 1;
    }
  } else {
    const uint16_t *px = port_present_slot_pixels(slot);
    const int ph = port_present_slot_h(slot); /* 256 for PAL's display (D148) */
    static uint8_t rgb[PRESENT_W * PRESENT_H_MAX * 3];
    int i;
    for (i = 0; px && i < PRESENT_W * ph; i++) {
      int r = px[i] & 31, g = (px[i] >> 5) & 31, b = (px[i] >> 10) & 31;
      rgb[i * 3] = (uint8_t)(r << 3 | r >> 2);
      rgb[i * 3 + 1] = (uint8_t)(g << 3 | g >> 2);
      rgb[i * 3 + 2] = (uint8_t)(b << 3 | b >> 2);
    }
    gs_bind_tex(s_rgb_tex);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGB, PRESENT_W, ph, 0, GL_RGB, GL_UNSIGNED_BYTE, rgb);
    src[1] = (float)shown_top(ph) / ph;
    src[3] = 1 - src[1];
  }
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, lin ? GL_LINEAR : GL_NEAREST);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, lin ? GL_LINEAR : GL_NEAREST);
  gs_active(0);
  gs_use_program(s_prog[P_TEX].prog);
  ndc[0] = (float)area_x / SCREEN_W * 2 - 1;
  ndc[2] = (float)(area_x + area_w) / SCREEN_W * 2 - 1;
  ndc[1] = 1;
  ndc[3] = -1;
  quad(ndc, src);
}

/* The display rect 4:3 in the middle of the screen (g_gl_env's display). */
static void present_display(void) {
  const DISPENV *d = &g_gl_env.disp;
  int dw = d->disp.w > 0 ? d->disp.w : 320, dh = d->disp.h > 0 ? d->disp.h : 240;
  int area_w = AREA43_W, area_x = (SCREEN_W - area_w) / 2, i, lin;
  int top = shown_top(dh), sy = d->disp.y + top, sh = dh - 2 * top; /* lines shown */
  float ndc[4], src[4];
  flush_pending();
  bind_fbo(0);
  glViewport(0, 0, SCREEN_W, SCREEN_H);
  no_blend();
  glClearColor(0, 0, 0, 1);
  glClear(GL_COLOR_BUFFER_BIT);
  ndc[0] = (float)area_x / SCREEN_W * 2 - 1;
  ndc[2] = (float)(area_x + area_w) / SCREEN_W * 2 - 1;
  ndc[1] = 1;
  ndc[3] = -1;
  if (d->disp.w > 0 && !g_gl_env.disabled) {
    /* the boot logos (24-bit), and everything when the software
     * rasterizer draws: converted on the CPU (the game thread waits for
     * these, gpu_thread.c: host_display_rgb reads the live display) */
    if (d->isrgb24 || !g_vita_gpu) {
      int w, h;
      uint8_t *rgb;
      gl_sync_display();
      rgb = host_display_rgb(&w, &h);
      gs_active(1);
      gs_bind_tex(s_rgb_tex);
      glTexImage2D(GL_TEXTURE_2D, 0, GL_RGB, w, h, 0, GL_RGB, GL_UNSIGNED_BYTE, rgb);
      glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, g_vita_opts.filter ? GL_LINEAR : GL_NEAREST);
      glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, g_vita_opts.filter ? GL_LINEAR : GL_NEAREST);
      gs_active(0);
      free(rgb);
      gs_use_program(s_prog[P_TEX].prog);
      src[0] = 0;
      src[1] = (float)shown_top(h) / h;
      src[2] = 1;
      src[3] = 1 - src[1];
      quad(ndc, src);
    } else {
      upload_vram();
      gs_use_program(s_prog[P_VRAM15].prog);
      gs_active(0);
      gs_bind_tex(s_vram_tex);
      src[0] = (float)d->disp.x;
      src[1] = (float)sy;
      src[2] = (float)(d->disp.x + dw);
      src[3] = (float)(sy + sh);
      quad(ndc, src);
      /* then each target over the display, at its place */
      gs_use_program(s_prog[P_TEX].prog);
      for (i = 0; i < s_ntargets; i++) {
        const Target *t = &s_targets[i];
        float pos[4];
        if (!place(t, d->disp.x, sy, dw, sh, area_w, SCREEN_H, pos, src))
          continue;
        ndc[0] = (area_x + pos[0]) / SCREEN_W * 2 - 1;
        ndc[2] = (area_x + pos[2]) / SCREEN_W * 2 - 1;
        ndc[1] = 1 - pos[1] / SCREEN_H * 2;
        ndc[3] = 1 - pos[3] / SCREEN_H * 2;
        gs_active(1);
        gs_bind_tex(t->tex);
        lin = g_vita_opts.filter || t->pm < 1000; /* a dynres scale: bilinear (D75) */
        if (t->pm < 1000) { /* half a texel inside its part, as present_slot */
          src[0] = fmaxf(src[0], 0.5f / t->pw), src[2] = fminf(src[2], (t->dpw - 0.5f) / t->pw);
          src[1] = fmaxf(src[1], 0.5f / t->ph), src[3] = fminf(src[3], (t->dph - 0.5f) / t->ph);
        }
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, lin ? GL_LINEAR : GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, lin ? GL_LINEAR : GL_NEAREST);
        gs_active(0);
        quad(ndc, src);
      }
    }
  }
}

/* One picture on the screen and swapped: presentation frame `slot`
 * (widescreen, 60 fps; wide: drawn 16:9), or with slot -1 the display rect.
 * hd_shot: also a 960x544 PNG for that vblank (shot_hd=1). */
void gl_present(int slot, int wide, int hd_shot) {
  s_why = CUT_SHOWN + g_gl_show_why;
  batch_flush();
  s_why = CUT_OTHER;
  enc_begin();
  gprof_enter(PROF_PRESENT);
  dynres_picture(s_ovl != NULL); /* the scale the next frames' targets take (D75) */
  if (slot >= 0)
    present_slot(slot, wide);
  else
    present_display();
  draw_overlay();
  s_hd_shot = hd_shot;
  if (s_hd_shot)
    write_hd_shot();
  if (g_vita_opts.gpu_fill)
    fill_end();
  if (g_vita_opts.gpu_bench)
    bench_tick();
  s_st.presents++;
  gprof_leave();
  gprof_enter(PROF_WAIT);
  swap();
  gprof_leave();
}

/* bench= (D41) and the options menu (picture.c, D48): other picture
 * options from the next frame on. res as gpu_res (0 native, 1 the PS1's;
 * D85 removed 2-4); a change redraws every target. An option set whose
 * programs weren't built at start-up is compiled now, once (the Vita's
 * shader compiler takes a moment). Returns 0, or -1 if they don't compile:
 * the options stay as they were. */
int gl_set_options(int res, int filter, int persp, int subpixel, int cache) {
  batch_flush();
  static int failed[V_COUNT];
  static int failed_l[V_COUNT];
  int xmode = filter || persp || subpixel || cache, lean = lean_for(xmode, persp || subpixel);
  int v = variant_of(filter, cache, xmode), *fail = lean ? &failed_l[v] : &failed[v];
  Prog(*was)[P_T16 + 1] = s_vprog;
  s_vprog = lean ? s_vprog_l : s_vprog_x; /* the set build_variant fills */
  if (!s_vprog[v][P_UNTEX].prog || *fail) {
    uint64_t t0 = now_us();
    int progs0 = s_sc.programs, hits0 = s_sc.hits;
    if (*fail || build_variant(v)) {
      *fail = 1;
      s_vprog = was;
      vita_log("gpu: the programs for tex_filter=%d persp=%d subpixel=%d don't compile: "
               "options unchanged", filter, persp, subpixel);
      return -1;
    }
    vita_log("gpu: programs for tex_filter=%d persp=%d subpixel=%d tex_cache=%d compiled in %u ms "
             "(%d programs, %d from the shader cache; #201)",
             filter, persp, subpixel, cache, (unsigned)((now_us() - t0) / 1000),
             s_sc.programs - progs0, s_sc.hits - hits0);
  }
  s_filter = filter;
  s_persp = persp;
  s_subpixel = subpixel;
  s_cache = cache;
  s_vc = persp || subpixel;
  s_xmode = xmode;
  s_lean = lean;
  terrain_exact();
  gs_reset(); /* new programs, maybe compiled just now (D171) */
  memcpy(s_prog, s_vprog[v], sizeof s_vprog[0]);
  psx_vcache_enable(s_vc ? 2 : filter ? 1 : 0);
  direct_mode();
  if (res != g_vita_opts.gpu_res) {
    g_vita_opts.gpu_res = res;
    gl_rescale();
  }
  return 0;
}

void gl_report(int vblank) {
  static int last;
  if (g_vita_opts.gpu_parts && vblank > last) {
    const unsigned nv = (unsigned)(vblank - last);
    const unsigned gx = (unsigned)(__atomic_exchange_n(&g_gxm_scene_us, 0, __ATOMIC_RELAXED) / nv);
#define MSV(x) (unsigned)((x) / nv / 1000), (unsigned)((x) / nv % 1000 / 10)
    vita_log("gpu parts %d: per vblank ms: vertex buffers %u.%02u (expand %u.%02u), the draws' "
             "work before their batch %u.%02u, target logs %u.%02u, the batches' GL calls "
             "%u.%02u; in sceGxmBeginScene/EndScene %u.%02u (D99)",
             vblank, MSV(s_st.verts_us), MSV(s_st.expand_us), MSV(s_st.pre_us), MSV(s_st.log_us),
             MSV(s_st.issue_us), gx / 1000, gx % 1000 / 10);
    vita_log("gpu parts %d: per vblank ms: GR_DrawTriangles %u.%02u (the batches' GL calls in it "
             "%u.%02u), GR_ClearVRAM %u.%02u, GR_CopyVRAM %u.%02u, GR_ReadVRAM %u.%02u (each with "
             "the GL calls of the batch it sent first; D105)",
             vblank, MSV(s_st.draw_us), MSV(s_st.draw_issue_us), MSV(s_st.clear_us),
             MSV(s_st.copy_us), MSV(s_st.read_us));
    vita_log("gpu parts %d: per vblank ms: GR_ClearVRAM's parts: the batch it sent first "
             "%u.%02u, its VRAM rect %u.%02u, the uploads and copies it sent %u.%02u, target "
             "logs %u.%02u, presentation slots %u.%02u, binds %u.%02u, glClear %u.%02u; %u clears, "
             "%u K pixels, %u K left to the read-back (gpu_clear=%d, D111)",
             vblank, MSV(s_st.clr_flush_us), MSV(s_st.clr_soft_us), MSV(s_st.clr_pend_us),
             MSV(s_st.clr_log_us), MSV(s_st.clr_pres_us), MSV(s_st.clr_bind_us),
             MSV(s_st.clr_gl_us), s_st.clears, (unsigned)(s_st.clr_px >> 10),
             (unsigned)(s_st.clr_left >> 10), g_gpu_clear);
#undef MSV
  }
  last = vblank;
  if (g_nd_direct)
    vita_log("gpu %d: nd_direct=%d: %u vertex buffers drawn direct, %u of their triangles as the "
             "walk left them, %u converted here; %u buffers walked direct drawn another way; "
             "nd_direct=2's check: %u buffers, %llu vertices, %llu differ, %u triangles of "
             "another kind (D99)",
             vblank, g_nd_direct, s_dst.bufs, s_dst.tris, s_dst.conv, s_dst.other, s_dst.cbufs,
             (unsigned long long)s_dst.cverts, (unsigned long long)s_dst.cbad, s_dst.ctkind);
  memset(&s_dst, 0, sizeof s_dst);
  if (g_terrain_gpu) {
    PsxTerrainStats k;
    psx_terrain_stats_take(&k);
    vita_log("gpu %d: terrain_gpu=%d: %u lists keyed, %u not; triangles: %u opaque terrain, %u "
             "semi-transparent terrain, %u others; %u packets put in before the terrain, %u on "
             "the tie rule's other side; %u parts in two passes, %u runs, %u depth clears of "
             "their own, %u ranges (#355); lists cut after the GPU's ground: %u by a late frame shown, "
             "%u by one shown while idle, %u by another present, %u by a VRAM upload, %u by a full "
             "list of batches, %u by anything else; %u went on without the ground's depth; %u vblanks "
             "kept back until such a list's end (#404)",
             vblank, g_terrain_gpu, k.lists, k.plain, k.terrain, k.semi, k.other, k.before, k.ties,
             s_dst3.parts, s_dst3.runs, s_dst3.clears, s_dst3.ranges, s_cut[CUT_LATE], s_cut[CUT_IDLE],
             s_cut[CUT_SHOWN], s_cut[CUT_UPLOAD], s_cut[CUT_FULL], s_cut[CUT_OTHER],
             s_nodepth, g_gl_kept);
    s_nodepth = g_gl_kept = 0;
    memset(&s_dst3, 0, sizeof s_dst3);
    memset(s_cut, 0, sizeof s_cut);
  }
  if (g_terrain_gpu == 1) {
    char line[1024];
    int pres;
    for (pres = 0; pres < 2; pres++) {
      terrain_stats_line(pres, line, sizeof line);
      if (*line)
        vita_log("gpu %d: %s (#357)", vblank, line);
      psx_vc_notes_line(pres, line, sizeof line);
      if (*line)
        vita_log("gpu %d: %s (#357)", vblank, line);
    }
  }
  vita_log("gpu %d: %u draws, %u triangles, %u presents, %u VRAM uploads (%u.%02u ms), "
           "%u copies into targets (%u moves between them), %u readbacks (%u replayed; "
           "%u.%02u ms), %d targets at %dx%d; %u untextured subtract draws joined (D92)",
           vblank, s_st.draws, s_st.tris, s_st.presents, s_st.uploads,
           (unsigned)(s_st.upload_us / 1000), (unsigned)(s_st.upload_us % 1000 / 10),
           s_st.copies, s_st.moves, s_st.readbacks, s_st.replays,
           (unsigned)(s_st.readback_us / 1000), (unsigned)(s_st.readback_us % 1000 / 10),
           s_ntargets, s_ntargets ? s_targets[0].pw : 0, s_ntargets ? s_targets[0].ph : 0,
           s_st.sub_joins);
  if (s_st.longest_draw)
    vita_log("gpu %d: longest requested range %u vertices, %u splits at %d",
             vblank, s_st.longest_draw, s_st.draw_splits, VITA_DRAW_LIMIT);
  if (s_st.terrain_direct || s_st.terrain_retry || s_st.terrain_replays)
    vita_log("gpu %d: terrain readback mode %d, %u direct, %u retries, %u software packets in %u us",
             vblank, g_vita_opts.gpu_readback, s_st.terrain_direct, s_st.terrain_retry,
             s_st.terrain_replays, (unsigned)s_st.terrain_replay_us);
  if (s_st.captures) {
    int i, ram = 0;
    for (i = 0; i < s_ntargets; i++)
      ram += s_targets[i].cdram == 0;
    vita_log("gpu %d: %u presentation pictures; %u copies (%u before a later write), %u handed "
             "their target's texture, %u presents from a target; %u atlas decode passes; "
             "%d of %d targets in main RAM; vitaGL free KB: CDRAM %u, RAM %u (gpu_direct=%d, D69)",
             vblank, s_st.captures, s_st.pres_copies, s_st.pres_late, s_st.pres_handed,
             s_st.pres_direct, s_st.decodes, ram, s_ntargets,
             (unsigned)(vglMemFree(VGL_MEM_VRAM) >> 10), (unsigned)(vglMemFree(VGL_MEM_RAM) >> 10),
             g_vita_opts.gpu_direct);
  }
  if (s_sample.n)
    vita_log("gpu %d: timed frame %u.%02u ms, GPU tail after the CPU %u.%02u ms", vblank,
             s_sample.frame_us / 1000, s_sample.frame_us % 1000 / 10, s_sample.tail_us / 1000,
             s_sample.tail_us % 1000 / 10);
  if (g_vita_opts.gpu_time == 2) { /* measurement only (docs/fps-plan.md) */
    if (s_sample.n && s_sample.scene_us != -1u)
      vita_log("gpu %d: gpu_time=2: the timed frame's scene took the GPU %u.%02u ms after its "
               "last draw; capture and present are the tail above",
               vblank, s_sample.scene_us / 1000, s_sample.scene_us % 1000 / 10);
    vita_log("gpu %d: gpu_time=2: %u GL draw calls for %u game draws; vertex uploads %u KB in "
             "%u.%02u ms",
             vblank, s_st.gl_draws, s_st.draws, (unsigned)(s_st.vbo_bytes / 1024),
             (unsigned)(s_st.vbo_us / 1000), (unsigned)(s_st.vbo_us % 1000 / 10));
  }
  if (g_vita_opts.gpu_fused == 2) { /* sums, so windows add up (tools/vita/fused_ab_summary.py) */
    int m;
    char buf[256];
    int n = snprintf(buf, sizeof buf, "gpu fused ab %d:", vblank);
    for (m = 0; m < 2; m++)
      n += snprintf(buf + n, sizeof buf - n, " f%d %u/%u/%u/%u;", m, s_fab.bufs[m],
                    (unsigned)s_fab.vert_us[m], (unsigned)s_fab.issue_us[m], s_fab.gl[m]);
    vita_log("%s", buf);
    memset(s_fab.bufs, 0, sizeof s_fab.bufs);
    memset(s_fab.gl, 0, sizeof s_fab.gl);
    memset(s_fab.vert_us, 0, sizeof s_fab.vert_us);
    memset(s_fab.issue_us, 0, sizeof s_fab.issue_us);
  }
  if (g_vita_opts.gpu_fill)
    fill_report(vblank);
  if (g_vita_opts.gpu_bench) {
    int i;
    for (i = 0; i < GB_COUNT; i++)
      if (s_bench.n[i]) {
        unsigned us = (unsigned)(s_bench.scene_us[i] / s_bench.n[i]);
        vita_log("gpu %d: gpu_bench=1: %s: the GPU's scene %u.%02u ms a picture, %u pictures "
                 "timed",
                 vblank, k_bench_names[i], us / 1000, us % 1000 / 10, s_bench.n[i]);
      }
    memset(s_bench.scene_us, 0, sizeof s_bench.scene_us);
    memset(s_bench.n, 0, sizeof s_bench.n);
  }
  s_sample.n = 0;
  if (g_vita_opts.gpu_time)
    s_sample.state = 1;
  if (s_vc) {
    VCacheStats sum, win[2];
    const VCacheStats *c = &sum;
    unsigned f, k;
    psx_vcache_stats_take(win, &sum); /* since the last report (#181: no reset) */
    f = c->frames ? c->frames : 1;
    vita_log("vcache %d: %u frames; per frame %u projected (peak %u), %u invalid, %u ambiguous, "
             "%u unrecorded; %u polygons, %u%% with every vertex found, %u%% of vertices found; "
             "expand %u.%02u ms",
             vblank, c->frames, c->records / f, c->peak, c->invalid / f, c->ambiguous / f,
             c->full / f, c->polys / f, c->polys ? (unsigned)(100ull * c->persp / c->polys) : 0,
             c->verts ? (unsigned)(100ull * c->hits / c->verts) : 0,
             (unsigned)(s_st.expand_us / 1000), (unsigned)(s_st.expand_us % 1000 / 10));
    /* #178: the totals, finer than the line's percentages; projections the
     * GTE clamped (now drawn at their exact position), polygons drawn
     * affine because a vertex's key was invalid, and polygons with a
     * clamped vertex (of those, drawn with perspective) */
    vita_log("vcache %d clamps: %u polygons, %u with every vertex found (%u.%02u%%), %u vertices, "
             "%u found; %u projections clamped, %u invalid keys; %u polygons fell back on an invalid "
             "key; %u polygons with a clamped vertex, %u of them with every vertex found; "
             "vertices not found: %u no entry, %u invalid, %u ambiguous; %u polygons found whole "
             "with depths 4x apart; invalid projections: %u depth <= 0, %u not the GTE's answer",
             vblank, c->polys, c->persp,
             c->polys ? (unsigned)(10000ull * c->persp / c->polys / 100) : 0,
             c->polys ? (unsigned)(10000ull * c->persp / c->polys % 100) : 0, c->verts, c->hits,
             c->clamped, c->invalid, c->fallback, c->clamp_polys, c->clamp_persp, c->miss_none,
             c->miss_invalid, c->miss_ambiguous, c->spread, c->inv_depth, c->inv_key);
    /* the logic draw's frames and the presenter's apart (#158): found in
     * the other's entries, and vertices whose answer the renderer couldn't
     * be given (not in a vertex buffer the cache knows) */
    for (k = 0; k < 2; k++) {
      c = &win[k];
      f = c->frames ? c->frames : 1;
      vita_log("vcache %d %s: %u frames; per frame %u projected, %u polygons, %u%% with every "
               "vertex found, %u%% of vertices found, %u%% in the other's entries, %u%% lost",
               vblank, k == VC_LOGIC ? "logic" : "pres", c->frames, c->records / f, c->polys / f,
               c->polys ? (unsigned)(100ull * c->persp / c->polys) : 0,
               c->verts ? (unsigned)(100ull * c->hits / c->verts) : 0,
               c->verts ? (unsigned)(100ull * c->other / c->verts) : 0,
               c->verts ? (unsigned)(100ull * c->side_lost / c->verts) : 0);
    }
    /* where the cache's work ran since the last line (#162): the game
     * thread (with its walk: the logic draw, and the presenter inline) and
     * the presenter's thread; the work counters' vc.* are the first */
    {
      static unsigned last[2][4];
      unsigned d[2][4], t, i;
      for (t = 0; t < 2; t++)
        for (i = 0; i < 4; i++) {
          const unsigned v = (t ? g_vcache_pres_work : g_vcache_work)[i];
          d[t][i] = v - last[t][i];
          last[t][i] = v;
        }
      vita_log("vcache %d work: the game thread %u projected, %u polygons, %u vertices, %u not "
               "found; the presenter's thread %u projected, %u polygons, %u vertices, %u not found",
               vblank, d[0][0], d[0][1], d[0][2], d[0][3], d[1][0], d[1][1], d[1][2], d[1][3]);
    }
  }
  if (s_filter || s_cache) {
    vita_log("atlas %d: %u textured triangles looked up (%u in the map, the rest remembered), "
             "%u not in the atlas (from VRAM), %u blocks decoded; %u of %u blocks in use; "
             "expand %u.%02u ms%s",
             vblank, s_ast.blocks, s_ast.finds, s_ast.misses, s_ast.decoded, s_ast.used,
             AGRID * AGRID, (unsigned)(s_st.expand_us / 1000),
             (unsigned)(s_st.expand_us % 1000 / 10),
             g_vita_opts.gpu_fused && s_lean ? " (with the copy and collapse, gpu_fused=1, D92)"
                                             : "");
    if (g_vita_opts.gpu_opaque)
      vita_log("atlas %d: gpu_opaque=1: %u of those triangles drawn without discard", vblank,
               s_ast.plain);
    if (s_amode == 1 && (s_ast.cpu_cells || s_ast.waits)) {
      unsigned per = s_ast.cpu_cells ? (unsigned)(s_ast.cpu_us * 100 / s_ast.cpu_cells) : 0;
      vita_log("atlas %d: atlas_cpu=1: %u blocks decoded on the CPU in %u.%02u ms (%u.%02u us a "
               "block); %u waits for the GPU (%u.%02u ms)",
               vblank, s_ast.cpu_cells, (unsigned)(s_ast.cpu_us / 1000),
               (unsigned)(s_ast.cpu_us % 1000 / 10), per / 100, per % 100, s_ast.waits,
               (unsigned)(s_ast.wait_us / 1000), (unsigned)(s_ast.wait_us % 1000 / 10));
    }
    if (s_amode == 2 && s_ast.checked)
      vita_log("atlas %d: atlas_cpu=2: %u entries checked against the CPU's decode, %u differ "
               "(%u texels)",
               vblank, s_ast.checked, s_ast.bad_blocks, s_ast.bad_texels);
    s_ast.blocks = s_ast.misses = s_ast.decoded = s_ast.plain = s_ast.finds = 0;
    s_ast.cpu_cells = s_ast.waits = s_ast.checked = s_ast.bad_blocks = s_ast.bad_texels = 0;
    s_ast.cpu_us = s_ast.wait_us = 0;
  }
  dynres_report(vblank);
  memset(&s_st, 0, sizeof s_st);
}
