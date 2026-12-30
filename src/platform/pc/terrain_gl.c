/* terrain_gpu=1 on the PC (#357, #358, docs/terrain-gpu.md): the level's
 * terrain from two vertex buffers, and the sectors the game moves from pools
 * of two more, one indexed draw per class of each. What to draw comes in
 * a packet (psx_terrain.h) from gpu_gl.c, which has the target bound and the
 * depth test and write on. The Vita's is src/platform/vita/terrain_gl.c; the
 * shader is the same text (psx_terrain.h). Written for this port: OpenPete's
 * terrain.vert and terrain.c (MIT, D306) were read, nothing is copied. */
#include "pc.h"
#include "host.h"
#include "pc_gl.h"

#include "../common/psx_terrain.h"

#include <math.h>
#include <stddef.h>
#include <stdlib.h>
#include <string.h>

unsigned pc_gl_compile(unsigned type, const char *const *src, int n, const char *what); /* gpu_gl.c */

/* the GL 3.3 calls pc_gl.h doesn't load */
#define MORE(X)                                                                \
  X(glDrawElements) X(glUniform4fv) X(glFrontFace) X(glCullFace) X(glDeleteBuffers) X(glDeleteProgram) \
  X(glBufferSubData)
#define CHECK_ONLY(X)                                                          \
  X(glTransformFeedbackVaryings) X(glBindBufferBase) X(glBeginTransformFeedback)                 \
  X(glEndTransformFeedback) X(glGetBufferSubData)
#define PTR(n) static __typeof__(n) *p_##n;
MORE(PTR)
CHECK_ONLY(PTR)
#undef PTR

enum { P_HP, P_HP_FLAT, P_LP, PROGS };
typedef struct {
  GLuint prog;
  GLint u[5];
} Prog;
static Prog s_prog[PROGS];
static GLuint s_vao[2], s_vbo[2], s_ibo, s_atlas, s_near; /* 0 HP, 1 LP; s_near: the near textures' (#359) */
static GLuint s_pool_vao[TERRAIN_POOLS][2], s_pool_vbo[TERRAIN_POOLS][2];
static uint32_t s_serial; /* the mesh in the buffers */
static int s_failed;
static TerrainTiles s_tiles;
static uint16_t s_idx[0x10000 * 3 / 2]; /* more than a level's indices */

static const char *const k_uniform[5] = {"u_cam", "u_rx", "u_ry", "u_rw", "u_lim"};
static const char *const k_attrib[TERRAIN_ATTRIBS] = {"a_pos", "a_centre", "a_near", "a_tile", "a_far", "a_uv"};
static const char k_vs_hp[] = TERRAIN_VS_HP, k_vs_lp[] = TERRAIN_VS_LP;
static const char k_fs_tex[] = TERRAIN_FS_TEX, k_fs_flat[] = TERRAIN_FS_FLAT;

/* feedback: the outputs to record, for the check */
static int link(Prog *p, int k, const char *const *feedback, int nfeedback) {
  const char *vs[2] = {k == P_HP_FLAT ? "#define FLAT 1\n" : "", k == P_LP ? k_vs_lp : k_vs_hp};
  const char *fs[1] = {k == P_HP ? k_fs_tex : k_fs_flat};
  const GLuint v = pc_gl_compile(GL_VERTEX_SHADER, vs, 2, "terrain");
  const GLuint f = pc_gl_compile(GL_FRAGMENT_SHADER, fs, 1, "terrain");
  GLint ok = 0;
  int i;
  if (!v || !f)
    return 0;
  p->prog = glCreateProgram();
  glAttachShader(p->prog, v);
  glAttachShader(p->prog, f);
  for (i = 0; i < TERRAIN_ATTRIBS; i++)
    glBindAttribLocation(p->prog, (GLuint)i, k_attrib[i]);
  if (nfeedback)
    p_glTransformFeedbackVaryings(p->prog, nfeedback, feedback, GL_INTERLEAVED_ATTRIBS);
  glLinkProgram(p->prog);
  glDeleteShader(v);
  glDeleteShader(f);
  glGetProgramiv(p->prog, GL_LINK_STATUS, &ok);
  if (!ok) {
    char info[1024] = "";
    glGetProgramInfoLog(p->prog, sizeof info, NULL, info);
    host_log("gpu: terrain program %d does not link: %s", k, info);
    return 0;
  }
  glUseProgram(p->prog);
  for (i = 0; i < 5; i++)
    p->u[i] = glGetUniformLocation(p->prog, k_uniform[i]);
  i = glGetUniformLocation(p->prog, "s_tex");
  if (i >= 0)
    glUniform1i(i, 1);
  return 1;
}

