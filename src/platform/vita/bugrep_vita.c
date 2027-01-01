/* Bug reports (issue #339, after OpenPete's F9): L1+R1+SELECT pressed
 * together, or the options menu's SAVE BUG REPORT, writes a folder under
 * ux0:data/spyro/reports/ that the linux32 host can replay
 * (tools/bugrep_replay.py; README "Sending a bug report"):
 *   report.txt  what the report is: the vblanks, the game's settings as the
 *               host's options, each save-state chunk's hash, the notes
 *   session.txt the whole session in order as the host's --schedule
 *               (#342): the pad, the late VSyncs, settings changed in the
 *               menu, save states saved and loaded, cheats
 *   pad.txt     every vblank's pad since boot, as a --pad script (and the
 *               Vita's pad=); steps.txt the late VSyncs (real time) as --hitch
 *               (both as in format 1; with a state loaded, session.txt only)
 *   last.txt    the last bug_report_secs seconds of it (default 60)
 *   state1.bin  only with bug_report_state=1 (config.txt, for a developer; no
 *               menu row): a save state of that moment (src/game/savestate.c).
 *               It holds the disc's data, so a player's report has none, only
 *               its chunks' hashes in report.txt (#405)
 *   card0/, card1/  the memory cards' files as they were at boot
 *   spyro.log, config.txt  copies
 * The input log is psx_bugrep.h's, filled from pad.c each vblank and from
 * vblank.c's real-time catch-up. bug_report=0 turns it off (the menu's
 * BUG REPORTS row); bug_report_test=V asks for a report at vblank V
 * (scripted Vita3K runs), bug_report_kb= caps the log's memory. A
 * "bugrep:" line every 1800 vblanks counts the recorder's work. */
#include "vita.h"
#include "psx_bugrep.h"
#include "psx_region.h"
#include "psx_state.h"
#include "psx_gpu.h"     /* g_terrain_gpu */
#include "psx_terrain.h" /* g_terrain_exact */
#include "psx_vcache.h"
#include "../../game/savestate.h"
#include "../../game/present.h"
#include "../../game/lod.h"
#include "../../game/tick60.h"
#include "../../game/port_controls.h"
#include "../../game/cheats_port.h"

#include <psp2/io/stat.h>
#include <psp2/kernel/processmgr.h>
#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

extern int g_psx_spu_native;     /* psx_spu.h: the native mix (mixer=3) */
const char *psx_mcrd_root(void); /* libmcrd.c: the memory cards' folder */
extern int g_native_draw, g_nd_fast, g_nd_direct; /* src/game/native_draw.c (D82, D92, D99) */

#define B_SELECT 0x0001
#define B_L1 0x0400
#define B_R1 0x0800
#define COMBO (B_SELECT | B_L1 | B_R1)
#define STATS_EVERY 1800 /* a "bugrep:" line every 30 s */
#define CARD_BLOCKS 15 /* libmcrd.c: a card is a folder, a save in it a file of 8 KB blocks */
#define CARD_BYTES (CARD_BLOCKS * 8192)

int g_vita_bugrep_on = 1; /* bug_report= (savestate_vita.c's BUG REPORTS row) */
static int s_secs = 60;   /* bug_report_secs= */
static int s_kb = 4096;   /* bug_report_kb= */
static int s_test = -1;   /* bug_report_test=V */
static int s_state;       /* bug_report_state=1: state1.bin too (#405) */
static int s_want;        /* a report asked for, not yet begun */
static int s_saving;      /* its loop top asked for: vita_bugrep_saved finishes it */
static int s_req_vblank;  /* the loop top that asked for it */
static uint16_t s_prev;   /* the buttons the vblank before (the combo's edge) */
static char s_dir[400];   /* the report's folder */
typedef struct {
  char name[64];
  unsigned char *p;
  unsigned n;
} CardFile;
static CardFile s_cards[2][CARD_BLOCKS]; /* the cards' files at boot */
static int s_card_files[2] = {-1, -1};   /* how many; -1: no folder, so no card */
static int s_loaded;      /* a state of another session was loaded: no replay past it */
static int s_pend;        /* a save state request waited at the last vblank */
static int s_pend_vblank = -1; /* the vblank whose pad first saw it */
static unsigned s_saved_here; /* the slots saved since the log began (a bit each) */
static int s_gap = -1;    /* the recorder was turned off at this vblank */
static unsigned long long s_us, s_us0; /* the recorder's time, and at the last line */
static unsigned long long s_work0;

