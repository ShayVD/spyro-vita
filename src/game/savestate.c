/* Save states (decisions D51): everything the game can see, written to
 * <save dir>/state<N>.bin and read back, at the top of the decomp's main
 * loop (PortPresentBeforeUpdate). There the host's C stack holds nothing of
 * the game's (main() keeps no locals), so memory alone is the game's state:
 * the 2 MB arena (all of PS1 RAM and the decomp's data labels, D23/D25),
 * scratchpad, kernel RAM, the few decomp globals outside the arena,
 * PsyCross's GPU environments and GTE registers, VRAM, the SPU, the XA
 * decoder, the CD drive, the memory card's pending result and the vblank
 * counter. A state is refused, never loaded, if it comes from another build
 * or an executable/arena at other addresses (its pointers would be wrong).
 * The native build's states are format 2 (D106): its game memory is a block
 * from the heap and its data labels a section of their own, each a chunk,
 * and the header records both addresses. */
#include "tick60.h"
#include "savestate.h"
#include "cheats_port.h"
#include "present.h"
#include "lod.h"

#include "psx_arena.h"
#include "psx_cdnative.h"
#include "psx_clock.h"
#include "psx_spu.h"
#include "psx_state.h"
#include "psx_walk.h"
#include "psx_gpu.h" /* the GPU state (gpu_walk.c) */
#include "psx_region.h"

#include <assert.h> /* PsyCross headers use C11 static_assert */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "common.h"
#if SPYRO_P32
#include "gamepad.h"
#include "overlay_pointers.h"
#include "region.h"
void PortFatal(const char *fmt, ...) __attribute__((noreturn, format(printf, 1, 2)));
#endif
#include "strings.h"

#include <gtereg.h>
#include <libgte.h>
#include <libgpu.h>

#ifndef SPYRO_BUILD_ID
#define SPYRO_BUILD_ID "unknown"
#endif

extern void (*vsync_callback)(void);    /* libetc.c */
extern void (*drawsync_callback)(void); /* libgpu.c (psx_libgpu.h) */
extern unsigned char g_psx_kernel_ram[0x10000]; /* arena.c */
extern unsigned int g_mips_sp, g_mips_v1;       /* mips2c_rt.c */
extern void GamestateDraw(void);
extern char etext[], _edata[], _end[]; /* the linker's: end of text, data, bss */

#define VRAM_BYTES (1024 * 512 * 2)
#if SPYRO_NATIVE_MEM
#define FORMAT 2 /* D106: format 1 is refused as another build */
#else
#define FORMAT 1
#endif
#define SAVE_WAIT_TICKS 60 /* a save that can't be taken yet gives up after this */

typedef struct {
  char magic[8]; /* "SPYVSTAT" */
  uint32_t format, header_size;
  char build[64];
  /* arena, text end, data end, bss end, two functions; format 2: the
   * block, the labels' section, text end, bss end, two functions */
  uint32_t layout[6];
  int32_t vblank, gamestate, level;
  uint32_t nchunks;
} Header;

typedef struct {
  char tag[4];
  uint32_t len;
} ChunkHead;

/* ---------- the chunks ---------- */

/* The arena, or in the native build the block (D106). */
static void chunk_arena(PsxStateIO *io) {
  psx_state_io(io, (void *)g_psx_arena_base, PSX_MEM_SIZE);
}

#if SPYRO_NATIVE_MEM
/* The data labels, their own section in the native build (D106). */
static void chunk_labels(PsxStateIO *io) {
  psx_state_io(io, s1_labels, (size_t)(s1_labels_end - s1_labels));
}
#endif

static void chunk_scratch(PsxStateIO *io) { psx_state_io(io, g_psx_scratch, sizeof g_psx_scratch); }

static void chunk_kram(PsxStateIO *io) {
  psx_state_io(io, g_psx_kernel_ram, sizeof g_psx_kernel_ram);
}

/* Decomp globals outside the arena that change (tools/savestate_globals.py
 * checks that no other one exists). */
