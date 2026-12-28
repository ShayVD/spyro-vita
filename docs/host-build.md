# Host debug build (linux32, linux64, linuxa64 and macos)

The 32-bit Linux build runs the whole game headless in Docker: virtual vblanks, a pad script, PNG screenshots, gdb. Decisions D14–D19 explain the choices.

## One-time set-up

```bash
git submodule update --init --recursive
ln -s /path/to/main/checkout/disc disc   # in a worktree; disc/ is gitignored
tools/build_matching.sh                  # must print "PSX.EXE SHA-1 OK"; generators read its psx.map
docker build -t spyro-host -f tools/docker/host.Dockerfile tools/docker
tools/tc cmake -S . -B build/linux32 -G Ninja -DSPYRO_HOST=linux32 -DCMAKE_TOOLCHAIN_FILE=cmake/linux32.toolchain.cmake
```

## Build, test, run

```bash
tools/tc cmake --build build/linux32
tools/tc ctest --test-dir build/linux32 --output-on-failure
tools/tc build/linux32/src/platform/linux32/spyro --disc disc/files --frames 2600 \
    --shot-every 60 --shot-dir logs/runN-x --pad logs/runN-x/pad.txt \
    --save logs/runN-x/save --log logs/runN-x/spyro.log
python3 tools/contact_sheet.py logs/runN-x
```

- `--disc DIR`: the extracted files (`disc/files`, with `manifest.json`) or a folder holding the disc image (`disc/image`: a `.cue` and its `.bin`, or a `.bin`/`.img` alone; decisions D60). Both give identical runs. A refused image exits 1 with the Vita's panel text on stderr, and with `--shot-dir` writes the panel as `disc-error.png`. `--disc-marker FILE` also hashes `WAD.WAD` the first time and remembers the image in FILE, as the Vita does (without it only `SCUS_942.28` is checked). `tests/cd/image_variants.py` checks the dumps players have and every refusal, and with the PAL and Japanese dumps given (`disc/image-pal/…cue:disc/files-pal`) that the PAL disc opens and the Japanese one gets its "NOT SUPPORTED YET" panel (see its docstring; D132, D154); `ctest -R '^cd$'` checks the image's file table against `disc/files/manifest.json` and every file's SHA-1 through both layouts. `DISC=disc/image tools/host_checks.sh PREFIX` and `DISC=disc/image tools/oracle/replay.sh DIR` run from the image.
- `--region-dev` (developers only, D133): open a Japanese disc instead of refusing it as not supported yet (the PAL disc needed it until D154 and opens without it now; it's harmless there). `--region-check` (with `--disc` a PAL disc) loads PAL's data from its executable through the committed map (`src/game/region_data.c`, `region_map_pal.c`), prints the blocks, pointers and tables it found, and exits. `REGION=pal tools/build_matching.sh` builds the decomp's PAL variant (`include/region.h`'s switches, `patches/spyro-1-region/`) and compares it with the PAL disc (`build/s1-matching-pal/compare-*.txt`).
- `--pal50` (D150): the PAL disc at its own 50 Hz timing, as the PS1 runs it: a VSync is one 50 Hz vblank, with 3 CD sectors and 882 samples. The PAL attract demos' checks against PCSX-Redux need it (D149). Without it the PAL disc runs with US timing at 60 Hz ("PAL 60", D138), the only way players run it since D150, and `--tick60` works on it. The log says which (`region: SCES-01438, 50 Hz vblanks (PAL timing)` or `60 Hz vblanks (PAL 60)`). `--pal60`, the default since D150, is still taken.
- `--display60` (D148): the presentation frames are due at a 60 Hz display's vblanks, as on the Vita (its render thread's due frames, D112). At 50 Hz (the PAL disc with `--pal50`) with `--interp`, each of the display's vblanks gets its own frame, blended by its time between two 25 Hz ticks, and the logic draw is hidden as in the attract demos; each of our vblanks takes the one or two display vblanks it covers in turn (screenshots show the last). `--present-stats` adds a `present: by time` line: ticks, frames, logic draws hidden, ticks shown by their logic draw, and the display vblanks with no new frame. At 60 Hz it changes nothing.
- Time is virtual: `--frames N` counts vblanks (60 per second; the game ticks every 2). Runs are deterministic.
- Pad script lines are `<vblank> <button>[+<button>...]` or `none`. Buttons: `select l3 r3 start up right down left l2 r2 l1 r1 triangle circle cross square`. Each state holds until the next line.
- `--save DIR`: memory cards live in `DIR/card0` (port A) and `DIR/card1` (port B, present only if that directory exists). For a PAL or Japanese disc they live in `DIR/pal/` or `DIR/jp/` instead, as on the Vita (D132; those discs are refused until their stages land, `docs/regions-plan.md`). Without it they live in `./save`, shared by every run: a run that starts a new game writes a card there, and the next run's title screen finds it and takes the same pad script another way, so give each run you compare its own `--save` (D169). A run without `--save` whose `./save` already holds a card (a file in `card0` or `card1`, or a `card1` folder) prints one `warning: no --save, and save already holds a memory card ...` line on stderr and in the `--log`, naming the first file it found; it changes nothing else, and the default stays `./save` (#173).
- `--cd-latency N`: CD reads complete N ticks later instead of inside `CdRead` (D17).
- `--cd-async` (with `--cd-native`): the Vita's `cd_async=1` (D159, its default for the digital copy only): a CdRead completes at the first tick after the worker is done instead of inside CdRead, so the loaders animate while it reads. The timing then depends on the file system, so runs aren't deterministic; for testing the loaders' asynchronous path only.
- The digital copy (D157): `--disc` on a folder holding a PS1 Classic `EBOOT.PBP` of the game plays from it, as the Vita does. `disc/psn/<ID>/` holds the owner's PlayStation Store copies when there are any; without one, `tests/pbp/make_pbp.py "disc/image/Spyro the Dragon (USA).bin" build/linux32/pbp-made/DUMP-US/EBOOT.PBP` makes one from the dump (deflate blocks and a plain header, the shape PSX2PSP writes; gitignored), which `--disc build/linux32/pbp-made/DUMP-US` and `ctest -R pbp_made` then read. That covers the reader in the game's place, not Sony's own shape: LZRC blocks are covered by `tests/pbp`'s own encoder, the PGD header only by a real copy.
- `--cd-native`: the native disc reads (D93, the Vita's `cd_native=1`): each `CdRead` is a read of a file at an offset on a worker thread, and the XA stream is read ahead from its start; the same bytes at the same ticks, so every output is the same as without it. `--cd-stats` logs the Vita's `cd:` line at exit (file-system reads, KB and ms, `CdRead`s and the ms the game thread waited for them; with `--cd-native` also the stream's chunks): the container's times, so off by default to keep the logs deterministic.
- `--trace FILE`: one TSV row per vblank (gamestate, level, tick, Spyro's position, state and health, gems, dragons, lives, rand seed). It's the host side of the oracle's frame-trace diff.
- `--cutscene-trace FILE` (D151, D155, D156): in the intro, the endings, a dragon's talk and the title's flyby, each vblank, the cutscene's tick, the camera and each cutscene moby's origin, frame and 64ths. It also writes `FILE.keys` (the first cutscene's models as the disc has them: four vertex words of every keyframe) and, with `--interp`, `FILE.mid` (each in-between frame's cutscene mobys as the presenter is about to draw them).
- `--anim-trace FILE` (D155): in play, Spyro's body animation each vblank (its animation and frame, the ones it blends into, the 16ths between them, his speed). `--moby-trace FILE` (D130) has every nearby moby's class, place, state, animation, frame, 64ths and step a tick.
- `--step DIR`: closed-loop driving. The game stops and writes `DIR/now.png`; `tools/step.sh DIR "up+cross 30"` holds buttons for N vblanks and waits for the next stop. Every step is appended to `DIR/pad.txt`, so `--pad DIR/pad.txt` replays the session exactly. `tools/step.sh DIR quit` ends it.
- `--poke V:ADDR=VALUE`: writes a 32-bit word to PS1 RAM at vblank V (hex address and value), for test set-ups. With the PS1 layout (D23) addresses come straight from `psx.map`: `g_SpyroLifeCount` is `8007582c`, `g_Spyro` `80078a58` (+8 is z).
- `--wav FILE`: the SPU mix (44.1 kHz s16 stereo) as a WAV file.
- `--analog`: the pad is a DualShock in analog mode (decisions D46), as on the Vita. Pad script lines may then also set the sticks, `lx=N ly=N rx=N ry=N` (0..255, 128 centred) among the buttons (`100 up+rx=255`); sticks a line doesn't name are centred. `--free-camera` turns on the right-stick camera (D47), with `--cam-invert-x`, `--cam-invert-y` and `--cam-speed PERCENT`. All off by default, so replays and oracle checks are the original's.
- `--state V:save:N` / `--state V:load:N` (repeatable): at vblank V, ask for a save state of slot N, or a load (decisions D51); it happens at the next main loop top, in the `--save DIR` (`DIR/stateN.bin`). A load sets the vblank counter back to the state's, and the pad script's absolute lines play again from there. `--state-hash FILE` writes a hash of each save-state chunk at every main loop top (slow: the whole state each tick). `tools/savestate_compare.py REF RUN` compares a run that loaded a state with the run that saved it: hashes per loop top, `audio.wav` after the load, and shots.
- `--tri-dump V`: logs every triangle drawn after vblank V; `tools/tri_at.py LOG X,Y` lists those covering a screen point. `--vram-shot` also writes the raw VRAM (`vram-N.bin`) for `tools/vram.py`.
- `--hitch V:N` (up to 16): at vblank V, N more vblanks (1 to 8) pass before the game's `VSync` returns, so its next update is late by N, as when the Vita drops frames. For the late paths, which the host's virtual time never takes by itself: `g_DeltaTime` 3 and 4 at 30 Hz, 2 and more in the 60 Hz rules (D160).
- `--peek ADDR:N`: logs N words of PS1 RAM from hex ADDR with every shot (up to 8 of them).
- `--tour LIST` (`--tour-stay N`): after the pad script, visits levels with the game's level-warp cheat, types the credits, LEVELS OPEN or 99 LIVES cheat, or sets up an ending (`end2`, `end3`), as the oracle's `ORACLE_TOUR` does (`src/platform/linux32/tour.c`, decisions D31). Leaving a level writes `tour-K-LEVEL.png`. `--pad-after FILE` is a pad script that starts once the tour is done. PAL has no warp code in its inventory (D134), so on the PAL disc a level is reached with the options menu's warp (`--cheat`'s, D50), asked for until the game takes it (D143); the oracle's tour takes no level numbers there.
- `--sweep`: after the pad script (a new game), plays every level transition of the game in one run: every homeworld portal, every exit vortex, EXIT LEVEL from a ground, every flight and a boss level, and every balloonist ride forward and back (`src/game/sweep.c`, decisions D285). Exits 0 when all 70 steps went through, 3 if one failed, 4 on a stray store into PS1 kernel RAM. `tests/sweep` runs it as a settings matrix (label `sweep`, opt-in with `SPYRO_SWEEP=1`); docs/whole-game-host.md "Every transition".
- The PAL disc's runs (D143): `--pal50 --disc disc/files-pal --pad tools/oracle/pads/newgame_pal_host_en.txt` starts a new game in English at 50 Hz (without `--pal50`, at US timing, the pad is `newgame_pal60_host_en.txt`, D150) (`_fr`, `_de`, `_es`, `_it` in the other languages); the whole tour runs with the US tour's list. PAL's own data tables (Spyro's animations, the HUD's targets, the demos' lengths, the 50 Hz speed and turn tables, …) come from the player's executable as R1's map's fills (`tools/regions/make_map.py`, D133, D143).
- `--cheat V:NAME` (`lives`, `levels`, `credits`, `warp:LEVEL`): at vblank V, what the Vita menu's GAME rows do: queue the game's own cheat, which the game then takes in its inventory (decisions D50). The log says `cheats: ... queued` and `... applied in the inventory`, or `refused` outside a level (title, demos, loads). Up to 8.
- `--skip-logos`: start at the title, as the Vita's `skip_logos=1` (no Sony or Universal logo, no first title flythrough; D50).
- Pad scripts may also have state-anchored lines, `@gs=G,level=L +N buttons`, with the same meaning as in the oracle's (`src/platform/linux32/pad.c`). In place of the buttons, `poke:ADDR=VALUE` (hex) writes a word of PS1 RAM when the line fires and leaves the buttons alone; `capture.lua` reads it the same way.
- Crash backtrace: `tools/tc tools/gdb_run.sh "" -- --disc disc/files --frames N` (add `GDB_AFTER="frame 1;x/8wx \$sp"` for more). A guest crash under plain `tools/tc` leaves the container idle in `sigsuspend` while qemu writes `qemu_spyro_*.core` into the worktree, until `tools/tc`'s `TC_TIMEOUT` ends it (exit 124 or 137, 2 h by default; "Time limits" below); `gdb-multiarch` with `core FILE` reads it.

## Which Docker VM, and the queue

`tools/tc`, `tools/pc/tc` and `tools/ps4/tc` start their container through `tools/docker/run.sh`. Since D254 that is
a shim over Encore's machine-wide Docker queue, vendored in `third_party/encore-docker` (`VENDORED` names the commit;
never edit it here, change Encore and re-vendor). Its
[README](../third_party/encore-docker/tools/docker/README.md) has the details and every setting. In short:

