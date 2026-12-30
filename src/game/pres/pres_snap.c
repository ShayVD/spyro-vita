/* The presenter's snapshot (stage 7e, decisions D125; pres_snap.h).
 *
 * Ordinary game code: it reads the game's state by the game's names and
 * writes the presenter's copies by theirs (g_pres_snap_*, g_pres_* of
 * render_ctx.h), which the presenter's objects read. */
#include "pres_snap.h"
#include "pres_draw.h"

#include "present.h"
#include "render_ctx.h"
#ifndef RENDER_CTX_READABLE
#define RENDER_CTX_READABLE 0 /* before 7d2 */
#endif
#include "psx_arena.h"

#include <assert.h> /* PsyCross headers use C11 static_assert */
#include <stddef.h>
#include <string.h>

#include "buffers.h"
#include "camera.h"
#include "common.h"
#include "dragon.h"
#include "graphics.h"
#include "hud.h"
#include "moby.h"
#include "renderers.h"
#include "spyro.h"

#define DATA_LO 0x8006BBE0u
#define MAX_MOBYS 1024
#define PARTICLE_SPACE 0x2000
/* and the word after it, the -1 loaders.c writes as a 257th slot's
 * (`*(int *)(&g_Particles[256]) = -1`): with all 256 slots in use (Alloc
 * takes one over when none is free) it is where the particles' walk stops.
 * The copy holds it too; the region (rebasing, the fields) stays 0x2000
 * (D136) */
#define PARTICLE_END_WORD 4
#define OT_BYTES 0x4000
/* the area's first 2 MB (render_ctx.h PRES_SECTORS_AT): the buffers'
 * mirror from its start, the mobys, the particles and the credits' letters
 * (#353) above it */
#define AREA_MOBYS 0x100000u
#define AREA_PARTICLES 0x180000u
#define AREA_LETTERS 0x190000u

int g_pres_audit;
int g_pres_particles_full;
PresSnapRegion g_pres_regions[PRES_REGIONS];

#if !SPYRO_PRESENTER
/* the moved arena (cmake/presenter.cmake): no presenter */
const char *pres_snap_misplaced(void) { return NULL; }
void pres_snap_from_live(void) {}
int pres_snap_take(int blend) { return (void)blend, 0; }
uint32_t pres_snap_rebase(uint32_t a) { return a; }
void pres_snap_audit_report(void (*log)(const char *fmt, ...)) { (void)log; }
#else

/* the presenter's copies the snapshot sets by name (pres_snap_names.h;
 * render_ctx.h; lod_pres.c) */
extern Camera g_pres_snap_g_Camera;
extern unsigned char g_pres_snap_g_DragonCutscene[]; /* (stage 7g) */
static_assert(offsetof(__typeof__(g_DragonCutscene), m_CutsceneSpyro) == 0x88 &&
                  offsetof(__typeof__(g_DragonCutscene), m_RescuedDragonMoby) == 0x90,
              "g_DragonCutscene's mobys");
extern Spyro g_pres_snap_g_Spyro;
extern int g_pres_snap_g_ScreenBorderEnabled, g_pres_snap_D_800756C0, g_pres_snap_g_DeltaTime; /* #335 */
extern P32F(CreditsLetter *) g_pres_snap_D_8007589C; /* #353 */
extern P32F(Moby *) g_pres_snap_g_LevelMobys; /* PS1 labels: P32 on a 64-bit host (D245) */
extern P32F(DB *) g_pres_snap_g_CurDB;
extern DB g_pres_snap_g_DB[2];
extern P32F(Moby *) g_pres_level_mobys; /* lod_pres.c: P32 (D245) */
extern unsigned char g_pres_snap_g_Buffers[]; /* g_Buffers' copy (stage 7g) */
extern char D_8006FCF4[], D_80077DD8[];

static unsigned char *game_labels(void) { return (unsigned char *)PSX_ARENA(DATA_LO); }

/* The whole data region into the mirror (stage 7g, D128; 7e copied only
 * the named labels): the game's code reads past a table's end into the
 * next label (the title's border animation, TitlescreenDraw's
 * g_TitlescreenAnimIn[m_SubTick - 16]; the rescued dragon's name), and
 * past the named labels the mirror held zeros. 61 KB a frame. */
