/* The presenter's thread (stage 7f, decisions D126): the in-between frame
 * (in every gamestate since 7g, D128; not in an attract demo at 16:9 since
 * #227, below) and the attract demos' 16:9 real frame (#220) are drawn
 * here, on a core of its own, beside the
 * logic draw on the game thread (src/game/present.c's presenter, recording
 * into gpu_thread.c's buffers). Where (#195):
 *  - pres_core=1 (default): core 1, the mixer's, the XA reader's and the
 *    parse thread's, behind them all (pres_prio=, default 0x9A, below the
 *    parse thread's 0x98). There the logic walk N (parse.c) preempts it,
 *    unless parse_thread=2 walks that list on the game thread while this
 *    thread's job is posted and not joined (parse.c);
 *  - pres_core=2: core 2, behind the render thread (0x80);
 *  - pres_core=3: core 3 when the start-up check (parse.c, D71) found a
 *    thread of ours may run there.
 * pres_prio=N (0x40 to 0xBF) sets its priority on any of them: 0x96 puts
 * it ahead of the parse thread on core 1.
 *
 * The game thread hands it one job a tick (vita_pres_post) and joins it
 * before the next update (vita_pres_wait, from port_present_pres_join).
 * In an attract demo at 16:9 the in-between frame runs inline on the game
 * thread and only the 16:9 real frame comes here, joined after the logic
 * draw (#227, D222). pres_demo_inline=0 (main.c, #232) gives D211's order
 * back: both come here (#220), the in-between frame joined before the real
 * frame starts. */
#include "vita.h"
#include "../../game/present.h"
#include "../common/psx_vcache.h"

#include <psp2/kernel/cpu.h>
#include <psp2/kernel/processmgr.h>
#include <psp2/kernel/threadmgr.h>

#define PRIORITY 0x9A /* behind the parse thread (0x98): the logic's list first */
#define STACK (256 << 10)

int g_vita_pres_prio = PRIORITY; /* config.txt pres_prio= (main.c, #195) */

static SceUID s_th = -1, s_go, s_done;
static int s_core, s_prio = PRIORITY;
static void (*volatile s_fn)(void);
static int s_pending; /* game thread: a job posted, not joined (parse.c's parse_thread=2 asks) */
static volatile uint32_t s_busy_us, s_jobs; /* counted up; the report takes the differences */
extern unsigned g_faces_in_place; /* src/game/render_ctx.c (moby_hand.c) */

static unsigned long long now_us(void) { return sceKernelGetProcessTimeWide(); }

static int pres_main(SceSize args, void *argp) {
  (void)args;
  (void)argp;
  for (;;) {
    unsigned long long t0;
    sceKernelWaitSema(s_go, 1, NULL);
    t0 = now_us();
    s_fn();
    s_busy_us += (uint32_t)(now_us() - t0);
    s_jobs++;
    sceKernelSignalSema(s_done, 1);
  }
  return 0;
}

int vita_pres_thread_up(void) { return s_th >= 0; }

/* The game thread: 1 from a job's post to its join */
int vita_pres_pending(void) { return s_pending; }

void vita_pres_post(void (*fn)(void)) {
  s_fn = fn;
  s_pending = 1;
  sceKernelSignalSema(s_go, 1);
}

void vita_pres_wait(void) {
  unsigned long long t0 = now_us();
  prof_enter(PROF_WAIT);
  for (;;) {
    SceUInt tmo = 5000000;
    if (sceKernelWaitSema(s_done, 1, &tmo) >= 0)
      break;
    vita_log("pres: still waiting for the presenter's frame after %u s",
             (unsigned)((now_us() - t0) / 1000000));
  }
  s_pending = 0;
  prof_leave();
}

