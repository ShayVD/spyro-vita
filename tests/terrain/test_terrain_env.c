/* The terrain's vertex stage in C (src/platform/common/terrain_mesh.c, #356)
 * against the game's renderer, func_800258F0 (src/game/env_hand.c), run for
 * real: every level of the user's disc, one sector a call, from cameras put
 * at random among the level's vertices and turned by the game's own
 * CameraUpdateMatrices. What the game stored (its primitives, the ordering
 * table slot each went into, its table of drawn faces) is compared with what
 * the stage makes of the same face:
 *
 *   slot, fog row   the ordering table and the palette in the primitive
 *   band            the faces the game cut up (its table says 2 or 4)
 *   drawn or not    the winding, the far limit
 *   places, colours, texture corners   the primitive's words
 *   near faces      which it cuts and how, and each piece's slot, places,
 *                   colours and texture corners (#359), as terrain_claim and
 *                   terrain_place make them
 *
 *   test_terrain_env WAD.WAD [-c CAMERAS] [-l LEVEL] [-m MUTANT]
 * Exit 77 without the file. */
#include "mips2c_rt.h"
#include "psx_arena.h"
#include "psx_mem.h"
#include "psx_terrain.h"
#include "wad.h"

int g_terrain_mutant, g_terrain_test_verts, g_terrain_test_places;

extern char g_Camera[], g_Environment[], g_EnvironmentAnimations[], g_SkipLowPolyWorld[], g_WorldOT[];
extern char D_8006FCF4[], D_800757B0[];
extern int g_native_draw, g_fast_render, g_present_narrow;
extern P32F(uint32_t *) s1_scratch_relocs[];
extern unsigned char g_render_work[1024];
void CameraUpdateMatrices(void);
void SetGeomOffset(int ofx, int ofy);
void SetGeomScreen(int h);
u32 func_800258F0(u32, u32, u32, u32, u32, u32, u32, u32);

#define W(p, off) (*(u32 *)((char *)(p) + (off)))
#define ADDR(p) ((u32)(uintptr_t)P32_ENC(p))

/* overlay space, all of it free here */
enum { AT_LEVEL = 0x80090000u, AT_TABLE = 0x80180000u, AT_PRIMS = 0x80190000u, AT_OT = 0x801F0000u };
enum { SLOTS = 2048 };

/* port.c's start, as far as the renderer needs it: the data labels' values
 * and the subdivision tables' scratchpad addresses */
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
  g_native_draw = 0; /* the primitives as the PS1's */
  g_fast_render = 3; /* env_hand.c's */
  SetGeomOffset(256, 120);
  SetGeomScreen(341);
}

/* ---- counts ---- */

typedef struct {
  unsigned faces;               /* drawn whole by the game */
  unsigned slot1, slot2;        /* its slot one off, more off */
  int lean;                     /* ... further less nearer */
  unsigned plain;               /* off the slot without the game's borrow (depth4) */
  unsigned model;               /* the game's slot is not depth4's */
  float worst;                  /* the largest error of zsum, against that */
  unsigned row;                 /* another fog row */
  unsigned missed, missed_in;   /* the stage drops it; ... inside its band */
  unsigned place, colour, uv, centre; /* words that differ */
  unsigned back;                /* shown by the game, facing away in the stage */
  unsigned half;                /* a quad with one half facing away */
} Drawn;
typedef struct {
  unsigned n;     /* faces the game cut up */
  unsigned twice; /* the stage draws them too, */
  unsigned wrong; /* ... past the slack */
  unsigned hidden; /* the game left out, for the way they face */
  unsigned shown;  /* ... of which the stage shows the front */
  unsigned half;   /* ... of which one half's */
} Other;
/* The LP's near limit, by the game's own depths: faces up to 0x20 slots short
 * of it, */
static struct {
  unsigned n, drop; /* ... of which it drops those with no corner past it */
  unsigned wrong;   /* the stage says otherwise, */
  unsigned edge;    /* ... with the face's mean on the limit itself */
} s_near;
/* The near faces */
static struct {
  unsigned faces, own, tris; /* cut up by the game, the packet's too; ... with pictures of their own, triangles */
  unsigned missed, kind; /* in the picture and not the packet's; cut another way */
  unsigned finer;        /* whole in the game, for the corners behind the camera it counts as 0 */
  unsigned pieces, lost; /* pieces well inside the picture; ... that the game has no primitive for */
  unsigned slot1, slot2; /* ... in the next slot, farther off */
  unsigned others;       /* the game's quads in the picture that no piece is */
  unsigned room;         /* sectors without room */
} s_cut;
static Drawn s_hp, s_lp, s_lp_float;
static Other s_oh, s_ol;
static unsigned s_sectors, s_close, s_calls;

/* ---- one sector ---- */

static uint32_t s_seed = 356;
static int rnd(int n) { /* 0..n-1 */
  s_seed = s_seed * 1103515245u + 12345u;
  return (int)((s_seed >> 8) % (uint32_t)n);
}

static short s_slot[0x10000 / 4]; /* by the primitive's word: its slot, -1 none */

