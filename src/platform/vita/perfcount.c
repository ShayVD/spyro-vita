/* Work counters (issue #160, D165): Encore's targets/vita/runtime/perfcount
 * (third_party/encore, vendored). One "vpk-perfcount:" line in
 * spyro.log every 300 vblanks, each counter the window's sum, which the
 * kit's targets/vita/tools/perf_report.py reads and compares between two runs.
 * Vita3K's timing is not evidence, but the work a frame does is the same
 * there and on the Vita (phase 8 of the port autopilot).
 *
 * Every counter is a running total kept where the work happens with a plain
 * add per event (or one per walk), and pulled once a vblank on the game
 * thread into the kit's counters (vpk_pc_add, ~28 atomic adds a vblank):
 * gpu_gl.c's GL calls and the game's draws there (vita_pc.h, g_vpc_gl), the
 * OT walk's packets (gpu_walk.c, one add a walk), the vertex cache's projections and lookups (vcache.c;
 * since #178 also its invalid projections, the polygons they sent back to affine, and the
 * projections the GTE clamped, the game thread's as the other vc.*)
 * and their cost (vcache.c's g_vcache_cost and g_vcache_pres_cost, D168: each thread's divisions,
 * probes and table lines, records and lookups added; issue #172) and the presenter's frames (present.c's g_present_stats). The shared code
 * needs nothing of the kit (the host links none), and no hot path has an
 * atomic (D165).
 * Keep the names stable: runs compare by name.
 *
 * #179: the vertex cache's record split and what its lookups found again
 * go on a line of their own, "vpk-perfcount-vc:" in the kit's format and
 * windows (perf_report.py --prefix vpk-perfcount-vc), since the kit's
 * table held 32 counters and 31 were taken (vpk_perfcount.h VPK_PC_MAX; 64
 * since Encore's kh1-vita change, #251 kept the two lines as they were):
 *  - vc.rec.kept, vc.rec.once, vc.rec.game: the logic draw's projections
 *    the game thread kept for its walk, worked out at once, and worked out
 *    in all (vcache.c g_vcache_rec[0]); vc.rec.div, vc.rec.probe,
 *    vc.rec.lines: what the game thread's records cost (the record part of
 *    vc.div, vc.probe, vc.lines), vc.rec.store: the lines of the store the
 *    kept ones were written to (not in vc.lines);
 *  - vc.walk.rec, vc.walk.div, vc.walk.lines: the projections its walk
 *    worked out and their cost (g_vcache_rec[1]);
 *  - vc.resolved, vc.derived, vc.hooked: the logic draw's frames' vertices
 *    found again from the frame's order (#181), from their polygon (#183)
 *    and from their renderer's hand-over (#189); vcp.*: the presenter's
 *    frames'.
 * #272: vc.far_full, the far and lfar slots refused (both tables, #296), and
 * the core-2 helper's (vc_helper=1): vc.help.rec, vc.help.ents (the
 * projections it worked out and the entries, g_vcache_rec[2]), vc.help.behind
 * (worked out at once by the game thread, the helper behind), vc.help.steal and
 * vc.help.drop (entries owners took before the helper, and while it worked on
 * its copy, which it then dropped: #272 attempt 2, an owner never waits). */
#include <stdio.h>

#include "vita.h"
#include "vita_pc.h"
#include "../../game/present.h"
#include "../common/psx_vcache.h"

int g_vpc[VPC_COUNT] = {[0 ... VPC_COUNT - 1] = -1}; /* -1: not registered, ignored */
unsigned g_vpc_gl[VPC_COUNT];

static const char *const k_names[VPC_COUNT] = {
    [VPC_GL_DRAWS] = "gl.draws",       [VPC_GL_TRIS] = "gl.tris",
    [VPC_GR_DRAWS] = "gr.draws",       [VPC_GR_TRIS] = "gr.tris",
    [VPC_GL_CLEARS] = "gl.clears",     [VPC_TEX_UPLOADS] = "tex.uploads",
    [VPC_TEX_BYTES] = "tex.bytes",     [VPC_VBO_UPLOADS] = "vbo.uploads",
    [VPC_VBO_BYTES] = "vbo.bytes",     [VPC_GL_READS] = "gl.reads",
    [VPC_GL_STATE] = "gl.state",       [VPC_GL_PROGRAMS] = "gl.programs",
    [VPC_GL_TEX_BINDS] = "gl.tex_binds", [VPC_GL_FBO_BINDS] = "gl.fbo_binds",
    [VPC_GL_UNIFORMS] = "gl.uniforms", [VPC_GL_ATTRIBS] = "gl.attribs",
    [VPC_OT_PACKETS] = "ot.packets",   [VPC_VC_PROJ] = "vc.proj",
    [VPC_VC_POLYS] = "vc.polys",       [VPC_VC_VERTS] = "vc.verts",
    [VPC_VC_MISSES] = "vc.misses",     [VPC_PRES_FRAMES] = "pres.frames",
    [VPC_VC_DIV] = "vc.div",           [VPC_VC_PROBE] = "vc.probe",
    [VPC_VC_LINES] = "vc.lines",       [VPC_VCP_DIV] = "vcp.div",
    [VPC_VCP_PROBE] = "vcp.probe",     [VPC_VCP_LINES] = "vcp.lines",
    [VPC_VC_INVALID] = "vc.invalid",   [VPC_VC_FALLBACK] = "vc.fallback",
    [VPC_VC_CLAMPED] = "vc.clamped",
};
_Static_assert(VPC_COUNT <= VPK_PC_MAX, "more counters than the kit's table holds");