static void chunk_globals(PsxStateIO *io) {
  psx_state_io(io, &g_mips_sp, sizeof g_mips_sp);
  psx_state_io(io, &g_mips_v1, sizeof g_mips_v1);
  port_cheats_state(io);
}

/* PAL's game state outside the arena (src/game/region_game.c, D134): the
 * language, the screen position, and the WAD's and level's language slots.
 * Empty for US and JP, whose states keep their content. */
extern int g_Language, g_ScreenOffsetX, g_ScreenOffsetY;
extern int g_PalCardHeaderDirty, g_PalTitleCardLoad;
extern int (*g_PalLetterCount)(char *pText);
extern int g_PalCutsceneCarry, g_PalAnimClock, g_PalSpyroCarry[3], g_PalCutscenePlayed;
extern unsigned char g_WadCutscenesPal[16 * 8], g_LevelDragonsPal[5 * 6 * 8];

#if SPYRO_P32
/* SetOverlayPointers updates only some slots on a transition. Remember each
 * independently, including NULL and callbacks left over from earlier levels.
 * Index zero means NULL. Never accept a code address from the file. */
#define WORLD(F, N) F##_LEVEL_##N##0, F##_LEVEL_##N##1, F##_LEVEL_##N##2, \
                    F##_LEVEL_##N##3, F##_LEVEL_##N##4
#define LEVELS(F) WORLD(F, 1), F##_LEVEL_15, WORLD(F, 2), F##_LEVEL_25, \
                  WORLD(F, 3), F##_LEVEL_35, WORLD(F, 4), F##_LEVEL_45, \
                  WORLD(F, 5), F##_LEVEL_55, WORLD(F, 6)
#define BALLOONS(F) F##_LEVEL_10, F##_LEVEL_11, F##_LEVEL_13, F##_LEVEL_20, \
                    F##_LEVEL_21, F##_LEVEL_22, F##_LEVEL_30, F##_LEVEL_40, \
                    F##_LEVEL_50, F##_LEVEL_60
#define FLIGHTS(F) F##_LEVEL_15, F##_LEVEL_25, F##_LEVEL_35, F##_LEVEL_45, F##_LEVEL_55

static int callback_slots(PsxStateIO *io, int validate) {
#define SLOT(var, choices) do {                                           \
    static __typeof__(var) const table[] = {NULL, choices};               \
    const size_t count = sizeof table / sizeof table[0];                  \
    uint8_t id = 0;                                                       \
    if (io->mode == PSX_STATE_SAVE) {                                     \
      while (id < count && table[id] != var)                              \
        id++;                                                             \
      if (id == count)                                                    \
        PortFatal("Unknown callback " #var);                              \
    }                                                                     \
    psx_state_io(io, &id, sizeof id);                                     \
    if (id >= count)                                                      \
      return -1;                                                          \
    if (io->mode == PSX_STATE_LOAD && !validate)                           \
      var = table[id];                                                    \
  } while (0)
  /* The GPU chunk used to write raw host pointers. A macOS PIE can
   * slide between runs even when all header layout offsets match.
   * Initialization registers PadVSync, ResetCallback clears it, and
   * the game never registers a draw-sync callback. */
  SLOT(vsync_callback, PadVSync);
  SLOT(drawsync_callback, /* NULL only */);
  SLOT(g_SpawnMoby, LEVELS(SpawnMoby));
  SLOT(g_UpdateMoby, LEVELS(UpdateMoby));
  SLOT(g_SpawnParticle, LEVELS(SpawnParticle));
  SLOT(g_UpdateParticle, LEVELS(UpdateParticle));
  SLOT(D_800757A0, BALLOONS(Balloonist1));
  SLOT(D_800758A8, BALLOONS(Balloonist2));
  SLOT(D_8007574C, BALLOONS(Balloonist3));
  SLOT(D_800758D8, BALLOONS(Balloonist4));
  SLOT(D_80075694, FLIGHTS(Flight1));
  SLOT(D_800757A8, FLIGHTS(Flight2));
  SLOT(g_FlightResultsUpdate, FLIGHTS(Flight3));
  SLOT(D_800758C4, FLIGHTS(Flight4));
  SLOT(D_8007567C, FLIGHTS(Flight5));
#if REGION_HAS_PAL
  SLOT(g_PalLetterCount, FLIGHTS(func_pal_80081758));
#endif
  return 0;
}
#undef SLOT
#undef FLIGHTS
#undef BALLOONS
#undef LEVELS
#undef WORLD

