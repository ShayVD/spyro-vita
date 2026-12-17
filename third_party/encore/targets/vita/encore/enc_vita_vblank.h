/* The Vita's vblank count across a suspend, for enc_vita.c (and its host test,
 * targets/vita/encore/test/enc_vita_vblank_test.c). Plain C, no SCE calls: the caller passes the display's counter
 * (sceDisplayGetVcount, 16 bits on hardware) and the power thread's count of RESUMEs.
 *
 *   - The count is the display's counter widened by vpk_vcount (kb vita-vcount-16-bit-wraps) less the vblanks it
 *     leaves out: at a resume it stands still at the last count handed out, and goes on from there.
 *   - The resume is taken by whichever comes first after the wake, the game thread's count (enc_vita_vbl_count) or its
 *     poll (enc_vita_vbl_take, from gather_suspends). Before gap G19 (spyro-vita #319) only the poll took it, so a game
 *     that counted first (spyro's psx_clock_due) saw every vblank it slept through once, and clamped them to its
 *     catch-up limit.
 *   - Another thread reads the count with enc_vita_vbl_peek: it changes nothing, and reads what enc_vita_vbl_count
 *     would return at that moment (the count stands still for a resume the game thread has not taken yet). The game
 *     thread publishes its last count with the display's 16 bits at that read in one 64-bit word, so the peek widens
 *     from there: it is right while the game thread counts at least once a wrap (65,536 vblanks, 18 minutes).
 * Only the game thread calls enc_vita_vbl_count and enc_vita_vbl_take. */
#ifndef ENC_VITA_VBLANK_H
#define ENC_VITA_VBLANK_H

#include <stdint.h>

#include "vpk_vcount.h"

typedef struct {
  VpkVcount vc;    /* the display's counter, widened (the game thread's) */
  uint64_t skip;   /* the widened vblanks left out: those spent suspended */
  uint64_t last;   /* the last count handed out */
  unsigned taken;  /* the RESUMEs taken */
  uint64_t snap;   /* for a peek (atomic): last << 24 | (taken & 0xff) << 16 | the display's 16 bits at that read */
} EncVitaVbl;

static inline void enc_vita_vbl_publish(EncVitaVbl *b) {
  uint64_t s = b->last << 24 | (uint64_t)(b->taken & 0xffu) << 16 | (b->vc.raw & 0xffffu);
  __atomic_store_n(&b->snap, s, __ATOMIC_RELEASE);
}

/* Takes the RESUMEs up to `upto` (the power thread's count, or as many as the poll has handed over): the count stands
 * still at the last one handed out. display: the count is the display's (the source runs at 60 Hz); otherwise the
 * caller's clock leaves the time out and only the resume is noted. */
static inline void enc_vita_vbl_take(EncVitaVbl *b, unsigned upto, int display, unsigned raw) {
  if ((int)(upto - b->taken) <= 0) return;
  if (display) b->skip = vpk_vcount_widen(&b->vc, raw) - b->last;
  b->taken = upto;
  enc_vita_vbl_publish(b);
}

/* The game thread's count at the display's counter raw, taking any RESUME the power thread counted (resumes). */
static inline uint64_t enc_vita_vbl_count(EncVitaVbl *b, unsigned resumes, unsigned raw) {
#if ENC_VITA_VBL_MUTANT != 1 /* 1: only the poll takes a resume, as before G19 */
  enc_vita_vbl_take(b, resumes, 1, raw);
#else
  (void)resumes;
#endif
  b->last = vpk_vcount_widen(&b->vc, raw) - b->skip;
  enc_vita_vbl_publish(b);
  return b->last;
}

/* The game thread's count from its own clock (a source rate other than the display's), taking any RESUME. */
static inline uint64_t enc_vita_vbl_timed(EncVitaVbl *b, unsigned resumes, uint64_t count) {
  enc_vita_vbl_take(b, resumes, 0, 0);
  b->last = count;
  enc_vita_vbl_publish(b);
  return count;
}

static inline int enc_vita_vbl_standing(uint64_t snap, unsigned resumes) {
#if ENC_VITA_VBL_MUTANT == 2 /* 2: a peek widens past a resume the game thread has not taken */
  (void)snap, (void)resumes;
  return 0;
#else
  return (resumes & 0xffu) != ((snap >> 16) & 0xffu);
#endif
}

/* From any thread: 1 if a RESUME has come (resumes: the power thread's count) that the game thread has not taken
 * yet, and the count stands still at *last until it does. */
static inline int enc_vita_vbl_pending(const EncVitaVbl *b, unsigned resumes, uint64_t *last) {
  uint64_t s = __atomic_load_n(&b->snap, __ATOMIC_ACQUIRE);
  *last = s >> 24;
  return enc_vita_vbl_standing(s, resumes);
}

/* From any thread, changing nothing: the count enc_vita_vbl_count would return now. display() reads the display's
 * counter and resumes() the power thread's count, in that order, between two loads of the published word: so the
 * 16 bits widened from are never newer than the counter's (else it reads again: the game thread counted in between),
 * and a wake between the two reads finds the resume and stands still. */
static inline uint64_t enc_vita_vbl_peek(const EncVitaVbl *b, unsigned (*display)(void), unsigned (*resumes)(void)) {
  for (;;) {
    uint64_t s = __atomic_load_n(&b->snap, __ATOMIC_ACQUIRE);
    unsigned raw = display(), r = resumes();
    if (__atomic_load_n(&b->snap, __ATOMIC_ACQUIRE) != s) continue;
    if (enc_vita_vbl_standing(s, r)) return s >> 24;
    return (s >> 24) + ((raw - (unsigned)s) & 0xffffu);
  }
}

#endif
