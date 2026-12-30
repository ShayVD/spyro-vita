/* What grid_corner= and sky_cut= are without a line, and that a value set wins (#401): vcache.c's
 * defaults, psx_vcache_enable's side of them and the log's line, the real code (VH_TEST, for its
 * mutants). Each case is a process of its own (fork), since the values are a program's for good.
 *
 *   the defaults       both on, the sky's lists in memory
 *   0, before and      off, whichever way round the platform calls (the Vita and the PC read
 *   after the start    config.txt before the start, linux32 decides after it), also when the
 *                      wobble fix is turned off and on again in the menu; no memory with 0 before
 *   the environment    VC_GRID_CORNER, VC_SKY_CUT
 *   the wobble fix off no memory for the lists until it is on
 *   no memory          sky_cut off, said in the line; grid_corner stays
 *
 * VC_RULES_MUTANT=73..76 (tests/vcache/CMakeLists.txt; the test must fail). */
#include <pthread.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

#include "psx_gpu.h"
#include "psx_sky_cut.h"
#include "psx_vcache.h"

static PsxGpuWalk s_gw;
PsxGpuWalk *psx_gpu_game_walk(void) { return &s_gw; }
static char s_derived[1024];
static int s_length;
void PsyX_Log(const char *fmt, ...) {
  if (!strncmp(fmt, "vcache derived:", 15)) {
    va_list ap;
    va_start(ap, fmt);
    s_length = vsnprintf(s_derived, sizeof s_derived, fmt, ap);
    va_end(ap);
  }
}
int g_vh_test_mutant;
void vh_test_delay(void) {}
void vh_test_pause(int where) { (void)where; }

/* (--wrap=calloc: the lists' memory, by its sizes) */
static int s_taken, s_none;
void *__real_calloc(size_t n, size_t size);
void *__wrap_calloc(size_t n, size_t size) {
  if (n == 1 && (size == sizeof(SkyCut) || size == sizeof(SkyCutList))) {
    if (s_none == 1) /* the N-th of them fails, and the rest */
      return NULL;
    if (s_none)
      s_none--;
    s_taken++;
  }
  return __real_calloc(n, size);
}

static const char *s_case;
static int s_fail;
#define CHECK(c, ...)                                                                              \
  do {                                                                                             \
    if (!(c)) {                                                                                    \
      s_fail = 1;                                                                                  \
      printf("FAIL %s: ", s_case);                                                                 \
      printf(__VA_ARGS__);                                                                         \
      putchar('\n');                                                                               \
    }                                                                                              \
  } while (0)

enum { LISTS = 5 }; /* two contexts and three lists */
static void are(int grid, int sky, int taken, const char *said) {
  char line[320];
  psx_vcache_rules_line(line, sizeof line);
  CHECK(g_vc_grid == grid, "grid_corner is %d, not %d", g_vc_grid, grid);
  CHECK(psx_vcache_sky_cut() == sky && (g_sky_cut != NULL) == sky && (g_pres_sky_cut != NULL) == sky,
        "sky_cut is %d (%p %p), not %d", psx_vcache_sky_cut(), (void *)g_sky_cut, (void *)g_pres_sky_cut, sky);
  CHECK(s_taken == taken, "%d blocks of memory taken, not %d", s_taken, taken);
  CHECK(strstr(line, grid ? "grid_corner=1 (the" : "grid_corner=0 (off"), "the line says: %s", line);
  CHECK(strstr(line, said), "the line says: %s", line);
  CHECK(strlen(line) + 1 < sizeof line, "the line is cut off: %s", line);
}
#define ON "sky_cut=1 (portal sky and face use clipper positions with subpixel on"
#define OFF "sky_cut=0 (off"