/* The game draws the table's one sector. Returns the primitives' end. */
static u32 draw(int low) {
  u32 *const ot = PSX_ARENA(AT_OT);
  const u32 base = ADDR(PSX_ARENA(AT_PRIMS));
  u32 end;
  int i;
  W(D_800757B0, 0) = base;
  W(g_SkipLowPolyWorld, 0) = !low;
  func_800258F0((u32)-1, 0, 0, 0, 0, 0, 0, 0);
  s_calls++;
  end = W(D_800757B0, 0);
  if (end == base)
    return end;
  if ((end - base) / 4 > sizeof s_slot / sizeof *s_slot) {
    printf("terrain env FAIL: %u bytes of primitives\n", end - base);
    exit(1);
  }
  memset(s_slot, 0xFF, (end - base) / 2);
  for (i = 0; i < SLOTS; i++) {
    u32 p = ot[i * 2 + 1];
    const u32 last = ot[i * 2];
    if (!last)
      continue;
    for (;;) {
      s_slot[(p - base) / 4] = (short)i;
      if (p == last)
        break;
      p = ADDR((void *)MEM_OT_NEXT(*(u32 *)P32_DEC(p)));
    }
    ot[i * 2] = ot[i * 2 + 1] = 0;
  }
  return end;
}

/* Twice the area on the screen, in square pixels, clockwise positive */
static float turn(const TerrainVsOut *a, const TerrainVsOut *b, const TerrainVsOut *c) {
  const float ax = a->pos[0] / a->pos[3], ay = a->pos[1] / a->pos[3];
  return -((b->pos[0] / b->pos[3] - ax) * (c->pos[1] / c->pos[3] - ay) -
           (c->pos[0] / c->pos[3] - ax) * (b->pos[1] / b->pos[3] - ay)) * 256 * 120;
}
/* What cutting the corners to whole pixels can do to that: a pixel over the
 * face's width and height */
static float thin(const TerrainVsOut *o, int n) {
  float lo[2] = {1e9f, 1e9f}, hi[2] = {-1e9f, -1e9f};
  int k, a;
  for (k = 0; k < n; k++)
    for (a = 0; a < 2; a++) {
      const float x = o[k].pos[a] / o[k].pos[3] * (a ? 120 : 256);
      if (x < lo[a]) lo[a] = x;
      if (x > hi[a]) hi[a] = x;
    }
  return 2 * (hi[0] - lo[0] + hi[1] - lo[1]) + 2;
}

/* All the corners past one side of the picture, or nearly */
static int outside(const TerrainVsOut *o, int n) {
  int out[4] = {0, 0, 0, 0}, k;
  for (k = 0; k < n; k++) {
    const float x = o[k].pos[0] / o[k].pos[3], y = o[k].pos[1] / o[k].pos[3];
    out[0] += x < -0.98f, out[1] += x > 0.98f, out[2] += y < -0.98f, out[3] += y > 0.98f;
  }
  return out[0] == n || out[1] == n || out[2] == n || out[3] == n;
}

/* The face's largest and smallest triangle that way, as the index buffer has
 * them: *at is the next index of the face's class, first the vertex number of
 * its corner 0. */
static void turns(const TerrainMesh *m, uint32_t *at, uint32_t first, const TerrainVsOut *o, int n, float *most,
                  float *least) {
  int k;
  for (k = 0; k < n - 2; k++, *at += 3) {
    const uint16_t *const t = m->idx + *at;
    float a;
    if (t[0] - first >= (uint32_t)n || t[1] - first >= (uint32_t)n || t[2] - first >= (uint32_t)n) {
      printf("terrain env FAIL: a triangle of another face\n");
      exit(1);
    }
    a = turn(&o[t[0] - first], &o[t[1] - first], &o[t[2] - first]);
    if (k == 0 || a > *most) *most = a;
    if (k == 0 || a < *least) *least = a;
  }
}

/* The game's sum of a face's four corner depths, in whole numbers: each
 * corner through the GTE's third row and cut to a whole unit. Its vertex
 * word is x + (y << 16) (HighVertexXY, LowVXY), so a negative x takes one
 * from y; borrow 0 leaves that out. p: the corners' places, in units of
 * 1 / unit of the HP's. */
static int depth4(const int cam[3], const float *const *p, int n, int unit, int borrow) {
  const short *const r = (const short *)(g_Camera + 0xC);
  int k, sum = 0;
  for (k = 0; k < 4; k++) {
    const float *const q = p[n == 3 && k == 3 ? 2 : k];
    const int x = cam[1] - (int)q[1] / unit, y = cam[2] - (int)q[2] / unit, z = (int)q[0] / unit - cam[0];
    sum += (r[0] * x + r[1] * (y - (borrow && x < 0)) + r[2] * z) >> 12;
  }
  return sum;
}

/* The face's slot: the game's, the one its own numbers give (with the
 * face's bias, and without the borrow), and the stage's. */
static void slots(Drawn *d, int game, const int cam[3], const float *const *p, int n, int unit, int bias,
                  const TerrainVsOut *o) {
  const int e = (int)__builtin_floorf(o->slot) - game, scale = 128 / unit;
  const int with = depth4(cam, p, n, unit, 1), without = depth4(cam, p, n, unit, 0);
  const float err = __builtin_fabsf(o->zsum - (float)(without * unit));
  d->model += with / scale + bias != game;
  d->plain += without / scale + bias != (int)__builtin_floorf(o->slot);
  if (err > d->worst) d->worst = err;
  d->slot1 += e == 1 || e == -1;
  d->slot2 += e > 1 || e < -1;
  d->lean += e;
}

static int off_by(float x, float want, float most) { return !(__builtin_fabsf(x - want) <= most); }