int terrain_gl_init(void) {
  int k;
#define LOAD(n)                                                                \
  p_##n = (__typeof__(p_##n))g_pc_gl_proc(#n);                                 \
  if (!p_##n)                                                                  \
    return 0;
  MORE(LOAD)
  CHECK_ONLY(LOAD)
#undef LOAD
  for (k = 0; k < PROGS; k++)
    if (!link(&s_prog[k], k, NULL, 0))
      return 0;
  return 1;
}

static void attrib(int i, int n, GLenum type, int norm, size_t stride, size_t at) {
  glEnableVertexAttribArray((GLuint)i);
  glVertexAttribPointer((GLuint)i, n, type, (GLboolean)norm, (GLsizei)stride, (const void *)at);
}

static void upload_lp(const TerrainLevelMesh *l) {
  glBindBuffer(GL_ARRAY_BUFFER, s_vbo[1]);
  glBufferData(GL_ARRAY_BUFFER, (GLsizeiptr)(l->n.lp_verts * sizeof *l->m.lp), l->m.lp, GL_STATIC_DRAW);
}

/* A vertex array for the buffer that is bound */
static void layout(GLuint vao, int lp) {
  glBindVertexArray(vao);
  if (!lp) {
#define HP(f) sizeof(TerrainHpVertex), offsetof(TerrainHpVertex, f)
    attrib(TERRAIN_A_POS, 3, GL_FLOAT, 0, HP(pos));
    attrib(TERRAIN_A_CENTRE, 3, GL_SHORT, 0, HP(centre));
    attrib(TERRAIN_A_NEAR, 4, GL_UNSIGNED_BYTE, 1, HP(near_c));
    attrib(TERRAIN_A_TILE, 2, GL_UNSIGNED_BYTE, 0, HP(tile));
    attrib(TERRAIN_A_FAR, 4, GL_UNSIGNED_BYTE, 1, HP(far_c));
    attrib(TERRAIN_A_UV, 2, GL_UNSIGNED_SHORT, 0, HP(uv));
#undef HP
  } else {
#define LP(f) sizeof(TerrainLpVertex), offsetof(TerrainLpVertex, f)
    attrib(TERRAIN_A_POS, 3, GL_FLOAT, 0, LP(pos));
    attrib(TERRAIN_A_CENTRE, 3, GL_SHORT, 0, LP(centre));
    attrib(TERRAIN_A_NEAR, 4, GL_UNSIGNED_BYTE, 1, LP(c));
    attrib(TERRAIN_A_TILE, 2, GL_UNSIGNED_BYTE, 0, LP(near_bias));
    attrib(TERRAIN_A_FAR, 3, GL_SHORT, 0, LP(other[0]));
    attrib(TERRAIN_A_UV, 3, GL_SHORT, 0, LP(other[1]));
#undef LP
  }
  glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, s_ibo);
}

/* The pools and the atlas: once, with the first mesh, and kept */
static int once(void) {
  int k;
  if (s_vao[0])
    return 1;
  glGenVertexArrays(2, s_vao);
  glGenBuffers(1, &s_ibo);
  glGenTextures(1, &s_atlas);
  glGenTextures(1, &s_near);
  glActiveTexture(GL_TEXTURE1);
  for (k = 0; k < 2; k++) {
    glBindTexture(GL_TEXTURE_2D, k ? s_near : s_atlas);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, k ? TERRAIN_NEAR_W : TERRAIN_ATLAS_W, k ? TERRAIN_NEAR_H : TERRAIN_ATLAS_H, 0,
                 GL_RGBA, GL_UNSIGNED_BYTE, NULL);
  }
  glActiveTexture(GL_TEXTURE0);
  for (k = 0; k < 2 * TERRAIN_POOLS; k++) {
    const int lp = k & 1;
    glGenVertexArrays(1, &s_pool_vao[k / 2][lp]);
    glGenBuffers(1, &s_pool_vbo[k / 2][lp]);
    glBindBuffer(GL_ARRAY_BUFFER, s_pool_vbo[k / 2][lp]);
    glBufferData(GL_ARRAY_BUFFER,
                 (GLsizeiptr)(lp ? TERRAIN_POOL_LP * sizeof(TerrainLpVertex) : TERRAIN_POOL_HP * sizeof(TerrainHpVertex)),
                 NULL, GL_DYNAMIC_DRAW);
    layout(s_pool_vao[k / 2][lp], lp);
  }
  return terrain_pools();
}

