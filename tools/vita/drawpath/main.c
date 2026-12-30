/* drawpath: which vitaGL draw calls draw the right triangles (#367).
 *
 * A small program of its own, with no game data: each case in config.txt draws
 * one known picture (a triangle a cell, a colour a cell) through one draw path,
 * reads it back and counts the cells that are wrong. It logs one line a case to
 * ux0:data/spyro/drawpath.log. Vita3K on macOS reads zeros back from anything the
 * GPU drew (D35), so there each picture is also shown and held for a window grab
 * (shot_hold=, as the game's), and check.py judges the grabs.
 *
 * A case line in config.txt:
 *   case=NAME PATH BUFFER VERTS DRAWS [attrs=N] [part=all|lo|hi] [finish=0|1]
 *        [frames=N] [rebase=0|1]
 *   PATH    arrays  one glDrawArrays a range
 *           multi   one glMultiDrawArrays of all the ranges
 *           client  glDrawElements, u16 indices in client memory
 *           buffer  glDrawElements, u16 indices in a buffer refilled each draw
 *           client32  as client, with u32 indices
 *   BUFFER  stream  28-byte vertices, a new glBufferData each frame (gpu_gl.c)
 *           static  32-byte vertices, uploaded once (terrain, #357)
 *   DRAWS   the triangles are split over this many draws a frame. The indexed
 *           paths deal them round, so every draw reaches the buffer's end, as
 *           the game's do; the ranges are contiguous
 *   attrs   vertex attributes the program reads, 2 to 6 (6: gpu_gl.c's lean vertex)
 *   part    only the triangles whose vertices are all below or above 32,768
 *   finish  1: glFinish after each frame, so one frame is in flight at most
 *   rebase  1: the indexed paths draw contiguous parts, each from its own
 *           attribute pointers, so that its indices start at 0
 * With finish=1 the log gives the time from the first draw call to the end of
 * glFinish, a frame (CPU and GPU together; only a real Vita's means anything).
 * The index array is refilled right after each draw call, as s_didx was.
 *
 * "copy" in the log is what Vita3K copies a frame when it can't map the Vita's
 * memory (macOS): for every draw and every attribute, the vertices from the
 * stream's start to the draw's highest index (SceGxm.cpp gxmDrawElementGeneral,
 * vulkan/scene.cpp bind_vertex_streams, at 92bda548). Its ring is 64 MB.  */
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <psp2/io/fcntl.h>
#include <psp2/io/stat.h>
#include <psp2/kernel/processmgr.h>
#include <vitaGL.h>

int _newlib_heap_size_user = 64 * 1024 * 1024;
unsigned int sceUserMainThreadStackSize = 1024 * 1024;

#define DIR "ux0:data/spyro"
/* EDGE: free of cells, as a window grab has rounded corners */
enum { W = 960, H = 544, CELL = 6, COLS = 156, ROWS = 87, EDGE = 2 * CELL, MAX_V = 40704, REPEATS = 2 };

/* As gpu_gl.c's: vitaGL must set GXM up as for a game, in Vita3K too. */
int __wrap_sceAppMgrGetBudgetInfo(void *info) {
  (void)info;
  return (int)0x80800001;
}

static FILE *s_log;
static void say(const char *fmt, ...) {
  va_list ap;
  va_start(ap, fmt);
  vfprintf(s_log, fmt, ap);
  va_end(ap);
  fputc('\n', s_log);
  fflush(s_log);
}

typedef struct {
  int16_t pos[2];
  uint8_t col[4];
  uint8_t k[4][4]; /* K everywhere: the program adds them up and takes 16 K off */
  uint32_t pad[2]; /* the 28-byte vertex ends after the first */
} Vert;
_Static_assert(sizeof(Vert) == 32, "Vert");
enum { K = 13 };

typedef struct {
  char name[40], path[12];
  int stat, verts, draws, attrs, part, finish, frames, rebase;
} Case;

