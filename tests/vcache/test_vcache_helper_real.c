/* The vertex cache's core-2 helper (#272, D270; docs/vcache-core2.md) against
 * the real code: vcache.c itself, compiled with VH_TEST (a delay before each
 * of the helper's projections and the mutants below; nothing else changes),
 * driven the way the game drives it.
 *
 *  - The game thread records each frame through gte_native.h's RTPS
 *    (ngte_rtps_w -> ngte_vcache, the hand renderers' record): sectors of
 *    16-48 vertices under their own registers (a generation each), most
 *    vertices new, some exact repeats of a recent one, some another point
 *    on a recent pixel, a few behind the eye, a few x16 precision points
 *    (r_environment's: no translation, a second depth), on a small screen so
 *    keys collide (candidates, different points, ambiguous keys). A frame
 *    has 800-9,500 projections, so some fill the order log (VC_LOG).
 *  - At its DrawOTag it joins the last walk (DrawSync), hands the frame over
 *    (psx_vcache_frame_take, then psx_vcache_ot_done: the tables take
 *    turns, D71) and posts it to the walk.
 *  - The walk thread (the Vita's parse thread) looks up every polygon of
 *    the frame (psx_vcache_frame_use, psx_vcache_poly: triangles and quads
 *    over each sector's keys, so every key is read) while the game thread
 *    records the next frame.
 *  - The helper thread runs psx_vcache_helper_loop.
 *
 * A pass with vc_helper=0 (today's code, one thread at a time) gives each
 * polygon's answers (an FNV-1a hash of its vertices' reference words and its
 * side answers, as the D251 same-answers stream hashes them); every later
 * pass, vc_helper=2 and vc_helper=1 under varied timing, must give the same
 * hash for every polygon. And every projection is worked out exactly once:
 * the logic draw's records (kept and at once) equal the projections the
 * game thread, the walk and the helper worked out (repeats skipped
 * counted), once the helper has published.
 *
 * Usage: test_vcache_helper_real [--passes N] [--frames N] [--seed S] [--stress]
 * VC_RACE_MUTANT=1|2|3 (vcache.c VH_MUTANT; the test must fail):
 *  1 the helper stages its copy whatever the claim word (a store, not the
 *    CAS W -> S), so an owner's take while it worked is lost;
 *  2 an owner adopts a staged copy but not its end (cov), so its flush works
 *    the helper's records out again;
 *  3 an owner's flush ignores cov and works the helper's records out again.
 * (#272 attempt 2: the helper works on a copy, plan B, so an owner never
 * waits; attempt 1's mutants 1 and 2, an owner working out an entry the
 * helper held and the helper clearing T_PEND, have no place left.) */
#define _GNU_SOURCE
#include <pthread.h>
#include <sched.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "gte_native.h"
#include "psx_gpu.h"
#include "psx_vcache.h"

/* ---- what vcache.c needs of the platform ---- */

static GrVertex s_vb[MAX_VERTEX_BUFFER_SIZE];
static PsxGpuWalk s_gw;
PsxGpuWalk *psx_gpu_game_walk(void) {
  s_gw.vb = s_vb;
  return &s_gw;
}

static int s_verbose;
void PsyX_Log(const char *fmt, ...) {
  va_list ap;
  if (!s_verbose)
    return;
  va_start(ap, fmt);
  fputs("log: ", stdout);
  vprintf(fmt, ap);
  fputc('\n', stdout);
  va_end(ap);
}

/* VH_TEST's hooks */
int g_vh_test_mutant;
static unsigned s_hdelay; /* the helper's spins before each projection */
static inline void relax(void) {
#if defined(__i386__) || defined(__x86_64__)
  __asm__ volatile("rep; nop" ::: "memory");
#elif defined(__arm__) || defined(__aarch64__)
  __asm__ volatile("yield" ::: "memory");
#endif
}
void vh_test_delay(void) {
  unsigned d;
  for (d = 0; d < s_hdelay; d++)
    relax();
}
/* #272 attempt 2: the helper preempted while it has an entry (W), 1 in
 * s_hpause times (0: never), for 20-275 us, so owners take entries from it
 * (its copy dropped) as the render thread's preemptions make them do on the
 * Vita: where 0, after its copy and before the copy's check; 1, before it
 * stages the copy */