/* The mesh into the buffers, in place of the one there */
static int upload(TerrainLevelMesh *l) {
  const int room = once();
  if (s_vbo[0])
    p_glDeleteBuffers(2, s_vbo); /* freed with their level */
  while (glGetError() != GL_NO_ERROR)
    ;
  glGenBuffers(2, s_vbo);
  glBindBuffer(GL_ARRAY_BUFFER, s_vbo[0]);
  glBufferData(GL_ARRAY_BUFFER, (GLsizeiptr)(l->n.hp_verts * sizeof *l->m.hp), l->m.hp, GL_STATIC_DRAW);
  layout(s_vao[0], 0);
  upload_lp(l);
  layout(s_vao[1], 1);
  terrain_tiles_new(&s_tiles, l);
  g_terrain_stats.uploads++;
  return room && glGetError() == GL_NO_ERROR && TERRAIN_INDICES(l) <= sizeof s_idx / sizeof *s_idx;
}

/* What went into pool k's copy, into its buffer. GL keeps the order: a draw
 * already sent reads what was there. */
static void pool_wrote(int k, int lp, uint32_t first, uint32_t n) {
  const TerrainPool *const o = &g_terrain_pool[k];
  const size_t size = lp ? sizeof *o->lp : sizeof *o->hp;
  glBindBuffer(GL_ARRAY_BUFFER, s_pool_vbo[k][lp]);
  p_glBufferSubData(GL_ARRAY_BUFFER, (GLintptr)(first * size), (GLsizeiptr)(n * size),
                    lp ? (const void *)(o->lp + first) : (const void *)(o->hp + first));
}
static const TerrainPoolOps k_pool_ops = {pool_wrote, NULL};

void terrain_gl_vram(int x, int y, int w, int h) {
  terrain_tiles_vram(&s_tiles, x, y, w, h);
  terrain_places_vram(x, y, w, h);
}

static void tiles(const TerrainPacket *p, const uint16_t *vram) {
  TerrainStats *const st = terrain_stats_of(p);
  uint8_t px[32 * 32 * 4], big[64 * 64 * 4];
  uint32_t k;
  glActiveTexture(GL_TEXTURE1);
  glBindTexture(GL_TEXTURE_2D, s_near);
  for (k = 0; k < TERRAIN_PLACES; k++)
    if (g_terrain_places[k].dirty) {
      glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
      terrain_place_decode((int)k, vram, big, 64 * 4);
      glTexSubImage2D(GL_TEXTURE_2D, 0, (GLint)(k % 8) * 64, (GLint)(k / 8) * 64, 64, 64, GL_RGBA, GL_UNSIGNED_BYTE, big);
      g_terrain_places[k].dirty = 0;
      st->tiles++;
      st->tile_bytes += sizeof big;
    }
  glBindTexture(GL_TEXTURE_2D, s_atlas);
  if (!terrain_tiles_packet(&s_tiles, p))
    return;
  glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
  for (k = 0; k < s_tiles.n; k++)
    if (s_tiles.dirty[k]) {
      terrain_tile_decode(s_tiles.rec[k], vram, px, 32 * 4);
      glTexSubImage2D(GL_TEXTURE_2D, 0, (GLint)(k % 16) * 32, (GLint)(k / 16) * 32, 32, 32, GL_RGBA, GL_UNSIGNED_BYTE,
                      px);
      s_tiles.dirty[k] = 0;
      st->tiles++;
      st->tile_bytes += sizeof px;
    }
}

static void use(const Prog *p, const TerrainView *v, int lp) {
  float u[5][4];
  int k;
  terrain_uniforms(v, lp, u);
  glUseProgram(p->prog);
  for (k = 0; k < 5; k++)
    if (p->u[k] >= 0)
      p_glUniform4fv(p->u[k], 1, u[k]);
}

/* ---- SPYRO_TERRAIN_CHECK=1: every vertex of the level through the shader
 * and through the C stage (terrain_mesh.c), and what differs ---- */

typedef struct {
  uint32_t n, kept, keep, pos, uv, ab;
  float worst_pos, worst_key, worst_ab, worst_uv;
} Diff;