static uint8_t s_mem[MAX_V * 32];
static uint32_t s_ix[MAX_V]; /* u16s or u32s */
static uint8_t s_px[W * H * 4];
static GLuint s_prog[7], s_show, s_vb, s_ib, s_fbo, s_tex;
static int s_hold; /* shot_hold=MS: wait so long for a window grab, 0 for none */

static GLuint shader(GLenum type, const char *src) {
  GLuint s = glCreateShader(type);
  GLint ok = 0;
  glShaderSource(s, 1, &src, NULL);
  glCompileShader(s);
  glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
  if (!ok)
    say("a shader does not compile");
  return s;
}

static void program(int attrs) {
  char src[1024];
  int i, n;
  n = snprintf(src, sizeof src, "attribute vec2 a_pos;\nattribute vec4 a_col;\n");
  for (i = 2; i < attrs; i++)
    n += snprintf(src + n, sizeof src - n, "attribute vec4 a_k%d;\n", i);
  n += snprintf(src + n, sizeof src - n,
                "varying vec4 v_col;\nvoid main() {\n  float s = 0.0;\n");
  for (i = 2; i < attrs; i++)
    n += snprintf(src + n, sizeof src - n, "  s += dot(a_k%d, vec4(1.0)) - %d.0;\n", i, 4 * K);
  snprintf(src + n, sizeof src - n,
           "  v_col = vec4(a_col.rgb + vec3(s * 0.25), 1.0);\n"
           "  gl_Position = vec4(a_pos.x / %d.0 - 1.0, a_pos.y / %d.0 - 1.0, 0.0, 1.0);\n}\n",
           W / 2, H / 2);
  s_prog[attrs] = glCreateProgram();
  glAttachShader(s_prog[attrs], shader(GL_VERTEX_SHADER, src));
  glAttachShader(s_prog[attrs],
                 shader(GL_FRAGMENT_SHADER, "precision mediump float;\nvarying vec4 v_col;\n"
                                            "void main() { gl_FragColor = v_col; }\n"));
  glBindAttribLocation(s_prog[attrs], 0, "a_pos");
  glBindAttribLocation(s_prog[attrs], 1, "a_col");
  for (i = 2; i < attrs; i++) {
    snprintf(src, sizeof src, "a_k%d", i);
    glBindAttribLocation(s_prog[attrs], i, src);
  }
  glLinkProgram(s_prog[attrs]);
}

/* the picture on the screen, one pixel a pixel */
static void show(void) {
  static const float q[8] = {-1, -1, 1, -1, -1, 1, 1, 1};
  int i;
  glBindFramebuffer(GL_FRAMEBUFFER, 0);
  glViewport(0, 0, W, H);
  glUseProgram(s_show);
  glBindTexture(GL_TEXTURE_2D, s_tex);
  glBindBuffer(GL_ARRAY_BUFFER, 0);
  for (i = 1; i < 6; i++)
    glDisableVertexAttribArray(i);
  glEnableVertexAttribArray(0);
  glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 0, q);
  glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
  vglSwapBuffers(GL_FALSE);
}

/* The picture held on the screen until v3k_run.sh has grabbed it as win-ID.png. */
static void hold(int id) {
  SceIoStat st;
  FILE *f;
  int ms;
  for (ms = 0; ms < 4; ms++)
    show();
  if (!s_hold)
    return;
  f = fopen(DIR "/hold.req", "w");
  if (!f)
    return;
  fprintf(f, "%d\n", id);
  fclose(f);
  for (ms = 0; ms < s_hold && sceIoGetstat(DIR "/hold.ack", &st) < 0; ms += 16)
    show();
  sceIoRemove(DIR "/hold.ack");
}

/* triangle t's colour: never the background's (0, 0, 0) */
static void colour(int t, int frame, uint8_t c[3]) {
  const uint32_t h = (uint32_t)(t * 2654435761u) ^ (uint32_t)(frame * 40503u);
  c[0] = (uint8_t)(64 + (h >> 24) % 192);
  c[1] = (uint8_t)(64 + (h >> 13 & 255) % 192);
  c[2] = (uint8_t)(64 + (h >> 5 & 255) % 192);
}

