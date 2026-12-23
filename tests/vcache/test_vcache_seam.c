/* The border between the CPU's terrain and the GPU's (#357, psx_vcache.h's
 * notes): two different points on one pixel have no exact place under its
 * key, so their polygons' corners there are drawn on the whole pixel. In a
 * list with a packet for the GPU each corner of a noted face must be drawn at
 * its own place; everything else exactly as without the notes: other lists,
 * the presenter's buffer, faces not noted, corners at the eye or past the
 * GTE's range, and every corner that had its place already.
 *
 * vcache.c itself, driven through gte_native.h's RTPS and psx_vcache_poly.
 * VC_SEAM_MUTANT=6 (vcache.c VH_MUTANT): the corners stay on the whole pixel;
 * the test must fail. */
#include <math.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "gte_native.h"
#include "psx_gpu.h"
#include "psx_vcache.h"

static GrVertex s_vb[MAX_VERTEX_BUFFER_SIZE], s_other[6];
static PsxGpuWalk s_gw;
PsxGpuWalk *psx_gpu_game_walk(void) {
  s_gw.vb = s_vb;
  return &s_gw;
}
void PsyX_Log(const char *fmt, ...) { (void)fmt; }
int g_vh_test_mutant;
void vh_test_delay(void) {}
void vh_test_pause(int where) { (void)where; }

static int s_fail, s_checks;
#define CHECK(c, ...)                                                                              \
  do {                                                                                             \
    s_checks++;                                                                                    \
    if (!(c) && s_fail++ < 20) {                                                                   \
      printf("FAIL ");                                                                             \
      printf(__VA_ARGS__);                                                                         \
      putchar('\n');                                                                               \
    }                                                                                              \
  } while (0)

enum { H = 341, OFX = 256, OFY = 120, REC = 14 };

static NgteProj proj(void) { /* the terrain's: no translation */
  NgteProj p;
  memset(&p, 0, sizeof p);
  p.r11 = p.r22 = p.r33 = 4096;
  p.ofx = OFX << 16, p.ofy = OFY << 16;
  p.h = H;
  p.dqa = -100, p.dqb = 0x1400000;
  ngte_proj_regen(&p);
  return p;
}

typedef struct {
  int n, noted;
  int v[4][3]; /* in the record's order */
} Face;
static uint32_t s_pool[4096]; /* native_draw's records */

static int s_presenter; /* the notes and the walk are the presenter's (#358) */

/* A frame: every face projected, its record written and noted (as env_hand.c
 * does), then each walked into vb: side[f][k], the answers in vertex order */
static void frame(const Face *f, int nf, int notes, int walk, GrVertex *vb, VCacheVert side[][6], short key[][4][2]) {
  static const int k_order[4] = {0, 1, 3, 2}; /* native_draw.c's, a quad's corners to the walk's */
  const NgteProj p = proj();
  const int rows[9] = {p.r11, p.r12, p.r13, p.r21, p.r22, p.r23, p.r31, p.r32, p.r33};
  uint32_t *r = s_pool + 100;
  int i, k;
  psx_vcache_ot_done();
  if (notes)
    (s_presenter ? pres_vc_notes_begin : psx_vc_notes_begin)(s_pool, sizeof s_pool, r, rows, p.ofx, p.ofy, p.h);
  for (i = 0; i < nf; i++, r += REC) {
    struct VcNote *const note =
        notes && f[i].noted ? psx_vc_note_face(s_presenter ? g_pres_vc_note : g_vc_note, r + 3) : NULL;
    for (k = 0; k < f[i].n; k++) {
      const uint32_t vxy = (uint32_t)(f[i].v[k][0] & 0xFFFF) | (uint32_t)f[i].v[k][1] << 16;
      const uint32_t vz = (uint32_t)(f[i].v[k][2] & 0xFFFF);
      const NgteRtp t = ngte_rtps_w(&p, vxy, vz);
      r[3 + 3 * k] = t.sxy;
      key[i][k][0] = (short)t.sxy, key[i][k][1] = (short)(t.sxy >> 16);
      if (note)
        note->vxy[k] = vxy, note->vz[k] = (int16_t)vz;
    }
  }
  if (notes)
    (s_presenter ? pres_vc_notes_end : psx_vc_notes_end)(r);
  *(s_presenter ? &g_psx_own_noted : &s_gw.noted) = walk;
  psx_vc_ctx("EnvDraw", 0, 0, (uintptr_t)s_pool, (uintptr_t)(s_pool + 4096), 0);
  for (i = 0, r = s_pool + 100; i < nf; i++, r += REC) {
    short *xy[4];
    for (k = 0; k < f[i].n; k++)
      xy[k] = (short *)&r[3 + 3 * (f[i].n == 4 ? k_order[k] : k)];
    memset(vb, 0, sizeof *vb * 6);
    memset(side[i], 0, sizeof side[i]);
    psx_vcache_poly(vb, xy, f[i].n, side[i]);
  }
  s_gw.noted = g_psx_own_noted = 0;
}