/* One corner of the primitive, its x/y and its colour, against the stage's */
static void corner(Drawn *d, const TerrainVsOut *o, u32 xy, u32 rgb) {
  const float x = o->pos[0] / o->pos[3] * 256 + 256, y = 120 - o->pos[1] / o->pos[3] * 120;
  const int px = (short)xy, py = (short)(xy >> 16);
  int a, bad = 0;
  /* the GTE cuts x, y and z to whole units, then x and y to whole pixels; it
   * holds them to 11 bits */
  if (px > -1000 && px < 1000 && py > -1000 && py < 1000)
    d->place += off_by(x, (float)px + 0.5f, 1.5f) || off_by(y, (float)py + 0.5f, 1.5f);
  for (a = 0; a < 3; a++)
    bad |= off_by(o->rgb[a] * 255, (float)(rgb >> (8 * a) & 0xFF), 1.5f);
  d->colour += (unsigned)bad;
}

static void hp_sector(const TerrainView *v, const TerrainMesh *m, const TerrainSector *s, const uint8_t *sec,
                      const uint8_t *tex, const int cam[3]) {
  const u32 hi = le32(sec + 20);
  const uint8_t *face = sec + 28 + (hi >> 24) * 4 + (hi & 0xFF) * 4 + (hi >> 8 & 0xFF) * 8;
  const int faces = (int)(hi >> 16 & 0xFF);
  uint8_t *const seen = (uint8_t *)D_8006FCF4 + s->face_flags;
  const TerrainHpVertex *in = m->hp + s->hp.first;
  uint32_t at_idx[TERRAIN_CLASSES];
  u32 p = ADDR(PSX_ARENA(AT_PRIMS));
  int i, k;
  for (k = 0; k < TERRAIN_CLASSES; k++)
    at_idx[k] = s->idx[k].first;
  memset(seen, 0, (size_t)faces);
  if (draw(0) == p)
    return;
  for (i = 0; i < faces; i++, face += 16) {
    const u32 w0 = le32(face), t = le32(face + 8) & 0xFF, flags = le32(face + 12);
    const int n = (w0 >> 8 & 0xFF) != (w0 & 0xFF) ? 4 : 3, semi = t != 0xFF && (t & 0x80), flat = t == 0xFF;
    TerrainVsOut o[4];
    const float *at_v[4];
    float most, least;
    if (!semi) {
      for (k = 0; k < n; k++)
        terrain_vs_hp(v, in + k, &o[k]);
      turns(m, &at_idx[(flat ? TERRAIN_HP_FLAT : TERRAIN_HP_TEX) + (flags >> 2 & 1)], (uint32_t)(in - m->hp), o, n,
            &most, &least);
      in += n;
    }
    if (seen[i] == 1) { /* drawn whole: the next primitive is its */
      const u32 *const q = P32_DEC(p);
      const int slot = s_slot[(p - ADDR(PSX_ARENA(AT_PRIMS))) / 4], words = flat ? 2 : 3;
      static const int at4[4] = {0, 1, 3, 2}, at3[3] = {0, 1, 2};
      const int *const at = n == 4 ? at4 : at3;
      p += (u32)(1 + n * words) * 4;
      if (semi)
        continue;
      s_hp.faces++;
      for (k = 0; k < n; k++)
        at_v[k] = in[k - n].pos;
      slots(&s_hp, slot, cam, at_v, n, 1, in[-1].bias, &o[0]);
      if (o[0].keep != 1) { /* its vertices are all in one place */
        s_hp.missed++;
        s_hp.missed_in += o[0].zsum < 0x8000 - TERRAIN_BAND_SLACK;
        continue;
      }
      for (k = 0; k < n; k++)
        corner(&s_hp, &o[k], q[2 + at[k] * words], q[1 + at[k] * words]);
      if (!flat) {
        const u32 far_t = le32(tex + (t & 0x7F) * 16), near_t = le32(tex + (t & 0x7F) * 16 + 8);
        const u32 is_near = ((q[3] ^ near_t) >> 16) == 0;
        const int row = is_near ? 0 : (int)(q[3] >> 22) - (int)(far_t >> 22);
        s_hp.row += row != (int)o[0].row;
        for (k = 0; k < n; k++) {
          const u32 uv = q[3 + at[k] * 3], org = is_near ? near_t : far_t;
          s_hp.uv += (uv & 0xFF) - (org & 0xFF) != (u32)o[k].uv[0] ||
                     (uv >> 8 & 0xFF) - (org >> 8 & 0xFF) != (u32)o[k].uv[1];
        }
      }
      if (!(flags & 4)) {
        const float edge = thin(o, n);
        s_hp.back += most < -edge; /* the game shows it, the stage its back */
        s_hp.half += most > edge && least < -edge;
      }
    } else if (seen[i]) {
      if (semi)
        continue;
      s_oh.n++;
      s_oh.twice += o[0].keep == 1;
      s_oh.wrong += o[0].keep == 1 && o[0].zsum >= TERRAIN_CUT + TERRAIN_BAND_SLACK;
    } else if (!semi && !(flags & 4) && o[0].keep == 1) {
      /* not drawn: off the picture, or facing away */
      float edge;
      if (outside(o, n))
        continue;
      if (o[0].zsum > (float)0x8000 - TERRAIN_BAND_SLACK)
        continue;
      edge = thin(o, n);
      s_oh.hidden++;
      s_oh.shown += least > edge;
      s_oh.half += most > edge && least <= edge;
    }
  }
}

/* One of the game's primitives against a piece's vertices: the same texels
 * and colours, and its corners where the piece has them; the halvings cut to whole
 * units. moved: the corner that is a point the game moves on the screen
 * (GridCorrect: a quad's middle, or the four round it), or -1 */
