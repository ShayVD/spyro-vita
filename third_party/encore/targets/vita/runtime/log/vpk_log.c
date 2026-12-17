/* The app's log file (vpk_log.h).  From kh1-decomp host/vita/main.c @ e1575e1a; vpk_log_sink and
 * vpk_log_write_now as kh1-vita's vendored copy has them @ 24183b08; the writer thread (the ring, its thread,
 * the flush and the exit wrapper) from spyro-vita src/platform/vita/log.c @ bb62f38 (its D75). */
#include <psp2/io/fcntl.h>
#include <psp2/kernel/processmgr.h>
#include <psp2/kernel/threadmgr.h>
#include <stdio.h>
#include <string.h>
#include "vpk_log.h"

#ifndef VPK_LOG_MUTANT
#define VPK_LOG_MUTANT 0 /* tests only: 1 drops a write that finds the ring full instead of waiting */
#endif

static SceUID log_fd = -1;
volatile unsigned int vpk_log_us, vpk_log_writes, vpk_log_full_waits;

void (*vpk_log_sink)(const void *buf, int n);

void vpk_log_write(const void *buf, int n) {
    if (vpk_log_sink && n > 0) {
        vpk_log_sink(buf, n);
        return;
    }
    vpk_log_write_now(buf, n);
}

void vpk_log_write_now(const void *buf, int n) {
    unsigned int t0;
    if (log_fd < 0 || n <= 0) return;
    t0 = (unsigned int)sceKernelGetProcessTimeWide();
    sceIoWrite(log_fd, buf, n);
    vpk_log_us += (unsigned int)sceKernelGetProcessTimeWide() - t0;
    vpk_log_writes++;
}

#ifndef VPK_LOG_NO_STDIO_REDIRECT
static int log_cookie_write(void *cookie, const char *buf, int n) {
    (void)cookie;
    vpk_log_write(buf, n);
    return n;
}
#endif

int vpk_log_open(const char *path, const char *first_line) {
    sceIoRemove(path);
    log_fd = sceIoOpen(path, SCE_O_WRONLY | SCE_O_CREAT | SCE_O_TRUNC, 0777);
    if (log_fd >= 0) {
#ifndef VPK_LOG_NO_STDIO_REDIRECT /* (host tests: funopen and _GLOBAL_REENT are newlib's) */
        FILE *f;
        /* newlib sets the standard streams up at its first stdio call on them (__sinit), which would put the
         * console's back over ours: make that happen first */
        fflush(stdout);
        fflush(stderr);
        f = funopen(0, 0, log_cookie_write, 0, 0);
        if (f) {
            setvbuf(f, 0, _IONBF, 0);
            stdout = f;
            stderr = f;
            _GLOBAL_REENT->_stdout = f;
            _GLOBAL_REENT->_stderr = f;
        }
#endif
        if (first_line) {
            int n = 0;
            while (first_line[n]) n++;
            sceIoWrite(log_fd, first_line, n);
        }
    }
    return log_fd;
}

void vpk_logv(const char *fmt, va_list ap) {
    char buf[4608]; /* room for a shader's text */
    int n = vsnprintf(buf, sizeof buf, fmt, ap);
    if (n > (int)sizeof buf - 1) n = sizeof buf - 1;
    vpk_log_write(buf, n);
}

void vpk_log(const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    vpk_logv(fmt, ap);
    va_end(ap);
}

/* ---- the writer thread (vpk_log_start_thread) ----
 * head and tail count bytes put and written (they wrap; only differences are used).  Writers put under the
 * mutex; only a drainer (one at a time) moves tail, and put reads it, so a stale tail only means less room. */

static char ring[VPK_LOG_RING];
static volatile unsigned int head, tail;
static SceUID ring_lock = -1, ring_sema = -1, writer = -1;
static int draining;

static void ring_put(const char *buf, unsigned int n) {
    unsigned int h, at, first;
    sceKernelLockMutex(ring_lock, 1, 0);
    while (VPK_LOG_RING - (head - __atomic_load_n(&tail, __ATOMIC_ACQUIRE)) < n) { /* full: wait for the writer */
#if VPK_LOG_MUTANT == 1
        sceKernelUnlockMutex(ring_lock, 1);
        return;
#endif
        vpk_log_full_waits++;
        sceKernelUnlockMutex(ring_lock, 1);
        sceKernelSignalSema(ring_sema, 1);
        sceKernelDelayThread(1000);
        sceKernelLockMutex(ring_lock, 1, 0);
    }
    h = head;
    at = h % VPK_LOG_RING;
    first = VPK_LOG_RING - at < n ? VPK_LOG_RING - at : n;
    memcpy(ring + at, buf, first);
    memcpy(ring, buf + first, n - first);
    __atomic_store_n(&head, h + n, __ATOMIC_RELEASE);
    sceKernelUnlockMutex(ring_lock, 1);
    sceKernelSignalSema(ring_sema, 1); /* past its max of 1 it just fails: the writer is due anyway */
}

