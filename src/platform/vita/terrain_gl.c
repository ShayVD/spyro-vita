/* terrain_gpu=1 on the Vita (#357, #358, docs/terrain-gpu.md): the level's
 * terrain from two vertex buffers, and the sectors the game moves from pools
 * of two more, one indexed draw per class of each. What to draw comes in
 * a packet (psx_terrain.h) from gpu_gl.c, which has the target bound and the
 * depth test and write on, and which forgets the GL state it knows of
 * afterwards. The PC's is src/platform/pc/terrain_gl.c; the shader is the
 * same text (psx_terrain.h). Written for this port: OpenPete's terrain.vert
 * and terrain.c (MIT, D306) were read, nothing is copied.
 *
 * The shaders have no division and no branch, and only the texture units 0
 * and 1 are used, for Vita3K's sake (gpu_gl.c's notes). Vita3K copies each
 * attribute of a draw from the buffer's start to its highest index: what a
 * picture's draws make it copy is counted (`copies`, 5b of the document). */
#include "vita.h"

#include <math.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <psp2/kernel/sysmem.h>
#include <vitaGL.h>

#include "../common/psx_terrain.h"

/* gpu_gl.c: a program with the terrain's attributes, through its compiler and
 * its shader cache; 0: it doesn't build */
unsigned gl_terrain_link(const char *const *vs, int nvs, const char *fs, const char *what);

int g_terrain_check; /* 1 checks vertices, 2 marks tile escapes, 3 clamps */

enum { P_HP, P_HP_FLAT, P_LP, PROGS };
typedef struct {
  GLuint prog;
  GLint u[5];
} Prog;
static Prog s_prog[PROGS];
static GLuint s_vbo[2]; /* 0 HP, 1 LP */
static GLuint s_pool[TERRAIN_POOLS][2];
static uint32_t s_serial;        /* the mesh in the buffers */
static int s_failed;
static uint16_t *s_idx;   /* room for the level's indices */
static uint32_t s_swaps;  /* pictures shown, at the last packet */
static TerrainTiles s_tiles;
/* The textures as the CPU has them, and four atlases to draw from in turn.
 * An atlas is written only when the last picture drawn from it is
 * TERRAIN_FENCE swaps old, and then only the tiles that changed since it was
 * last written. */
enum { ATLASES = 4, ATLAS_BYTES = TERRAIN_ATLAS_W * TERRAIN_ATLAS_H * 4 };
static uint8_t *s_px;
static struct {
  GLuint tex;
  uint8_t *mem; /* its texels, where the CPU writes them; NULL: whole uploads (atlas_cpu=0) */
  SceUID wb;    /* in cached memory: its block, written back after each row */
  uint32_t ver[TERRAIN_TILES], used;
  int drawn;
} s_atlas[ATLASES];
static int s_at; /* the one drawn from now */
/* The near faces' textures (#359): one atlas of 64 places. The CPU writes a
 * place that no picture on its way reads (TerrainPlace). */
enum { NEAR_BYTES = TERRAIN_NEAR_W * TERRAIN_NEAR_H * 4 };
static struct {
  GLuint tex;
  uint8_t *mem, *px; /* its texels; or (whole uploads) what they are made from */
  SceUID wb;
} s_near;

static const char *const k_uniform[5] = {"u_cam", "u_rx", "u_ry", "u_rw", "u_lim"};
static const char k_vs_hp[] = TERRAIN_VS_HP, k_vs_lp[] = TERRAIN_VS_LP;
static const char k_fs_tex[] = TERRAIN_FS_TEX, k_fs_flat[] = TERRAIN_FS_FLAT;

static void uniforms_of(Prog *p) {
  int i;
  for (i = 0; i < 5; i++)
    p->u[i] = glGetUniformLocation(p->prog, k_uniform[i]);
}

int terrain_gl_init(void) {
  static const char *const what[PROGS] = {"terrain", "terrain, flat", "terrain, low-poly"};
  const int probe = g_terrain_check == 2 || g_terrain_check == 3;
  int k;
  if (probe)
    vita_log("gpu: terrain tile probe: %s", g_terrain_check == 2 ? "mark" : "clamp");
  for (k = 0; k < PROGS; k++) {
    const char *vs[2] = {k == P_HP_FLAT ? "#define FLAT 1\n" : "", k == P_LP ? k_vs_lp : k_vs_hp};
    const char *fs = k == P_HP ? k_fs_tex : k_fs_flat;
    if (probe && k == P_HP) {
      vs[0] = "#define TILE_PROBE 1\n";
      fs = g_terrain_check == 2 ? "#define TILE_PROBE 1\n#define TILE_MARK 1\n" TERRAIN_FS_TEX
                                : "#define TILE_PROBE 1\n" TERRAIN_FS_TEX;
    }
    s_prog[k].prog = gl_terrain_link(vs, 2, fs, what[k]);
    if (!s_prog[k].prog)
      return 0;
    uniforms_of(&s_prog[k]);
  }
  return 1;
}