static void nothing_set(void) {
  psx_vcache_enable(2);
  are(1, 1, LISTS, ON);
}
static void zero_before(void) {
  psx_vcache_set_grid_corner(0);
  psx_vcache_set_sky_cut(0);
  psx_vcache_enable(2);
  are(0, 0, 0, OFF);
  psx_vcache_enable(0); /* the menu: PSX WOBBLE on, and off again */
  psx_vcache_enable(2);
  are(0, 0, 0, OFF);
}
static void zero_after(void) {
  psx_vcache_enable(2);
  psx_vcache_set_grid_corner(0);
  psx_vcache_set_sky_cut(0);
  are(0, 0, LISTS, OFF);
  psx_vcache_enable(1);
  psx_vcache_enable(2);
  are(0, 0, LISTS, OFF);
}
static void one_changes_nothing(void) {
  psx_vcache_set_grid_corner(1);
  psx_vcache_set_sky_cut(1);
  psx_vcache_enable(2);
  are(1, 1, LISTS, ON);
}
static void only_grid_off(void) {
  psx_vcache_set_grid_corner(0);
  psx_vcache_enable(2);
  are(0, 1, LISTS, ON);
}
static void only_sky_off(void) {
  psx_vcache_set_sky_cut(0);
  psx_vcache_enable(2);
  are(1, 0, 0, OFF);
}
static void environment(void) {
  setenv("VC_GRID_CORNER", "0", 1);
  setenv("VC_SKY_CUT", "0", 1);
  psx_vcache_enable(2);
  are(0, 0, 0, OFF);
}
static void wobble_fix_off(void) {
  are(1, 0, 0, ": not used, the wobble fix is off");
  psx_vcache_set_sky_cut(1); /* a line with 1 */
  psx_vcache_enable(1);      /* tex_filter alone */
  are(1, 0, 0, ": not used, the wobble fix is off");
  psx_vcache_enable(2);
  are(1, 1, LISTS, ON);
}
static void no_memory(void) {
  s_none = 1;
  psx_vcache_enable(2);
  are(1, 0, 0, "sky_cut=1 (no memory for its lists: off");
}
static void no_memory_for_the_last(void) { /* what was taken is of no use, nothing is half on */
  s_none = LISTS;
  psx_vcache_enable(2);
  are(1, 0, LISTS - 1, "sky_cut=1 (no memory for its lists: off");
}

/* #419: sample between the two updates of a triangle, then across a
 * publication. Exercise both kinds, rollover and actual concurrent reads. */
static unsigned s_finished;
static void *publish_walks(void *unused) {
  VCacheStats *const c = &g_vcache_stats[VC_LOGIC];
  unsigned i;
  (void)unused;
  for (i = 0; i < 50000; i++) {
    c->polys++;
    c->verts += 3;
    c->hits += 3;
    c->persp++;
    psx_vcache_walk_complete(0);
  }
  __atomic_store_n(&s_finished, 1, __ATOMIC_RELEASE);
  return NULL;
}

static int stats_test(void) {
  VCacheStats win[2], sum;
  unsigned i, k, total = 0;
  pthread_t thread;
  s_case = "complete walks";
  for (k = 0; k < 2; k++) {
    g_vcache_stats[k].verts = g_vcache_stats[k].hits = ~1u;
    psx_vcache_walk_complete(k);
  }
  psx_vcache_stats_take(win, &sum);
  for (i = 0; i < 300; i++) {
    VCacheStats *const c = &g_vcache_stats[i & 1];
    c->polys++;
    c->verts += 3;
    c->clamped++;
    psx_vcache_stats_take(win, &sum);
    CHECK(!sum.verts && !sum.hits && !sum.polys && sum.clamped == 1, "partial triangle in window %u", i);
    c->hits += 3;
    c->persp++;
    psx_vcache_walk_complete(i & 1);
    psx_vcache_stats_take(win, &sum);
    CHECK(sum.verts == 3 && sum.hits == 3 && sum.polys == 1 && sum.persp == 1 &&
          win[i & 1].verts == 3 && !win[!(i & 1)].verts, "lost triangle in window %u", i);
  }
  psx_vcache_stats_reset();
  if (pthread_create(&thread, NULL, publish_walks, NULL))
    return 1;
  for (;;) {
    const unsigned done = __atomic_load_n(&s_finished, __ATOMIC_ACQUIRE);
    psx_vcache_stats_take(win, &sum);
    CHECK(sum.verts == sum.hits && sum.verts == 3 * sum.polys && sum.polys == sum.persp,
          "split publication: %u vertices, %u found", sum.verts, sum.hits);
    total += sum.verts;
    if (done)
      break;
  }
  pthread_join(thread, NULL);
  CHECK(total == 150000, "expected 150000 vertices, got %u", total);
  return s_fail;
}

