# log

The app's log file, one `sceIoWrite` per line, unbuffered and timed (`vpk_log_us`, `vpk_log_writes` for a watchdog
line). `vpk_log_open(path, first_line)` removes the old file first (Vita3K's open kept the last run's tail without
truncating) and points stdout / stderr at the log through a `funopen` FILE. Link `vpk_log_stdio.c` too and
`printf` / `vprintf` / `puts` write straight to the log: newlib's own fopen'd log stayed empty in Vita3K, and
pointing newlib's stdout at a file reached neither its global nor its per-thread stream.

`vpk_log(fmt, ...)` / `vpk_logv` format up to 4,607 bytes a call (room for a shader's text).

## The writer thread (optional)

A line written to the memory card on the game thread is a likely stutter source (spyro-vita D75: 60-150 ms worst
vblanks in nearly every report window; `../../docs/gotchas.md` 16). Without a call below nothing changes: every
write is the caller's `sceIoWrite`, as before.

- `vpk_log_start_thread(prio, cpu_mask)`, after `vpk_log_open` (and after `config.txt`, if a key such as
  spyro-vita's `log_sync=1` keeps the log synchronous for debugging): from then on each write is copied into a
  128 KB ring (`VPK_LOG_RING`) and a thread of its own writes it out. spyro-vita runs it at priority 0xB8, behind
  its game thread's 0xA0, on `SCE_KERNEL_CPU_MASK_USER_1 | SCE_KERNEL_CPU_MASK_USER_2`: never the game thread's
  core, and two cores so one busy thread cannot keep it off both. A full ring makes the caller wait for room, so
  no line is lost or reordered (`vpk_log_full_waits` counts the waits). It logs a `vpk-log:` line either way.
- `vpk_log_flush()` writes everything queued, from any thread but the writer, waiting about a second at most for
  a writer that is mid-write. Call it before every exit and before a trap (`../watchdog` does).
- **Exits:** build `vpk_log.c` with `-DVPK_LOG_WRAP_EXIT` and link with `-Wl,--wrap=sceKernelExitProcess`: the
  file then defines `__wrap_sceKernelExitProcess`, which flushes and calls `__real_sceKernelExitProcess` (inside the
  wrapper's own file `--wrap` redirects the calls too: gotchas 23). Without it, call `vpk_log_flush()` yourself
  before `sceKernelExitProcess`.
- `vpk_log_sink` / `vpk_log_write_now`: the hook the thread uses. An app may set its own sink instead (kh1-vita's
  `host/vita/log_async.c` drops a line when its ring is full and runs on core 3); a sink writes with
  `vpk_log_write_now`. `vpk_log_drain()` is the writer's loop body (one drainer at a time), for a watchdog that
  finds the writer stuck.

**From:** kh1-decomp `host/vita/main.c` (`log_out`, `log_write`, `kh1_vita_log`, its printf / vprintf / puts) @
`e1575e1a`; `vpk_log_sink` and `vpk_log_write_now` as kh1-vita's vendored copy had them @ `24183b08`; the ring, its
thread, the flush and the exit wrapper from spyro-vita `src/platform/vita/log.c` @ `bb62f38` (D75).

**Test:** `../test/vita_modules_test.c` against fake SDK calls (`../test/run_host_tests.sh`): the synchronous log,
then the writer (played by the fake `sceKernelDelayThread`) on a slow card: three rings' worth of lines from
`vpk_log`, `printf`, `puts` and one write bigger than the ring all arrive in order; the flush; the exit wrapper
flushing before the real exit. The mutant `-DVPK_LOG_MUTANT=1` (a full ring drops the line) must fail. CI also
compiles it with vitasdk.