static int is_piece(const u32 *q, int n, int moved, const TerrainHpVertex *v, const TerrainVsOut *o) {
  int k, a;
  for (k = 0; k < n; k++) {
    const TerrainPlace *const pl = &g_terrain_places[v[k].uv[1] / 64 * 8 + v[k].uv[0] / 64];
    const uint32_t *const rec = pl->b.rec[(v[k].uv[1] >> 5 & 1) * 2 + (v[k].uv[0] >> 5 & 1)];
    const u32 uv = q[3 + k * 3];
    if ((uv & 0xFF) != ((rec[0] + (v[k].uv[0] & 31u)) & 0xFF) ||
        (uv >> 8 & 0xFF) != (((rec[0] >> 8) + (v[k].uv[1] & 31u)) & 0xFF))
      return 0;
    if (k < 2 && ((uv ^ rec[k]) >> 16 & (k ? 0x1FF : 0xFFFF)))
      return 0;
    for (a = 0; a < 3; a++)
      if ((q[1 + k * 3] >> (8 * a) & 0xFF) != v[k].near_c[a])
        return 0;
    for (a = 0; a < 2 && k != moved; a++) {
      const int at = (short)(q[2 + k * 3] >> (16 * a));
      const float x = a ? 120 - o[k].pos[1] / o[k].pos[3] * 120 : o[k].pos[0] / o[k].pos[3] * 256 + 256;
      if (off_by(x, (float)at + 0.5f, 1.5f + 900 / o[k].pos[3]))
        return 0;
    }
  }
  return 1;
}

/* The sector's near faces, as a frame gets them, against what the game stored
 * for the same call */