/* #247: the fourth class on route S, then every renderer tied. */
static int missed_test(void) {
  VCacheStats sum;
  unsigned *const ne = g_vcache_stats[VC_LOGIC].ne;
  int i;
  s_case = "missed renderers";
  psx_vcache_stats_sum(&sum);
  CHECK(strstr(s_derived, "missed 0 (top: none)"), "%s", s_derived);
  ne[VCX_PARTICLES] = 10;
  ne[VCX_ENV] = 6;
  ne[VCX_PORTAL_SKY] = 5;
  ne[VCX_MOBY_SHADOWS] = 4;
  ne[VCX_OUTSIDE] = 7;
  ne[VCX_PORTAL_FACE] = 8;
  ne[VCX_NO_PROJ] = 9;
  ne[VCX_UNMARKED] = 11;
  psx_vcache_stats_sum(&sum);
  CHECK(strstr(s_derived, "missed 25 (top: ParticlesDraw 10, EnvDraw 6, PortalSkyPlain 5, "
                          "MobyShadows 4), exempt 24 (outside the renderers 7, portal faces 8, "
                          "no projection 9), unmarked 11"), "%s", s_derived);
  for (i = 0; i < VCX_N; i++)
    ne[i] = 200000000;
  psx_vcache_stats_sum(&sum);
  CHECK(strstr(s_derived, "missed 3200000000 (top: EnvDraw 200000000, MobyDraw 200000000, "),
        "%s", s_derived);
  CHECK(strstr(s_derived, "PortalSkyFog 200000000, other 200000000), exempt 600000000") &&
        strstr(s_derived, "unmarked 200000000);") && strstr(s_derived, "(#202)"), "%s", s_derived);
  CHECK(s_length > 0 && s_length < 1000, "derived line length %d", s_length);
  return s_fail;
}

int main(int argc, char **argv) {
  if (argc == 2 && !strcmp(argv[1], "--missed"))
    return missed_test();
  if (argc == 2 && !strcmp(argv[1], "--stats"))
    return stats_test();
  static const struct {
    const char *name;
    void (*fn)(void);
  } cases[] = {{"nothing set", nothing_set},
               {"0 before the start", zero_before},
               {"0 after the start", zero_after},
               {"1 set", one_changes_nothing},
               {"grid_corner=0 alone", only_grid_off},
               {"sky_cut=0 alone", only_sky_off},
               {"the environment's 0", environment},
               {"the wobble fix off", wobble_fix_off},
               {"no memory", no_memory},
               {"no memory for the last list", no_memory_for_the_last}};
  const char *const mu = getenv("VC_RULES_MUTANT");
  int i, bad = 0;
  g_vh_test_mutant = mu ? atoi(mu) : 0;
  unsetenv("VC_GRID_CORNER");
  unsetenv("VC_SKY_CUT");
  unsetenv("VC_HELPER");
  for (i = 0; i < (int)(sizeof cases / sizeof cases[0]); i++) {
    int st = 0;
    pid_t p;
    fflush(stdout);
    if ((p = fork()) == 0) {
      s_case = cases[i].name;
      cases[i].fn();
      fflush(stdout);
      _exit(s_fail);
    }
    if (p < 0 || waitpid(p, &st, 0) != p || st != 0)
      bad++;
  }
  printf("test_vcache_rules: %d cases, %s\n", i, bad ? "FAILED" : "passed");
  return bad != 0;
}