static void differ(Diff *d, const float *g, const TerrainVsOut *o, int kind) {
  const float *const a = g + (kind == P_HP ? 6 : 4), *const b = a + 3;
  const int kept = !(g[0] == 2 && g[1] == 2 && g[2] == 2 && g[3] == 1);
  float e = 0, m = 0;
  int k;
  d->n++;
  d->kept += o->keep == 1;
  if (kept != (o->keep == 1)) {
    d->keep++;
    return;
  }
  if (!kept)
    return;
  for (k = 0; k < 2; k++) /* pixels of a picture 960 wide, or of w = 256 when it is nearer */
    m = fmaxf(m, fabsf(g[k] - o->pos[k]) * 480 / fmaxf(g[3], 256));
  d->pos += m > 0.01f;
  d->worst_pos = fmaxf(d->worst_pos, m);
  d->worst_key = fmaxf(d->worst_key, fabsf(g[2] / g[3] - o->pos[2] / o->pos[3]) * 65536);
  for (k = 0; k < 3; k++) {
    e = fmaxf(e, fabsf(a[k] - (kind == P_HP ? o->a[k] : o->rgb[k])) * 255);
    if (kind == P_HP)
      e = fmaxf(e, fabsf(b[k] - o->b[k]) * 255);
  }
  d->ab += e > 0.01f;
  d->worst_ab = fmaxf(d->worst_ab, e);
}

static void check(const TerrainPacket *p, const TerrainView v[2]) {
  static const char *const out[4] = {"gl_Position", "v_uv", "v_a", "v_b"}, *const out_flat[2] = {"gl_Position", "v_a"};
  const TerrainLevelMesh *const l = p->mesh;
  int kind;
  for (kind = 0; kind < PROGS; kind++) {
    const int lp = kind == P_LP, size = kind == P_HP ? 12 : 7;
    const uint32_t n = lp ? l->n.lp_verts : l->n.hp_verts;
    float *const got = calloc(n + 1, (size_t)size * 4);
    Diff d;
    Prog q;
    GLuint b;
    uint32_t i;
    int k;
    memset(&d, 0, sizeof d);
    if (!got || !n || !link(&q, kind, kind == P_HP ? out : out_flat, kind == P_HP ? 4 : 2)) {
      free(got);
      continue;
    }
    use(&q, &v[lp], lp);
    glGenBuffers(1, &b);
    glBindBuffer(GL_ARRAY_BUFFER, b);
    glBufferData(GL_ARRAY_BUFFER, (GLsizeiptr)n * size * 4, NULL, GL_STREAM_DRAW);
    p_glBindBufferBase(GL_TRANSFORM_FEEDBACK_BUFFER, 0, b);
    glBindVertexArray(s_vao[lp]);
    glEnable(GL_RASTERIZER_DISCARD);
    p_glBeginTransformFeedback(GL_POINTS);
    glDrawArrays(GL_POINTS, 0, (GLsizei)n);
    p_glEndTransformFeedback();
    glDisable(GL_RASTERIZER_DISCARD);
    p_glGetBufferSubData(GL_TRANSFORM_FEEDBACK_BUFFER, 0, (GLsizeiptr)n * size * 4, got);
    p_glDeleteBuffers(1, &b);
    p_glDeleteProgram(q.prog);
    for (i = 0; i < n; i++) {
      const float *const g = got + i * (uint32_t)size;
      TerrainVsOut o;
      if (lp)
        terrain_vs_lp(&v[1], &l->m.lp[i], &o);
      else
        terrain_vs_hp(&v[0], &l->m.hp[i], &o);
      differ(&d, g, &o, kind);
      if (kind == P_HP) { /* the corner in its tile of the atlas */
        const float at[2] = {(float)(l->m.hp[i].tile % 16 * 32) + o.uv[0] + 0.002f,
                             (float)(l->m.hp[i].tile / 16 * 32) + o.uv[1] + 0.002f};
        const float e = fmaxf(fabsf(g[4] * TERRAIN_ATLAS_W - at[0]), fabsf(g[5] * TERRAIN_ATLAS_H - at[1]));
        d.uv += e > 0.001f;
        d.worst_uv = fmaxf(d.worst_uv, e);
      }
    }
    for (k = 0; k < 1; k++)
      host_log("terrain check: %s: %u vertices, %u drawn; differ: %u drawn or not, %u places, %u colours, %u texture "
               "places; worst %.5f pixels, %.4f of a key, %.5f of a colour step, %.6f texels",
               kind == P_HP ? "HP" : kind == P_LP ? "LP" : "HP, flat", d.n, d.kept, d.keep, d.pos, d.ab, d.uv,
               d.worst_pos, d.worst_key, d.worst_ab, d.worst_uv);
    free(got);
  }
}