/* ---- what the game logic depends on, as the host's options ---- */

/* The settings, in the order of session.txt's names (k_names; the host's
 * schedule.c takes the first L_HOST of them during a run). */
enum {
  L_ANALOG, L_FREE_CAMERA, L_INVERT_X, L_INVERT_Y, L_SPEED, L_NO_RECENTRE,
  L_WIDESCREEN, L_WS_LOGIC, L_WS_EXACT, L_INTERP, L_INTERP_MOBYS, L_INTERP_ANIM,
  L_LOD_SCALE, L_LOD_BUDGET, L_LOD_FREE, L_SKIP_LOGOS,
  L_HOST, /* the host can't change the ones below during a run */
  L_TICK60 = L_HOST, L_CD_NATIVE, L_SPU_NATIVE, L_PAL50,
  L_NATIVE_DRAW, L_ND_FAST, L_ND_DIRECT, /* what the renderers write to the primitive buffers */
  L_VCACHE, /* the vertex cache's mode (persp/subpixel: 2, tex_filter alone: 1; it marks primitives) */
  L_TERRAIN_GPU, /* in effect: with 1 the CPU writes no primitives for the GPU's terrain (#405) */
  L_HANDOVER,
  L_N
};
static const char *const k_names[L_N] = {
    "analog", "free_camera", "invert_x", "invert_y", "speed", "no_recentre",
    "widescreen", "ws_logic", "ws_exact", "interp", "interp_mobys", "interp_anim",
    "lod_scale", "lod_budget", "lod_free", "skip_logos",
    "tick60", "cd_native", "spu_native", "pal50", "native_draw", "nd_fast", "nd_direct", "vcache",
    "terrain_gpu", "handover",
};

typedef struct {
  int v[L_N];
} Logic;

static Logic s_boot;  /* at the first vblank: the replay's host options */
static Logic s_logic; /* at the last vblank: a change is an event */
static int s_have_boot;

static void logic_now(Logic *l) {
  int *v = l->v;
  v[L_ANALOG] = g_vita_opts.analog;
  v[L_FREE_CAMERA] = g_port_controls.free_camera;
  v[L_INVERT_X] = g_port_controls.invert_x;
  v[L_INVERT_Y] = g_port_controls.invert_y;
  v[L_SPEED] = g_port_controls.speed;
  v[L_NO_RECENTRE] = g_port_controls.no_recentre;
  v[L_WIDESCREEN] = g_present.widescreen;
  v[L_WS_LOGIC] = g_present.ws_logic;
  v[L_WS_EXACT] = g_present.ws_exact;
  v[L_INTERP] = g_present.interp;
  v[L_INTERP_MOBYS] = g_present.interp_mobys;
  v[L_INTERP_ANIM] = g_present.interp_anim;
  v[L_TICK60] = g_tick60_mode;
  v[L_LOD_SCALE] = g_lod.scale;
  v[L_LOD_BUDGET] = g_lod.budget;
  v[L_LOD_FREE] = g_lod.grow_free;
  v[L_SKIP_LOGOS] = g_port_skip_logos;
  v[L_CD_NATIVE] = g_vita_opts.cd_native;
  v[L_SPU_NATIVE] = g_psx_spu_native;
  v[L_PAL50] = g_RegionPal50;
  v[L_NATIVE_DRAW] = g_native_draw;
  v[L_ND_FAST] = g_nd_fast;
  v[L_ND_DIRECT] = g_nd_direct;
  v[L_VCACHE] = g_psyxRtpDeriveHook ? 2 : psx_vcache_polys ? 1 : 0; /* psx_vcache_enable's */
  v[L_TERRAIN_GPU] = g_terrain_gpu == 1 && !g_terrain_exact ? 0 : g_terrain_gpu; /* terrain_frame's rule */
  v[L_HANDOVER] = g_vc_handover;
}