static void upload_lp(const TerrainLevelMesh *l) {
  glBindBuffer(GL_ARRAY_BUFFER, s_vbo[1]);
  glBufferData(GL_ARRAY_BUFFER, (GLsizeiptr)(l->n.lp_verts * sizeof *l->m.lp), l->m.lp, GL_STATIC_DRAW);
}

/* Is there room for this much? Asked for and given back: Vita3K says 0 is
 * free whatever is (D69), and glBufferData copies to address 0 when it finds
 * no room */
static int room(size_t bytes) {
  void *p = vglAlloc(bytes, VGL_MEM_VRAM);
  if (!p)
    p = vglAlloc(bytes, VGL_MEM_RAM);
  if (p)
    vglFree(p);
  return p != NULL;
}

/* New memory for pool k's buffers. vitaGL keeps what they had until four more
 * swaps have gone by. The pointers stay good until the next glBufferData;
 * they are never given back (glUnmapBuffer would forget which frame last read
 * the buffer, and free it under that frame). */
static int pool_memory(int k) {
  TerrainPool *const o = &g_terrain_pool[k];
  glBindBuffer(GL_ARRAY_BUFFER, s_pool[k][0]);
  glBufferData(GL_ARRAY_BUFFER, TERRAIN_POOL_HP * sizeof *o->hp, NULL, GL_STATIC_DRAW);
  o->hp = glMapBufferRange(GL_ARRAY_BUFFER, 0, TERRAIN_POOL_HP * sizeof *o->hp, GL_MAP_WRITE_BIT);
  glBindBuffer(GL_ARRAY_BUFFER, s_pool[k][1]);
  glBufferData(GL_ARRAY_BUFFER, TERRAIN_POOL_LP * sizeof *o->lp, NULL, GL_STATIC_DRAW);
  o->lp = glMapBufferRange(GL_ARRAY_BUFFER, 0, TERRAIN_POOL_LP * sizeof *o->lp, GL_MAP_WRITE_BIT);
  return o->hp && o->lp;
}

static int s_touched; /* pool_busy used GL */
/* A pool that comes round while a picture on its way may read it: other
 * memory, or without room for that the picture is waited for */
static void pool_busy(int k) {
  s_touched = 1;
  if (room(TERRAIN_POOL_HP * sizeof(TerrainHpVertex) + TERRAIN_POOL_LP * sizeof(TerrainLpVertex) + (64 << 10)))
    pool_memory(k);
  else
    glFinish();
}
static const TerrainPoolOps k_pool_ops = {NULL, pool_busy};

/* Where the CPU writes the bound atlas's texels (as gpu_gl.c's atlas_memory,
 * D79), or NULL when they aren't plain RGBA8 rows. *wb: the block to write
 * back, if they are in cached memory */
static uint8_t *atlas_memory(int width, SceUID *wb) {
  const SceGxmTexture *const t = vglGetGxmTexture(GL_TEXTURE_2D);
  uint8_t *const mem = vglGetTexDataPointer(GL_TEXTURE_2D);
  SceKernelMemBlockInfo info = {.size = sizeof info};
  *wb = 0;
  if (!g_vita_opts.atlas_cpu || !t || !mem || sceGxmTextureGetFormat(t) != SCE_GXM_TEXTURE_FORMAT_U8U8U8U8_ABGR ||
      sceGxmTextureGetWidth(t) != (unsigned)width || sceGxmTextureGetType(t) != SCE_GXM_TEXTURE_LINEAR)
    return NULL;
  if (sceKernelGetMemBlockInfoByAddr(mem, &info) < 0 || (info.type & 0xF000) != 0x8000)
    *wb = sceKernelFindMemBlockByAddr(mem, 0);
  return *wb >= 0 ? mem : NULL;
}

/* All of s_px into atlas k's texture, in fresh storage: draws on their way
 * keep the old one (as gpu_gl.c's upload_vram) */
