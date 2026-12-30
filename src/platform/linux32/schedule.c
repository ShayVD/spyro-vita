/* --schedule FILE (issue #342, D308): a recorded session played back in the
 * order it happened, for tools/bugrep_replay.py (a Vita bug report's
 * session.txt, src/platform/common/bugrep.c). One line an event:
 *   V:N  or  V late N    a late VSync: at the VSync whose first vblank is V,
 *                        N more vblanks pass (as --hitch V:N, but any N and
 *                        any number of them)
 *   V <buttons>          the pad from V (the --pad format, sticks with
 *                        --analog); a schedule with pad lines drives the
 *                        pad: a state load doesn't rewind it
 *   V set NAME=VALUE     a setting changed in the menu, at the start of the
 *                        VSync whose first vblank is V (the Vita's menu runs
 *                        there): analog, free_camera, invert_x, invert_y,
 *                        speed, no_recentre, widescreen, ws_logic, ws_exact,
 *                        interp, interp_mobys, interp_anim, lod_scale,
 *                        lod_budget, lod_free, skip_logos
 *   V save S / V load S  a save state asked for there (it runs at the next
 *                        loop top), slot S; each load starts a new stretch
 *                        of vblanks (the counter goes back to the state's)
 *   V cheat NAME[:LEVEL] the menu's cheat (lives, levels, credits, warp:L)
 *   V end [MAX]          exit 0 there; with MAX, exit 3 if the run has
 *                        gone MAX vblanks in all (loads count again) first
 * Lines take effect in order within each kind (pad, late, the rest). A line
 * after the Nth load waits for the host's Nth load. A line whose vblank has
 * passed (the run went another way) is logged as "schedule: ... out of
 * step" and counted; the run then exits 3 at its end line. Without
 * --schedule nothing here runs. */
#include "host.h"
#include "cheats_port.h"
#include "lod.h"
#include "port_controls.h"
#include "present.h"
#include "psx_hooks.h"
#include "savestate.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { K_PAD, K_LATE, K_SET, K_SAVE, K_LOAD, K_CHEAT, K_END };

typedef struct {
  int vblank, epoch, kind, line;
  int a, b;                /* late: N; set: the setting, the value; save/load: slot; cheat */
  uint16_t mask;           /* pad */
  unsigned char sticks[4]; /* pad */
} Ev;

typedef struct {
  Ev *ev;
  int n, cap, next;
} List;

static List s_pad, s_late, s_vsync; /* s_vsync: set, save, load, cheat, end */
static int s_on, s_epoch, s_out_of_step;
static int s_max, s_run; /* the end line's MAX; vblanks run in all */
static const char *s_path;

static void sched_vsync(void);
static int sched_late(int vblank);
static void sched_vblank(int vblank);
static void sched_loaded(void);

static const char *const k_set[] = {
    "analog", "free_camera", "invert_x", "invert_y", "speed", "no_recentre",
    "widescreen", "ws_logic", "ws_exact", "interp", "interp_mobys", "interp_anim",
    "lod_scale", "lod_budget", "lod_free", "skip_logos",
};
#define NSET (int)(sizeof k_set / sizeof k_set[0])

static int *set_target(int i) {
  int *const t[NSET] = {
      &g_host_pad_analog, &g_port_controls.free_camera, &g_port_controls.invert_x,
      &g_port_controls.invert_y, &g_port_controls.speed, &g_port_controls.no_recentre,
      &g_present.widescreen, &g_present.ws_logic, &g_present.ws_exact,
      &g_present.interp, &g_present.interp_mobys, &g_present.interp_anim,
      &g_lod.scale, &g_lod.budget, &g_lod.grow_free, &g_port_skip_logos,
  };
  return t[i];
}