static void near_sector(const TerrainView *v, const TerrainLevel *lv, const TerrainCamera *cam, int level, u32 at_sec, u32 i,
                        int depth, const uint8_t *sec) {
  static int tick;
  static uint32_t swaps;
  const u32 hi = le32(sec + 20), start = ADDR(PSX_ARENA(AT_PRIMS));
  const uint8_t *face = sec + 28 + (hi >> 24) * 4 + (hi & 0xFF) * 4 + (hi >> 8 & 0xFF) * 8;
  const int faces = (int)(hi >> 16 & 0xFF);
  const TerrainSector *s;
  const TerrainLevelMesh *l;
  static u32 prim[8192];
  static uint8_t used[8192];
  uint8_t *seen;
  TerrainPacket *p;
  uint32_t reach, f, at = 0;
  int claim, k, j, n, np = 0;
  u32 q, end;
  tick += 1;
  p = terrain_frame(lv, lv->hq - 16 * lv->tiles, level, tick, &claim);
  if (p && !claim) {
    terrain_frame_end(p);
    terrain_mesh_taken(p->mesh, p->serial, TERRAIN_READY);
    p = terrain_frame(lv, lv->hq - 16 * lv->tiles, level, ++tick, &claim);
  }
  if (!p || !claim) {
    printf("terrain env FAIL: no packet\n");
    exit(1);
  }
  l = p->mesh, s = &l->m.sec[i];
  p->cam = *cam;
  k = terrain_claim(p, lv, at_sec, i, 0, depth, &reach);
  if (k == TERRAIN_CLAIMED)
    p->hp[p->nhp++] = (uint8_t)i;
  s_cut.room += k != TERRAIN_CLAIMED;
  terrain_frame_end(p);
  terrain_place(p, swaps += 4, NULL);
  if (k != TERRAIN_CLAIMED)
    return;
  seen = (uint8_t *)D_8006FCF4 + s->face_flags;
  memset(seen, 0, (size_t)faces);
  end = draw(0);
  for (q = start; q < end && np < 8192;) {
    u32 words = *(const u32 *)P32_DEC(q) >> 24;
    if (!words) /* one that was too large, and cut again (SplitLast): it stays in its slot */
      words = *(const u32 *)P32_DEC(q + 4) >> 24 & 8 ? 12 : 9;
    used[np] = 0;
    prim[np++] = q;
    q += (words + 1) * 4;
  }
  f = l->face_at[i];
  for (j = 0; j < faces; j++, face += 16) {
    const u32 w0 = le32(face), t = le32(face + 8) & 0xFF;
    const TerrainCut *c = NULL;
    TerrainVsOut o[4];
    float least = 1e9f, lo = 1e9f;
    int shown, tri;
    n = (w0 >> 8 & 0xFF) != (w0 & 0xFF) ? 4 : 3;
    if (t != 0xFF && (t & 0x80))
      continue;
    at += (uint32_t)n;
    if (f == l->face_at[i + 1] || l->face[f].at != at - (uint32_t)n)
      continue; /* never cut */
    for (k = 0; (uint32_t)k < p->ncut; k++)
      if (p->cut[k].face == f)
        c = &p->cut[k];
    tri = n == 3;
    for (k = 0; k < n; k++) {
      terrain_vs_hp(v, &l->m.hp[s->hp.first + at - (uint32_t)n + (uint32_t)k], &o[k]);
      { /* the place, whatever the band */
        TerrainHpVertex w = l->m.hp[s->hp.first + at - (uint32_t)n + (uint32_t)k];
        w.nosub = 255;
        terrain_vs_hp(v, &w, &o[k]);
      }
      lo = o[k].pos[3] < lo ? o[k].pos[3] : lo;
    }
    f++;
    if (lo > 0x60 && !outside(o, n)) {
      const float a = turn(&o[0], &o[1], &o[tri ? 2 : 3]), b = tri ? a : turn(&o[1], &o[2], &o[3]);
      least = a < b ? a : b;
      if (l->face[f - 1].flags & TERRAIN_FACE_REV)
        least = -(a > b ? a : b);
      shown = least > thin(o, n) || (l->face[f - 1].flags & TERRAIN_FACE_2S);
    } else {
      shown = 0;
    }
    if (seen[j] == 1 || !seen[j]) {
      s_cut.finer += seen[j] == 1 && c && o[0].zsum < TERRAIN_CUT - TERRAIN_BAND_SLACK;
      continue;
    }
    if (!c) {
      s_cut.missed += shown && o[0].zsum < TERRAIN_CUT - TERRAIN_BAND_SLACK;
      continue;
    }
    s_cut.faces++, s_cut.tris += (unsigned)tri;
    s_cut.own += (c->flags & TERRAIN_CUT_OWN) != 0;
    if ((seen[j] == 4) != ((c->flags & TERRAIN_CUT_4) != 0)) {
      s_cut.kind += !(lo > TERRAIN_CUT4 - 2 && lo < TERRAIN_CUT4 + 2);
      continue;
    }
    for (k = 0; k < (c->flags & TERRAIN_CUT_4 ? 16 : 4); k++) {
      const TerrainHpVertex *const pv = terrain_hp(p, 1) + c->first + k * n;
      TerrainVsOut po[4];
      const int g4 = c->flags & TERRAIN_CUT_4, px = k % 4, py = k / 4;
      const int moved = tri ? -1 : g4 ? (py & 1 ? 0 : 2) + (px & 1 ? 0 : 1) : 3 - k;
      int m, in = 1, hit = -1, slot = 0;
      for (m = 0; m < n; m++) {
        terrain_vs_hp(v, pv + m, &po[m]);
        in &= po[m].keep == 1 && po[m].pos[3] > 0x60 && __builtin_fabsf(po[m].pos[0]) < po[m].pos[3] * 0.97f &&
              __builtin_fabsf(po[m].pos[1]) < po[m].pos[3] * 0.97f;
      }
      if (!in)
        continue;
      s_cut.pieces += (unsigned)shown;
      for (m = 0; m < np && hit < 0; m++) {
        const u32 *const g = P32_DEC(prim[m]);
        if (!used[m] && (g[0] >> 24 ? (int)(g[0] >> 24) == n * 3 : ((g[1] >> 24 & 8) != 0) == !tri) && s_slot[(prim[m] - start) / 4] >= 0 && is_piece(g, n, moved, pv, po)) {
          slot = s_slot[(prim[m] - start) / 4] - (int)__builtin_floorf(po[0].slot);
          if (abs(slot) <= 1)
            hit = m;
          else
            s_cut.slot2 += (unsigned)shown;
        }
      }
      if (hit < 0) {
        s_cut.lost += (unsigned)shown;
        continue;
      }
      used[hit] = 1;
      s_cut.slot1 += shown && slot != 0;
    }
  }
  /* the other way round: a quad with a near texture's page and colours, past
   * the faces drawn whole, which come first */
  for (j = k = 0; j < faces; j++)
    k += seen[j] == 1;
  for (; k < np; k++) {
    const u32 *const g = P32_DEC(prim[k]);
    int m, in = 1, near = 0, x0 = 512, x1 = 0, y0 = 256, y1 = 0, area;
    if (used[k] || g[0] >> 24 != 12 || (g[1] >> 24 & 2))
      continue;
    for (m = 0; m < 4; m++) {
      const int x = (short)g[2 + m * 3], y = (short)(g[2 + m * 3] >> 16);
      in &= x > 12 && x < 500 && y > 8 && y < 232;
      x0 = x < x0 ? x : x0, x1 = x > x1 ? x : x1, y0 = y < y0 ? y : y0, y1 = y > y1 ? y : y1;
    }
    /* (one seen from its edge isn't looked for above either) */
    area = ((short)g[5] - (short)g[2]) * ((short)(g[8] >> 16) - (short)(g[2] >> 16)) -
           ((short)g[8] - (short)g[2]) * ((short)(g[5] >> 16) - (short)(g[2] >> 16));
    in &= abs(area) > 16 * (x1 - x0 + y1 - y0);
    for (m = 0; (uint32_t)m < p->nblock; m++)
      for (j = 0; j < 4; j++)
        near |= ((g[3] ^ p->block[m].rec[j][0]) >> 16) == 0 && ((g[6] ^ p->block[m].rec[j][1]) >> 16) == 0;
    if (in && near)
      s_cut.others++;
  }
}

/* The near limit of one LP face as DrawLowSectors takes it, from the depths
 * it left in the scratchpad: z the four corners'. 1: the stage's answer is
 * another */
static int near_limit(const u32 z[4], int bias, const TerrainVsOut *o) {
  const int near = (0x8000 >> 7) - 0x20, fade = bias + (int)((z[0] + z[1] + z[2] + z[3]) >> 5) - near;
  const u32 d = (u32)(near - bias) * 8;
  int drop = fade < 0 && fade + 0x20 <= 0;
  if (z[0] == 0 || z[1] == 0 || z[2] == 0 || z[3] == 0)
    return 0; /* (cut off at the camera) */
  if (!drop && fade < 0) {
    s_near.n++;
    drop = z[0] < d && z[1] < d && z[2] < d && z[3] < d;
    s_near.drop += (unsigned)drop;
  }
  if ((o->keep == 1) == !drop || o->zsum > 0x40000 - 512)
    return 0;
  if (fade + 0x20 == 0 || fade + 0x20 == 1)
    s_near.edge++;
  else
    s_near.wrong++;
  return 1;
}