static void atlas_whole(int k) {
  glBindTexture(GL_TEXTURE_2D, s_atlas[k].tex);
  glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, TERRAIN_ATLAS_W, TERRAIN_ATLAS_H, 0, GL_RGBA, GL_UNSIGNED_BYTE, s_px);
  s_atlas[k].mem = atlas_memory(TERRAIN_ATLAS_W, &s_atlas[k].wb);
  memcpy(s_atlas[k].ver, s_tiles.ver, sizeof s_atlas[k].ver);
}

static void nearest(void) {
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
}

/* (glTexImage2D with no pixels leaves what was in the memory: nothing draws a
 * place before it is written) */
static void near_whole(void) {
  glBindTexture(GL_TEXTURE_2D, s_near.tex);
  glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, TERRAIN_NEAR_W, TERRAIN_NEAR_H, 0, GL_RGBA, GL_UNSIGNED_BYTE, s_near.px);
}

/* The pools and the atlases: once, with the first mesh, and kept */
static int once(void) {
  static int ready;
  int k;
  if (ready)
    return 1;
  if (s_px || !(s_px = calloc(ATLAS_BYTES, 1)))
    return 0; /* no room for them all, now or with an earlier mesh: no level's are drawn (#404) */
  glActiveTexture(GL_TEXTURE1);
  for (k = 0; k < ATLASES; k++) {
    glGenTextures(1, &s_atlas[k].tex);
    glBindTexture(GL_TEXTURE_2D, s_atlas[k].tex);
    nearest();
    if (k == 0 || g_vita_opts.atlas_cpu) /* (whole uploads need the one) */
      atlas_whole(k);
  }
  glGenTextures(1, &s_near.tex);
  glBindTexture(GL_TEXTURE_2D, s_near.tex);
  nearest();
  near_whole();
  s_near.mem = atlas_memory(TERRAIN_NEAR_W, &s_near.wb);
  if (!s_near.mem && !(s_near.px = calloc(NEAR_BYTES, 1)))
    return 0;
  for (k = 0; k < TERRAIN_POOLS; k++) {
    glGenBuffers(2, s_pool[k]);
    if (!pool_memory(k))
      return 0;
  }
  vita_log("gpu: terrain: %d pools of %u KB for moving sectors and near faces, %d texture atlases of %u KB, one of %u KB for near "
           "textures, %s (#358, #359)", TERRAIN_POOLS,
           (unsigned)((TERRAIN_POOL_HP * sizeof(TerrainHpVertex) + TERRAIN_POOL_LP * sizeof(TerrainLpVertex)) >> 10),
           s_atlas[0].mem ? ATLASES : 1, (unsigned)(ATLAS_BYTES >> 10), (unsigned)(NEAR_BYTES >> 10),
           s_atlas[0].mem ? "written tile by tile" : "whole uploads");
  return ready = 1;
}

/* The mesh into the buffers, in place of the one there. 0: no room, and what
 * was there is gone */
static int upload(const TerrainLevelMesh *l) {
  const size_t hp = l->n.hp_verts * sizeof *l->m.hp, lp = l->n.lp_verts * sizeof *l->m.lp;
  enum { SPARE = 4 << 20 }; /* left free: the targets' and the frames' own */
  const size_t own = s_px ? 0
                          : ATLASES * ATLAS_BYTES + NEAR_BYTES + TERRAIN_POOLS * (TERRAIN_POOL_HP * sizeof(TerrainHpVertex) +
                                                                     TERRAIN_POOL_LP * sizeof(TerrainLpVertex));
  int fits;
  if (s_vbo[0])
    glDeleteBuffers(2, s_vbo); /* freed with their level */
  s_vbo[0] = s_vbo[1] = 0;
  free(s_idx);
  s_idx = NULL;
  fits = room(hp + lp + own + SPARE);
  vita_log("gpu: terrain mesh %u: %u KB of vertices, %u of indices, %u textures; free: VRAM %u KB, RAM %u KB; %s (#357)",
           (unsigned)l->serial, (unsigned)((hp + lp) >> 10), (unsigned)(l->n.indices * 2 >> 10), (unsigned)l->tiles,
           (unsigned)(vglMemFree(VGL_MEM_VRAM) >> 10), (unsigned)(vglMemFree(VGL_MEM_RAM) >> 10),
           fits ? "room" : "no room");
  if (!fits)
    return 0;
  if (!(s_idx = malloc(TERRAIN_INDICES(l) * sizeof *s_idx)))
    return 0;
  while (glGetError() != GL_NO_ERROR)
    ;
  if (!once())
    return 0;
  glGenBuffers(2, s_vbo);
  glBindBuffer(GL_ARRAY_BUFFER, s_vbo[0]);
  glBufferData(GL_ARRAY_BUFFER, (GLsizeiptr)hp, l->m.hp, GL_STATIC_DRAW);
  upload_lp(l);
  terrain_tiles_new(&s_tiles, l);
  g_terrain_stats.uploads++;
  return glGetError() == GL_NO_ERROR;
}