static void mirror_take(void) { memcpy(g_pres_mirror, game_labels(), g_pres_mirror_len); }

const char *pres_snap_misplaced(void) {
  int i;
  for (i = 0; i < g_pres_snap_nlabels; i++)
    if (g_pres_snap_labels[i].at && g_pres_snap_labels[i].at != game_labels() + g_pres_snap_labels[i].off)
      return g_pres_snap_labels[i].name;
  return NULL;
}

void pres_snap_from_live(void) { mirror_take(); }

static int in_arena(const void *p, uint32_t len) {
  uintptr_t a = (uintptr_t)p;
  return a >= g_psx_arena_base && len <= PSX_MEM_SIZE && a - g_psx_arena_base <= PSX_MEM_SIZE - len;
}

static void region(int k, const void *lo, uint32_t len, uintptr_t to) {
  g_pres_regions[k].lo = (uint32_t)(uintptr_t)P32_ENC(lo);
  g_pres_regions[k].len = len;
  g_pres_regions[k].to = (uint32_t)(uintptr_t)P32_ENC((void *)to); /* its 32-bit address (D265) */
}

/* A game address in a region moved onto its copy; a region's end too (a
 * buffer's end pointer). */
uint32_t pres_snap_rebase(uint32_t a) {
  int k;
  for (k = 0; k < PRES_REGIONS; k++) {
    const PresSnapRegion *r = &g_pres_regions[k];
    if (r->len && a - r->lo < r->len)
      return a - r->lo + r->to;
  }
  /* an end, which isn't another's start (the particle space begins where
   * the world OT ends) */
  for (k = 0; k < PRES_REGIONS; k++) {
    const PresSnapRegion *r = &g_pres_regions[k];
    if (r->len && a - r->lo == r->len)
      return a - r->lo + r->to;
  }
  return a;
}
/* every pointer rebased here is a P32 slot, read and written through the accessors (D258) */
#define REBASE_SLOT(p) P32_SET(p, (void *)P32_DEC((uintptr_t)pres_snap_rebase((uint32_t)(uintptr_t)P32_ENC(P32_GET(p)))))
static int count_mobys(void) {
  int n = 0;
  if (!in_arena(P32_GET(g_LevelMobys), sizeof(Moby)))
    return 0;
  while (n < MAX_MOBYS && (signed char)P32_GET(g_LevelMobys)[n].m_State != -1)
    n++;
  return n;
}

/* ---- --pres-audit: which words of the copies point into the mobys or
 * the particles ---- */
enum { AUDIT_MAX = 256 };
static struct {
  const char *where; /* a label's name, "moby", "particle" */
  uint32_t off;      /* in the label, or in a moby or particle */
  int to;            /* PRES_REGION_MOBYS or _PARTICLES */
  unsigned long n;
} s_audit[AUDIT_MAX];
static unsigned long s_audit_snaps, s_audit_lost;

static uint32_t s_work_lo = ~0u, s_work_hi; /* the work area's hits, as a range */
static unsigned long s_work_n;
static void audit_hit(const char *where, uint32_t off, int to) {
  int i;
  if (where[0] == 'D' && !strncmp(where, "D_8006FCF4", 10)) {
    s_work_lo = off < s_work_lo ? off : s_work_lo;
    s_work_hi = off > s_work_hi ? off : s_work_hi;
    s_work_n++;
    return;
  }
  for (i = 0; i < AUDIT_MAX && s_audit[i].where; i++)
    if (s_audit[i].where == where && s_audit[i].off == off && s_audit[i].to == to) {
      s_audit[i].n++;
      return;
    }
  if (i == AUDIT_MAX) {
    s_audit_lost++;
    return;
  }
  s_audit[i].where = where;
  s_audit[i].off = off;
  s_audit[i].to = to;
  s_audit[i].n = 1;
}

static void audit_words(const char *where, const unsigned char *p, uint32_t len, uint32_t stride) {
  uint32_t i;
  for (i = 0; i + 4 <= len; i += 4) {
    uint32_t w;
    int k;
    memcpy(&w, p + i, 4);
    for (k = PRES_REGION_MOBYS; k <= PRES_REGION_PARTICLES; k++)
      if (g_pres_regions[k].len && w - g_pres_regions[k].lo < g_pres_regions[k].len)
        audit_hit(where, stride ? i % stride : i, k);
  }
}