/* The LP's faces have no table of what was drawn. The primitives are in the
 * faces' order, so each is the next face with its corners and colours. */
static void lp_sector(const TerrainView *v, const TerrainView *vf, const TerrainMesh *m, const TerrainSector *s,
                      uint8_t *sec, const int cam[3]) {
  const u32 lo = le32(sec + 16), start = ADDR(PSX_ARENA(AT_PRIMS));
  const uint8_t *const col = sec + 28 + (lo & 0xFF) * 4, *face = col + (lo >> 8 & 0xFF) * 4;
  const int faces = (int)(lo >> 16 & 0xFF);
  const TerrainLpVertex *in = m->lp + s->lp.first;
  const u32 *const proj = (const u32 *)g_render_work; /* x/y and depth, by vertex */
  const uint8_t kind = sec[5];
  uint32_t at_idx[2] = {s->idx[TERRAIN_LP].first, s->idx[TERRAIN_LP_2S].first};
  u32 p = start, end;
  int i, k;
  sec[5] |= 0x40; /* no HP this time (SEC_NO_HIGH) */
  memset(g_render_work, 0xFF, sizeof g_render_work);
  end = draw(1);
  sec[5] = kind;
  if (s->flags & TERRAIN_SEC_NO_LP)
    return;
  /* (a sector outside the picture leaves another's depths there) */
  for (k = 0; k < (int)(lo & 0xFF); k++)
    if (proj[k * 2 + 1] == ~0u)
      return;
  for (i = 0; i < faces; i++, face += 8) {
    const u32 w0 = le32(face), w1 = le32(face + 4);
    const int n = (w0 >> 14 & 0x3F) != (w0 >> 8 & 0x3F) ? 4 : 3, semi = (w1 & 4) != 0;
    TerrainVsOut o[4], of;
    const float *at_v[4];
    const u32 *q;
    int same, slot = 0, other = 0;
    float most, least;
    if (!semi) {
      terrain_vs_lp(vf, in, &of);
      for (k = 0; k < n; k++)
        terrain_vs_lp(v, in + k, &o[k]);
      turns(m, &at_idx[w0 >> 7 & 1], (uint32_t)(in - m->lp), o, n, &most, &least);
      in += n;
      {
        u32 z[4];
        for (k = 0; k < 4; k++)
          z[k] = proj[(w0 >> (26 - 6 * k) & 0x3F) * 2 + 1];
        other = near_limit(z, (int)(w0 & 0x1F) * 8, &o[0]);
        for (k = 1; k < n; k++)
          s_near.wrong += o[k].keep != o[0].keep; /* torn */
      }
    }
    if (p < end && (*(u32 *)P32_DEC(p) >> 24) == 2 && semi)
      q = (const u32 *)P32_DEC(p + 12);
    else
      q = (const u32 *)P32_DEC(p);
    same = p < end && (int)(q[0] >> 24) == n * 2;
    for (k = 0; same && k < n; k++) {
      const u32 xy = proj[(w0 >> (26 - 6 * k) & 0x3F) * 2]; /* (shifted up for the clip bits, or not) */
      const u32 rgb = le32(col + (w1 >> (26 - 6 * k) & 0x3F) * 4);
      same = (q[2 + k * 2] == xy || q[2 + k * 2] == (u32)((s32)xy >> 5)) && ((q[1 + k * 2] ^ rgb) & 0xFFFFFF) == 0;
    }
    if (same) {
      /* a far face can share its few pixels and its colours with the next:
       * the slot tells them apart. One no face takes fails the test below. */
      slot = s_slot[(ADDR(q) - start) / 4];
      if (!semi && abs(slot - (int)__builtin_floorf(o[0].slot)) > 3)
        same = 0;
    }
    if (same) {
      p = ADDR(q) + 4 + (u32)n * 8;
      if (semi)
        continue;
      s_lp.faces++, s_lp_float.faces++;
      for (k = 0; k < n; k++)
        at_v[k] = in[k - n].pos;
      slots(&s_lp, slot, cam, at_v, n, 4, in[-1].bias * 8 + 64, &o[0]);
      slots(&s_lp_float, slot, cam, at_v, n, 4, in[-1].bias * 8 + 64, &of);
      if (o[0].keep != 1) {
        s_lp.missed++;
        s_lp.missed_in++;
        continue;
      }
      for (k = 0; k < n; k++)
        corner(&s_lp, &o[k], q[2 + k * 2], q[1 + k * 2]);
      if (!(w0 & 0x80)) {
        const float edge = thin(o, n);
        s_lp.back += most < -edge;
        s_lp.half += most > edge && least < -edge;
      }
    } else if (!semi && o[0].keep == 1 && !(w0 & 0x80)) {
      float edge;
      if (other || outside(o, n))
        continue;
      edge = thin(o, n);
      s_ol.hidden++;
      s_ol.shown += least > edge;
      s_ol.half += most > edge && least <= edge;
    }
  }
  if (p != end) /* a primitive no face takes */
    s_lp.model++;
}

/* ---- */