void terrain_gl_vram(int x, int y, int w, int h) {
  terrain_tiles_vram(&s_tiles, x, y, w, h);
  terrain_places_vram(x, y, w, h);
}

static uint32_t atlas_at(uint32_t tile, int row) {
  return ((tile / 16 * 32 + (uint32_t)row) * TERRAIN_ATLAS_W + tile % 16 * 32) * 4;
}

/* The packet's textures, bound. The ones that changed are decoded once, and
 * go into the next atlas with whatever it missed. */
static void tiles(const TerrainPacket *p, const uint16_t *vram) {
  TerrainStats *const st = terrain_stats_of(p);
  const uint32_t n = terrain_tiles_packet(&s_tiles, p);
  uint32_t k;
  int y;
  glActiveTexture(GL_TEXTURE1);
  for (k = 0; n && k < s_tiles.n; k++)
    if (s_tiles.dirty[k]) {
      terrain_tile_decode(s_tiles.rec[k], vram, s_px + atlas_at(k, 0), TERRAIN_ATLAS_W * 4);
      s_tiles.dirty[k] = 0;
      st->tiles++;
    }
  if (n && !s_atlas[s_at].mem) {
    atlas_whole(s_at);
    st->tile_bytes += ATLAS_BYTES;
  } else if (n) {
    s_at = (s_at + 1) % ATLASES;
    if (!s_atlas[s_at].mem || (s_atlas[s_at].drawn && s_swaps - s_atlas[s_at].used < TERRAIN_FENCE)) {
      if (!room(ATLAS_BYTES + (64 << 10)))
        glFinish();
      atlas_whole(s_at);
      st->busy++;
      st->tile_bytes += ATLAS_BYTES;
    }
    for (k = 0; k < s_tiles.n; k++) {
      if (s_atlas[s_at].ver[k] == s_tiles.ver[k])
        continue;
      s_atlas[s_at].ver[k] = s_tiles.ver[k];
      for (y = 0; y < 32; y++) {
        uint8_t *const to = s_atlas[s_at].mem + atlas_at(k, y);
        memcpy(to, s_px + atlas_at(k, y), 32 * 4);
        if (s_atlas[s_at].wb)
          sceKernelSyncVMDomain(s_atlas[s_at].wb, to, 32 * 4);
      }
      st->tile_bytes += 32 * 32 * 4;
    }
  }
  glBindTexture(GL_TEXTURE_2D, s_atlas[s_at].tex);
  s_atlas[s_at].used = s_swaps;
  s_atlas[s_at].drawn = 1;
}

/* The places the packet's near textures were given, decoded into them */
static void near_tiles(const TerrainPacket *p, const uint16_t *vram) {
  static uint8_t px[64 * 64 * 4];
  TerrainStats *const st = terrain_stats_of(p);
  int k, y, whole = 0;
  for (k = 0; k < TERRAIN_PLACES; k++) {
    uint8_t *to = s_near.mem ? s_near.mem : s_near.px;
    if (!g_terrain_places[k].dirty)
      continue;
    g_terrain_places[k].dirty = 0;
    st->tiles++;
    to += (k / 8 * 64 * TERRAIN_NEAR_W + k % 8 * 64) * 4;
    terrain_place_decode(k, vram, px, 64 * 4);
    for (y = 0; y < 64; y++, to += TERRAIN_NEAR_W * 4) {
      memcpy(to, px + y * 64 * 4, 64 * 4);
      if (s_near.mem && s_near.wb)
        sceKernelSyncVMDomain(s_near.wb, to, 64 * 4);
    }
    whole = !s_near.mem;
    st->tile_bytes += sizeof px;
  }
  if (whole) {
    glActiveTexture(GL_TEXTURE1);
    near_whole();
    st->tile_bytes += NEAR_BYTES;
  }
}

