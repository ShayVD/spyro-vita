/* Deterministic virtual time for the headless linux32 host
 * (docs/porting-plan.md §5): VSync(0) is exactly one vblank, nothing runs on
 * a timer (the clock and VSync itself: common/clock.c, libetc.c, D104). Also
 * PsyX's scene hooks, which here only handle isbg clears. */
#include "cheats_port.h"
#include "host.h"
#include "lod.h"
#include "psx_arena.h"
#include "psx_clock.h"
#include "psx_hooks.h"
#include "psx_vcache.h"

#include <assert.h>
#include <stdio.h>
#include <stdlib.h>

#include "psx/libetc.h"
#include "psx_gpu.h"

HostOpts g_host_opts = {.shot_dir = "."};
HostSchedule g_host_schedule; /* --schedule (schedule.c); none: all zero */

/* Standalone platform tests supply their own main and run no game checks.
 * The game executable overrides this with main.c's comparison results. */
__attribute__((weak)) int host_check_status(int code) { return code; }

int host_vblank_count(void) { return psx_clock_count(); }
void host_set_vblank(int vblank) { psx_clock_set(vblank); }

static int shot_due(int v) {
  int i;
  if (g_host_opts.shot_every > 0 && v % g_host_opts.shot_every == 0)
    return 1;
  for (i = 0; i < g_host_opts.nshots; i++)
    if (g_host_opts.shots[i] == v)
      return 1;
  return 0;
}

/* #302: the Vita's report window on the host (gpu_gl.c's, its clamps
 * line's counts): only the peaks are reset, so the exit lines stay whole */
void host_vcache_window(int vblank) {
  VCacheStats sum, win[2];
  psx_vcache_stats_take(win, &sum);
  host_log("vcache %d window: %u polygons, %u with every vertex found, %u vertices, %u found; "
           "%u projections clamped; %u polygons with a clamped vertex, %u of them with every "
           "vertex found; vertices not found: %u no entry, %u invalid, %u ambiguous; %u polygons "
           "found whole with depths 4x apart",
           vblank, sum.polys, sum.persp, sum.verts, sum.hits, sum.clamped, sum.clamp_polys,
           sum.clamp_persp, sum.miss_none, sum.miss_invalid, sum.miss_ambiguous, sum.spread);
  host_log_flush();
}

void host_vblank(void) {
  int v = psx_clock_tick();

  for (int i = 0; i < g_host_opts.npokes; i++)
    if (g_host_opts.pokes[i].vblank == v) {
      *(uint32_t *)PSX_ARENA(g_host_opts.pokes[i].addr) = g_host_opts.pokes[i].value;
      host_log("poke %08x = %08x", g_host_opts.pokes[i].addr,
               g_host_opts.pokes[i].value);
    }
  for (int i = 0; i < g_host_opts.ncheats; i++)
    if (g_host_opts.cheats[i].vblank == v &&
        !port_cheat_request(g_host_opts.cheats[i].cheat, g_host_opts.cheats[i].level))
      host_log("cheat %d refused at vblank %d (not available now)", g_host_opts.cheats[i].cheat, v);
  if (g_host_schedule.vblank)
    g_host_schedule.vblank(v);
  host_pad_vblank(v);
  psx_cd_vblank();
  psx_spu_vblank();
  psx_clock_callback();
  if (g_host_opts.out960)
    host_present_vblank();

  if (shot_due(v)) {
    char path[1024];
    snprintf(path, sizeof path, "%s/shot-%d.png", g_host_opts.shot_dir, v);
    if (host_shot_display(path) == 0)
      host_log("shot %s", path);
    if (g_host_opts.vram_shot) {
      snprintf(path, sizeof path, "%s/vram-%d.png", g_host_opts.shot_dir, v);
      host_shot_vram(path);
    }
    if (g_host_opts.moby_dump) {
      snprintf(path, sizeof path, "%s/mobys-%d.tsv", g_host_opts.shot_dir, v);
      spyro_moby_dump(path);
    }
    for (int i = 0; i < g_host_opts.npeeks; i++) {
      char line[600];
      int len = snprintf(line, sizeof line, "peek %08x:", g_host_opts.peeks[i].addr);
      for (int k = 0; k < g_host_opts.peeks[i].n && len < (int)sizeof line - 10; k++)
        len += snprintf(line + len, sizeof line - len, " %08x",
                        *(uint32_t *)PSX_ARENA(g_host_opts.peeks[i].addr + 4 * k));
      host_log("%s", line);
    }
  }
  if (g_host_opts.lod_stats && v % g_host_opts.lod_stats == 0) {
    char line[640]; /* as the Vita's (picture.c, D214): with dd_free's part (#271) */
    port_lod_report(line, sizeof line);
    if (line[0])
      host_log("lod %d: %s", v, line);
  }
  if (g_host_opts.vcache_every && v % g_host_opts.vcache_every == 0)
    host_vcache_window(v);
  spyro_trace_vblank(v);
  host_serve_vblank(v);
  host_step_vblank(v);
  {
    int code;
    if (spyro_sweep_done(&code)) {
      code = host_check_status(code);
      host_log("sweep over at vblank %d, exiting %d", v, code);
      host_audio_close();
      spyro_trace_close();
      host_log_flush();
      fflush(stdout);
      exit(code);
    }
  }
  if (g_host_opts.frames > 0 && v >= g_host_opts.frames) {
    host_log("--frames %d reached, exiting", g_host_opts.frames);
    host_audio_close();
    spyro_trace_close();
    host_log_flush();
    fflush(stdout);
    exit(host_check_status(0));
  }
}

/* VSync(0): one vblank, or with --hitch V:N at vblank V, N more before the
 * game goes on: its next update is a late one. --schedule's lines first
 * (the Vita's menu runs there) and its late VSyncs (schedule.c). */
void psx_platform_vsync(void) {
  int v, n;
  if (g_host_schedule.vsync)
    g_host_schedule.vsync();
  host_vblank();
  v = host_vblank_count();
  for (int i = 0; i < g_host_opts.nhitches; i++)
    if (g_host_opts.hitches[i].vblank == v) {
      host_log("hitch: %d more vblanks at vblank %d", g_host_opts.hitches[i].n, v);
      for (int k = 0; k < g_host_opts.hitches[i].n; k++)
        host_vblank();
      break;
    }
  for (n = g_host_schedule.late ? g_host_schedule.late(v) : 0; n > 0; n--)
    host_vblank();
}

void PsyX_UpdateInput(void) {}

/* DrawOTag/DrawPrim call this first. Draw anything DrawPrim left pending so
 * GPU order holds, then do the isbg clear once per PutDrawEnv (the real
 * PutDrawEnv clears when it is called; LIBGPU's copy of the env is ours to
 * mark as done). Returning 0 stops DrawOTag from dropping pending splits. */
char PsyX_BeginScene(void) {
  if (psx_gpu_split_count() > 0)
    psx_gpu_draw_splits();
  if (activeDrawEnv.isbg) {
    const RECT16 *c = &activeDrawEnv.clip;
    GR_ClearVRAM(c->x, c->y, c->w, c->h, activeDrawEnv.r0, activeDrawEnv.g0,
                 activeDrawEnv.b0);
    activeDrawEnv.isbg = 0;
  }
  return 0;
}

void PsyX_EndScene(void) {}
