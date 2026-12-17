/* enc_vita_vblank.h against a fake display counter (gap G19, spyro-vita #319): the vblanks spent suspended are left
 * out whether the game counts before it polls after a wake or polls first; the display count a second thread reads
 * (enc_vita_vbl_peek) is the game thread's count, never ahead of it, never going back, across a resume and the
 * counter's 16-bit wrap (kb vita-vcount-16-bit-wraps).
 * Built and run by targets/vita/runtime/test/run_host_tests.sh, with two mutants that must fail:
 * ENC_VITA_VBL_MUTANT=1 (the count does not take a resume: only the poll does, as before G19) and =2 (the peek does
 * not stand still for a resume the game thread has not taken). */
#include <pthread.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

#include "../enc_vita_vblank.h"

static int fails;
#define CHECK(c) do { if (!(c)) { printf("enc_vita_vblank_test: FAIL line %d: %s\n", __LINE__, #c); fails++; } } while (0)

/* The display: a 16-bit counter, as sceDisplayGetVcount on hardware. resumes: the power thread's count. */
static unsigned disp, resumes;
static EncVitaVbl B;

static unsigned raw(void) { return __atomic_load_n(&disp, __ATOMIC_ACQUIRE) & 0xffffu; }
static unsigned res(void) { return __atomic_load_n(&resumes, __ATOMIC_ACQUIRE); }
static void tick(unsigned n) { __atomic_store_n(&disp, (disp + n) & 0xffffu, __ATOMIC_RELEASE); }

/* enc_vita.c's three calls, minus the SCE ones */
static uint64_t count(void) { return enc_vita_vbl_count(&B, res(), raw()); }
static void poll_(void) { enc_vita_vbl_take(&B, res(), 1, raw()); } /* gather_suspends, at its RESUME */
static uint64_t peek(void) { return enc_vita_vbl_peek(&B, raw, res); }

/* A suspend of gap vblanks: the power thread's RESUME comes before anything on the game thread runs again. */
static void sleep_(unsigned gap) {
  __atomic_store_n(&resumes, resumes + 1, __ATOMIC_RELEASE);
  while (gap > 0x8000) tick(0x8000), gap -= 0x8000;
  tick(gap);
}

static void start(unsigned at) {
  memset(&B, 0, sizeof B);
  disp = at & 0xffffu, resumes = 0;
}

/* A wake at display at, after `gap` vblanks asleep: the game counts first (count_first) or polls first. */
static void resume_case(unsigned at, unsigned gap, int count_first) {
  uint64_t c0, c;
  start(at);
  c0 = count();
  CHECK(peek() == c0);
  tick(3);
  CHECK(count() == c0 + 3); /* 3 vblanks run before the suspend: counted */
  c0 += 3;
  sleep_(gap);
  CHECK(peek() == c0); /* a resume the game thread has not taken: the count stands still */
  if (count_first) {
    c = count();
    CHECK(c == c0); /* G19: the vblanks asleep are not in the first count after the wake */
    CHECK(peek() == c0);
    poll_();
    CHECK(count() == c0);
  } else {
    poll_();
    CHECK(peek() == c0);
    CHECK(count() == c0);
  }
  tick(1);
  CHECK(peek() == c0 + 1); /* and counts on from there, one vblank a vblank */
  CHECK(count() == c0 + 1);
  tick(2);
  poll_(); /* a poll with nothing new changes nothing */
  CHECK(count() == c0 + 3);
}

/* The game thread counts once a frame (every 1-3 vblanks) through wraps and suspends, while a second thread peeks:
 * its count never goes back and is never ahead of the vblanks actually run (never the ones asleep). */
static volatile int stop;
static uint64_t run; /* vblanks run, not asleep: what the count may reach, bumped before the display moves */
static int bad_back, bad_ahead;
static long peeks;

static void *peeker(void *arg) {
  uint64_t last = 0, p, r;
  (void)arg;
  while (!__atomic_load_n(&stop, __ATOMIC_ACQUIRE)) {
    p = peek();
    r = __atomic_load_n(&run, __ATOMIC_ACQUIRE);
    if (p < last) bad_back++;
    if (p > r) bad_ahead++;
    last = p, peeks++;
  }
  return NULL;
}

static void game_thread(void) {
  struct timespec pause = {0, 200000}; /* 0.2 ms */
  int i;
  for (i = 0; i < 300000; i++) {
    unsigned n = 1 + (unsigned)i % 3;
    __atomic_store_n(&run, run + n, __ATOMIC_RELEASE);
    tick(n);
    if (i % 20000 == 19999) { /* a suspend, then a stretch before the game runs: the peeker meets it */
      sleep_(0x4321u + (unsigned)i);
      nanosleep(&pause, NULL);
      if (i % 40000 == 39999) poll_(); /* half the wakes poll first */
    }
    if (count() > run) bad_ahead++;
  }
}

int main(void) {
  pthread_t t;
  uint64_t c0;
  unsigned i;

  /* plain counting, read by both: one a vblank, peek between counts, through the 16-bit wrap */
  start(0xfff0u);
  c0 = count();
  CHECK(c0 == 0xfff0u); /* the count starts at the display's 16 bits (vpk_vcount_widen) */
  for (i = 1; i <= 64; i++) {
    tick(1);
    CHECK(peek() == c0 + i);
    if (i % 4 == 0) CHECK(count() == c0 + i);
  }
  CHECK(count() > 0xffffu); /* widened past the wrap */
  /* a peek before the game thread's first count reads what that count will be */
  start(1234);
  CHECK(peek() == 1234 && count() == 1234);

  /* a resume, both orders, with gaps that wrap the 16 bits once, many times, or end just short of where they began */
  resume_case(100, 5000, 1);
  resume_case(100, 5000, 0);
  resume_case(0xff00u, 0x300u, 1); /* the wake past the wrap */
  resume_case(0xff00u, 0x300u, 0);
  resume_case(0x8000u, 3u * 0x10000u + 77u, 1); /* asleep for three wraps and more */
  resume_case(0x8000u, 3u * 0x10000u + 77u, 0);
  resume_case(10, 0xfffeu, 1); /* the display just short of where it was */
  resume_case(10, 0xfffeu, 0);

  /* two resumes before the game thread runs: both left out, at once */
  start(500);
  c0 = count();
  sleep_(900), sleep_(70000);
  CHECK(peek() == c0 && count() == c0);
  tick(5);
  CHECK(count() == c0 + 5);

  /* a second thread */
  start(0xff00u);
  run = count();
  if (pthread_create(&t, NULL, peeker, NULL) != 0) {
    printf("enc_vita_vblank_test: no thread\n");
    return 1;
  }
  game_thread();
  __atomic_store_n(&stop, 1, __ATOMIC_RELEASE);
  pthread_join(t, NULL);
  CHECK(bad_back == 0);
  CHECK(bad_ahead == 0);
  CHECK(peek() == count()); /* the two agree once the game thread has counted */
  if (fails) {
    printf("enc_vita_vblank_test: %d failed (%d peeks back, %d ahead, of %ld)\n", fails, bad_back, bad_ahead, peeks);
    return 1;
  }
  printf("enc_vita_vblank_test: ok (%ld peeks from a second thread)\n", peeks);
  return 0;
}