static void use(const Prog *p, const TerrainView *v, int lp) {
  float u[5][4];
  int k;
  terrain_uniforms(v, lp, u);
  glUseProgram(p->prog);
  for (k = 0; k < 5; k++)
    if (p->u[k] >= 0)
      glUniform4f(p->u[k], u[k][0], u[k][1], u[k][2], u[k][3]);
}

/* the vertices' attributes, 0 to 5 */
static void attribs(GLuint vbo, int lp) {
  int i;
  glBindBuffer(GL_ARRAY_BUFFER, vbo);
  for (i = 0; i < TERRAIN_ATTRIBS; i++)
    glEnableVertexAttribArray(i);
#define AT(i, n, type, norm, V, f)                                                                                     \
  glVertexAttribPointer(i, n, type, norm, sizeof(V), (const void *)offsetof(V, f))
  if (lp) {
    AT(TERRAIN_A_POS, 3, GL_FLOAT, GL_FALSE, TerrainLpVertex, pos);
    AT(TERRAIN_A_CENTRE, 3, GL_SHORT, GL_FALSE, TerrainLpVertex, centre);
    AT(TERRAIN_A_NEAR, 4, GL_UNSIGNED_BYTE, GL_TRUE, TerrainLpVertex, c);
    AT(TERRAIN_A_TILE, 2, GL_UNSIGNED_BYTE, GL_FALSE, TerrainLpVertex, near_bias);
    AT(TERRAIN_A_FAR, 3, GL_SHORT, GL_FALSE, TerrainLpVertex, other[0]);
    AT(TERRAIN_A_UV, 3, GL_SHORT, GL_FALSE, TerrainLpVertex, other[1]);
  } else {
    AT(TERRAIN_A_POS, 3, GL_FLOAT, GL_FALSE, TerrainHpVertex, pos);
    AT(TERRAIN_A_CENTRE, 3, GL_SHORT, GL_FALSE, TerrainHpVertex, centre);
    AT(TERRAIN_A_NEAR, 4, GL_UNSIGNED_BYTE, GL_TRUE, TerrainHpVertex, near_c);
    AT(TERRAIN_A_TILE, 2, GL_UNSIGNED_BYTE, GL_FALSE, TerrainHpVertex, tile);
    AT(TERRAIN_A_FAR, 4, GL_UNSIGNED_BYTE, GL_TRUE, TerrainHpVertex, far_c);
    AT(TERRAIN_A_UV, 2, GL_UNSIGNED_SHORT, GL_FALSE, TerrainHpVertex, uv);
  }
#undef AT
}

/* ---- terrain_check=1: every vertex of the level through the shader and
 * through the C stage (terrain_mesh.c), and what differs ----
 *
 * The vertex shader's own text, with its position kept back and one of its
 * outputs written into a pixel per vertex, 24 bits of it. An output a time,
 * each vertex three times, as a triangle over its pixel's centre alone;
 * a fixed place on the scale, so 1/64 of a clip unit (under 0.01 pixel at
 * the depths the GPU draws), 1/4 of a depth unit, 1/2^22 of a colour.
 * For the console: Vita3K gives back zeros for whatever the GPU drew (D35), and the
 * check then says that nothing came back. */

enum { CW = 256, CH = 128 };