static void host_args(FILE *f, const Logic *logic) {
  const int *l = logic->v;
  fprintf(f, "host_args=");
  if (l[L_ANALOG])
    fprintf(f, " --analog");
  if (l[L_FREE_CAMERA])
    fprintf(f, " --free-camera");
  if (l[L_INVERT_X])
    fprintf(f, " --cam-invert-x");
  if (l[L_INVERT_Y])
    fprintf(f, " --cam-invert-y");
  if (l[L_SPEED] != 100)
    fprintf(f, " --cam-speed %d", l[L_SPEED]);
  if (l[L_NO_RECENTRE])
    fprintf(f, " --no-cam-recentre");
  if (l[L_WIDESCREEN])
    fprintf(f, l[L_WS_LOGIC] ? " --widescreen-logic" : l[L_WS_EXACT] ? " --widescreen-exact" : " --widescreen");
  if (l[L_INTERP])
    fprintf(f, !l[L_INTERP_MOBYS] ? " --interp-camera" : !l[L_INTERP_ANIM] ? " --interp-no-anim" : " --interp");
  if (l[L_TICK60])
    fprintf(f, " --tick60");
  if (l[L_LOD_SCALE] != LOD_ONE)
    fprintf(f, " --draw-distance %d.%02d", l[L_LOD_SCALE] / LOD_ONE, l[L_LOD_SCALE] % LOD_ONE * 100 / LOD_ONE);
  if (l[L_LOD_SCALE] != LOD_ONE && l[L_LOD_BUDGET] != LOD_BUDGET_60) /* the budget only limits a longer distance */
    fprintf(f, " --lod-budget %d", l[L_LOD_BUDGET] / 1024);
  if (l[L_LOD_SCALE] != LOD_ONE && !l[L_LOD_FREE])
    fprintf(f, " --dd-free 0");
  if (l[L_SKIP_LOGOS])
    fprintf(f, " --skip-logos");
  if (l[L_CD_NATIVE])
    fprintf(f, " --cd-native");
  if (l[L_SPU_NATIVE])
    fprintf(f, " --mixer 3");
  if (l[L_PAL50])
    fprintf(f, " --pal50");
  if (l[L_NATIVE_DRAW]) /* the primitive buffers hold what the native draw lists leave (D82) */
    fprintf(f, "%s --nd-fast %d%s", l[L_NATIVE_DRAW] == 2 ? " --native-draw-parse" : " --native-draw",
            l[L_ND_FAST], l[L_ND_DIRECT] ? " --nd-direct" : "");
  if (l[L_VCACHE] == 2) /* the vertex cache records projections and tags primitives (D43) */
    fprintf(f, " --vcache");
  fputc('\n', f);
}

/* The settings now against the last vblank's: each change an event (#342).
 * lod_budget is dd_budget=auto's (lod_time.c), changed at a draw's start
 * from measured time: noted once, not recorded. */
static void logic_check(int vblank) {
  static int budget_noted;
  Logic l;
  int i;
  logic_now(&l);
  if (!s_have_boot) {
    s_boot = s_logic = l;
    s_have_boot = 1;
    return;
  }
  if (!memcmp(&l, &s_logic, sizeof l))
    return;
  for (i = 0; i < L_N; i++) {
    if (l.v[i] == s_logic.v[i])
      continue;
    if (i == L_LOD_BUDGET) {
      if (!budget_noted++)
        psx_bugrep_note(vblank, "the draw distance's budget changed (dd_budget=auto): not replayed");
      continue;
    }
    psx_bugrep_set(vblank, i, l.v[i]);
    if (i >= L_HOST)
      psx_bugrep_note(vblank, "%s changed to %d: the host can't follow it", k_names[i], l.v[i]);
  }
  s_logic = l;
}

/* A cheat queued since the last vblank (the menu's, cheats_port.c): its
 * queue as a save state holds it (the warp's level has no other getter). */
static int s_cheat[3]; /* the queue at the last vblank: cheat, level, age */

static void cheat_now(int q[3]) {
  int buf[4] = {0};
  PsxStateIO io = {PSX_STATE_SAVE, (unsigned char *)buf, 0};
  q[0] = q[1] = q[2] = 0;
  if (!port_cheat_pending())
    return;
  port_cheats_state(&io); /* pending, level, age, title_done */
  q[0] = buf[0], q[1] = buf[1], q[2] = buf[2];
}