static void chunk_callbacks(PsxStateIO *io) {
  callback_slots(io, 0);
}
#endif

static void chunk_region(PsxStateIO *io) {
  if (g_Region != PSX_REGION_PAL)
    return;
  psx_state_io(io, &g_Language, sizeof g_Language);
  psx_state_io(io, &g_ScreenOffsetX, sizeof g_ScreenOffsetX);
  psx_state_io(io, &g_ScreenOffsetY, sizeof g_ScreenOffsetY);
  psx_state_io(io, g_WadCutscenesPal, sizeof g_WadCutscenesPal);
  psx_state_io(io, g_LevelDragonsPal, sizeof g_LevelDragonsPal);
  psx_state_io(io, &g_PalCardHeaderDirty, sizeof g_PalCardHeaderDirty); /* D139 */
  psx_state_io(io, &g_PalTitleCardLoad, sizeof g_PalTitleCardLoad);
#if !SPYRO_P32
  psx_state_io(io, &g_PalLetterCount, sizeof g_PalLetterCount); /* D145: a function of this binary, as the level's other overlay pointers */
#endif
  psx_state_io(io, &g_PalCutsceneCarry, sizeof g_PalCutsceneCarry); /* PAL 60's cutscene clock (D150) */
  psx_state_io(io, &g_PalAnimClock, sizeof g_PalAnimClock); /* PAL 60's animation steps (D155) */
  psx_state_io(io, g_PalSpyroCarry, sizeof g_PalSpyroCarry);
  psx_state_io(io, &g_PalCutscenePlayed, sizeof g_PalCutscenePlayed); /* the in-between frame's cutscene time (D156) */
}

static void chunk_gpu(PsxStateIO *io) {
  psx_state_io(io, &activeDrawEnv, sizeof activeDrawEnv);
  psx_state_io(io, &activeDispEnv, sizeof activeDispEnv);
  psx_state_io(io, &currentDispEnv, sizeof currentDispEnv);
  psx_state_io(io, &g_GPUDisabledState, sizeof g_GPUDisabledState);
#if !SPYRO_P32
  psx_state_io(io, &vsync_callback, sizeof vsync_callback);
  psx_state_io(io, &drawsync_callback, sizeof drawsync_callback);
#endif
  psx_state_io(io, &gteRegs, sizeof gteRegs);
  if (io->mode == PSX_STATE_LOAD)
    psx_gpu_clear_splits(); /* nothing of the old timeline left to draw */
}

static void chunk_vram(PsxStateIO *io) {
  uint16_t *v = io->mode == PSX_STATE_SIZE ? NULL : savestate_plat_vram(io->mode);
  psx_state_io(io, v, VRAM_BYTES);
  if (v)
    savestate_plat_vram_done(io->mode);
}

static void chunk_spu(PsxStateIO *io) { psx_state_io(io, &g_psx_spu, sizeof g_psx_spu); }

static void chunk_plat(PsxStateIO *io) {
  int vblank = psx_clock_count();
  psx_state_io(io, &vblank, sizeof vblank);
  if (io->mode == PSX_STATE_LOAD)
    savestate_plat_set_vblank(vblank);
}