static unsigned s_hpause;
void vh_test_pause(int where) {
  static unsigned n;
  struct timespec ts = {0, 0};
  if (!s_hpause || ++n % s_hpause)
    return;
  (void)where;
  ts.tv_nsec = 20000 + (long)((n * 2654435761u) >> 24) * 1000;
  nanosleep(&ts, NULL);
}

/* ---- the frames ---- */

#define MAXOPS 9600
#define MAXSEC 1024
#define MAXPOLY (2 * MAXOPS)

typedef struct {
  int sec;           /* its sector's registers */
  int vx, vy, vz;
} Op;

typedef struct {
  int nops, nsec;
  Op op[MAXOPS];
  NgteProj sec[MAXSEC];
  int sec_first[MAXSEC + 1]; /* each sector's first op */
} Frame;

static uint32_t rnd(uint32_t *s) {
  *s ^= *s << 13;
  *s ^= *s >> 17;
  *s ^= *s << 5;
  return *s;
}
static int rin(uint32_t *s, int lo, int hi) { return lo + (int)(rnd(s) % (uint32_t)(hi - lo + 1)); }

static void rot(NgteProj *p, uint32_t *rng) {
  /* a rotation about y then a tilt, in 4.12 (cos/sin from a small table) */
  static const int cs[8][2] = {{4096, 0},     {3784, 1567},  {2896, 2896},  {1567, 3784},
                               {0, 4096},     {-1567, 3784}, {-2896, 2896}, {-3784, 1567}};
  const int a = rin(rng, 0, 7), b = rin(rng, 0, 2);
  const int ca = cs[a][0], sa = cs[a][1], cb = cs[b][0], sb = cs[b][1];
  p->r11 = ca, p->r12 = 0, p->r13 = sa;
  p->r21 = (sa * sb) >> 12, p->r22 = cb, p->r23 = (-ca * sb) >> 12;
  p->r31 = (-sa * cb) >> 12, p->r32 = sb, p->r33 = (ca * cb) >> 12;
}

static void make_frame(Frame *fr, uint32_t *rng, int nops) {
  fr->nops = 0;
  fr->nsec = 0;
  while (fr->nops < nops && fr->nsec < MAXSEC) {
    NgteProj *const p = &fr->sec[fr->nsec];
    const int nv = rin(rng, 16, 48), prec = rin(rng, 0, 9) == 0;
    int v;
    memset(p, 0, sizeof *p);
    rot(p, rng);
    if (prec) { /* r_environment's x16 precision path: no translation */
      p->trx = p->try_ = p->trz = 0;
    } else {
      p->trx = rin(rng, -400, 400);
      p->try_ = rin(rng, -300, 300);
      p->trz = rin(rng, 300, 6000);
    }
    p->ofx = 160 << 16;
    p->ofy = 120 << 16;
    p->h = (unsigned short)rin(rng, 60, 320);
    p->dqa = -100, p->dqb = 0x1400000;
    fr->sec_first[fr->nsec] = fr->nops;
    for (v = 0; v < nv && fr->nops < nops; v++) {
      Op *const o = &fr->op[fr->nops];
      const int u = rin(rng, 0, 99);
      o->sec = fr->nsec;
      if (u < 19 && fr->nops > fr->sec_first[fr->nsec]) { /* an exact repeat in this sector */
        *o = fr->op[fr->nops - rin(rng, 1, fr->nops - fr->sec_first[fr->nsec])];
      } else if (prec) {
        o->vx = rin(rng, -200, 200) * 16;
        o->vy = rin(rng, -200, 200) * 16 - (rin(rng, 0, 3) == 0);
        o->vz = rin(rng, 20, 250) * 16;
      } else {
        o->vx = rin(rng, -3000, 3000);
        o->vy = rin(rng, -2000, 2000);
        o->vz = u >= 97 ? -p->trz - rin(rng, 0, 400) /* behind the eye */ : rin(rng, -200, 3000);
      }
      fr->nops++;
    }
    fr->nsec++;
  }
  fr->sec_first[fr->nsec] = fr->nops;
}