static GLuint check_prog(int kind, GLint *pick, GLint *scale) {
  static const char tail[] =
      "  v_pix = vec4(0.0, 0.0, 0.0, 1.0);\n"
      "  float qe = (dot(qpos, u_p0) + dot(vec3(v_a), u_p1.xyz)%s) * u_enc.x + 0.5;\n"
      "  float q0 = floor(qe * 256.0);\n"
      "  qe = qe * 256.0 - q0;\n"
      "  float q1 = floor(qe * 256.0);\n"
      "  float q2 = floor((qe * 256.0 - q1) * 256.0);\n"
      "  v_pix = vec4(q0, q1, q2, 255.0) * (1.0 / 255.0);\n"
      "  gl_Position = vec4(a_at, 0.0, 1.0);\n"
      "}\n";
  static const char head[] = "attribute vec2 a_at;\nuniform vec4 u_p0;\nuniform vec4 u_p1;\nuniform vec4 u_p2;\n"
                             "uniform vec4 u_enc;\nvarying vec4 v_pix;\n";
  static const char fs[] = "varying vec4 v_pix;\nvoid main() {\n  gl_FragColor = v_pix;\n}\n";
  const char *const src = kind == P_LP ? k_vs_lp : k_vs_hp;
  const size_t n = strlen(src) + 64;
  char *const t = malloc(n), end[1024], *at;
  const char *vs[4] = {kind == P_HP_FLAT ? "#define FLAT 1\n" : "", head, t, end};
  GLuint prog;
  if (!t)
    return 0;
  strcpy(t, src);
  t[strlen(t) - 2] = 0; /* main's closing brace */
  at = strstr(t, "gl_Position = ");
  if (!at) {
    free(t);
    return 0;
  }
  memcpy(at, "vec4 qpos   = ", 14); /* as long as what it replaces */
  snprintf(end, sizeof end, tail, kind == P_HP ? " + dot(v_b, u_p2.xyz) + v_uv.x * u_p1.w + v_uv.y * u_p2.w" : "");
  prog = gl_terrain_link(vs, 4, fs, "terrain check");
  free(t);
  if (prog) {
    pick[0] = glGetUniformLocation(prog, "u_p0");
    pick[1] = glGetUniformLocation(prog, "u_p1");
    pick[2] = glGetUniformLocation(prog, "u_p2");
    *scale = glGetUniformLocation(prog, "u_enc");
  }
  return prog;
}