static void fill(int tris, int stride, int frame) {
  int t, v, i;
  for (t = 0; t < tris; t++) {
    const int x = EDGE + t % COLS * CELL, y = EDGE + t / COLS * CELL;
    uint8_t c[3];
    colour(t, frame, c);
    for (v = 0; v < 3; v++) {
      Vert *p = (Vert *)(s_mem + (t * 3 + v) * stride);
      p->pos[0] = (int16_t)(x + (v == 1) * CELL);
      p->pos[1] = (int16_t)(y + (v == 2) * CELL);
      memcpy(p->col, c, 3);
      p->col[3] = 255;
      for (i = 0; i < 4; i++)
        memset(p->k[i], K, 4);
    }
  }
}

static void pointers(const Case *c, int stride, int first) {
  const uintptr_t at = (uintptr_t)first * stride;
  int i;
  glVertexAttribPointer(0, 2, GL_SHORT, GL_FALSE, stride, (void *)at);
  glVertexAttribPointer(1, 4, GL_UNSIGNED_BYTE, GL_TRUE, stride, (void *)(at + 4));
  for (i = 2; i < c->attrs; i++)
    glVertexAttribPointer(i, 4, GL_UNSIGNED_BYTE, GL_FALSE, stride, (void *)(at + 4 * i));
}

/* the bytes Vita3K copies for a draw whose highest vertex is `top` */
static uint64_t copied(const Case *c, int stride, int top) {
  uint64_t n = 0;
  int i;
  for (i = 0; i < c->attrs; i++)
    n += ((uint64_t)top * stride + 4 * i + 4 + 15) & ~15u; /* its ring's 16 B steps */
  return n;
}

static uint64_t draw(const Case *c, int stride, int t0, int t1) {
  static GLint first[MAX_V / 3];
  static GLsizei count[MAX_V / 3];
  const int n = t1 - t0, idx = c->path[0] != 'a' && c->path[0] != 'm';
  const int wide = !strcmp(c->path, "client32");
  uint16_t *s = (uint16_t *)s_ix;
  uint64_t bytes = 0;
  int d, t, k;
  for (d = 0; d < c->draws; d++) {
    const int a = t0 + (int)((int64_t)n * d / c->draws), b = t0 + (int)((int64_t)n * (d + 1) / c->draws);
    int m = 0, top = 0, from = a, step = 1, to = b, base = 0;
    if (!idx) {
      first[d] = a * 3;
      count[d] = (b - a) * 3;
      bytes += copied(c, stride, count[d] - 1);
      if (c->path[0] == 'a')
        glDrawArrays(GL_TRIANGLES, first[d], count[d]);
      continue;
    }
    if (c->rebase) {
      base = a * 3;
      pointers(c, stride, base);
    } else {
      from = t0 + d, step = c->draws, to = t1;
    }
    for (t = from; t < to; t += step)
      for (k = 0; k < 3; k++) {
        top = t * 3 + k - base;
        if (wide)
          s_ix[m++] = (uint32_t)top;
        else
          s[m++] = (uint16_t)top;
      }
    bytes += copied(c, stride, top);
    if (c->path[0] == 'b') {
      glBufferData(GL_ELEMENT_ARRAY_BUFFER, m * 2, s, GL_STREAM_DRAW);
      glDrawElements(GL_TRIANGLES, m, GL_UNSIGNED_SHORT, 0);
    } else {
      glDrawElements(GL_TRIANGLES, m, wide ? GL_UNSIGNED_INT : GL_UNSIGNED_SHORT, s_ix);
    }
    memset(s_ix, 0, m * (wide ? 4 : 2)); /* the array is the next draw's now */
  }
  if (c->path[0] == 'm')
    glMultiDrawArrays(GL_TRIANGLES, first, count, c->draws);
  return bytes;
}

