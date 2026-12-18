/* Bug reports (issue #339, after OpenPete's F9): L1+R1+SELECT pressed
 * together, or the options menu's SAVE BUG REPORT, writes a folder under
 * ux0:data/spyro/reports/ that the linux32 host can replay
 * (tools/bugrep_replay.py; README "Sending a bug report"):
 *   report.txt  what the report is: the vblanks, the game's settings as the
 *               host's options, each save-state chunk's hash, the notes
 *   pad.txt     every vblank's pad since boot, as a --pad script (and the
 *               Vita's pad=); steps.txt the late VSyncs (real time) as --hitch
 *   last.txt    the last bug_report_secs seconds of it (default 60)
 *   state1.bin  a save state of that moment (src/game/savestate.c)
 *   card0, card1  the memory cards as they were at boot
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
#include "../../game/savestate.h"
#include "../../game/present.h"
#include "../../game/lod.h"
#include "../../game/tick60.h"
#include "../../game/port_controls.h"
#include "../../game/cheats_port.h"

#include <psp2/io/stat.h>
#include <psp2/kernel/processmgr.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

extern int g_psx_spu_native;     /* psx_spu.h: the native mix (mixer=3) */
const char *psx_mcrd_root(void); /* libmcrd.c: the memory cards' folder */
extern int g_native_draw, g_nd_fast, g_nd_direct; /* src/game/native_draw.c (D82, D92, D99) */
const char *vita_data_dir(void);  /* main.c */
const char *vita_save_dir(void);  /* main.c */

#define B_SELECT 0x0001
#define B_L1 0x0400
#define B_R1 0x0800
#define COMBO (B_SELECT | B_L1 | B_R1)
#define STATS_EVERY 1800 /* a "bugrep:" line every 30 s */
#define CARD_BYTES (128 * 1024)

int g_vita_bugrep_on = 1; /* bug_report= (savestate_vita.c's BUG REPORTS row) */
static int s_secs = 60;   /* bug_report_secs= */
static int s_kb = 4096;   /* bug_report_kb= */
static int s_test = -1;   /* bug_report_test=V */
static int s_want;        /* a report asked for, not yet begun */
static int s_saving;      /* its state asked for: report_saved() finishes it */
static int s_req_vblank;  /* the loop top that asked for the state */
static uint16_t s_prev;   /* the buttons the vblank before (the combo's edge) */
static char s_dir[400];   /* the report's folder */
static unsigned char *s_cards[2]; /* the cards at boot (NULL: none) */
static unsigned s_card_len[2];
static int s_loaded;      /* a state was loaded: no replay from boot */
static unsigned long long s_us, s_us0; /* the recorder's time, and at the last line */
static unsigned long long s_work0;

/* ---- what the game logic depends on, as the host's options ---- */

typedef struct {
  int analog, free_camera, invert_x, invert_y, speed, no_recentre;
  int widescreen, ws_logic, ws_exact, interp, interp_mobys, interp_anim;
  int tick60, lod_scale, lod_budget, lod_free, skip_logos, cd_native, spu_native, pal50;
  int native_draw, nd_fast, nd_direct; /* what the renderers write to the primitive buffers */
} Logic;

static Logic s_logic;

static void logic_now(Logic *l) {
  memset(l, 0, sizeof *l);
  l->analog = g_vita_opts.analog;
  l->free_camera = g_port_controls.free_camera;
  l->invert_x = g_port_controls.invert_x;
  l->invert_y = g_port_controls.invert_y;
  l->speed = g_port_controls.speed;
  l->no_recentre = g_port_controls.no_recentre;
  l->widescreen = g_present.widescreen;
  l->ws_logic = g_present.ws_logic;
  l->ws_exact = g_present.ws_exact;
  l->interp = g_present.interp;
  l->interp_mobys = g_present.interp_mobys;
  l->interp_anim = g_present.interp_anim;
  l->tick60 = g_tick60_mode;
  l->lod_scale = g_lod.scale;
  l->lod_budget = g_lod.budget;
  l->lod_free = g_lod.grow_free;
  l->skip_logos = g_port_skip_logos;
  l->cd_native = g_vita_opts.cd_native;
  l->spu_native = g_psx_spu_native;
  l->pal50 = g_RegionPal50;
  l->native_draw = g_native_draw;
  l->nd_fast = g_nd_fast;
  l->nd_direct = g_nd_direct;
}

static void host_args(FILE *f, const Logic *l) {
  fprintf(f, "host_args=");
  if (l->analog)
    fprintf(f, " --analog");
  if (l->free_camera)
    fprintf(f, " --free-camera");
  if (l->invert_x)
    fprintf(f, " --cam-invert-x");
  if (l->invert_y)
    fprintf(f, " --cam-invert-y");
  if (l->speed != 100)
    fprintf(f, " --cam-speed %d", l->speed);
  if (l->no_recentre)
    fprintf(f, " --no-cam-recentre");
  if (l->widescreen)
    fprintf(f, l->ws_logic ? " --widescreen-logic" : l->ws_exact ? " --widescreen-exact" : " --widescreen");
  if (l->interp)
    fprintf(f, !l->interp_mobys ? " --interp-camera" : !l->interp_anim ? " --interp-no-anim" : " --interp");
  if (l->tick60)
    fprintf(f, " --tick60");
  if (l->lod_scale != LOD_ONE)
    fprintf(f, " --draw-distance %d.%02d", l->lod_scale / LOD_ONE, l->lod_scale % LOD_ONE * 100 / LOD_ONE);
  if (l->lod_scale != LOD_ONE && l->lod_budget != LOD_BUDGET_60) /* the budget only limits a longer distance */
    fprintf(f, " --lod-budget %d", l->lod_budget / 1024);
  if (l->lod_scale != LOD_ONE && !l->lod_free)
    fprintf(f, " --dd-free 0");
  if (l->skip_logos)
    fprintf(f, " --skip-logos");
  if (l->cd_native)
    fprintf(f, " --cd-native");
  if (l->spu_native)
    fprintf(f, " --mixer 3");
  if (l->pal50)
    fprintf(f, " --pal50");
  if (l->native_draw) /* the primitive buffers hold what the native draw lists leave (D82) */
    fprintf(f, "%s --nd-fast %d%s", l->native_draw == 2 ? " --native-draw-parse" : " --native-draw",
            l->nd_fast, l->nd_direct ? " --nd-direct" : "");
  fputc('\n', f);
}

