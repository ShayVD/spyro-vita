/* Software PS1 GPU behind PsyCross's GR_* interface for the headless linux32
 * host (docs/porting-plan.md §5). The OT walk (gpu_walk.c) turns OT primitives into
 * GrVertex triangles and "splits"; we rasterize them into a CPU 1024x512
 * 15-bit VRAM with PS1 rules: integer vertices, top-left fill (right and
 * bottom edges not drawn), affine UVs, 4/8/16 bpp + CLUT, texel*colour/128,
 * texel 0 transparent, semi-transparency on STP texels, draw-area clip.
 * Not modelled: mask bit, texture window, interlace, 2 MB VRAM pages. */
#include "host.h"

#include <assert.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "psx_gpu.h"
#include "psx_fill.h"
#include "psx_terrain.h"
#include <stdlib.h>

#define VW 1024
#define VH 512

static uint16_t s_vram[VW * VH];

uint16_t *host_vram(void) { return s_vram; }

TextureID g_whiteTexture = 1; /* untextured splits */
TextureID g_vramTexture = 2;  /* textured splits */
int g_cfg_bilinearFiltering = 0;

/* gpu_clear (D111): 0 ClearImage's pixels one at a time through the wrap, as
 * before; 1 or more, each row's run in one go (psx_fill_rect, the same
 * pixels). The host's --gpu-clear, the Vita's gpu_clear= (whose GL side,
 * gpu_gl.c, has 2 and 3 as well); not renamed in the Vita build, so both
 * rasterizers there read the one switch. */
int g_gpu_clear;

static const GrVertex *s_verts;
static int s_nverts;
static TextureID s_tex;
static TexFormat s_fmt;
static BlendMode s_blend;
static int s_clip_x0, s_clip_y0, s_clip_x1, s_clip_y1; /* inclusive */
static int s_org_x, s_org_y; /* VRAM position of vertex (0,0) */
static int s_ofs_x, s_ofs_y; /* ... of the GTE's (0,0) */

/* terrain_gpu=1 (#357): the depths, eight times the keys (psx_gpu.h; 0: none),
 * for the triangles that share a list with the terrain the GPU draws. The
 * terrain tests and writes, everything else tests. */
static uint16_t *s_depth;
static int s_depth_on;

/* The walk's draw_split passes &split.drawenv.clip, and PsxGpuSplit
 * (psx_gpu.h, PsyCross's GPUDrawSplit before D117) starts with
 * { DRAWENV drawenv; DISPENV dispenv; } (both packed), so the rect gives
 * us the env the split's vertices were built with. */
typedef struct {
  DRAWENV drawenv;
  DISPENV dispenv;
} SplitHead;

/* enable = drawenv.dfe. On screen, PsyX built vertices as
 * prim + ofs - disp.xy, so VRAM = vertex + disp.xy (= prim + ofs, as on a
 * PS1). Off screen it used the raw prim xy; the PS1 adds the draw offset. */
void GR_SetupClipMode(const RECT16 *rect, int enable) {
  const SplitHead *sp = (const SplitHead *)rect;
  if (enable) {
    s_org_x = sp->dispenv.disp.x;
    s_org_y = sp->dispenv.disp.y;
  } else {
    s_org_x = sp->drawenv.ofs[0];
    s_org_y = sp->drawenv.ofs[1];
  }
  s_ofs_x = sp->drawenv.ofs[0];
  s_ofs_y = sp->drawenv.ofs[1];
  s_clip_x0 = rect->x < 0 ? 0 : rect->x;
  s_clip_y0 = rect->y < 0 ? 0 : rect->y;
  s_clip_x1 = rect->x + rect->w - 1;
  s_clip_y1 = rect->y + rect->h - 1;
  if (s_clip_x1 > VW - 1)
    s_clip_x1 = VW - 1;
  if (s_clip_y1 > VH - 1)
    s_clip_y1 = VH - 1;
}

