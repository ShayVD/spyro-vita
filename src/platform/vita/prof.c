/* Per-frame CPU time on the Vita, by part (spyro.log's "time" lines every
 * 300 vblanks): game logic, PsyCross's OT walk, the software rasterizer, the
 * SPU/CD models, the present (convert + upload + draw) and the wait for the
 * display's vblank. Time is charged to whatever part is innermost; GPU entry
 * points are wrapped at link time (-Wl,--wrap=..., src/platform/vita/
 * CMakeLists.txt), so neither PsyCross nor gpu_soft.c changes. */
#include "vita.h"
#include "watchdog.h"
#include "psx_cdimage.h"
#include "psx_cdnative.h"
#include "psx_hooks.h"
#include "encore/platform.h"
#include "../../game/where_port.h"

#include <psp2/kernel/processmgr.h>
#include <stdio.h>
#include <string.h>

static const char *const k_names[PROF_COUNT] = {"game", "ot", "raster", "spu", "present", "wait"};

static uint64_t s_acc[PROF_COUNT]; /* microseconds since the last report */
static int s_stack[8];
static int s_depth;
static uint64_t s_mark;
static uint64_t s_busy_frame, s_worst, s_frame_t0;
static int s_frames;

static unsigned s_vram_gen; /* bumped by every VRAM write */

unsigned prof_vram_gen(void) { return s_vram_gen; }
void prof_vram_touch(void) { s_vram_gen++; } /* VRAM written behind the GR_* calls (D51) */

static uint64_t now_us(void) { return sceKernelGetProcessTimeWide(); }

static void charge(void) {
  uint64_t t = now_us();
  s_acc[s_depth ? s_stack[s_depth - 1] : PROF_GAME] += t - s_mark;
  s_mark = t;
}

/* The parts are the game thread's: the parse thread (D71) runs the wrapped
 * GR_* calls too, and its own report counts its time. */
void prof_enter(int part) {
  if (vita_parse_on_walker())
    return;
  charge();
  if (s_depth < (int)(sizeof s_stack / sizeof s_stack[0]))
    s_stack[s_depth] = part;
  s_depth++;
  g_wd.game_part = part; /* the hang line's breadcrumb (watchdog.c, D73) */
}

void prof_leave(void) {
  if (vita_parse_on_walker())
    return;
  charge();
  if (s_depth > 0)
    s_depth--;
  g_wd.game_part = s_depth ? s_stack[s_depth - 1] : PROF_GAME;
}

/* Fairy save operations are synchronous. Count the file calls separately
 * from the disc worker, including opening and closing the card file. */
static unsigned s_card_reads, s_card_writes, s_card_us;
static uint64_t s_card_mark;
typedef struct { unsigned us[CARD_PHASES]; } CardTimes;
static CardTimes s_card_times;

void psx_platform_card_phase(PsxCardPhase completed) {
  if (g_vita_opts.stats && g_vita_opts.io_trace) {
    uint64_t t = now_us();
    s_card_times.us[completed] += (unsigned)(t - s_card_mark);
    s_card_mark = t;
  }
}

#define CARD_CALL(name, count)                                                 \
  int __real_##name(int, char *, unsigned *, int, int);                         \
  int __wrap_##name(int chan, char *path, unsigned *buf, int off, int size) {    \
    const uint64_t start = now_us();                                           \
    s_card_mark = start;                                                       \
    int result = __real_##name(chan, path, buf, off, size);                     \
    s_card_us += (unsigned)(now_us() - start);                                  \
    count++;                                                                   \
    return result;                                                             \
  }
CARD_CALL(MemCardReadFile, s_card_reads)
CARD_CALL(MemCardWriteFile, s_card_writes)
#undef CARD_CALL

/* #417, #418. Keep the eight busiest slow frames per window. Defer I/O to
 * the ordinary report, especially when disc reads are already stalling. */
typedef struct {
  uint64_t busy;
  int vb;
  PortWhere where;
  PsxCdWait cd;
  PsxXaWait xa;
  unsigned reads, writes, card_us;
  CardTimes card;
  int queued, late;
} SlowFrame;
enum { SLOW_COUNT = 8 };
static SlowFrame s_slow[SLOW_COUNT];

/* Short reads can starve the mixer without making the top eight. Keep
 * these events in order and defer log writes until the window closes. */
enum { IO_COUNT = 32 };
static SlowFrame s_io[IO_COUNT];
static unsigned s_events;

static void slow_frame(int vb, int late, uint64_t busy) {
  PsxCdWait cd;
  PsxXaWait xa;
  int i, slot = 0;
  psx_cd_wait_take(&cd);
  psx_cdn_xa_wait_take(&xa);
  unsigned reads = s_card_reads, writes = s_card_writes, card_us = s_card_us;
  CardTimes card = s_card_times;
  s_card_times = (CardTimes){0};
  s_card_reads = s_card_writes = s_card_us = 0;
  if (!g_vita_opts.stats)
    return;
  const int event = g_vita_opts.io_trace && (cd.loads || xa.reads || reads || writes || late);
  const int trace = event && s_events++ < IO_COUNT;
  if (busy < 16667 && !trace)
    return;
  if (busy >= 16667) {
    for (i = 1; i < SLOW_COUNT; i++)
      if (s_slow[i].busy < s_slow[slot].busy)
        slot = i;
  }
  const int slow = busy >= 16667 && busy > s_slow[slot].busy;
  if (slow || trace) {
    SlowFrame f = {.busy = busy, .vb = vb, .cd = cd, .xa = xa, .reads = reads, .writes = writes,
                   .card_us = card_us, .card = card,
                   .queued = enc_audio_queued(), .late = late};
    port_where(&f.where);
    if (slow)
      s_slow[slot] = f;
    if (trace)
      s_io[s_events - 1] = f;
  }
}