/* ---- a pass: frames recorded, handed over and walked ---- */

typedef struct {
  int n;
  uint32_t key[4];
} Poly;

typedef struct {
  int npoly;
  Poly poly[MAXPOLY];
  uint32_t hash[MAXPOLY];
} Walk;

static Walk *s_walkdata[2];
static PsxVcacheFrame s_wf[2];
static uint32_t *s_ref[64]; /* the reference pass's hashes, by frame */
static int s_refn[64];
static unsigned long long s_fail_ans, s_fail_twice, s_fail_never, s_polys;
static int s_shown;
static unsigned s_wdelay; /* the walk's spins before each polygon */
static unsigned s_gdelay; /* the game thread's spins every 16 records */

static pthread_mutex_t s_wmx = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t s_wcv = PTHREAD_COND_INITIALIZER;
static int s_wposted = -1, s_wdone = -1, s_wquit;

static uint32_t fnv(uint32_t h, uint32_t v) {
  int b;
  for (b = 0; b < 4; b++)
    h = (h ^ ((v >> (8 * b)) & 0xFFu)) * 16777619u;
  return h;
}

/* a polygon looked up (gpu_walk.c's call): its answers' hash */
static uint32_t look_poly(const Poly *p, int base) {
  short xy[4][2], *xyp[4];
  VCacheVert *const side = g_vcache_side + base;
  uint32_t h = fnv(2166136261u, (uint32_t)p->n), r;
  float f;
  int i;
  for (i = 0; i < p->n; i++) {
    xy[i][0] = (short)(p->key[i] & 0xFFFF);
    xy[i][1] = (short)(p->key[i] >> 16);
    xyp[i] = xy[i];
    memset(&s_vb[base + i], 0, sizeof s_vb[0]);
  }
  psx_vcache_poly(&s_vb[base], xyp, p->n, side);
  for (i = 0; i < p->n; i++) {
    memcpy(&r, &s_vb[base + i].tcx, sizeof r);
    h = fnv(h, r);
  }
  for (i = 0; i < (p->n == 4 ? 6 : 3); i++) {
    memcpy(&r, &side[i].dx, sizeof r);
    h = fnv(h, r);
    f = side[i].dy;
    memcpy(&r, &f, sizeof r);
    h = fnv(h, r);
    f = side[i].w;
    memcpy(&r, &f, sizeof r);
    h = fnv(h, r);
  }
  return h;
}

static void *walk_main(void *arg) {
  (void)arg;
  for (;;) {
    int f, j;
    Walk *w;
    pthread_mutex_lock(&s_wmx);
    while (s_wposted == s_wdone && !s_wquit)
      pthread_cond_wait(&s_wcv, &s_wmx);
    if (s_wposted == s_wdone) {
      pthread_mutex_unlock(&s_wmx);
      return NULL;
    }
    f = s_wdone + 1;
    pthread_mutex_unlock(&s_wmx);
    w = s_walkdata[f & 1];
    psx_vcache_frame_use(&s_wf[f & 1]);
    for (j = 0; j < w->npoly; j++) {
      unsigned d;
      for (d = 0; d < s_wdelay; d++)
        relax();
      w->hash[j] = look_poly(&w->poly[j], (j * 4) % (MAX_VERTEX_BUFFER_SIZE - 8));
    }
    psx_vcache_frame_use(NULL);
    pthread_mutex_lock(&s_wmx);
    s_wdone = f;
    pthread_cond_broadcast(&s_wcv);
    pthread_mutex_unlock(&s_wmx);
  }
}

static void walk_post(int f) {
  pthread_mutex_lock(&s_wmx);
  s_wposted = f;
  pthread_cond_broadcast(&s_wcv);
  pthread_mutex_unlock(&s_wmx);
}