/* the shared code's running totals (never reset; wrap-safe differences) */
extern unsigned g_psx_walk_packets[2]; /* gpu_walk.c: OT packets walked, the game's and its own walks' */
/* vcache.c's g_vcache_work (psx_vcache.h's VCW_*): the game thread's */
static const int k_vcw[] = {VPC_VC_PROJ,    VPC_VC_POLYS,    VPC_VC_VERTS,  VPC_VC_MISSES,
                            VPC_VC_INVALID, VPC_VC_FALLBACK, VPC_VC_CLAMPED};
_Static_assert(sizeof k_vcw / sizeof k_vcw[0] == VCW_N, "a vcache work counter without a name");

static unsigned s_gl0[VPC_COUNT], s_walk0, s_vc0[VCW_N], s_cost0[2][3];

/* one thread's cost counters (D168), records and lookups added: divisions,
 * probes, lines. The presenter's are another thread's plain adds, read as a
 * word each (as gpu_gl.c's); the game thread's are this thread's own. */
static void pull_cost(const unsigned *c, unsigned *last, int first) {
  static const int rec[3] = {VCC_REC_DIV, VCC_REC_PROBES, VCC_REC_LINES};
  static const int look[3] = {VCC_LOOK_DIV, VCC_LOOK_PROBES, VCC_LOOK_LINES};
  int i;
  for (i = 0; i < 3; i++) {
    unsigned v = __atomic_load_n(&c[rec[i]], __ATOMIC_RELAXED) +
                 __atomic_load_n(&c[look[i]], __ATOMIC_RELAXED);
    vpk_pc_add(g_vpc[first + i], v - last[i]);
    last[i] = v;
  }
}
static long long s_pres0;

/* #179's line (above) */
enum {
  VC2_KEPT, VC2_ONCE, VC2_GAME, VC2_DIV, VC2_PROBE, VC2_LINES, VC2_STORE, VC2_WALK, VC2_WDIV, VC2_WLINES,
  VC2_RESOLVED, VC2_DERIVED, VC2_HOOKED, VC2_PRESOLVED, VC2_PDERIVED, VC2_PHOOKED, VC2_FAR_FULL,
  VC2_HREC, VC2_HENTS, VC2_HBEHIND, VC2_HSTEAL, VC2_HDROP, VC2_N
};
static const char *const k_vc2[VC2_N] = {
    "vc.rec.kept", "vc.rec.once", "vc.rec.game", "vc.rec.div",  "vc.rec.probe",
    "vc.rec.lines", "vc.rec.store", "vc.walk.rec", "vc.walk.div", "vc.walk.lines", "vc.resolved",
    "vc.derived",  "vc.hooked",   "vcp.resolved", "vcp.derived", "vcp.hooked", "vc.far_full",
    "vc.help.rec", "vc.help.ents", "vc.help.behind", "vc.help.steal", "vc.help.drop"};
static unsigned s_vc2[VC2_N], s_vc2_0[VC2_N], s_vc2_first, s_vc2_last, s_vc2_frames;