static void level(FILE *f, int li, int cameras) {
  WadLevel l;
  TerrainLevel lv;
  TerrainCounts n;
  TerrainMesh m;
  uint8_t *data;
  u32 *table = PSX_ARENA(AT_TABLE);
  int c, a;
  u32 i;
  if (!wad_level(f, li, &l) || l.size > AT_TABLE - AT_LEVEL) {
    printf("terrain env FAIL: level %d not read\n", wad_level_id(li));
    exit(1);
  }
  data = memcpy(PSX_ARENA(AT_LEVEL), l.data, l.size);
  free(l.data);
  wad_patch(data, &l, ADDR(data));
  lv.mem = data, lv.addr = ADDR(data), lv.size = l.size;
  lv.sectors = ADDR(data + l.table), lv.count = l.count, lv.tiles = l.tiles;
  lv.hq = ADDR(data + l.textures + 16 * l.tiles);
  if (terrain_mesh_count(&lv, &n) != TERRAIN_OK || n.bad) {
    printf("terrain env FAIL: level %d not decoded\n", wad_level_id(li));
    exit(1);
  }
  m.hp = malloc(n.hp_verts * sizeof *m.hp), m.lp = malloc((n.lp_verts + 1) * sizeof *m.lp);
  m.idx = malloc(n.indices * 2), m.semi = malloc(n.semi + 1), m.sec = malloc(n.sectors * sizeof *m.sec);
  if (terrain_mesh_build(&lv, &n, &m) != TERRAIN_OK)
    exit(1);

  /* g_Environment (environment.h): one sector at a time */
  W(g_Environment, 0x0) = ADDR(table);
  W(g_Environment, 0x4) = 1;
  W(g_Environment, 0x18) = ADDR(data + l.textures);
  W(g_Environment, 0x1C) = ADDR(data + l.textures + 16 * l.tiles);
  W(g_Environment, 0x20) = l.tiles;
  W(g_Environment, 0x24) = 0x8000; /* initialization.c */
  W(g_Environment, 0x28) = 0x40000;
  W(g_WorldOT, 0) = ADDR(PSX_ARENA(AT_OT));

  for (c = 0; c < cameras; c++) {
    const TerrainHpVertex *const near_v = &m.hp[rnd((int)n.hp_verts)];
    TerrainCamera cam, cam_near;
    TerrainView v, vl;
    int pos[3], cam_hp[3], cam_lp[3];
    pos[0] = ((int)near_v->pos[0] + rnd(2000) - 1000) * 4 + rnd(4);
    pos[1] = ((int)near_v->pos[1] + rnd(2000) - 1000) * 4 + rnd(4);
    pos[2] = ((int)near_v->pos[2] + rnd(900) + 50) * 4 + rnd(4);
    for (a = 0; a < 3; a++)
      W(g_Camera, 0x28 + a * 4) = (u32)pos[a];
    *(short *)(g_Camera + 0x4C) = 0;                       /* roll */
    *(short *)(g_Camera + 0x4E) = (short)((rnd(700) - 200) & 0xFFF); /* pitch */
    *(short *)(g_Camera + 0x50) = (short)rnd(4096);        /* yaw */
    g_present_narrow = c & 1; /* 16:9 every other time (present.c) */
    CameraUpdateMatrices();
    memset(&cam, 0, sizeof cam);
    memcpy(cam.r, g_Camera, sizeof cam.r);
    cam.ofx = cam.cx = 256, cam.ofy = cam.cy = 120, cam.h = 341, cam.hw = 256, cam.hh = 120;
    cam.lod = cam.lod1 = 0x8000, cam.cull = 0x40000;
    for (a = 0; a < 3; a++)
      cam.pos[a] = (float)(cam_hp[a] = pos[a] >> 2);
    terrain_view_set(&v, &cam);
    cam_near = cam;
    for (a = 0; a < 3; a++)
      cam.pos[a] = (float)((cam_lp[a] = pos[a] >> 4) * 4); /* the LP's coarser camera */
    terrain_view_set(&vl, &cam);
    vl.borrow = 4;
    for (i = 0; i < n.sectors; i++) {
      const TerrainSector *const s = &m.sec[i];
      const u32 at = le32(data + l.table + i * 4);
      uint8_t *const sec = P32_DEC(at);
      const short *const r = (const short *)(g_Camera + 0x14) + 6; /* the view matrix's third row */
      const int depth = (r[0] * ((pos[1] >> 4) - s->sphere[1]) + r[1] * ((pos[2] >> 4) - s->sphere[2]) +
                         r[2] * (s->sphere[0] - (pos[0] >> 4))) >> 12;
      const int close = depth - s->radius < 0x100;
      if (depth + s->radius <= 0)
        continue;
      s_sectors++, s_close += close;
      table[0] = at;
      if (depth - s->radius < TERRAIN_NEAR_DEPTH)
        near_sector(&v, &lv, &cam_near, wad_level_id(li), at, i, depth, sec);
      if (close) /* (corners behind the camera: the primitives aren't the faces' own) */
        continue;
      hp_sector(&v, &m, s, sec, data + l.textures, cam_hp);
      lp_sector(&vl, &v, &m, s, sec, cam_lp);
    }
  }
  free(m.hp), free(m.lp), free(m.idx), free(m.semi), free(m.sec);
}