static void add(List *l, const Ev *e) {
  if (l->n == l->cap) {
    l->cap = l->cap ? l->cap * 2 : 256;
    l->ev = realloc(l->ev, (size_t)l->cap * sizeof *l->ev);
    if (!l->ev) {
      fprintf(stderr, "schedule: no memory\n");
      exit(1);
    }
  }
  l->ev[l->n++] = *e;
}

int host_schedule_load(const char *path) {
  static const char *const cheats[] = {"", "lives", "levels", "credits", "warp"};
  FILE *f = fopen(path, "r");
  char line[512];
  int lineno = 0;
  if (!f) {
    host_log("schedule: cannot open %s", path);
    return -1;
  }
  s_path = path;
  while (fgets(line, sizeof line, f)) {
    char word[256], rest[256], *p = line, *hash = strchr(line, '#');
    Ev e;
    int v, n, i;
    lineno++;
    if (hash)
      *hash = 0;
    while (isspace((unsigned char)*p))
      p++;
    if (!*p)
      continue;
    memset(&e, 0, sizeof e);
    e.line = lineno;
    e.epoch = s_epoch;
    rest[0] = 0;
    if (sscanf(p, "%d:%d", &v, &n) == 2) { /* V:N, as --hitch */
      e.kind = K_LATE;
      e.a = n;
    } else if (sscanf(p, "%d %255s %255s", &v, word, rest) < 2) {
      goto bad;
    } else if (!strcmp(word, "late")) {
      if (sscanf(rest, "%d", &e.a) != 1)
        goto bad;
      e.kind = K_LATE;
    } else if (!strcmp(word, "set")) {
      char name[64];
      e.kind = K_SET;
      if (sscanf(rest, "%63[a-z_0-9]=%d", name, &e.b) != 2)
        goto bad;
      for (i = 0; i < NSET && strcmp(name, k_set[i]); i++)
        ;
      if (i == NSET) {
        host_log("schedule: %s:%d: the host can't change %s during a run", path, lineno, name);
        fclose(f);
        return -1;
      }
      e.a = i;
    } else if (!strcmp(word, "save") || !strcmp(word, "load")) {
      e.kind = word[0] == 's' ? K_SAVE : K_LOAD;
      if (sscanf(rest, "%d", &e.a) != 1 || e.a < 1 || e.a > SAVESTATE_SLOTS)
        goto bad;
    } else if (!strcmp(word, "cheat")) {
      char name[16];
      e.kind = K_CHEAT;
      if (sscanf(rest, "%15[a-z]:%d", name, &e.b) < 1)
        goto bad;
      for (i = 1; i <= PORT_CHEAT_WARP && strcmp(name, cheats[i]); i++)
        ;
      if (i > PORT_CHEAT_WARP)
        goto bad;
      e.a = i;
    } else if (!strcmp(word, "end")) {
      e.kind = K_END;
      if (rest[0] && sscanf(rest, "%d", &s_max) != 1)
        goto bad;
    } else { /* the pad */
      e.kind = K_PAD;
      if (rest[0] || host_pad_parse_line(word, &e.mask, e.sticks) != 0)
        goto bad;
    }
    if (e.kind == K_LATE && e.a < 1)
      goto bad;
    e.vblank = v;
    add(e.kind == K_PAD ? &s_pad : e.kind == K_LATE ? &s_late : &s_vsync, &e);
    if (e.kind == K_LOAD)
      s_epoch++; /* the lines after it: after the host's load */
    continue;
  bad:
    host_log("schedule: %s:%d: can't read '%s'", path, lineno, p);
    fclose(f);
    return -1;
  }
  fclose(f);
  host_log("schedule: %d pad lines, %d late VSyncs, %d other lines, %d loads from %s", s_pad.n,
           s_late.n, s_vsync.n, s_epoch, path);
  s_epoch = 0;
  s_on = 1;
  g_host_schedule.vsync = sched_vsync;
  g_host_schedule.late = sched_late;
  g_host_schedule.vblank = sched_vblank;
  g_host_schedule.loaded = sched_loaded;
  g_host_schedule.owns_pad = s_pad.n > 0;
  return 0;
}