void GR_SetOffscreenState(const RECT16 *rect, int enable) {
  (void)rect;
  (void)enable; /* handled in GR_SetupClipMode */
}

void GR_SetTexture(TextureID texture, TexFormat texFormat) {
  s_tex = texture;
  s_fmt = texFormat;
}

void GR_SetBlendMode(BlendMode blendMode) { s_blend = blendMode; }
void GR_SetStencilMode(int drawPrim) { (void)drawPrim; }
void GR_SetOverrideTextureSize(int width, int height) {
  (void)width;
  (void)height;
}
void GR_PushDebugLabel(const char *label) { (void)label; }
void GR_PopDebugLabel(void) {}
void GR_UpdateVRAM(void) {}
void GR_ReadFramebufferDataToVRAM(void) {}

void GR_UpdateVertexBuffer(const GrVertex *vertices, int count) {
  s_verts = vertices;
  s_nverts = count;
  s_depth_on = 0;
#ifndef GR_SetupClipMode /* the headless host itself, not a renderer's replay */
  {
    static int asked;
    const char *const e = asked++ ? NULL : getenv("SPYRO_TERRAIN_GPU");
    if (e && *e) {
      host_log("gpu: terrain_gpu=%d", psx_terrain_gpu(atoi(e)));
      g_terrain_exact = 1;
    }
  }
#endif
}

/* ---- VRAM transfers (coordinates wrap like the PS1's) ---- */

void GR_ClearVRAM(int x, int y, int w, int h, unsigned char r, unsigned char g,
                  unsigned char b) {
  uint16_t c = (uint16_t)((r >> 3) | (g >> 3) << 5 | (b >> 3) << 10);
  int i, j;
  if (g_gpu_clear) {
    psx_fill_rect(s_vram, x, y, w, h, c);
    return;
  }
  for (i = 0; i < h; i++) {
    uint16_t *row = s_vram + ((y + i) & (VH - 1)) * VW;
    for (j = 0; j < w; j++)
      row[(x + j) & (VW - 1)] = c;
  }
}

/* PsyX's GL backend clears the window here; our window is VRAM. */
void GR_Clear(int x, int y, int w, int h, unsigned char r, unsigned char g,
              unsigned char b) {
  GR_ClearVRAM(x, y, w, h, r, g, b);
}