static void audit(int nmobys) {
  const unsigned char *g = game_labels();
  int i;
  s_audit_snaps++;
  for (i = 0; i < g_pres_snap_nlabels; i++)
    audit_words(g_pres_snap_labels[i].name, g + g_pres_snap_labels[i].off, g_pres_snap_labels[i].len, 0);
  if (nmobys)
    audit_words("moby", (const unsigned char *)P32_GET(g_LevelMobys), (uint32_t)nmobys * sizeof(Moby), sizeof(Moby));
  if (in_arena(P32_GET(g_Buffers.m_ParticleSpaceStart), PARTICLE_SPACE))
    audit_words("particle space", P32_GET(g_Buffers.m_ParticleSpaceStart), PARTICLE_SPACE, 0x20);
  /* the renderers' copies (render_ctx.h) the presenter takes from the game */
  audit_words("D_8006FCF4 (work area)", (const unsigned char *)D_8006FCF4, PRES_WORK, 0);
  audit_words("g_Glows", (const unsigned char *)g_Glows, PRES_GLOWS, 0x24);
  audit_words("g_Sparkles", (const unsigned char *)g_Sparkles, PRES_SPARKLES, 0x18);
  audit_words("g_SpyroFlame", (const unsigned char *)&g_SpyroFlame, PRES_FLAME, 0);
  audit_words("g_MobyShadows", (const unsigned char *)&g_MobyShadows, PRES_SHADOWS, 0);
#if !RENDER_CTX_READABLE
  audit_words("D_80077DD8 (spill area)", (const unsigned char *)D_80077DD8, PRES_SPILL, 0);
#endif
}

void pres_snap_audit_report(void (*log)(const char *fmt, ...)) {
  int i;
  if (!log)
    return;
  log("pres audit: %lu snapshots; words pointing into the moby array or the particle space:", s_audit_snaps);
  for (i = 0; i < AUDIT_MAX && s_audit[i].where; i++)
    log("pres audit:   %s +0x%X -> %s: %lu", s_audit[i].where, s_audit[i].off,
        s_audit[i].to == PRES_REGION_MOBYS ? "mobys" : "particles", s_audit[i].n);
  if (s_work_n)
    log("pres audit:   D_8006FCF4 (the work area, the presenter's own: its draw rebuilds it) "
        "+0x%X..+0x%X: %lu", s_work_lo, s_work_hi, s_work_n);
  if (s_audit_lost)
    log("pres audit:   (%lu more places not listed)", s_audit_lost);
}

/* ---- the snapshot ---- */

/* n words, stride bytes apart from p, that point into the moby array or
 * the particle space moved onto the copies (the others left as they are:
 * a glow may follow a position in the level's data) */
void pres_snap_fields(unsigned char *p, uint32_t n, uint32_t stride) {
  uint32_t i;
  for (i = 0; i < n; i++, p += stride) {
    uint32_t w;
    int k;
    memcpy(&w, p, 4);
    for (k = PRES_REGION_MOBYS; k <= PRES_REGION_PARTICLES; k++)
      if (g_pres_regions[k].len && w - g_pres_regions[k].lo < g_pres_regions[k].len) {
        w = w - g_pres_regions[k].lo + g_pres_regions[k].to;
        memcpy(p, &w, 4);
        break;
      }
  }
}