int terrain_gl_take(TerrainPacket *p, uint32_t swaps) {
  TerrainLevelMesh *const l = p->mesh;
  if (p->serial != s_serial) {
    s_serial = p->serial;
    s_failed = !upload(l);
    host_log("gpu: terrain mesh %u: %u KB of vertices, %u of indices, %u textures%s", s_serial,
             (unsigned)((l->n.hp_verts * sizeof *l->m.hp + l->n.lp_verts * sizeof *l->m.lp) / 1024),
             l->n.indices * 2 / 1024, l->tiles, s_failed ? ": refused" : "");
    terrain_mesh_taken(l, s_serial, s_failed ? TERRAIN_FAILED : TERRAIN_READY);
  }
  if (s_failed)
    return TERRAIN_GL_STATE;
  if (terrain_marks(p))
    upload_lp(l);
  terrain_place(p, swaps, &k_pool_ops);
  return TERRAIN_GL_STATE;
}

int terrain_gl_draw(const TerrainPacket *p, float cx, float cy, float hw, float hh, const uint16_t *vram) {
  TerrainRange cls[2][TERRAIN_DRAWS];
  uint32_t top[2][TERRAIN_DRAWS], total;
  TerrainView v[2];
  int d;
  if (s_failed || p->serial != s_serial)
    return 0;
  tiles(p, vram);
  terrain_stats_of(p)->packets++;
  if (!(p->nhp + p->nlp))
    goto done;
  if (!terrain_indices(p, s_idx, sizeof s_idx / sizeof *s_idx, cls, top)) { /* never (test_terrain's check_room): no terrain */
    __atomic_fetch_add(&g_terrain_stats.lost, 1, __ATOMIC_RELAXED);
    goto done;
  }
  terrain_views(p, cx, cy, hw, hh, &v[0], &v[1]);
  {
    static uint32_t checked;
    const char *const e = checked != s_serial ? getenv("SPYRO_TERRAIN_CHECK") : NULL;
    if (e && atoi(e))
      check(p, v);
    checked = s_serial;
  }
  glBindVertexArray(s_vao[0]);
  total = cls[1][TERRAIN_DRAWS - 1].first + cls[1][TERRAIN_DRAWS - 1].count;
  glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, s_ibo);
  glBufferData(GL_ELEMENT_ARRAY_BUFFER, (GLsizeiptr)total * 2, s_idx, GL_STREAM_DRAW);
  glDisable(GL_BLEND);
  p_glFrontFace(hh < 0 ? GL_CCW : GL_CW); /* (a picture whose first row is the bottom one) */
  p_glCullFace(GL_BACK);
  for (d = 0; d < 2 * TERRAIN_DRAWS; d++) {
    const int moved = d / TERRAIN_DRAWS, k = d % TERRAIN_DRAWS, is_near = k == TERRAIN_HP_NEAR, lp = TERRAIN_CLASS_IS_LP(k);
    const int two_sided = k == TERRAIN_HP_TEX_2S || k == TERRAIN_HP_FLAT_2S || k == TERRAIN_LP_2S;
    const TerrainRange r = cls[moved][k];
    if (!r.count)
      continue;
    if (is_near) { /* (the last draw) */
      glBindTexture(GL_TEXTURE_2D, s_near);
      v[0].tex_v = 1.0f / TERRAIN_NEAR_H;
    }
    use(&s_prog[lp ? P_LP : !is_near && k >= TERRAIN_HP_FLAT ? P_HP_FLAT : P_HP], &v[lp], lp);
    glBindVertexArray(moved ? s_pool_vao[p->pool][lp] : s_vao[lp]);
    (two_sided ? pc_glDisable : pc_glEnable)(GL_CULL_FACE);
    p_glDrawElements(GL_TRIANGLES, (GLsizei)r.count, GL_UNSIGNED_SHORT, (const void *)(uintptr_t)(r.first * 2));
  }
  glDisable(GL_CULL_FACE);
  terrain_stats_draw(p, cls, top);
done:
  glActiveTexture(GL_TEXTURE0);
  return 1;
}

uint32_t terrain_gl_serial(void) { return s_failed ? 0 : s_serial; }