static const struct {
  char tag[5];
  void (*fn)(PsxStateIO *io);
} k_chunks[] = {
#if SPYRO_NATIVE_MEM
    {"BLCK", chunk_arena}, {"LABL", chunk_labels},
#else
    {"ARNA", chunk_arena},
#endif
    {"SCRP", chunk_scratch},  {"KRAM", chunk_kram},
    {"GLOB", chunk_globals}, {"GPU ", chunk_gpu},    {"VRAM", chunk_vram},
    {"SPU ", chunk_spu},   {"XA  ", psx_xa_state},   {"CD  ", psx_cd_state},
    {"MCRD", psx_mcrd_state}, {"PLAT", chunk_plat},
    {"T60 ", tick60_state}, /* the mode it was made in (D130, §7.2) */
#if SPYRO_P32
    {"CALL", chunk_callbacks},
#endif
    {"REGN", chunk_region}, /* PAL's language and slots (D134) */
};
#define NCHUNKS (int)(sizeof k_chunks / sizeof k_chunks[0])

static size_t chunk_size(int i) {
  PsxStateIO io = {PSX_STATE_SIZE, NULL, 0};
  k_chunks[i].fn(&io);
  return io.n;
}

/* ---------- header ---------- */

static void make_header(Header *h) {
  memset(h, 0, sizeof *h);
  memcpy(h->magic, "SPYVSTAT", 8);
  h->format = FORMAT;
  h->header_size = sizeof *h;
  snprintf(h->build, sizeof h->build, "%s %s %s", SPYRO_BUILD_ID, __DATE__, __TIME__);
  h->layout[0] = (uint32_t)(uintptr_t)P32_ENC((void *)g_psx_arena_base); /* macOS slides it (D265) */
#if SPYRO_NATIVE_MEM
  h->layout[1] = (uint32_t)(uintptr_t)P32_ENC(s1_labels);
  h->layout[2] = (uint32_t)(uintptr_t)P32_ENC(etext);
#else
  h->layout[1] = (uint32_t)(uintptr_t)etext;
  h->layout[2] = (uint32_t)(uintptr_t)_edata;
#endif
  h->layout[3] = (uint32_t)(uintptr_t)P32_ENC(_end);
  h->layout[4] = (uint32_t)(uintptr_t)P32_ENC(&savestate_point);
  h->layout[5] = (uint32_t)(uintptr_t)P32_ENC(&GamestateDraw);
  h->vblank = psx_clock_count();
  h->gamestate = g_Gamestate;
  h->level = g_LevelId;
  h->nchunks = NCHUNKS;
}

/* 0 = usable here; -2 another build, -3 another layout, -4 not a state. */
static int check_header(const Header *h) {
  Header me;
  make_header(&me);
  if (memcmp(h->magic, me.magic, 8) || h->header_size != sizeof *h)
    return -4;
  if (h->format != me.format || strncmp(h->build, me.build, sizeof me.build))
    return -2;
  if (memcmp(h->layout, me.layout, sizeof me.layout))
    return -3;
  return 0;
}

/* ---------- files ---------- */

static char s_dir[512];
static int s_req_load, s_req_slot, s_req_ticks;
static char s_msg[64];
static int s_msg_serial;

const char *psx_mcrd_root(void); /* libmcrd.c */

void savestate_set_dir(const char *dir) { snprintf(s_dir, sizeof s_dir, "%s", dir); }

static void slot_path(int slot, const char *ext, char *out, size_t n) {
  snprintf(out, n, "%s/state%d.%s", s_dir[0] ? s_dir : psx_mcrd_root(), slot, ext);
}

static void message(const char *fmt, int slot) {
  snprintf(s_msg, sizeof s_msg, fmt, slot);
  s_msg_serial++;
  fprintf(stderr, "savestate: %s\n", s_msg);
}

const char *savestate_message(int *serial) {
  if (serial)
    *serial = s_msg_serial;
  return s_msg;
}

static unsigned char *s_buf;
static size_t s_cap;

static unsigned char *buffer(size_t n) {
  if (n > s_cap) {
    free(s_buf);
    s_buf = malloc(n);
    s_cap = s_buf ? n : 0;
  }
  return s_buf;
}