static void check(const TerrainPacket *p, const TerrainView v[2]) {
  static const char *const name[12] = {"x", "y", "z", "w", "r", "g", "b", "u", "fog r", "fog g", "fog b", "v"};
  const TerrainLevelMesh *const l = p->mesh;
  uint8_t *const px = malloc(CW * CH * 4);
  float *const at = malloc(CW * CH * 6 * sizeof *at);
  GLuint tex = 0, fbo = 0, places = 0;
  GLint view[4], was = 0;
  uint32_t back = 0;
  int kind, k, i;
  if (!px || !at)
    goto out;
  for (i = 0; i < CW * CH * 3; i++) {
    static const float corner[3][2] = {{0.1f, 0.1f}, {0.9f, 0.1f}, {0.5f, 0.9f}};
    at[i * 2] = ((float)(i / 3 % CW) + corner[i % 3][0]) * (2.0f / CW) - 1.0f;
    at[i * 2 + 1] = ((float)(i / 3 / CW) + corner[i % 3][1]) * (2.0f / CH) - 1.0f;
  }
  glGetIntegerv(GL_VIEWPORT, view);
  glGetIntegerv(GL_FRAMEBUFFER_BINDING, &was);
  glGenTextures(1, &tex);
  glActiveTexture(GL_TEXTURE1);
  glBindTexture(GL_TEXTURE_2D, tex);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
  glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, CW, CH, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
  glGenFramebuffers(1, &fbo);
  glBindFramebuffer(GL_FRAMEBUFFER, fbo);
  glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, tex, 0);
  glViewport(0, 0, CW, CH);
  glDisable(GL_SCISSOR_TEST);
  glDisable(GL_DEPTH_TEST);
  glDisable(GL_BLEND);
  glDisable(GL_CULL_FACE);
  glGenBuffers(1, &places);
  glBindBuffer(GL_ARRAY_BUFFER, places);
  glBufferData(GL_ARRAY_BUFFER, CW * CH * 6 * sizeof *at, at, GL_STATIC_DRAW);
  for (kind = 0; kind < PROGS; kind++) {
    const int lp = kind == P_LP;
    const char *const kind_name = kind == P_HP ? "HP" : lp ? "LP" : "HP, flat";
    const uint32_t all = lp ? l->n.lp_verts : l->n.hp_verts;
    const uint32_t n = all < CW * CH ? all : CW * CH; /* a pixel each */
    const size_t each = lp ? sizeof *l->m.lp : sizeof *l->m.hp;
    const uint8_t *const from = lp ? (const uint8_t *)l->m.lp : (const uint8_t *)l->m.hp;
    const GLuint own = s_vbo[lp];
    uint8_t *const thrice = malloc(n * each * 3);
    uint32_t t;
    GLint pick[3], enc;
    Prog q;
    q.prog = check_prog(kind, pick, &enc);
    if (!q.prog) {
      vita_log("terrain check: kind %d: its program doesn't build", kind);
      free(thrice);
      continue;
    }
    if (!thrice) {
      vita_log("terrain check: kind %d: no memory", kind);
      glDeleteProgram(q.prog);
      continue;
    }
    if (n < all)
      vita_log("terrain check: %s: NOT ALL CHECKED: %u vertices, a pixel for %u: the last %u are left out", kind_name,
               (unsigned)all, (unsigned)n, (unsigned)(all - n));
    for (t = 0; t < n * 3; t++)
      memcpy(thrice + t * each, from + t / 3 * each, each);
    glGenBuffers(1, &s_vbo[lp]);
    glBindBuffer(GL_ARRAY_BUFFER, s_vbo[lp]);
    glBufferData(GL_ARRAY_BUFFER, (GLsizeiptr)(n * each * 3), thrice, GL_STATIC_DRAW);
    free(thrice);
    uniforms_of(&q);
    use(&q, &v[lp], lp);
    for (k = 0; k < (kind == P_HP ? 12 : 7); k++) {
      float w[3][4] = {{0}}, worst = 0, scale, limit;
      uint32_t bad = 0, lost = 0, drawn = 0, first = 0, count = 0, j;
      if (k < 4)
        w[0][k] = 1;
      else
        w[k < 8 ? 1 : 2][k & 3] = 1;
      /* the largest that fits: clip x, y, z and w to 2^17, colours and
       * texture places to 2 */
      scale = k < 4 ? 1.0f / 262144.0f : 1.0f / 4.5f;
      limit = k < 4 ? 0.05f : 1e-5f;
      for (j = 0; j < 3; j++)
        if (pick[j] >= 0)
          glUniform4f(pick[j], w[j][0], w[j][1], w[j][2], w[j][3]);
      glUniform4f(enc, scale, 0, 0, 0);
      glClearColor(0, 0, 0, 0);
      glClear(GL_COLOR_BUFFER_BIT);
      attribs(s_vbo[lp], lp);
      glBindBuffer(GL_ARRAY_BUFFER, places);
      glEnableVertexAttribArray(6);
      glVertexAttribPointer(6, 2, GL_FLOAT, GL_FALSE, 0, NULL);
      while (terrain_check_part(n, &first, &count))
        glDrawArrays(GL_TRIANGLES, (GLint)first * 3, (GLsizei)count * 3);
      glFinish(); /* glReadPixels reads the memory as it is */
      glReadPixels(0, 0, CW, CH, GL_RGBA, GL_UNSIGNED_BYTE, px);
      for (j = 0; j < n; j++) {
        const uint8_t *const g = px + j * 4;
        const float got = (((float)g[0] * 65536 + (float)g[1] * 256 + (float)g[2] + 0.5f) / 16777216.0f - 0.5f) / scale;
        TerrainVsOut o;
        float want, e;
        if (lp)
          terrain_vs_lp(&v[1], &l->m.lp[j], &o);
        else
          terrain_vs_hp(&v[0], &l->m.hp[j], &o);
        if (k < 4)
          want = o.pos[k];
        else if (k == 7)
          want = ((float)(l->m.hp[j].tile % 16 * 32) + o.uv[0] + 0.002f) / TERRAIN_ATLAS_W;
        else if (k == 11)
          want = ((float)(l->m.hp[j].tile / 16 * 32) + o.uv[1] + 0.002f) / TERRAIN_ATLAS_H;
        else
          want = k > 7 ? o.b[k - 8] : kind == P_HP ? o.a[k - 4] : o.rgb[k - 4];
        if (g[3] != 255) {
          lost++;
          continue;
        }
        back++;
        drawn += o.keep == 1;
        if (fabsf(want) * scale >= 0.499f)
          continue; /* off the scale: far outside the picture */
        e = fabsf(got - want);
        if (e > worst)
          worst = e;
        if (e > limit && bad++ < 2)
          vita_log("terrain check: kind %d vertex %u %s: %.5f, the C stage's %.5f", kind, (unsigned)j, name[k],
                   (double)got, (double)want);
      }
      vita_log("terrain check: %s, %s: %u vertices (%u drawn), %u differ by over %g, worst %.6f; %u without a pixel",
               kind_name, name[k], (unsigned)n, (unsigned)drawn, (unsigned)bad,
               (double)limit, (double)worst, (unsigned)lost);
    }
    glDeleteProgram(q.prog);
    glDeleteBuffers(1, &s_vbo[lp]);
    s_vbo[lp] = own;
  }
  if (!back)
    vita_log("terrain check: NOTHING CHECKED, no pixel came back (Vita3K)");
  glDisableVertexAttribArray(6);
  glBindFramebuffer(GL_FRAMEBUFFER, (GLuint)was);
  glViewport(view[0], view[1], view[2], view[3]);
  glDeleteFramebuffers(1, &fbo);
  glDeleteTextures(1, &tex);
  glDeleteBuffers(1, &places);