/* LoadImage (src = host data, stride w) or MoveImage (src = NULL, VRAM). */
void GR_CopyVRAM(unsigned short *src, int x, int y, int w, int h, int dst_x,
                 int dst_y) {
  int i, j;
  if (w <= 0 || h <= 0)
    return;
  if (!src) {
    static uint16_t tmp[VW * VH];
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
}

void GR_ReadVRAM(unsigned short *dst, int x, int y, int dst_w, int dst_h) {
  int i, j;
  for (i = 0; i < dst_h; i++) {
    const uint16_t *row = s_vram + ((y + i) & (VH - 1)) * VW;
    for (j = 0; j < dst_w; j++)
      *dst++ = row[(x + j) & (VW - 1)];
  }
}

/* ---- rasterizer ---- */

static const int k_dither[4][4] = {
    {-4, 0, -3, 1}, {2, -2, 3, -1}, {-3, 1, -4, 0}, {3, -1, 2, -2}};

static int floor_div(int a, int b) {
  int q = a / b;
  if ((a % b != 0) && ((a < 0) != (b < 0)))
    q--;
  return q;
}

static int ceil_div(int a, int b) { return -floor_div(-a, b); }

static uint16_t texel(int fmt, int bx, int by, int cx, int cy, int u, int v) {
  const uint16_t *row = s_vram + ((by + v) & (VH - 1)) * VW;
  const uint16_t *clut = s_vram + cy * VW;
  uint16_t w;
  switch (fmt) {
  case 0:
    w = row[(bx + (u >> 2)) & (VW - 1)];
    return clut[(cx + ((w >> ((u & 3) * 4)) & 0xF)) & (VW - 1)];
  case 1:
    w = row[(bx + (u >> 1)) & (VW - 1)];
    return clut[(cx + ((w >> ((u & 1) * 8)) & 0xFF)) & (VW - 1)];
  default:
    return row[(bx + u) & (VW - 1)];
  }
}

static inline int clamp8(int c) { return c < 0 ? 0 : c > 255 ? 255 : c; }

/* n * 65536 / area (area > 0), truncated, low 32 bits: what
 * (int32_t)((int64_t)n * 65536 / area) gives, but with 32-bit divisions
 * where they suffice (the Vita's Cortex-A9 divides in software, and a 64-bit
 * division costs several 32-bit ones). n = q * area + r with r of n's sign,
 * so n * 65536 / area = q * 65536 + r * 65536 / area exactly. */
static int32_t div16(int32_t n, int area) {
  int32_t q, r;
  if (area >= 32768)
    return (int32_t)((int64_t)n * 65536 / area);
  q = n / area;
  r = n % area;
  return (int32_t)((uint32_t)q * 65536u + (uint32_t)(r * 65536 / area));
}

/* 16.16 plane gradients of a over the triangle (x relative to vertex 0). */
static void gradients(int a0, int a1, int a2, int X1, int Y1, int X2, int Y2,
                      int area, int32_t *dx, int32_t *dy) {
  int d1 = a1 - a0, d2 = a2 - a0;
  *dx = div16(d1 * Y2 - d2 * Y1, area);
  *dy = div16(d2 * X1 - d1 * X2, area);
}

static void raster_tri(const GrVertex *v0, const GrVertex *v1,
                       const GrVertex *v2) {
  const GrVertex *v[3];
  int x[3], y[3], i, py;
  int ea[3], eb[3], ec[3], ebias[3];
  int area, ymin, ymax;
  int textured = s_tex == g_vramTexture;
  int dither = g_host_opts.dither && v0->dither;
  int fmt = 0, bx = 0, by = 0, cx = 0, cy = 0;
  const unsigned key = s_depth_on ? PSX_KEY_OF(v0) * 8 : 0;
  const int terrain = s_blend == BM_NONE && PSX_KEY_TERRAIN(v0);
  int32_t drdx, drdy, dgdx, dgdy, dbdx, dbdy, dudx, dudy, dvdx, dvdy;

  v[0] = v0;
  v[1] = v1;
  v[2] = v2;
  for (i = 0; i < 3; i++) {
    x[i] = v[i]->x + s_org_x;
    y[i] = v[i]->y + s_org_y;
  }
  /* The GPU skips polygons with an edge spanning >= 1024 x or >= 512 y. */
  for (i = 0; i < 3; i++) {
    int j = (i + 1) % 3;
    int dx = x[i] - x[j], dy = y[i] - y[j];
    if (dx >= 1024 || dx <= -1024 || dy >= 512 || dy <= -512)
      return;
  }
  area = (x[1] - x[0]) * (y[2] - y[0]) - (x[2] - x[0]) * (y[1] - y[0]);
  if (area == 0)
    return;
  if (area < 0) {
    const GrVertex *tv = v[1];
    int t;
    v[1] = v[2];
    v[2] = tv;
    t = x[1], x[1] = x[2], x[2] = t;
    t = y[1], y[1] = y[2], y[2] = t;
    area = -area;
  }

  /* E(p) = cross(b - a, p - a) >= 0 inside; on-edge pixels only for top or
   * left edges (inward normal pointing right, or down when horizontal). */
  for (i = 0; i < 3; i++) {
    int a = i, b = (i + 1) % 3;
    ea[i] = y[a] - y[b];
    eb[i] = x[b] - x[a];
    ec[i] = -ea[i] * x[a] - eb[i] * y[a];
    ebias[i] = (ea[i] > 0 || (ea[i] == 0 && eb[i] > 0)) ? 0 : 1;
  }

  ymin = y[0] < y[1] ? y[0] : y[1];
  ymin = y[2] < ymin ? y[2] : ymin;
  ymax = y[0] > y[1] ? y[0] : y[1];
  ymax = y[2] > ymax ? y[2] : ymax;
  if (ymin < s_clip_y0)
    ymin = s_clip_y0;
  if (ymax > s_clip_y1)
    ymax = s_clip_y1;
  if (ymin > ymax || s_clip_x0 > s_clip_x1)
    return;

  {
    int X1 = x[1] - x[0], Y1 = y[1] - y[0], X2 = x[2] - x[0], Y2 = y[2] - y[0];
    gradients(v[0]->r, v[1]->r, v[2]->r, X1, Y1, X2, Y2, area, &drdx, &drdy);
    gradients(v[0]->g, v[1]->g, v[2]->g, X1, Y1, X2, Y2, area, &dgdx, &dgdy);
    gradients(v[0]->b, v[1]->b, v[2]->b, X1, Y1, X2, Y2, area, &dbdx, &dbdy);
    gradients(v[0]->u, v[1]->u, v[2]->u, X1, Y1, X2, Y2, area, &dudx, &dudy);
    gradients(v[0]->v, v[1]->v, v[2]->v, X1, Y1, X2, Y2, area, &dvdx, &dvdy);
  }
  if (textured) {
    uint16_t page = (uint16_t)v[0]->page, clut = (uint16_t)v[0]->clut;
    fmt = (page >> 7) & 3;
    bx = (page & 0xF) * 64;
    by = ((page >> 4) & 1) * 256;
    cx = (clut & 0x3F) * 16;
    cy = (clut >> 6) & (VH - 1);
  }

  for (py = ymin; py <= ymax; py++) {
    int xl = s_clip_x0, xr = s_clip_x1, px;
    int32_t R, G, B, U, V;
    uint16_t *row;
    const int *drow = k_dither[py & 3];
    for (i = 0; i < 3; i++) {
      int k = ebias[i] - eb[i] * py - ec[i]; /* need ea*px >= k */
      if (ea[i] > 0) {
        int lo = ceil_div(k, ea[i]);
        if (lo > xl)
          xl = lo;
      } else if (ea[i] < 0) {
        int hi = floor_div(k, ea[i]);
        if (hi < xr)
          xr = hi;
      } else if (k > 0) {
        xr = xl - 1;
      }
    }
    if (xl > xr)
      continue;

    {
      int64_t ox = xl - x[0], oy = py - y[0];
#define START(a, dx, dy)                                                       \
  (int32_t)((int64_t)(a) * 65536 + 0x8000 + (dx) * ox + (dy) * oy)
      R = START(v[0]->r, drdx, drdy);
      G = START(v[0]->g, dgdx, dgdy);
      B = START(v[0]->b, dbdx, dbdy);
      U = START(v[0]->u, dudx, dudy);
      V = START(v[0]->v, dvdx, dvdy);
#undef START
    }

    row = s_vram + py * VW;
    for (px = xl; px <= xr; px++, R += drdx, G += dgdx, B += dbdx, U += dudx,
        V += dvdx) {
      int r = R >> 16, g = G >> 16, b = B >> 16;
      int semi = s_blend != BM_NONE;
      uint16_t out, stp = 0;
      if (s_depth_on && key < s_depth[py * VW + px])
        continue;
      if (textured) {
        uint16_t t = texel(fmt, bx, by, cx, cy, (U >> 16) & 0xFF,
                           (V >> 16) & 0xFF);
        if (t == 0)
          continue;
        stp = t & 0x8000;
        semi = semi && stp;
        r = ((t & 0x1F) << 3) * r >> 7;
        g = (((t >> 5) & 0x1F) << 3) * g >> 7;
        b = (((t >> 10) & 0x1F) << 3) * b >> 7;
      }
      if (dither) {
        int d = drow[px & 3];
        r += d, g += d, b += d;
      }
      r = clamp8(r) >> 3;
      g = clamp8(g) >> 3;
      b = clamp8(b) >> 3;
      if (semi) {
        uint16_t d = row[px];
        int br = d & 0x1F, bg = (d >> 5) & 0x1F, bb = (d >> 10) & 0x1F;
        switch (s_blend) {
        case BM_AVERAGE:
          r = (br + r) >> 1, g = (bg + g) >> 1, b = (bb + b) >> 1;
          break;
        case BM_ADD:
          r += br, g += bg, b += bb;
          break;
        case BM_SUBTRACT:
          r = br - r, g = bg - g, b = bb - b;
          break;
        default: /* BM_ADD_QUATER_SOURCE */
          r = br + (r >> 2), g = bg + (g >> 2), b = bb + (b >> 2);
          break;
        }
        r = r < 0 ? 0 : r > 31 ? 31 : r;
        g = g < 0 ? 0 : g > 31 ? 31 : g;
        b = b < 0 ? 0 : b > 31 ? 31 : b;
      }
      out = (uint16_t)(r | g << 5 | b << 10 | stp);
      row[px] = out;
      if (s_depth_on && terrain)
        s_depth[py * VW + px] = (uint16_t)key;
    }
  }
}

/* ---- terrain_gpu=1's own faces (#357) ---- */

/* One corner on the screen: sixteenths of a pixel, 1 / w, and what the
 * fragment stage gets, over w */
typedef struct {
  int32_t x, y;
  float key, iw, at[8]; /* a, b, u, v */
} SoftVert;

static void soft_vert(const TerrainVsOut *o, int flat, SoftVert *v) {
  const float iw = 1.0f / o->pos[3];
  int k;
  /* (65536: terrain_views' half size) on the GTE's whole pixel, as the CPU's
   * polygons beside it are here */
  v->x = (int32_t)floorf(o->pos[0] * iw * 65536.0f + 0.5f) * 16;
  v->y = (int32_t)floorf(o->pos[1] * iw * 65536.0f + 0.5f) * 16;
  v->key = (1.0f - o->pos[2] * iw) * 65536.0f * 8.0f;
  v->iw = iw;
  for (k = 0; k < 3; k++) {
    v->at[k] = (flat ? o->rgb[k] * 255.0f : o->a[k]) * iw;
    v->at[3 + k] = (flat ? 0.0f : o->b[k] * 255.0f) * iw;
  }
  v->at[6] = o->uv[0] * iw;
  v->at[7] = o->uv[1] * iw;
}

/* A texel of the near textures' atlas, from the PS1's VRAM (psx_terrain.h) */
static uint16_t near_texel(int u, int v) {
  const TerrainPlace *const o = &g_terrain_places[(v >> 6 & 7) * 8 + (u >> 6 & 7)];
  const TerrainTile t = terrain_tile(o->b.rec[(v >> 5 & 1) * 2 + (u >> 5 & 1)]);
  return texel(t.fmt, t.px, t.py, t.cx, t.cy, (t.u + (u & 31)) & 0xFF, (t.v + (v & 31)) & 0xFF);
}

/* t: its texture, atlas: the near texture's origin, both NULL for flat.
 * The pixel is sampled at its corner and a face's
 * right and bottom edges aren't drawn, as raster_tri's. */
static void soft_tri(const SoftVert *a, const SoftVert *b, const SoftVert *c, const TerrainTile *t,
                     const int *atlas, int two_sided) {
  int64_t area = (int64_t)(b->x - a->x) * (c->y - a->y) - (int64_t)(c->x - a->x) * (b->y - a->y);
  const SoftVert *v[3] = {a, b, c};
  int64_t ea[3], eb[3], at[3];
  int32_t x0, y0, x1, y1;
  const unsigned key = a->key > 65535.0f ? 65535 : a->key < 1.0f ? 1 : (unsigned)a->key;
  float inv;
  int i, px, py;
  if (area == 0 || (area < 0 && !two_sided)) /* (clockwise is positive: y runs down) */
    return;
  if (area < 0)
    v[1] = c, v[2] = b, area = -area;
#define LEAST(m) (a->m < b->m ? (a->m < c->m ? a->m : c->m) : b->m < c->m ? b->m : c->m)
#define MOST(m) (a->m > b->m ? (a->m > c->m ? a->m : c->m) : b->m > c->m ? b->m : c->m)
  x0 = (LEAST(x) + 15) >> 4, y0 = (LEAST(y) + 15) >> 4, x1 = MOST(x) >> 4, y1 = MOST(y) >> 4;
#undef LEAST
#undef MOST
  if (x0 < s_clip_x0) x0 = s_clip_x0;
  if (y0 < s_clip_y0) y0 = s_clip_y0;
  if (x1 > s_clip_x1) x1 = s_clip_x1;
  if (y1 > s_clip_y1) y1 = s_clip_y1;
  if (x0 > x1 || y0 > y1)
    return;
  inv = 1.0f / (float)area;
  for (i = 0; i < 3; i++) { /* edge i is across from corner i */
    const SoftVert *const p = v[(i + 1) % 3], *const q = v[(i + 2) % 3];
    ea[i] = p->y - q->y;
    eb[i] = q->x - p->x;
    at[i] = ea[i] * (x0 * 16 - p->x) + eb[i] * (y0 * 16 - p->y);
    if (!(ea[i] > 0 || (ea[i] == 0 && eb[i] > 0)))
      at[i]--;
    ea[i] *= 16, eb[i] *= 16;
  }
  for (py = y0; py <= y1; py++) {
    int64_t e0 = at[0], e1 = at[1], e2 = at[2];
    for (px = x0; px <= x1; px++, e0 += ea[0], e1 += ea[1], e2 += ea[2]) {
      const int pixel = py * VW + px;
      float w0, w1, w2, w;
      int k, out[3];
      if ((e0 | e1 | e2) < 0 || key < s_depth[pixel])
        continue;
      w0 = (float)e0 * inv, w1 = (float)e1 * inv, w2 = (float)e2 * inv;
      w = 1.0f / (w0 * v[0]->iw + w1 * v[1]->iw + w2 * v[2]->iw);
#define AT(k) ((w0 * v[0]->at[k] + w1 * v[1]->at[k] + w2 * v[2]->at[k]) * w)
      if (t || atlas) {
        const int tu = (int)(AT(6) + 0.002f), tv = (int)(AT(7) + 0.002f);
        const uint16_t c = atlas ? near_texel(tu + atlas[0], tv + atlas[1])
                                 : texel(t->fmt, t->px, t->py, t->cx, t->cy, (t->u + tu) & 0xFF, (t->v + tv) & 0xFF);
        for (k = 0; k < 3; k++)
          out[k] = (int)((float)((c >> (5 * k) & 31) << 3) * AT(k) + AT(3 + k));
      } else {
        for (k = 0; k < 3; k++)
          out[k] = (int)AT(k);
      }
#undef AT
      s_vram[pixel] = (uint16_t)(clamp8(out[0]) >> 3 | clamp8(out[1]) >> 3 << 5 | clamp8(out[2]) >> 3 << 10);
      s_depth[pixel] = (uint16_t)key;
    }
    for (i = 0; i < 3; i++)
      at[i] += eb[i];
  }
}

void gpu_soft_depth(int on) { s_depth_on = on && s_depth; }

/* The triangle's part in front of the eye, as a GPU cuts it: at least this far
 * away. Into o, 0, 3 or 4 corners */
#define SOFT_NEAR 1.0f
static int soft_clip(const TerrainVsOut v[3], TerrainVsOut o[4]) {
  int k, a, n = 0;
  for (k = 0; k < 3; k++) {
    const TerrainVsOut *const p = &v[k], *const q = &v[(k + 1) % 3];
    const int in = p->pos[3] >= SOFT_NEAR;
    if (in)
      o[n++] = *p;
    if (in != (q->pos[3] >= SOFT_NEAR)) {
      const float t = (SOFT_NEAR - p->pos[3]) / (q->pos[3] - p->pos[3]);
      TerrainVsOut *const m = &o[n++];
#define MIX(f, count)                                                          \
  for (a = 0; a < count; a++)                                                  \
    m->f[a] = p->f[a] + (q->f[a] - p->f[a]) * t
      *m = *p;
      MIX(pos, 4);
      MIX(a, 3);
      MIX(b, 3);
      MIX(rgb, 3);
      MIX(uv, 2);
#undef MIX
    }
  }
  return n;
}

static int soft_terrain(const TerrainPacket *p, TerrainRange cls[2][TERRAIN_DRAWS],
                        uint32_t top[2][TERRAIN_DRAWS]) {
  static uint16_t *idx;
  static uint32_t cap;
  const TerrainLevelMesh *const l = p->mesh;
  uint32_t i;
  TerrainView hp, lp;
  int d, y;
  if (!s_depth && !(s_depth = malloc(VW * VH * sizeof *s_depth)))
    return 0;
  if (cap < TERRAIN_INDICES(l)) {
    uint16_t *const n = realloc(idx, TERRAIN_INDICES(l) * sizeof *n);
    if (!n)
      return 0;
    idx = n, cap = TERRAIN_INDICES(l);
  }
  if (!terrain_indices(p, idx, cap, cls, top)) {
    __atomic_fetch_add(&g_terrain_stats.lost, 1, __ATOMIC_RELAXED);
    return 0;
  }
#ifndef GR_SetupClipMode
  /* Still build and validate the index list and report the draw. Only the
   * headless sweep test can opt out of rasterising unseen terrain (#372). */
  if (g_host_opts.sweep_needs_pixels && !g_host_opts.sweep_needs_pixels())
    return 1;
#endif
  for (y = s_clip_y0; y <= s_clip_y1; y++)
    memset(s_depth + y * VW, 0, VW * sizeof *s_depth);
  s_depth_on = 1;
  /* clip x = VRAM x / 65536, y the same way down */
  terrain_views(p, -(float)s_ofs_x, -(float)s_ofs_y, 65536.0f, -65536.0f, &hp, &lp);
  for (d = 0; d < 2 * TERRAIN_DRAWS; d++)
    for (i = 0; i < cls[d / TERRAIN_DRAWS][d % TERRAIN_DRAWS].count; i += 3) {
      const int moved = d / TERRAIN_DRAWS, k = d % TERRAIN_DRAWS;
      const uint16_t *const t = idx + cls[moved][k].first + i;
      const int flat = k >= TERRAIN_HP_FLAT && k != TERRAIN_HP_NEAR, sides = k == TERRAIN_HP_TEX_2S || k == TERRAIN_HP_FLAT_2S || k == TERRAIN_LP_2S;
      TerrainVsOut o[3], in[4];
      SoftVert v[4];
      TerrainTile tile;
      int n, corners, atlas[2];
      for (n = 0; n < 3; n++) {
        if (TERRAIN_CLASS_IS_LP(k))
          terrain_vs_lp(&lp, &terrain_lp(p, moved)[t[n]], &o[n]);
        else
          terrain_vs_hp(&hp, &terrain_hp(p, moved)[t[n]], &o[n]);
        if (o[n].keep != 1.0f)
          break;
      }
      if (n < 3)
        continue;
      /* The Vita and the host can put the same 64x64 block in different
       * atlas slots. Interpolate local coordinates so the slot offset
       * cannot change rounding across a texel boundary (#410). Restore
       * the offset only after converting the result to integer texels. */
      if (k == TERRAIN_HP_NEAR) {
        for (int axis = 0; axis < 2; axis++) {
          atlas[axis] = (int)o[0].uv[axis] & ~63;
          for (n = 0; n < 3; n++)
            o[n].uv[axis] -= atlas[axis];
        }
      }
      corners = soft_clip(o, in);
      for (n = 0; n < corners; n++)
        soft_vert(&in[n], flat, &v[n]);
      if (!flat && k != TERRAIN_HP_NEAR)
        tile = terrain_tile(p->tex[terrain_hp(p, moved)[t[0]].tile]);
      for (n = 2; n < corners; n++)
        soft_tri(&v[0], &v[n - 1], &v[n], flat || k == TERRAIN_HP_NEAR ? NULL : &tile,
                 k == TERRAIN_HP_NEAR ? atlas : NULL, sides);
    }
  return 1;
}

void gpu_soft_terrain(const TerrainPacket *p) {
  TerrainRange cls[2][TERRAIN_DRAWS];
  uint32_t top[2][TERRAIN_DRAWS];
  (void)soft_terrain(p, cls, top);
}

#ifndef GR_SetupClipMode
/* the headless host: it "has the mesh" as soon as it sees it */
static void draw_terrain(const GrVertex *v) {
  static uint32_t serial, lists;
  TerrainPacket *const p = terrain_packet(PSX_TERRAIN_ID(v));
  TerrainRange cls[2][TERRAIN_DRAWS];
  uint32_t top[2][TERRAIN_DRAWS];
  if (!p) {
    __atomic_fetch_add(&g_terrain_stats.lost, 1, __ATOMIC_RELAXED);
    return;
  }
  if (p->serial != serial) {
    serial = p->serial;
    terrain_mesh_taken(p->mesh, serial, terrain_pools() ? TERRAIN_READY : TERRAIN_FAILED);
    g_terrain_stats.uploads++;
  }
  terrain_marks(p);
  terrain_place(p, ++lists, NULL); /* (nothing reads a pool after its picture) */
  terrain_stats_of(p)->packets++;
  if (!(p->id & TERRAIN_ID_PRES) && g_terrain_stats.packets == 300) {
    char line[1024];
    int pres;
    for (pres = 0; pres < 2; pres++) {
      terrain_stats_line(pres, line, sizeof line);
      if (*line)
        host_log("%s", line);
      psx_vc_notes_line(pres, line, sizeof line);
      if (*line)
        host_log("%s", line);
    }
  }
  if (p->nhp + p->nlp && soft_terrain(p, cls, top))
    terrain_stats_draw(p, cls, top);
}
#endif

/* --tri-dump V: one log line per triangle drawn after vblank V (DrawOTag
 * runs between vblanks; the next shot or two shows that frame). */
static void dump_tri(const GrVertex *p) {
  int k;
  char buf[512], *o = buf;
  o += sprintf(o, "tri %s blend %d page %04x clut %04x org %d,%d",
               s_tex == g_vramTexture ? "tex" : "flat", (int)s_blend,
               (uint16_t)p[0].page, (uint16_t)p[0].clut, s_org_x, s_org_y);
  for (k = 0; k < 3; k++)
    o += sprintf(o, " | %d,%d uv %d,%d rgb %d,%d,%d", p[k].x, p[k].y, p[k].u,
                 p[k].v, p[k].r, p[k].g, p[k].b);
  host_log("%s", buf);
}

void GR_DrawTriangles(int start_vertex, int triangles) {
  int i;
  if (!s_verts || start_vertex < 0 || start_vertex + triangles * 3 > s_nverts)
    return;
#ifndef GR_SetupClipMode
  if (s_tex == PSX_TERRAIN_TEXTURE && triangles > 0) {
    draw_terrain(s_verts + start_vertex);
    return;
  }
#endif
  if (s_tex != g_vramTexture && s_tex != g_whiteTexture) {
    static int warned;
    if (!warned++)
      host_log("gpu: PsyX custom textures (DR_PSYX_TEX) are not drawn");
    return;
  }
  for (i = 0; i < triangles; i++) {
    const GrVertex *p = s_verts + start_vertex + i * 3;
    if (g_host_opts.tri_dump && host_vblank_count() == g_host_opts.tri_dump)
      dump_tri(p);
    raster_tri(&p[0], &p[1], &p[2]);
  }
}