static void buffer_free(void) { /* 2 MB not kept between saves */
  free(s_buf);
  s_buf = NULL;
  s_cap = 0;
}

static int save(int slot) {
  char tmp[600], path[600], old[600];
  Header h;
  FILE *f;
  int i, ok = 1;
  slot_path(slot, "tmp", tmp, sizeof tmp);
  slot_path(slot, "bin", path, sizeof path);
  f = fopen(tmp, "wb");
  if (!f)
    return -1;
  make_header(&h);
  ok = fwrite(&h, sizeof h, 1, f) == 1;
  savestate_plat_audio(PSX_STATE_SAVE);
  psx_cdn_read_drain(); /* cd_native: a CdRead in flight lands before the arena is saved */
  for (i = 0; i < NCHUNKS && ok; i++) {
    ChunkHead c;
    PsxStateIO io = {PSX_STATE_SAVE, NULL, 0};
    c.len = (uint32_t)chunk_size(i);
    memcpy(c.tag, k_chunks[i].tag, 4);
    io.p = buffer(c.len);
    if (!io.p) {
      ok = 0;
      break;
    }
    k_chunks[i].fn(&io);
    ok = fwrite(&c, sizeof c, 1, f) == 1 && fwrite(io.p, 1, c.len, f) == c.len;
  }
  savestate_plat_audio_done(PSX_STATE_SAVE);
  buffer_free();
  if (fclose(f) != 0)
    ok = 0;
  if (!ok) {
    remove(tmp);
    return -1;
  }
  /* The Vita's rename doesn't replace: the old state steps aside first and
   * comes back if the new one can't take its place. */
  slot_path(slot, "old", old, sizeof old);
  remove(old);
  rename(path, old);
  if (rename(tmp, path) != 0) {
    rename(old, path);
    remove(tmp);
    return -1;
  }
  remove(old);
  return 0;
}

/* The whole file, checked; NULL with *err set if it can't be used: -1 no
 * file, -2 another build, -3 another layout, -4 damaged, -5 no memory. */
static unsigned char *read_state(int slot, size_t *len, int *err) {
  char path[600];
  FILE *f;
  long n;
  unsigned char *p;
  slot_path(slot, "bin", path, sizeof path);
  f = fopen(path, "rb");
  *err = -1;
  if (!f)
    return NULL;
  fseek(f, 0, SEEK_END);
  n = ftell(f);
  fseek(f, 0, SEEK_SET);
  *err = -4;
  if (n < (long)sizeof(Header)) {
    fclose(f);
    return NULL;
  }
  if (!(p = malloc((size_t)n))) {
    *err = -5;
    fclose(f);
    return NULL;
  }
  if (fread(p, 1, (size_t)n, f) != (size_t)n) {
    fclose(f);
    free(p);
    return NULL;
  }
  fclose(f);
  *len = (size_t)n;
  *err = check_header((const Header *)p);
  if (*err) {
    free(p);
    return NULL;
  }
  return p;
}

/* Each chunk of the file, in k_chunks' order, with the length this build
 * reads; 0 = all there. */
static int find_chunks(const unsigned char *p, size_t len, const unsigned char **at) {
  size_t o = sizeof(Header);
  int i;
  for (i = 0; i < NCHUNKS; i++) {
    ChunkHead c;
    if (o + sizeof c > len)
      return -1;
    memcpy(&c, p + o, sizeof c);
    o += sizeof c;
    if (memcmp(c.tag, k_chunks[i].tag, 4) || c.len != chunk_size(i) || o + c.len > len)
      return -1;
#if SPYRO_P32
    if (k_chunks[i].fn == chunk_callbacks) {
      PsxStateIO io = {PSX_STATE_LOAD, (unsigned char *)(p + o), 0};
      if (callback_slots(&io, 1))
        return -1;
    }
#endif
    at[i] = p + o;
    o += c.len;
  }
  return 0;
}