static void walk_join(int f) {
  pthread_mutex_lock(&s_wmx);
  while (s_wdone < f)
    pthread_cond_wait(&s_wcv, &s_wmx);
  pthread_mutex_unlock(&s_wmx);
}

/* frame fr recorded (the game thread), its polygons into w: each sector's
 * keys as a strip of triangles, every fourth step a quad */
static void record(const Frame *fr, Walk *w, uint32_t *rng) {
  static uint32_t keys[MAXOPS];
  NgteProj sec[MAXSEC];
  int s, i;
  for (s = 0; s < fr->nsec; s++) {
    sec[s] = fr->sec[s];
    ngte_proj_regen(&sec[s]); /* a generation per sector, as the renderers take them */
  }
  for (i = 0; i < fr->nops; i++) {
    const Op *const o = &fr->op[i];
    const NgteRtp r = ngte_rtps_w(&sec[o->sec], (unsigned)(o->vx & 0xFFFF) | (unsigned)o->vy << 16,
                                  (unsigned)(o->vz & 0xFFFF));
    keys[i] = r.sxy;
    if (s_gdelay && (i & 15) == 15) {
      const unsigned d = rnd(rng) % s_gdelay;
      unsigned k;
      for (k = 0; k < d; k++)
        relax();
    }
  }
  w->npoly = 0;
  for (s = 0; s < fr->nsec; s++) {
    const int a = fr->sec_first[s], b = fr->sec_first[s + 1];
    for (i = a; i + 2 < b || (i == a && i < b); i += 1) {
      Poly *const p = &w->poly[w->npoly++];
      const int quad = (i & 3) == 3 && i + 3 < b;
      int k;
      p->n = quad ? 4 : 3;
      for (k = 0; k < p->n; k++)
        p->key[k] = keys[i + k < b ? i + k : b - 1];
      if (w->npoly == MAXPOLY)
        return;
    }
  }
}

/* one pass over the frames; ref: store the hashes as the reference */
static void pass(int frames, uint32_t seed, int ref) {
  static Frame fr;
  int f, j;
  uint32_t rng = seed;
  for (f = 0; f < frames; f++) {
    Walk *const w = s_walkdata[f & 1];
    uint32_t frng = seed * 2654435761u + (uint32_t)f * 40503u + 1u;
    rnd(&frng);
    make_frame(&fr, &frng, rin(&frng, 800, 9500));
    if (f >= 2) { /* the walk of frame f - 2, joined: its answers checked */
      const Walk *const ow = s_walkdata[f & 1];
      if (ref) {
        s_ref[f - 2] = malloc(sizeof(uint32_t) * (size_t)ow->npoly);
        memcpy(s_ref[f - 2], ow->hash, sizeof(uint32_t) * (size_t)ow->npoly);
        s_refn[f - 2] = ow->npoly;
      } else {
        for (j = 0; j < ow->npoly; j++)
          if (j >= s_refn[f - 2] || ow->hash[j] != s_ref[f - 2][j]) {
            s_fail_ans++;
            if (s_shown++ < 12)
              printf("FAIL frame %d: polygon %d's answers differ from vc_helper=0's\n", f - 2, j);
          }
        s_polys += (unsigned)ow->npoly;
      }
    }
    record(&fr, w, &rng);
    if (f >= 1)
      walk_join(f - 1); /* DrawSync */
    psx_vcache_frame_take(&s_wf[f & 1]);
    psx_vcache_ot_done(); /* DrawOTag's done hook: the next frame records into the other table */
    walk_post(f);
  }
  walk_join(frames - 1);
  for (f = frames - 2; f < frames; f++) {
    const Walk *const ow = s_walkdata[f & 1];
    if (f < 0)
      continue;
    if (ref) {
      s_ref[f] = malloc(sizeof(uint32_t) * (size_t)ow->npoly);
      memcpy(s_ref[f], ow->hash, sizeof(uint32_t) * (size_t)ow->npoly);
      s_refn[f] = ow->npoly;
    } else {
      for (j = 0; j < ow->npoly; j++)
        if (j >= s_refn[f] || ow->hash[j] != s_ref[f][j]) {
          s_fail_ans++;
          if (s_shown++ < 12)
            printf("FAIL frame %d: polygon %d's answers differ from vc_helper=0's\n", f, j);
        }
      s_polys += (unsigned)ow->npoly;
    }
  }
  /* two empty frames, so the helper passes the last ones and publishes */
  psx_vcache_ot_done();
  psx_vcache_ot_done();
  /* the walks' numbering starts again */
  pthread_mutex_lock(&s_wmx);
  s_wposted = s_wdone = -1;
  pthread_mutex_unlock(&s_wmx);
}