static void cheat_check(int vblank) {
  int q[3];
  cheat_now(q);
  if (q[0] && (q[0] != s_cheat[0] || q[1] != s_cheat[1] || q[2] < s_cheat[2]))
    psx_bugrep_cheat(vblank, q[0], q[1]);
  memcpy(s_cheat, q, sizeof q);
}

/* ---- the menu's rows (savestate_vita.c's SAVE section) and config.txt ---- */

void vita_bugrep_on_change(void) {
  if (!g_vita_bugrep_on && s_gap < 0)
    s_gap = vita_vblank_count(); /* the log has a hole from here */
  psx_bugrep_init(g_vita_bugrep_on, s_kb);
  vita_log("bugrep: recorder %s", g_vita_bugrep_on ? "on" : "off");
}

int vita_bugrep_report_now(void) {
  if (!g_vita_bugrep_on)
    return 0;
  s_want = 1;
  return 1; /* the menu closes; the report follows at the next loop tops */
}

int vita_bugrep_config(const char *key, const char *v) {
  if (!strcmp(key, "bug_report_secs"))
    s_secs = atoi(v) > 0 ? atoi(v) : 60;
  else if (!strcmp(key, "bug_report_kb"))
    s_kb = atoi(v) > 0 ? atoi(v) : 4096;
  else if (!strcmp(key, "bug_report_test"))
    s_test = atoi(v);
  else if (!strcmp(key, "bug_report_state"))
    s_state = atoi(v) != 0;
  else
    return 0;
  return 1;
}

/* ---- the recorder's hooks ---- */

/* pad.c, once a vblank: the buttons the game gets (after the menu's
 * SELECT+START filter) and the buffer filled with them, or NULL. */
void vita_bugrep_vblank(int vblank, uint16_t buttons, const unsigned char *filled) {
  SceUInt64 t0;
  if (!g_vita_bugrep_on)
    return;
  t0 = sceKernelGetProcessTimeWide();
  psx_bugrep_pad(vblank, filled);
  logic_check(vblank);
  cheat_check(vblank);
  {
    int p = savestate_pending();
    if (p && !s_pend && !s_saving)
      s_pend_vblank = vblank; /* asked before this vblank: the menu or a state_test */
    s_pend = p;
  }
  if ((buttons & COMBO) == COMBO && (s_prev & COMBO) != COMBO) {
    vita_log("bugrep: L1+R1+SELECT at vblank %d", vblank);
    s_want = 1;
  }
  s_prev = buttons;
  if (s_test >= 0 && vblank >= s_test) {
    vita_log("bugrep: bug_report_test at vblank %d", vblank);
    s_test = -1;
    s_want = 1;
  }
  s_us += sceKernelGetProcessTimeWide() - t0;
  if (vblank % STATS_EVERY == 0) {
    PsxBugrepStats st;
    psx_bugrep_stats(&st);
    vita_log("bugrep: %u events, %u KB, %u late VSyncs; this window %llu calls, %llu us "
             "(%u.%03u%% of %d vblanks)",
             st.events, st.bytes / 1024, st.steps, st.work - s_work0, s_us - s_us0,
             (unsigned)((s_us - s_us0) * 100000 / (STATS_EVERY * 16683ull) / 1000),
             (unsigned)((s_us - s_us0) * 100000 / (STATS_EVERY * 16683ull) % 1000), STATS_EVERY);
    s_us0 = s_us;
    s_work0 = st.work;
  }
}

/* vblank.c: VSync(0) ran n vblanks from `vblank` (real time). */
void vita_bugrep_steps(int vblank, int n) {
  if (g_vita_bugrep_on && n > 1)
    psx_bugrep_steps(vblank, n);
}

/* ---- the report ---- */

static void read_card_file(const char *path, CardFile *c) {
  FILE *f = fopen(path, "rb");
  long n;
  if (!f)
    return;
  fseek(f, 0, SEEK_END);
  n = ftell(f);
  fseek(f, 0, SEEK_SET);
  if (n > 0 && n <= CARD_BYTES && (c->p = malloc((size_t)n)) != NULL) {
    if (fread(c->p, 1, (size_t)n, f) == (size_t)n) {
      c->n = (unsigned)n;
    } else {
      free(c->p);
      c->p = NULL;
    }
  }
  fclose(f);
}