static void ring_sink(const void *buf, int n) {
    const char *p = buf;
    while (n > 0) { /* more than the ring in one write: in pieces, in order */
        int k = n < VPK_LOG_RING ? n : VPK_LOG_RING;
        ring_put(p, (unsigned int)k);
        p += k;
        n -= k;
    }
}

int vpk_log_drain(void) {
    unsigned int h, t;
    int written = 0;
    if (__atomic_exchange_n(&draining, 1, __ATOMIC_ACQUIRE)) return -1;
    t = tail;
    while ((h = __atomic_load_n(&head, __ATOMIC_ACQUIRE)) != t) {
        unsigned int at = t % VPK_LOG_RING, n = h - t;
        if (n > VPK_LOG_RING - at) n = VPK_LOG_RING - at; /* up to the ring's end; the rest next time round */
        vpk_log_write_now(ring + at, (int)n);
        t += n;
        written += (int)n;
        __atomic_store_n(&tail, t, __ATOMIC_RELEASE);
    }
    __atomic_store_n(&draining, 0, __ATOMIC_RELEASE);
    return written;
}

static int writer_main(SceSize args, void *argp) {
    (void)args;
    (void)argp;
    for (;;) {
        if (__atomic_load_n(&head, __ATOMIC_ACQUIRE) == tail) {
            SceUInt timeout = 100000;
            sceKernelWaitSema(ring_sema, 1, &timeout);
            continue;
        }
        vpk_log_drain();
    }
    return 0;
}

int vpk_log_start_thread(int prio, int cpu_mask) {
    if (vpk_log_sink == ring_sink) return 1;
    if (ring_lock < 0) ring_lock = sceKernelCreateMutex("vpk_log", 0, 0, 0);
    if (ring_sema < 0) ring_sema = sceKernelCreateSema("vpk_log", 0, 0, 1, 0);
    if (writer < 0 && ring_lock >= 0 && ring_sema >= 0) {
        writer = sceKernelCreateThread("vpk_log", writer_main, prio, 16 << 10, 0, cpu_mask, 0);
        if (writer >= 0 && sceKernelStartThread(writer, 0, 0) < 0) writer = -1; /* (a later call tries again) */
    }
    if (ring_lock < 0 || ring_sema < 0 || writer < 0) {
        vpk_log("vpk-log: written on the calling thread (no writer thread: mutex %08x, semaphore %08x, thread %08x)\n",
                (unsigned int)ring_lock, (unsigned int)ring_sema, (unsigned int)writer);
        return 0;
    }
    vpk_log_sink = ring_sink;
    vpk_log("vpk-log: written by a thread of its own (priority 0x%x, cores 0x%x), through a %u KB ring\n",
            (unsigned int)prio, (unsigned int)cpu_mask, (unsigned int)(VPK_LOG_RING >> 10));
    return 1;
}

int vpk_log_flush(void) {
    int i;
    if (vpk_log_sink != ring_sink) return 1;
    for (i = 0; i < 1000; i++) {
        if (__atomic_load_n(&tail, __ATOMIC_ACQUIRE) == __atomic_load_n(&head, __ATOMIC_ACQUIRE)) return 1;
        if (vpk_log_drain() < 0) { /* the writer is at it: give it the time */
            sceKernelSignalSema(ring_sema, 1);
            sceKernelDelayThread(1000);
        }
    }
    return __atomic_load_n(&tail, __ATOMIC_ACQUIRE) == __atomic_load_n(&head, __ATOMIC_ACQUIRE);
}

#ifdef VPK_LOG_WRAP_EXIT
/* -Wl,--wrap=sceKernelExitProcess: every exit flushes the log first (gotchas 23: __real_ in this file) */
int __real_sceKernelExitProcess(int res);
int __wrap_sceKernelExitProcess(int res);
int __wrap_sceKernelExitProcess(int res) {
    vpk_log_flush();
    return __real_sceKernelExitProcess(res);
}
#endif