/* every projection worked out exactly once: the logic draw's records (kept
 * and at once) against what the game thread, the walk and the helper
 * worked out, from b (the pass's start), once the helper has published */
static void once_check(const unsigned b[3][VCR_N], const char *what) {
  unsigned rec = 0, worked = 0;
  int tries;
  for (tries = 0; tries < 400; tries++) {
    int t;
    rec = (g_vcache_rec[0][VCR_KEPT] - b[0][VCR_KEPT]) + (g_vcache_rec[0][VCR_ONCE] - b[0][VCR_ONCE]);
    worked = 0;
    for (t = 0; t < 3; t++)
      worked += __atomic_load_n(&g_vcache_rec[t][VCR_WORKED], __ATOMIC_RELAXED) - b[t][VCR_WORKED];
    if (worked >= rec)
      break;
    {
      struct timespec ts = {0, 5000000};
      nanosleep(&ts, NULL);
    }
  }
  if (worked > rec) {
    s_fail_twice++;
    printf("FAIL %s: %u projections worked out for %u recorded (some twice)\n", what, worked, rec);
  } else if (worked < rec) {
    s_fail_never++;
    printf("FAIL %s: %u projections worked out for %u recorded (some never)\n", what, worked, rec);
  }
}

/* the helper's thread: psx_vcache_helper_loop with a condition variable */
static pthread_mutex_t s_hmx = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t s_hcv = PTHREAD_COND_INITIALIZER;
static int s_hsig;
static void h_sleep(unsigned us) {
  struct timespec ts;
  clock_gettime(CLOCK_REALTIME, &ts);
  ts.tv_nsec += (long)us * 1000;
  ts.tv_sec += ts.tv_nsec / 1000000000;
  ts.tv_nsec %= 1000000000;
  pthread_mutex_lock(&s_hmx);
  if (!s_hsig)
    pthread_cond_timedwait(&s_hcv, &s_hmx, &ts);
  s_hsig = 0;
  pthread_mutex_unlock(&s_hmx);
}
static void h_wake(void) {
  pthread_mutex_lock(&s_hmx);
  s_hsig = 1;
  pthread_cond_signal(&s_hcv);
  pthread_mutex_unlock(&s_hmx);
}
static void *helper_main(void *arg) {
  static const PsxVcacheHelperOps ops = {h_sleep, h_wake};
  (void)arg;
  psx_vcache_helper_loop(&ops);
  return NULL;
}

