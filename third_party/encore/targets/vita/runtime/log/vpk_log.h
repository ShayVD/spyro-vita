/* The app's log file on the Vita, written with sceIoWrite one call per line (unbuffered, timed), and stdio's
 * stdout / stderr pointed at it.  newlib's own fopen'd / freopen'd log stayed empty in Vita3K, and pointing
 * newlib's stdout at a file reached neither its global nor its per-thread stream, so: a funopen FILE for
 * stdout / stderr, and (vpk_log_stdio.c, link it if wanted) printf / vprintf / puts that write here directly.
 * Optionally (vpk_log_start_thread) the lines go into a ring a writer thread drains, so no caller waits on the
 * memory card.
 * From kh1-decomp host/vita/main.c @ e1575e1a; the sink from kh1-vita's vendored copy @ 24183b08; the writer
 * thread from spyro-vita src/platform/vita/log.c @ bb62f38 (its D75). */
#ifndef VPK_LOG_H
#define VPK_LOG_H

#include <stdarg.h>

/* (re)creates the file at path (removed first: Vita3K's open kept the last run's tail past the new lines
 * without truncating), points stdout / stderr at it and writes first_line as is (0: nothing); the fd, or < 0 */
int vpk_log_open(const char *path, const char *first_line);
/* n bytes to the log (nothing before vpk_log_open); through vpk_log_sink when one is set */
void vpk_log_write(const void *buf, int n);
/* the write itself, sceIoWrite on the caller's thread (a sink's writer calls this) */
void vpk_log_write_now(const void *buf, int n);
/* 0 (the default): each write is the caller's sceIoWrite.  vpk_log_start_thread sets it to the kit's ring; an app
 * can set its own instead (kh1-vita host/vita/log_async.c), which then writes with vpk_log_write_now */
extern void (*vpk_log_sink)(const void *buf, int n);
/* a formatted line (up to 4,607 bytes; longer is cut) */
void vpk_log(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
void vpk_logv(const char *fmt, va_list ap);

/* the time spent in the log's sceIoWrite calls (microseconds) and their number, for a watchdog line */
extern volatile unsigned int vpk_log_us, vpk_log_writes;

/* ---- the writer thread (optional; without it nothing above changes) ---- */

#define VPK_LOG_RING (128 << 10) /* bytes queued at most */

/* From now on every write is copied into a VPK_LOG_RING ring and a thread of its own writes it out: prio the
 * kernel's (spyro-vita: 0xB8, behind its game thread's 0xA0), cpu_mask two cores the game thread is not on
 * (SCE_KERNEL_CPU_MASK_USER_1 | SCE_KERNEL_CPU_MASK_USER_2).  A full ring makes the caller wait for room: no line
 * is lost or reordered.  Call it after vpk_log_open (and after config.txt, if a key such as log_sync=1 keeps the
 * calls synchronous).  1 when the thread runs (or already ran), 0 when it could not start (the log stays
 * synchronous; a line says why). */
int vpk_log_start_thread(int prio, int cpu_mask);
/* what is queued, written on the calling thread; one drainer at a time (the writer's loop is this): the bytes
 * written, or -1 when another thread is draining */
int vpk_log_drain(void);
/* everything queued so far in the file, from any thread but the writer: before an exit (sceKernelExitProcess) and
 * before a watchdog's trap.  Gives up after about a second of waiting for another drainer (a stuck card); 1 when
 * the ring is empty.  Without the writer thread: 1 at once. */
int vpk_log_flush(void);
/* calls that found the ring full and waited for room, for a report line */
extern volatile unsigned int vpk_log_full_waits;

/* Built with -DVPK_LOG_WRAP_EXIT, vpk_log.c also defines __wrap_sceKernelExitProcess (vpk_log_flush, then the real
 * call): link with -Wl,--wrap=sceKernelExitProcess and every exit, the SDK's own included, flushes first.  Inside
 * that file it calls __real_sceKernelExitProcess (targets/vita/docs/gotchas.md 23: --wrap also redirects the wrapper's
 * own file). */

#endif /* VPK_LOG_H */
