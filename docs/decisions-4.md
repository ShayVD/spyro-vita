# Decisions, part 4

Decisions from D286 on; D1–D102 are in [decisions.md](decisions.md), D103–D161 in [decisions-2.md](decisions-2.md), D162–D285 in [decisions-3.md](decisions-3.md). Record each decision with its date, what was chosen, and why.

### D286. The Vita reads its pad and touch panels through Encore's platform interface (#284, #251 step 3, 2026-12-16)

- **Why:** #251 (owner, 2026-11-26) moves the Vita build onto Encore's platform interface one area per PR, in the PC's order (D247); input is step 3.
- **Chosen:**
  - `src/platform/vita/pad.c` calls `enc_input_poll` once a poll (each vblank and each menu picture), then `enc_pad_read(0)` and `enc_touch_read` for both panels. SDL2's game controller and the direct `vpk_touch_read` calls are gone from it; `vpk_tap_poll` still judges taps.
  - The front-touch tap is the port's `ENC_BTN_MENU`; a backend's own `ENC_BTN_MENU` press counts as one (Encore's Vita backend sets none today). With gpu=0 the pad starts the interface itself (`enc_start`), since `video.c` starts it only for gpu=1 (#307 moves the start into `main.c`).
  - **Same stick bytes as before:** SDL2 2.32.8's Vita joystick passed each byte through a smoothstep curve and held back changes within 409 of the first value until the stick moved once. Encore's sticks are linear, which would change 249 of 256 bytes, so `pad.c` rebuilds SDL's curve and axis start from Encore's raw bytes (`curve_init`, `sdl_axis`). Linear sticks are an owner question (#309; the curve is kept meanwhile).
  - **Gap G17:** Encore's Vita backend reads `sceCtrlPeekBufferPositive(0)` and leaves L2/R2/L3/R3 and the analog `l2`/`r2` at 0. `pad.c`'s `gap_ext` takes them from `sceCtrlPeekBufferPositive2` (port 1, then 0) as SDL did, so a PS TV DualShock keeps them. The Encore fix (`enc_vita.c` reading `Positive2`, no API change) is #308.
- **Checked:** Vita build clean; against develop, 3 of 400 stripped objects differ (`pad.c`, and build stamps in `main.c` and `savestate.c`); `.text` +582 B, `.rodata` +192 B, `.bss` +1 KB. Vita3K, 8 routes against `base-e603aaa`: 685 shots identical (`shots_cmp` 0/0/0), toasty60's menu test passes. A tap pad (centre tap, second tap, hold, edge tap) gives the same menu sequence and shots on develop and the branch. Host ctest 45/45; `noassets` passes. Runs in `runtime/autopilot/runs/vita/issue-284-1/`.
- **Not checked:** SELECT+START in a run (pad scripts are ORed in after `vita_menu_filter`; the path is unchanged by reading); real sticks, real touch and a PS TV on hardware. `enc_input_poll` now runs on the game thread while video runs on the render thread, against Encore's one-thread rule; harmless today (suspend handling only touches atomics and an unread event queue).
- **Also:** Vita3K's SDL audio backend crashed every run on this Mac (CoreAudio -66681, then an access to 0x0), old VPKs too; the loop's Vita3K runs now use a config with `audio-backend: Cubeb` (`V3K_CONFIG` in `runtime/autopilot/env.sh`).

### D287. The Vita starts Encore's platform interface once, in `main.c`, and the boot panels read the pad through it (#307, #251, 2026-12-16)

- **Why:** D277 planned one start in `main.c`. After D286, `video.c` started the interface for gpu=1 and `pad.c` for gpu=0, and `panel_wait` (the boot panels: no shader compiler, no disc) still read SDL's game controller.
- **Chosen:**
  - `main.c`'s `enc_start()` calls `enc_platform_init` once on the main thread, right after `SDL_Init` and before the boot panels, the pad and the video, with either renderer; Encore's `vpk_log_*` hooks move there with it. `pad.c`'s `enc_start` and `video.c`'s `enc_up` are gone; gpu=1 checks `enc_platform_info()` and fails as before if the start failed. With gpu=0 a failed start leaves no pad, and the panels wait as they did with no controller.
  - `panel_wait` polls `enc_input_poll` + `enc_pad_read(0)` once a vblank for X, O or Start (`ENC_BTN_SOUTH | ENC_BTN_EAST | ENC_BTN_START`); a button held from the start still doesn't count, and `frames>0` still times out.
  - `SDL_Init` no longer takes `SDL_INIT_GAMECONTROLLER`: SDL is now only gpu=0's video and, for mixer below 3, audio (#314 drops that too).
  - SDL's Vita joystick used to set `sceCtrlSetSamplingModeExt` (wide analog), which G17's `sceCtrlPeekBufferPositive2` (`gap_ext`, D286) reads, so `vita_pad_init` now sets it itself. Encore's G17 fix (#308) should set the Ext mode too; then this line goes with `gap_ext`.
- **Checked:** Vita build clean. Gate: host tests 1,843 s ok, `noassets` ok. Vita3K, 8 routes against `base-e603aaa`: 685 shots identical (`shots_cmp` 0/0/0); toasty60's menu test passes. gpu=0 title against develop: 5 shots identical. The no-disc panel with `frames=120`, gpu=0 and gpu=1: times out the same on develop and the branch. Runs in `runtime/autopilot/runs/vita/issue-307-1/`.
- **Not checked:** a real press through a boot panel (pad scripts load after the panels); a PS TV's L3/R3/L2/R2 on hardware.

### D288. The Vita's sound goes through Encore's held-level ring for every mixer; `enc_audio_*` waits for gap G18 (#285, #251 step 4, 2026-12-16)

- **Why:** #251 moves the Vita onto Encore's platform interface one area per PR (D247); sound is step 4. The kb pattern `audio-held-level-for-vblank-paced-mixer` sets the shape: a mixer paced by the vblank feeds a held-level ring, and the consumer corrects the device's rate.
- **Chosen:**
  - `src/platform/vita/audio.c` pushes each vblank's frames into Encore's `EncAudioRing` in held-level mode (`rate_control` 1, D88's settings written out as an `EncAudioRingConfig` from `psx_audio_ring.h`'s constants), fed out by Encore's `vpk_audio_out` (BGM port, 512-frame grains, priority 0x68, core 1). This now covers every mixer: mixer=0-2's SDL2 audio queue (a plain queue, cleared past about 150 ms) is gone.
  - The push never waits. A push that doesn't fit is counted and dropped (`; N pushes didn't fit (M frames)` on the `audio N:` line), and `mixer.c` reports the ring for every mixer.
  - **Gap G18:** Encore's Vita backend runs `enc_audio_push` into a plain ring (`rate_control` 0, 8192 frames), the pattern's anti-pattern for a vblank-paced mixer (it runs dry about 45 s after the last load), and `EncAudioConfig` can neither ask for the held level nor read the ring's counts. So the ring and the port are called directly until Encore adds the smallest fix (`EncAudioConfig.paced` and `enc_audio_stats()`), #313.
  - **G9** needs no interface call on the Vita: the held-level ring drops the oldest frames above its max back to prime after a stall, and loading a save state clears it (`vita_audio_clear`).
- **Checked:** against develop 2 of 400 stripped objects differ (`audio.c`, `mixer.c`), `.text` −202 B. Gate: host tests 1,067 s ok, `noassets` ok. Vita3K, 8 routes against `base-e603aaa`: 685 shots identical (`shots_cmp` 0/0/0). The 2,700-vblank title WAV is byte-identical (`28e90498…`, 7,938,044 bytes) for the linux32 host, develop's VPK, and the branch with mixer=3 and mixer=1. `tools/mixer_ab.sh` demo 26/26 (WAV `5c3949b6…`, as in D84) and gems 20/20 identical. Host ctest's `audio_ring`: 0 underruns in 10 simulated minutes at 59.94 Hz. Runs in `runtime/autopilot/runs/vita/issue-285-1/`.
- **Not checked:** underruns over minutes on a device, and mixer=0-2 on hardware. In Vita3K with Cubeb the output thread stalls after 3 grains on develop too, so the ring fills and pushes are lost (the new counter shows it). That needs a hardware run (#315, the owner's yes). Encore's rule that queued audio is dropped at RESUME isn't applied to this ring yet; #288 wires the events.
- **Left:** `SDL_INIT_AUDIO` and SDL-audio comments in `main.c`/`vita.h` (#314). Done by #314 (2026-12-16): `SDL_Init(g_vita_gpu ? 0 : SDL_INIT_VIDEO)`, SDL is now only gpu=0's video; the `main.c`/`vita.h` audio and pad comments describe Encore's ring and pad. Gate: host tests 2,945 s ok, 8 Vita3K routes 685/685 identical to `base-e603aaa`, title WAV `28e90498…` with mixer=3 and mixer=1.

### D289. The wobble fix places a vertex with a clamped point among several near ones: a 4-pixel box's centre, else the one near point whose depth fits (#302, 2026-12-16)

- **Why:** #302 (the owner, PR #301's build 90c3bd2 on the Vita, WOBBLE FIX on, PAL, `widescreen=1 interp=4 draw_distance=400`): "mostly looks better but I still did see a few textures out of place". The owner's log has hundreds to thousands of vertices a window left ambiguous as "a clamped point among several" in Dark Hollow (5,022 at the dragon). `vcache.c` drew those polygons affine at whole pixels (#192: "no place can be told"), next to perspective-correct neighbours, so their textures didn't line up. No host route reached Dark Hollow.
- **Chosen:**
  - **Route H** (`tools/oracle/pads/route_dark_hollow.txt`): Dark Hollow from its start along the hedges to the dragon talk, and a host option `--vcache-every N` that prints the Vita's vcache window lines every N vblanks (`docs/host-build.md`). At `--tick60 --interp --widescreen --draw-distance 4 --vcache` it reproduces the owner's kind of counts (1,650, 743, 182, 3,198, 498 a window).
  - **`res_several`** (`vcache.c`, where `resolve` returned `RW_CLAMP_SEV`): (1) **box rule:** if every place the key has in the frame (its whole chain) lies within `VC_CLBOX` = 4 px, the vertex is drawn at the box's centre, the same place for every polygon that takes the rule (no cracks), at most 2 px from its own point instead of tens of pixels at the saturated key; its depths are the near ones and `choose` picks among them. (2) **depth rule:** otherwise, if exactly one near point has depths under 4x of each found vertex's candidates, the vertex is drawn at that point (its oldest projection, as in #192) with that point's depths only. (3) Otherwise it stays `RW_CLAMP_SEV`. In #229's world-own path only the box rule runs. A log line counts both rules (`vcache clamped among several: …`).
  - **The box size** is a trade-off measured on the debug data: 1 px covers ~13% of events, 2 px 32%, 4 px 64% (chosen), 8 px 75%.
- **Checked:** route H, whole run: clamped among several 6,273 → 2,990 (box 3,204, depth 63); left ambiguous 6,471 → 3,192; "depths 4x apart" unchanged. Same answers (the kit's `same_answers_pairs.py`) on S, Si, P, Pf, T, D, D60 and H: no polygon handled before changed (newly handled S 739, Si 1,494, H 1,288). Gate: host tests 2,978 s ok, `noassets` ok. Vita3K, 8 routes against `base-e603aaa`: 685 shots identical; counters no worse (owner60 `vc.invalid` 86.5 → 60.7, `vc.clamped` 55.2 → 42.5 a frame; `vc.div`/`probe`/`lines` also move because the baseline predates D281). Runs in `runtime/autopilot/runs/vita/issue-302-1/`.
- **Left** (filed): far mobys whose saturated points spread wider than 4 px and the dragon's close-ups (SX clamped at -1024, every near point at one depth) need the renderers to name each vertex's projection (#310, `moby_hand.c`, `pete_render_hand.c`; kb `ps1-wobble-fix-name-screen-points-by-projection`); route H to the fairy and a Vita3K twin (#311); polygons found whole with depths 4x apart, drawn affine (#312). Not checked on the Vita: the owner's eye on Dark Hollow.

### D290. Hardware session 10 on develop 210da0c: D289 halves the clamped points in Artisans on the Vita at no cost; D286-D288 boot, read the pad and play sound with no audio gaps (2026-12-16)

- **Why:** the owner's yes in the coordinator's conversation, "yes, run the Vita checks on develop's build", for #302/D289 (wobble fix at the owner's settings), #284/#307 (input and start-up) and #285 (audio). Results in `runtime/hw-210da0c/RESULTS.md`; scripts `runtime/autopilot/hw-session10.sh`, `hw-session10b.sh`; logs `logs/hw-hw10a1`, `hw10a2`, `hw10t`, `hw10k`, `hw10h`.
- **Found:**
  - **Artisans** (pause-ws pad, ap20-art keys: 16:9, interp=4, wobble fix, draw distance 400, virtual vblanks), against ap24a1 (bb41e76, the same route and keys): vertices left as a clamped point among several 971 → 471 (the box rule placed 451), left ambiguous 1,000 → 512, polygons found whole 99.796 → 99.800%. Its two runs gave identical counts. Vblanks 6,600-7,800: game thread 12.33 → 11.70 ms, busy 77.0 → 75.5%, 0 late in both.
  - **Dark Hollow** at the owner's settings (the K route's menu test ends there): standing at the start for 3,500 vblanks, 0 clamped among several and 56 left ambiguous. The owner's 90c3bd2 log also had none at the start: its 9,239 came while walking the hedges, which no pad route reaches yet (#311).
  - **Start-up and pad** (title.cfg, the owner's PAL disc): Encore's interface came up once, `vita pad 0 (Encore's platform interface)`, the title screen at vblank 437, the run ended at frames=2700. The pad routes drove the game as before, and menu_test opened the menu twice.
  - **Audio** (the K route in real time, 18,000 vblanks, mixer=3): 0 pushes didn't fit and the queue never ran dry in 60 windows; grains of silence only in the first window (boot); the ring's low point never under 793 frames; the mixer took 0.26 ms a vblank.
  - Develop's eboot is left on the Vita, READBACK IDENTICAL (afafb8c5…); the owner's files were back after every run.
- **Not covered (the owner, by hand):** Dark Hollow along the hedges to the dragon and the fairy; SELECT+START (a pad script's buttons are ORed in after `vita_menu_filter`, so it can't test the combination); listening for crackle (#315).

### D291. The Vita's vblank timing goes through Encore's `enc_vblank_count` and `enc_vblank_wait` (#286, #251 step 5, 2026-12-16)

- **Why:** #251 moves the Vita onto Encore's platform interface one area per PR (D247); timing is step 5.
- **Chosen:**
  - `vblank.c`'s `vcount()` (D28's `psx_clock_due`) reads `enc_vblank_count()`: the display's counter widened by Encore's `vpk_vcount` (D90, kb `vita-vcount-16-bit-wraps`), less the vblanks spent suspended. `wait_display()` calls `enc_vblank_wait()`, `sceDisplayWaitVblankStart` at the backend's 60 Hz.
  - `vcount_test=N` and a failed `enc_platform_init` keep the local widening: Encore reads the counter itself, so the test can't move it, and Encore's widening is the same `vpk_vcount_widen` that `tests/vcount` covers.
  - The render thread's 16-bit view (`vita_display_vcount`, `vita_vblank_past_due`, D112) follows Encore's count through `s_vc_offset`, because `enc_vblank_count` updates backend state and isn't for a second thread. The game thread takes the offset again whenever the two disagree, which only happens after a suspend.
  - G11 and G12 don't arise on the Vita: the source opens at the display's 60 Hz, so the backend never paces on a clock of its own, and the display's wait can't be refused.
  - **Gap G19:** Encore's suspend skip only works if `enc_input_poll` runs before the first `enc_vblank_count` after a resume; spyro's `psx_clock_due` reads the count first, so the first VSync after a resume still clamps the gap to 8 catch-up vblanks, as before. Encore's fix: take the skip inside `enc_vblank_count`, and add a display count a render thread may read (#319).
- **Checked:** 2 of 402 stripped objects differ (`vblank.c` +128 B `.text`, `savestate.c`'s build stamp). Gate: host tests 1,183 s ok, `noassets` ok. Vita3K 8 routes 685/685 identical to `base-e603aaa` (these run `realtime=0`, which doesn't call `vcount()`). `REALTIME=1` title, demo60 and `vcount_test=1500` on base and branch: 57.6-59.8 vblanks/s, late counts inside the base runs' spread (demo60 base 2,367 and 2,410, branch 2,407), the wrap at 1,500 logged and passed. Runs in `runtime/autopilot/runs/vita/issue-286-1/`.
- **Not checked:** a suspend and resume, and a real 18-minute wrap through Encore's widening (hardware, #320).

### D292. Route H goes on to Dark Hollow's first fairy, with a Vita3K twin `dark-hollow` (#311, 2026-12-16)

- **Why:** #302's owner log (`logs/hw-owner-90c3bd2-1724`) has its worst Dark Hollow window at vblank 8,100 (885 left ambiguous, 776 "an invalid projection near"), and route H stopped before it.
- **Chosen:**
  - Route H (`tools/oracle/pads/route_dark_hollow.txt`) presses nothing through the first dragon's talk (it ends at +3,972 vblanks after Dark Hollow's first play vblank), puts Spyro back in front of the pedestal at +4,100 with three pokes, and stands; the pad's fairy (class 110, `moby_update.c`) starts its cutscene at +4,117. The route now runs to 11,400 frames.
  - Its Vita3K twin is the autopilot's `dark-hollow` route (`tools/vita/hw-routes/dark-hollow.pad`, `autopilot/config.json`) at the owner's settings. It reaches Dark Hollow through the options menu's LEVEL WARP (`menu_test=6500`) in place of `--tour`, plays route H's lines at 6,656+N, and takes route H's pokes as `poke=V:ADDR=VALUE` config lines, since the Vita pad parser has no `poke:` or anchors. It plays the same relative vblanks as the host route.
- **Found:** both reproduce the owner's worst window as 713 "invalid projection near" (host window 11,100: 772 / 713 / 43 / 11; Vita3K 10,800: 784 / 713 / 43 / 23). They come from the end of the dragon talk, as the camera swings back to Spyro; the fairy's own window has none. Follow-up: #318.
- **Checked:** host route H exit 0; Vita3K `dark-hollow` on develop 210da0c, two runs exit 0, `invalid_accesses=0`, 111 shots identical between them; gate: host tests 3,490 s ok, `noassets` ok. Runs in `runtime/autopilot/runs/vita/issue-311-1/`.
- **Baseline:** `base-e603aaa` has no `dark-hollow` route; `issue-311-1/dark-hollow` (develop 210da0c) is its first reference.
- **Also found:** `--moby-dump` segfaults during a dragon talk (#316); a guest crash under `tools/tc` could leave the Docker queue held (#317).

### D293. #271's draw-distance rule can be switched at run time: `dd_free=` and `--dd-free` (#295, 2026-12-16)

- **Why:** D272's rule (#271, `LodConfig.grow_free`) was on by default with no way to turn it off without a rebuild (`-DSPYRO_DD_FREE_DEFAULT=0`), so a hardware A/B of it needed two VPKs.
- **Chosen:** `dd_free=0|1` in the Vita config (`src/platform/vita/main.c` `read_config`) and `--dd-free 0|1` on the host (`src/platform/linux32/main.c`) set `g_lod.grow_free`. The default stays 1. The start-up log line says which. The host's lod line buffer (`src/platform/linux32/vblank.c`) goes from 400 to 640 bytes, as on the Vita's `picture.c`: host lod lines reach 463 characters, and the old buffer cut the `free` suffix.
- **Checked:**
  - Vita3K owner60, stone60, toasty60: `dd_free=0` gives the same lod lines and shots as a `-DSPYRO_DD_FREE_DEFAULT=0` build (no `free` suffix); `dd_free=1` the same as the default. On owner60, `dd_free=0` also matches base-20d3514 (before #271).
  - Gate: the default VPK's 8 routes are 685/685 identical to `base-e603aaa`; host tests 1,413 s ok; `noassets` ok.
  - Host O60, S60, T: the same pairs match. Host ctest 45/45, the transition sweep 5/5 (on the branch; develop had moved only in Vita-only files and docs since).
  - Runs in `runtime/autopilot/runs/vita/issue-295-1/`.
- **Note:** `base-20d3514` and `base-e603aaa` predate D283, so stone60's and toasty60's lod lines differ from them in both modes (D283's load rule), not from this change. Lod-line comparisons need a baseline from current develop.
- **Open:** the hardware A/B (`runs/vita/issue-295-1/hw/hw-session-295.sh`: `dd_free=1, 0, 0, 1` on the owner60 and o-toasty pads in real time) waits for the owner's yes (#323).

### D294. `tools/tc` bounds how long a command can hold the Docker queue (#317, 2026-12-16)

- **Why:** on 2026-12-16 a qemu guest segfault (#316) left its `docker run` client hung with no container, holding the machine-wide Docker queue (`~/.cache/spyro-vita/docker.lock`) for 2 h 20 min despite an outer `perl alarm`; every gate and worker waited, and #314's first gate timed out.
- **Chosen** (`tools/tc` only; both apply only when a command is given, not to a bare shell):
  - Inside the container the command runs as `exec timeout -k 10 -v ${TC_TIMEOUT:-7200} CMD` (`--foreground` on a tty; `TC_TIMEOUT=0` = no limit). A hung guest gets TERM, then KILL 10 s later, and exits 124 or 137; the container ends and the queue is freed. The exec chain, PID, signals and the command's own exit code are otherwise unchanged.
  - The container writes a heartbeat counter to `build/.tc/hb.*` every 5 s. Before the exec, `tools/tc` starts a watcher for the client's PID (which becomes run.sh, queue.py, then `docker run`; the watcher holds no lock fd). If the heartbeat stops for `TC_STALE` (default 120; 0 = off) of the watcher's own 1 s polls while the client still runs, it says why on stderr and sends TERM, then KILL 10 s later. Polls, not wall time, so a sleeping Mac doesn't trip it; no heartbeat at all (still queued) means no action. It removes the heartbeat file when the client exits.
  - Not in Encore's `tools/docker/queue.py`: it execs `docker run` with the flock fd, so releasing the lock when the container is gone would change the protocol other ports' vendored copies share.
- **Measured** (`runtime/autopilot/runs/vita/issue-317-1/`, through the real queue): a hung client whose container was killed was freed 31.8 s after (before: still holding at 94 s); a TERM-ignoring command with `TC_TIMEOUT=5` ended rc 137; a guest NULL write and `kill -SEGV` of qemu-i386 ended rc 139 with the queue free; no false stop on `sleep 45` with `TC_STALE=10`. Host ctest 45/45 under the watcher (worker 955 s, gate 999 s); `noassets` ok.
- **Follow-up:** the sweep runs longer than 7,200 s at `-j5`: its command needs `TC_TIMEOUT=14400` (or 0), and `docs/host-build.md` should describe the limits (#322). `tools/pc/tc` and `tools/ps4/tc` have neither limit.
- **Done in #322:** the sweep's command is `TC_TIMEOUT=14400 tools/tc env SPYRO_SWEEP=1 ctest ...` (`tests/sweep/CMakeLists.txt`, `docs/whole-game-host.md`), and `docs/host-build.md` "Time limits" describes both limits. Both variables are read on the Mac, so they go in front of `tools/tc`; `tools/tc env TC_TIMEOUT=...` sets it too late and applies no limit (checked: the prefix form exits 124 at 3 s, the `env` form runs to the end).

### D295. Encore's `targets/vita/runtime/log` is vendored at the existing pin, and the `vpk_log.h` stopgap is gone (#297, after #283, 2026-12-16)

- **Why:** #283 left a stopgap in `src/platform/vita/CMakeLists.txt` that wrote the `vpk_log.h` declarations into the build tree, because the log module wasn't vendored yet.
- **Chosen:** `third_party/encore/VENDORED` gains `path targets/vita/runtime/log` (19 paths), still at commit d265f963; only that path was added, though Encore's head had newer `lp64/tools` and `targets/vita/tools` (the pin moves in #308). `ENC_VITA_LOG` always points at the vendored folder. Only the header is used: `video.c` still defines `vpk_log_open`, `vpk_log_write` and `vpk_log_flush` into the game's log, and `vpk_log.c` isn't built.
- **How:** the pinned tree was exported with `git -C $KIT archive d265f963` into `runtime/`, and its own `tools/vendor.sh` copied from it. Because that folder lies inside spyro-vita's checkout, `vendor.sh`'s `git -C "$KIT"` calls ran against spyro-vita: it needed `--force` (which only skips the local-edits check) and recorded spyro-vita's HEAD as the commit, fixed by hand to d265f963. `vendor.sh --check` against the real Encore checkout then passed: all 19 paths match d265f963. Next time, export outside any git repo or use a separate clone (#324).
- **Checked:** `enc_vita.c.obj` identical to the stopgap build's (SHA-1 4a98bd3d); the eboot differs only by the build stamp and `git describe`. Gate: host tests 1,130 s ok, `noassets` ok, 8 Vita3K routes 685/685 identical to `base-e603aaa`. Runs in `runtime/autopilot/runs/vita/issue-297-1/`.

### D296. The wobble fix's renderers name each saturated projection (#310, #302, 2026-12-16)

- **Why:** after D289, the owner's Dark Hollow log and route H still had thousands of vertices left at "a clamped point among several": a projection that saturated the GTE (screen X or Y clamped) can't be told apart from its neighbours by its screen point alone.
- **Chosen:**
  - MobyDraw, SpecDraw and SpyroDraw (`src/game/moby_hand.c`, `src/game/pete_render_hand.c`) name each vertex whose RTPS saturated (GTE FLAG bits 24, 23, 18, 17, 14 or 13) by draw and vertex index; a moby record that named one names its other vertices too.
  - Each face drawn keeps its vertices at their names, under the face's keys mixed together (Spyro's with u/v) and each vertex's place in the primitive, in a store of the cache's own (`VCD_NAMED = VCD_WHO_N`, defined in each .c past `psx_vcache.h`'s list, so the header and every other store are unchanged).
  - `poly_full` (`src/platform/common/vcache.c`) uses the names only for a MobyDraw, SpecDraw or SpyroDraw polygon that nothing else found. Two names more than 0.5 px apart under one anchor are marked dead, not guessed.
  - The names live on the draw's stack (`SatState`: the moby seq from the record's address plus which draw, Spyro's from its first primitive's address), so save states are unaffected (`savestate_globals` failed while they were statics).
- **Measured, route H** (`--tick60 --interp --widescreen --draw-distance 4 --vcache --vcache-every 300`): a clamped point among several 2,990 → 264, left ambiguous 3,192 → 377, an invalid projection near 124 → 35; window 8,100 1,422 → 30, 9,000 811 → 222, 10,200 448 → 10. The 264 left: SpecDraw 222 (a far moby whose faces share the same keys, #325), MobyDraw 31, SpyroDraw 10 (depths 4x apart, #312), other 1. Owner60 `vc.misses` 0.996 → 0.629.
- **Checked:** same answers (D251) on S, Si, P, Pf, T, D, D60, H: 0 changed, newly handled S 481, Si 990, H 1,244. Gate: host tests 1,131 s ok, `noassets` ok, 8 Vita3K routes 685/685 identical to `base-e603aaa` (the routes rarely meet the case). Runs in `runtime/autopilot/runs/vita/issue-310-1/`.
- **Not checked:** the real Vita (the owner's Dark Hollow walk); #318 (the talk's end) can now measure what is left.

### D297. The Vita names its data folder and its save/ through Encore's `enc_path`; config, log, shots and shader cache stay at the data folder's top (gap G20) (#287, #251 step 6, 2026-12-17)

- **Why:** #251 moves the Vita onto Encore's platform interface one area per PR (D247); files and saves are step 6.
- **Chosen:**
  - `main.c` starts the interface right after `psx_arena_init()`, before the log and `config.txt` (it ran after `SDL_Init` before). `paths_init` takes `enc_path(ENC_DIR_DATA, "")` and `enc_path(ENC_DIR_SAVE, "")` once: `ux0:data/spyro` and `ux0:data/spyro/save`, the folders players already have; `enc_path` makes both, so the old `sceIoMkdir` calls are gone.
  - `vita_data_dir()` and `vita_save_dir()` give those folders to the default disc folder (`disc=` still overrides), `config.txt`, the log, shots, `audio.wav`, the shader cache and its stamp, the data-folder shader compiler, `disc-verified.txt`, the memory cards and the save states (`main.c`, `log.c`, `gpu_gl.c`, `audio.c`, `savestate_vita.c`). If the interface didn't start, the literal folders are used and made by hand, and that is logged.
  - `log.c` keeps the lines written before it opens (the backend's `encore-vita: spyro up`) in a 4 KB buffer and writes them first: one log (G14).
- **Gap G20:** players, the README and `tools/vita/hw.game` find `config.txt`, `spyro.log`, `shots/`, `shader_cache/` and `audio.wav` at the data folder's top, but Encore's Vita backend puts ENC_DIR_CONFIG, LOG and CACHE in `config/`, `log/` and `cache/`; so the port names those files inside ENC_DIR_DATA, which the interface calls read-only. Smallest addition: per-EncDir folder names in `EncPlatformConfig` (`""` = the root itself, NULL = the backend's) (#326). The backend still makes an empty `log/` at init.
- **Checked:** against develop, 5 of 402 stripped Vita objects differ (the five files). Gate: host tests 935 s ok, `noassets` ok, 8 Vita3K routes 685/685 identical to `base-e603aaa` (they read the extracted files from the default folder, now from `enc_path`); memory cards byte-identical. The disc image (bin+cue) and a made EBOOT.PBP read in place via `disc=`, on develop and the branch: same shots, same `save/disc-verified.txt`. Runs in `runtime/autopilot/runs/vita/issue-287-1/`.
- **Not checked:** a real Store PBP (PGD/LZRC), a first start with no data folder, hardware (#328). `vblank.c` and `menu.c` still use `VITA_DATA_DIR` (same folder; #327).

### D298. Encore's pin moves to c51130f (G17, G18, G19, API 4), and the Vita reads its pad only through Encore's backend (#308, 2026-12-17)

- **Why:** Encore #163 (G17), #164 (G18) and #165 (G19) are merged in ShayVD/encore main. G17 retires `pad.c`'s `gap_ext` (D286) and its `sceCtrlSetSamplingModeExt` line (D287). #313 and #319 follow on the new pin.
- **Chosen:**
  - `third_party/encore` is vendored at c51130f, all 19 paths, by that commit's own `tools/vendor.sh` run from a separate `git clone --shared`, so its git calls saw Encore (D295's lesson); `vendor.sh --check` passes. Besides G17-G19 in `targets/vita/encore` and `core` (API 2 → 4: `EncAudioConfig.paced`, `enc_audio_stats`, `enc_vblank_peek`; `enc_vblank_count` is the game thread's), the move brings `targets/pc/encore` to API 4, `lp64/tools` 0afcba0 and `targets/vita/tools` (`hw_run.sh` exits 4 "NOT ANSWERING").
  - No build change: `enc_vita.c`'s new headers sit beside it, and `enc_audio_ring_paced_config` is in `enc_audio_ring.c`, which `spyro_platform_common` already links. API 4 needs no change in `audio.c` or `vblank.c`.
  - `pad.c` reads L3/R3 as `ENC_BTN_L3`/`ENC_BTN_R3` and the triggers as `EncPad.l2`/`r2`, through the same SDL curve; no `sceCtrl*` import is left in it. **One difference:** a pad that sets the L2/R2 bit with an analog value of 0 now counts as L2/R2 (Encore's 255 rule), where SDL's axis ignored it; in Vita3K this makes the L2/R2 keys work.
- **Checked:** stripped Vita objects, develop → pin 4 of 402 differ (`enc_vita.c`, `enc_audio_ring.c`, `main.c`/`savestate.c` stamps), pin → `pad.c` 3 of 402 (`pad.c` .text −96 B, .bss −32 B, stamps); host linux32 2 of 451 (`enc_audio_ring.c.o`). Gate: host tests 1,026 s ok, `noassets` ok, 8 Vita3K routes 685/685 identical to `base-e603aaa`; `dark-hollow` 111/111 against `issue-311-1`. A Vita3K key script (`KEYS=`, the real sceCtrl path) gives the same masks on develop and the branch for every button and SELECT+START, except L2/R2 (none → 0100/0200). Runs in `runtime/autopilot/runs/vita/issue-308-1/`.
- **Not checked:** a handheld and a PS TV on hardware (`hw_pad_check.sh`, #328), including that a DualShock's L2/R2 are not reported as L1/R1.

### D299. The wobble fix counts a polygon of one point apart; the talk's-end "invalid projection near" is Spyro's model behind the eye (#318, 2026-12-17)

- **Why:** D292 found 713 vertices left at "an invalid projection near" at the end of Dark Hollow's first dragon talk (host window 11,100, Vita3K 10,800), the owner's worst window (776, `logs/hw-owner-90c3bd2-1724` at 8,100).
- **Found:** after D296, 349 are left on the host. 311 of them come in 11,025-11,039: just after the talk ends (11,021) the play camera is about 1,700 units from Spyro, pulling away and still facing away, and SpyroDraw draws his model behind the eye, so every vertex's RTPS saturates to (1023,1023). Each such polygon is one screen point, with no area on the PS1 or here; resolve has no found vertex to anchor on, walks the key's whole chain (about 270 projections a frame, 100-260 with SZ3 <= 0) and stops at the first invalid one.
- **Chosen:** `poly_full` (`vcache.c`) counts a polygon left ambiguous whose vertices all share one screen point (none at a clamped point's own place) as "on a polygon of one point", not under a reason; it stays in `miss_ambiguous`. The `vcache resolved:` line gains that count, and a windowed `vcache one point:` line splits it and "an invalid projection near" by renderer (SpyroDraw, SpyroShadow, DragonRing, MobyDraw, other). Counters only.
- **Checked:** route H, window 11,100: invalid projection near 349 → 35, one point 314; Vita3K `dark-hollow`, window 10,800: the same figures. Same answers on S, Si, P, Pf, T, D, D60, H: 0 changed, 0 newly handled. Gate: host tests 958 s ok, `noassets` ok, 8 Vita3K routes 685/685 identical to `base-e603aaa`, `dark-hollow` 111/111 against `issue-311-1`. Runs in `runtime/autopilot/runs/vita/issue-318-1/`.
- **Left:** 35 vertices with area (SpyroShadow 21, DragonRing 10, SpyroDraw 4), each with a vertex at a saturated key whose near projections include one behind the eye, drawn affine at their keys as the PS1 draws them (#329). Skipping the chain walk for a one-point polygon would save work but could change answers where resolve now succeeds; not done.

### D300. The Vita's sound goes through Encore's `enc_audio_push`, opened paced (G18); the backend owns the held-level ring and the output thread (#313, 2026-12-17)

- **Why:** D288 called Encore's ring and `vpk_audio_out` directly because `enc_audio_*` had no held level (gap G18). D298 vendored Encore c51130f with `EncAudioConfig.paced`, `enc_audio_ring_paced_config` and `enc_audio_stats`.
- **Chosen:**
  - `audio.c` opens `{44100, 2 channels, latency_ms 0, paced 1}`. At 44,100, `enc_audio_ring_paced_config` gives exactly D88's levels {16384, 1, 2304, 3840, 6615, 16384, 2.0}; the open checks them against `psx_audio_ring.h` and logs a line if they differ.
  - `psx_audio_out` writes the WAV first, then calls `enc_audio_push`, which never waits; the backend counts a push that doesn't fit.
  - The `audio N:` line keeps D288's format, read from `enc_audio_stats`; refused pushes replace the file's own lost count.
  - A loaded save state clears the queue by `enc_audio_close` and reopen, which clears the ring and keeps the port and thread.
  - **Differences:** the output thread is the backend's ("encore_audio", priority 0x40, any core, in place of 0x68 on core 1; both above the mixer's 0x70); mixer.c's CPU line has no audio-out column (`vita_audio_out_thread` returns 0, as `vita.h` allows); the backend drops queued audio at SUSPEND/RESUME (Encore's rule, open in D288); `audio.c` .bss 82,224 B → 84 B.
- **Checked:** stripped Vita objects 2 of 402 differ (`audio.c`, the `savestate.c` stamp). Gate: host tests 1,244 s ok, `noassets` ok, 8 Vita3K routes 685/685 identical to `base-e603aaa`, `dark-hollow` 111/111 against `issue-311-1`. The title WAV (`28e90498…`) and the realtime=0 K route WAV with music (18,000 vblanks, `777941b8…`) are byte-identical on develop and the branch. At REALTIME=1 the K route's WAV differs between any two runs, two develop runs included, from about vblank 450; the branch's audio counts sit within develop's run-to-run range, with 0 refused pushes. Runs in `runtime/autopilot/runs/vita/issue-313-1/`.
- **Not checked:** the owner's ear on hardware (`runs/vita/issue-313-1/hw_audio_listen.sh`, #328), including the output thread's new priority and core.
- **Gap G21** (#330): `EncAudioConfig` can't set the output thread's priority or core, the interface can't name the thread for CPU accounting, and there is no `enc_audio_drop()` to clear the queue without close and reopen.

### D301. The Vita's render thread reads its vblank count through Encore's `enc_vblank_peek` (#319, #321, 2026-12-17)

- **Why:** D291 kept `s_vc_offset` so the render thread could follow Encore's count, which the game thread re-took after a suspend, and left gap G19 (the first VSync after a resume clamped the whole gap to 8 catch-up vblanks). Encore c51130f (D298, API 4) takes the wake inside `enc_vblank_count` whatever the poll order, and adds `enc_vblank_peek` for other threads.
- **Chosen:**
  - `vblank.c`'s `vcount()` returns `enc_vblank_count()` unchanged; the re-take is gone.
  - `vita_display_vcount` and `vita_vblank_past_due` read `enc_vblank_peek()`'s low 16 bits (`display16()`). After a wake that count stands still until the game thread takes it, so the render thread is never ahead of the game's count.
  - `vcount_test=N` and a failed `enc_platform_init` keep the local widening and `s_vc_offset` (now only the test's offset): Encore reads the display's counter itself, so the test can't move its wrap; Encore's widening and skip are covered by its `enc_vita_vblank_test.c`.
  - `vita.h` says where the render thread's count comes from (#321).
- **Checked:** stripped Vita objects 2 of 400 differ (`vblank.c`, same .text size; `main.c`'s stamp). Gate: host tests 3,506 s ok, `noassets` ok, 8 Vita3K routes 685/685 identical to `base-e603aaa`, `dark-hollow` 111/111 against `issue-311-1`. `REALTIME=1` title, demo60 (×2) and `vcount_test=1500` on base and branch: 54.5–61.3 vblanks/s, late counts within the base runs' spread and D291's; the wrap at 1,500 logged and passed. Runs in `runtime/autopilot/runs/vita/issue-319-1/`.
- **Not checked:** a suspend and resume on hardware, where G19's fix shows (#320).

### D302. Hardware A/B of #271's draw-distance rule: `dd_free=1` stays the default (#323, 2026-12-17)

- **Why:** D293 (#295) made #271's rule switchable at run time (`dd_free=1`, the default; `0`, the rule before #271). FPS and late vblanks count only from hardware.
- **Run:** the owner's yes in the coordinator's conversation ("vita is free for testing if you need it", 2026-12-17). `artifacts/vita/1f9b635.vpk` (SHA-1 870ba7e1aaa4, develop with D293's key, already installed), VITA_IP 192.168.1.11, Vita lock respected; `runtime/autopilot/runs/vita/issue-323-1/hw-session-323.sh` (#295's script with the IP fixed): `REALTIME=1`, the owner's settings (`DEVICE_DEFAULTS=1`), `dd_free=1, 0, 0, 1` on the Artisans pause-ws pad and on o-toasty. All 8 runs reached `frames=` (rc 0). Logs `logs/hw-f271{a1..a4,t1..t4}/`.
- **Results** (frames 1,200 to the end; late vblanks from the `vita vblank` lines, the draw distance from the `vita lod` lines):

  | route | dd_free | late per 300 | draw distance, mean (max) |
  |---|---|---|---|
  | Artisans | 1 | 1.56, 1.70 | x2.38, x2.38 (4.00) |
  | Artisans | 0 | 1.67, 1.67 | x1.90, x1.90 (4.00) |
  | Toasty | 1 | 27.97, 26.42 | x1.94, x2.23 (4.00) |
  | Toasty | 0 | 23.55, 26.09 | x1.73, x1.56 (4.00, 3.35) |

  In Artisans `dd_free=1` draws 25% farther on average at the same late count. In Toasty it draws 12-43% farther, and its late count is about 2.4 per 300 higher on average, which is inside the run-to-run spread of the `dd_free=0` runs (2.5).
- **Chosen:** the default stays `dd_free=1`. #323 is closed; no follow-up.

### D303. Hardware session on develop 16257a4: the pad through Encore, the paced audio and a suspend pass on the owner's handheld (#320, #328, 2026-12-17)

- **Run:** the owner's yes in the coordinator's conversation ("vita is free for testing if you need it", "yes install it"). `artifacts/vita/16257a4.vpk` installed with `hw_run.sh --put-eboot` (eboot SHA-1 cb2c4d46…, READBACK IDENTICAL, `logs/hw-put-16257a4/`), `stats=2` added to the owner's `config.txt` for the run and taken out after (the original kept as `config.txt.before-16257a4`). The owner played by hand with their own settings (PAL disc, widescreen, interp=4, draw distance 400, free camera); log `logs/hw-owner-16257a4-1217b/spyro.log` (10,200 vblanks). An earlier hand-played log, `logs/hw-owner-16257a4-1217/`, turned out to be the previous build (1f9b635, built Dec 16 21:11) and is kept only as its baseline.
- **Pad (D298, #308):** every handheld button arrived with its PS1 mask: Cross 4000, Circle 2000, Square 8000, Triangle 1000, the d-pad 0010/0020/0040/0080, L 0400 and R 0800 (L1/R1), SELECT 0001, START 0008, SELECT+START 0009 (menu open at 4,406); the rear/front tap opened the menu at 4,651. L2/R2 and L3/R3 were not expected on a handheld with `free_camera=1`; the PS TV check stays in #328.
- **Audio (D300, #313):** the owner: "sound was fine". Queue dry 6 and cut 7 times in 2.8 minutes, mostly around the menu at 4,500, 0 refused pushes; the previous build in the earlier log: 4 and 5 in 2.6 minutes.
- **Suspend (D291, D301, #320):** the owner slept the Vita for about 30 s in play and woke it. The game carried on with no hang line and no long catch-up: 34 windows at 59.9 vblanks/s, 52 late vblanks in all, the worst 24 at 5,400 (the previous build's worst: 25 there). The log shows no window stretched by the sleep: Encore's suspend skip (G19) takes the slept vblanks out of the count.
- **Pacing:** as the previous build's on the same route.
- **Left in #328:** a first start with no data folder, the owner's Store copy read in place, and a PS TV with a DualShock.

### D304. First start on hardware: an empty data folder gets its `save/` and the no-disc panel (#328, 2026-12-17)

- **Run:** the owner's yes in the coordinator's conversation ("yes, you do it"). `runtime/autopilot/runs/vita/hw-1217/first-start.sh`: everything in `ux0:data/spyro` (25 entries: the disc images, saves, config, logs, shader cache) renamed into `ux0:data/spyro/hw-aside-1217/` (nothing deleted; `hw_ftp.py` refuses to rename the data folder itself, which is the tools' guard and stays), then develop 16257a4 (eboot SHA-1 cb2c4d46…) for 900 vblanks with `hw_run.sh`, then every entry renamed back. The data folder's listing afterwards was identical to the one before (`before.txt`, `after.txt`).
- **Result:** the game made `save/` (empty, collected), logged and showed `NO DISC IMAGE FOUND` with the README's instructions (the .bin and .cue, a CloneCD .img, or the Store copy's EBOOT.PBP), waited out `frames=` and exited cleanly (render thread none, GPU quiet). Encore made its own `log/` (empty). Log `runtime/autopilot/runs/vita/hw-1217/first-start/spyro.log`.
- **Not covered:** a data folder that doesn't exist at all (the top-level `sceIoMkdir`; the folder was emptied, not removed). The Store copy: no PS1 Classic of Spyro is installed under any `pspemu/PSP/GAME` on this Vita now, and the host has no `disc/psn/`, so #328 keeps it, with the PS TV pad check.

### D305. Release hardware check on develop's code (16257a4): title, Artisans and Toasty in real time (2026-12-17)

- **Run:** the owner's yes in the coordinator's conversation ("then you'll do a hardware test and get a pr into main"). develop has no code change since 16257a4 (`artifacts/vita/16257a4.vpk`, SHA-1 8720297f18da, eboot cb2c4d46…, installed at D303). `runtime/autopilot/runs/vita/release-1217/release-check.sh`: `REALTIME=1`, the owner's settings (`DEVICE_DEFAULTS=1`), VITA_IP 192.168.1.11, the Vita lock respected. Logs `logs/hw-rel1217-{title,art,toasty}/`. A first try of the script started no run (a `${pad:+PAD=...}` prefix is not an assignment in bash; fixed with `env`).
- **Results:** all three reached `frames=` (rc 0), no hang line, the owner's files put back each time.

  | route | windows | vblanks/s | late per 300 | pictures per 300 | audio dry / cut |
  |---|---|---|---|---|---|
  | title (`title.cfg`, 2,700) | 9 | 57.1 | 21.5 (30-37 in the five windows with a `shot_hd` picture, 0-1 in the others) | 296.2 | 6 / 7 |
  | Artisans (pause-ws, 9,000) | 27 | 59.9 | 1.59 (D302: 1.56-1.70) | 298.7 | 6 / 7 |
  | Toasty (o-toasty, 21,000) | 67 | 59.8 | 22.2 (D302 at `dd_free=1`: 26.4-28.0) | 289.4 | 8 / 9 |

- **Chosen:** develop goes to `main` as it is. The title's late vblanks are the HD screenshots' (the route's own `shot_hd=1`), not the game's.

### D306. OpenPete's own code may be used, with credit; psxrecomp stays reference-only (2026-12-18)

- **Why it changed:** CLAUDE.md listed OpenPete as closed source and PolyForm Noncommercial, so off-limits. Its repository (`github.com/tyscorp/openpete`) went public on 2026-11-20 under the MIT licence (Copyright (c) 2026 Tyson Cleary). Its `NOTICE.md` says the MIT terms cover the files its authors wrote, not `third_party/`, the decomp submodules or its DuckStation patch series. Its author also told the owner we could use it. The owner, 2026-12-18: "yes take it all, including psxrecomp parts if it helps better our code".
- **Chosen:**
  - OpenPete's own files may be copied or adapted. The MIT notice goes in `THIRD_PARTY_NOTICES.md`, and each use names the OpenPete commit and file in `docs/translation-log.md`.
  - Never its assets, and nothing that needs Sony's PsyQ headers (its spyro-1 decomp build uses the user's PsyQ 4.0 headers; our port does not, CLAUDE.md).
- **Not applied: psxrecomp.** OpenPete vendors PSXRecomp at `third_party/psxrecomp`. That is Matthew Stanley's code under PolyForm Noncommercial 1.0.0 (the same licence as `../psxrecomp-ref`), not Tyson Cleary's, so OpenPete's author can't license it to us. Copying it into this MIT repository would break the MIT licence for the release, and taking the bounty's payment for it would likely count as commercial use.
  - It stays reference-only, and `tools/check_reference_overlap.py` still runs before releases.
  - What would change this: a written grant from its copyright holder (MIT or similar) for the files wanted. That would get its own decision.
- **What to take** (filed as issues): OpenPete v0.5.x's Spyro 1 fixes, each first reproduced on our port; PSP/PS3 `.vmp`, DexDrive `.gme` and VGS `.mem` memory-card import (the Vita's PS1 Classics saves are `.vmp`); its SPU envelope measurements against our gate-only SPU; and a bug-report recorder of the last 30-60 s of play.

### D307. Memory-card import: a card the player copies into the data folder fills port A's empty save (#337, D306, 2026-12-18)

- **Why:** players moving from a PS1 Classic, a DexDrive or an emulator have their Spyro save in another card format; the port's port A starts empty.
- **Chosen:** when port A has no save of the running region, its first use imports that save from a card in the data folder (or the save folder): a raw `.mcr`/`.mcd`, DexDrive `.gme`, VGS `.mem` or PS1 Classics `.vmp` (`src/platform/common/mcrd_import.c`, called from `libmcrd.c`'s `card_present`).
  - The card is only read. The `.vmp` signature (HMAC-SHA1, its key from the header's seed through AES-128), the card's header and directory XOR bytes, the block chain, and the save's "SC" header and three slot checksums are all checked; anything else is refused with one log line.
  - An existing port save is never overwritten: the import writes `<name>.import` and renames it only onto a missing name (kb save-replace-file-safely). Only the running region's file goes into port A.
  - The safe VPK never opens `ux0:pspemu`. An unsafe app (`SPYRO_UNSAFE`, D157) also reads `SCEVMC0/1.VMP` under `pspemu/PSP/SAVEDATA` (`main.c` switches it on).
  - OpenPete (D306): the container table (sizes, header lengths, magics) is adapted from `core/host/memcard.c` at 8bc1e67, credited in the file and `docs/translation-log.md`. The `.vmp` MAC is written from its public description (no code copied); OpenPete doesn't check it.
- **Checked:** host ctest 47/47 with two new tests (`mcrd_import`: four formats, both regions, 18 refused cards, a known answer for the MAC computed apart with Python and OpenSSL; `mcrd_import_mutant`: the signature check removed must fail, and does). Gate: scope, merge and tests ok (579 s), `noassets` ok. Vita3K: the 8 routes and `dark-hollow` on the branch's VPK, 795/795 pictures identical to `base-e603aaa` and `issue-311-1`. Vita builds safe and unsafe.
- **Not checked:** a real PS1 Classics `.vmp` on hardware (#340).

### D308. Bug reports: the Vita records the pad since boot and writes a report the host replays (#339, 2026-12-18)

- **Why:** a player's bug on hardware is hard to reproduce from a description; the game is deterministic from its pad input, so the input is the bug report.
- **Chosen:** the Vita records the 8 pad bytes the game got each vblank, only when they change (12 B a change, chained 48 KB blocks, capped by `bug_report_kb`, default 4096; at the cap it becomes a ring and says so), plus the vblanks a real-time VSync caught up (`src/platform/common/bugrep.c`).
  - L1+R1+SELECT, or SAVE BUG REPORT at the top of the menu's GAME section, writes `ux0:data/spyro/reports/<date-time>-v<vblank>/`: the log as a host `--pad` script, `--hitch` lines, the last 60 s on their own, the memory cards as they were at boot, a save state with its chunk hashes, `spyro.log`, `config.txt`, and the logic settings as host options read from the live globals.
  - On by default (`bug_report=0` turns it off): it costs about 1.7 µs a vblank (0.01% in Vita3K).
  - A Vita save state can't load on the host (D51), so `tools/bugrep_replay.py` replays from boot on the native-memory linux32 host (`-DSPYRO_NATIVE_MEM=ON`) and checks the state it reaches: the address-free chunks' hashes equal, every other difference an address of each build.
  - New menu rows go at the top of GAME, so the rows that the toasty60 and dark-hollow routes count from the bottom don't move.
- **Checked:** host ctest 47/47 with `bugrep_log` and `bugrep_compare` (gate: 532 s, `noassets` ok). Vita3K: the 8 routes and `dark-hollow` on the merged branch, 796/796 pictures identical. Two Vita3K reports, at `realtime=0` and at `realtime=1` with 14 late VSyncs, replayed on the host to the report's state (`runtime/autopilot/runs/vita/issue-339-1/replay-final-rt{0,1}.txt`).
- **Not done:** more than 16 late VSyncs, a state loaded or a setting changed during the session, and replaying the last 60 s alone (#342); a report made on hardware (#343).

### D309. The vertex cache's names table probes to a free place, so route Si has one answer in every layout (#331, 2026-12-18)

- **Why:** route Si's same-answers stream had two polygons (14,963,464; 14,975,777) whose answer changed with the build's layout (develop's three answers A/B/C; #272 blocked on it).
- **Found:** the presenter's moby names (`nm`, #310). A name's anchors hold its record's address (`moby_hand.c` `MOBY_NAME`, seq = rec >> 3), and the presenter's records are in `g_pres_work` (.bss), so the names' hash homes moved with text and data size. `nm_slot` probed 8 slots from 2048 homes (>> 21 on a 4096-slot table), so which names found no place moved too: 10-14 lost on Si by build. Per-polygon traces: the frame's log, lc, entries and own points identical in every layout, only `nm` different; `-falign-functions` alone moved the answer (addresses, not code generation).
- **Chosen:** `nm_slot` takes its home from the hash's top 12 bits and probes to a free place (`src/platform/common/vcache.c`); the table is full only with all 4096 taken.
- **Checked:** Si's stream byte-identical (SHA-1 6964123b817f, 0 names lost) across develop plain, `-falign-functions=32/64`, pattern and zero init, and #272's three layouts. Develop's same-answers base moves by one polygon: 14,975,777 is newly handled; nothing handled before changed. Gate: host tests ok (490 s), `noassets` ok; Vita3K 8 routes and `dark-hollow`, 796/796 pictures identical (names never fill there). Run folder `runtime/autopilot/runs/vita/issue-331-2`.
- **Not done:** the presenter's seq could come from the record's offset in its work area rather than its address (`moby_hand.c`); no longer needed for the answers.

### D310. Spyro's SPU envelopes stay a gate (#338, D306, 2026-12-18)

- **Why:** OpenPete measured the SPU's ADSR envelopes; our SPU treats every envelope as a gate.
- **Found:** Spyro sets one ADSR, at init (`spu.c:39-58`; PsyQ packs it as ADSR1 000F, ADSR2 0000). The host counted that one setting for every key-on over the whole-game tour, the attract demos and route A (416, 442 and 242 key-ons). Against OpenPete's measured envelopes (8bc1e67 `tests/unit/data/spu-envelope/reference.env`; its reference is DuckStation with the SCPH1001 BIOS, not a console), that ADSR is a gate except for 6 samples after a key-on (0, 0.44, 0.87, 1.0, a one-sample dip to 0.50, 0.94) and 2 after a key-off.
- **Chosen:** no switch and no envelope model. A host A/B with the measured envelope gives identical traces, and WAVs that differ in 48 and 14 frames (69.5 and 84.1 dB below the mix). Details: `docs/spu-envelope.md`.
- **Recheck** if a measurement from a console disagrees with DuckStation's.
- **Found on the way:** Encore's `ps1_spu_env.c` misses the decay's dip (29 of 68 of OpenPete's cases match; 62 with the decay stepping before its compare), for the port retro. A voice keyed on and off in one `SpuUpdate`: #344.

### D311. A core-2 helper works out the vertex cache's kept projections on a copy, behind `vc_helper` (default 0) (#272, D270, D309, 2026-12-19)

- **Why:** at 60 Hz in Artisans the game thread works out most vertex-cache projections at once because the walk (core 1) is busy, while core 2 (the render thread) has about 6.5 ms a vblank free (#259, D261).
- **Chosen:** `vc_helper=1` runs a helper on core 2 that works out kept projections ahead of the owner (`docs/vcache-core2.md` plan B); `vc_helper=2` is the walk-side path; `vc_helper=0` (the default) is the code before #272.
  - **Plan B:** the helper copies an entry (its RP_ARRAY Rp, `cov`, the run's links), checks the copy against the claim word (a seqlock read), works the records out on the copy with the same `rtp_apply_in` (log answers staged), and stages it with a release CAS W→S. An owner takes W (the copy dropped) or adopts S (acquire), so it never waits. The helper never writes the entry, its log places, `cov` or the list. The stage costs about 530 KB per table, allocated only with `vc_helper=1`.
  - **Why not attempt 1's in-place claim:** no claim was ever left unreleased, but the helper (priority 0xA8 on core 2, below the render thread and the presenter) could be preempted while holding one, and an owner then spun for milliseconds (13 and 62 ms in Vita3K).
  - Counters: `vc.help.rec`, `vc.help.behind`, `vc.help.steal`, `vc.help.drop`, `vc.far_full` (`perfcount.c`), and the `vchelp` line (drops, adopts, the handover's worst wait, `hs_max`).
- **Checked:**
  - Host same answers, strict per polygon, against develop 74e7cd6: 8 routes each with VC_HELPER 0, 1 and 2, and 5 lazy modes, 21 of 21 pass (route Si since D309).
  - ctest 54/54, the real-code race test with a preemption pause and three mutants that fail; ThreadSanitizer on arm64 clean (it found two races in the first plan B code, fixed).
  - Gate: host tests ok (491 s), `noassets` ok, transition sweep 5/5 (1,331 s).
  - Vita3K: 25 runs (9 routes at the default, 8 at `vc_helper=2`, 8 at `vc_helper=1`), every picture identical to `base-e603aaa` and `issue-311-1`. Deterministic counters the same in every mode; `vc.walk.rec` -92% (owner60) and -81% (toasty60) with the helper; `far_full` 0.
  - Run folder: `runtime/autopilot/runs/vita/issue-272-2`.
- **Not done:** the hardware A/B that decides the default (`runs/vita/issue-272-2/hw/hw-session-272-2.sh`, VPK SHA-1 80d5b8e7, about 1 h 30 min; needs the owner's yes). The table-reuse handshake can still wait on a preempted helper, and the model test still models attempt 1 (#345).

### D312. The Vita reads SUSPEND and RESUME through Encore's `enc_event_poll` (#288, #251 step 7, D247, 2026-12-19)

- **Why:** #251 moves the Vita onto Encore's platform interface one area per PR (D247). Since D301 the backend handles a wake by itself (the vblank skip, G19; dropping queued sound, D300), but no Vita code read its events, so the queue filled (32 events, then a log line).
- **Chosen:** `vblank.c`'s `events()` empties `enc_event_poll` every vblank, after the pad's `enc_input_poll`, on the game thread. The Vita freezes the app mid-frame, so SUSPEND and RESUME both arrive at the first poll after the wake.
  - Each event gets a log line; RESUME gives how long the app was suspended (`suspended_us`).
  - The stats window leaves the sleep out: `s_stat_t0` moves on by `suspended_us`, unless that would put it after now.
  - Pacing and sound are unchanged: no `psx_clock_resync`; the backend's skip and drop do the work, as measured in D303.
  - G13 (thread stacks in the image) doesn't arise on the Vita: the game thread is the main thread with the kernel's 4 MiB stack, every other thread's stack comes from `sceKernelCreateThread`, and P32 is empty there.
- **Checked:** stripped Vita objects 2 of 405 differ (`vblank.c` +128 B .text; `main.c` only its stamp). Gate: host tests ok, `noassets` ok. Vita3K: 8 routes and `dark-hollow`, 796/796 pictures identical. Run folder `runtime/autopilot/runs/vita/issue-288-1`.
- **Not checked:** a sleep and wake on hardware (Vita3K can't suspend): `runtime/autopilot/runs/vita/issue-288-1/hw-suspend-288.sh run`, then `check`, for the owner's yes. It also tells whether process time runs during sleep (D303's open note).

### D313. The wobble fix keeps the depths of spread polygons the data can place (#312, 2026-12-19)

- **Why:** a polygon found whole whose depths no choice brought under 4x apart was drawn affine. A temporary dump of every such polygon on host routes H, P and Pf (develop 4b71c1c, never committed) showed two kinds the data can place.
  - **(a) MobyDraw:** one candidate per vertex. These are strips of large quads near the eye, with depth ratios from 4.04 to 460 (clamped near corners at depths down to 1.1). It's real geometry with nothing to choose between.
  - **(b) EnvDraw:** a corner that GridCorrect moved onto another point's key, 5-8x deeper than the rest. #229 (NameMoved) already keeps its own projection under `VCD_MOVED`.
- **Chosen:** `vcache.c`'s `spread_fix` (noinline, reads the table only) runs only for polygons that were affine before, so no switch is needed.
  - **(a):** a MobyDraw polygon whose every vertex is at its own entry with one candidate keeps those depths.
  - **(b):** an EnvDraw polygon takes the `VCD_MOVED` projection when the choice then fits. That corner is drawn there (VREF_CLAMP), as #229 draws a moved corner with no entry.
  - A new `vcache spread kept:` counter line is added (OP_SPR_*).
- **Effect:** "depths 4x apart" totals:
  - Host: H 2,058 → 1,288, P 3,236 → 2,904, Pf 1,304 → 966.
  - Vita3K: owner60 1,768 → 1,060, dark-hollow 1,559 → 810.
  - The Artisans windows go to 0.
- **Checked:**
  - Same answers 8/8, strict: 0 polygons handled before changed. Newly handled: S 950, Si 1,782, P 332, Pf 338, T 1,421, D 325, D60 325, H 770.
  - Gate: host tests ok, `noassets` ok, transition sweep 5/5.
  - Vita3K: 8 routes and `dark-hollow`, 796/796 pictures identical. The fix runs there, but the shots every 100 vblanks don't show it.
  - Run folder: `runtime/autopilot/runs/vita/issue-312-1`.
- **Left:**
  - PortalSkyPlain while flying into a portal (P 2,588), MobyShadows and glows (H about 1,250), DragonRing and SpyroDraw. Their renderers hand over their own screen points, so one candidate isn't known to be the vertex's own projection.
  - Seeing the change in a picture needs a shorter shot interval or hardware.

### D314. `vita_data_dir()` and `vita_save_dir()` are declared once in `vita.h`; `vblank.c` and `menu.c` use them (#327, after D297, 2026-12-19)

- **Why:** D297 (#287) moved the Vita's files onto `enc_path`. But `vblank.c` (`shots/`, `hold.req`, `hold.ack`) and `menu.c` (`config.txt`) still used the literal `VITA_DATA_DIR`, and each file declared the two functions itself, because `vita.h` was outside #287's Files.
- **Chosen:**
  - `vita.h` declares both functions, and the five files' own declarations are gone.
  - `vblank.c` builds the shot, `hold.req` and `hold.ack` paths from `vita_data_dir()`. `menu.c`'s `save()` builds the `config.txt` path the same way.
  - `VITA_DATA_DIR` is left only as `main.c`'s `paths_init` fallback for when the platform interface is down.
- **Checked:**
  - Stripped Vita objects: 4 of 405 differ. `menu.c` (`save()` only) and `vblank.c` (`hold()` and `vblank()` only) differ just by the path calls. `main.c` and `savestate.c` differ only in build stamps.
  - Gate: host tests ok, `noassets` ok.
  - Vita3K: 8 routes and `dark-hollow`, 796/796 pictures identical. Shots, the menu's `config.txt` and `hold.req` are written in `ux0:data/spyro`.
  - Run folder: `runtime/autopilot/runs/vita/issue-327-1`.
- **Done after:** #346 (2026-12-19) removed `bugrep_vita.c`'s own pair; its stripped object is byte-identical (sha1 11bdbfcf). Before that, `bugrep_vita.c` (#339, added after the issue was written) still declared the pair itself. It's harmless: the same declaration twice compiles the same. It goes after #342 rewrites that file: #346, patch `runtime/autopilot/runs/vita/issue-327-1/bugrep-decls.patch`. Hardware not checked.

### D315. Bug reports record the whole session in order, and the host replays it with `--schedule` (#342, after D308, 2026-12-19)

- **Why:** D308 (#339) replays a report from boot, but the host's `--hitch` takes at most 16 late VSyncs. A real-time session on hardware has far more. A state load, a menu setting changed or an analog/digital switch during the session also broke the replay.
- **Chosen:**
  - **Report format 2.** It adds `session.txt`, the whole session in the order it happened:
    - the pad and late VSyncs;
    - the 24 logic settings each time they change (compared every vblank);
    - save states saved and loaded (seen at the vblank whose pad first finds the request: SAVED, LOADED, or LOADED_OTHER for a state not saved this session);
    - the menu's cheats.

    A load's restored settings aren't taken as changes, and a recorder turned off and on is a gap. `pad.txt` and `steps.txt` are unchanged.
  - **The linux32 host's `--schedule FILE`** (`src/platform/linux32/schedule.c`) plays it:
    - late VSyncs without limit;
    - settings, state requests and cheats at the start of VSync, where the Vita's menu runs;
    - pad lines that a load doesn't rewind;
    - each line after the Nth load waits for the host's Nth load;
    - `V end MAX` caps a run;
    - a missed line is logged as "out of step", and the run exits 3.

    The calls go through a `g_host_schedule` hooks struct (zero without the option), so `tests/platform` links without the game.
  - **`tools/bugrep_replay.py`:**
    - It builds the schedule from `session.txt`; format 1 reports use `--schedule steps.txt`.
    - It names where a replay stops matching and why: a state from an earlier session, a setting the host can't change mid-run (tick60, cd_native, the mixer, pal50, the native draw lists, vcache), a gap, or vcache=1.
    - `--force` leaves those lines out.
    - `host_args` are the settings at the first vblank, now with `--vcache`, because persp/subpixel's vertex cache tags primitives in game memory.
  - **No periodic snapshot:** a state save takes 12-81 ms on the game thread in Vita3K, and the host can't load a Vita state (D51).
- **Checked:**
  - **Replays:** a Vita3K report at realtime=1 with 107 late VSyncs, a save and a load (counter 5203→3001), widescreen/analog switches and an analog↔digital switch replayed to its state, as did #339's format-1 report. A synthetic load-other and `set vcache=2` are named with their vblanks.
  - **Without `--schedule`, no change:** route stone_s, 10,000 vblanks, the address-free state hashes identical at all 5,173 loop tops, 20/20 shots.
  - **Gate:** host tests ok, `noassets` ok.
  - **Vita3K:** 8 routes and `dark-hollow`, 796/796 pictures identical.
  - Run folder: `runtime/autopilot/runs/vita/issue-342-1`.
- **Left:**
  - #349: the toasty60 report, where 28 LABL words near PS1 0x800728d4 differ with `--vcache`.
  - #350: the README, and a host option for vcache=1.
  - #346: `bugrep_vita.c`'s own declarations.
  - #343: a report made on hardware.

### D316. A bug report made with the texture filter alone (vcache=1) replays on the host without a new option (#350, after D315, 2026-12-19)

- **Why:** D315's `tools/bugrep_replay.py` stopped a vcache=1 report at vblank 0, because the host had no option for that mode.
- **Found:** mode 1 of the vertex cache writes no game memory.
  - `psx_vcache_enable(1)` sets none of the three GTE hooks (`g_psyxRtpHook`, `g_psyxRtpValueHook`, `g_psyxRtpDeriveHook`).
  - Every renderer path that names or tags projections is gated on `g_psyxRtpDeriveHook`, which only mode 2 (persp/subpixel) sets.
  - `psx_vcache_poly` fills the walk's own vertices (GrVertex), not the game's primitives. Mode 1 also keeps the presenter inline, and the presenter writes no game memory (`--pres-write-check`).
- **Chosen:**
  - No host option for mode 1. The tool no longer stops at vcache=1, and a `set vcache=N` line stops a replay only when mode 2 turns on or off (0↔1 is ignored). Mode 2 keeps its stop point and its `--vcache`.
  - The README's "Sending a bug report" names `session.txt`, what replays, and what cuts a replay short (a state from an earlier session, a setting the PC can't change mid-game).
  - Its Options table names the row "Wobble fix", as the menu has since D282.
- **Checked:**
  - Vita3K (develop 4abb841, pause-ws pad, realtime=0): the state at vblank 4003 is byte-identical with `tex_filter=1` and `tex_filter=0`.
  - The host without `--vcache` replayed the tex_filter=1 report, and the tex_filter=0 one too. The old tool stopped the first at vblank 0.
  - The tool's self-test: 12/12, with 4 new cases. Gate: host tests ok, `noassets` ok.
  - No Vita or host code changed.
  - Run folder: `runtime/autopilot/runs/vita/issue-350-1`.
- **Note:** pause-ws's vc0 and vc2 states were identical too, so a route where mode 2's game-memory difference shows (Toasty, #349) is the better control.

### D317. The wobble fix tells faces with identical keys apart by the halfword after each x/y (#325, after D296, 2026-12-19)

- **Why:** after D296, route H still had 222 SpecDraw and 31 MobyDraw vertices at "a clamped point among several". A far moby's faces whose keys are all the same share one keys-only anchor, so their names were dropped.
- **Found:** a temporary dump (never committed) showed the SpecDraw faces are untextured Gouraud triangles (G3), so u/v alone, tried first (d4bf61f), placed none. The halfword the walk reads after each x/y is the next colour's red and green on an untextured face, and it differs between faces.
- **Chosen:**
  - `moby_hand.c` `SatKeep` keeps every named moby face a second time, under its keys mixed with the halfword the walk reads after each vertex's x/y:
    - u/v on a textured face;
    - the next colour's red and green on an untextured one;
    - 0 for the primitive's last vertex, whose halfword lies past an untextured primitive and changes from frame to frame.
  - `EmitTriangle`, `EmitQuad` and `MetalTriangle` pass these halfwords as the record holds them.
  - `vcache.c` `poly_full` looks at the second key only for a MobyDraw or SpecDraw polygon whose keys-only lookup (tried first, unchanged) failed at a dead name, so nothing handled before can change.
  - The `vcache named:` line gains "by u/v or colour".
- **Effect:** route H's SpecDraw count goes from 222 to 0 (74 polygons), and its total "a clamped point among several" from 282 to 60. The names store holds about twice as many kept vertices (111,651 → 217,658 on H), none dropped as full.
- **Checked:**
  - Same answers 8/8, strict: 0 changed. Newly handled: S 2, Si 2, H 74.
  - Gate: host tests ok, `noassets` ok, transition sweep 5/5.
  - Vita3K: 8 routes and `dark-hollow`, 796/796 pictures identical. The routes don't reach the case.
  - Run folder: `runtime/autopilot/runs/vita/issue-325-1`.
- **Left:** MobyDraw 31 on H (13 polygons, vblanks 7,904-8,636): textured faces never kept, probably because their own moby named no vertex (not confirmed). Also SpyroDraw 12 and other 17, not looked at here.

### D318. A voice keyed on and off in one SpuUpdate stays silent, as now; a test pins it (#344, 2026-12-20)

- **Why:** #338 found three `SpuUpdate`s in the second attract demo that key a voice on and off together. Our SPU applies the key-off and the voice stays silent. DuckStation (OpenPete's `koff_with_kon`) keeps it playing.
- **Found (PCSX-Redux a5d621af, out of process):**
  - Redux also silences the voice at all three events, but only because KOFF lands 75 cycles after KON, and here that is one 768-cycle sample later. The KONs fall in the last 18-61 cycles of a sample; 12 of the run's 83 KON-then-KOFF pairs cross a boundary like this, so it is timing, not a rule.
  - Holding the update so both writes land in one sample makes Redux play the voice (WAV differences: 30-65 ms, peak about 2,500, identical to dropping the key-off).
  - So Redux and DuckStation both play a voice keyed on and off in one sample. A console's rule and timing are not measured.
- **Chosen:** `libspu.c` unchanged. `tests/spu/test_spu_keys.c` (ctest `spu_keys`) pins today's behaviour: on then off in one update is silent, on alone sounds, off then on sounds.
- **Checked:** host ctest 55/55 with `spu_keys`; gate ok after a rerun (the first timed out when the Mac rebooted and Docker stopped); `noassets` ok. No Vita or game code changed. Run folder: `runtime/autopilot/runs/vita/issue-344-1`.
- **Left:** a console measurement would settle it. The sound at stake is short and rare (three in about 3,000 vblanks of one demo).

### D319. The dead `pres_ngte_vcache` is removed (#219, after D202, 2026-12-20)

- **Why:** since D202 (#205) the presenter's renderers call `pres_vcache_ngte` in `vcache.c`. The old copy in `render_ctx.c` had no callers, but comments still named it.
- **Chosen:** `render_ctx.c` loses `pres_ngte_vcache`. The comments in `render_ctx_names.h` and `vcache.c` now name `pres_vcache_ngte`. `g_pres_rtp_value_hook` stays: the renderers test it to know whether the cache records.
- **Checked:**
  - Vita builds of base 219df25 and the fix: 405 stripped objects compared.
    - `render_ctx.c`'s object: only `pres_ngte_vcache` is gone; text is 400 → 296 bytes and BSS is the same size, with its symbols reordered.
    - `savestate.c` and `main.c`: build-time stamps only.
  - Gate: host tests ok, `noassets` ok.
  - Same answers was not run: no code the game runs changed.
  - Run folder: `runtime/autopilot/runs/vita/issue-219-1`.

### D320. A fog level keeps the original draw distance (#334, after D306, 2026-12-20)

- **Why:** OpenPete v0.5.0 fixed fog in Beast Makers, Misty Bog and Jacques under a longer draw distance. Ours had the same bug. The longer draw distance scaled `m_LodDistance`, and with it the near draw's fade into the far colours (`env_hand.c` `FadeColourN` and the CLUT row) and the mobys' fog (`moby_hand.c` `PickFaces`). Pass-2 mobys took no fog at all. In those levels that fade is the fog, so it thinned and the world past it showed in its own colours. At 4:3 and 1× the original has no such problem, so this is a port bug.
- **Chosen:** in a fog level every draw stays at 1×, the original's picture; past the original distance there is only fog to draw.
  - **Classing:** `lod.c` `fog_scan` looks at the level's far palette. A level is a fog level when at least 45% of its high-poly colour pairs have the far colour within 24 of the far median and the near colour not. That holds for 40 (81%), 42 (100%) and 54 (50%). The next highest are 41 (41%), 43 and 60 (40%).
  - **Credit:** the method follows OpenPete's `games/common/renderer/terrain.c` at commit `2de42e8` (`terrain_heavy_fog_refresh`, `tn_hf_*`; MIT, D306), rewritten, not copied. `docs/translation-log.md` names it.
  - **When it runs:** the scan runs once a level, on the game thread, never while the level loads. The presenter takes the verdict with the rest of the lod state. The lod line gains `fog level (P% pulled) N draws, M beyond 1x`.
  - **Switch:** the host's `--lod-no-fog-rule` turns the rule off, for the mutant test.
- **Not chosen:** OpenPete's own approach, which keeps the longer distance and fades at the original one. It looks the same and costs more.
- **Absent here, so nothing changed:**
  - Particles and shadows vanishing at the 16:9 edges: our narrowed projection (`present.c` `PortProjectionHook`, ×17/21) makes the game's own 0..511 on-screen tests cover the 16:9 picture. A temporary count found thousands of particles and shadows drawn in the side strips.
  - Frozen terrain animation past the original distance: `func_800258F0` `SectorLists` applies a sector's animations for the list it is drawn from. On the whole tour at 2×, 3,606 sectors beyond 1× were animated.
- **Checked:**
  - Fog levels: 16:9 at 2× is now identical to 1× in all three levels (4 of 4 shots each). The mutant gives develop's old 2× pictures.
  - Host ctest 57/57, with `lod_fog` and `lod_fog_mutant`.
  - Same answers 8/8, strict: 0 changed.
  - Vita3K: 8 routes and dark-hollow identical to `base-e603aaa` and `issue-311-1` (no standard route visits a fog level).
  - Sweep 5/5; gate ok; `noassets` ok.
  - Run folder: `runtime/autopilot/runs/vita/issue-334-1`.
- **Left:**
  - Terrace Village (41%) and Tree Tops (40%) sit just under the threshold. If either looks foggy at MAX, the threshold is the knob.
  - Forcing 4× everywhere (`--lod-guards-only`) leaves a hole near Spyro in Beast Makers: the known near-list bound, which the adaptive limiter avoids.

### D321. The core-2 helper loses on hardware: `vc_helper` stays 0 (#272, after D311, 2026-12-20)

- **Why:** D311 merged the helper behind `vc_helper` (default 0) and left the default to a hardware A/B.
- **Run:** on the owner's yes, VPK 80d5b8e7, one key changed per run, alternating so drift hits each side. b1–b4 ran on 12-19; b5–b12 and t1–t4 ran on 12-20 with a resume script (`hw-session-272-2-resume.sh`, SHA-1 e5a2cb66). Every run exited 0. Logs: `logs/hw-vh272b1..b12`, `logs/hw-vh272t1..t4`.
  - **Artisans** (owner60 route, virtual vblanks, DRAW DISTANCE MAX), the game thread's game + OT ms per vblank, vblanks 6,600–9,000, no late vblanks:

    | Mode | ms per vblank | Busy |
    |---|---|---|
    | 0, today's code | 9.70 (6 runs, 9.69–9.70) | 58% |
    | 1, helper | 10.23 (3 runs, 10.22–10.23) | 61% |
    | 2, keep-all | 12.45 (3 runs, 12.26–12.55) | 73% |

    The helper was busy 2.2 ms per vblank on core 2.
  - **Toasty in real time**, late vblanks over 70 windows: mode 0 1,487 and 1,474; mode 2 2,127; mode 1 1,666.
- **Chosen:** `vc_helper` stays 0. The helper makes the game thread 0.53 ms per vblank slower (+5%) and gives 12% more late vblanks than today's code. Keeping every projection costs the game thread more than the helper takes off it.
- **Left:**
  - The helper code stays, off. Removing it is a cleanup for the owner to decide.
  - #345 (the model test for plan B) matters only if the helper is kept.
  - #259 needs a cut that shows on hardware. The next candidate is #225's walk change (fewer divisions on the Vita).

### D322. The walk's lookups decide without dividing: `same_depthb`, `derive_depth`'s scale pick and `resolve`'s `near8` (#225, after D217, 2026-12-20)

- **Why:** D217's leftovers on the walk's lookups were `same_depthb`'s divided fallback, `derive_depth`'s pick among a slot's candidates by ratio, and `resolve`'s `near8` comparing in float.
- **Chosen** (`vcache.c` only):
  - **`same_depthb`:** between its bit bounds, the answer is `same_depth`'s quotient against 1.02f, worked out as 64-bit significand products.
    - Float platforms: x < (2·0x828F5C+1)/2^24.
    - The host's x87 (`RAT_REAL`): x ≤ 1.02f, because all three inlined sites in base's object compare the quotient unrounded on the stack.
  - **`derive_depth`:** `der_scale` compares the candidates' ratios to w as `choose` does (#214). `rat_le2` is the exact n/d ≤ 2: a 24-bit ratio past 2 lies beyond the rounding midpoint. Values that aren't positive normal floats use the old loop. `under4` becomes `under4b`.
  - **`resolve`:** places are kept as the frame holds them (`Pl`: 1/256 steps, or a far float). Two non-far places are near when |ddx| and |ddy| are ≤ 32, which is exact. A far place is tested with `near8` as before. `res_place` is now `res_pl`'s wrapper for the other callers.
  - **Kept as it was:**
    - On the host's x87, `derive_depth`'s old loop stays, because w = 1/q stays unrounded on the x87 stack and no exact integer form exists from a float's bits.
    - The value divisions (`1/z`, `/d`, `1/q`) stay on every platform.
- **Checked:**
  - Same answers, strict, 8/8 routes, 114.2M polygons: 0 changed. Base and fix were built clean.
  - Brute force against base: 0 mismatches on arm64 and on i686. The harness catches 4 wrong variants.
  - Vita3K: 796/796 shots identical.
  - Vita3K `vc.div`: −95% wobble60, −79% owner60, −78% stone60, −72% toasty60, −67% demo60, −25% dark-hollow.
  - Host gprof: `resolve` −41% (S) and −33% (H); `res_place` → `res_pl` −83% and −66%.
  - Host lookup divisions fall only 0–2%, because x87 keeps `derive_depth`'s.
  - ctest 55/55, sweep 5/5, Vita build ok; gate ok; `noassets` ok.
  - Run folder: `runtime/autopilot/runs/vita/issue-225-1`.
- **Left:**
  - The time saved on hardware is not measured (#259: an Artisans A/B, needing the owner's yes).
  - `same_depth` on the record path (`add_cand`, `hk_pair`) could take the same integer form, after the same check of its x87 sites.
  - `res_several`, `derive`'s #217 branch, `sev_depths` and `own_point` still use the float `near8`.

### D323. The port was checked against OpenPete's older Spyro 1 fixes (v0.1.3 to v0.5.0); the black row under the pause menu is the original's and stays (#352, 2026-12-22)

- **Why:** the owner asked for OpenPete's solutions in full. #334, #335, #336 and #340 cover its v0.5.0 fixes and its float terrain; its earlier fixes had never been compared with our port.
- **Result** (`docs/openpete-audit.md`, 17 entries, OpenPete read at f5ec9f6f): 4 shared, 1 the original's own look, 10 absent, 2 not seen. No crash or memory overrun is shared.
  - **Shared:** the credits' letters at 30 fps, Town Square's bulls (30 Hz logic with interpolation only), the portal's sky on entry (#353); terrain faces that exist only in the low-poly model at a longer draw distance, seen only from free-camera poses (#354).
  - **Ours alone, found on the way:** line sparks stretch for one frame in dragon rescues (#353).
- **Chosen:** the black row under the pause menu stays. PCSX-Redux shows it too.
- **Not seen is not absent:** big mobys culled at the 16:9 edges, and mobys at the edges in dragon cutscenes (two rescues compared, not every dragon).
- **Checked:** the macOS host build; linux32 for the locked chests; PCSX-Redux for the pause menu. Nothing ran on a Vita. Gate: host tests ok (57/57, 1,045 s), `noassets` ok. Run folder `runtime/autopilot/runs/vita/issue-352-1`.

### D324. The letterbox bars move at 60 fps in the in-between frames (#335, 2026-12-23, after D306)

- **Why:** the game's draw steps the bars' height itself (`func_80018F30`), so the presenter showed the next tick's height a vblank early, and the bars moved at 30 Hz over a 60 fps picture. All 22 in-between frames with moving bars on route H did so, and all 22 on the tour.
- **Chosen:** the presenter's copy starts from the height whose step gives the one between the two ticks (`src/game/present_border.h`). With interpolation off nothing changes. The method is OpenPete's (865d192c, `core/renderer/native_render.c`); no code copied.
- **OpenPete's other three interpolation bugs are absent here:** no colour crossfade between keyframes, fog worked out from the blended depth, 2D sprites not blended.
- **Checked:**
  - Route H's bar heights per vblank: 4, 4, 9, 9, 13, 13 before; 1, 4, 6, 9, 11, 13 after. Dark Hollow in Vita3K (`gpu=0`): one line every vblank, was two every second one. Only the bars' edge changes, only while they move.
  - Same answers, strict, 8/8 routes: 0 changed. `--pres-check` on D and D60 identical. Sweep 5/5. Vita3K 796/796 shots identical (they read back the game's own frame, so they can't show in-between ones).
  - Unit test `pres_border` and its mutant. Gate: host tests ok (59/59, 259 s), `noassets` ok.
  - Run folder: `runtime/autopilot/runs/vita/issue-335-1`. Nothing ran on a Vita.
- **Left:** on PAL (50 Hz ticks on a 60 Hz display) every fifth step holds and then moves two lines, because the height is a whole PS1 line; the cause wasn't tested.

### D325. The GPU terrain's buffers hold whole faces in level coordinates, and the vertex stage exists in C first (#356, step 2 of #340's trial, 2026-12-23)

- **Chosen:** Each face has its own vertices, carrying its centroid, because the centroid decides the slot, the depth band and the fog row. One draw per class then needs no per-sector constants. The buffers average 864 KB a level (worst 1,160 KB) plus 82 KB of indices, and u16 indices are enough in every level. The C stage (`terrain_vs_hp`, `terrain_vs_lp`) is the reference the shader must follow. Against `func_800258F0`'s integers the slot is never more than one off (HP 0.61%, LP 2.51% of faces), and the tests hold it there. The bands overlap by 4 units of zsum, so a face at the cut-up edge is drawn twice rather than missed. Semi-transparent faces, faces the game cuts up and malformed sectors stay with the CPU. Nothing calls the module until #357.
- **Checked:**
  - All 35 levels from the user's disc: 497,001 checks, 0 failed; counts equal to the design's. Synthetic sectors: 14,991 checks. 12 mutants, all caught.
  - 30 random cameras a level against the real `func_800258F0`: 0 faces in a wrong place, colour or texture corner; 2 HP faces at the far limit not drawn. Not compared on recorded play.
  - The Vita program is byte-identical with and without the module, since nothing calls it.
  - Gate: host tests ok (74/74, 258 s), `noassets` ok. Run folder: `runtime/autopilot/runs/vita/issue-356-1`.
- **Not shown:** no frame has been drawn from these buffers, and nothing is known about speed.

### D326. The in-between frame's four wrong blends (#353, 2026-12-23, after D306)

- **Why:** the first in-between frame after a portal looked the wrong way, line sparks stretched across the screen in dragon rescues, the credits' letters moved at 30 fps, and Town Square's bulls were seen from behind for a frame.
- **Chosen:** rules that follow from the data, in `src/game/pres/pres_blend.h`, on the presenter's own copies. No in-between frame is dropped and no game state is written.
  - After an undrawn update, blend from the angles of the camera's sphere. This also fixes the first frame after arriving in a level and after both ways home. The audit had blamed the sky's pitch (`D_80075910`); that was wrong.
  - A line particle moves both ends, and only if it is the same spark: a dying spark's slot can be taken in the same tick.
  - Letters blend by record. A turn of a quarter or more made with a new pose isn't blended. Both methods are OpenPete's (a352fbde, acf96909); no code copied.
- **Not chosen:** leaving out the portal's in-between frame (the right angles are known); blending the transition sky's pitch as OpenPete 70ed6554 does (the frames sat less evenly between their neighbours; not looked into why).
- **Checked:**
  - Same answers, strict, interpolation off, 7/7 routes: 0 changed (the eighth, Si, is S without interpolation). `--pres-check` on D and D60: records identical; 2 shots of each differ, both sparks. Sweep 5/5.
  - Vita3K 796/796 shots identical (they read back the game's own frame); with `gpu=0`, only in-between frames of N, X and E differ. The bulls' fix was seen on the macOS host only.
  - Unit test `pres_blend` and four mutants. Gate: host tests ok (1,407 s), `noassets` ok.
  - Run folder: `runtime/autopilot/runs/vita/issue-353-1`. Nothing ran on a Vita, and speed is unmeasured.
- **Left:** the transition sky's pitch, the flame and the HUD counters' spin still move once a tick. Particle types other than lines 1 and 4 weren't checked for reused slots.

### D327. With the wobble fix, a near model is drawn at the GTE's capped place (#336, 2026-12-23, after D195 and D296)

- **Why:** nearer than H / 2 the PS1's divide stays at its cap, and the game culls and sorts a model's faces on those points. The cache drew the exact place instead (D195), so it showed faces chosen for another shape: gems without their backs, torn enemies and statues.
- **Chosen:** a vertex nearer than H / 2 of a MobyDraw, LitDraw, SpecDraw or SpyroDraw polygon is drawn at the capped place, unrounded, at depth H / (0x1FFFF / 65536). Place and depth are continuous at the threshold. Only the polygon's finished answer changes, after its lookup (`near_model`, `src/platform/common/vcache.c`).
  - Only the divide's overflow counts. A vertex clamped in X, Y or Z alone stays exact (D195, D296), and so do the world, shadows, effects and sprites.
- **OpenPete's other cases** (sunk mobys, double-sided walls, neighbouring textures, Sparx and gems behind Spyro) are absent here, so nothing changed for them. No OpenPete code used.
- **Checked:**
  - Same answers on 8 routes: 3,337 of 114.2 million polygons changed, all near models, no scenery. The strict comparison fails on that count, as it must.
  - Vita3K window grabs (`CAPTURE=1`): gems and sheep match the PS1-style picture; in normal play 6 of 32 (Artisans) and 2 of 31 (Dark Hollow) changed. Two of the Artisans grabs were held against the CPU's replay of the same frames: the same shape.
  - Unit test `vcache_near` and two mutants. Vita3K 796/796 usual shots identical; those replay the primitives on the CPU, so they can neither show this bug nor prove the fix.
  - Gate: host tests ok (1,206 s), `noassets` ok. Run folder: `runtime/autopilot/runs/vita/issue-336-1`. Nothing ran on a Vita, and speed is unmeasured.
- **Left:** a very near model is flattened as on the PS1 while the ground under it stays exact. A renderer's range that crosses a 16 MB boundary was lost, and then the rule didn't apply; fixed in #366 the same day.

### D328. Terrain on the GPU takes its order from the OT slot as depth (#340's design and #355, step 1 of its trial, 2026-12-23)

- **Why:** the terrain's vertices are to be transformed in float on the GPU, so its faces can no longer take their place in the ordering-table walk.
- **Chosen:** opaque terrain is drawn first, each face with its own OT slot as a constant depth. The walk follows in its own order and tests depth without writing it. What went in before the terrain in the same slot counts as one slot farther. Design and go or no-go: `docs/terrain-gpu.md`.
  - `terrain_gpu=2` (place in the walk) and `3` (slot) draw today's triangles this way. The default stays 0 until a hardware run.
  - The key takes two vertex bytes no GPU renderer read, so the vertex keeps its size.
- **Rejected:** OpenPete's true depth with a key image, stencil and moby snaps. On the SGX543 it needs a second terrain pass, dependent reads and depth written per fragment.
- **Checked:**
  - Vita3K window grabs, 8 routes: mode 2 the same as mode 0 in 269 of 270; the other had its text missing and was the same in two reruns. Mode 3 differs in 135, at most 1,296 of 2,088,960 pixels with the perspective fix on; with it off, 2 of 30 differed, and both were the same in a rerun.
  - PC, OpenGL, 13 routes: mode 2 the same; mode 3 differs in 7 pictures, by 1 to 189 pixels. The cause there is depth rounding between two terrain faces in one slot: a trial build with flat depth gave mode 0's pictures. For Vita3K that cause is inferred.
  - Mode 0: 9 Vita3K routes pixel-identical, same answers 0 changed on five routes. Gate: host tests ok (240 s), `noassets` ok. Run folder: `runtime/autopilot/runs/vita/issue-355-1`.
- **Open:**
  - `glDrawElements` drew wrong triangles in Vita3K, cause unknown, so the passes go out as ranges of vertices. Step 3 planned on indexed draws and waits for #367.
  - 20 to 24 more draws a picture. The draw count drove GPU time on the SGX before (D74), so only a hardware run can say what this costs. It is queued.
  - The Vita's shader cache compiles once more after the update, at mode 0 too.

### D329. Step 3 draws the terrain with `glDrawElements`, one draw per class (#367, 2026-12-23, after D328)

- **Why:** #355's indexed draws came out wrong in Vita3K, and step 3's design depends on them.
- **Cause:** Vita3K on macOS. It copies every attribute, from the buffer's start to the draw's highest index, into a 64 MB ring that starts again without waiting for the GPU. Read in its source (92bda548). A test program without game data (`tools/vita/drawpath`) breaks between 59.7 and 66.0 MB a picture, and the game's broken pictures all had more than 64 MB.
- **Chosen:** one draw per class, 16-bit indices in client memory, HP and LP in static buffers: 2.5 draws a picture on average, 5 at worst, and 12.3 MB of copies in the worst level (Artisans). The limit is 21 MB, for three pictures in flight.
  - No attribute pointer past 64 KB into a buffer: vitaGL keeps the offset in 16 bits. No `glDrawElementsBaseVertex`.
- **Not chosen:** `glMultiDrawArrays` over sectors, at least one GXM draw per visible sector (66 on average, 114 at worst). It stays the way back.
- **Checked:** 69 case runs in Vita3K; every repeat gave the same verdict. `src/` is unchanged. Gate: host tests ok, `noassets` ok. Run folder: `runtime/autopilot/runs/vita/issue-367-1`.
- **Not run on a real Vita.** By the code the SGX reads the vertices in place and has no such limit. A 3-minute check is queued.

### D330. Past 1x, land without a high-poly model keeps the original's distance (#354, 2026-12-23)

- **Why:** at 2x and 4x, land vanished and the backdrop showed: Stone Hill's valley from the hilltops, the sea's horizon at the Artisans dock. `DrawLowSectors` dropped every low-poly face nearer than the longer distance, but some land has no high-poly face to take its place.
- **Chosen:** a low-poly face that no high-poly face lies over keeps the original's distance, whatever the scale. The marks are worked out from the level's data after each load (`src/game/terrain_fill.h`), in whole numbers, so every target and a GPU renderer mark the same faces: 7,178 of 83,401 on the disc. They are built over 48 draws, which a new level spends at 1x anyway.
- **Not chosen:** a rule for sectors without high-poly faces only (it left up to 14,720 px missing in Stone Hill); OpenPete's hand-made table of 287 faces (258 of them are marked here too).
- **Checked:** 1x unchanged (same answers `--strict` on 8 routes, 0 of 103.4 million polygons; Vita3K title, pause-ws, pause-ws-wobble and wobble60 identical). The worst placed view in Stone Hill went from 14,711 px (2x) and 15,963 px (4x) to 0. Sweep 5 of 5, 6 mutants caught. The coordinator looked at the pictures. Run folder: `runtime/autopilot/runs/vita/issue-354-2`.
- **Left:** in level 15 (flight), 4% of the scanned cameras still miss 1,000 px or more at 4x, at worst 2.7% of the screen; before, 59%.
- **Side effect:** `dd_free` (#271, the owner's rule) lets a draw over the budget keep a longer distance only while it writes no more than at 1x. The missing land made room for that, so some 60 Hz scenes now hold a shorter distance: toasty60 1.623 to 1.594 on average in Vita3K, one window 2.00 to 1.35; dark-hollow 2.014 to 1.940. The rule is unchanged.
- **Not run on a real Vita.** The A/B (cost of the marks after a load, of the extra faces, and the scale held) is queued.

### D331. With `terrain_gpu=1` the GPU draws the far and middle opaque terrain from per-level buffers (#357, 2026-12-23, after D328 and D329)

- **Why:** step 3 of the OpenPete-style terrain (#340): the game thread stops projecting, fogging and linking the land the GPU can draw, and those faces no longer need the wobble fix.
- **Chosen:** one indexed draw per class, in the first pass of #355 with its slot keys. The CPU skips the claimed faces one by one and still marks them drawn. Near, semi-transparent and changed terrain and the in-between frame stay with the CPU, and so does everything while a level loads, on the title, in cutscenes and credits, with `subpixel=0` or `tex_filter=1`, and when a mesh is missing or refused.
- **The seam:** a hairline showed where a CPU sector meets a GPU one, because two vertices can share a pixel in the vertex cache. Terrain faces the CPU draws beside the GPU's note their vertices (`VcNotes`, 28 bytes a face), and such a corner gets its exact place. Not chosen: naming every corner in the `ow` table (2,048 slots).
- **Counted** (no times): terrain primitive bytes gone net of the notes 54% in Artisans and 67% in Toasty from the level's start, 47% and 62% on the moving routes; 2 to 3 added draws, fewer in all (Toasty 251 to 183); 1.8 MB of video memory; at most 10.6 MB of Vita3K copies.
- **Two aims missed and accepted by the coordinator,** both well short of the drop line: 4 of 35 levels exceed 12,000 vertices a picture (at most 15,049, Ice Cavern; drop at 20,000), and Artisans' wobble-fix records fall by 36% on the moving route (aim 45%, drop under 25%). Step 4 reports both again.
- **Checked:** mode 0 is the default and pixel-identical on 9 Vita3K routes, same answers `--strict` on 8 routes; traces and saves the same in modes 0 and 1 in all 35 levels; sweep 5 of 5; the coordinator compared window grabs of four levels. Gate PASS. Run folder: `runtime/autopilot/runs/vita/issue-357-1`.
- **Left:** Tree Tops, Twilight Harbor and Metalhead save almost nothing yet (steps 4 and 5). The draw-distance limiter sees less work in mode 1 and may hold a longer distance, so comparisons need `dd_budget=0`.
- **Not run on a real Vita.** Default 0 until the hardware A/B, which is queued.

### D332. The Vita session of 2026-12-23: the depth order is cheap, the fill rule costs time, #225 gains nothing (#355, #354, #259, after D328, D330 and D322)

- **Run:** the owner's words in the coordinator's conversation: "Test on vita 192.168.2.20". `runtime/autopilot/runs/vita/hw-1223/session.sh` ran the three queued scripts unchanged after kh1's session, 13:35 to 15:43: 34 runs, all ended at `frames=`. The eboot installed before (SHA-1 ee6917ac) was put back, READBACK IDENTICAL. Logs: `logs/hw-vh355*`, `logs/hw-vh354*`, `logs/hw-vh259*`.
- **#355, terrain ordered by depth: passes, the GPU even gains.** Limit: at most 1.0 ms a picture more.
  - Artisans, virtual vblanks, three runs a mode (within 0.01 ms): GPU 6.88 ms a picture with mode 0, 6.61 with 2, 6.60 with 3; worst window 8.40, 7.88, 7.89.
  - Toasty, real time, one run a mode: GPU 6.37, 6.09, 6.09 ms, late vblanks in Toasty itself 45, 54, 64. Over the whole route, late vblanks per 300 21.5, 21.9, 22.1 and the walk 4.71, 5.09, 4.86 ms. One run a side can't tell a small loss from chance; #357's A/B has two.
  - Captures were not compared: this session took no pictures.
- **#354, the fill rule: stays, but costs time on every draw past 1x.** Three runs a side, within 0.1 ms.
  - Artisans at 4x: game thread 12.81 to 13.33 ms a vblank, all of it the environment (4.42 to 4.91). It still fits the 60 Hz frame there.
  - Title screen at 2x: the environment takes 1.4 ms more a draw, and the slowest window falls from 50.4 to 45.9 pictures a second.
  - The primitives barely grow (0.3 to 0.5 KB), so the time goes into deciding. #368 makes it cheaper after #358 (same file).
  - Not chosen: taking the rule out. Without it land is missing.
- **#225 (D322), the walk's lookups without divisions: no gain.** Artisans game + OT 9.74 to 9.79 ms a vblank, three runs a side with a spread of 0.00. Toasty in real time, two a side: 1,477 and 1,503 late against 1,530 and 1,501. Vita3K's counters had shown less work: a counter is not a time. The change stays for now, since #358 is editing `vcache.c`; taking it out again is on #259.
- **No default changed.** Not run: #357's A/B, #367's draw test and #288's sleep check, which wait for the owner's yes.

### D333. Moving terrain and the in-between frame on the GPU (`terrain_gpu=1`, #358, after D331)

- **Chosen:** a sector the game moves, recolours or retextures stays on the GPU. The faces that name a changed vertex or colour go to a small dynamic pool; the others stay in the static buffer. The presenter claims sectors with its own camera and shares the pools. Moving vertices aren't blended, as on the CPU path.
- **Why only the changed faces:** a light changes 3 to 24% of a sector's vertices in most levels, and sending whole sectors cost more than it saved (Tree Tops net -53%, now +22%).
- **Buffers in flight:** four pools and four atlases, each refilled only 3 swaps after its last picture. That is what vitaGL's own circular pool relies on. Only a hardware run can show it holds on the SGX.
- **Counts, 35 levels at 4x:** terrain bytes net of notes and uploads down 66% (step 3: 59%), Tree Tops 22%, Twilight Harbor 30%, Metalhead 56%. Counts, not times.
- **Checked:** gate PASS; mode 0 pixel-identical on 9 Vita3K routes and the same answers on 8 of 8 at 1x and 2x; game state the same in modes 0 and 1 in all levels at 1x and 4x; the sweep in both modes; 1.6 million comparisons for stale terrain, 0 stale.
- **Accepted misses:**
  - Six levels pass 12,000 vertices, not four (at most 15,049; all under 20,000).
  - Artisans' wobble-fix records are down 42% on the moving route, not 45%. The rest is near and wall faces (#359).
  - No picture is known to show vertices that move, only colours. The unit tests and the stale check cover them; #359 owes the picture.
  - Far towers get a strip of low-poly land beside them, since step 3 (#370).
- **Default stays 0** until the hardware A/B (`runs/vita/issue-358-1/hw-session-358-1.sh`).

### D334. The fill rule transforms and visits only its marked faces (#368, after D330 and D332)

- **Chosen:** past 1x, a sector listed only for its marked faces is transformed and visited for those faces alone. Same faces, same ordering-table places; 1x unchanged.
- **Why:** D332 measured the fill rule at about 0.5 ms a vblank past 1x, and in #354's hardware logs that time follows the extra vertex records. Counted on the host: the rule's own vertices down 83% on the title and 66% in Artisans, its face visits 91% and 83%. Counts, not times.
- **What moves:** the vertices left out also leave the wobble fix's vertex cache, where they shared pixels with drawn ones. So past 1x up to a third of the high-poly terrain polygons get slightly different sub-pixel corners, on the title mostly those they had before #354. The strict same-answers check therefore fails at 2x and 4x (5 to 9% of polygons, about half of that only the cache's slot number); with the left-out vertices put back it shows 0 changed on 8 of 8 routes.
- **Pictures:** Vita3K window grabs at 2x (four routes) and at 4x (Artisans, Stone Hill): at most 0.12% of the pixels move by more than 48 of 255, edges by a pixel or two, nothing missing.
- **The draw-distance limiter** counts records, so it can hold a slightly different distance: 3 of 356 software-renderer shots differ with it on.
- **Not chosen:** still caching the undrawn vertices (0 changed answers, but no vertex work saved; `same-answers.patch` in the run folder); per-sector vertex lists made in `fill_build` (stale if a level changes its faces, 4 KB).
- **Checked:** gate PASS; 1x 0 changed on 8 routes; `tests/lod` with 6 new mutants; the sweep 5 of 5. Not run on a Vita: the A/B is `runs/vita/issue-368-1/hw-session-368-1.sh`.

### D335. Near faces and walls on the GPU (`terrain_gpu=1`, #359 with #370, after D333)

- **Chosen:** the GPU draws all opaque terrain of a level, in the game's frame and the in-between frame. A face under zsum 0x2000 is cut into the game's own 2x2 or 4x4 pieces, each with its own slot and its part of the finer texture, and the hardware clips them. Whoever draws the frame picks the faces with its own camera; the renderer makes the pieces once per pool filling, with their textures in one 512x512 atlas under the 3-swap rule.
- **Why pieces, not whole faces:** one slot for a whole face puts it on the wrong side of Spyro in 812 of 2,786 lists on the Stone Hill route.
- **Without room:** no free texture place shows the 32x32 texture in the right order; no room for the pieces gives the sector to the CPU. Neither happened in any run; tests force both.
- **Still the CPU's:** semi-transparent faces (6 levels), a sector whose faces changed, loads, the title, cutscenes, the credits, `subpixel=0`.
- **#370:** a low-poly face goes by its farthest corner, as in `DrawLowSectors`. The strip beside Metalhead's towers is gone.
- **Also fixes a fault of D333:** with every sector drawn and the last one moved, `terrain_gpu=1` could refuse the index list and draw no terrain (08bcb5b0). A refused list now counts as `lost`, and the CPU draws the next pictures.
- **Counts, not times:** in Vita3K the CPU's opaque terrain is down to 3 or 4 records a vblank on four routes. Over 35 levels at 4x, net of uploads, 97% of the bytes and records are gone (step 4: 66% of the bytes); the lowest is Tree Tops, 50%. That table is from before 4a4369e6.
- **Checked:** gate PASS; mode 0 the same answers on 8 of 8 routes at 1x and 2x, and pixel-identical on 9 Vita3K routes (796 shots, 66 window grabs); game state the same in modes 0 and 1 in all 35 levels; the sweep in both modes; 18,413 near faces against the game's own pieces, 0 missed.
- **Pictures, mode 1 against 0:** near textures straight where mode 0 bends them; no stray wedges with the camera inside a tree or wall, and no torn floor in Twilight Harbor. No hole or crack found that mode 0 doesn't have.
- **Accepted misses:**
  - Six levels pass 12,000 vertices (at most 17,107, Ice Cavern at 4x; all under 20,000). Added draws are at their limit, 6 of 6.
  - 272 of 30,929 pieces are one slot off, about as many as whole faces (0.7 to 0.9%).
  - `GridCorrect`'s shift of inner points isn't copied, so some texels sit a pixel or two off.
- **Open, only hardware can settle:** whether the SGX clips faces through the camera as Vita3K does. The W clamp stays on, gxm's default; Vita3K ignores it. A second VPK has it off.
- **Default stays 0** until the hardware A/B (`runs/vita/issue-359-1/hw-session-359-1.sh`). It compares modes 0 and 1 with all of steps 3 to 5 in, so it answers #357's go or no-go question for the code as it is now.

### D336. With `terrain_gpu=1` the land has a draw distance of its own (#360, step 6, after D335)

- **Why:** `lod.c` had one distance for everything, so the mobys' bytes also held back land that writes almost none.
- **Chosen:** in a draw whose terrain the GPU has, the land uses its own scale and the mobys keep today's rule. All faces of a sector share one distance, water and glass included.
  - **Time:** the mobys come back first, then the land. The Vita's automatic budget may fall from 48 KB to 2 KB, but only after 4 late frames in a row.
  - **The GPU:** `LOD_GPU_VERTS`, 20,000 vertices, one number and **not measured**. From 7/8 of it no distance grows, whatever the CPU saves.
  - **Steps:** up 1/32 of 1x a draw, down 1/16, never by halves. At most 0.16% of the picture changes in a tick.
  - **30 Hz logic** keeps the 2x cap, because nothing measures those draws' time. Fog levels stay at 1x (D320).
- **Mean distance, 30 levels, 4x asked, 48 KB budget:** 1.14x with 0; 2.53x after step 5; now 3.50x for the land and 2.53x for the mobys. Distances, not times.
- **What it looks like:** a far moby can be in its simple model before land in full detail. In 70 matched pictures the most is 0.51% of the picture (Dream Weavers), and 19 show no difference. Two pictures were sent to the owner on 2026-12-24; `LOD_GPU_OWN 0` ties the two distances together again.
- **Limits at the longest distance:** 17,140 vertices, 6 added draws, 5.5 MB of video memory, 12.1 MB of Vita3K copies.
- **Checked:** gate PASS; mode 0 the same answers on 8 of 8 routes at 1x, 2x and 4x, and pixel-identical on 9 Vita3K routes; game state the same in modes 0 and 1 in 35 levels under four limits; the sweep in both modes; every level drawn with all its land sent back to the CPU at 4x, with room left in the buffer; 14 new mutants.
  - Same answers and the sweep ran on 5d317941. After it only the Vita's budget rule, its test and docs changed.
- **Open:** two views with the camera inside a wall or rock differ over a large area; which one the PS1 shows wasn't checked.
- **Not chosen:** raising the mobys' distance too. Their bytes are real.
- **Default stays 0.** Its A/B (`runs/vita/issue-360-1/hw-session-360-1.sh`) comes after #359's.

### D337. The verdict on terrain on the GPU: keep it, off by default, until the Vita has measured it (#340, after D336)

- **Verdict:** (a) of #340. Steps 1 to 6 stay in as `terrain_gpu=1`, default 0. Everything the host and Vita3K can settle has passed (`docs/terrain-gpu.md`, section 6). Whether it is **faster** isn't known.
- **What it gives:**
  - Straight near textures and no wobble on land, by construction.
  - No stray triangles with the camera inside a wall or a tree.
  - Land at 3.50x on average instead of 1.14x under the same byte budget.
  - The CPU's opaque terrain down to 3 or 4 records a vblank on four routes.
- **What it costs:** up to 17,140 vertices and 6 more draws a picture, 5.5 MB of video memory, and byte-for-byte checks that can't judge its pictures.
- **Missed thresholds:** six levels pass 12,000 vertices (all under the drop line of 20,000).
- **What turns it on:** #359's hardware A/B. Game thread plus walk at least 2.0 ms a vblank less, the GPU's worst window at most 11 ms, no more late vblanks, and faces through the camera drawn right on the SGX. **What drops it:** under 1.0 ms with no clearly better picture, or over 13 ms.
- **Next:** #373, a design only, for mobys, Spyro, shadows, glows, particles and the sky. Nothing of it is built before those numbers are in. #329, #347, #348 and #351 stay behind it.

### D338. The sky goes to the GPU after the terrain; mobys, Spyro and the effects stay on the CPU and hand their exact corners to the walk (#373)

- **Design:** `docs/moby-gpu.md`. Nothing is built and no speed gain is proven.
- **Why the hand-over:** on hardware logs, turning the wobble fix off halves these classes' game-thread time and takes about 70% off the walk. The fix files every exact place in a table keyed by screen pixel, and the walk looks it up on another core. A face that names its own corners needs neither, adds no draw, vertex or video memory, and can't pick another vertex's place.
  - Those runs also turned the perspective-correct drawing off, so not all of that is there to win. The Spyro step (#375) measures it.
- **Why the sky:** 27 to 30% of the polygons on the measured routes, static, untextured, one slot, and the game reads nothing it writes (#377).
- **Why not GPU mobys now:** not the order. One key a face reproduces the PS1's order (measured, 35 levels). But every frame's positions take up to 6.5 MB a level, a draw a moby breaks Vita3K's copy limit, and 6,800 more vertices on the terrain's 17,140 pass a line nobody has measured.
- **OpenPete** (f5ec9f6f) keeps these classes on the CPU too, with float places handed on as triangles.
- **Order of work:** #375 (Spyro), #376 (regular and specular mobys), then shadows, glows and the dragon ring (#329, #348), then lit mobys and the portal sky (#347). These need no hardware result to start. #377 waits for the terrain's A/B.

### D339. With `handover=1` the walk reads Spyro's corners from his own draw (#375, step 2 of D338)

- **Why:** each of his vertices was filed in the wobble-fix table under its pixel and looked up again on the other core. 16% of his corners shared a pixel with another point and were drawn at the whole pixel.
- **Chosen:** the draw keeps each corner's exact place in a set tied to its records by two head words in the record pool, and each record names its corners in two words in front of it. The set is good while its head is there, however often the list is walked. Without room, or with names that don't fit, the polygon is looked up as before, and counted. All those counts were 0 on every normal run.
- **What goes:** all his table records (1.34 million on route S) and all his lookups, in both frames. The perspective work stays.
- **A triangle dropped for having no area pins its two corners that share a pixel**, if it would face the camera at the exact places. Without this, cracks opened along his wings and neck. It takes back 2.3% of his corners; 14% of all now move to their exact place.
- **Others change too, towards what they usually get.** No glow, shadow or flame leaned on his points. A grid corner the game moves is drawn at its own projection in 98% of cases (#183); Spyro's records broke that where he shared a pixel or filled the frame's order log. Without them it holds more often. The largest case, 37 px on a floor corner, leaves no gap or overlap in either mode, and the floor's edge is straight with 1 and kinked with 0 (route S, reports/375-1b.md).
- **Fixed before the merge:** the room check wrapped around in a pool already past its limit (5b584443, main). Not reached on any run.
- **Checked:** gate PASS; with 0, the same answers on 8 of 8 routes at 1x and 2x and 796 Vita3K pictures the same; with 1, traces, saves and the draw distance the same as with 0; the sweep in both modes; the record pool at most 156 of 1,024 KB over 35 levels at 4x.
- **Off by default.** Its hardware A/B (`runs/vita/issue-375-1/hw-session-375-1.sh`, about 45 minutes) needs the owner's yes. At least 0.15 ms off Spyro's line without a slower walk means it pays; under 0.08 ms it is for correctness only.
- **Next:** #376 (regular and specular mobys) doesn't wait for that run: it also closes #351, which is about correct places, not speed.

### D340. With `handover=2` the regular and specular mobys hand their exact corners to the walk too (#376, step 3 of D338)

- **Chosen:** each `MobyDraw` or `SpecDraw` call opens one range in the set of the record pool it writes into, and each moby asks for room. Without room it is looked up as before, and counted (0 on every normal run). A sprite's four corners take its centre's place.
- **What goes:** every table record and lookup of these two renderers, in both frames. On route S the table works out 32% fewer projections and its overflow goes from 56 to 0.
- **One pin rule for all, Spyro too.** A triangle dropped for having no area, which would face the camera at its exact places, has the corners that share a pixel drawn at that pixel, or all three if they lie in a line. #375 left the in-line ones out and a slit stayed in his neck. Open pixels inside mobys at 4x on S: 7.25 million with 1, 6.79 with 2, 8.13 with 2 and no pins. So `handover=1` differs from D339 at those corners.
- **No size limit on the pins:** mobys up to 4 px high make up a quarter of them. The hardware A/B has a side with `handover_pins=0` to show what they cost.
- **Others gain:** shadows were the main users of the mobys' points. Now 13,241 of 18,653 changed shadow corners on H sit at their own exact point (493 before). 45 shadow triangles on S and H lose perspective because their centre has no usable point of its own; #329 with #348 takes that up.
- **#351 is closed by it:** its 31 vertices at a clamped point are 0 with 2.
- **No race:** a set is guarded by its record pool's own join (`psx_walk_join`; `port_present_pres_join` for the in-between frame). The walk's answers per list are the same with the walk on its own thread, inline and delayed (S and H pads, about 9,300 lists each), and ThreadSanitizer reports nothing. PC pictures that didn't repeat under load were a neighbouring vblank's, in mode 1 too. The presenter on a thread of its own was only checked in the code.
- **Found on the way:** a crowded table can bend a wall on develop (#379).
- **Checked:** gate PASS; with 0, the same answers on 8 of 8 routes at 1x and 2x and 9 Vita3K routes the same; traces and saves the same in every mode; the sweep with 0 and 2.
- **Off by default.** Memory: 288 KB for the three sets (72 before). Its hardware A/B (`runs/vita/issue-376-1/hw-session-376-1.sh`, 0, 1, 2 and 2 without pins, about 90 minutes) replaces #375's and needs the owner's yes.

### D341. With `handover=3` shadows, glows and the dragon ring hand over their exact corners too (#329 with #348, step 4 of D338)

- **Why:** the table is shared by pixel, so these faces took other objects' depths and gave theirs away. Moby shadows and particles work in quarter units, so a foreign point was 4 times off and the face lost its perspective.
- **Chosen:** `SpyroShadow`, `MobyShadows`, `GlowsAndSparkles` and `DragonRing` join mode 2's renderers. Each corner goes to the walk at its exact place and depth, without D327's near cap (that is the models').
  - A glow has one entry, its centre, which all its corners name. It keeps its size and stays square to the screen.
  - A shadow corner the renderer moved a line keeps the place it was projected to.
  - A corner behind the eye stays affine (D218).
  - Sparkles are lines, which the walk never looks up, so they are no longer recorded. The draw distance limiter still counts them.
  - Without room, a shadow or glow is looked up as before, and counted (0 on every normal run).
- **What goes:** every table record and lookup of these four, in both frames. With 3, polygons with depths 4x apart and invalid projections near: 0 for all four. That closes #329 and #348.
- **Others gain:** `PortalFace` and `PortalSkyPlain` had taken sparkles' and glows' points on S (up to 2.99 px off); now their corners fit the frames before and after. A terrain corner on H no longer jumps 7 px for one frame.
- **Seen in pictures:** a dark wedge cut out of a fairy's glow is gone (0 and 2 have it); the rest is shadow texture, about 1 px of ground texture, and edge pixels.
- **Height above the ground is the same as with 2.** Far shadows on S (over 2,500 units) measure 46% behind the terrain at their pixel in both modes. The measure can't tell a hidden shadow, or one standing on something else, from a wrong one, so this is neither explained nor shown to be a fault.
- **Checked:** gate PASS; the same answers with 0 (1x and 2x), 1 and 2 on 8 of 8 routes; 9 Vita3K routes the same with 0; traces, saves and the limiter's values the same; the sweep with 0 and 3; `test_vcache_hand` with mutants 20 to 23.
- **Off by default.** Its hardware A/B (`runs/vita/issue-329-1/hw-session-329-1.sh`, 0, 2 and 3 from one VPK, about 70 minutes) replaces #376's and needs the owner's yes. #376's extra sides (1, and 2 without pins) are only worth a run if 2 doesn't pay.
- **Next:** lit mobys and the portal sky (#380, #347).

### D342. With `handover=4` the lit mobys hand over their corners too; the portal sky stays in the table (#380 and #347, step 5 of D338)

- **What they are:** `LitDraw` draws the shaded models without a texture: gems, metal pieces, and the HUD's letters, counters and icons.
- **Chosen:** each lit moby reserves room for its worst mix of faces and hands its corners to the walk with its records, at the model's own screen offset (a HUD model has its own). D327's near cap and D340's pin rule hold as for the other mobys. Near shiny faces are drawn from both sides as one record, so they need no pin. A moby without room is looked up as before, and counted (0 on every normal run).
- **What goes:** every table record and lookup of `LitDraw`, in both frames: 6 to 9% of the table's projections. `EnvDraw` (79 to 83%) and `SkyDraw` (15 to 20%) are nearly all that is left.
- **Seen in pictures:** thin edges of letters, icons and gems; fewer slits inside models (open pixels at 4x on S: 22,457 with 3 only, 5,601 with 4 only). Terrain beside a gem no longer takes the gem's point (largest 38.8 px, one corner at H vb 9924).
- **The portal sky (#347) is not built.** On S 2,245 of 198,109 polygons are affine, and none is more than 4 colour levels wrong. It would need its own native-record path. The measuring found another fault that can be seen, a cut corner with another point's depth (horizon at vb 6710): #381.
- **Checked:** gate PASS; the same answers with 0 (1x and 2x), 1, 2 and 3 on 8 of 8 routes; 9 Vita3K routes the same with 0; traces, saves and the limiter's values the same; the sweep with 0 and 4; `test_vcache_hand` with mutants 24 to 26.
- **Sizes stay:** at most 4,184 of 8,192 entries and 8 of 16 ranges (Dark Hollow), so `VC_HAND_RANGES` can't be halved safely. (Over all 35 levels more, up to 6,252 at 2x and 9,640 at 4x: D344.)
- **Correction (2026-12-25, found by #378's worker, checked by main in `src/platform/linux32/tour.c` and the run logs):** the "35 levels at 4x" behind D339 to D342 (#375, #376, #329, #380) were never a tour of the levels. `--tour levels` only unlocks them: that run stays in Artisans, and without `--tick60` and a draw budget it draws at 2x at most (`scale_top`, `src/game/lod.c`). So those decisions' counts, room figures and picture checks hold for Artisans, Toasty, Stone Hill, Dark Hollow and the demo. What did cover every level with the hand-over on is the sweep (every level transition at the owner's settings): no crash and every step through. A set without room falls back to the table and is counted. The 35 levels themselves were checked in #382 (D344). The terrain's tours (D331 to D336) and D338's did visit all 35 (`--tour 11,12,...`; their logs show it).
- **Off by default.** Its hardware A/B (`runs/vita/issue-347-1/hw-session-347-1.sh`, 0, 3 and 4 from one VPK, about 70 minutes) replaces #329's and needs the owner's yes. The hand-over is now complete: all five renderer groups of D338 are in.
- **Next:** #378 and #379 (the table and its log running out of room, with today's defaults), then #381.

### D343. Every projection has a place in the wobble fix's order, so a crowded frame no longer tears (#378 and #379)

- **The faults, with today's defaults (`handover=0`):** a moved corner is found by counting places in the order a frame's points were projected (`derive_place`: a + b - o). In a crowded frame that count was off:
  - past 8,192 projections the order log is full, and an entry whose places all lay past it kept its last place from an earlier frame;
  - a projection that found no free slot (it went to the overflow, or had no entry at all) took no place, so every later place moved up by one;
  - only the sky's lookups read the overflow.
  The corner then went to another point: torn floors, up to several hundred pixels off, in the picture itself.
- **The rule, in four parts:** (1) a projection in the overflow takes a place that names its overflow entry; (2) one with no entry takes a place that names nothing (`LOG_NONE`), and a corner whose place names nothing stays on its own pixel; (3) a corner on the pixel of a projection with no entry is not derived, because it was projected and only has no entry (a bit a key by hash, `Table drop`, 8 KB, made the first time a table has one; no memory: no corner is derived in such a frame). The places past the log are indexed with the log's own, and every polygon's lookup reads the overflow in a frame that has one. (4) In a frame with such keys the place of a corner the world's grid moved depends on its pixel key alone (`moved_place`, the record its renderer keeps, #229), so two polygons that share it always agree; not where that record is ambiguous, and not beside a corner behind the eye (#266; only a unit test covers that, no walk shows it).
- **A first version (`93018fa4`) was held back after its gate had started.** It read past the full log without parts 1 to 3 and made holes in the ground that develop doesn't have: level 51 at 4x (vblanks 9478 and 9777), 52 at 4x (7358), 62 at 2x (7528 and 8852). Its checks were too narrow: they classed every polygon that changed, but only over tours that stand still or fly, not a walk against a build that never runs out.
- **A second version (`1f81b70c`) was held back too.** It had no part 4: a quad that could find a corner drew it at its place and its neighbour, with another corner missing, left it on its pixel. In level 51 at 4x that tore 146 edges open that develop and the reference have whole, by up to 5.7 pixels. The two measures judge each polygon alone and passed it; the third one now counts torn edges.
- **Checked against develop (`f5881f54`) and a build with room for everything, every picture of a 60 s walk in each of the 35 levels (4x with 60 Hz logic, 2x with 30 Hz logic and in-between pictures):** in 116,397 pictures at 4x, 116,413 at 2x and 13,430 at 1x (four levels) none is worse by pixels or by polygons. Pictures with 100 or more wrong pixels: 7,251 to 794 at 4x, 2,514 to 158 at 2x, 69 to 2 at 1x. The coordinator's own run of six level-scales (own build of the commit) gave the same lines as the worker's.
- **What it leaves torn, accepted:** 6 edges in 5 pictures that develop and the reference have whole: level 22 at 4x, vblanks 7140 and 7396 (7.4 and 7.6 pixels; 53,709 wrong pixels to 490, 48,903 to 426), level 53 at 4x, vblank 9682 (3.5; 56,827 to 0), and level 53 at 2x, vblank 9674 (two, 3.5; 26 to 7) and in-between 9546 (1.8; 0 and 0). The coordinator looked at all five: no hole; in level 22 a dark ledge line ends about 15 pixels early, in level 53 nothing shows. There no key is dropped but the log is full, and a polygon isn't told the place its neighbour found (level 22), or two lookups differ on a pixel with several points (level 53). A wider rule closed nearly all of them in a trial, but the reference then calls 34 other pictures worse. In the six polygons of level 53 checked so far the terrain's own vertex stage in C, which uses neither, gives the wider rule's place to 0.01 pixel and the reference is 4.6 to 12.7 pixels off: #386 takes that rule, with a second reference.
- **Threads:** ThreadSanitizer on level 62 at 2x (623 projections without an entry) and 51 at 4x: 0 reports with `handover=0`; the control with a race put in, 874. With `handover=4` 51 at 4x gives 3, a race of the hand-over's own that #382 fixes.
- **The native-draw check in the i686 container** differs in 219 of 7,043 calls in levels 43 and 44 (develop 217) and 884 of 20,576 in 62 at 2x (develop 844); the walk check is the same.
- **What is left** is mostly perspective lost in a full frame (#383) and, in level 51 at 4x, the vertex table itself being full (up to 2,109 points a picture have no entry).
- **The lasting check is `tools/vcache_check.sh`** (`docs/host-build.md`): run it by hand before any change of `vcache.c` is merged. It fails on the first version. It isn't a ctest: it needs the disc's files and three builds of the host.
- **Cost, counted, not timed:** a frame in which every projection has an entry does one test when its order is indexed and one when a table starts.
- **Next:** #382 (the hand-over in the 35 levels), then #383 and #381.

### D344. The hand-over is right in all 35 levels: twin vertices are pinned together, and its set-up no longer races (#382)

- **Checked in every level at 2x and 4x (4x with the draw budget lifted), `handover=4` against 0:** 115 million handed polygons, no corner that isn't the model's own, and the same game state, traces and saves in all 70 pairs. This is the check D342 was missing: its "35 levels" had stayed in Artisans.
- **Twins:** a model can hold several vertices at one point. When a face of it was dropped, only that face's own vertex was pinned to its pixel, which left a slit beside it (level 30 vblank 8912, level 60 vblank 7520). From `handover=2` on, every vertex of the model with the same pixel and exact place is pinned with it (`psx_vc_hand_twins`). Models over 256 vertices are left out and counted. With 0 and 1 nothing changes.
- **A race of the hand-over's own:** `hand_begin` wrote its set's base and size every frame while the walk's thread read them. The values were always the same. Now they are written once, when a set gets its pool. ThreadSanitizer: 17 reports before, 0 after.
- **Sizes:** at most 6,252 of 8,192 entries at 2x. At 4x with the budget lifted 9,640 in level 52 and 8,442 in 53; the next is 51 with 7,729. A model without room is looked up in the table as before and counted, and nothing showed in the eight frames compared. At most 8 of 16 ranges and 23,635 of 262,144 pool words. The sizes stay. Since #387 the log's line says how full a set got in each window and which limit refused.
- **World edges that don't meet:** at 4x 59 only with 4, 5,091 only with 0, 3,619 with both (of 79.8 million). They are older than the hand-over: #386. A face culled on whole pixels: #385.
- **On #378 (D343), a 60 s walk in the seven telling level-scales (14, 43, 50, 51 and 62 at 4x, 52 and 62 at 2x; `tools/vcache_check.sh`):** with 0 every list is byte for byte what it was. With 4, against the code before with 4, no picture is worse by pixels or by polygons. Of the edges the check pairs by their corners' pixels 5,416 closed (1,831 of them real common edges) and 354 went from under 1 pixel apart to 1.0 to 1.5: none of those is a common edge of two faces, only different points on one pixel. The coordinator looked at the widest three of each level-scale: nothing to be seen.
- **The hand-over also gives the table room:** level 51 at 4x has 449 pictures with 100 or more wrong pixels with 0 and 12 with 4, against the same reference (#391).
- **It is a picture fix too (added 2026-12-26):** the world's grid can move a ground corner onto a pixel where a model has a vertex, such as the tip of Spyro's tail. With 0 the ground then takes the model's point or stays on the pixel. In five walks the terrain's own vertex stage in C, which uses neither, judged the 674 land polygons that 0 and 4 place 4 pixels or more apart: 650 are where 4 puts them, none where 0 does, 3 fit both, 21 are undecided. One such place is a visible slit in the grass at the default 2x (level 52, vblank 8238).
- **With 4 nothing is left of the perspective lost in a full frame:** 794 and 158 wrong pictures (4x and 2x) with 0, 1 and 0 with 4, so #383 and #391 wait for its verdict.
- **What 4 uncovers was an older fault, fixed in D347 (#399, 2026-12-27):** over the 35 levels at 2x and 4x (190,717 pictures against the terrain's vertex stage), 4 opened land of 20 px or more in 476 pictures that are whole with 0, 100 px or more in 34. The largest that show, 25 at 2x vb 7056 (8,299 px), 25 at 4x vb 7225 and 51 at 4x vb 8914, are near pieces the game's last split had dropped by their whole pixels. With 0 a wrongly placed corner next to them happened to cover the spot. With D347's rule and 4, 25 at 4x goes from 74 pictures with a hole of 100 px or more (492,040 px) to 21 (80,794 px, 56,728 of them open without the wobble fix too), and 51 at 4x from 2 to none.
- **Still off by default.** On a real Vita, Artisans, the game's own work a frame was 10.25 ms with 0, 8.87 with 3 and 8.44 with 4 (six runs, spread 0.03 ms). No verdict before Toasty's runs and real pictures, and the logs name levels 10 to 14 and 20 only, so what a Vita draws in 52 and 53 isn't known.

### D345. The ground's moved corners are found by the frame's order, behind `grid_corner` (#386)

- **The fault, with today's defaults and with `handover=4`:** `GridCorrect` moves some points of a near face's grid on the screen: the centre of its 3x3 points, or the four inner ones of its 5x5. The wobble fix finds a corner by its pixel. When a model's point or a neighbour's corner lies on the new pixel, the ground took that point and its depth. Quads that share the corner could also disagree, and tore.
  - The clearest case is level 12: a blue wedge runs from the pool across the meadow. At 4x it stands there for 54 pictures in a row (vb 7579 to 7632), with a corner up to 510 px off, and for two more (9137, 9138). At 2x it does so for 41 and 36 pictures in a row (vb 7594 to 7634 and 8288 to 8324), up to 539 px off. `handover=4` changes none of these 133.
  - In 13 at 4x the top of a wall folds down over the wall in four pictures (vb 8483 to 8490, 301 px).
  - Smaller ones: a slit in 52's grass (2x, vb 8238), a hole in 23's tower wall (2x, vb 7540), a slit in 23's water (4x, vb 6890, with 4 only) and a bent floor in 62 (4x, vb 8856, #389).
- **The rule:** the renderer already names a moved point under its new pixel (#229). A quad's corner on such a pixel is that point when two of its other three corners were projected exactly where the grid's order has them, and the third is not another point of that grid. (A grid's points are projected one after another, and its pieces are always written t, t + 1, t + w, t + w + 1.) No depth is compared. Where the order doesn't show it, the corner is found as before.
- **A full table (level 51 at 4x):** a corner the table had no room for counts as in place, and none is taken where the new pixel itself is such a key. Without the first part, two of the four quads round a point found it and two didn't: 1,489 pixels of holes that develop doesn't have. The count of opened and closed pixels found that, no unit case did. It has cases and mutants now (64, 65).
- **A judge of its own:** neither the wobble fix nor its check's reference knows the right place, because both look a corner up by its pixel. The terrain's vertex stage does (`terrain_gpu=1`), in C on the host. Every point the rule moved by 1 pixel or more in the 35 levels at 4x and 2x, with `handover=0`, judged over all the quads it is in:

| level-scales | points | at the rule's place | at both | only the rule's depth fits | of two minds, both depths fit | at today's place | open |
|---|---|---|---|---|---|---|---|
| the twelve telling ones | 10,973 | 10,775 | 7 | 64 | 25 | 0 | 102 |
| the other 58 | 26,733 | 25,928 | 90 | 361 | 39 | 9 | 306 |
| **all 70** | 37,706 | 36,703 | 97 | 425 | 64 | 9 | 408 |
  - At today's place, all nine looked at: in six the rule is right after all. The tool had taken another point close by for the ground's; in one of them a hole of 359 px closes (31 at 2x, vb 8424). Three are undecided: the two places lie within 2 px of each other and only the texture's grain changes (11 at 4x vb 8173, 61 at 4x vb 7799, 61 at 2x vb 7778).
  - Of two minds: two of the grid's points share the pixel. Five looked at: in two of level 10 (13 px) the rule is right, both points are corners of one quad and each gets its own. In three of 52 one quad of four is moved wrongly (see what is left).
  - Open: the stage has no such face there, and both depths fit. The three that moved most (43 at 4x, 46 to 70 px) look right with the rule: the ground's stripes have a kink without it.
  - An earlier count, a quad at a time, had a few at today's place. Where the stage has no face of that quad, it had taken any face's corner on the pixel, also a nearer one's (62 at 2x, vb 6930: that corner 942 deep, the quads' others 1,819 to 1,959, the rule's 1,893).
- **What the stage couldn't judge** (added 2026-12-28): pictures in stretches where it has none. At 4x these are all the in-between pictures (5,529 of 116,397; the logic runs at 60 Hz there and makes one only where it drops to 30 Hz) and some of the game's own. 1,100 polygons with a moved corner are in such pictures, 547 at 2x and 553 at 4x. Their points stand under "only the rule's depth fits" or "open".
- **Corners that are only unknown are good evidence:** in level 51 at 4x, 1,054 moved corners were taken with none of the other three really found in the order. The stage has 1,053 of them at the rule's place, and no face for the last.
- **On the screen, the 35 levels at 4x and 2x:** of 232,810 pictures none is worse against both references, by pixels, polygons or shared edges, at `handover` 0 and 4. Slits closed: 90,385 px in 1,923 pictures (33,577 px in 574 of the twelve telling walks). Opened: 159 px in 30 (57 px in 27 of the twelve, 8 px at most, looked at: a ledge's edge a row lower, no hole). The largest is 100 px (25 at 2x, vb 9686), a slit that is there today and gets 10 rows longer in one in-between picture: today a wrongly placed corner covers its top by chance.
- **Torn edges, judged by the stage one by one:** over all 70 level-scales the count has 1,419 edges newly torn and 11,345 healed (`handover=0`). Of the 1,419, 46 are really torn, in 26 pictures and by 6.9 px at most; 1,298 never were a common edge (two points on one pixel); 75 are undecided. No slit opens in any of the 26 pictures. Of the healed ones 10,461 were really torn before.
- **What the stage couldn't judge:** pictures in stretches where it has none (menus over the game, result screens, GAME OVER). At 4x these are all the in-between pictures (5,529 of 116,397; at 4x there are in-between pictures only where the logic drops to 30 Hz) and some of the game's own. 1,100 polygons with a moved corner are in such pictures, 547 at 2x and 553 at 4x. Their points stand under "only the rule's depth fits" or "open".
- **The rule and `handover=4` belong together:** with 4 the rule still closes slits in 1,277 pictures. 4 alone opens slits of 20 px or more in 20 pictures; with the rule 8 of them close and 12 stay (up to 48 px with 4 alone). In two of the 12 (62 at 4x, vb 8931 and 8945) no hole can be seen, the other ten are looked at now (#385, 2026-12-27). In none of them is a corner the hand-over places wrong. Seven show a line 1 px high, or a row of dots, along an edge: in six the game itself leaves out a sliver of a face, and in the seventh (64 at 2x vb 9532) a neighbour's corner stays at its pixel's centre. In two (13 at 4x vb 8364, 60 at 4x vb 8154) nothing shows. The tenth, 25 at 2x vb 7056, is a real hole of 8,586 px: near pieces the last split dropped, fixed in D347 (#399). So 4 shouldn't become the default without `grid_corner`. In vb 8931 with 4, the gold crest on Spyro's head has a gap where it is one line with 0 (#385).
- **Not taken:** the named place in every frame by its pixel alone. A key doesn't say whether a polygon's corner is the moved point or one really projected there: it was right in 333 of 650 test corners, the rule's first version in 650.
- **Behind a switch,** on by default since D348 (`grid_corner=0` in the config file or `VC_GRID_CORNER=0` on the host turns it off). With 0 every list is develop's, by hash, at `handover` 0 and 4. The work, in counts: an ordinary frame at 2x (levels 10, 12 and 20) tests the corners of 460 to 657 ground quads against a small bit set. 35 to 41 pass, which adds 17 to 19 lookups to 3,339 to 5,620 and 118 to 192 steps back in the order. At most, in 51 and 62 at 4x: 2,213 and 2,625 quads tested, 149 and 154 passing, 652 and 550 steps, where a frame has up to 17,476 and 14,692 lookups. It isn't timed on a Vita; D348 made it the default before that run, at the owner's wish. The hand-over's default still waits for it.
- **ThreadSanitizer:** three runs with the rule on (51 at 4x with `handover` 0 and 4, 62 at 2x) report nothing; the control without the wait reports 316 races.
- **The walk checks count more with it, and that is the check's own doing:** `--walk-check` on 43 and 44 has 492 differing packets with 0 and 22,970 with 1. PsyCross's walk reads copies of the packets, so the cache doesn't know their renderer and leaves the rule out. Compared corner by corner: the reference is the same in both runs, all 492 are still there, and no corner outside the rule's quads changed. 52,680 moved corners differ, and 44 others in 19 of their quads, which stay in place and get a better depth or perspective (27 gained, none lost). Told each packet's own address, the check counts 14 with 0 and none with 1.
- **What is left:**
  - **Two corners on one pixel.** 32 of the 46 really torn edges, in 16 pictures of level 20: two of a quad's other corners lie on the same pixel. They count as two hits, though they are one, and the rule moves a corner about 3 px that should have stayed. 5 more, in 4 pictures of 33 and 52, have the same root: two of the grid's points lie on one pixel, and the rule moves one quad of the four that wants the other point (1.4 to 5.9 px). No hole in any of them, at most a few pixels of grain (#395).
  - In the last 9, in 6 pictures, the moved corner is right and a neighbour stays where it is today.
  - A grid's rim corner that shares its pixel is drawn at the pixel's centre, today as well, so an outline can lie a row lower where a spill hid it before (1,011 px in 97 pictures of the twelve walks, most in 52; #392).
  - The near pieces of the last list (`D_8006D5C8`) aren't a grid's: their named place is only asked for when a corner finds nothing (43 at 4x vb 7607, 52 at 2x vb 8996; #393).

### D346. The sky behind a portal is drawn at its clipper's own corners, behind `sky_cut` (#381)

- **The fault, with today's defaults and with `handover=4`:** the game cuts the sky behind a portal at the portal's outline on the screen. A corner made by a cut was never projected, so the wobble fix looks it up by its pixel, and there it can get another point's place and depth. For a frame the horizon behind the portal then tilts, or the portal's edge has a notch. At Stone Hill the horizon beside the pillar is up to 6.2 rows of 1,088 off (vb 6711), and over 1 row in 4 of the 25 pictures from 6700 to 6724.
- **The rule:** the clipper (`src/game/sky_clip_hand.c`) carries each triangle's exact corners through its own cuts. The finished polygon's three corners go into a list by the address of its primitive (`psx_sky_cut.h`, `sky_cut.c`). The walk's look-up asks that list first (`poly_sky`, at the top of `psx_vcache_poly`); a polygon that isn't in it goes the old way. The primitives, and what the clipper hands to the vertex table, don't change.
- **A cut's place:** where the triangle's exact side crosses the outline's line, with the depth at the fraction there. Two triangles that share a side get the same bits, whichever way round each has it.
- **Without a crossing within 8 pixels of the clipper's corner,** the corner is the point of the outline's line nearest to the clipper's pixel, with the depth at the clipper's fraction. That is 1.9 to 3.1% of the cuts. Two other places were tried:
  - the clipper's own fraction along the exact side: up to 7.3 pixels inside the portal, a notch;
  - the clipper's pixel itself: up to 1.4 pixels off the line, a kink in the portal's edge (Beast Makers, vb 12108 and 12111). On the line there is none, and the sky's folds over 1 pixel went from 155 to 87 on three routes.
- **Threads:** the logic draw has two lists that take turns, as the record pools do; the in-between frame has its own. A frame handed to the walk carries its list's number.
- **Counted on three PC routes** (the Stone Hill flight, Artisans at 30 Hz with in-betweens, Beast Makers at 60 Hz; 40,070 pictures, 3,668 with a portal's sky), in PS1 pixels:

| | Flight | Artisans | Beast Makers |
|---|---|---|---|
| Cut corners in view, on the outline today and still on it | 19,369 | 82,513 | 60,101 |
| Off it today, on it with the rule | 2,292 | 9,923 | 11,310 |
| ... by over 1 pixel today | 287 | 907 | 634 |
| Sides two sky triangles share, torn | 0 of 67,045 | 0 of 322,912 | 0 of 336,056 |

  - No corner leaves the outline, and none is more than 0.0054 pixels off it with the rule. Of those that stay on it, 5,842 move along it by over half a pixel.
  - The horizon at Stone Hill is at most 0.2 row off, in all 25 pictures.
  - The sky's cover at 1920x1088: 3,634 pixels of cracks closed, 107 opened, at most 2 in one picture. The two pictures with 2 were looked at: nothing shows, the pixel lies on a backdrop of the same colour.
  - With 0 every polygon is as before, by hash. With 1 every polygon but a portal's sky is, also with `handover=4` and with `grid_corner=1`.
- **The work, in counts for a picture with a portal's sky, average and most.** With 0 there is none of it, but one test of a pointer a polygon.

| | Flight | Artisans | Beast Makers |
|---|---|---|---|
| Triangles looked up in the list | 994/1,401 | 1,062/1,685 | 515/1,636 |
| Vertices worked out | 113/400 | 126/468 | 108/926 |
| Cuts | 149/220 | 151/236 | 99/364 |
| Divisions, both together | 411/690 | 428/805 | 305/1,389 |

  - Pictures without a portal's sky ask too: 623 to 789 triangles on average, each answered by the list's number alone.
  - The most polygons in a list was 1,212; it has room for 2,048. On the Vita the lists take 355,508 bytes, and nothing with 0.
- **Behind a switch,** on by default since D348 (`sky_cut=0` in the config file or `VC_SKY_CUT=0` on the host turns it off). The work above isn't timed on a Vita; D348 made it the default before that run, at the owner's wish.
- **What is left:**
  - A corner can lie past the end of the outline's side, by 3.0 pixels at most on three routes: the clipper cuts at the side's whole line, and its own corner does the same.
  - Seven pairs of sides on Beast Makers looked torn, by 0.94 to 1.36 pixels, and are not. The count paired sides by their ends' pixels and colours. The game's own faces show that six are the outer edges of one star in three pictures: four triangles round a point, all drawn, closed inside. The seventh is a notch in a dark shape's border, and the lighter sky behind covers it.

### D347. The wobble fix keeps the near pieces it draws on the screen (#399)

- **The fault, with today's defaults:** near ground and walls are split a last time, and `SplitLast` drops a piece when the pixels of its three corners are off one side of the screen. A split point's pixel is the middle of its edge's two pixels. The wobble fix draws it at the edge's middle in 3D instead. On an edge that comes close to the camera the two lie far apart: the piece is on the screen, but its pixels' middle is not, and it is missing. In 35 at 1x (vb 7386) that is a hole of 100,020 of 522,240 pixels.
- **The rule, only with the wobble fix on:** a split point is off a side only when both ends of the edge it halves are. A piece is still dropped when its three corners share a side. A piece that is split again keeps its corners' sides in an array of the renderer's own; the in-between frame's copy has another. There is no option: it repairs the default.
- **With the wobble fix off nothing changes:** 88,349 environment draws of develop and of this build compared by the hash of their primitives, records, order slots and work area: levels 25, 35 and 61 at 1x and 2x and in the PS1 mode, route S, and route H at 60 Hz. None differs.
- **No piece in view is dropped now, and here is why.** Off a side, a corner lies beyond the plane through the camera and that side of the screen. That also holds behind the camera: the GTE's quotient h / z stops just under 2 there, so the pixel is the screen's centre plus twice the point's x or y. What lies between points beyond a plane is beyond it too. A unit test follows 1,452,749 pieces in 3D, 444,856 of them with a corner behind the camera: none in view is left out. One thing stays as in the original: it counts pixel 0 as off the screen, so a piece can miss its last PS1 pixel at the left or the top.
- **Counted in all 35 levels at 1x, 2x and 4x,** a 60 s walk each, against the terrain's own vertex stage, holes of 100 pixels or more:

| | 1x | 2x | 4x |
|---|---|---|---|
| pictures | 105,037 | 105,037 | 104,967 |
| with a hole today | 3,455 | 3,471 | 3,097 |
| their pixels | 19,489,548 | 19,701,712 | 14,674,435 |
| the largest | 100,020 | 103,135 | 153,426 |
| closed by the rule | 11,993,202 | 12,105,154 | 7,546,282 |
| pictures whole after it | 1,547 | 1,550 | 825 |
| left | 7,491,969 | 7,592,234 | 7,127,890 |
| ... the original's own | 6,651,620 | 6,760,724 | 3,595,620 |

  - "The original's own" are holes that are there with the wobble fix off as well (45's strip, for one). They stay.
  - The rest after the rule is mostly level 61 (3,391,777 pixels at 4x), where a split point gets a wrong depth (#400, below).
  - No hole of this kind is left: a build that draws every piece the rule leaves out closes not one pixel more, in 89,639 pictures (17 levels at 1x, 13 at 4x).
  - Opened: 20 pixels or more in 15 pictures at 1x and 2x (at most 571) and in 5 at 4x (at most 501), all in level 61. Nothing looks worse in them: today's hole is gone, and the strip that is counted lies in the closed wall, on a piece whose depth is up to a sixth off (#400).
- **What the 4x column holds:** the game's own pictures only. At 4x the logic runs at 60 Hz, so there is an in-between picture only in stretches where it drops to 30 Hz, and there the terrain's vertex stage has no picture to judge by: 3,343 of the game's own pictures and 3,033 in-between ones were left out. In-between pictures are judged at 1x and 2x.
- **With `handover=4`,** 25 at 4x goes from 74 pictures with a hole (492,040 pixels) to 21 (80,794, of them 56,728 the original's own), and 51 at 4x from 2 to none. D344's largest visible holes with 4 were of this kind.
- **The cost, in counts:** 0.75 extra pieces a picture at 1x and 2x and 0.65 at 4x, at most 208 (8,320 bytes). The fullest packet memory stays the same at all three (131,324 bytes at 4x). The list of the last split holds at most 41 entries of 1,128, 17 before. What that costs on a Vita isn't measured.
- **The distance shown above 1x:** measured at 60 Hz with the default budget (48 KB), 35 levels at 2x and 4x, 574,322 draws. In 51 of the 70 nothing changes, in the other 19 3,796 draws do; the mean change is +0.0023 at 2x and -0.0006 at 4x. The largest: in 13 at 4x the limiter steps from x4 to x1 7 pictures earlier, in 32 at 4x 40 draws earlier. No land is missing in the pictures looked at; the hills of 13 take their coarse version that much sooner.
- **Checked:** the full ctest, the sweep (5 of 5), `--render-ctx-check` with the wobble fix off and on (0 differences), traces and saves as develop's in all 70 distance runs, two save states of 35 (only drawing memory and two function addresses differ), and ThreadSanitizer (no report in the environment renderer; three when both copies share one array). `terrain_gpu=1`: the GPU cuts opaque near faces itself, so the rule has almost nothing to do there.
- **In Vita3K:** level 61 at 4x has the hole in develop's window captures (a fifth of the picture) and a whole wall with the rule. The nine routes differ in 7 of 796 shots, all by the draw distance: with it held, the four routes run again are the same. Not run on a Vita.
- **What is left (#400):** a split point whose one end was projected at 16 times the scale gets a wrong depth, which smears the texture on the piece (level 61). And a near corner that has no exact place stays on its whole pixel.

### D348. The ground rule and the portal sky's corners are on by default (#401)

- **The change:** `grid_corner` (D345) and `sky_cut` (D346) are on wherever the wobble fix is: on the Vita, the PC, the PS4 and the test hosts. `handover` stays 0.
- **Why now:** the owner wants both on for everyone, before their speed is measured on a Vita ("Yes, both on", 2026-12-28). So the condition in D345 and D346, that the default waits for that run, no longer holds. What the rules cost on a Vita is still not measured; a slower result there is a reason to look at the default again.
- **A 0 wins:** `grid_corner=0` or `sky_cut=0` in `config.txt`, or `VC_GRID_CORNER=0` or `VC_SKY_CUT=0` in the environment, turns one off, whether it is set before the cache starts or after. The default itself stands in one place, in `vcache.c`. The PC and the PS4 didn't know the two keys in `config.txt` until now (the PC called them unknown); they do now, and the PC on its command line too.
- **The log** says at the start what each one is, on every platform: `wobble fix: grid_corner=1 (...), sky_cut=0 (off; #381)`.
- **Memory:** the sky's lists (355,508 bytes on the Vita) are taken when the cache first records with `sky_cut=1`: none with 0, and none with PSX WOBBLE on, where `sky_cut=1` took them too. Without the memory `sky_cut` stays off and the log says so.
- **The same lists as before, by hash:** no setting is develop with 1 and 1, and 0 with 0 is develop without a setting: levels 12 and 51 at 4x, 43 and 62 at 2x, 10 at 1x, and 11 at 2x with 60 Hz logic, each at `handover` 0 and 4, a walk to vblank 9,800 with the game's own and the in-between pictures: all the same. In the same run 1 and 1 differ from 0 and 0, so the comparison can tell them apart. These walks have no portal in view, so the same was done on two routes that do (the Stone Hill flight, 284 lists with a portal's sky, and Artisans at 30 Hz with in-betweens, 840): the same there too.
- **Both together against both off,** the 35 levels at 2x and 4x, on top of D347, judged by the terrain's vertex stage: a 60 s walk each, the default against both at 0.

| pixels of 960x544 | 2x | 4x |
|---|---|---|
| pictures judged | 105,037 | 104,967 |
| ground missing with both at 0 | 57,266,894 | 62,367,062 |
| ... closed by the default | 99,458 | 132,741 |
| ... opened | 0 | 9 |
| at outlines: pictures with less missing | 1,732 (305,340 px) | 2,039 (365,148 px) |
| ... with more missing | 192 (2,849 px) | 144 (2,174 px) |
| ground drawn at a wrong depth, both at 0 | 4,778,607,835 | 4,823,394,580 |
| ... with the default | 4,766,981,331 | 4,811,856,794 |
| pictures with 100 px or more extra at a wrong depth | 160 (at most 8,225 px) | 96 (at most 15,120 px) |
| pixels no polygon covers: closed | 31,736 | 18,625 |
| ... opened | 8 | 9 |

  - "Missing" is ground the stage has and the picture lacks. That includes what the game itself leaves out, which is why most of it stays.
  - **What the 4x column holds:** the game's own pictures only, as in D347. 3,343 of them and all 3,033 in-between ones were left out, because the stage has no picture there (menus, a flight's results, GAME OVER). In-between pictures are judged at 2x: 52,526 of the 105,037; 6,321 more pictures were left out there.
  - **No hole opens that can be seen.** The 9 opened pixels (52 at 4x, vb 8727) can't be found in the picture. Outlines grow by 192 px at most (25 at 2x, vb 7126).
  - **The pictures with more ground at a wrong depth:** thirteen were traced corner by corner, with the four largest at 4x and the three largest at 2x among them. In twelve, a corner of a polygon with a moved one shares its pixel with another point and takes that point's depth; its place doesn't change, and the ground's texture turns a little on one or two polygons. In the other (20 at 2x, vb 9336) two quads of a far wall lose their perspective, and a stripe on it gets a kink. No hole in any.
- **The two routes with a portal** (2x, judged alike, 2,956 pictures): 1,542 uncovered pixels closed on the flight, none opened; in Artisans none closed or opened.
- **Two checks leave the rules out:** `--walk-check` and `--native-draw-check` turn both off, with a line in the log. Their reference walks copies of the packets, and both rules know a polygon by its address, so every corner they place would count as a difference (#394). So these two checks say nothing about the rules. What covers them is the counts against the terrain's vertex stage, and the unit tests: `test_vcache_full` (`grid_corner`), `test_vcache_sky` and `tests/sky_cut` (`sky_cut`), and `test_vcache_rules` for the defaults.
- **`tools/vcache_check.sh` and `tools/host_checks.sh`** name both values themselves, so a base from before this decision is compared alike.
- **The work, in counts for a picture:** `grid_corner`: in the walks at 2x a picture has 4.3 moved corners on average. 18.4 of its ground quads have a corner on such a pixel, 17.1 of them ask the order, and as many are drawn at their own point (24.5 in level 60, the most). At 4x it is 4.3, 18.3 and 16.9 (at most 23.8 drawn so). `sky_cut`: a picture with a portal's sky keeps 133 polygons on the flight (to vb 6760) and 236 in Artisans, for 89 and 159 vertices worked out and 144 and 198 cuts. A picture without a portal keeps none. The tests that come before these, and the most in a picture, stand in D345 and D346. No speed claim: nothing is measured on a Vita.
- **Checked:** unit tests of the defaults and of the 0 that wins, with four mutants; the full ctest on linux32, and the sweep (all five rows with the macOS build, the owner's row on linux32 too); `--render-ctx-check` with the wobble fix off and on (0 differences); `tools/vcache_check.sh` against develop and its mutant control; ThreadSanitizer (four runs, no report; the control without the wait reports 6). The PC's config lines: a 0, a 1, no line and an unknown key. In Vita3K, without any config line: level 12's wedge and Stone Hill's tilted horizon are gone, and with both 0 lines every window capture is develop's, byte for byte. The nine routes' shots are develop's as well, but they are drawn by the software renderer and so only show that the game is the same. Not run on a Vita.
- **On the way:** the PS4 build and the linux64 host hadn't compiled since #357 (`env_hand.c` gave `memset` a 32-bit pointer as it is); a cast mends both. The Vita's and linux32's code for that file is the same with and without it.

### D349. A wall beside the camera keeps its texture straight, behind `near_split` (#400, #393)

- **When it matters:** only while `terrain_gpu` is off. With `terrain_gpu=1` the GPU draws the near ground from its own 3D vertices, and in Vita3K the wall is straight without this switch (level 61, vb 6912, 6936, 7936). `near_split` is the answer for `terrain_gpu=0`, and is 0 by default.
- **The fault, with today's defaults:** near ground and walls are split a last time (`SplitLast`). The wobble fix then looks up each small piece's corners by their pixels, and close to the camera that goes wrong. In level 61 a wall's texture is smeared over most of the picture, and parts of the wall are missing: 830,664 pixels in a walk of a minute at 1x.
- **Five causes.** The first four are mended by this switch, the fifth is not:
  1. A small grid point is projected at 16 times its scale, so it has two depths. A split point could take one end's large depth with the other end's small one.
  2. A corner behind the eye has no pixel. The GTE gives its limit pixel and depth 0, and the piece was drawn flat, with that corner there.
  3. A split point is rounded to a whole pixel, and another point can lie on the same one.
  4. The original drops some pieces that are in view. It counts a corner behind the eye as off every side of the screen, and takes the piece's winding from the limit pixels. The smeared triangles beside such a piece covered the gap by luck.
  5. Whole polygons, not split, guess their corners' depths too. That is #402.
- **#393 is causes 2 and 3,** so this covers it (43 at 4x vb 7607, 52 at 2x vb 8996).
- **The rule:** the renderer hands these pieces to the walk with each corner's place in 3D, through the hand-over of #375 (D339). A grid point's place comes from the GTE's sums before its divide. A split point is the mean of its edge's two ends. A corner behind the eye keeps its depth below 0, and the GPU cuts the triangle at the eye.
- **Two kinds of piece go along** that the original doesn't split: those with a corner behind the eye, and those of cause 4 that show their front in 3D. They have a list of the renderer's own (32 places), never the game's.
- **Room, over the 35 levels at 1x and 4x** (counted with 0 and 1, at 16:9 with the interpolated picture):
  - The game's last list is no fuller with 1: at most 8 pieces and 41 queued again, of 1,128 places. The renderer's own list holds at most 6 of 32.
  - Handed-over corners: at most 261 of 8,192 a draw. With `handover=4` as well, 1x: a set holds at most 4,036 of 8,192 corners, 8 of 16 ranges and 24,166 of 262,130 pool words. No draw was without room.
  - The game's primitive buffer: the fullest draw used 175,536 of 227,840 bytes, with 0 and with 1. The pieces taken back add at most 260 bytes to a draw, and can't add more than 1,664.
- **Without room:** a piece that the original drops is dropped as before. It is only taken back while 0xB000 bytes stay free after it, and the draw distance's own bound doesn't count its bytes. A piece with a corner behind the eye stays whole, as the original draws it. Any other piece looks its corners up, as with 0. Nothing is written past an end; mutants 8, 17 and 18 show that the tests see it.
- **A nearly full buffer on the game** (its end moved for the test, level 61 at 1x and 4x): with no room at all, every one of 16,518 draws takes the same bytes and the same order slots as with 0, so the renderers after it get the same memory.
- **It needs `persp=1` and `subpixel=1`,** tested at the start in `vita/main.c`, with a line in the log. The WOBBLE FIX row sets both together.
  - Without the depth (`persp=0 subpixel=1`) a corner behind the eye is drawn at its mirrored place: in the PC app a piece of wall covered 44 to 57% of the picture at vb 6936 to 7020. So a renderer whose `expand()` doesn't give the depth must not switch it on.
  - Without `subpixel` a dotted seam shows under the wall.
  - The PC and the PS4 have no key for it. `VC_NEAR_SPLIT=1` turns it on in the host builds and the PC app, for tests.
- **What it closes:** ground missing 2 pixels or more from any edge, against the terrain's vertex stage, a walk of a minute in each level:

  | | 1x | 2x | 4x (60 Hz) |
  |---|---|---|---|
  | levels, pictures | 35, 105,037 | 9, 26,387 | 35, 104,967 |
  | missing with 0 | 7,428,555 | 5,948,357 | 7,021,821 |
  | missing with 1 | 1,466,023 | 53,146 | 1,942,260 |
  | opened by 1 | 0 | 0 | 0 |

  At 1x most of it is in levels 45 (4,441,423 -> 72), 61 (830,664 -> 1,508), 24 (413,438 -> 4,515) and 25 (226,874 -> 1,333). In level 45 the original itself drops the water's nearest pieces (cause 4), and a strip of background shows along the bottom of the screen, with the wobble fix off too. What stays with 1 is there with 0 too.
- **What gets worse:** thin lines, up to 4 pixels wide, can open beside a polygon that isn't handed over, and a wall's outline can move. 77 of 105,037 pictures at 1x and 87 of 104,967 at 4x lack 30 px or more than before, at most 993 and 490 px, none of it 2 px or more from an edge.
  - In most of the largest ones the smeared triangle used to cover the line, and the picture with 1 is the better one (13 at 4x vb 7861, 14 and 25 at 1x).
  - In a few it is the worse one: in level 53 at 4x (vb 7644 to 7659) a line of sky, a pixel wide, crosses the ground where 0 shows none. Level 50 at 4x (vb 7612) and level 62 at 1x (vb 8502) have a dark one. Accepted, as the switch is off by default.
- **With 0 nothing changes:** the lists of 8 walks (1x, 2x, 4x) and 2 routes through a portal are develop's by hash, with handover 0 and 4, the game's picture and the in-between one. With the wobble fix off, 1 gives develop's draws too.
- **The game doesn't notice it:** with 0 and 1 the trace (Spyro, the state, the random seed, the counters, every vblank) and the saves are the same on 4 walks and a portal route. In three save states only the primitive buffer differs, and in one the software renderer's picture.
- **The work, in counts:** at 1x 6.0% of the draws hand something over: 23 corners and 20 triangles on average then, at most 261 and 258. Level 61 has the most, 23% of its draws. Its speed on a Vita is not measured.
- **Checked:** on linux32 the full ctest (259 tests, with `split_last`'s mutants 1 to 18 and `vcache_hand`'s 77 to 80) and `--render-ctx-check`; the sweep's five rows with the macOS build, and the owner's row on linux32; ThreadSanitizer with handover 0 and 4, with a control that finds its races; the Vita and PS4 builds; in Vita3K the nine routes unchanged with 0, and level 61's wall straight with 1. Not on a Vita.
- **What is left:**
  - Whole polygons with a wrong depth (#402).
  - 23 at 1x and 2x: 261,707 missing pixels in one standing scene, the same with 0 and 1. The game's own order draws a farther polygon over the ground there.
  - Level 60 (881,653 pixels at 1x) and 51 (158,302): the same with 0 and 1, not looked into.

### D350. A release is built with the libraries it was tested with, and only from a tag that is the version (#406)

- **Why:** the tag's VPKs were built in `vitasdk/vitasdk:latest`. That had vitaGL r1488 for v1.2.0 to v1.2.2, the version every test here ran with, and r1574 (86 commits newer) by 2026-12-14. A release would have shipped a graphics library nobody had run the game with, and a notice naming another version and another LGPL source commit. Nothing compared the tag with the program's version either, which was still 01.22.
- **The image:** both Vita jobs name the one v1.2.2 was built in by its digest, `sha256:6623e256...` (run 44064239044's log). What `latest` would have changed on 2026-12-17 (run 50103688231): vitaGL only. vitaShaRK, math-neon, SceShaccCgExt, SDL2 and taiHEN were the same versions.
- **To move it:** install the new image's libraries on the developer's machine too, repeat the Vita3K and Vita tests with them, then change the digest (twice in `build.yml`) and the versions in `THIRD_PARTY_NOTICES.md`.
- **The check:** `tools/ci/build_vpk.sh` stops before CMake when one of the six libraries isn't the version the notices name (`tools/ci/notice_versions.py`). It still matters with a fixed image, because the script installs plain `sdl2` from vdpm's server at build time.
  - The versions are written once, in the notices' table, as ``vdpm `PACKAGE VERSION` ``. A library without a row, a row the build doesn't check, and a vitaGL source commit that isn't its version's are faults too.
  - vdpm's build number (the `-1`) isn't compared.
- **The tag:** the draft job's first step is `tools/ci/check_tag.sh`: `v1.3.0` needs `SPYRO_APP_VER "01.30"`. Anything that isn't `vX.Y.Z` of that version is refused, `-rc1` too.
- **The draft waits for every job,** the PC and PS4 ones too.
- **The notices:** a row for Encore; tiny-AES-c's text in full (its folder isn't in the VPK); players no longer extract the files; the comparison with psxrecomp run again (102 shared lines beside licence texts, all read: idioms, GL and SDL calls, GTE register lists); and that SceShaccCgExt's library brings 11 KB of text with a Sony copyright line into `eboot.bin`.
- **Checked:** `tests/platform/test_ci_checks.py` (ctest `ci_checks`) runs all of it on made-up input, without Docker or a network: the workflow's last step too, with a made-up `gh` (no release: a draft; a draft: the files again; a published one: untouched). Twelve faults put in on purpose are each caught. No CI run: that comes with the release's pull request.

### D351. A bug report holds no save state, and says which renderer modes it was made with (#405)

- **Why:**
  - A report's folder held `state1.bin`, a copy of the game's memory with the disc's data in it: 35,000 to 37,000 of its 52,617 64-byte blocks are on the disc. The README asked players to delete it before sharing.
  - A report didn't name `terrain_gpu` and `handover`, which change what the game leaves in its memory. A report made with them on replayed with them off, so it could never compare the same.
- **No state by default:** the Vita waits for a loop top where a state could be saved, as before, works out each chunk's hash in memory and writes only those. `bug_report_state=1` in `config.txt` (a developer's key, no menu row) writes `state1.bin` too; the rest of the report is the same with it.
- **What the hashes can tell:** nine chunks hold no addresses, so their hashes compare across builds (scratchpad, kernel RAM, VRAM, the SPU, XA, the card's result, the vblank, the 60 Hz rules, PAL's). The others (the game's own memory, the labels, the GPU's and the CD's state) hold each build's addresses. Without the state the tool names them as not compared; it never calls them the same.
- **The modes:** `report.txt` has `terrain_gpu=` and `handover=` as they were in effect, and the tool gives them to the host as `SPYRO_TERRAIN_GPU` and `VC_HANDOVER`, behind `--runner` so that they get into the container. A report without the lines replays with 0. A change of either during the session is in `session.txt` as one the host can't follow.
- **The cards were never in a report:** a card is a folder (D19: `save/card0/<file>`), and the recorder opened it as a file. All ten reports kept from earlier work say `cards=00`. A session that starts from a save could therefore not replay. Now the card folders are in the report as they were at boot, and the tool puts them where the disc's region keeps them.
- **What a replay still differs in,** found by comparing whole states of Vita3K and the linux32 host. The tool places each by the game's own pointers and prints it:
  - **Free memory (`terrain_gpu=1`):** the CPU draws a level's terrain until the GPU has its buffers, for 3 lists in Vita3K and 1 on the host. What those lists wrote stays in memory that is free afterwards: 928 words past the next free byte for primitives, and 20 to 22 words past the end of the terrain's low-poly list (`LIST_LOW`, 0x80071D64 to 0x80071DBB). Every draw writes both again from their starts. Let through with `terrain_gpu=1` only.
  - **The picture from before the inventory (any settings):** L1+R1+SELECT in play also opens the inventory, so that report's moment is in it. The Vita's renderer brings a picture into VRAM when somebody reads it, by drawing its log again with the textures of that moment (`gpu_gl.c` `replay`), and the inventory has put its copy of the newer picture over the level's textures. So the older picture comes out with wrong textures, about 60,000 of its 114,688 pixels. Let through in the one loop top where VRAM still has it.
  - **Single pixels of the pictures (`terrain_gpu=1`):** 3 to 35 a report, nearly all by one step of colour, and the pause's copies of them. The CPU's stand-in for the GPU's terrain (`gpu_soft_terrain`) counts in floats, which is likely the cause; not proven. The tool doesn't let these through: its verdict is NOT REPLAYED EXACTLY, exit 1, with the count and that all else is the same.
  - `report.txt` has VRAM's hash in four parts (the two pictures, the pause's copy, the textures), so a report without a state tells these apart too.
- **What is left of the disc in a report:** the memory card files, which hold the game's title and its icon as every PS1 save does (512 bytes each). The README says so, and how to leave them out.
- **The tool hashes the host's state itself,** in place of `--state-hash`'s hashes of every loop top.
- **Checked:**
  - Six Vita3K reports without a state, every file against WAD.WAD and SCUS_942.28: only the save's title and icon are the disc's. With `bug_report_state=1` the same check finds `state1.bin`.
  - Replays on linux32 with both settings off, one report each: in play the states are the same but for addresses, all of VRAM included (exit 0); in the inventory too, but for the picture from before it (exit 0).
  - Replays on linux32 with both settings on: NOT REPLAYED EXACTLY (exit 1), 3 to 35 single pixels, all else that can be compared the same but for the free memory and the older picture above.
  - The tool's `--self-test` (55 cases), and 17 mutants of its rules, all caught. The Vita build (exit 0).
  - The gate, on the branch with develop merged in: ctest on linux32, 252 of 260 passed, 0 failed, 8 skipped (the five rows of the sweep, `gte`, `pbp`, `pbp_made`).
- **Not checked:** real hardware, PAL and Japanese reports.

### D352. The Vita draws the ground on its GPU and hands the models' corners over, both by default: `terrain_gpu=1`, `handover=4` (#404)

- **What changes for a player:** nothing to set. The picture is the wobble-free one as before, with less work for the game's thread. `terrain_gpu=0` and `handover=0` in `config.txt` turn them off one by one. The PC and the PS4 keep 0, where neither is measured.
- **What the Vita has measured** (2026-12-29, one Vita, the US disc, real time, `logs/hw-rel2-*`; the table is in `docs/terrain-gpu.md`, section 6):
  - Toasty, `dd_budget=0`, two runs each: game thread and walk together 20.4 -> 9.9 ms a vblank (without the wait of one for the other, which `read.py` counts twice), the GPU's dearest window 8.4 -> 6.0 ms, late vblanks 139 -> 43 a run, late pictures 1,176 -> 19. The rules, written before the runs, asked for 2.0 ms less, 11 ms at most and not more late ones.
  - Nothing set, MAX (4x) in Toasty and MAX in Ice Cavern: 9.3, 9.9 and 8.9 ms; the GPU 5.8, 6.1 and 5.0. The late vblanks are all in windows with a respawn or Game Over.
  - `LOD_GPU_VERTS` stays 20,000. Ice Cavern goes over it (up to 23,683) and the distance comes back; the GPU took 4.7 ms a picture there.
  - Free video memory: at least 9,240 KB in Toasty (14,087 with both off) and 8,838 KB in Ice Cavern.
  - **What it costs:** each copy of the picture by the CPU takes longer with `terrain_gpu=1`, because the replay draws the ground in software (#412, fixed after the release by the owner's decision): a respawn 162 to 204 ms against 36 to 48 in Toasty, with 5 to 13 silent grains of sound against none, a level change 246 against 86, a pause 219 against 71.
  - Single pixels of a wrong colour lie on edges of the GPU's ground, on the real Vita only (#413).
  - The Vita's pictures show the GPU's ground in about five views, all in Toasty.
  - **Not measured:** the PAL disc, a bug report, the video memory in Sunny Flight, which has the largest mesh.
- **The two together, by polygon.** All 35 levels passed at 1x and 4x. We compared the corners the CPU sends with each setting alone, taking the land from the GPU terrain run and the rest from the handover run. For polygons at least 0.25 px from both runs we counted corners returned to a pixel centre and differences between two projected positions. We also counted polygons that lost depth. Each count had to stay within the larger of the two single-setting counts against both off, in the same level at the same distance.
  - At 1x the counts were 3, 40 and 6 respectively across 86,722,135 polygons. At 4x they were 2,203, 241 and 11 across 99,906,390. Four land polygons moved from the pixel centre to a projected position.
  - The comparison skipped 14 records to align the streams by vblank in level 32. At 4x it could not pair 377,686 polygons in the ten levels where adaptive distance differed between CPU and GPU terrain. With GPU terrain on, the polygon totals and the draw distances measured in 20-vblank windows agreed with and without handover.
  - **The sky is better with both than with either.** 1 in 1,000 of its corners is at a place neither setting alone gives. In levels 10, 11 and 13 each of those 4,300 or so corners was compared with the sky's own exact projection: with both on every one is on it (within 0.02 px); with one alone more than half are 0.3 to 1.25 px off. The cause: fewer corners of other things are left in the table that the sky's are looked up in.
- **A portal's flat face now ends on the portal's outline** (`sky_cut=1`, the default everywhere, so on the PC and the PS4 too). With both settings on, the older fault got worse: the foot of a far portal was drawn up to 12 of 544 rows too high, with the ground or the sky in the gap.
  - The cause: the face starts as two triangles as large as the picture, and the wobble fix looked up each cut by its pixel. A cut more than 8 pixels from its pixel was left on the pixel, the other end of the same side wasn't, and every later cut went by that askew side.
  - Now each corner of a face carries the sides it lies on and gets its place at the end, on the outline's own projected points. A face goes the old way as a whole when a point is behind the eye or clamped, when a list is full, or when its polygons leave more than a fifth of the outline open. The primitives and the vertex table are the same, and so are traces and saves.
  - Measured against the outline's own 3D points, levels 10, 20, 30, 40 and 50 at 1x and 4x, the game's pictures and the in-between ones, 3,547 to 3,619 pictures with a portal's face for each setting:

    | pictures with 4 px or more (the deepest) | both at 0 | both on |
    |---|---|---|
    | gaps, without the fix | 181 (9.1) | 107 (12.0) |
    | overlaps, without the fix | 60 (53.0) | 32 (12.6) |
    | gaps, with the fix | 0 (3.0) | 0 (3.0) |
    | overlaps, with the fix | 0 (1.0) | 0 (1.0) |
  - **One picture fails the condition "no gap of 8 px" by its wording:** level 50 at 1x, vb 8282, in between, 17 pixels in rows 0 and 1. The outline's part in the picture is less than one PS1 line high, and the clipper's one polygon there lies on line 0 only, so it covers no pixel. It is the same in every setting, with and without the fix. The exception is for this picture only.
  - **In 4:3 one gap is new with the fix:** level 50 at 1x, vb 7108, in between, 4.0 px and 66 pixels where there was none, the same in both settings. The picture's right border cuts the portal there. In that walk 2 pictures have 4 px or more with the fix (7108 and 8282), 16 and 11 without it.
  - **Level 20 FAILED two conditions as they were worded, and was accepted as a second named exception:** a gap of 8 px or more (at 1x and at 4x), and five pictures in a row with 4 px or more at 4x (7179 to 7183). All at the portal to level 22, when one of its points is behind the eye or clamped and the face goes the old way. Depth and pictures are the same without the fix and with both settings off.
  - The portals to levels 21 to 25 aren't flat (points up to 68 units off their plane). Seen nearly from the side their outline turns both ways, and a face could reach past it. In a walk made for it that happened in 115 draws at 1x and 85 at 4x, and in none of them was a pixel of the face seen. So it is neither shown nor ruled out.
  - These and the other rare cases the review found are #411.
- **A fault of the GPU's land, older than this issue, fixed:** in a 16:9 attract demo the logic draw is hidden, so a mesh built there never reached the renderer, and a mesh is only replaced once the renderer has taken it. After two demos (or a level and a demo) the GPU drew no land until the program ended, and nothing said so. A hidden draw now builds nothing (`terrain_frame_hidden`); the first one that is shown does. The demos' land is the CPU's, as it always was on the screen.
- **Lists without the GPU's land** (the wobble fix off, a load, the title, a demo, cutscenes, credits) went out with the depth keys of mode 3, which can swap two land faces in one slot when one is see-through. They go out as with 0 now (`keys_begin`).
- **A late picture no longer costs the ground its depth** (Vita only). The GPU's ground is its list's first draw, and the rest is tested against the depth it leaves. The render thread could show a due picture in the middle of a list, which ends the GPU's scene and the depth with it: for one picture the sky then lay over everything above the horizon, with the enemies and gems in the air.
  - No due picture is shown from the ground's split to the last draw of its vertex buffer. The render thread looks again right after that draw.
  - A VRAM upload in the middle of a list keeps the depth, but the rest was drawn without the test all the same, so what was behind a wall showed through it. It keeps the test now.
  - Forced in Vita3K: every level list cut by an upload gives the uncut pictures, 15 of 15 pixel by pixel (14 of 15 differed before). Late pictures forced in real time cut no list.
  - The `gpu N: terrain_gpu=1:` line counts the lists that `went on without the ground's depth`. On the Vita that has to be 0, too.
- **When a condition isn't met** the log says so, and the picture is the one without that setting:
  - `terrain_gpu=1` needs `gpu=1`, `native_draw=1` without `nd_ab`, `subpixel=1` and `tex_filter=0`.
  - `handover=4` needs `gpu=1`, `native_draw=1`, and `persp` or `subpixel`. With a texture filter, or one of the two alone, it stays on.
  - The menu's WOBBLE FIX row turns both off and on again in the middle of a level.
  - `pal50=1` with 60 fps on a 60 Hz display hides the logic draw, so there the land mostly stays the CPU's. The picture is right. The PAL disc as it runs by default isn't concerned.
- **Room:** the fullest set of the hand-over with both on held 4,036 (level 50) of 8,192 corners at 1x. At 4x levels 52 and 53 fill it: 284 of 146,570 and 1,882 of 132,966 models find no room and are looked up as before, all in the game's own draws. In level 53 a model changes 390 times between two neighbouring draws from one to the other (31 models, 102 of 3,116 draws); its corners move by at most 0.84 px then, a shadow's by 1.73. The sizes stay.
- **Additional checks.** All five US and PAL sweep rows passed on Linux32 with SSE, including the negative control. All 62 targeted Linux32 tests passed. On Stone Hill all 11 pairs of x87 and SSE screenshots matched with both settings off. With both on, 101 to 119 pixels of each 960×544 picture changed by at most 13/255 per colour channel. The compiler change affects Linux32 only. Two Dark Hollow views agreed visually with Vita3K on the placement of the ground and hedges.
- **What is left:** the three things the Vita hasn't measured, and one fault of `terrain_gpu=1`, not of the two together: when the camera stands in a wall, the wall covers a part of Spyro that the game draws in front of it, and single pieces of him can stick out. The game counts a corner behind the camera as depth 0, the GPU by its true depth, so such a piece of wall is a slot or two nearer. Counted on the host: Spyro in 0 of 14,072 lists on four routes that play like a player, in 0 of 29,822 on ten walks, in 212 of 1,549 on a walk that stops in a wall (#411).