int pres_snap_take(int blend) {
  const uintptr_t area = render_ctx_area();
  int i, nmobys;
  uint32_t buf_lo = 0, buf_len = 0;
  if (!area)
    return 0;
  memset(g_pres_regions, 0, sizeof g_pres_regions);
  /* the regions: the buffers (lower buffer to the world OT's end), the
   * mobys (up to the one that ends the array), the particle space */
  if (in_arena(P32_GET(g_Buffers.m_LowerPolyBuffer), 1) && in_arena(P32_GET(g_Buffers.m_WorldOTStart), OT_BYTES) &&
      (uintptr_t)P32_GET(g_Buffers.m_WorldOTStart) > (uintptr_t)P32_GET(g_Buffers.m_LowerPolyBuffer)) {
    buf_lo = (uint32_t)(uintptr_t)P32_ENC(P32_GET(g_Buffers.m_LowerPolyBuffer));
    buf_len = (uint32_t)(uintptr_t)P32_ENC(P32_GET(g_Buffers.m_WorldOTStart)) + OT_BYTES - buf_lo;
    if (buf_len <= AREA_MOBYS)
      region(PRES_REGION_BUFFERS, P32_GET(g_Buffers.m_LowerPolyBuffer), buf_len, area);
    else
      buf_len = 0;
  }
  nmobys = count_mobys();
  if (nmobys || in_arena(P32_GET(g_LevelMobys), sizeof(Moby)))
    region(PRES_REGION_MOBYS, P32_GET(g_LevelMobys), (uint32_t)(nmobys + 1) * sizeof(Moby), area + AREA_MOBYS);
  if (in_arena(P32_GET(g_Buffers.m_ParticleSpaceStart), PARTICLE_SPACE))
    region(PRES_REGION_PARTICLES, P32_GET(g_Buffers.m_ParticleSpaceStart), PARTICLE_SPACE, area + AREA_PARTICLES);
  if (g_pres_audit)
    audit(nmobys);
  /* the labels (the whole region, mirror_take); then the mirror is a
   * region too, for pointers between labels (g_CurDB into g_DB) */
  mirror_take();
  /* the copies */
  if (g_pres_regions[PRES_REGION_MOBYS].len)
    memcpy((void *)(area + AREA_MOBYS), P32_GET(g_LevelMobys), g_pres_regions[PRES_REGION_MOBYS].len);
  if (g_pres_regions[PRES_REGION_PARTICLES].len) {
    memcpy((void *)(area + AREA_PARTICLES), P32_GET(g_Buffers.m_ParticleSpaceStart), PARTICLE_SPACE);
    /* the end word (D136): without it the presenter's walk went on past the
     * copy when every slot was in use, into the area's zeros and what lies
     * past them, and drew from a NULL texture table entry (the Vita's crash
     * in Gnasty Gnorc's fight, logs/t60-crash-20261110) */
    if (in_arena(P32_GET(g_Buffers.m_ParticleSpaceStart), PARTICLE_SPACE + PARTICLE_END_WORD))
      memcpy((void *)(area + AREA_PARTICLES + PARTICLE_SPACE),
             (const char *)P32_GET(g_Buffers.m_ParticleSpaceStart) + PARTICLE_SPACE, PARTICLE_END_WORD);
    else
      memset((void *)(area + AREA_PARTICLES + PARTICLE_SPACE), 0xFF, PARTICLE_END_WORD);
  }
  /* --pres-particles-full (tests, D136): the copy's free slots made holes,
   * so the presenter's walk goes on past the last slot, as it does when all
   * 256 are in use (Alloc then takes over a slot: no -1 in the space) */
  if (g_pres_particles_full && g_pres_regions[PRES_REGION_PARTICLES].len) {
    unsigned char *q = (unsigned char *)(area + AREA_PARTICLES) + 1; /* m_RenderType */
    int s, end = 0;
    for (s = 0; s < PARTICLE_SPACE / 0x20; s++, q += 0x20)
      if (end || (signed char)*q == -1)
        end = 1, *q = 0xFE;
  }
  /* the presenter's OTs start empty, as the game's do (func_80016784
   * clears every bucket it links) */
  if (buf_len)
    memset((void *)(area + ((uint32_t)(uintptr_t)P32_ENC(P32_GET(g_Buffers.m_HudOTStart)) - buf_lo)), 0,
           (uint32_t)((uintptr_t)P32_GET(g_Buffers.m_WorldOTStart) + OT_BYTES - (uintptr_t)P32_GET(g_Buffers.m_HudOTStart)));
  /* the pointers into the copies (the audit, --pres-audit, found which;
   * D125 has its table) */
  P32_ENC(P32_ENC(REBASE_SLOT(g_pres_snap_g_LevelMobys)));
  pres_snap_fields((unsigned char *)&g_pres_snap_g_Camera + 0xD0, 1, 0);     /* the camera's moby */
  pres_snap_fields((unsigned char *)&g_pres_snap_g_Spyro + 0x21C, 1, 0);     /* the moby Spyro uses */
  /* stage 7g (D128): the dragon rescue's mobys (the cutscene's Spyro and
   * dragon, the dragon rescued: --pres-audit's g_DragonCutscene +0x88,
   * +0x8C, +0x90) */
  pres_snap_fields(g_pres_snap_g_DragonCutscene + 0x88, 3, 4);
  if (g_pres_regions[PRES_REGION_MOBYS].len) /* each moby's next in its collision chain */
    pres_snap_fields((unsigned char *)(area + AREA_MOBYS) + 0x4, (uint32_t)nmobys, sizeof(Moby));
  if (g_pres_regions[PRES_REGION_PARTICLES].len) /* each particle's moby */
    pres_snap_fields((unsigned char *)(area + AREA_PARTICLES) + 0x18, PARTICLE_SPACE / 0x20, 0x20);
  for (i = 0; i < 2; i++) {
    P32_ENC(P32_ENC(REBASE_SLOT(g_pres_snap_g_DB[i].m_PolyBuf)));
    P32_ENC(P32_ENC(REBASE_SLOT(g_pres_snap_g_DB[i].m_WorldOT)));
    P32_ENC(P32_ENC(REBASE_SLOT(g_pres_snap_g_DB[i].m_HudOT)));
  }
  region(PRES_REGION_MIRROR, game_labels(), g_pres_mirror_len, (uintptr_t)g_pres_mirror);
  P32_ENC(P32_ENC(REBASE_SLOT(g_pres_snap_g_CurDB)));
  /* stage 7g (D128): the buffers' pointers the other gamestates' draws
   * take their primitives and the HUD's mobys from (the flight results,
   * the pause screens, the exits) onto the presenter's buffers and copies;
   * the rest of g_Buffers (the level's data, the shared animations) stay
   * the game's */
  {
    static const size_t fields[] = {
        offsetof(__typeof__(g_Buffers), m_LowerPolyBuffer), offsetof(__typeof__(g_Buffers), m_HigherPolyBuffer),
        offsetof(__typeof__(g_Buffers), m_HudOTStart), offsetof(__typeof__(g_Buffers), m_WorldOTStart),
        offsetof(__typeof__(g_Buffers), m_ParticleSpaceStart)};
    size_t k;
    for (k = 0; k < sizeof fields / sizeof fields[0]; k++) {
      P32F(void *) p; /* the field's 4 bytes (a host pointer zeroed the next field, D245) */
      memcpy(&p, g_pres_snap_g_Buffers + fields[k], sizeof p);
      P32_ENC(P32_ENC(REBASE_SLOT(p)));
      memcpy(g_pres_snap_g_Buffers + fields[k], &p, sizeof p);
    }
  }
  g_pres_regions[PRES_REGION_MIRROR].len = 0;
  P32_SET(g_pres_level_mobys, P32_GET(g_pres_snap_g_LevelMobys));
  /* the particle list's pointer is the renderers' (render_ctx.h) */
  {
    uint32_t p = (uint32_t)(uintptr_t)P32_ENC(P32_GET(g_Particles));
    p = pres_snap_rebase(p);
    memcpy(g_pres_particles, &p, 4);
  }
  port_present_blend_border(&g_pres_snap_D_800756C0, g_pres_snap_g_ScreenBorderEnabled, g_pres_snap_g_DeltaTime, blend);
  if (!blend)
    return 1;
  /* the credits' letters: the draw reads them through a pointer, so a blended
   * copy of their own (the game's records stay its own, #353) */
  if (g_Gamestate == GS_Credits) {
    CreditsLetter *const l = (CreditsLetter *)(area + AREA_LETTERS);
    const int n = port_present_letters(l);
    if (n) {
      port_present_blend_letters(l, n);
      P32_SET(g_pres_snap_D_8007589C, l);
    }
  }
  return port_present_blend_to(&g_pres_snap_g_Camera, &g_pres_snap_g_Spyro, P32_GET(g_pres_snap_g_LevelMobys),
                               g_pres_regions[PRES_REGION_PARTICLES].len
                                   ? (void *)P32_DEC((uintptr_t)pres_snap_rebase((uint32_t)(uintptr_t)P32_ENC(P32_GET(g_Particles))))
                                   : NULL);
}
#endif