/* the cells whose pixel is not what it should be; flip: rows from the bottom */
static int wrong(const Case *c, int t0, int t1, int frame, int flip, int *missing) {
  int t, bad = 0;
  *missing = 0;
  for (t = 0; t < COLS * ROWS; t++) {
    const int x = EDGE + t % COLS * CELL + 1, y = EDGE + t / COLS * CELL + 1;
    const uint8_t *p = s_px + ((flip ? H - 1 - y : y) * W + x) * 4;
    uint8_t w[3] = {0, 0, 0};
    if (t >= t0 && t < t1)
      colour(t, c->stat ? 0 : frame, w);
    if (abs(p[0] - w[0]) > 1 || abs(p[1] - w[1]) > 1 || abs(p[2] - w[2]) > 1) {
      bad++;
      *missing += !p[0] && !p[1] && !p[2];
    }
  }
  return bad;
}

static int run(const Case *c, int id) {
  const int stride = c->stat ? 32 : 28, tris = c->verts / 3;
  const int split = 32768 / 3; /* triangles wholly below 32,768 */
  int t0 = 0, t1 = tris, r, f, i, frame = 0, worst = 0, lost = 0, passed = 0;
  uint64_t bytes = 0, us = 0, at;
  if (c->part == 1)
    t1 = split;
  else if (c->part == 2)
    t0 = split + 1;
  glFinish();
  glBindBuffer(GL_ARRAY_BUFFER, s_vb);
  if (c->stat) {
    fill(tris, stride, 0);
    glBufferData(GL_ARRAY_BUFFER, tris * 3 * stride, s_mem, GL_STATIC_DRAW);
  }
  for (r = 0; r < REPEATS; r++) {
    int m0, m1, b0, b1;
    for (f = 0; f < c->frames; f++, frame++) {
      glBindFramebuffer(GL_FRAMEBUFFER, s_fbo);
      glViewport(0, 0, W, H);
      glClearColor(0, 0, 0, 1);
      glClear(GL_COLOR_BUFFER_BIT);
      glUseProgram(s_prog[c->attrs]);
      glBindBuffer(GL_ARRAY_BUFFER, s_vb);
      if (!c->stat) {
        fill(tris, stride, frame);
        glBufferData(GL_ARRAY_BUFFER, tris * 3 * stride, s_mem, GL_STREAM_DRAW);
      }
      pointers(c, stride, 0);
      for (i = 0; i < 6; i++)
        (i < c->attrs ? glEnableVertexAttribArray : glDisableVertexAttribArray)(i);
      glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, c->path[0] == 'b' ? s_ib : 0);
      at = sceKernelGetProcessTimeWide();
      bytes = draw(c, stride, t0, t1);
      if (c->finish)
        glFinish();
      us += sceKernelGetProcessTimeWide() - at;
      show();
    }
    hold(id * 10 + r);
    glFinish();
    glBindFramebuffer(GL_FRAMEBUFFER, s_fbo);
    glReadPixels(0, 0, W, H, GL_RGBA, GL_UNSIGNED_BYTE, s_px);
    b0 = wrong(c, t0, t1, frame - 1, 0, &m0);
    b1 = wrong(c, t0, t1, frame - 1, 1, &m1);
    if (b1 < b0)
      b0 = b1, m0 = m1;
    if (b0 > worst)
      worst = b0, lost = m0;
    passed += b0 == 0;
  }
  say("%s %02d %-14s %-8s %s verts=%d draws=%d attrs=%d part=%d finish=%d rebase=%d frames=%d copy=%u KB  "
      "wrong %d of %d (%d of them empty), %d of %d pictures right, %u us a frame",
      passed == REPEATS ? "PASS" : lost == t1 - t0 ? "NONE" : "FAIL", id, c->name, c->path, c->stat ? "static" : "stream", tris * 3,
      c->draws, c->attrs, c->part, c->finish, c->rebase, c->frames,
      (unsigned)(bytes >> 10), worst, t1 - t0, lost,
      passed, REPEATS, c->finish ? (unsigned)(us / (REPEATS * c->frames)) : 0);
  /* NONE: nothing read back at all (Vita3K): the grabs decide */
  return passed == REPEATS;
}