- **The VM.** It runs on the colima profile `ENCORE_COLIMA_PROFILE` (this Mac's `~/.config/encore/docker.env` says
  `kh1fast`: 4 CPUs, 6 GB, Rosetta for the amd64 `spyro-pc` image) whenever its socket exists and every bind mount
  is inside a folder the profile mounts (`~/Projects` for `kh1fast`); otherwise on `DOCKER_HOST`, with a line saying
  why. The shim falls back to `kh1fast` when neither the environment nor that file names a profile.
  `SPYRO_DOCKER_HOST=unix://...` (or Encore's `ENCORE_DOCKER_HOST`) picks one by hand. Nothing is pulled
  (`--pull never`), so the images must be on that VM: build them there with
  `DOCKER_HOST=unix://$HOME/.colima/kh1fast/docker.sock docker build ...`, or copy one from the other VM with
  `docker save IMAGE | DOCKER_HOST=unix://$HOME/.colima/kh1fast/docker.sock docker load`.
- **The queue.** One container runs at a time on the machine, whichever port started it (spyro-vita, kh1-vita,
  atv2-vita); the next waits (and says who it waits for) instead of sharing the CPUs, which made two builds on the
  old 2-CPU VM take hours. The lock is `~/.cache/encore/docker.lock`, held until the docker client exits, first
  come, first served (tickets in `docker.lock.q/`). While the ports switch over it also holds spyro's old
  `~/.cache/spyro-vita/docker.lock`, so a checkout still on the old `run.sh` never runs beside it. `SPYRO_DQ=0` (or
  `ENCORE_DQ=0`) skips the queue for a quick look inside a container; a `TC_PORT` run (`--serve`) skips it too, since
  a second container talks to it. `SPYRO_DQ_LOCK` is gone: a private lock is `ENCORE_DOCKER_LOCK`.

Run builds through these wrappers, not a bare `docker run`: a bare one skips both. On `kh1fast` the mount is
virtiofs rather than the reverse-sshfs the next section describes; the link launcher stays, as it costs nothing.

## ctest, the mutant tests and the bind mount (D170)

`tools/tc` mounts the worktree at `/work` (`docker run -v`), and with colima that mount is reverse-sshfs. Three things here follow from that, plus two about time: the time limits on a `tools/tc` command and how long the tests take.

**The link launcher.** GNU ld makes its output executable only after writing and closing it (a stat, then a chmod). On the mount that chmod is now and then lost, and the binary stays mode 0644; qemu-i386 then refuses to run it (#163: 1 of 60 parallel gcc links). So every linux32 link goes through `cmake/link_exec.sh` (`RULE_LAUNCH_LINK`, set in `CMakeLists.txt` inside `if(SPYRO_HOST STREQUAL "linux32")`; the Vita build never uses it). It runs the link and keeps its exit code. For anything but a `.a`, `.so` or `.so.*` it then checks the execute bit and, if it's gone, sets it again with `chmod +x` (with the umask, as ld does): up to 5 tries, sleeping 1 s after a chmod that errors. A build log line `link_exec.sh: OUT lost its execute bit after the link (try N), setting it` is the race, caught. `still has no execute bit after the link` fails the link (exit 1); build again. Don't add `chmod` steps to targets: the launcher covers every link.

**Before a run, too (#175).** The bit can also go after the launcher's check: #174's worker found the game binary at 0644 with no `link_exec.sh` line in the log, and docker refused to start it (exit 126). So the tools that run a built binary check it again right before they run it, and `chmod +x` it if the bit is missing, with one line `restored execute bit: PATH` on stderr when they had to (nothing when the bit is there):
- `tools/tc` does it inside the container, where the stat is fresh, before it execs the command: for every argument that is an ELF executable (`e_type` EXEC or DYN, not a `.so`), so `tools/tc build/linux32/.../spyro`, `tools/tc qemu-x86_64 BIN` and `tools/tc timeout N BIN` are all covered; and with `tools/tc ctest`, for every path in the `add_test` lines of the test folder's `CTestTestfile.cmake` files (the test binaries and `spyro`). Up to 5 tries; `could not restore execute bit: PATH` if it still has none (the run then fails as before). The command itself then runs by `exec` (same PID, tty and signals, and its own exit code), but under `timeout` since D294: see **Time limits** below for the two exits that are the limit's, not the command's. `tools/tc` with no command (a shell) skips the check and both limits.
- `tools/host_checks.sh`, `tools/fast_render_ab.sh`, `tools/mixer_ab.sh`, `tools/native_draw_ab.sh` and `tools/pres_check_ab.sh` check `BIN` (and `I_BIN`) on the Mac first, with the same line, then run it through `tools/tc`, which checks again in the container. `host_checks.sh` and `mixer_ab.sh` check once before their parallel runs, so a missing bit gives one line, not one a run; this also covers a macOS binary, which `host_checks.sh` runs on the Mac.
- `tools/gdb_run.sh` (run inside `tools/tc`) checks its `spyro` before starting `qemu-i386`. `tools/step.sh` runs no binary (it talks to a running `spyro --step`).

A `restored execute bit` line in a log is the race, caught; the run's results are as good as any other run's.

**Time limits (D294, #317).** The container's docker client holds the machine-wide Docker queue (above) until it exits, so on 2026-12-16 a client left hung by a qemu guest crash held it for 2 h 20 min and every other session waited. `tools/tc` now bounds a command (not a bare `tools/tc` shell) two ways:
- **In the container, `TC_TIMEOUT`** (seconds, default 7200; `0` for no limit). The command runs as `timeout -k 10 -v TC_TIMEOUT CMD` (with `--foreground` on a tty). At the limit it gets TERM and, if it is still running 10 s later, KILL; `timeout -v` prints a line on stderr naming the signal it sent, and `tools/tc` exits **124** (TERM ended it) or **137** (it needed the KILL). `timeout` is the container's first process, so when it exits the container ends with everything in it (a ctest's tests too), and the client frees the queue. Any other exit code is the command's own.
- **On the Mac, `TC_STALE`** (seconds, default 120; `0` for off). The container writes a counter to `build/.tc/hb.*` every 5 s, and a watcher on the Mac follows `tools/tc`'s client process. If the counter stops changing for `TC_STALE` of the watcher's 1 s polls while the client still runs (its container is gone but the client hangs), the watcher prints `tools/tc: no heartbeat from the container for N s ...` on stderr and sends the client TERM, then KILL 10 s later (`... ignored TERM; sent KILL`). It counts polls, not clock time, so a Mac asleep doesn't trip it, and it does nothing while there is no heartbeat yet (still waiting in the queue). The client's exit is then 143 or 137, from the signal.

Both are read by `tools/tc` itself, on the Mac, before the container starts, so set them in front of it: `TC_TIMEOUT=14400 tools/tc ctest ...`. `tools/tc env TC_TIMEOUT=14400 ctest ...` does **not** work: `env` runs inside the container, after the limit was set, and only `ctest` sees the variable. It is the other way round for the command's own variables (`SPYRO_SWEEP`, `SPYRO_REPLAY_*`): `tools/tc` passes no environment into the container, so those go through `env`. Most commands end well within 2 h (#317's full `ctest`, 45 tests, took about 16 min). The transition sweep doesn't: its rows run 20–60 min each under a 3 h ctest `TIMEOUT`, so with `-j5` the run can pass 7,200 s; its command (`tests/sweep/CMakeLists.txt`) is
```bash
TC_TIMEOUT=14400 tools/tc env SPYRO_SWEEP=1 ctest --test-dir build/linux32 -L sweep -j5 --output-on-failure
```
An outer limit around a `tools/tc` (a `perl -e 'alarm shift; exec @ARGV' N`) should be longer than its `TC_TIMEOUT`, so the inner one, which also stops the container, ends it first. `tools/pc/tc` and `tools/ps4/tc` have neither limit yet.

**Mutant tests.** A mutant is a build (or a run) with one deliberate error that its check must catch. Each one is registered with `spyro_mutant_test(NAME REGEX)` (`tests/CMakeLists.txt`), which sets ctest's `PASS_REGULAR_EXPRESSION`: the test passes only if its output matches REGEX, whatever the exit code. Don't use `WILL_FAIL`: it passes on any failure, including a binary that never ran, so the check can't fail (#163's `gte_native_mutant3`). To add one:

```cmake
add_test(NAME foo_mutant COMMAND test_foo_mutant)
spyro_mutant_test(foo_mutant "  FIELD: want [0-9A-F]+ got [0-9A-F]+\n.*test_foo: FAILED")
```

- Call it after `add_test`: it sets a property of a test that must already exist.
- REGEX names this mutant's own error (the mutated field, the mutant's number, the decision's tag), then the line the check prints with its verdict (`test_gte_native: FAILED`, `(D117, mutant 2)`), so a crash or a different failure doesn't pass. `\n` in the CMake string is a newline and `.*` spans lines, so REGEX may cover several lines of output.
- No `;` in REGEX (CMake would split it into a list), and CMake's quoting doubles backslashes: `\\(D111\\)` matches `(D111)`.
- See it pass for the right reason with `tools/tc ctest --test-dir build/linux32 -R '^foo_mutant$' -V` (the output must show the error), and see it fail when the error can't show: after `chmod -x` on its binary, qemu refuses it and the test fails.
- The 11 in the tree are examples: `gte_native_mutant`, `gte_native_mutant2`, `gte_native_mutant3`, `libgte_mutant1` and `libgte_mutant2` (`tests/gte/CMakeLists.txt`), `walk_synth_mutant1` and `walk_synth_mutant2` (`tests/walk/CMakeLists.txt`), and `fill_mutant`, `lean_mutant`, `spu_native_mutant` and `vcount_mutant`, one each in their folders.

**Run time.** A full `ctest` (29 tests) took about 29 minutes in #163. The three `gte_native` mutants took 200–300 s each: like `gte_native`, each runs a million random register states per opcode under qemu-i386 before it prints its verdict. Run it in the background with its output in a log, and read the log when it ends:

```bash
tools/tc ctest --test-dir build/linux32 --output-on-failure > logs/runN-ctest.txt 2>&1 &
```

For quick runs while working, `-E mutant` leaves out every mutant (all their names contain `mutant`) and `-R REGEX` picks tests. A change to a check, or to what it checks, still needs the full run, mutants included.

**A stale view.** The mount can also give ninja an old view of the tree: #163's worker saw "no work to do" right after an `rm` of a build output. If a build should have done something and says it didn't, look at the file from inside the container (`tools/tc ls -l PATH`) and build again. Don't take "no work to do" as proof that an output is current.

## The Vita's memory model on the host (D97)

`-DSPYRO_ARENA_AT=0x8F000000` (any 16 MB-aligned address above 2 GB other than 0x80000000) builds the host with the Vita's moved arena (D25): the data labels through pointers, the three aliases of PS1 RAM in translated code, and `MIPS_ARENA_TAG` with another top byte. Keep it in its own build folder:

```bash
tools/tc cmake -S . -B build/linux32-moved -G Ninja -DSPYRO_HOST=linux32 -DCMAKE_TOOLCHAIN_FILE=cmake/linux32.toolchain.cmake -DSPYRO_ARENA_AT=0x8F000000
tools/tc cmake --build build/linux32-moved
BIN=build/linux32-moved/src/platform/linux32/spyro tools/host_checks.sh PREFIX
```

Its runs must give the default build's traces, shots, audio and memory cards byte for byte. Logs differ only by the `arena at 0x8f000000` line. The aliases' regions (0x80000000 and the arena's address with bit 31 cleared) are mapped `PROT_NONE`, so nothing else can be placed where the aliases point. `--replay` needs the default build, with RAM at 0x80000000. A state saved by one configuration is refused by the other: the default build said "STATE 1 IS FROM ANOTHER BUILD" to the moved build's state (`logs/s4-state-cross`). The build ID is checked before the arena base. This is the host side of stage 4's checks (`docs/native-plan.md`).

## Native memory (D100, D106)

`-DSPYRO_NATIVE_MEM=ON` builds the native configuration: no mips2c units, the data labels as ordinary globals (one section laid out as PS1 RAM from 0x8006BBE0 to main_BSS_END), the game's memory one block from the heap (overlay space, main_BSS_END to the top of RAM, behind the rest of main_BSS_END's page), and the scratchpad its own array:

```bash
tools/tc cmake -S . -B build/linux32-native -G Ninja -DSPYRO_HOST=linux32 -DCMAKE_TOOLCHAIN_FILE=cmake/linux32.toolchain.cmake -DSPYRO_NATIVE_MEM=ON
tools/tc cmake --build build/linux32-native
BIN=build/linux32-native/src/platform/linux32/spyro tools/host_checks.sh PREFIX
```

Its runs must give the default build's files byte for byte. `-DSPYRO_ARENA_AT=0x52F81000` (any page) puts the block at that address instead of the heap's. `--poke`, `--peek` and pad-script `poke:` still take PS1 addresses, in the labels or overlay space. `--replay` and `--fast-render 0` need the default build. Native save states are format 2 (D106).

`-DSPYRO_MEM_AUDIT=ON` (on the default build) lists, at exit, every site that decoded a packed address (an OT link, a frame pointer, a subdivision header) outside overlay space, with the PS1 addresses it found: the things the native block would have to hold. Over the host checks it finds only the OT terminator, 0x8006BBE0 (D106).

## linux64: the PS4's data model on the host (D173, D174)

`-DSPYRO_HOST=linux64` builds the same headless host (`src/platform/linux32`) for x86-64 with clang 19, the low-image model of `docs/ps4-plan.md` (P1): the decomp's pointer fields and pointer labels are `P32` (`__ptr32 __uptr`, `src/compat/p32.h`, forced into every unit), so the game's memory keeps its PS1 layout; the arena (`arena.c`) and the game thread's stack (`low_image.c`) are `.bss` arrays of a static, non-PIE executable at 0x400000, all below 2 GB. Native memory is on (and required). The binary runs under `qemu-x86_64` (the host image's `qemu-user`); `tools/host_checks.sh` sees an x86-64 binary and runs it so:

```bash
tools/tc cmake -S . -B build/linux64 -G Ninja -DSPYRO_HOST=linux64 -DCMAKE_TOOLCHAIN_FILE=cmake/linux64.toolchain.cmake
tools/tc cmake --build build/linux64 --target spyro
tools/tc qemu-x86_64 build/linux64/src/platform/linux32/spyro --disc disc/files --frames 2600 --shot-every 60 --shot-dir logs/runN-x
BIN=build/linux64/src/platform/linux32/spyro tools/host_checks.sh PREFIX
```

Its runs must give linux32 native-mem's traces, shots, audio and memory cards byte for byte. At start-up it refuses to run if the image, the arena or the game stack is above 2 GB (`SPYRO_LOW_IMAGE_REPORT=1` prints where they are). Nothing of the host's may be below 4 GB, so a host pointer that reaches a `P32` field or a `u32` crashes instead of aliasing: a constructor reserves every free page below 4 GB, and `malloc` and its family are `low_image.c`'s, one `mmap` per block (static glibc's own heap starts after the image, low, before any constructor runs).

What the 64-bit text needs, and the checks for it:

- `patches/spyro-1-ptr32/0001` is generated, never edited: `python3 tools/ps4/p32_patch.py build/<dir>/patched/spyro-1 --out patches/spyro-1-ptr32/0001-p32-pointer-fields.patch`, run on a tree patched with every folder before it (`--list` prints each change). It marks pointer fields, pointer labels and the decomp's `T **`, turns PsyQ's 32-bit `long`/`u_long` data into `int`/`u_int`, and writes the address-initialised tables as `P32_INIT` (clang 19 crashes on a `__ptr32` static initializer). It never adds a line before the end of a file, so the 32-bit builds' code doesn't move. `0002` is by hand (`PATCH_POINTER`'s cast).
- The overlays' 13 function pointers (`overlay_pointers.h`) are linux64's own 8-byte globals (`src/game/p32_fnptrs.c`; their PS1 slots renamed by `data2s.py --host-label`): a call through a `__ptr32` function pointer miscompiles.
- `python3 tools/ps4/p32_lint.py tools/layout/psx.map src/game src/platform build/linux64/patched/spyro-1`: every pointer declared at file scope with a PS1 label's name has `P32` (0 found).
- `tools/ps4/layout64.py`: every struct in both builds' DWARF has the same size and member offsets, but the host's own, listed with a reason in `tools/ps4/layout64_host_only.txt`:
  `tools/tc sh -c 'i686-linux-gnu-readelf --debug-dump=info build/linux32-native/src/platform/linux32/spyro > build/layout64/l32n.txt; x86_64-linux-gnu-readelf --debug-dump=info build/linux64/src/platform/linux32/spyro > build/layout64/l64.txt'`, then `python3 tools/ps4/layout64.py build/layout64/l32n.txt build/layout64/l64.txt --host-only tools/ps4/layout64_host_only.txt`.
- `tools/tc python3 tools/ps4/cast_audit.py build/linux64` (configured with `-DCMAKE_EXPORT_COMPILE_COMMANDS=ON`) lists every pointer/integer cast, to read: exact for the game's addresses, wrong only for the host's.
- clang 19 bugs to keep away from: a call through a `__ptr32` function pointer (wrong code or a crash), a `?:` mixing a `P32` and a normal pointer (it hangs: compiles run under `timeout 300`), a `P32` static initializer with an address (a crash).

## linuxa64: the offset model on ARM64 (D250, D262)

`-DSPYRO_HOST=linuxa64` builds the same headless host for aarch64 Linux with clang 19, natively in the arm64 host image: no qemu, so its checks run in about a minute. ARM64 has no `__ptr32`, so it uses the offset model of `src/compat/p32.h`: every P32 slot is a 32-bit offset from `lp64_p32_base` (spyro's old name `spyro_p32_base` maps to it), the image's start. The image is static and non-PIE at 0x2_0123_0000, above 4 GB and not 4 GB-aligned, as macOS arm64 places it, so a pointer cut to 32 bits instead of encoded points at nothing (the low 4 GB is reserved, as on linux64).

```bash
tools/tc cmake -S . -B build/linuxa64 -G Ninja -DSPYRO_HOST=linuxa64 -DCMAKE_TOOLCHAIN_FILE=cmake/linuxa64.toolchain.cmake
tools/tc cmake --build build/linuxa64 --target spyro
BIN=build/linuxa64/src/platform/linux32/spyro tools/host_checks.sh PREFIX
```

Its runs must give linux32 native-mem's traces, shots, audio and memory cards byte for byte. `-DSPYRO_P32_CHECK=ON` is the checking build: an encode of a host pointer (above 4 GB, outside the image) stops with its file and line. The checks of the model are Encore's (`third_party/encore/lp64/tools`, D279; run in the host image, `tools/tc python3 ...`, with spyro's paths as arguments):
- `p32_offset_check.py build/linux64 --define SPYRO_P32_OFFSET=1 --overlay-preprocess 'port_overlays\.py preprocess .*? -- (.*?\.c)(?:\s|$)'`: every slot use through an accessor (D258);
- `p32_decl_check.py BUILD` with the same `--overlay-preprocess`: a variable or function declared as a slot or pointer in one unit and otherwise in another;
- `p32_narrow_check.py BUILD [--raw]`: 64→32-bit narrowings of values that can be addresses, and slots read as raw words (D265, D267);
- `p32_offset_rewrite.py build/linux64 --decomp build/linux64/patched/spyro-1 --patch-dir patches/spyro-1-p32off --header p32.h --overlay-preprocess ...` routes slot uses through the accessors (O2), and with `--casts` on an offset-model build (`--host-side src/platform/linux32/low_image.c --host-side src/platform/common/arena.c`) finds the pointer/32-bit casts missed. New code that turns a pointer into a 32-bit integer, or back, writes `P32_ENC(p)` / `P32_DEC(i)` on the cast's operand (`(u32)P32_ENC(p)`, `(T *)P32_DEC(i)`).

## macos: the same host on the Mac itself (D250 O4, D265)

`-DSPYRO_HOST=macos` builds linuxa64's headless host as a Mach-O program for arm64 macOS with Apple's clang, on the Mac directly (no Docker, no qemu). Its image is a PIE the kernel slides above `__PAGEZERO`'s 4 GB; the P32 base is its Mach-O header (`__mh_execute_header`), and `src/platform/common/p32_image.c` (Encore's `lp64_p32_image`, D279) checks the image and stores the data image's offsets at start. The system's malloc stays: `__PAGEZERO` already keeps the low 4 GB empty. `--prof-draw` logs nothing there (ld64 has no `--wrap`).

```bash
cmake -S . -B build/macos -G Ninja -DSPYRO_HOST=macos -DCMAKE_TOOLCHAIN_FILE=cmake/macos.toolchain.cmake \
    -DPython3_EXECUTABLE=/usr/bin/python3   # a Python with PyYAML (the system's has it)
cmake --build build/macos --target spyro
BIN=build/macos/src/platform/linux32/spyro tools/host_checks.sh PREFIX   # runs on the Mac, not in tools/tc
```

Its runs must give linux32 native-mem's files byte for byte, as linuxa64's do. `-DSPYRO_P32_CHECK=ON` is the checking build here too.

The software renderer's pictures don't use the vertex cache's answers, so `tools/host_checks.sh` also runs the attract demo with the cache (`PREFIX-vcache`, D below) and keeps its counters in `vcache.txt`. linux64, linuxa64 and macos give the same file; linux32's x87 floats differ in four lines (the `vcache cost` and `vcache records` figures, `repeats`, and `resolved`'s first count), so compare an offset-model build's against linux64's, or against linux32's but for those (D267: the offset model's `HAND_CX` handed the cache the primitive pointer's offset, and only the counters showed it). `tools/ps4/p32_narrow_check.py BUILD --raw` lists the 32-bit words read through a cast pointer (`*(u32 *)p`) and widened to 64 bits, where a P32 slot's word wants `P32_DEC`.

## Draw distance (D49)

Optional, off by default (`docs/presentation.md` "Draw distance"):
- `--draw-distance X`: the world's detail and the mobys drawn X times further (1.5, 2, up to 4 as the menu's MAX since #261; any X is taken), picture only. Past 2× the limiter goes only after a draw a 60 Hz budget measured (`--tick60` in play with `--lod-budget` not 0); elsewhere it stops at 2×, and `--lod-guards-only` draws every draw at X (`docs/presentation.md` "Past 2×").
- `--fast-render 0|3`: `3`, the default since D127 (the Vita's since D124), the hand-written renderers as readable C: no GTE data registers or commands, no PS1 scratchpad, spill area or hand stack (`src/game/render_hand.h`, D124); `0` (the arena build) the renderers as translated from the asm and PsyCross's GTE decoder. The register-file builds of `1` (D72) and `2` (D80, with `--ngte-fx`, D98) went in D127, with `--render-poison` (D124's audit of them) and `--gte-audit`. `--fast-render-check` (the arena build) runs each call of a hand-written renderer, or of a unit function written by hand, after its mips2c unit from the same state and compares them: RAM but the scratchpad, spill area and stack, the control registers but FLAG (the B1 functions: everything); with `--render-ctx-check` too the hand C's call is the presenter check, so one run does both. Without `--vcache` it must stay at 0 differences. With `--vcache` the environment's near pieces differ on purpose since #399 (`SplitLast` keeps the ones the wobble fix draws on the screen, the unit drops them as the asm does): 68 of 2,858 calls in level 25 up to vblank 7200 (`tools/oracle/pads/walk_level.txt`, 1x), and no other function. A larger number there is something else. `--particle-sweep` (with the check, D95) gives the live particles the types 4 to 7, which no run reaches. The oracle replay runs each renderer call against its mips2c unit first (`rendershadow` lines, `SPYRO_REPLAY_RENDERSHADOW=0` turns it off), and `SPYRO_SHADOW=render` does the same over a whole run. `tools/native_draw_ab.sh` takes the modes `frc`, `frc0`, `plain` and `all3` (the per-call, presenter and walk checks in one run). `tools/fast_render_ab.sh PREFIX` runs scenarios with `--fast-render 0` and `3` and compares every file; each run gets its own card folder (`--save`, D169), gems and lod fail (the script exits 1) unless both runs' traces end with the script's 4 gems, and `EXTRA_B` goes to the second run of each pair (`EXTRA_B=--fast-render-check`). `--prof-draw` logs each part's CPU time at exit (relative only under qemu), one `prof draw:` line per part (update, env, mobys, spyro, fx, particles, sky): `prof draw: env T ms in N calls; K KB of primitives`. The KB are the bytes the primitive pointer (`D_800757B0`) moved across the part's wrapped calls (since #200), so a part's cost per KB can be read off; the HUD's mobys, drawn from the buffer's top, aren't counted. `sky` is the whole sky, counted once (D181): `func_80050BD0` with the main draw it calls, plus `func_8004EBA8` when it is called on its own. Then `prof draw: renderers T ms` (the parts but the update) and `prof draw: (sky main T ms in N calls, part of sky)`, the main sky draw's own time from either caller, already inside `sky`. The Vita's `draw N:` and `draw kb N:` lines give the same split per vblank (`docs/vita-testing.md`). A `-DSPYRO_M2C_PROF=ON` build counts every translated instruction's executions; `tools/mips2c/prof_report.py` ranks them. `--native-draw`: the hand renderers' primitives go to the OT walk as native draw lists (`src/game/native_draw.h`, decisions D82); `--native-draw-check` runs each of their calls both ways and puts both packet streams through PsyCross's own walk, which must give the same vertices and splits ("native draw check" lines at exit; a call whose RAM differs names the first differing arena offset and the primitives' range). With `--vcache` this check and `--walk-check` also count differences of their own: PsyCross's walk reads copies of the packets, so the vertex cache can't tell which renderer made them and leaves out its rules for one renderer. On levels 43 and 44 `--walk-check` counts 492 packets, and 22,970 with `VC_GRID_CORNER=1`; told each packet's own address it counts 14 and 0 (#386). So compare with the same run without your change. Since D86 the hottest sites build the records from values and skip the primitives' stores; since D91 a record is the primitive's own words, which the walk converts. The host's default stays `native_draw` 0 (the Vita's is 1 since D91), so the scripts' runs are unchanged. `--nd-ab`: `native_draw` 0 and 1 in turn by blocks of 8 lists (the Vita's `nd_ab=1` timing run). `tools/native_draw_ab.sh PREFIX [SCENARIO...]` runs scenarios without it and with the check, from one binary, and compares every file; each run gets its own card folder (`--save`), and `ND_ARGS` goes to the second run of each pair. `--nd-direct` (D99, with `--native-draw` or `--native-draw-parse`): the walk leaves its triangles in the Vita GL's lean form (`src/platform/common/psx_lean.h`); the software rasterizer doesn't read what changes, so every file is the same. `--nd-direct-check` parses every packet the walk parses itself both ways from the same state and compares ("native draw direct check" lines at exit; what stays is the direct way's with `--nd-direct`); not with `--vcache` or the other two checks. `MODE=dir` (`native_draw=1`) and `MODE=dir2` (`native_draw=2`) of `tools/native_draw_ab.sh` run them against the plain run. `--gpu-clear` (D111): `ClearImage`'s rect filled row by row (`src/platform/common/psx_fill.h`, the Vita's `gpu_clear=1`), the same pixels; `tests/fill` compares the fill with the plain loop (`tests/fill/arm_check.sh`: with the Vita's compiler, NEON, under qemu-arm).
- `--lod-stats N`: a `lod N:` line every N vblanks: the scale reached, primitive-buffer use (average, peak, of what size), back-offs as `N back-offs (B for the budget, of them H held at 1x)` (B: those the 60 Hz budget alone caused, at any scale; H: those of the B at 1× already, where the budget held the longer distance back; before #200 B counted only draws above 1×; D199, `docs/presentation.md` "The `lod` line"), extra mobys per draw, the near-sector list's peak, the moby record peak, the largest single sector and what is drawn after the world (the hard bound's margin), and how often a bound stopped a loop. Also with the option off (baseline numbers).
- `--lod-guards-only` (tests): no limiter and no reset at a new level, so only the hard bounds keep the buffer.
- `--lod-no-fog-rule` (tests): the longer distance also in a fog level, as before #334. The fog rule (`src/game/lod.c` `fog_scan`): a level whose far colours pull its vertices into one colour (Beast Makers, Misty Bog, Jacques) keeps every draw at 1×, and the `lod` line then ends with `fog level (P% pulled) N draws, M beyond 1x`. `tests/lod` `lod_fog` checks Misty Bog at `--draw-distance 2`, `lod_fog_mutant` takes this switch.
- `--lod-budget KB`: with `--tick60`, in play, the limiter also keeps each draw under KB of primitives (default 48, `LOD_BUDGET_60`; D175). `0` turns the budget off: only the buffer's limits, as before #180 (the Vita's `dd_budget=0`). It changes nothing at 1× or at 30 Hz.

## Widescreen and 60 fps (D30)

Optional, off by default (`docs/presentation.md`):
- `--widescreen`: 16:9, with the logic kept at the 4:3 frustum.
- `--interp`: an extra in-between frame per tick, so 60 fps. `--interp-camera` blends the camera only.
- `--widescreen` draws once in 16:9 (the wider view reaches the logic) except in attract demos, which keep the exact 4:3 logic. `--widescreen-exact`: the exact two-draw form always. `--widescreen-logic`: one draw always (diagnostic: the demos desync).
- Any of these turns on `--out960`, which writes 960×544 pictures (shots and `--serve`).
- `--present-stats` logs per-tick costs at exit. (`--present-dirty` and stage 7a's audits, `--present-audit` and `--present-reads`, D104, measured D30's pass and went with it: D129.)
- The presenter (stages 7e-7g, D125, D126, D128, D129): the game's draw code built a second time over a snapshot (`src/game/pres/`, `cmake/presenter.cmake`) draws the in-between frame (`--interp`) in every gamestate and the attract demos' 16:9 frame (`--widescreen`); D30's pass over the game's memory did until D129, and `--interp-mode 2` chose the presenter before that. `--pres-check` (since D129): each tick the presenter also draws from the snapshot unblended, and its list is compared with the logic draw's record for record ("pres check" lines at exit, by gamestate); every file is the same as without it, with or without `--interp`. `--pres-check-thread` records the presenter's list on a thread beside the logic draw, `--pres-check-late` after it (D128). `--pres-write-check` copies the game's memory around each presenter frame and logs any byte it changed ("pres write check" lines, `src/platform/linux32/pres_watch.c`, D128). `--pres-audit` counts the snapshot's words that point into the moby array or the particle space ("pres audit" lines). `--pres-particles-full` (tests, D136) makes every free slot of the snapshot's particle copy a hole, as when all 256 slots are in use, so the presenter's walk ends at the copied end word past the space. `tools/pres_check_ab.sh PREFIX [SCENARIO...]` runs a reference (`I_BIN=` another binary, e.g. one from before D129 for D30's frames) and a run with the check (`MODE=chk`, `EXTRA=` more options; `ND=1` with `--native-draw`); scenarios include `pause` (the pause menu and inventory, 16:9), `die` (a respawn, a dragon rescue, a game over) and `flight` (Sunny Flight's results). The presenter isn't built with the moved arena (`-DSPYRO_ARENA_AT`, D97): there is no in-between frame there, and the attract demos are 4:3.
- `--vcache` (the wobble fix, D39): at exit the `vcache` lines as on the Vita (`docs/vita-testing.md`). On the `vcache derived:` line, the vertices left with no entry are split (#211) into `missed N (top: <ctx> n, ...)`, a 3D renderer's vertices the cache should have placed, by renderer (its hand C's name), `exempt E` and `unmarked U` (frames no renderer marked). Exempt vertices are ones nothing should place: screen space on purpose (outside every renderer, or a portal's face), or "no projection" (`VCX_NO_PROJ`, D218, D220): a point the PS1 draws from a projection the GTE couldn't give because it's behind the eye (a glow's rim, a moby shadow's corner, a world split point with an end behind the eye), and since D257 a world polygon's other vertices with no entry when it has such a corner. The wobble fix is done where `missed` is 0. The bracket names only the three biggest classes, and `missed` is the sum of all of them. The lines that follow, `vcache cut fraction:` (D213; its `fa_*` fallbacks D248), `vcache own points:`, `vcache world:`, `vcache world no projection:` (D257), `vcache world own:`, `vcache overflow:`, `vcache Spyro and shadows own:` and `vcache order past the log:` (D253), count the fix's later steps field by field; they're described in `docs/vita-testing.md`. The host's figures for the newest (2x, 16:9):
  - **Own points of particles (D251).** The own-point step also takes ParticlesDraw's screen-facing quads (`VCX_PARTICLES`): a quad names its centre (`VCD_SELF`) under its first corner's key, and its corners hand over with `VCD_OWN`. `own_found` counts the vertices found that way: S 133 → 143, Si 264 → 284, S60 215 → 223, so ParticlesDraw's missed went to 0 (S 10, Si 20, S60 8 before). From D251 to D253 `own_nosrc` also counted the particle quads drawn in frames whose order log was full (`nlog` 8,192): S 28 → 618 (590: 118 centres and 472 corners), Si 74 → 1,214. Since D253 those are named past the log, and `own_nosrc` counts only namings with no usable source: S 0, Si 0, P, Pi, Pf, Pfi and O60 0, and 16 each on S60 and T (quads whose centre's own point is dead: two quads with one corner-0 pixel; the hand-overs find those polygons).
  - **Order past the log (D253).** `ord_x`: projections of a frame whose order log was full, placed past it in a per-table `Xlog` store (84 KB, malloc'd the first time that table's log fills) for the own points' names only (since #378 for every moved corner too). S 9,991, Si 19,896, 0 on every other route; only the 2x Stone Hill routes fill the log, and Vita3K never does. `ord_lost` (no place: `Xlog` full or no memory) is 0 everywhere. It took S's and Si's last 6 EnvDraw missed to 0.
  - **World no projection (D257).** `np_poly`: an EnvDraw polygon's other vertices with no entry, exempt (`VCX_NO_PROJ`) because the polygon has a corner with no projection (`hk_noproj`, or an own point with none), so it's drawn affine at its keys. It counts vertices. T: `np_poly` 2, "no projection" 832 → 834, missed 2 → 0; 0 on S. With it, `missed` is 0 on every gameplay host route.
  - **Moby sprites (D259).** `moby sprites` on the `vcache hooked:` line: the corners of `moby_hand.c` `DrawSprite`'s screen-facing squares (MobyDraw's and SpecDraw's POLY_FT4s, the attract demo explosion's sparks), handed over as offsets from the centre's projection (`VCD_MOBY_SPRITE`, the lowest priority, as `VCD_PARTICLES`) and used only where #197 wouldn't take the polygon. The own-point step also takes MobyDraw and SpecDraw quads (centre `VCD_SELF`, corners `VCD_OWN`), and particle quads and sprites anchor their own points on all four corners' keys mixed (`VCD_QUAD_ANCHOR`), which fixed the last 3 ParticlesDraw (two quads of different sizes under one first-corner key). D and D60: `moby sprites` 2,276, `own_found` 552 → 784, `own_nosrc` 68 → 72 (sprite centres failing the key check; all found), missed 2,511 (MobyDraw 2,508, ParticlesDraw 3) → 0. `moby sprites` is 0 on every gameplay route, where nothing else changed (FNV per polygon identical). With it, `missed` is 0 on every host route, the demo routes included.
  - **Host routes.** The wobble issues work from these, with the per-polygon FNV pairs (D168) for the same-answers check:
    - S, P and Pf (`tools/oracle/pads/route_stone_s.txt`, `route_portal_p.txt` and `route_portal_pf.txt`): 16,500 frames, at 30 Hz and with `--interp` (Si, Pi, Pfi).
    - T (`route_toasty.txt`, D226): Toasty at `--tick60 --interp`, 10,000 frames.
    - H (`route_dark_hollow.txt`, #302): the new game, `--tour 12` to Dark Hollow, then its start, hedges and the first dragon's talk at the owner's settings (`--tick60 --interp --widescreen --draw-distance 4`), and since #311 on to the pad's fairy: the talk ends at 11,021, Spyro is put back in front of the pedestal and the fairy's cutscene (gamestate 11) starts at 11,166; 11,400 frames. With `--vcache-every 300` the window with the talk's end (11,100) had 713 vertices left ambiguous as "an invalid projection near" (D292); 349 after D296, and since D299 35 with area plus 314 counted apart on polygons of one point (Spyro's model behind the eye), the owner's worst window (776, the talk's end and the fairy, `logs/hw-owner-90c3bd2-1724` at 8,100); the fairy's own window has 0. Its Vita3K twin is the autopilot's `dark-hollow` route (`tools/vita/hw-routes/dark-hollow.pad`: the menu's LEVEL WARP in place of `--tour`, route H's lines at absolute vblanks and its pokes as `poke=` config lines; the same figures in its window at 10,800).
    - The pads' headers give the commands.
  - **`--vcache-every N`** (#302): every N vblanks, the vcache lines of the window since the last, as the Vita's report prints them every 300 (`psx_vcache_stats_take`: the `vcache derived:`, `vcache resolved:`, ... lines, then a `vcache V window:` line with the counts of the Vita's `vita vcache V clamps:` line). Only with `--vcache`; the exit lines stay the whole run's. A hardware log's windows can then be set beside a host route's.
    - D and D60 (D259): the attract demos, with no pad (the title screen left alone runs them): D is `--frames 7000 --draw-distance 2 --interp --vcache --widescreen`, D60 adds `--tick60` and runs 6,600 frames. They are the host's side of Vita3K `demo60` (and the attract demo in `toasty60`'s boot, `o-toasty.pad`), whose explosion sparks (vblanks 4,988–5,012) and particle quads (5,456) gave the 2,511 missed that #243 took to 0 (`runtime/autopilot/reports/243-1.md`, logs in `runtime/autopilot/runs/vita/issue-243-A/host/`, whose `inner2.sh` has the exact command lines).
  - **`VC_OVERFLOW=0`** (D229): records whose 32-slot probe runs out make no overflow entry, as before #221. The `vcache overflow:` line then says `ov=0`.
  - **`VC_GRID_CORNER=0`** and **`VC_SKY_CUT=0`** turn off two rules of the wobble fix that are on by default since #401, here as in every build players get (on the Vita, the PC and the PS4 they are `grid_corner=0` and `sky_cut=0` in `config.txt`). The default stands in one place, `src/platform/common/vcache.c`, and a value set always wins. With `--vcache` the log says at the start what each one is (`wobble fix: grid_corner=1 (...), sky_cut=1 (...)`). `--walk-check` and `--native-draw-check` turn both off and log it: their reference walks copies of the packets, and both rules know a polygon by its address (#394). So those two checks don't cover the rules; `test_vcache_full`, `test_vcache_sky` and `tests/sky_cut` do.
  - **`VC_GRID_CORNER`** (#386): a corner of the ground that the game moved on the screen is drawn at its own point, not at a model's on the same pixel. The `vcache grid corners:` lines count them.
  - **`VC_SKY_CUT`** (#381): the sky seen through a portal is drawn with the corners its clipper worked out (`src/platform/common/psx_sky_cut.h`), not with what lies on their pixels. The primitives stay the same; only where the wobble fix draws them changes, so it needs `--vcache` here and `persp` or `subpixel` in the PC app. The `vcache sky cut:` lines count the portals, the corners made by a cut and the triangles answered (the logic draw's, then the in-between frames').
- `tools/side_by_side.py OUT.png A.png B.png … [--cols N] [--scale F] [--crop X,Y,W,H]` puts shots next to each other.

## Playing it yourself (D22)

```bash
TC_PORT=8642 tools/tc build/linux32/src/platform/linux32/spyro --disc disc/files --serve 8642 --save save
```

Then open http://localhost:8642/ . Keys: arrows (D-pad), X (cross), Z (square), C (circle), S (triangle), Enter (start), Backspace (select), Q/E (L1/R1), 1/3 (L2/R2). A gamepad works too (browser Gamepad API). Click "Sound on" for audio. Stop it with Ctrl-C, or `docker stop` on the container.

## Finding and reaching things in a level

`--moby-dump` writes the level's mobys (index, class, position, state, facing `rot_z`), Spyro's position, the gem count, the special surface types, the portals (`# portal` lines: centre and level) and every loaded model's animations (`# model CLASS anims N:` then each one's frames and step a tick, D155): `mobys-V.tsv` next to every shot, and `DIR/now.tsv` at every `--step` stop. `tools/steer.py DIR X Y` steers Spyro there in a step session (UP, plus LEFT or RIGHT toward the target; `--jump` jumps when he stops moving, over curbs); other jumps go through `tools/step.sh` directly, and `tools/step.sh DIR poke:ADDR=VALUE` writes RAM at the stop (putting Spyro somewhere). The session's `DIR/pad.txt` replays it. `tools/anchor_pad.py TRACE PAD --from V --to V` turns that absolute script, with the session's `--trace`, into state-anchored lines that replay on both the host and the emulator (`tools/oracle/pads/route_*.txt`, docs/whole-game-host.md "Portals, exits and the balloonist").

## Oracle: PCSX-Redux (D8)

The original game runs in PCSX-Redux, out of process, driven by Lua scripts in `tools/oracle/`. The emulator is the official macOS Arm build in the gitignored `tools/oracle/bin/` (version and hashes in `docs/decisions.md` D8). It runs at real time, about a minute per 3,600 vblanks, and boots the BIOS first: its title starts 1,520 vblanks after the host's.

```bash
# Sample translated functions and trace the game state through the attract demos
D=logs/runN-oracle; mkdir -p $D
python3 tools/oracle/funcs.py build/linux32/gen/mips2c/m2c_index.c > $D/funcs.txt
ORACLE_OUT=$D ORACLE_FUNCS=$D/funcs.txt ORACLE_TRACE=$D/trace.tsv ORACLE_SAMPLES=4 \
  ORACLE_GAP=150 ORACLE_FROM=1100 ORACLE_TO=14500 tools/oracle/run.sh tools/oracle/capture.lua
# Replay the samples through the host's translated C and compare
tools/oracle/replay.sh $D
# Compare an attract demo tick by tick with a host --trace
python3 tools/oracle/trace_diff.py HOST/trace.tsv $D/trace.tsv --key tick --where gamestate=0,level=11
```

- `capture.lua` also takes `ORACLE_TOUR` entries `credits`, `levels`, `lives`, `end2`, `end3` (decisions D31), `ORACLE_PAD_AFTER`, `ORACLE_LABELS` (count hits on computed-jump labels inside completed samples, `labels.txt`), `ORACLE_WATCH=ADDR:LEN` (log game stores into a RAM range) and `ORACLE_SAMPLE_TIMEOUT`; `$ORACLE_FUNCS` lines may end in `n=K` (sample budget) and `gs=G` (only in that gamestate, for overlay code); `anysp` ends a sample at the first return to its `$ra` even if `$sp` differs (hand-written asm that uses `$sp` as data, `func_8004F7E8`).
- `capture.lua` (environment variables): `ORACLE_FUNCS`/`ORACLE_SAMPLES`/`ORACLE_GAP`/`ORACLE_FROM` sample function calls; `ORACLE_TRACE` writes the same TSV as the host's `--trace`; `ORACLE_SHOTS`/`ORACLE_SHOT_EVERY` save the display (`tools/oracle/shot2png.py`) and VRAM; `ORACLE_PAD` drives pad 1, with absolute lines shifted by `ORACLE_PAD_SHIFT` and gameplay lines anchored to the game state (`@gs=0,level=10 +71 up`). Scripts are in `tools/oracle/pads/`. `ORACLE_TOUR=11,12,...` (with `ORACLE_TOUR_STAY`) then warps from level to level with the game's level-warp cheat, and `ORACLE_PER_LEVEL=1` makes `ORACLE_SAMPLES` a per-level budget (`ORACLE_PER_STATE=1`: per level and gamestate).
- `spyro --replay DIR [--only NAME] [--ignore FILE] [--fnmap FILE] [--disc DIR]` loads each sample's entry state into the arena, the GTE and (host build only) all the registers of the call, calls the function's translated C and compares v0/v1, RAM, scratchpad and GTE registers. `--fnmap` (`tools/oracle/fnmap.py`, built by `replay.sh`) turns PS1 function pointers in the emulator's RAM into the host's functions. `SPYRO_REPLAY_NOFORK=1` runs samples in process, for gdb (`handle SIGALRM stop print` to catch one that hangs); `SPYRO_REPLAY_TIMEOUT` (default 60 s) reports a sample that never returns as a crash; `SPYRO_REPLAY_DUMP=FILE` writes the host's RAM after the call. `--disc` lets samples that read the CD (the credits overlay) do so. Function and scratchpad pointers in the emulator's RAM are rewritten only below the loaded overlay's end (`TERM` lines of the fnmap): above it is level data, where a word can equal such a pointer by chance. `tools/oracle/ignore_ranges.txt` lists, with reasons, the RAM that isn't a function output (the asm spill area, state written by interrupt handlers, libcd's DMA'd sectors) and the functions whose return registers are dead.
- Reaching a function's other paths: a line of `ORACLE_FUNCS` can take options after the name. `n=N` and `gap=G` override the sample count and spacing. `key=ADDR:SIZE` gives each value of that RAM word its own budget (`80078AD0:4`, Spyro's state, samples every state that occurs); several `key=` budget each combination. `if=ADDR:SIZE!=V` (or `=V`) samples only calls where the condition holds (`80078760:1!=0`, the flame on); several `if=` must all hold. During level-tour stays, `ORACLE_TOUR_PAD` plays a pad pattern on repeat (`tools/oracle/pads/tour_moves.txt`: run, flame, charge, jump, glide, look, camera buttons). `ORACLE_TOUR_POKE=ADDR=VALUE,...` writes words 60 vblanks into each stay (`80078768=300` starts a fairy kiss). The command for `logs/run10-handcov` is in its `cmd.txt`. The tour can stall in a flight level, so put those last. Flight-level stays are capped at 60 vblanks unless `ORACLE_FLIGHT_STAY` raises it; `tools/oracle/pads/flight_moves.txt` keeps Spyro flying there (loops, turn-arounds); one flight level per capture is the reliable way (`logs/run8-fly*/cmd.sh`).
- `tools/oracle/sample_fields.py --func NAME DIR... SYMBOL[+OFF][:SIZE]...` prints game fields at each sample's entry, to see which paths the samples cover.
- Differential sweeps, for paths no capture reaches (decisions D33): `SPYRO_REPLAY_SWEEP=ADDR=LIST` (e.g. `80078AD0=0-44`) replays each sample of a hand-written function once per value, with its mips2c unit as the reference: that needs a build configured with `-DSPYRO_M2C_REF=ON` (`build/linux32-ref`), which links the units as `<name>_gen`. `SPYRO_REPLAY_POKE=ADDR=VALUE,...` sets other words first (`80078C7C=@80075828` copies `g_LevelMobys` into `m_mobyInUseBySpyro`). `SPYRO_REPLAY_SWEEP_REG=REG=LIST` sweeps an entry register instead (`a0=0-44`: `func_8003EA68`'s new state), with POKE as above. Pass them through `tools/tc env ...` (unset, not empty, when unused); the suites on that build: `tools/oracle/sweep_pete.sh CAPTURE OUTDIR [BUILDDIR]` (`func_80043FE4`, `func_80047B60`; `SETS="base fly disp"`), `tools/oracle/sweep_camera.sh CAPTURE OUTDIR [BUILDDIR]`, `tools/oracle/sweep_state.sh OUTDIR` (`func_8003EA68`, `func_8003FE40`, over `logs/caps/`; totals by `tools/oracle/sweep_totals.py OUTDIR`) and `tools/oracle/sweep_transition.py CAPTURE OUTDIR` (`func_80041670`). `tools/oracle/sweep_all.sh` runs them all.
- The hand-written collision (`src/game/collision_hand.c`, decisions D83) keeps nothing in the scratchpad or the GTE, so on a build with the units linked (`build/linux32-ref`) the replay runs a shadow: every collision call also runs its mips2c unit, RAM and the result must agree (`colshadow` lines and a FAIL otherwise), and the unit's scratchpad and GTE are left behind so samples still compare whole (`SPYRO_REPLAY_COLSHADOW=0` turns it off). `SPYRO_COL_FUZZ=N` adds N jittered variants of each call, half aimed at a nearby moby's collision model. `tools/oracle/replay_all.sh OUTDIR [BUILDDIR]` replays every set in `logs/caps`; `tools/oracle/col_fuzz.sh OUTDIR [N]` fuzzes every collision sample. The same holds for `math.s` and `42CC4.s` (`math_hand.c`, `42CC4_hand.c`, decisions D87): `mathshadow` lines compare each math call's result, output and the GTE's rotation and translation (`SPYRO_REPLAY_MATHSHADOW=0` turns it off), and `mobyshadow` lines each 42CC4 call's RAM, result and GTE control registers (`SPYRO_REPLAY_MOBYSHADOW=0`); a sample's `shadow N` counts all three. `SPYRO_MATH_FUZZ=N` runs N rounds of every math entry with random arguments at each sample's first math call; `SPYRO_MOBY_FUZZ=N` N variants of each shadowed `MobyUpdateShadow`, `func_800529E4`, `MobyGetAnimatedVertex` and `func_80052F38` call. Outside the replay, `SPYRO_SHADOW=col,math,mobys,gs` (any of them) runs those shadows over a whole host run on the same build, every call, and prints `shadow: col N, math N, mobys N, gs N mismatches` at exit; `gs` is the gamestates 8 and 11 update (`gamestates_hand.c`), whose unit runs in a forked child (`gsshadow` lines), since they act outside RAM too. `hand` is decisions D94's: the cyclorama set-up, the moby lists, the particle slots, the images, `func_8003BFC0` and the credits overlay (`src/game/hand_shadow.{h,c}`, `handshadow` lines; on by default in the replay, `SPYRO_REPLAY_HANDSHADOW=0` turns it off). Those that act outside RAM (`func_800522C0`, the cyclorama set-up, the credits) run their unit in a forked child. At exit it lists the calls compared per function. `SPYRO_HAND_ONLY=NAME,...` limits it to some functions, `SPYRO_SHADOW_SHOW=N` prints N differing words per call (default 8), and `SPYRO_HAND_FUZZ=N` runs N random variants of each shadowed call first.
- A/B against the generated C: configure another build directory with `-DSPYRO_M2C_FUNCS=all` (or a list of function names) and replay with its binary and its own `fnmap.txt` (`logs/run11-ab`).
- Each run gets fresh memory cards (`$ORACLE_OUT/home`): what's on the card changes the title menu.
- Breakpoint handles must stay referenced from a global: PCSX-Redux removes a breakpoint when Lua collects its handle.

## Checks

- `tools/layoutcheck.sh`: decomp struct layouts, mipsel + PsyQ vs i686 + PsyCross (must report 0 mismatches).
- `tools/check_no_assets.sh`: no game data in git. The pre-commit hook runs it through a wrapper (text in the script's header comment), not a symlink.
- After changing anything in `patches/`, the next build reconfigures and rebuilds everything that uses the patched copy.

**The wobble fix, picture by picture (#378).** Before a change of `src/platform/common/vcache.c` is merged, run by hand:

```bash
tools/vcache_check.sh develop       # or: ... develop all, for the 35 levels at 4x and 2x (over an hour)
```

It builds three hosts, plays the same walk on each, and compares every picture: the base (`develop`), the working tree (both `VC_CHECK=1`, which writes each polygon's answers), and a reference, the working tree with `VC_CHECK=2`, whose table has room for every key and every projection. It fails (exit 1) on any picture that is worse than the base's by one of three measures: the visible pixels whose texture is 4 pixels or more off (over 100 more of them), the polygons that are 4 pixels or more farther off, whatever hides them (over 100 pixels of them), or an edge torn open: two polygons that share it draw one of its ends a pixel or more apart, though they meet in the base's picture and in the reference. The script's header gives the reasons for the limits. A reference that runs out of room stops its run, and the check fails with exit 2.

- Default walks: level 51 at 4x (its table fills, up to 2,109 keys in a picture have no entry), and levels 62 and 52 at 2x (the overflow and the full order log). Two and a half to five minutes on an M-series Mac with the builds made (`NEW_BIN`, `STRICT_BIN` and a base given as a binary), three builds more without.
- It catches #378's first version (`93018fa4`) and the mutants 43 to 47 of `test_vcache_full` where a walk reaches them (`NEW_ENV=VC_CHECK_MUTANT=45`). Run the three walks together: 51 at 4x catches all of 43 to 47, 62 and 52 at 2x only 44. Mutant 48 (level 51 at 4x) only the edges catch.
- It isn't a ctest: it needs the disc's files, a second source tree (the base's) and three builds of the whole host, and under `qemu-i386` a walk takes many times longer. `test_vcache_full` is the part ctest runs.
- Every run has `VC_GRID_CORNER=1 VC_SKY_CUT=1`, named by the script, also a base from before #401, whose default was 0. `BASE_ENV`, `NEW_ENV` and `STRICT_ENV` can set something else.
- `STRICT_ENV="VC_GRID_CORNER=0"` plays each walk a fourth time, as a second reference beside the first (#386). Use it for a change of where a corner is looked for: where a corner of the ground that the game moved on the screen lies on a model's pixel, this reference has the model's point. A picture then fails only when it is worse against both (`FAILS` in the list; `WORSE` alone is against one of them), and `LEVEL-SCALE-judge.txt` lists the polygons that went farther from one of them. Neither reference knows the right place there; the terrain's GPU stage does (`terrain_gpu=1` works its corners out without the cache).
- The last figures of each line count the torn edges that are really shared (the same depths at both ends in both polygons): two different points on one pixel make an "edge" by its keys alone.
- It removes nothing: each call makes a new folder under `build/vcache-check` (or `OUT`) and prints its path. Delete old ones by hand.

## Milestone runs

- `logs/run1-final3`: boot → title → Start → create save → New Game / Load Game, cursor moved by the pad script.
- `logs/run1-demo4`: no input for 12000 vblanks. The attract demos play two levels.
- M2 (Artisans, all on the PS1-layout build):
  - `logs/run4-layout`: boot → New Game → intro cutscene → Artisans; the title intro canyon now renders.
  - `logs/run3-step1` (step session; `flame.png`, `charge.png`, `glide.png` are from before the D23 fix), `logs/run3-replay/exp2/shot-6569.png` (the same glide after it).
  - `logs/run2-artisans2`: pause menu and options, Nestor freed (dragon cutscene).
  - `logs/run6-inventory`: pause → inventory ("ARTISANS Home 0/100 0/4").
  - `logs/run6-fairy2`, `logs/run6-fairy3`: the save fairy on Nestor's pad, "GAME SAVED", `save/card0/BASCUS-94228SPYRO`.
  - `logs/run6-load`: the title lists the saved slot (Artisans, 1 dragon).
  - `logs/run7-load` (step session; replay with its `pad.txt` and a copy of `logs/run6-fairy3/save`): Load Game → slot 1 → Artisans with 1 dragon, Nestor freed, the fairy at his pad.
  - `logs/run6-respawn`, `logs/run6-gameover2`: z poked below 1024 → respawn (lives 4→3) or, with 0 lives, game over.
  - `logs/run4-demo`: attract demos with `trace.tsv` (Stone Hill 5 gems, Doctor Shemp 45).
  - `logs/run5-audio/audio.wav`: 120 s of title, intro and Artisans audio.
  - `logs/run9-gems/steer` (step session steered by `tools/steer.py`; `logs/run9-gems/replay_pad.txt` replays it in `logs/run9-gems/replay`): over the ledge to the waterfall pool, onto the stone platform, four red gems collected (`gems.png`, trace gems 0 → 4). The gems script, from that replay pad, is tracked as `tools/oracle/pads/gems.txt` (the `gems`, `vc` and `lod` scenarios of `tools/native_draw_ab.sh`); older logs and docs name its earlier, untracked copy `logs/pads/gems.txt`.
  - Supercharge isn't part of Artisans: its special surfaces are types 0 and 6 (portals) only, no type 4 (`logs/run9-gems/dump2/mobys-6400.tsv`, `src/special_surfaces.c`).
- Oracle (PCSX-Redux, `logs/run8-oracle`, emulator version in `EMULATOR.txt`):
  - `cap3`: function samples through boot, title and both attract demos; `replay.txt` 329/329 match.
  - `cap5-fairy`: new game, Nestor freed, the save fairy (`tools/oracle/pads/artisans_fairy.txt`); `replay.txt` 261/261 match.
  - `cap3/trace.tsv` vs `demo-host/trace.tsv`: both attract demos identical tick for tick.
  - `intro`, `intro-host`: title intro screenshots, emulator and host.
  - `wizard6`: Wizard Peak via the level-warp cheat; MobyRotateToAngle's 5th argument (`docs/upstream-notes.md`).
  - `cap6-tour`: level tour (`ORACLE_TOUR`, the level-warp cheat) through 30 levels, pete and camera functions; `replay.txt` 358/358 match.
- Hand-written pete and camera C (decisions D33):
  - `logs/run10-handcov`: targeted samples for the hand C (one budget per Spyro state, per camera state and per hidden-tick count; the flame sampled only while on; pad pattern and fairy kiss poke in the tour stays; levels 10-15); `replay.txt` 292/292 match.
  - `logs/run10-demo-host`: host `--trace` of both attract demos with the hand C; identical to `run8-oracle/cap3/trace.tsv` tick for tick (Stone Hill 866, Doctor Shemp 768).
  - `logs/run11-sweep`: `func_80043FE4` hand C against its mips2c unit on the run10-handcov samples (`tools/oracle/sweep_pete.sh`): every state, and the state-dependent cases; 8,547 runs, all match except state 26 with no moby in use (translation log).
  - `logs/run11-ab`: the `SPYRO_M2C_FUNCS=all` build replaying cap3, cap5-fairy, cap6-tour and run10-handcov: 1,240/1,240 match.

- Hand-written C, round 2 (every pete and camera function; `docs/translation-log.md`):
  - `logs/run1-handcov2`, `logs/run3-handcov3`, `logs/run4-handcov4`: samples of the round's functions with a budget per Spyro state, from the warp tour with the pad pattern (levels 10-14, 20, then 21-54 and 60). A stay of 1000 vblanks stalls the tour: the pattern keeps Spyro dying, which restarts the stay. `ORACLE_TOUR_STAY=400` with `ORACLE_TOUR_POKE=...,8007582C=99` gets through.
  - `logs/run5-activecam`: the camera functions with the active camera (`D_80075914` = 2 poked in each stay), a budget per camera state (`g_Camera` is 0x80076DD0, so `m_State` is at 0x80076E28).
  - `logs/hc2-*`: each function's own branch (captures of flight levels, demo traces, A/B builds, sweeps).
  - `logs/run6-replay-all.txt`: every capture replayed on the merged binary, 7,155 PASS and 0 FAIL. `logs/run8-sweeps`: every sweep suite on the merged REF build.
  - `logs/run2-base-*` vs `logs/run7-hand-*` (`tools/host_checks.sh PREFIX`, `BIN=` for a binary): the attract demos, the whole-game tour and routes A/B, on a build before this round and on the final one. Traces, screenshots and saves are byte-identical.

- Whole game (`docs/whole-game-host.md`): `logs/run14-oracle-tour` and `logs/run21-host-whole`, the same tour on both sides; per-level table, screenshot pairs and replay results there.

## Oracle, M1 runner (PCSX-Redux, D24)

A second runner for the same emulator build, from M1, with GTE vectors and per-function snapshots for `tests/gte` and `tests/m2c_diff`. The M2 runner (function replay, demo traces, pad scripts) is "Oracle: PCSX-Redux (D8)" above.

`tools/oracle/redux OUTDIR [ORACLE_VAR=value …]` runs the original game headless and writes into OUTDIR. On first use it fetches the pinned build into `.tools/` and checks its SHA-1 (decision D24). The variables are documented at the top of `tools/oracle/oracle.lua`.

- **VRAM dumps:**
  ```bash
  tools/oracle/redux logs/oracle-x ORACLE_END=2800 ORACLE_SHOTS=2400,2700
  ```
  Then convert them with `tools/oracle/raw2png.py logs/oracle-x --rect 0,0,512,240`.
- **GTE vectors for `tests/gte`:**
  ```bash
  tools/oracle/gte_sites.py disc/files/SCUS_942.28 logs/gte/sites.txt
  ```
  Then run `tools/oracle/redux logs/gte ORACLE_END=9000 ORACLE_GTE=$PWD/logs/gte/sites.txt` (about 4 min).
- **Function snapshots for `tests/m2c_diff`:**
  ```bash
  tools/oracle/redux logs/m2c-math ORACLE_END=9000 ORACLE_TRACE_MAX=20 ORACLE_TRACE=$(tools/oracle/asm_entries.py third_party/spyro-1/asm/math.s --trace) ORACLE_GLOBALS=80076DD0:110,800785A8:30
  ```
- **Vblank numbering:** the oracle counts from reset, and the game's main loop starts about 1,400 vblanks in. The host's vblank 0 is the game's `main`, so the host is about 1,380 vblanks ahead (the Insomniac sign is at host ~420, oracle ~1800).
- **Without vectors:** `tests/gte` and `tests/m2c_diff` read their vectors from `logs/gte` and `logs/m2c-math`. They are skipped when those are missing, because the vectors hold game RAM and stay out of git.