static void read_card(int i) {
  char dir[300], path[600];
  struct dirent *e;
  DIR *d;
  snprintf(dir, sizeof dir, "%s/card%d", psx_mcrd_root(), i);
  s_card_files[i] = -1;
  if (!(d = opendir(dir)))
    return;
  s_card_files[i] = 0;
  while (s_card_files[i] < CARD_BLOCKS && (e = readdir(d)) != NULL) {
    CardFile *c = &s_cards[i][s_card_files[i]];
    if (e->d_name[0] == '.' || strlen(e->d_name) >= sizeof c->name)
      continue;
    snprintf(path, sizeof path, "%s/%s", dir, e->d_name);
    read_card_file(path, c);
    if (c->n) {
      snprintf(c->name, sizeof c->name, "%s", e->d_name);
      s_card_files[i]++;
    }
  }
  closedir(d);
}

static int write_file(const char *name, const void *p, size_t n) {
  char path[600];
  FILE *f;
  int ok;
  snprintf(path, sizeof path, "%s/%s", s_dir, name);
  if (!(f = fopen(path, "wb")))
    return -1;
  ok = fwrite(p, 1, n, f) == n;
  return fclose(f) == 0 && ok ? 0 : -1;
}

/* The card's folder in the report, as at boot (port B has a card only when
 * its folder is there). */
static int write_card(int i) {
  char path[600];
  int k, bad = 0;
  if (s_card_files[i] < 0)
    return 0;
  snprintf(path, sizeof path, "%s/card%d", s_dir, i);
  sceIoMkdir(path, 0777);
  for (k = 0; k < s_card_files[i]; k++) {
    snprintf(path, sizeof path, "card%d/%.63s", i, s_cards[i][k].name);
    bad |= write_file(path, s_cards[i][k].p, s_cards[i][k].n);
  }
  return bad;
}

static int copy_file(const char *from, const char *name) {
  char path[600], buf[16384];
  FILE *in, *out;
  size_t n;
  int ok = 1;
  if (!(in = fopen(from, "rb")))
    return -1;
  snprintf(path, sizeof path, "%s/%s", s_dir, name);
  if (!(out = fopen(path, "wb"))) {
    fclose(in);
    return -1;
  }
  while ((n = fread(buf, 1, sizeof buf, in)) > 0)
    ok &= fwrite(buf, 1, n, out) == n;
  fclose(in);
  return fclose(out) == 0 && ok ? 0 : -1;
}

static FILE *open_in_dir(const char *name) {
  char path[600];
  snprintf(path, sizeof path, "%s/%s", s_dir, name);
  return fopen(path, "w");
}

/* At the loop top where a state can be saved (or was, bug_report_state=1):
 * nothing has run since, so the hashes, worked out in memory, are the
 * state's. */