out:
  free(px);
  free(at);
}

int terrain_gl_take(TerrainPacket *p, uint32_t swaps) {
  TerrainLevelMesh *const l = p->mesh;
  static uint32_t checked;
  int did = 0;
  s_swaps = swaps;
  if (p->serial != s_serial) {
    s_serial = p->serial;
    s_failed = !upload(l);
    if (s_failed)
      vita_log("gpu: terrain mesh %u: refused, the CPU draws this level's terrain (#357)", (unsigned)s_serial);
    terrain_mesh_taken(l, s_serial, s_failed ? TERRAIN_FAILED : TERRAIN_READY);
    did = TERRAIN_GL_STATE;
  }
  if (s_failed)
    return did;
  if (terrain_marks(p)) {
    upload_lp(l);
    did = TERRAIN_GL_STATE;
  }
  s_touched = 0;
  terrain_place(p, swaps, &k_pool_ops);
  if (s_touched)
    did = TERRAIN_GL_STATE;
  if (g_terrain_check == 1 && checked != s_serial && p->nhp + p->nlp) {
    TerrainView v[2];
    terrain_views(p, 256, 120, 256, -120, &v[0], &v[1]);
    check(p, v);
    checked = s_serial;
    did = TERRAIN_GL_STATE | TERRAIN_GL_TARGET;
  }
  return did;
}

int terrain_gl_draw(const TerrainPacket *p, float cx, float cy, float hw, float hh, const uint16_t *vram) {
  const TerrainLevelMesh *const l = p->mesh;
  TerrainRange cls[2][TERRAIN_DRAWS];
  uint32_t top[2][TERRAIN_DRAWS];
  TerrainView v[2];
  int d;
  GLuint at = 0;
  if (s_failed || p->serial != s_serial)
    return 0;
  near_tiles(p, vram);
  tiles(p, vram);
  terrain_stats_of(p)->packets++;
  if (!(p->nhp + p->nlp))
    goto done;
  if (!terrain_indices(p, s_idx, TERRAIN_INDICES(l), cls, top)) { /* never (test_terrain's check_room): no terrain */
    __atomic_fetch_add(&g_terrain_stats.lost, 1, __ATOMIC_RELAXED);
    goto done;
  }
  terrain_views(p, cx, cy, hw, hh, &v[0], &v[1]);
  glDisable(GL_BLEND);
  glFrontFace(hh < 0 ? GL_CCW : GL_CW); /* (a picture whose first row is the bottom one) */
  glCullFace(GL_BACK);
  for (d = 0; d < 2 * TERRAIN_DRAWS; d++) {
    const int moved = d / TERRAIN_DRAWS, k = d % TERRAIN_DRAWS, near = k == TERRAIN_HP_NEAR, lp = TERRAIN_CLASS_IS_LP(k);
    const int two_sided = k == TERRAIN_HP_TEX_2S || k == TERRAIN_HP_FLAT_2S || k == TERRAIN_LP_2S;
    const TerrainRange r = cls[moved][k];
    const GLuint vbo = moved ? s_pool[p->pool][lp] : s_vbo[lp];
    if (!r.count)
      continue;
    if (near) { /* (the last draw; unit 1 is the active one) */
      glBindTexture(GL_TEXTURE_2D, s_near.tex);
      v[0].tex_v = 1.0f / TERRAIN_NEAR_H;
    }
    use(&s_prog[lp ? P_LP : !near && k >= TERRAIN_HP_FLAT ? P_HP_FLAT : P_HP], &v[lp], lp);
    if (at != vbo)
      attribs(vbo, lp);
    at = vbo;
    if (two_sided)
      glDisable(GL_CULL_FACE);
    else
      glEnable(GL_CULL_FACE);
    glDrawElements(GL_TRIANGLES, (GLsizei)r.count, GL_UNSIGNED_SHORT, s_idx + r.first);
  }
  glDisable(GL_CULL_FACE);
  terrain_stats_draw(p, cls, top);
done:
  glActiveTexture(GL_TEXTURE0);
  return 1;
}

uint32_t terrain_gl_serial(void) { return s_failed ? 0 : s_serial; }