/* the running totals, read as a word each (other threads add) */
static void vc2_now(unsigned *v) {
  static const int rec[7] = {VCR_KEPT, VCR_ONCE, VCR_WORKED, VCR_DIV, VCR_PROBES, VCR_LINES, VCR_STORE};
  int i, k;
  for (i = 0; i < 7; i++)
    v[VC2_KEPT + i] = __atomic_load_n(&g_vcache_rec[0][rec[i]], __ATOMIC_RELAXED);
  v[VC2_WALK] = __atomic_load_n(&g_vcache_rec[1][VCR_WORKED], __ATOMIC_RELAXED);
  v[VC2_WDIV] = __atomic_load_n(&g_vcache_rec[1][VCR_DIV], __ATOMIC_RELAXED);
  v[VC2_WLINES] = __atomic_load_n(&g_vcache_rec[1][VCR_LINES], __ATOMIC_RELAXED);
  v[VC2_HREC] = __atomic_load_n(&g_vcache_rec[2][VCR_WORKED], __ATOMIC_RELAXED);
  v[VC2_HENTS] = __atomic_load_n(&g_vcache_rec[2][VCR_ENTS], __ATOMIC_RELAXED);
  v[VC2_HBEHIND] = __atomic_load_n(&g_vcache_rec[0][VCR_BEHIND], __ATOMIC_RELAXED);
  v[VC2_HSTEAL] = __atomic_load_n(&g_vcache_rec[0][VCR_STEAL], __ATOMIC_RELAXED) +
                 __atomic_load_n(&g_vcache_rec[1][VCR_STEAL], __ATOMIC_RELAXED);
  v[VC2_HDROP] = __atomic_load_n(&g_vcache_rec[0][VCR_DROP], __ATOMIC_RELAXED) +
                __atomic_load_n(&g_vcache_rec[1][VCR_DROP], __ATOMIC_RELAXED);
  v[VC2_FAR_FULL] = __atomic_load_n(&g_vcache_stats[0].far_full, __ATOMIC_RELAXED) +
                    __atomic_load_n(&g_vcache_stats[1].far_full, __ATOMIC_RELAXED);
  for (k = 0; k < 2; k++) {
    const VCacheStats *const st = &g_vcache_stats[k];
    unsigned h = 0;
    for (i = 0; i < VCD_WHO_N; i++)
      h += __atomic_load_n(&st->hooked[i], __ATOMIC_RELAXED);
    v[(k ? VC2_PRESOLVED : VC2_RESOLVED)] = __atomic_load_n(&st->resolved, __ATOMIC_RELAXED);
    v[(k ? VC2_PDERIVED : VC2_DERIVED)] = __atomic_load_n(&st->derived, __ATOMIC_RELAXED);
    v[(k ? VC2_PHOOKED : VC2_HOOKED)] = h;
  }
}

static void vc2_emit(void) {
  char line[VC2_N * 32 + 64];
  int n = snprintf(line, sizeof line, "vpk-perfcount-vc: w %u %u %u", s_vc2_first, s_vc2_last,
                   s_vc2_frames), i;
  for (i = 0; i < VC2_N; i++) {
    if (n > 0 && (size_t)n < sizeof line)
      n += snprintf(line + n, sizeof line - (size_t)n, " %s=%u", k_vc2[i], s_vc2[i]);
    s_vc2[i] = 0;
  }
  vita_log("%s", line);
  s_vc2_frames = 0;
}

/* a vblank's increase, and the line every window (the kit's: 300) */
static void vc2_vblank(unsigned vblank, int flush) {
  unsigned v[VC2_N];
  int i;
  vc2_now(v);
  for (i = 0; i < VC2_N; i++) {
    s_vc2[i] += v[i] - s_vc2_0[i];
    s_vc2_0[i] = v[i];
  }
  if (flush) {
    if (s_vc2_frames)
      vc2_emit();
    return;
  }
  if (s_vc2_frames == 0)
    s_vc2_first = vblank;
  s_vc2_last = vblank;
  if (++s_vc2_frames >= 300)
    vc2_emit();
}

void vita_pc_init(void) {
  VpkPerfcountConfig c = {300, "vpk-perfcount", vita_log};
  int i;
  vpk_pc_init(&c);
  for (i = 0; i < VPC_COUNT; i++)
    g_vpc[i] = vpk_pc_register(k_names[i]);
  vc2_now(s_vc2_0); /* (#179's line: from here) */
  vita_log("perfcount: a vpk-perfcount line every %u vblanks, %d counters (D165)", c.window,
           VPC_COUNT);
}

/* the pulled counters' increase since the last vblank */
static void pull(void) {
  unsigned w = __atomic_load_n(&g_psx_walk_packets[0], __ATOMIC_RELAXED) +
               __atomic_load_n(&g_psx_walk_packets[1], __ATOMIC_RELAXED);
  long long p = g_present_stats.interp_frames;
  int i;
  for (i = 0; i < VPC_OT_PACKETS; i++) { /* gpu_gl.c's: a word read, whatever thread adds */
    unsigned v = __atomic_load_n(&g_vpc_gl[i], __ATOMIC_RELAXED);
    vpk_pc_add(g_vpc[i], v - s_gl0[i]);
    s_gl0[i] = v;
  }
  vpk_pc_add(g_vpc[VPC_OT_PACKETS], w - s_walk0);
  s_walk0 = w;
  for (i = 0; i < VCW_N; i++) {
    unsigned v = g_vcache_work[i];
    vpk_pc_add(g_vpc[k_vcw[i]], v - s_vc0[i]);
    s_vc0[i] = v;
  }
  vpk_pc_add(g_vpc[VPC_PRES_FRAMES], (unsigned)(p - s_pres0));
  s_pres0 = p;
  pull_cost(g_vcache_cost, s_cost0[0], VPC_VC_DIV);
  pull_cost(g_vcache_pres_cost, s_cost0[1], VPC_VCP_DIV);
}

void vita_pc_vblank(int vblank) {
  pull();
  vpk_pc_frame((unsigned)vblank);
  vc2_vblank((unsigned)vblank, 0);
}

void vita_pc_flush(void) {
  pull();
  vpk_pc_flush();
  vc2_vblank(0, 1);
}