static int write_report(int vblank) {
  char tags[SAVESTATE_HASHES][5], path[300];
  uint32_t hashes[SAVESTATE_HASHES], vram[4];
  PsxBugrepStats st;
  SaveStateInfo now;
  Logic l;
  FILE *f;
  int i, n, from;
  psx_bugrep_stats(&st);
  logic_now(&l);
  if (!(f = open_in_dir("pad.txt")))
    return -1;
  fprintf(f, "# spyro-vita bug report: the pad from vblank %d to %d (host --pad)\n",
          st.from_boot ? 0 : st.first_vblank, vblank);
  psx_bugrep_write_pad(f, st.from_boot ? 0 : st.first_vblank, vblank);
  fclose(f);
  if (!(f = open_in_dir("steps.txt")))
    return -1;
  n = psx_bugrep_write_steps(f, 0, vblank);
  fclose(f);
  if (!(f = open_in_dir("session.txt")))
    return -1;
  fprintf(f, "# spyro-vita bug report: the session in order, vblanks %d to %d (host --schedule)\n",
          st.from_boot ? 0 : st.first_vblank, vblank);
  psx_bugrep_write_session(f, k_names, L_N);
  fclose(f);
  from = vblank - s_secs * psx_region_vblank_hz();
  if (from < 0)
    from = 0;
  if (!(f = open_in_dir("last.txt")))
    return -1;
  fprintf(f, "# the last %d s: vblanks %d to %d\n", s_secs, from, vblank);
  psx_bugrep_write_pad(f, from, vblank);
  fclose(f);
  for (i = 0; i < 2; i++)
    if (write_card(i) != 0)
      vita_log("bugrep: cannot write card %d into the report", i);
  vita_log("bugrep: report at vblank %d in %s", vblank, s_dir);
  vita_log_flush();
  snprintf(path, sizeof path, "%s/spyro.log", vita_data_dir());
  copy_file(path, "spyro.log");
  snprintf(path, sizeof path, "%s/config.txt", vita_data_dir());
  copy_file(path, "config.txt");

  if (!(f = open_in_dir("report.txt")))
    return -1;
  fprintf(f, "# spyro-vita bug report (issue #339): tools/bugrep_replay.py replays it on the "
             "linux32 host\n");
  fprintf(f, "format=2\n");
  fprintf(f, "region=%s\n", psx_region()->serial);
  fprintf(f, "vblank_request=%d\n", s_req_vblank);
  fprintf(f, "vblank_state=%d\n", vblank);
  fprintf(f, "realtime=%d\n", g_vita_opts.realtime);
  fprintf(f, "from_boot=%d\n", st.from_boot && s_gap < 0);
  fprintf(f, "gap_vblank=%d\n", s_gap);
  fprintf(f, "state_loaded=%d\n", s_loaded);
  fprintf(f, "first_vblank=%d\n", st.first_vblank);
  fprintf(f, "events=%u\ndropped=%u\nlate_vsyncs=%d\n", st.events, st.dropped, n);
  fprintf(f, "pad_types=%d\n", st.pad_types);
  fprintf(f, "changes=%u\nsaves=%u\nloads=%u\nloads_other=%u\ncheats=%u\n", st.changes, st.saves,
          st.loads, st.loads_other, st.cheats);
  fprintf(f, "cards=%d%d\n", s_card_files[0] > 0, s_card_files[1] > 0);
  fprintf(f, "session=session.txt\n");
  fprintf(f, "vcache=%d\n", s_have_boot ? s_boot.v[L_VCACHE] : l.v[L_VCACHE]); /* 1: no host option */
  /* no host options: the replay gives them as SPYRO_TERRAIN_GPU and VC_HANDOVER */
  fprintf(f, "terrain_gpu=%d\nhandover=%d\n", (s_have_boot ? &s_boot : &l)->v[L_TERRAIN_GPU],
          (s_have_boot ? &s_boot : &l)->v[L_HANDOVER]);
  host_args(f, s_have_boot ? &s_boot : &l); /* the settings at boot: session.txt has the changes */
  fprintf(f, "now_");
  host_args(f, &l);
  savestate_now(&now);
  fprintf(f, "gamestate=%d\nlevel=%d\n", now.gamestate, now.level);
  n = savestate_hash(tags, hashes, SAVESTATE_HASHES);
  for (i = 0; i < n; i++)
    fprintf(f, "hash.%s=%08x\n", tags[i], (unsigned)hashes[i]);
  savestate_vram_hash(vram);
  if (g_Region == PSX_REGION_PAL) /* older PAL reports used the US hash boundaries */
    fprintf(f, "vram.height=256\n");
  fprintf(f, "vram.picture0=%08x\nvram.picture1=%08x\nvram.copy=%08x\nvram.textures=%08x\n",
          (unsigned)vram[0], (unsigned)vram[1], (unsigned)vram[2], (unsigned)vram[3]);
  fprintf(f, "[notes]\n");
  psx_bugrep_write_notes(f);
  return fclose(f) == 0 ? 0 : -1;
}

static void restore_dir(void); /* savestate_vita.c's folder back */

/* savestate_vita.c's tick, when a save or load just finished: returns the
 * message to show instead, or NULL (not the report's). */