static int load(int slot) {
  const unsigned char *at[NCHUNKS];
  size_t len;
  int err, i;
  unsigned char *p = read_state(slot, &len, &err);
  if (!p)
    return err;
  if (find_chunks(p, len, at)) {
    free(p);
    return -4;
  }
  savestate_plat_audio(PSX_STATE_LOAD);
  psx_cdn_read_drain(); /* nor into the loaded arena */
  for (i = 0; i < NCHUNKS; i++) {
    PsxStateIO io = {PSX_STATE_LOAD, (unsigned char *)at[i], 0};
    k_chunks[i].fn(&io);
  }
  savestate_plat_audio_done(PSX_STATE_LOAD);
  port_present_reset();
  port_lod_reset();
  free(p);
  return 0;
}

int savestate_info(int slot, SaveStateInfo *info, const char **msg) {
  char path[600];
  Header h;
  FILE *f;
  int err;
  slot_path(slot, "bin", path, sizeof path);
  f = fopen(path, "rb");
  if (msg)
    *msg = "EMPTY";
  if (!f)
    return -1;
  err = fread(&h, sizeof h, 1, f) == 1 ? check_header(&h) : -4;
  fclose(f);
  if (err) {
    if (msg)
      *msg = err == -2 ? "OTHER BUILD" : err == -3 ? "OTHER LAYOUT" : "DAMAGED";
    return -2;
  }
  if (info) {
    info->vblank = h.vblank;
    info->gamestate = h.gamestate;
    info->level = h.level;
  }
  if (msg)
    *msg = "";
  return 0;
}

const char *savestate_label(const SaveStateInfo *info) {
  int world = info->level / 10 - 1, n = info->level % 10;
  if (info->gamestate == GS_TitleScreen)
    return "TITLE";
  if (info->gamestate == GS_Credits)
    return "CREDITS";
  if (world < 0 || world > 5 || n > 5)
    return "?";
  return n == 0 ? P32_GET(g_HomeworldNames[world]) : P32_GET(g_LevelNames[world * 6 + n]);
}

void savestate_now(SaveStateInfo *info) {
  info->vblank = psx_clock_count();
  info->gamestate = g_Gamestate;
  info->level = g_LevelId;
}

/* ---------- requests ---------- */

#define SLOT_READY (-1) /* savestate_request_ready: no slot, nothing written */

void savestate_request(int load, int slot) {
  if (slot < 1 || slot > SAVESTATE_SLOTS)
    return;
  s_req_load = load;
  s_req_slot = slot;
  s_req_ticks = 0;
}

void savestate_request_ready(void) {
  s_req_load = 0;
  s_req_slot = SLOT_READY;
  s_req_ticks = 0;
}

int savestate_pending(void) { return s_req_slot != 0; }

void (*g_savestate_tick_hook)(void);

static void service(void) {
  int slot = s_req_slot, err;
  if (!slot)
    return;
  if (s_req_load) {
    s_req_slot = 0;
    err = load(slot);
    if (err == 0)
      message("STATE %d LOADED", slot);
    else if (err == -1)
      message("NO STATE IN SLOT %d", slot);
    else if (err == -2)
      message("STATE %d IS FROM ANOTHER BUILD", slot);
    else if (err == -3)
      message("STATE %d IS FROM ANOTHER LAYOUT", slot);
    else if (err == -5)
      message("NO MEMORY TO LOAD STATE %d", slot);
    else
      message("STATE %d IS DAMAGED", slot);
    return;
  }
  /* primitives still waiting to be drawn (a DrawPrim since the last
   * DrawOTag) aren't part of a state: wait for a tick without them */
  if (psx_gpu_split_count() > 0 && ++s_req_ticks < SAVE_WAIT_TICKS)
    return;
  s_req_slot = 0;
  if (slot == SLOT_READY)
    message(psx_gpu_split_count() > 0 ? "STATE NOT READY" : "STATE READY", 0);
  else if (psx_gpu_split_count() > 0)
    message("CANNOT SAVE STATE %d HERE", slot);
  else if (save(slot) == 0)
    message("STATE %d SAVED", slot);
  else
    message("CANNOT WRITE STATE %d", slot);
}