static void report(const char *name, const Drawn *d, const Other *o) {
  const double pc = 100.0 / (d->faces ? d->faces : 1);
  printf("%s: %u faces drawn whole\n", name, d->faces);
  printf("  slot: %u one off, %u more (%.3f%%, lean %d); without the borrow %u (%.3f%%); zsum's worst error %.2f; "
         "%u not as the test works them out\n",
         d->slot1, d->slot2, pc * (d->slot1 + d->slot2), d->lean, d->plain, pc * d->plain, d->worst, d->model);
  if (!o)
    return;
  printf("  fog row: %u (%.3f%%); missed: %u, %u of them inside the band\n", d->row, pc * d->row, d->missed,
         d->missed_in);
  printf("  corners off: %u places, %u colours, %u texture places\n", d->place, d->colour, d->uv);
  printf("  facing: %u shown by the game are the stage's backs; %u quads have one half facing away\n", d->back, d->half);
  printf("  not drawn by the game, facing away or thin: %u; the stage shows %u, and half of %u\n", o->hidden, o->shown,
         o->half);
  printf("  cut up by the game: %u, drawn twice %u, %u of them past the slack\n", o->n, o->twice, o->wrong);
}

int main(int argc, char **argv) {
  int cameras = 30, only = 0, i, bad;
  FILE *f;
  if (argc < 2)
    return 2;
  for (i = 2; i + 1 < argc; i += 2) {
    if (!strcmp(argv[i], "-c")) cameras = atoi(argv[i + 1]);
    if (!strcmp(argv[i], "-l")) only = atoi(argv[i + 1]);
    if (!strcmp(argv[i], "-m")) g_terrain_mutant = atoi(argv[i + 1]);
  }
  f = fopen(argv[1], "rb");
  if (!f) {
    printf("terrain env: no %s, skipped\n", argv[1]);
    return 77;
  }
  start();
  g_terrain_exact = 1;
  if (!terrain_pools())
    return 1;
  for (i = 0; i < WAD_LEVELS; i++)
    if (!only || wad_level_id(i) == only)
      level(f, i, cameras);
  fclose(f);
  printf("terrain env: %u sectors in front of the camera (%u of them close: only their near faces are compared), %u calls of func_800258F0\n",
         s_sectors, s_close, s_calls);
  report("HP", &s_hp, &s_oh);
  report("LP", &s_lp, &s_ol);
  report("LP, the HP's camera", &s_lp_float, NULL);
  printf("LP near limit: %u faces up to 0x20 slots short of it, %u of them dropped for their corners; the stage's answer "
         "is another for %u, and for %u with their mean on the limit\n",
         s_near.n, s_near.drop, s_near.wrong, s_near.edge);
  printf("near faces: %u cut up by the game and the packet (%u with 4x4 pictures of their own, %u triangles); %u missed, %u cut "
         "another way, %u finer than the game's; %u pieces inside the picture, %u without a primitive of the game's, %u one "
         "slot off, %u more; %u quads of the game's that no piece is; %u sectors without room\n",
         s_cut.faces, s_cut.own, s_cut.tris, s_cut.missed, s_cut.kind, s_cut.finer, s_cut.pieces, s_cut.lost, s_cut.slot1,
         s_cut.slot2, s_cut.others, s_cut.room);
  bad = 0;
#define CHECK(ok, what)                                                        \
  do {                                                                         \
    if (!(ok)) {                                                               \
      printf("terrain env FAIL: %s\n", what);                                  \
      bad = 1;                                                                 \
    }                                                                          \
  } while (0)
#define SHARE(n, d) (100.0 * (n) / ((d)->faces ? (d)->faces : 1))
  CHECK(s_hp.faces > 1000 && s_lp.faces + (only != 0) * 1000 > 1000, "too few faces to say anything");
  CHECK(s_hp.model + s_lp.model == 0, "the game's slots are not its own depths'");
  /* the design's section 1 has 0.44% of the HP's faces, always one slot */
  CHECK(s_hp.slot2 + s_lp.slot2 == 0, "slot: off by more than one");
  CHECK(SHARE(s_hp.plain, &s_hp) < 0.6 && SHARE(s_hp.slot1, &s_hp) < 0.9, "slot: too many HP faces off by one");
  CHECK(SHARE(s_lp.plain, &s_lp) < 2.5 && SHARE(s_lp.slot1, &s_lp) < 3.2, "slot: too many LP faces off by one");
  CHECK(s_hp.worst < 2.1f && s_lp.worst < 8.1f, "slot: zsum past what cutting the corners gives");
  CHECK(SHARE(s_hp.row, &s_hp) < 0.15, "fog row: too many differ");
  CHECK(s_hp.missed_in + s_lp.missed_in == 0 && SHARE(s_hp.missed, &s_hp) < 0.02,
        "band: the stage misses a face");
  CHECK(s_oh.wrong == 0 && s_oh.twice <= s_oh.n / 10, "band: the stage draws faces the game cuts up");
  CHECK(s_hp.back + s_lp.back + s_oh.shown + s_ol.shown + s_oh.half + s_ol.half == 0, "winding");
  CHECK(s_hp.place + s_lp.place == 0, "places");
  CHECK(s_hp.colour + s_lp.colour == 0, "colours");
  CHECK(s_hp.uv == 0, "texture places");
  CHECK((s_near.drop > 100 || only) && s_near.wrong == 0 && s_near.edge * 100 <= s_near.n,
        "near limit: other LP faces than the game's (#370)");
  CHECK(s_cut.faces > 1000 || only, "near faces: too few to say anything");
  CHECK(s_cut.missed == 0 && s_cut.kind == 0, "near faces: others than the game's");
  CHECK(s_cut.lost == 0 && s_cut.others == 0, "near faces: a piece isn't the game's");
  CHECK(s_cut.slot2 == 0 && s_cut.slot1 * 50 <= s_cut.pieces, "near faces: a piece's slot");
  printf("terrain env: %s\n", bad ? "FAILED" : "ok");
  return bad;
}