const char *vita_bugrep_saved(const char *msg, int vblank) {
  if (!s_saving) {
    int slot, at = s_pend_vblank >= 0 ? s_pend_vblank : vblank;
    char what[16];
    s_pend_vblank = -1;
    if (!g_vita_bugrep_on || sscanf(msg, "STATE %d %15s", &slot, what) != 2 || slot < 1 || slot > 31)
      return NULL;
    if (!strcmp(what, "SAVED")) {
      psx_bugrep_state(at, PSX_BUGREP_SAVE, slot);
      s_saved_here |= 1u << slot;
    } else if (!strcmp(what, "LOADED")) {
      if (s_saved_here & (1u << slot)) {
        psx_bugrep_state(at, PSX_BUGREP_LOAD, slot); /* saved in this session: the host saved it too */
      } else {
        psx_bugrep_state(at, PSX_BUGREP_LOAD_OTHER, slot);
        if (!s_loaded)
          psx_bugrep_note(at, "state %d loaded, saved before this session: no replay past here", slot);
        s_loaded = 1;
      }
      /* what the state brought back is no change of the player's */
      logic_now(&s_logic);
      cheat_now(s_cheat);
    }
    return NULL;
  }
  s_saving = 0;
  if (s_state)
    restore_dir();
  if (strcmp(msg, s_state ? "STATE 1 SAVED" : "STATE READY")) {
    vita_log("bugrep: the report's %s failed (%s)", s_state ? "state" : "loop top", msg);
    return "BUG REPORT FAILED";
  }
  if (write_report(vblank) != 0) {
    vita_log("bugrep: cannot write the report in %s", s_dir);
    return "BUG REPORT FAILED";
  }
  return "BUG REPORT SAVED";
}

/* savestate_vita.c's tick, at every loop top. */
void vita_bugrep_tick(int vblank) {
  if (!g_vita_bugrep_on)
    return;
  if (!s_want || s_saving || savestate_pending())
    return;
  s_want = 0;
  {
    time_t t = time(NULL);
    struct tm *tm = localtime(&t);
    char base[300];
    snprintf(base, sizeof base, "%s/reports", vita_data_dir());
    sceIoMkdir(base, 0777);
    snprintf(s_dir, sizeof s_dir, "%s/%04d%02d%02d-%02d%02d%02d-v%d", base,
             tm ? tm->tm_year + 1900 : 0, tm ? tm->tm_mon + 1 : 0, tm ? tm->tm_mday : 0,
             tm ? tm->tm_hour : 0, tm ? tm->tm_min : 0, tm ? tm->tm_sec : 0, vblank);
  }
  if (sceIoMkdir(s_dir, 0777) < 0) {
    SceIoStat stat;
    if (sceIoGetstat(s_dir, &stat) < 0) {
      vita_log("bugrep: cannot make %s", s_dir);
      return;
    }
  }
  s_req_vblank = vblank;
  s_saving = 1;
  if (s_state) {
    savestate_set_dir(s_dir);
    savestate_request(0, 1); /* at the next loop top: state1.bin */
  } else {
    savestate_request_ready(); /* the same loop top, no file (#405) */
  }
  vita_log("bugrep: report asked at vblank %d%s", vblank,
           s_state ? ", with a save state (bug_report_state=1)" : "");
}

static void restore_dir(void) {
  char dir[256];
  savestate_set_dir(psx_region_path(dir, sizeof dir, vita_save_dir(), NULL, 1));
}

/* savestate_vita.c's init, after the memory cards' folder is set. */
void vita_bugrep_init(void) {
  psx_bugrep_init(g_vita_bugrep_on, s_kb);
  if (!g_vita_bugrep_on) {
    s_gap = 0; /* turned on later from the menu: the log doesn't start at boot */
    vita_log("bugrep: off (bug_report=0)");
    return;
  }
  read_card(0);
  read_card(1);
  vita_log("bugrep: the memory cards at boot: %d and %d files", s_card_files[0] > 0 ? s_card_files[0] : 0,
           s_card_files[1] > 0 ? s_card_files[1] : 0);
  vita_log("bugrep: recording the pad (L1+R1+SELECT or the menu's SAVE BUG REPORT writes "
           "a report; %d s in last.txt, at most %d KB)",
           s_secs, s_kb);
}