int main(void) {
  static Case cs[96];
  char line[200];
  int i, n = 0, ok = 0;
  FILE *f;
  s_log = fopen(DIR "/drawpath.log", "w");
  if (!s_log)
    return sceKernelExitProcess(1);
  f = fopen(DIR "/config.txt", "r");
  while (f && n < 96 && fgets(line, sizeof line, f)) {
    Case *c = &cs[n];
    char buf[12] = "", *o;
    if (sscanf(line, "shot_hold=%d", &s_hold) == 1)
      continue;
    if (sscanf(line, "case=%39s %11s %11s %d %d", c->name, c->path, buf, &c->verts, &c->draws) != 5)
      continue;
    c->stat = !strcmp(buf, "static");
    c->attrs = 6, c->frames = 12;
    if ((o = strstr(line, "attrs=")))
      c->attrs = atoi(o + 6);
    if ((o = strstr(line, "part=")))
      c->part = o[5] == 'l' ? 1 : o[5] == 'h' ? 2 : 0;
    if ((o = strstr(line, "finish=")))
      c->finish = atoi(o + 7);
    if ((o = strstr(line, "frames=")))
      c->frames = atoi(o + 7);
    if ((o = strstr(line, "rebase=")))
      c->rebase = atoi(o + 7);
    if (c->verts > MAX_V || c->verts < 3 || c->draws < 1 || c->draws > c->verts / 3 || c->attrs < 2 ||
        c->attrs > 6 || c->frames < 1 || (c->part && c->verts <= 32768 + 6)) {
      say("bad case: %s", line);
      continue;
    }
    n++;
  }
  if (f)
    fclose(f);

  vglSetupRuntimeShaderCompiler(SHARK_OPT_DEFAULT, 0, 0, 0);
  vglInitExtended(0, W, H, 16 << 20, SCE_GXM_MULTISAMPLE_NONE);
  vglWaitVblankStart(GL_TRUE);
  for (i = 2; i <= 6; i++)
    program(i);
  s_show = glCreateProgram();
  glAttachShader(s_show, shader(GL_VERTEX_SHADER,
                                "attribute vec2 a_pos;\nvarying vec2 v_uv;\nvoid main() {\n"
                                "  v_uv = a_pos * 0.5 + 0.5;\n  gl_Position = vec4(a_pos, 0.0, 1.0);\n}\n"));
  glAttachShader(s_show, shader(GL_FRAGMENT_SHADER,
                                "precision mediump float;\nuniform sampler2D s_t;\nvarying vec2 v_uv;\n"
                                "void main() { gl_FragColor = vec4(texture2D(s_t, v_uv).rgb, 1.0); }\n"));
  glBindAttribLocation(s_show, 0, "a_pos");
  glLinkProgram(s_show);
  glGenBuffers(1, &s_vb);
  glGenBuffers(1, &s_ib);
  glGenTextures(1, &s_tex);
  glBindTexture(GL_TEXTURE_2D, s_tex);
  glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, W, H, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
  glGenFramebuffers(1, &s_fbo);
  glBindFramebuffer(GL_FRAMEBUFFER, s_fbo);
  glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, s_tex, 0);
  glDisable(GL_CULL_FACE);
  glDisable(GL_DEPTH_TEST);
  glDisable(GL_BLEND);
  say("drawpath: %d cases, vitaGL %s", n, (const char *)glGetString(GL_VERSION));
  for (i = 0; i < n; i++)
    ok += run(&cs[i], i + 1);
  say("drawpath: %d of %d cases right; done, exiting", ok, n);
  fclose(s_log);
  return sceKernelExitProcess(0);
}