void vita_pres_init(void) {
  unsigned mask = SCE_KERNEL_CPU_MASK_USER_1;
  SceUID th;
  if (!g_vita_opts.pres_thread) {
    vita_log("pres: pres_thread=0: the presenter draws on the game thread (as 7e, D125)");
    return;
  }
  g_present_pres = vita_gpu_pres_out();
  if (!g_present_pres) {
    vita_log("pres: the presenter's thread needs gpu=1, render_thread=1 and its buffers: the "
             "presenter draws on the game thread (D126)");
    return;
  }
  s_core = 1;
  if (g_vita_opts.pres_core == 2) {
    mask = SCE_KERNEL_CPU_MASK_USER_2; /* the render thread's (#195) */
    s_core = 2;
  } else if (g_vita_opts.pres_core == 3) {
    if (vita_core3_ok()) {
      mask = SCE_KERNEL_CPU_MASK_SYSTEM;
      s_core = 3;
    } else {
      vita_log("pres: pres_core=3, but core 3 isn't usable (the cores line): core 1");
    }
  } else if (g_vita_opts.pres_core != 1) {
    vita_log("pres: pres_core=%d isn't 1, 2 or 3: core 1", g_vita_opts.pres_core);
  }
  s_prio = PRIORITY;
  if (g_vita_pres_prio >= 0x40 && g_vita_pres_prio <= 0xBF)
    s_prio = g_vita_pres_prio;
  else
    vita_log("pres: pres_prio=0x%x isn't 0x40 to 0xBF: 0x%x", (unsigned)g_vita_pres_prio, PRIORITY);
  s_go = sceKernelCreateSema("spyro_pres_go", 0, 0, 1, NULL);
  s_done = sceKernelCreateSema("spyro_pres_done", 0, 0, 1, NULL);
  th = sceKernelCreateThread("spyro_pres", pres_main, s_prio, STACK, 0, (int)mask, NULL);
  if (s_go < 0 || s_done < 0 || th < 0 || sceKernelStartThread(th, 0, NULL) < 0) {
    vita_log("pres: no thread (%08x): the presenter draws on the game thread", (unsigned)th);
    g_present_pres = NULL;
    return;
  }
  s_th = th;
  vita_log("pres: the presenter draws the in-between frame on its own thread, core %d, "
           "priority 0x%x, beside the logic draw (stage 7f, D126; every gamestate, D128; "
           "pres_core=, pres_prio=, #195), and the attract demos' 16:9 real frame (#220); "
           "in those demos the in-between frame %s",
           s_core, s_prio,
           g_present_demo_inline ? "runs inline on the game thread (pres_demo_inline=1, #227)"
                                 : "comes here too, joined before the real frame "
                                   "(pres_demo_inline=0, D211)");
}

static void vchelp_report(int vblank); /* #272, below */

/* "pres" line: the presenter's frames, its thread's time, the game
 * thread's waits for it, and the render thread's side (and #272's vchelp
 * line, with vc_helper set) */
void vita_pres_report(int vblank) {
  static unsigned long long t0;
  static int v0;
  static uint32_t busy0, jobs0;
  static unsigned faces0;
  unsigned long long t = now_us();
  PresentPresStats s;
  uint32_t rt[6] = {0, 0, 0, 0, 0, 0}, busy = s_busy_us, jobs = s_jobs;
  vchelp_report(vblank);
  port_present_pres_stats(&s);
  if (g_present_pres)
    vita_gpu_pres_report(rt);
  if (t0 && vblank > v0 && (s.worker_frames || s.inline_frames)) {
    unsigned n = (unsigned)(vblank - v0), wall = (unsigned)(t - t0), b = busy - busy0;
    vita_log("pres %d: %lld frames on core %d, %lld inline; its thread busy %u.%02u ms per vblank "
             "(%u%%, %u jobs); the game thread waited for it %lld.%02lld ms per vblank in %lld of "
             "the joins; the render thread ran %u of its buffers, passed %u by (not ready by their "
             "vblank) and waited %u.%02u ms per vblank for them; %u waits for a free buffer, %u "
             "too big; %lld display environments not the presenter's, %lld frames uncaptured; "
             "%u face lists too long for the logic draw's copy (replaced in place); %u presents of "
             "a slot never filed (the screen kept)",
             vblank, s.worker_frames, s_core, s.inline_frames, b / n / 1000, b / n % 1000 / 10,
             wall ? (unsigned)(b * 100ull / wall) : 0, jobs - jobs0, s.join_wait_us / n / 1000,
             s.join_wait_us / n % 1000 / 10, s.joins_waited, rt[0], rt[1], rt[2] / n / 1000,
             rt[2] / n % 1000 / 10, rt[3], rt[4], s.disp_misses, s.uncaptured,
             g_faces_in_place - faces0, rt[5]);
  }
  faces0 = g_faces_in_place;
  t0 = t;
  v0 = vblank;
  busy0 = busy;
  jobs0 = jobs;
}