/* savestate_host.c: a state was loaded (the counter went back). */
static void sched_loaded(void) {
  if (s_on)
    s_epoch++;
}

static void out_of_step(const Ev *e, int v) {
  s_out_of_step++;
  host_log("schedule: line %d (vblank %d, after load %d) out of step: now vblank %d after load %d",
           e->line, e->vblank, e->epoch, v, s_epoch);
}

/* The next line of l that is due at v (exact: only at v, else at v or
 * before it), or NULL; lines left behind are counted and skipped. */
static Ev *due(List *l, int v, int exact) {
  while (l->next < l->n) {
    Ev *e = &l->ev[l->next];
    if (e->epoch > s_epoch)
      return NULL;
    if (e->epoch < s_epoch || (exact && e->vblank < v)) {
      out_of_step(e, v);
      l->next++;
      continue;
    }
    return e->vblank <= v ? e : NULL;
  }
  return NULL;
}

/* host_vblank, before the pad is filled: the pad lines due. */
static void sched_vblank(int vblank) {
  Ev *e;
  if (!s_on)
    return;
  while ((e = due(&s_pad, vblank, 0))) {
    host_pad_hold(e->mask, e->sticks);
    s_pad.next++;
  }
}

/* psx_platform_vsync, after its first vblank: how many more. */
static int sched_late(int vblank) {
  Ev *e;
  if (!s_on || !(e = due(&s_late, vblank, 1)))
    return 0;
  s_late.next++;
  host_log("schedule: %d more vblanks at vblank %d", e->a, vblank);
  return e->a;
}

static void finish(int code) {
  code = host_check_status(code);
  host_log("schedule: end at vblank %d (%d lines out of step), exiting %d", host_vblank_count(),
           s_out_of_step, code);
  host_audio_close();
  spyro_trace_close();
  host_log_flush();
  fflush(stdout);
  exit(code);
}

/* psx_platform_vsync, first (the Vita's menu runs there): the settings,
 * state requests, cheats and the end due at the VSync's first vblank. */
static void sched_vsync(void) {
  int v;
  Ev *e;
  if (!s_on)
    return;
  v = host_vblank_count() + 1;
  if (s_max > 0 && ++s_run > s_max) { /* VSyncs: at least one vblank each */
    host_log("schedule: %d VSyncs and the end not reached (line %d of %d waits: vblank %d, after "
             "load %d; now after load %d)",
             s_max, s_vsync.next < s_vsync.n ? s_vsync.ev[s_vsync.next].line : 0, s_vsync.n,
             s_vsync.next < s_vsync.n ? s_vsync.ev[s_vsync.next].vblank : 0,
             s_vsync.next < s_vsync.n ? s_vsync.ev[s_vsync.next].epoch : 0, s_epoch);
    s_out_of_step++;
    finish(3);
  }
  while ((e = due(&s_vsync, v, 0))) {
    switch (e->kind) {
    case K_SET:
      *set_target(e->a) = e->b;
      host_log("schedule: %s=%d at vblank %d", k_set[e->a], e->b, v);
      break;
    case K_SAVE:
    case K_LOAD:
      if (savestate_pending())
        return; /* the last request hasn't run yet */
      savestate_request(e->kind == K_LOAD, e->a);
      host_log("schedule: %s slot %d asked at vblank %d", e->kind == K_LOAD ? "load" : "save",
               e->a, v);
      s_vsync.next++;
      return; /* one a VSync: it runs at the next loop top */
    case K_CHEAT:
      if (!port_cheat_request(e->a, e->b))
        host_log("schedule: cheat %d refused at vblank %d (not available now)", e->a, v);
      break;
    case K_END:
      finish(s_out_of_step ? 3 : 0);
    }
    s_vsync.next++;
  }
}