/* ---- the menu's rows (savestate_vita.c's SAVE section) and config.txt ---- */

void vita_bugrep_on_change(void) {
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

static void read_card(int i) {
  char path[300];
  FILE *f;
  long n;
  snprintf(path, sizeof path, "%s/card%d", psx_mcrd_root(), i);
  if (!(f = fopen(path, "rb")))
    return;
  fseek(f, 0, SEEK_END);
  n = ftell(f);
  fseek(f, 0, SEEK_SET);
  if (n > 0 && n <= CARD_BYTES && (s_cards[i] = malloc((size_t)n)) &&
      fread(s_cards[i], 1, (size_t)n, f) == (size_t)n)
    s_card_len[i] = (unsigned)n;
  fclose(f);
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

/* Right after the state's save, at the same loop top: nothing has run
 * since, so the hashes are the state's. */
static int write_report(int vblank) {
  char tags[16][5], path[300];
  uint32_t hashes[16];
  PsxBugrepStats st;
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
  from = vblank - s_secs * psx_region_vblank_hz();
  if (from < 0)
    from = 0;
  if (!(f = open_in_dir("last.txt")))
    return -1;
  fprintf(f, "# the last %d s: vblanks %d to %d\n", s_secs, from, vblank);
  psx_bugrep_write_pad(f, from, vblank);
  fclose(f);
  for (i = 0; i < 2; i++)
    if (s_card_len[i]) {
      snprintf(path, sizeof path, "card%d", i);
      write_file(path, s_cards[i], s_card_len[i]);
    }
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
  fprintf(f, "format=1\n");
  fprintf(f, "region=%s\n", psx_region()->serial);
  fprintf(f, "vblank_request=%d\n", s_req_vblank);
  fprintf(f, "vblank_state=%d\n", vblank);
  fprintf(f, "realtime=%d\n", g_vita_opts.realtime);
  fprintf(f, "from_boot=%d\n", st.from_boot && !s_loaded);
  fprintf(f, "state_loaded=%d\n", s_loaded);
  fprintf(f, "first_vblank=%d\n", st.first_vblank);
  fprintf(f, "events=%u\ndropped=%u\nlate_vsyncs=%d\n", st.events, st.dropped, n);
  fprintf(f, "pad_types=%d\n", st.pad_types);
  fprintf(f, "cards=%d%d\n", s_card_len[0] > 0, s_card_len[1] > 0);
  host_args(f, &l);
  n = savestate_hash(tags, hashes, 16);
  for (i = 0; i < n; i++)
    fprintf(f, "hash.%s=%08x\n", tags[i], (unsigned)hashes[i]);
  fprintf(f, "[notes]\n");
  psx_bugrep_write_notes(f);
  return fclose(f) == 0 ? 0 : -1;
}

static void restore_dir(void); /* savestate_vita.c's folder back */

/* savestate_vita.c's tick, when a save or load just finished: returns the
 * message to show instead, or NULL (not the report's). */
const char *vita_bugrep_saved(const char *msg, int vblank) {
  if (!s_saving) {
    if (strstr(msg, "LOADED")) {
      s_loaded = 1;
      psx_bugrep_note(vblank, "a save state was loaded: no replay from boot past here");
    }
    return NULL;
  }
  s_saving = 0;
  restore_dir();
  if (!strstr(msg, "SAVED")) {
    vita_log("bugrep: the report's state failed (%s)", msg);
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
  Logic l;
  if (!g_vita_bugrep_on)
    return;
  logic_now(&l);
  if (memcmp(&l, &s_logic, sizeof l)) {
    psx_bugrep_note(vblank, "the settings changed (the replay keeps the report's)");
    s_logic = l;
  }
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
  savestate_set_dir(s_dir);
  savestate_request(0, 1); /* at the next loop top: state1.bin */
  vita_log("bugrep: report asked at vblank %d", vblank);
}

static void restore_dir(void) {
  char dir[256];
  savestate_set_dir(psx_region_path(dir, sizeof dir, vita_save_dir(), NULL, 1));
}

/* savestate_vita.c's init, after the memory cards' folder is set. */
void vita_bugrep_init(void) {
  psx_bugrep_init(g_vita_bugrep_on, s_kb);
  logic_now(&s_logic);
  if (!g_vita_bugrep_on) {
    vita_log("bugrep: off (bug_report=0)");
    return;
  }
  read_card(0);
  read_card(1);
  vita_log("bugrep: recording the pad (L1+R1+SELECT or the menu's SAVE BUG REPORT writes "
           "a report; %d s in last.txt, at most %d KB)",
           s_secs, s_kb);
}