/* Once per vblank, after the wait: the slowest vblank's busy time. */
void prof_vblank(int vb, int late) {
  uint64_t busy, total, t = now_us();
  int i;
  charge();
  if (!s_frame_t0)
    s_frame_t0 = t;
  for (total = 0, i = 0; i < PROF_COUNT; i++)
    total += s_acc[i];
  busy = total - s_acc[PROF_WAIT];
  if (busy - s_busy_frame > s_worst)
    s_worst = busy - s_busy_frame;
  slow_frame(vb, late, busy - s_busy_frame);
  s_busy_frame = busy;
  s_frames++;
}

void prof_report(int vblank) {
  char buf[256];
  int i, n;
  uint64_t total = 0, busy;
  if (!s_frames)
    return;
  charge();
  for (i = 0; i < PROF_COUNT; i++)
    total += s_acc[i];
  busy = total - s_acc[PROF_WAIT];
  n = snprintf(buf, sizeof buf, "time %d: per vblank ms", vblank);
  for (i = 0; i < PROF_COUNT; i++)
    n += snprintf(buf + n, sizeof buf - n, " %s %u.%02u", k_names[i],
                  (unsigned)(s_acc[i] / s_frames / 1000),
                  (unsigned)(s_acc[i] / s_frames % 1000 / 10));
  snprintf(buf + n, sizeof buf - n, "; busy %u%%, worst vblank %u.%u ms",
           (unsigned)(total ? busy * 100 / total : 0), (unsigned)(s_worst / 1000),
           (unsigned)(s_worst % 1000 / 100));
  vita_log("%s", buf);
  for (i = 0; i < SLOW_COUNT && s_slow[i].busy; i++) {
    const SlowFrame *f = &s_slow[i];
    vita_log("slow vb %d: level %d state %d load %d busy %u us, CD %u reads wait %u us, "
             "longest %u us at LBA %d for %d sectors, card %u reads %u writes %u us, audio %d frames",
             f->vb, f->where.level, f->where.gamestate, f->where.load_stage, (unsigned)f->busy,
             f->cd.loads, (unsigned)f->cd.wait_us, (unsigned)f->cd.longest_us,
             f->cd.lba, f->cd.sectors, f->reads, f->writes, f->card_us, f->queued);
  }
  for (unsigned j = 0; j < s_events && j < IO_COUNT; j++) {
    const SlowFrame *f = &s_io[j];
    vita_log("io vb %d: late on entry %d, level %d state %d load %d busy %u us, "
             "CD %u reads wait %u us, longest %u us at LBA %d for %d sectors, "
             "card %u reads %u writes %u us, audio %d frames",
             f->vb, f->late, f->where.level, f->where.gamestate, f->where.load_stage,
             (unsigned)f->busy, f->cd.loads, (unsigned)f->cd.wait_us, (unsigned)f->cd.longest_us,
             f->cd.lba, f->cd.sectors, f->reads, f->writes, f->card_us, f->queued);
    if (f->xa.reads)
      vita_log("xa miss vb %d: %u sectors read here in %u us, longest %u us at LBA %d",
               f->vb, f->xa.reads, (unsigned)f->xa.us, (unsigned)f->xa.longest_us, f->xa.lba);
    if (f->reads || f->writes)
      vita_log("card vb %d: prep %u us, open %u us, transfer %u us, close %u us",
               f->vb, f->card.us[CARD_PREP], f->card.us[CARD_OPEN],
               f->card.us[CARD_TRANSFER], f->card.us[CARD_CLOSE]);
  }
  if (s_events > IO_COUNT)
    vita_log("io trace: %u more events omitted", s_events - IO_COUNT);
  s_events = 0;
  memset(s_slow, 0, sizeof s_slow);
  memset(s_acc, 0, sizeof s_acc);
  s_frames = 0;
  s_busy_frame = 0;
  s_worst = 0;
}

/* ---- link-time wrappers (-Wl,--wrap=NAME) ---- */
#define WRAP_VOID(part, name, params, args)                                    \
  void __real_##name params;                                                   \
  void __wrap_##name params {                                                  \
    prof_enter(part);                                                          \
    if (part == PROF_RASTER)                                                   \
      s_vram_gen++;                                                            \
    __real_##name args;                                                        \
    prof_leave();                                                              \
  }

WRAP_VOID(PROF_OT, DrawOTag, (unsigned long *p), (p))
WRAP_VOID(PROF_OT, DrawPrim, (void *p), (p))
WRAP_VOID(PROF_RASTER, GR_DrawTriangles, (int start_vertex, int triangles),
          (start_vertex, triangles))
WRAP_VOID(PROF_RASTER, GR_CopyVRAM,
          (unsigned short *src, int x, int y, int w, int h, int dst_x, int dst_y),
          (src, x, y, w, h, dst_x, dst_y))
WRAP_VOID(PROF_RASTER, GR_ClearVRAM,
          (int x, int y, int w, int h, unsigned char r, unsigned char g, unsigned char b),
          (x, y, w, h, r, g, b))
WRAP_VOID(PROF_RASTER, GR_ReadVRAM, (unsigned short *dst, int x, int y, int dst_w, int dst_h),
          (dst, x, y, dst_w, dst_h))