void savestate_point(void) {
  /* a state holds PsyCross's GPU state: an OT walk still running finishes
   * first (D71). Only for a save or load: the tick hook's own GPU calls
   * join where they post (gpu_thread.c's reserve), and joining every tick
   * here, right after the last tick's DrawOTag, left the walk no overlap */
  if (s_req_slot)
    psx_walk_join();
  service();
  if (g_savestate_tick_hook)
    g_savestate_tick_hook();
}

/* ---------- the chunks' hashes ---------- */

static uint32_t hash32(const unsigned char *p, size_t n, uint32_t h) {
  size_t i;
  for (i = 0; i + 4 <= n; i += 4) {
    uint32_t w;
    memcpy(&w, p + i, 4);
    h = (h ^ w) * 0x01000193u;
    h ^= h >> 15;
  }
  for (; i < n; i++)
    h = (h ^ p[i]) * 0x01000193u;
  return h;
}

/* The arena's mips2c stack (0x80010000-0x8001FFFF, port.c's EMU_STACK_TOP)
 * is hashed on its own as "STAK": at the loop top it is dead, and translated
 * code leaves host values there (host stack addresses) that differ between
 * processes without the game ever reading them. */
#define STACK_LO 0x10000u
#define STACK_HI 0x20000u

_Static_assert(NCHUNKS + 2 < SAVESTATE_HASHES, "the chunks, STAK and ALL");

int savestate_hash(char tags[][5], uint32_t *hashes, int max) {
  int i, n = 0;
  uint32_t all = 0x811C9DC5u;
  savestate_plat_audio(PSX_STATE_SAVE);
  psx_cdn_read_drain(); /* cd_native: a CdRead in flight lands before the arena is saved */
  for (i = 0; i < NCHUNKS && n < max - 2; i++) {
    PsxStateIO io = {PSX_STATE_SAVE, NULL, 0};
    size_t len = chunk_size(i);
    io.p = buffer(len);
    if (!io.p)
      break;
    k_chunks[i].fn(&io);
    memcpy(tags[n], k_chunks[i].tag, 5);
    if (k_chunks[i].fn == chunk_arena) {
      hashes[n] = hash32(io.p + STACK_HI, len - STACK_HI, hash32(io.p, STACK_LO, 0x811C9DC5u));
      memcpy(tags[n + 1], "STAK", 5);
      hashes[n + 1] = hash32(io.p + STACK_LO, STACK_HI - STACK_LO, 0x811C9DC5u);
      n++;
    } else {
      hashes[n] = hash32(io.p, len, 0x811C9DC5u);
    }
    n++;
  }
  for (i = 0; i < n; i++)
    if (strcmp(tags[i], "STAK"))
      all = hash32((const unsigned char *)&hashes[i], 4, all);
  savestate_plat_audio_done(PSX_STATE_SAVE);
  buffer_free();
  memcpy(tags[n], "ALL ", 5);
  hashes[n++] = all;
  return n;
}

void savestate_vram_hash(uint32_t h[4]) {
  const uint16_t *v = savestate_plat_vram(PSX_STATE_SAVE);
  const int height = g_Region == PSX_REGION_PAL ? 256 : 240;
  const int copy = g_Region == PSX_REGION_PAL ? 256 : 224;
  int y;
  h[0] = h[1] = h[2] = h[3] = 0x811C9DC5u;
  for (y = 0; y < 512; y++, v += 1024) {
    const int left = y < height ? 0 : y < height * 2 ? 1 : 3, mid = y < copy ? 2 : 3;
    h[left] = hash32((const unsigned char *)v, 1024, h[left]);
    h[mid] = hash32((const unsigned char *)(v + 512), 512, h[mid]);
    h[3] = hash32((const unsigned char *)(v + 768), 512, h[3]);
  }
  savestate_plat_vram_done(PSX_STATE_SAVE);
}