/* The vertex cache's helper (#272, D270; docs/vcache-core2.md): with
 * vc_helper=1 (main.c) a thread on core 2 works out the logic draw's kept
 * projections while the game thread records (vcache.c
 * psx_vcache_helper_loop). Behind the render thread (0x80) and a presenter
 * there (0x9A, pres_core=2), so it takes only their idle time. It sleeps on
 * a semaphore with a timeout and is woken by the game thread with the
 * render thread's sleeping-flag exchange (gpu_thread.c s_rt_sleeping; the
 * flag is vcache.c's). Its run array is vcache.c's, so the stack is small. */
#define VH_PRIORITY 0xA8
#define VH_STACK (64 << 10)

static SceUID s_vh_sema = -1, s_vh_th = -1;

static void vh_sleep(unsigned us) {
  SceUInt t = us;
  sceKernelWaitSema(s_vh_sema, 1, &t);
}
static void vh_wake(void) { sceKernelSignalSema(s_vh_sema, 1); }

static int vh_main(SceSize args, void *argp) {
  static const PsxVcacheHelperOps ops = {vh_sleep, vh_wake};
  (void)args;
  (void)argp;
  psx_vcache_helper_loop(&ops);
  return 0;
}

/* main.c, after vita_pres_init: 0 when the helper runs (vc_helper=1) */
int vita_vchelp_init(void) {
  SceUID th;
  s_vh_sema = sceKernelCreateSema("spyro_vchelp_go", 0, 0, 1, NULL);
  th = s_vh_sema < 0 ? -1
                     : sceKernelCreateThread("spyro_vchelp", vh_main, VH_PRIORITY, VH_STACK, 0,
                                             SCE_KERNEL_CPU_MASK_USER_2, NULL);
  if (th < 0 || sceKernelStartThread(th, 0, NULL) < 0) {
    vita_log("vchelp: no thread (%08x): vc_helper=0 (#272)", (unsigned)th);
    return -1;
  }
  s_vh_th = th;
  vita_log("vchelp: the vertex cache's kept projections worked out on core 2, priority 0x%x, "
           "below the render thread (vc_helper=1, #272, D270)",
           VH_PRIORITY);
  return 0;
}

/* "vchelp" line (with vc_helper set): per vblank the projections the
 * helper worked out and its busy time, the game thread's keeps and its
 * projections worked out at once with the helper behind; owners' takes
 * before the helper, while it worked on its copy (dropped) and of its
 * staged copies (adopted): an owner never waits for it (#272 attempt 2);
 * the handshake's waits and the longest, and far_full (vcache.c's `vcache
 * far:` line has it too) */
static void vchelp_report(int vblank) {
  static unsigned long long t0;
  static int v0;
  static PsxVcacheHelperStats l;
  const unsigned long long t = now_us();
  PsxVcacheHelperStats s;
  if (!psx_vcache_helper_mode())
    return;
  psx_vcache_helper_stats(&s);
  if (t0 && vblank > v0) {
    const unsigned n = (unsigned)(vblank - v0), wall = (unsigned)(t - t0),
                   b = s.busy_us - l.busy_us;
    vita_log("vchelp %d: vc_helper=%d; the helper worked out %u projections per vblank (%u "
             "entries), busy %u.%02u ms per vblank (%u%%); the game thread kept %u, worked out "
             "%u at once with the helper behind; owners took %u entries before it, %u while it "
             "worked on them (its copies dropped) and adopted %u of its copies, never waiting; "
             "%u table handovers waited (worst %u us since the start); far_full %u",
             vblank, psx_vcache_helper_mode(), (s.worked - l.worked) / n, s.ents - l.ents,
             b / n / 1000, b / n % 1000 / 10, wall ? (unsigned)(b * 100ull / wall) : 0,
             (s.kept - l.kept) / n, (s.behind - l.behind) / n, s.steal - l.steal,
             s.drop - l.drop, s.adopt - l.adopt, s.hs_wait - l.hs_wait, s.hs_max_us,
             s.far_full - l.far_full);
  }
  t0 = t;
  v0 = vblank;
  l = s;
}