/* corner k's answers of a face against its exact place (exact) or the middle
 * of its pixel */
static void at(const char *what, const Face *f, int k, const VCacheVert *side, const short *key, int exact) {
  static const int tri[3] = {0, 1, 2}, quad[6] = {0, 1, 2, 1, 2, 3}; /* the record's corner of each vertex */
  const double x = OFX + f->v[k][0] * (double)H / f->v[k][2] - key[0] - 0.5;
  const double y = OFY + f->v[k][1] * (double)H / f->v[k][2] - key[1] - 0.5;
  int j, seen = 0;
  for (j = 0; j < (f->n == 4 ? 6 : 3); j++) {
    if ((f->n == 4 ? quad : tri)[j] != k)
      continue;
    seen++;
    if (exact)
      CHECK(fabs(side[j].dx - x) < 0.005 && fabs(side[j].dy - y) < 0.005, "%s: corner %d at %.4f %.4f, want %.4f %.4f",
            what, k, side[j].dx, side[j].dy, x, y);
    else
      CHECK(side[j].dx == 0 && side[j].dy == 0, "%s: corner %d at %.4f %.4f, want the whole pixel", what, k,
            side[j].dx, side[j].dy);
  }
  CHECK(seen, "%s: corner %d not drawn", what, k);
}