int main(int argc, char **argv) {
  int passes = 6, frames = 8, stress = 0, a, p;
  uint32_t seed = 272;
  const char *m = getenv("VC_RACE_MUTANT");
  unsigned b[3][VCR_N];
  pthread_t th, tw;
  PsxVcacheHelperStats hs;
  for (a = 1; a < argc; a++) {
    if (!strcmp(argv[a], "--passes") && a + 1 < argc)
      passes = atoi(argv[++a]);
    else if (!strcmp(argv[a], "--frames") && a + 1 < argc)
      frames = atoi(argv[++a]);
    else if (!strcmp(argv[a], "--seed") && a + 1 < argc)
      seed = (uint32_t)strtoul(argv[++a], NULL, 0);
    else if (!strcmp(argv[a], "--stress"))
      stress = 1;
    else if (!strcmp(argv[a], "--verbose"))
      s_verbose = 1;
  }
  if (frames > 64)
    frames = 64;
  g_vh_test_mutant = m ? atoi(m) : 0;
  unsetenv("VC_HELPER");
  unsetenv("VC_LAZY_LOGIC");
  s_walkdata[0] = calloc(1, sizeof(Walk));
  s_walkdata[1] = calloc(1, sizeof(Walk));
  if (!s_walkdata[0] || !s_walkdata[1] || psx_vcache_double() != 0) {
    printf("FAIL no memory\n");
    return 2;
  }
  psx_vcache_enable(2);
  psx_vcache_set_lazy_logic(1);
  if (pthread_create(&tw, NULL, walk_main, NULL) || pthread_create(&th, NULL, helper_main, NULL)) {
    printf("FAIL no threads\n");
    return 2;
  }
  pthread_detach(th);
  psx_vcache_ot_done(); /* (the first frame's table lazy: lz_next) */

  /* the reference: vc_helper=0, today's code */
  psx_vcache_set_helper(0);
  memcpy(b, g_vcache_rec, sizeof b);
  pass(frames, seed, 1);
  once_check(b, "vc_helper=0");
  /* vc_helper=2: every one kept, the walk works them all out */
  psx_vcache_set_helper(2);
  memcpy(b, g_vcache_rec, sizeof b);
  pass(frames, seed, 0);
  once_check(b, "vc_helper=2");
  /* vc_helper=1 under varied timing */
  psx_vcache_set_helper(1);
  for (p = 0; p < passes; p++) {
    static const unsigned hd[] = {0, 0, 40, 400}, wd[] = {0, 0, 20, 200}, gd[] = {0, 0, 64, 1024},
                          hp[] = {0, 64, 16, 4};
    uint32_t r = seed * 7919u + (uint32_t)p * 104729u + 1u;
    char what[64];
    rnd(&r);
    s_hdelay = stress || g_vh_test_mutant ? 200 + rnd(&r) % 400 : hd[rnd(&r) % 4];
    s_hpause = stress || g_vh_test_mutant ? 4 + rnd(&r) % 12 : hp[rnd(&r) % 4];
    s_wdelay = stress ? rnd(&r) % 200 : wd[rnd(&r) % 4];
    s_gdelay = stress ? 256 + rnd(&r) % 2048 : gd[rnd(&r) % 4];
    snprintf(what, sizeof what, "vc_helper=1 pass %d", p);
    memcpy(b, g_vcache_rec, sizeof b);
    pass(frames, seed, 0);
    once_check(b, what);
  }
  psx_vcache_helper_stats(&hs);
  pthread_mutex_lock(&s_wmx);
  s_wquit = 1;
  pthread_cond_broadcast(&s_wcv);
  pthread_mutex_unlock(&s_wmx);
  pthread_join(tw, NULL);
  {
    const unsigned long long fails = s_fail_ans + s_fail_twice + s_fail_never;
    printf("vcache helper real: %d frames, then vc_helper=2 and %d passes of vc_helper=1, %llu "
           "polygons compared; the helper worked out %u projections (%u entries); the game "
           "thread kept %u, worked out %u at once with the helper behind; owners took %u entries "
           "before the helper, %u while it worked on its copy (dropped) and adopted %u copies; "
           "%u handshake waits (worst %u us); far_full %u%s (#272)\n",
           frames, passes, s_polys, hs.worked, hs.ents, hs.kept, hs.behind, hs.steal, hs.drop,
           hs.adopt, hs.hs_wait, hs.hs_max_us, hs.far_full, g_vh_test_mutant ? " (mutant)" : "");
    printf("vcache helper real: %llu answers different, %llu passes with projections worked out "
           "twice, %llu with some never\n",
           s_fail_ans, s_fail_twice, s_fail_never);
    if (!fails && !g_vh_test_mutant && hs.worked == 0) {
      printf("FAIL the helper worked nothing out: the race wasn't run\n");
      return 1;
    }
    printf("test_vcache_helper_real: %s\n", fails ? "FAILED" : "passed");
    return fails != 0;
  }
}