int main(void) {
  /* the first corner of each on one pixel, from different points: a quad and a
   * triangle, their others alone on theirs */
  static const Face two[2] = {
      {4, 1, {{103, 51, 1000}, {400, 60, 1000}, {110, 300, 1010}, {410, 310, 1020}}},
      {3, 1, {{207, 103, 2003}, {-500, 90, 2000}, {90, -400, 2100}}},
  };
  const char *const mu = getenv("VC_SEAM_MUTANT");
  VCacheVert a[4][6], b[4][6];
  short key[4][4][2];
  int i, k;
  g_vh_test_mutant = mu ? atoi(mu) : 0;
  unsetenv("VC_HELPER");
  psx_vcache_enable(2);
  psx_vcache_ot_done();

  /* without notes: on the whole pixel, the others exact */
  frame(two, 2, 0, 0, s_vb, a, key);
  CHECK(!memcmp(key[0][0], key[1][0], 4), "not one pixel: %d %d and %d %d", key[0][0][0], key[0][0][1], key[1][0][0],
        key[1][0][1]);
  for (i = 0; i < 2; i++)
    for (k = 0; k < two[i].n; k++)
      at("no notes", &two[i], k, a[i], key[i][k], k != 0);

  /* noted, and the list has a packet: every corner at its place, the others'
   * answers and every depth to the bit */
  frame(two, 2, 1, 1, s_vb, b, key);
  for (i = 0; i < 2; i++)
    for (k = 0; k < two[i].n; k++)
      at("noted", &two[i], k, b[i], key[i][k], 1);
  for (i = 0; i < 2; i++)
    for (k = 0; k < (two[i].n == 4 ? 6 : 3); k++) {
      CHECK(a[i][k].w == b[i][k].w, "face %d vertex %d: its depth changed", i, k);
      CHECK(k == 0 || !memcmp(&a[i][k], &b[i][k], sizeof a[i][k]), "face %d vertex %d: changed", i, k);
    }

  /* noted, but the list has none; or another buffer than the game's */
  frame(two, 2, 1, 0, s_vb, b, key);
  CHECK(!memcmp(a, b, sizeof(VCacheVert) * 9), "a list without a packet changed");
  s_gw.noted = 1;
  frame(two, 2, 1, 1, s_other, b, key);
  at("another buffer", &two[0], 0, b[0], key[0][0], 0);
  at("another buffer", &two[1], 0, b[1], key[1][0], 0);

  /* the in-between frame: its own notes for its own buffer, and neither side
   * takes the other's */
  {
    VcNoteStats before;
    psx_vc_ctx("EnvDraw", 0, 0, (uintptr_t)s_pool, (uintptr_t)(s_pool + 4096), 0);
    g_psx_own_noted = 1;
    frame(two, 2, 1, 0, s_other, b, key); /* (the game's notes) */
    at("the game's notes, in-between", &two[0], 0, b[0], key[0][0], 0);
    s_presenter = 1;
    before = g_vc_note_stats;
    frame(two, 2, 1, 1, s_other, b, key);
    for (i = 0; i < 2; i++)
      for (k = 0; k < two[i].n; k++)
        at("in-between", &two[i], k, b[i], key[i][k], 1);
    CHECK(!memcmp(&before, &g_vc_note_stats, sizeof before) && g_pres_vc_note_stats.fixed == 2,
          "in-between: the game's counts moved, or %u corners given their place", g_pres_vc_note_stats.fixed);
    frame(two, 2, 1, 0, s_other, b, key);
    at("in-between, a list without a packet", &two[0], 0, b[0], key[0][0], 0);
    frame(two, 2, 1, 1, s_vb, b, key);
    at("in-between notes, the game's buffer", &two[0], 0, b[0], key[0][0], 0);
    s_presenter = 0;
  }

  /* a face not noted beside one that is; and last frame's notes forgotten */
  {
    Face t[2] = {two[0], two[1]};
    t[0].noted = 0;
    frame(t, 2, 1, 1, s_vb, b, key);
    at("not noted", &t[0], 0, b[0], key[0][0], 0);
    at("beside one not noted", &t[1], 0, b[1], key[1][0], 1);
    t[1].noted = 0;
    frame(t, 2, 1, 1, s_vb, b, key);
    at("last frame's note", &t[0], 0, b[0], key[0][0], 0);
    at("last frame's note", &t[1], 0, b[1], key[1][0], 0);
  }

  /* corners with no place: at the eye, behind it, past the GTE's range */
  {
    static const int bad[3][3] = {{-10, 20, 100}, {-10, 20, -50}, {9000, 20, 400}};
    for (i = 0; i < 3; i++) {
      Face t[2] = {two[0], two[1]};
      memcpy(t[1].v[1], bad[i], sizeof bad[i]);
      frame(t, 2, 0, 0, s_vb, a, key);
      frame(t, 2, 1, 1, s_vb, b, key);
      CHECK(!memcmp(&a[1][1], &b[1][1], sizeof a[1][1]), "corner %d %d %d changed", bad[i][0], bad[i][1], bad[i][2]);
    }
  }

  /* faces past the room are counted, and those before stay right */
  {
    static uint32_t rec[(VC_NOTE_FACES + 8) * REC];
    const NgteProj p = proj();
    const int rows[9] = {p.r11, 0, 0, 0, p.r22, 0, 0, 0, p.r33};
    VcNotes *s;
    psx_vc_notes_begin(s_pool, sizeof s_pool, rec, rows, p.ofx, p.ofy, p.h);
    s = g_vc_note;
    for (i = 0; i < VC_NOTE_FACES + 8; i++)
      CHECK((psx_vc_note_face(s, rec + i * REC) != NULL) == (i < VC_NOTE_FACES), "face %d", i);
    CHECK(s->nf == VC_NOTE_FACES && s->full == 8, "%u faces noted, %u past the room", s->nf, s->full);
    psx_vc_notes_end(rec);
  }
  printf("test_vcache_seam: %s (%d checks, %d failed)\n", s_fail ? "FAILED" : "passed", s_checks, s_fail);
  return s_fail != 0;
}
