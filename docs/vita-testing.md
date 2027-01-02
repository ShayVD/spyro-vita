# Testing Spyro Vita on a PS Vita (and in Vita3K)

For testers and developers: how to build and install the VPK, every option in `config.txt`, and what
was measured on hardware. To play, the [README](../README.md) is enough.

## What you need

- A PS Vita or PS TV with HENkaku/Ensō (any firmware that runs homebrew), and VitaShell.
- Your own copy of *Spyro the Dragon* (USA, SCUS-94228, or Europe, SCES-01438, since D154), dumped to a `.bin`/`.cue`
  (MODE2/2352, one data track). The VPK contains no game data at all.
- Optionally a computer with Python 3, to extract the files from the dump instead (step 2).
- **`ur0:data/libshacccg.suprx`, for the GPU renderer.** The GPU renderer (`gpu=1`, the default,
  decisions D35) compiles its shaders on the device with vitaGL, which needs Sony's shader compiler
  module. It's the usual file for vitaGL ports, extracted from your own Vita with ShaRKBR33D.
  `ur0:data/external/libshacccg.suprx` works too, and so does a copy in the data folder,
  `ux0:data/spyro/libshacccg.suprx`, for the set-ups where a safe app can't read `ur0:data` (issue
  #152, D163: the log then says `gpu: shader compiler loaded from ux0:data/spyro/libshacccg.suprx`).
  Without it the app shows the **NO SHADER COMPILER** screen (X goes on), logs each place's error
  code and `gpu: no shader compiler (libshacccg.suprx) could be loaded ...`, and draws on the CPU
  instead (`gpu=0`, decisions D26): correct, but too slow on hardware.

## 1. Build the VPK (or use one you were given)

```bash
cmake -S . -B build/vita -G Ninja -DSPYRO_HOST=vita -DCMAKE_TOOLCHAIN_FILE=/usr/local/vitasdk/share/vita.toolchain.cmake -DPython3_EXECUTABLE=/usr/bin/python3
```

```bash
cmake --build build/vita
```

The result is `build/vita/spyro-vita.vpk` (title "Spyro Vita", title ID `SPYV00001`, version
01.22). Besides `eboot.bin` and `param.sfo` it holds the bubble icon and LiveArea (drawn at build
time by `tools/vita/make_livearea.py`, decisions D55, or, as now, converted from `assets/livearea/` (the committed official art), or from your own art in the gitignored `disc/livearea/` when that holds `icon0.png`, `bg.png` and `startup.png`: `tools/vita/livearea_local.sh LOGO TITLE [GATE]` makes them, then re-run cmake; D59), `README.md` and `licenses/`. CI builds the
same VPK for every pull request and push to `main` (`.github/workflows/build.yml`; locally:
`docker run --rm -v "$PWD:/work" -w /work IMAGE tools/ci/build_vpk.sh`, with the
`vitasdk/vitasdk@sha256:...` that `build.yml` names; with another image the script stops when a library
isn't the version `THIRD_PARTY_NOTICES.md` names, D57, D350). Notes:

- The VPK is a safe app (`-DSPYRO_UNSAFE=OFF`, the default; D157): it plays a disc image, the extracted files, or the
  PlayStation Store copy's `EBOOT.PBP` from `ux0:data/spyro/`. `-DSPYRO_UNSAFE=ON` (or
  `SPYRO_CMAKE_ARGS=-DSPYRO_UNSAFE=ON` for `tools/ci/build_vpk.sh`) builds an unsafe app that also looks for the Store
  copy in `ux0:pspemu`. CI builds that too, as `spyro-vita-unsafe.vpk` (the job `Vita VPK (unsafe)`), and a release
  carries both (D161).
- The VPK uses native memory (decisions D106): the game's data labels are ordinary globals and its memory one block
  from the heap. `-DSPYRO_NATIVE_MEM=OFF` (or `SPYRO_CMAKE_ARGS=-DSPYRO_NATIVE_MEM=OFF` for `tools/ci/build_vpk.sh`)
  builds the moved arena of D25 instead, the default before D106.
- The game's PS1 layout comes from the matching build's `psx.map` when there is one
  (`tools/build_matching.sh`, or point `-DSPYRO_MATCHING_DIR=` at another checkout's
  `build/s1-matching`), else from the reduced copy `tools/layout/psx.map` (D57). After a change
  to the decomp or its patches, refresh the copy with
  `tools/reduce_map.py build/s1-matching/build/psx.map tools/layout/psx.map`. CMake warns when it
  is stale.
- The code generators need a Python 3 with PyYAML. On macOS `/usr/bin/python3` has it, which is
  why `-DPython3_EXECUTABLE=/usr/bin/python3` is passed.
- VitaSDK lives at `/usr/local/vitasdk`, with vitasdk's SDL2 and vitaGL packages.

## 2. Install

1. Copy `spyro-vita.vpk` to the Vita (VitaShell: SELECT starts the FTP server, or use USB) and
   install it from VitaShell (press X on the file). A bubble called "Spyro Vita" appears.
2. Copy the dump's `.bin` and `.cue` (or a CloneCD `.img`, or the `.bin` alone) to
   `ux0:data/spyro/`. The game reads the image directly (decisions D60): 2352- or 2448-byte
   sectors, any pregap. With several images it takes the first `.cue` by name, then the first
   `.bin`/`.img`; `spyro.log` names the one it used (`libcd: disc image ...`).
3. Start "Spyro Vita". The first start with an image hashes its `WAD.WAD` once (a panel shows the
   progress) and writes `ux0:data/spyro/save/disc-verified.txt`; `SCUS_942.28` is hashed on every
   start. The log has `disc: <image>, opened in N ms (R reads, K KB)`.

**Or the extracted files:** `python3 -I tools/extract_disc.py "Spyro the Dragon (USA).cue"
spyro-files` (decisions D58) and copy the *contents* of `spyro-files/` to `ux0:data/spyro/`
(`manifest.json` included, the `.STR` files as they are). When `manifest.json` is there it wins over
any image (`libcd: extracted files ...` in the log).

**Or the digital copy** (decisions D157, D158): the PlayStation Store's Spyro is installed on the
Vita as `ux0:pspemu/PSP/GAME/NPUI94228/EBOOT.PBP` (NPEE00076 holds the same USA disc; NPJI00062 is
the Japanese disc and is refused as not supported yet). Copy that `EBOOT.PBP` into `ux0:data/spyro/`
with VitaShell, with no image and no `manifest.json` beside it (an image there is taken first):
the app opens it in place as the disc (`libcd: digital copy ux0:data/spyro/EBOOT.PBP: SCUS94228
"Spyro the Dragon™", PGD header, 281280 sectors`, then the same `disc:` line as an image's; the
first start hashes `WAD.WAD` through the decoder, about a minute). This works with
`spyro-vita.vpk`, which is a safe app.

A safe app can't read `ux0:pspemu`, so it doesn't look there, and its log has no line about it.
`-DSPYRO_UNSAFE=ON` at configure time (default `OFF`) builds an unsafe app instead
(`spyro-vita-unsafe.vpk` from CI and in a release, D161): the Vita
must have unsafe homebrew enabled in HENkaku's settings, the log says `disc: an unsafe build: ...`
at the start, and with nothing usable in the data folder the app finds the installed copy itself
(`libcd: ... is SCUS94228` for every copy found, the chosen one first, then `libcd: digital copy
ux0:pspemu/.../EBOOT.PBP: ...`). `disc=ux0:pspemu/PSP/GAME/NPJI00062` in `config.txt` opens one
folder's copy instead of the scan's choice (an unsafe build only: a safe one can't open the
folder and shows `NO DISC IMAGE FOUND` for it). `vpk_pack.py show build/vita/spyro-vita.vpk`
(`third_party/vita-port-kit/vita/tools/`) prints `eboot safe` or `eboot unsafe` for a VPK.

**What changes with a copy and what doesn't** (D158, D159). With a disc image or the extracted
files, nothing: the CD worker is on core 1 at priority 0x90 and a CdRead completes inside CdRead,
as in v1.2.0, and the start-up log has the one `cd:` line it had (`cd: native file reads and the
XA stream on a worker on core 1, priority 0x90 (cd_native=1, D93)`). With a digital copy open,
the same line says `core 2, priority 0x88`, a second line says `cd: a CdRead completes at the
first vblank after the worker is done ... (cd_async=1, D159: the digital copy's default)`, and
two lines join the `cd:` line every 300 vblanks: `cd: digital copy:` (the decoder's counts) and
`cd: asynchronous CdReads (D159): N completed at a vblank, ... N waited for in a loop that polls
without a vblank (CDLoadSync), ...` (where each read was completed; the waits are the game's own
synchronous loads).

When the game can't start it shows a panel saying why, and X, O or START quits (the same text is in
`spyro.log`, after `disc:`):

| Panel title | When |
|---|---|
| `NO DISC IMAGE FOUND` | no `manifest.json`, no image and no digital copy in the folder (D157); an unsafe build also found no copy installed on the Vita, and its text says so |
| `AN ISO HAS NO MUSIC` | a 2048-byte `.iso` |
| `CONVERT THE CHD FIRST`, `UNPACK THE ECM FIRST`, `A PBP CAN'T BE READ AS A DISC` | `.chd`, `.ecm`, a PSP `EBOOT.PBP` that isn't a PS1 Classic of Spyro |
| `CAN'T READ THE DIGITAL COPY`, `THE DIGITAL COPY IS DAMAGED` | the digital copy's `EBOOT.PBP` can't be decoded, or its file list can't be read (D157); its executable and `WAD.WAD` get the same `WRONG VERSION OF THE GAME` and `BAD DUMP` checks as an image |
| `WRONG DISC` | no known release's executable (the serial and region from `SYSTEM.CNF`, e.g. `SCES-00900 (PAL, Europe)`), or no PlayStation file system |
| `WRONG VERSION OF THE GAME` | the executable's SHA-1 isn't its release's (`SCUS_942.28`: `84e3728a…`; `SCES_014.38`: `fdd04c04…`) |
| `NOT SUPPORTED YET` | the Japanese release, SCPS-10083 (PAL was refused this way until D154) |
| `BAD DUMP` | `WAD.WAD`'s SHA-1 isn't `ab680013…` (first start only) |
| `THE IMAGE IS CUT SHORT`, `THE IMAGE IS DAMAGED`, `CAN'T READ THE IMAGE` | a truncated image, an unreadable file list, an unknown format |
| `THE .BIN IS MISSING`, `CAN'T READ THE CUE FILE` | a `.cue` naming a file that isn't there, or whose track 1 isn't MODE2 |
| `MANIFEST.JSON IS DAMAGED` | the extracted files' manifest can't be read |

Files the app writes:

| Path | What |
|---|---|
| `ux0:data/spyro/spyro.log` | the log. **Please send it back after a test**, whatever happened |
| `ux0:data/spyro/save/card0` | memory card 1 (created when the game first saves) |
| `ux0:data/spyro/save/state1.bin` … `state3.bin` | quick-save states from the menu (3.8 MB each; decisions D51) |
| `ux0:data/spyro/reports/<date-time>-v<vblank>/` | bug reports (L1+R1+SELECT, or the menu's `SAVE BUG REPORT`; D308, D351). No save state in them unless `config.txt` has `bug_report_state=1` |
| `ux0:data/spyro/save/pal/`, `save/jp/` | the PAL and Japanese discs' own cards, states and `disc-verified.txt`, once those discs run (D132); `save/` itself stays the US disc's |
| `ux0:data/spyro/shots/` | PNGs, only if `config.txt` asks for them |

## 3. Optional `ux0:data/spyro/config.txt`

`key=value` lines, `#` starts a comment:

| Key | Meaning |
|---|---|
| `disc=PATH` | the disc image or the extracted files are somewhere other than `ux0:data/spyro` |
| `pal50=1` | developers only: the PAL disc at its own 50 Hz timing (25 Hz logic, as the PS1 runs it; with `interp=1` a frame blended by time for every display vblank, D148), for checks against the PS1. Default 0: the PAL disc runs with US timing at 60 Hz ("PAL 60", D138), the only way players run it since D150, and the `60 FPS` row works on it as on the US disc. No menu row writes it. A `pal60=` line (D148's `PAL 60` row, gone with D150) is no longer read: the log says so and the menu's next save drops it |
| `region_dev=1` | developers' test runs only (D143): open a release that isn't supported yet (Japan; PAL until D154, which runs without it now) instead of its "NOT SUPPORTED YET" panel, as the host's `--region-dev`. No menu row writes it; the menu's save keeps the line. `DISC=disc/image-pal tools/vita/vita3k_run.sh OUT 400 region_dev=1 frames=4500` runs the PAL disc to its first attract demo |
| `frames=N` | quit after N vblanks (60 per second); 0, the default, never quits. The render thread is stopped and joined first, with an `exit:` line in the log (D120) |
| `keep_awake=1` | no standby, no dimming and no screen off while the app runs: unattended runs, where nothing presses a button (`tools/vita/hw_run.sh` writes it; D77). Default 0: the Vita's own power settings |
| `shot=V1,V2,...` | save a PNG of the picture at these vblanks, in `ux0:data/spyro/shots/` |
| `shot_every=N` | and every N vblanks |
| `stats=N` | 0: no timing lines; 1 (default): one line every 300 vblanks; 2: also each pad change |
| `filter=N` | 0: nearest-neighbour scaling; 1 (default): linear |
| `reartouch=1` | the rear touch pad's left/right half is L2/R2 (so is the right stick's X, unless `free_camera=1`) |
| `analog=0` | a digital pad: the left stick works as the d-pad, 8 directions. The default, 1, is a DualShock in analog mode, so Spyro moves in any direction and at any speed (decisions D46) |
| `free_camera=0` | the right stick is L2/R2 again. The default, 1, is the free camera: the right stick turns the camera (the further you push it, the faster it turns) and tilts it up and down. Let go and the game's own camera takes over again. Needs `analog=1` (D47, D53) |
| `cam_invert_x=0`, `cam_invert_y=0` | flip the free camera's left/right and up/down back. Both default to 1 (D53). Invert Y also flips Triangle look mode's up/down: on (the default), up looks up in both; off, up looks down, as in the original's look mode. `tools/vita/vita3k_run.sh` writes all three as 0 so scripted runs match the host |
| `touch_menu=0` | a tap in the middle of the front touch screen no longer opens the options menu (default 1: it does, as SELECT+START; D46) |
| `cam_speed=N` | the free camera's turn speed, 50 to 200 percent (default 100: as fast as L2/R2) |
| `cam_recentre=0` | the camera keeps its heading as Spyro runs instead of swinging back behind him; only the right stick and L2/R2 turn it. Default 1, the original's. Flight levels always recentre (D162) |
| `realtime=0` | virtual vblanks: every VSync is exactly one vblank however long the frame took (scripted tests; the game runs slow when the CPU can't keep up) |
| `pad=PATH` | play a pad script (the linux32 host's `--pad` format) on top of the controller |
| `wav=1` | also write the audio to `ux0:data/spyro/audio.wav` |
| `gpu=0` | draw on the CPU (the software rasterizer) instead of the GPU; `gpu=1` is the default |
| `shacc_ur0=0` | tests (D163): `ur0:data` counts as unreadable, as for a safe app on some set-ups (issue #152), so the shader compiler is loaded from `ux0:data/spyro/libshacccg.suprx`, or, with no copy there, the **NO SHADER COMPILER** screen comes up (it leaves by itself after 300 vblanks when `frames=` is set) and the run is `gpu=0` |
| `res=native` | GPU: the resolution it draws at (decisions D40; also the menu's `RESOLUTION`, D48). `native`, the default: the screen's own pixels (the 4:3 picture is 726×544, 16:9 is 960×544). `ps1` (or `1`): the PS1's 512×240, scaled up when shown, as on a TV (cheapest). `2`…`4` (supersampled) were removed and now give native (D85). `gpu_res=` is the old name |
| `gpu_time=1` | GPU: one GPU-timed frame per 300 vblanks in the log (see below). Default 0 since D68: its two `glFinish` calls are a hitch every 5 s at 60 fps. `gpu_time=2` also times that frame's scene on its own and counts GL draw calls and vertex uploads: measurement only, for `docs/fps-plan.md`'s Run A; don't combine it with `bench=` |
| `shot_hd=1` | GPU: each shot also as a 960×544 PNG of the screen (`shot-V-hd.png`; black in Vita3K) |
| `gpu_readback=0` | GPU: read drawn pixels back with `glReadPixels` instead of replaying the draws on the CPU (decisions D35; for testing) |
| `gpu_readback=1` | Replay every complete draw log in software. Use this for PS1 pixel comparisons on hardware. |
| `gpu_readback=2` | Default (#412). Read targets with logged terrain from the GPU. If every pixel converts to black in 15-bit VRAM, try software replay before changing VRAM. A black fade can trigger this too. Other complete logs use software replay. The `terrain readback` line reports direct copies, retries, software packets and their total CPU time. |
| `gpu_dump=V` | GPU: log every batch of triangles drawn at vblanks V and V+1 (debugging) |
| `mixer=N` | where and how the sound is mixed: 1 on its own CPU core (D37), through SDL2; 2 the same, but each vblank waits for its mix (debugging); 0 on the game thread, as before; 3 (the default since D88) the native mix on that core (D84: the sound samples decoded once, NEON, the music decoded on the read-ahead thread, out through `sceAudioOut` instead of SDL2; the same samples as 1; D88: the output held at a level against the clocks' difference); 4 the native mix in lockstep |
| `render_thread=0` | GPU: every GL call on the game thread, as before D63. Default 1 since D68: a render thread of its own on core 2 and the game on core 0; the same pictures, the game thread 23–53% busy at 60 fps on hardware instead of 93% at 30 (C1 run). A `render N:` line every 300 vblanks says how busy that thread was and how long the game waited for it. A `0` here needs `config_version=3` too, as for the next two (D68) |
| `present_due=1` | With `realtime=1`, `gpu=1` and `render_thread=1`: each 16:9 or 60 fps frame carries the vblank it is due at, the render thread shows it when the display reaches that vblank, and the game thread never waits for a present. A render thread that falls behind skips late frames' draws (in-between frames first; real frames only when a later one is filed or the game waits for the ring or a vertex slab) and keeps their uploads; the `present N:` line counts it (stage 7c, D112). Default 1 since its hardware runs 7C1–7C4 (D112); 0 gives `VSync`'s presents back. `realtime=0` is unchanged either way |
| `xa_ahead=0` | with `cd_native=0` only (D93): the XA music's sectors read one at a time on the game thread. Default 1 since D68: read ahead of the CD head on core 1 (D64), the same sectors, after level changes too (D78). An `xa N:` line every 300 vblanks; its last field counts the asks for a window that found none to reuse (0, or a few when the reader falls behind; hundreds in a row is a stuck read-ahead) |
| `cd_native=0` | the disc read through the CD model's sectors, as before D93 (`xa_ahead` then applies). Default 1 since D93: the disc read natively, a CdRead as one read of a file at an offset (from `manifest.json`, or the image's own directory) on a worker thread on core 1 at priority 0x90, and the XA stream is read ahead from where it starts there, keeping the sectors of the channel that plays, instead of `xa_ahead`'s windows. The same bytes and the same ticks as the sector reads. The `cd:` line's reads and time then are the worker's; its last part, the time the game thread waited for its CdReads, is the load time to compare. The `xa N:` lines count the stream's chunks as windows. With the digital copy (D157) the worker is on core 2 at 0x88 instead (its stream chunks are 50 ms decodes, D158; the start-up `cd:` line names the core and priority either way), and a `cd: digital copy:` line follows: blocks decoded and the time, the file reads, for the game thread's handle and the worker's |
| `cd_async=0` or `1` | with `cd_native=1`. `0`: a CdRead completes inside CdRead, the loading screen still for the read's time. `1` (D159): it completes at the first vblank (or CdSync poll) after the worker is done, and the loaders, which poll once a frame, animate meanwhile as on the PS1; a loop that waits for a read without a vblank (the game's `CDLoadSync`) sleeps until the worker is done. Defaults to 1 for digital copies and real-time disc images (#417). Extracted files and disc images under `realtime=0` default to 0. Use `cd_async=0` for repeatable image timing when comparing replays. |
| `cd_helper=0` | with `cd_native=1` and the digital copy: no helper thread. Default 1 (D158): the second half of a long read of the copy (four blocks or more) is decoded by a helper on core 1 (below the walk and the presenter) while the worker, on core 2 below the render thread, decodes the first. With an image or files there is no helper either way |
| `gpu_opaque=0` | GPU: every atlas triangle drawn with the `discard` shader. Default 1 since D68: with `tex_cache=1`, triangles whose texture has no transparent or semi-transparent texel are drawn by a shader without `discard`, the same pixels (D65). The `atlas N:` lines count them |
| `gpu_direct=0` | GPU: each widescreen or 60 fps picture copied into its own slot, and the screen cleared under it, as before D69. Default 1: a picture that is one of the game's draw areas whole is shown straight from it, and when the game clears that area for a later frame the slot takes its texture instead of a copy (one full-screen GPU pass fewer per picture, the same pixels). The `gpu N: ... presentation pictures` line every 300 vblanks counts them |
| `gpu_lean=0` | GPU: the 40-byte vertex everywhere. Default 1 since D74 (hardware logs `hw-main-2a0691c` and `hw-pr49-i1` ran with it, no fault): with `tex_cache=1` or `tex_filter` and neither `persp` nor `subpixel`, a 28-byte vertex instead of 40 (the same pixels), and one atlas lookup for a quad's two triangles (D70). The `gpu_time=2` line's vertex upload KB shows it |
| `parse_thread=0`, `1` or `2` | `0`: PsyCross's OT walk on the game thread, as before D71. `1` (D71, D74; the default until #195): with `gpu=1` and `render_thread=1`, the walk runs on a thread of its own (core 1) from a copy of the frame's primitives while the game goes on. `2` (the default since #195, D187): as 1, but a list handed over while a job of the presenter's thread is pending (30 Hz with in-between frames, the title, the attract demos) is walked on the game thread from the copy, so it doesn't preempt the presenter on core 1. The same commands; the owner's 60 HZ play has no presenter job, so there 2 is 1. The `parse N:` line shows the thread's time, those walks apart, and the game thread's waits |
| `pres_core=2` or `3` | The presenter's thread (`pres_thread=1`): `2` on core 2, behind the render thread; `3` on core 3 if the start-up `cores` line allows it. Default 1, core 1 (D126, D187) |
| `pres_pressure=1` | Experimental (#198), off by default. In real time with due presentation enabled, four consecutive waits of at least 4 ms for a free presenter buffer request a display hold. The next 60 jobs cannot request one. The `pres buffers` line counts requests and total wait time. Compare late vblanks, actual pictures and game-thread waits on the same route. |
| `pres_prio=N` | The presenter thread's priority, 0x40 to 0xBF (default 0x9A, behind the parse thread's 0x98; 0x96 puts it ahead) (D187) |
| `vc_lazy=1` | With the wobble fix on: the presenter's projections each worked out when first read (#193), the same pictures. Default 0 since #198: worked out as the presenter makes them; on hardware the lazy form locked the game-over screen at 60 late vblanks a 300 and gained nothing in Toasty (D186, D187, D197) |
| `vc_lazy_logic=0`, `2` or `3` | With the wobble fix on (whatever `vc_lazy` says, since #198): the logic draw's projections. `0`: each one worked out at once on the game thread, as before #179. `2`: every one kept for the OT walk to work out. Default 1: kept only while the previous frame's walk was idle, and only at 60 Hz logic or 30 fps (at 30 Hz with in-between frames the walk shares core 1 with the presenter). `3` (#204): as 1, and also a quota of each frame's first projections kept while the walk is still running, sized from the walk's idle time before the game thread's last projections in recent frames, with an eighth of the walk's window as headroom; a `vcache quota:` line every 300 vblanks gives the average quota, how long before the game thread's last projections the walk ended, and the frames it was still running then. The same pictures either way; the `threads:` start-up line logs it, and the `vcache records:` line and `vpk-perfcount-vc` count what was kept (D188, #196) |
| `fast_render=0` | The arena build only (`-DSPYRO_NATIVE_MEM=OFF`): the renderers as translated from the asm, on PsyCross's GTE decoder. Default 3, and the only choice in the native build: the renderers as readable C (D124, the Vita's default since the owner's decision of 2026-11-09), no GTE data registers or commands, no PS1 scratchpad, spill area or hand stack; on hardware (7D2a/7D2b, `tools/vita/fps-runs/README.md`) 5% lighter than the register-file build of `fast_render=2`, which went in D127 with `1` and `ngte_fx` (any other value is taken as 3). The log's start says which (`fast_render=N: ...`) |
| `native_draw=0` | The hand renderers' primitives as PS1 primitives that PsyCross's OT walk parses. Default 1 since D91: the primitives (the environment, the sky, the regular, lit and specular mobys, Spyro) reach the walk as native draw lists, records of their words that the walk turns into the vertices PsyCross would make of them (D82, D86, D91; the same triangles in the same order). A `native draw N:` line every 300 vblanks counts the primitives walked, the markers in the OT, the records' KB and the packets the walk still parses itself |
| `nd_ab=1` | With `native_draw=1`, a timing run: `native_draw` 0 and 1 take turns by blocks of 8 lists (the first 2 of each not counted), and the `draw ab N:` and `parse ab N:` lines give each one's renderer, walk and wait microseconds. `tools/vita/nd_ab_summary.py spyro.log` sums them (D91) |
| `nd_direct=1` | With `native_draw` 1 or 2 and the lean GL vertex (`gpu_lean=1`, `gpu_fused=1`, no `persp` or `subpixel`): the walk leaves each triangle it makes in the GL's form (its UV box in the vertex's spare bytes) and lists them, and the render thread draws the vertices as they came, adding only the atlas offset and two flags per triangle in a side stream, instead of re-making every vertex (`expand_lean`). The same attributes, so the same pictures (D99). Default 1 since D105 (the walk's box as SIMD); `0` gives the render thread's `expand_lean` as before. `2`: the walk only lists them, and the GL side converts them as well and compares (diagnostic; the `gpu N: nd_direct=2` counts must say 0 differ). With `gpu_parts=1` (default 0: its clock reads cost the GL side 0.17 ms per vblank on hardware), a `gpu parts N:` line every report splits the GL side's time per vblank: the vertex buffers (and their expand), the draws' work before their batch, the target logs' copies, the batches' GL calls, and the time inside `sceGxmBeginScene`/`EndScene`; and a second `gpu parts N:` line the whole time of each entry point (`GR_DrawTriangles` and the GL calls in it, `GR_ClearVRAM`, `GR_CopyVRAM`, `GR_ReadVRAM`; D105) |
| `gpu_join=0` | GPU: each of PsyCross's draws its own GL draw, as before D74. Default 1: consecutive draws with the same target, clip, drawing offset and blend go to the GPU as one, split only where the program changes (the same pixels). In Toasty's busy views 150–200 draws a picture became runs of the same program instead of a draw each time the texture format or textured/untextured changed |
| `gpu_uber=1` | GPU: with the atlas (`tex_cache=1`), the opaque textured and untextured triangles of a draw in one program, so a draw where they alternate has no program change at each switch (the same pixels; untextured pixels then sample a texel they don't use). Default 0: on a Vita it saves nothing once draws are joined (run I1, D74) |
| `gpu_fill=1` | GPU, diagnostic: per picture, a `gpu N: gpu_fill=1:` line with the pixels each kind of draw covers (plain atlas, discard, blend, untextured), how many runs of each, and a model of what the GPU shades with its hidden-surface removal; and the game's draws and how many could join (D74). Costs CPU: measurement only |
| `gpu_bench=1` | GPU, measurement: each 300-vblank window draws with one of D74's five variants in turn (two change the picture on purpose) and times the GPU's scene every 16th picture: `gpu N: gpu_bench=1: VARIANT: the GPU's scene X ms a picture`. Run I1 (`tools/vita/fps-runs/README.md`) |
| `dynres=1` | GPU: dynamic resolution (D75). A developer's key since D153, when the menu's `DYNAMIC RES` row went: read only with `config_version=5` in the file (the test tools write it); a line from an older file isn't taken, and the menu's next save drops it. Default `0`: always native, as before. `1` (auto): the targets drawn at 88%, 75% or 67% of the screen's pixels only while the GPU's time per picture (from vitaGL's scene fences) is over its vblank, back up when it fits again; a `dynres N:` line per report. `88`, `75`, `67`: that scale always. Only at `res=native`. On hardware a lower scale saved little (run J6, D75) |
| `gpu_meter=1` | GPU: the GPU time meter (vitaGL's scene fences, D75) with `dynres=0`: a `dynres N:` line and a `gpu meter N:` line per report (the GPU's time per picture by kind of scene: the game's frames, texture decodes, other, the present) |
| `atlas_cpu=0` | GPU: new texture blocks decoded into the atlas by a GPU pass, as before D79 (each pass a scene over the whole 2048×2048 atlas: ~10.5 ms of GPU on hardware, K3). Default 1: decoded on the CPU straight into the atlas texture's memory, the same texels, no GPU scene; an `atlas N: atlas_cpu=1:` line per report gives the CPU's time per 32×32 block. `atlas_cpu=2`: the GPU pass, then each block it drew compared with the CPU's decode (`atlas N: atlas_cpu=2:` lines; a `glFinish` per pass, for a hardware check only) |
| `log_sync=1` | the log written by each thread that logs a line, as before D75. Default 0: a writer thread on cores 1–2, so the game thread never waits for the memory card |
| `widescreen=0` | 4:3 instead of the default 16:9 (a wider view filling the screen; the game itself plays exactly as in 4:3; `docs/presentation.md`) |
| `interp=4` | the menu's `60 FPS` row (decisions D44, D148, D150): `4` 60 HZ, the default since D150, the game's logic itself at 60 Hz in play (D130), read at start, on the US disc and on PAL (US timing, D150); not with `pal50=1` or another disc, where it runs as 1 and the log says so. `1` INTERPOLATED, an extra in-between picture each tick (camera, Spyro, enemies and objects, their animation, particles). `0` OFF, 30 fps. `interp=2` (no animation blending) and `interp=3` (camera only), D44's diagnostic values, are read as 1 since D148 (the log says so; the menu writes the 1 back). A default an older menu wrote is read as today's, 4 (D150, as D68 did for its switches): `interp=0` without `config_version=4` (off was the default from D44 to D149), and `interp=1` without `config_version=2` (on was the default before D44). Written by hand, `interp=0` needs a `config_version=4` line too (the menu writes it) |
| `widescreen_exact=1` | keep the original 4:3 game logic in normal play too (one extra hidden draw per tick: slower). By default the 16:9 view is drawn once and enemies at its edges act as on-screen ones; attract demos always keep the 4:3 logic |
| `shot_hold=MS` | after each shot, hold the game until `hold.ack` appears in `ux0:data/spyro/`, at most MS ms (Vita3K window captures) |
| `hang_dump=0` | no crash dump when the game freezes. Default 1: 20 s after a `hang:` line, if the game is still stuck, the app stops itself so the Vita writes a crash dump (see "If the game freezes", D73) |
| `hang_test=V` | tests: the game thread spins from vblank V, so the watchdog's `hang:` line (and with `hang_dump=1` the crash dump) can be seen. `hang_test=V,wait` blocks it on a semaphore instead |
| `vcount_test=N` | tests: the display's 16-bit vblank counter wraps N vblanks after start-up instead of up to 18 minutes in. Before D90 the game froze at that wrap; now the count is widened and play goes on |
| `poke=V:ADDR=VALUE` | at vblank V, write a 32-bit word into PS1 RAM (hex; tests, like the linux32 host's `--poke`; up to 16) |
| `interp_budget=0` | the game thread's safety net off: with 60 fps on, the in-between picture always runs. Any other value (the default; a menu row with milliseconds until D75) keeps the net on: the in-between picture is skipped only while the game thread's own CPU time per tick with it, averaged over a few ticks, would pass 15/16 of the tick, which would slow the game down (D28). Then 30 fps is held for at least a second (D68). The GPU and the render thread never skip it: where the GPU can't keep up, `dynres` lowers the resolution instead (D75) |
| `pad=` touch | in a pad script, `tap=X,Y`, `hold=X,Y` and `swipe=X,Y` (percent of the screen) play a gesture on the front touch screen (tests of the tap that opens the menu) |
| `menu_test=V1,V2,...` | tests without a controller: open the options menu at these vblanks (up to 4) and press down, right, up, right, circle (60 fps one step on, widescreen toggled, close) |
| `menu_keys=B1,B2,...` | with `menu_test`: press these instead (`up down left right cross circle triangle start`, one per 4 pictures; end with `circle` unless an action closes the menu), to test any row (D50) |
| `skip_logos=1` | start at the title: no Sony or Universal logo and no title flythrough (the menu's `SKIP INTRO LOGOS`; everything they load still loads; D50) |
| `tex_filter=N` | GPU: smooth textures; 1: bilinear (cheap); 2: 3-point, N64 style (costs more GPU); 0, the default, keeps the PS1's sharp texels (decisions D39, D43). A developer's key since D153, when the menu's `TEX FILTER` row went: read only with `config_version=5` in the file (the test tools write it); a line from an older file isn't taken (the textures stay sharp), and the menu's next save drops it |
| `wobble=1` | GPU: the PS1's wobble, its texture warping and whole-pixel vertices (`persp=0 subpixel=0`; the menu's `WOBBLE FIX` OFF, `PSX WOBBLE` ON before D282). Default `0` since #177 (D194, the owner's decision): the fix on, both halves (`persp=1 subpixel=1`), which runs the vertex cache (see `vcache` below). The test tools write `wobble=1` (see "Config files from before PSX WOBBLE" below) |
| `persp=0`, `subpixel=0` | GPU: developers' keys since #177 (D194), on by default with `wobble=0`. `persp`: perspective-correct textures on 3D polygons (no PS1 texture warping; D39). `subpixel`: 3D vertices at their exact positions instead of whole pixels (no PS1 wobble; D39). A line wins over `wobble=` for its own half, wherever it is in the file; when the two halves agree, the menu's row shows them. The menu's `PERSPECTIVE TEXTURES` and `SUB-PIXEL VERTICES` until #177 |
| `draw_distance=N` | the world's detail and the objects drawn further away, percent, 100 to 400: `400` (the menu's `DRAW DISTANCE` `MAX (ADAPTIVE)` since #261; past 2× only with 60 HZ in play, where `dd_budget` measures the draws), `200` (MAX from #260 to #261, 2X before) or `150` (no menu values: the row shows `200%` or `150%`, and left or right goes to `NORMAL`, the nearer; a `200` an older menu saved reads as `400`, see "Config files from before MAX was 4×" below); default `100`, the original (`NORMAL`; D49). Picture only; the game plays the same. Costs frame rate in open areas, see "Testing the draw distance" |
| `dd_budget=auto` | with a longer draw distance and 60 Hz logic in play: the limiter keeps each draw under a work budget sized from the game thread's measured time per logic frame (the default since #212; `src/platform/vita/lod_time.c`). The time is the update plus the logic draw without its VSync waits (the walk's join included), against a target of 14.5 ms of the 16.7 ms frame; a frame over it cuts the budget at once, eight frames with 1 ms or more to spare let it grow 2 KB a frame, between 48 KB and the span the draw has. Needs `stats=1` (the default; else a fixed 48 KB). `dd_budget=1`: a fixed 48 KB of primitives, the default until #212 (D175). `dd_budget=N` (2-1024): a fixed N KB. `dd_budget=0`: no work budget, only the buffer's limits, as before #180. The start of the log says which (`picture: draw distance ... (dd_budget=...)`); the `lod` lines count the budget's back-offs, how many held the draw at 1x (#200), and with auto the budget and the time (`budget 61 KB (auto, 48-96 KB, worst 15.9 ms, 2.1 ms left; 3 over)` or `budget held at 1x: 15.2 ms used of 14.5, worst 17.0 ms (48-52 KB)`; the range and the worst frame since #224). No menu row |
| `tex_cache=0` | GPU: decode textures from VRAM per pixel instead of the decoded atlas (`tex_cache=1`, the default, gives the same pixels faster; D41) |
| `shader_cache=0` | GPU: compile every shader program at each start, as before #201. Default 1: a program compiled once is kept in `ux0:data/spyro/shader_cache/` (one `.bin` a program, from vitaGL's `glGetProgramBinary`; the installed vitaGL has no `HAVE_SHADER_CACHE`) and later starts load it instead of compiling (10 s of start-up on hardware before). A binary's key covers its sources and attribute bindings, the compiler's options, the vitaGL and vitashark libraries linked and the `libshacccg.suprx` found; the folder's `stamp` file holds the last three, and a different one empties the folder. A file that doesn't match or link is removed and the program compiled. The log: `gpu: shader cache ... stamp ...`, a `gpu: program N (...): loaded from the shader cache (hit)` or `compiled (cache miss)` line a program with its time, and the `gpu: shaders compiled in N ms: P programs, H from the shader cache ...` total. Deleting the folder is safe: the next start compiles and writes it again |
| `state_slot=N` | the menu's state slot, 1–3 (the menu writes it) |
| `state_test=V:save:N,V:load:N,...` | tests without a controller: save or load state slot N at vblank V (D51; up to 8) |
| `bug_report=0` | the bug report's recorder off (the menu's `BUG REPORTS` row; D308) |
| `bug_report_secs=N`, `bug_report_kb=N` | the seconds of `last.txt` (60), and the most memory the input log may take (4096 KB) |
| `bug_report_test=V` | tests without a controller: a report at vblank V |
| `bug_report_state=1` | for developers: the report also has `state1.bin`, a save state of that moment, so that `tools/bugrep_replay.py` can compare everything. It holds the disc's data: never share it (D351) |
| `bench=1` | GPU: measure the picture options (leave the game alone for ~4 minutes; `bench final` lines in the log; D41) |

**Options menu:** hold SELECT and press START, or tap the middle of the front touch screen, in any screen. The game stops while the menu is open. The rows are grouped under section headers (PICTURE, CONTROLS, GAME, SAVE); with more rows than fit, the list scrolls and arrows at the right show there is more. Up/down chooses a row, left/right (or ✕) changes it, ○ (or START, △) closes. Changes apply at once and every row is written back to `config.txt` (with `config_version=7` since #267; 6 since #177, D194; 5 since D153; 4 since D150) when the menu closes; other lines in the file stay as they were. Under PICTURE: widescreen (on by default), 60 fps (`60 FPS`: OFF, INTERPOLATED, 60 HZ; 60 HZ by default since D150, off before; `60 FPS (EXPERIMENTAL)` with ON, NO ANIM and CAMERA until D148; one row for every disc since D150, when D148's `PAL 60` row and `60 HZ LOGIC: US DISC ONLY` went), then `WOBBLE FIX` (ON, the default: the fix on, no wobble; OFF: the PS1's look; `wobble=`, D194; named `PSX WOBBLE` with the values the other way round until D282, the same `wobble=` values), `RESOLUTION` (NATIVE, PS1; 2X–4X until D85) and `DRAW DISTANCE` (NORMAL, MAX (ADAPTIVE); #260: `DRAW DISTANCE (EXP.)` with three values from D49 until then). `PSX WOBBLE` replaced D48's `PERSPECTIVE TEXTURES` and `SUB-PIXEL VERTICES` rows with #177; `TEX FILTER` (D48) and `DYNAMIC RES` (D75) were rows here until D153. The three GPU rows are hidden with `gpu=0`. The default's shader programs compile at start-up; the first time a setting needing others is chosen (`PSX WOBBLE` ON, say), they compile: the menu pauses a few seconds (the log says how long). Under GAME (decisions D50): `SKIP INTRO LOGOS` (off by default, from the next start), then the game's own cheats as one-shot actions, never saved: `99 LIVES`, `LEVELS OPEN` (all levels and homeworlds open; kept in your save once you save), `CREDITS`, and `WARP TO` (choose a level) with `LEVEL WARP` (an unused developer cheat left in the game). Press ✕ once to ask and again to apply; the menu closes, the game opens its inventory and takes the cheat there, as if its code had been typed. The cheats work only in a level (playing, paused or in the inventory), never at the title or in a demo: there they read `IN A LEVEL`. The game never sees the buttons that open or close the menu. The rows are a table that each feature file adds to (decisions D45).

**Config files from before PSX WOBBLE (#177, D194; `main.c`'s `read_config`):** an old menu's file has no `wobble=` line and every `config_version` line in it below 6, and has both `persp=` and `subpixel=` lines, as the old menu wrote every row. There `persp=1 subpixel=1` (the fix) and `persp=0 subpixel=0` (the old default) both read as today's default, `PSX WOBBLE` OFF, with a `config: persp=N subpixel=N without config_version=6 ...` line in the log, and the pair goes at the menu's next save. Mixed pairs also migrate to WOBBLE FIX ON when both keys follow the final version line in a block containing only menu keys and all nine settings used to detect an old menu file (#267, #407). Single keys and other mixed pairs keep their explicit values. Here the highest `config_version` line decides, not the last one (D68's, D150's and D153's checks still use the last): the test tools write `config_version=6` first, and a run file's own later `config_version=5` must not make it read as an old player file. With a `wobble=` line or `config_version=6`, `persp=` and `subpixel=` lines are always taken.

**Config files from before MAX was 4× (#267; `main.c`'s `read_config`):** the menu's `MAX (ADAPTIVE)` was `draw_distance=200` from #260 to #261 (`2X` before #260), and is `400` since. A `200` the menu saved then is read as today's MAX, `400%`, with a `config: draw_distance=200 from the options menu before config_version=7 is its MAX (ADAPTIVE): 400% (#267)` line in the log, and the menu's next save writes `400` with `config_version=7`. Only the block the menu writes counts: it writes the file's other lines, then `config_version=N`, then every row's key and nothing after. So the `200` is read as MAX only when the file's last `config_version` line is below 7, every line after it is a menu row's key (or a gone row's: `tex_filter`, `dynres`, `persp`, `subpixel`, `interp_budget`, `pal60`), and those lines include the nine rows every menu has written since D48 (`widescreen`, `interp`, `res`, `draw_distance`, `analog`, `free_camera`, `cam_invert_x`, `cam_invert_y`, `cam_speed`). A developer's `200` stays `200%`: the test tools write their run's lines (`frames=`, `shot=`, `pad=`, `dd_budget=`) after their `config_version` line, or write none (the kit's `v3k_run.sh`, the autopilot's routes), and their base lines never write `res`, `analog` or `cam_speed`. So does a `200` with `config_version=7` (the menu writes back a value it didn't change), and any other value (`150` stays `150%`). The PS4 does the same with its own versions (its menu wrote `config_version=5`, 6 since #267). With `menu_test=`, the log's `menu: shown ...` line lists each row as first shown (`DRAW DISTANCE: MAX (ADAPTIVE)`).

**The test tools keep the PS1's wobble, so runs compare with the host:** `tools/vita/hw.game`'s `hw_config_base` writes `config_version=6` and, with the host's lines, `wobble=1` (not with `DEVICE_DEFAULTS=1`, which gives the device's defaults: the fix on); its `v3k_config_base`, for the kit's `v3k_run.sh` (the autopilot's Vita3K routes), writes `realtime=0` and `wobble=1` (the same `REALTIME=1` and `DEVICE_DEFAULTS=1` exceptions); `tools/vita/vita3k_run.sh` writes `config_version=6` and `wobble=1` with its other host lines. A run's own `persp=1 subpixel=1` after them still turns the fix on (as `pause-ws-wobble`, `wobble60` and `owner60` do).

**Quick save (the menu's SAVE section, decisions D51):** `STATE SLOT` picks slot 1, 2 or 3; `SAVE STATE` saves the whole game there, `LOAD STATE` (its value names the level the slot holds, or `EMPTY`) puts it back exactly as it was. Choosing either closes the menu; the save or load happens a moment later, at the start of the game's next tick, and a panel says what happened for about 2 seconds (`STATE 1 SAVED`, `STATE 2 LOADED`, `NO STATE IN SLOT 3`). States are separate from the game's own memory-card saves, which work as before; loading a state doesn't change the memory card. A state only loads in the build that made it: after installing a new VPK, old states show `OTHER BUILD` and are refused. There is no automatic save when the app is suspended or closed.

The log has two kinds of line every 300 vblanks (5 seconds at full speed):

- `vblank N: 300 vblanks in T ms (R per second), P pictures, L vblanks late`. R should be about
  60: the game keeps real time and catches up after slow frames. P is how many new pictures were
  shown, so P/5 is the frame rate (the PS1 game draws at most 30 a second). L counts vblanks the
  game was late for.
- `time N: per vblank ms game … ot … raster … spu … present … wait …; busy B%, worst vblank W ms`
  is where the CPU time went, per vblank (16.7 ms at 60 Hz): game logic, PsyCross's OT walk, the
  rasterizer (with the GPU: handing the triangles to vitaGL, VRAM uploads, readbacks), the SPU/CD
  models, the picture upload, and waiting for the display (with the GPU this includes waiting for
  the GPU to finish).
- With the GPU, also `gpu N: D draws, T triangles, P presents, U VRAM uploads (X ms), C copies
  into targets (M moves between them), R readbacks (… replayed; Y ms), K targets at W×H`, counted
  over the same 300 vblanks. W×H is the size the GPU draws a 512×224 game buffer at (`res=`).
  The upload and readback times are CPU time.
- With the GPU, also `gpu N: timed frame F ms, GPU tail after the CPU G ms`: one frame in the
  window is timed with `glFinish` before its first draw and before its swap. F is that frame from
  its first draw to the GPU being done (CPU and GPU work overlapped); G is how long the GPU still
  worked after the CPU had sent the whole frame. A G near 0 means the GPU keeps up at this
  resolution; the frame is ~G ms late on screen at most, once per 5 seconds. Only with
  `gpu_time=1` or `2` (default 0 since D68).
- With `gpu_time=2`, also `gpu N: gpu_time=2: the timed frame's scene took the GPU S ms after its
  last draw` (S: the GPU's own time for the game's picture, timed with a `glFinish` at the capture;
  the timed frame's tail is then only the capture and present passes) and `gpu N: gpu_time=2: G GL
  draw calls for D game draws; vertex uploads K KB in T ms`. See `docs/fps-plan.md`.
- At start, `clocks: ARM … MHz, bus …, GPU …, GPU crossbar …` gives the clocks the Vita actually set
  (`main.c` asks for 444, 222, 222 and 166).
- With `widescreen=1` or `interp=1`, also `present N: T ticks; per tick us: logic draw …, passes
  …, snapshot …, blend …; I in-between frames, S skipped for the budget, O otherwise`. I/T is
  how often the 60 fps picture made it; S counts ticks the budget turned it off.
- With `persp` or `subpixel` (the wobble fix: the default since #177, D194; not with `wobble=1`),
  also `vcache N: … per frame P projected …, Q polygons, A% with every vertex found, B% of vertices
  found; expand E ms`. A is the share of 3D polygons drawn with the fix (the rest are drawn as on
  the PS1); E is the CPU time spent preparing the vertices over the 300 vblanks. `0 projected`
  means the renderers aren't feeding the cache and the options draw as off (main from D72 until
  D89). The fix has found more vertices since: a vertex the GTE clamped is drawn at its exact
  place (D195), a world grid's moved inner point is derived from its quad (D176), an ambiguous
  key's vertex takes a depth from the frame's order (D178), and the hand renderers hand over the
  vertices they make in screen space (D182). On `owner60` that took polygons found whole from
  93.30% to 99.62%. Lines with each report:
  - `vcache N clamps:` the totals behind A and B, projections clamped (and drawn exactly),
    polygons that fell back on an invalid key, and the vertices not found split by reason (no
    entry, invalid, ambiguous) (D195).
    The polygon and vertex lookup totals include only completed walks (#419). A walk still
    running at the report boundary contributes all its lookups to the next window. Logic and
    presenter walks publish separately. Frame counts, projections and the work line are sampled
    independently, so their windows can differ slightly from the lookup window.
  - `vcache N logic:` and `vcache N pres:` the logic draw's frames and the presenter's apart;
    `vcache N work:` where the cache's work ran (game thread, presenter's thread).
  - `vcache cost (the game thread):` and `(the presenter's thread):` divisions, probes and table
    lines per projection and per vertex looked up.
  - `vcache derived:` no-entry vertices drawn with their polygon's depth, at the projection before
    the renderer moved them or at their key, and those left with no entry (D176). Since #202 the
    last figure counts those at that projection with its own depth, where the plane through the
    quad's other corners gave none (big close grid quads). Since #211 the bracket after "left with
    no entry" splits them by renderer. `missed N` counts vertices the cache should have placed
    for 3D renderers. The target is 0. The bracket lists every nonzero class by its hand C name,
    largest count first, with ties in renderer order. An unlisted renderer counts as `other`.
    The counts add up to N. For example, the old route S counts now read
    `missed 25 (top: ParticlesDraw 10, EnvDraw 6, PortalSkyPlain 5, MobyShadows 4)`.
    With no misses the line reads `missed 0 (top: none)`. `exempt E
    (outside the renderers O, portal faces F, no projection P)` are vertices nothing should place:
    - outside every renderer (the HUD's text and boxes, fades, borders: the game's own C);
    - a portal's face (screen corners clipped flat at the portal's outline);
    - no projection (`VCX_NO_PROJ`, #216, D218): a point the PS1 draws from a projection the GTE
      couldn't give, because it's behind the eye (SZ3 0, MAC3 below 0). These are a glow's rim or a
      moby shadow's corner whose own point names such a projection, and since #217 (D220) a world
      split point with an end behind the eye (its key marked `HK_NOPROJ`). The PS1 still draws them
      (a glow's centre clamped to x = −1024), so they're drawn as the PS1 draws them. Since #266
      (D257) a world polygon with such a corner also counts its other vertices with no entry here
      (`vcache world no projection:` below).

    `unmarked U` are in frames where no renderer told the cache its primitives (`psx_vc_ctx`,
    `psx_vcache.h`), so nothing says which. The class comes from the ranges of primitives (and `native_draw` records)
    each renderer wrote in the frame, not from the walk's timing; the classes add up to the "left
    with no entry" figure.
  - `vcache resolved:` ambiguous keys' vertices given a depth from the frame's order, and those
    left ambiguous (D178).
  - `vcache hooked:` no-entry vertices found from a renderer's hand-over, by renderer, and the
    hand-overs kept or dropped (D182). Since #202 also: cuts at a portal edge's pixel that another
    cut placed up to 2 px away, merged into one place (their mean, on the edge; before, the key
    was dropped: most of the misses as Spyro flies into a portal), and hand-overs of a shadow's
    corner or a glow's rim whose source key is ambiguous, with the vertices then found from the
    frame's order (drawn at their own key). `particles`: the particles' screen-facing quads'
    corners (#209, D207); a particle corner counts only where no other renderer placed the key.
    Of the Vita3K routes only `stone60` (#210) draws them: the stars round Spyro when the ram
    butts him (the windows to 7,800 and 8,100), as its portal walk and fly-in give the merged cuts
    (the windows to 6,600 and 6,900). `moby sprites` (#243, D259): the corners of a moby's
    screen-facing squares (`moby_hand.c` `DrawSprite`: a POLY_FT4 at its first vertex's
    projection, sized by its depth; MobyDraw's and SpecDraw's, the attract demo explosion's
    sparks), which handed nothing over before. Each corner is handed over as an offset from the
    centre's projection (`VCD_MOBY_SPRITE`, the lowest priority, as `VCD_PARTICLES`: it gives way
    to every other renderer's place and is no source for another), and the walk uses it only for
    a MobyDraw or SpecDraw polygon that #197 wouldn't take (without that gate one 4×1-px sprite
    #197 had found changed). Host demo routes D and D60 (`docs/host-build.md`): 2,276 by their
    end, missed 2,511 → 0 (MobyDraw 2,508 and ParticlesDraw 3, the 3 by the four-corner anchor
    in `vcache own points:` below); 0 on every gameplay route. Vita3K `demo60` and `toasty60`:
    2,276 in the window to 5,100 (where MobyDraw's missed 2,508 were), 0 on the other routes;
    `demo60`'s `vc.misses` −38%.
  - `vcache cut fraction:` (#215, D213; fallbacks #230, D248) `<hk_frac> vertices with no entry
    found at their cut's own fraction; <fr_kept> cuts placed so, <fr_nosrc> with an end not usable
    or more than 8 pixels off (#215); fallbacks: <fa_kept> places kept, <fa_seed> from a cut of a
    cut, <fa_found> vertices found so (#230)`.
    - **How it works:** `ClipSky`'s cuts on the portal outline hand over their side's own fraction
      (`VCD_T`). Where the hand-overs leave the key with no place, `frac_hand` places the cut that
      fraction of the way between the side's ends, at 1/w-linear depth, within 8 px, in a per-table
      `fr[256]` store. Since #230 a key that hk and fr both leave with nothing can also have a
      fallback place in the same store (`FR_ALT(key)`, which matches no screen key). No hand-over
      reads either. The walk takes them after the hand-overs, only in a PortalSkyPlain,
      PortalSkyFog, outside or unmarked polygon, and not where #197 would take the polygon.
    - `hk_frac`: vertices found from an fr place or a fallback. They count in the hits and in
      `hooked` too.
    - `fr_kept`: cuts placed at their own fraction, or merged with another place at their key
      within 2 px (their mean). Two places further apart are both dropped (to the fallback since
      #230).
    - `fr_nosrc`: cuts not placed: an end with no usable place or depth, no depth pair at all, or
      a place more than 8 px from the key. Since #230 it doesn't count the place-only calls (below).
    - `fa_kept` (#230): fallback places stored or merged. Their sources:
      - a cut of a cut on one pixel: hk's old place, when the second cut kills the key (`fa_seed`);
      - a cut made from a fallback end;
      - both places when fr drops two more than 2 px apart, or a place at a dead fr slot;
      - a cut whose ends' depths are 4x apart or more, with the nearest pair's depth;
      - hk's place for a place-only sky cut (hk placed it with no depths), with the nearest pair's
        depth, so a cut made from it has an end.

      Two fallback places at one key: the same point adds depths, within 2 px their mean,
      otherwise the one nearer the key's pixel centre. A fallback is never dropped.
    - `fa_seed` (#230): cuts of a cut on one pixel whose key hk dropped, with hk's place offered as
      the key's fallback. Each offer is counted, kept or not: one the fallback doesn't keep (a
      nearer place is there, or the store is full) is in `fa_seed` but not in `fa_kept`.
    - `fa_found` (#230): vertices found from a fallback. They count in `hk_frac` too, and in
      `hooked` as `sky clip`.
    - A full fr store counts in the `vcache hooked:` line's `not kept (full)`, not here.
    - Since D248 every PortalSkyPlain and PortalSkyFog vertex is found on the host routes and on
      `stone60`. Its window to 6,600 reads `310 ... 277 ... 0 ...; fallbacks: 209 ..., 12 ...,
      38 ...` (#230's run).

  The next lines count the renderers' own points. These are the wobble fix's later steps. Each
  one runs only for a polygon that every earlier step left unfound, so every polygon found
  before keeps its drawing. No hand-over reads their stores. A `full` count above 0 means a
  store ran out in some frame; it has been 0 on every route.
  - `vcache own points:` (#216, D218) `<own_found> vertices found from their renderer's own point
    (<own_amb> of them at an ambiguous key, and <own_over> found ones of their polygons drawn at
    theirs); <own_kept> own points kept, <own_nosrc> with no source, <own_full> not kept (full)`.
    - **How it works:** glows and moby shadows name each screen point by the projection that made
      it (`VCD_SELF`, or `VCD_OWN` on a hand-over: the source's own point plus the offset). Since
      #217 (D220) the world's split pieces name their corners the same way. The points are kept
      per key and anchor (the polygon's first vertex; a world piece's corner number) in a
      per-table store. Two different points under one key and anchor leave neither (dead).
    - **Particles (#231, D251):** since D251 the step also takes ParticlesDraw's screen-facing
      quads (`VCX_PARTICLES`). A quad names its centre (`VCD_SELF`, the last projection) under the
      anchor of its first corner's key, and its four corner hand-overs add `VCD_OWN` with that
      anchor (the centre's own point plus the corner's integer offset). This finds the corner that
      two quads side by side (a ram's stars) share on one pixel: each quad hands it over from its
      own centre's exact place, 0.2–0.5 px apart, so the hand-over drops the key (D182). The
      hand-over itself is as before (`hk_place` ignores the anchor for an offset). On the host
      (2x, 16:9) ParticlesDraw's missed went to 0: S 10 → 0, Si 20 → 0, S60 8 → 0.
    - **Moby sprites and the four-corner anchor (#243, D259):** since D259 the step also takes
      MobyDraw's and SpecDraw's quads (`DrawSprite`'s screen-facing squares, `moby sprites` on the
      `vcache hooked:` line). A sprite names its centre (`VCD_SELF`: the record's projection of
      its first vertex, `nvert - 1 - i0/4` vertices and `nspr` sprite projections back,
      key-checked) and its corners as its own (`VCD_OWN`). Particle quads and sprites now anchor
      their own points on all four corners' keys mixed (`VCD_QUAD_ANCHOR`, `psx_vcache.h`), not
      the first corner's alone, and the walk mixes a quad's four keys the same way. Under one
      first-corner key, two particle quads of different sizes (the attract demo's, key
      (47,100) at vblank 5,456) named different centres, so their own points died: those were
      the last 3 ParticlesDraw missed on host D and D60 and in Vita3K `demo60` and `toasty60`'s
      window to 5,700. They went to 0.
    - `own_found`: vertices of a GlowsAndSparkles, MobyShadows, EnvDraw, (since D251)
      ParticlesDraw or (since D259) MobyDraw or SpecDraw quad's polygon found from them. These
      count in the hits, not in `hooked`. D251 added the particle quads' vertices: host S 133 →
      143, Si 264 → 284, S60 215 → 223; T stayed 3,514. D259 added the sprites': host D and D60
      552 → 784 (`own_kept` 128,742 → 134,498); S, Si, S60 and T unchanged.
    - `own_amb`: those of them whose key was ambiguous. They aren't counted in `resolved`.
    - `own_over`: that polygon's vertices that were already found but were drawn at their own
      point too, so all of its depths come from one projection.
    - `own_kept`: own points stored.
    - `own_nosrc`: namings that couldn't be kept, because the projection named isn't the key's or
      the hand-over's source has no usable own point. #226 tagged them:
      - **Moved world corners, no longer counted.** Up to #226 the count also held every world
        corner that GridCorrect moved after its projection: 99% of it, about 60,000 a route on the
        host routes. Those corners are kept as their piece's own instead (`sp_moved` below), so
        #226 stopped counting them here.
      - **Log-full frames, fixed by #237 (D253).** After #226 what was left was world corners
        named in a frame whose order log is full (`VC_LOG`, 8,192 projections): the cache couldn't
        name a projection the log never took. That was 28 on host S (74 with `--interp`), in the
        vblanks 13,128–13,142 and 14,150–14,158, and 0 on P, Pf and T, at 30 Hz and with
        `--interp`. From #231 (D251) the count also held the particle quads drawn in such frames
        (their centres and corners): S 28 → 618 (590 more: 118 centres and 472 corners), Si 74 →
        1,214. The same limit left EnvDraw's 6 missed on S and Si (D223). Since D253 such a frame
        places its later projections past the log (`vcache order past the log:` below), so they're
        named: S 618 → 0, Si 1,214 → 0, and the 6 missed went too. A projection with no place even
        there (`ord_lost`) still leaves its namings here.
      - **What's left since D253:** particle quads whose centre's own point is dead, because two
        quads with one corner-0 pixel (so one anchor) name different centres under it: 16 each on
        host S60 and T (D251; the same 16 after D253, in #237's runs). The hand-overs find those
        polygons as before. 0 on host S, Si, P, Pf and O60 after D253. Vita3K never fills the log.
        D259's four-corner anchor left S60's and T's 16 as they were (#243's runs). On host D and
        D60 it went 68 → 72 with D259: sprite centres whose naming fails the key check, and every
        one of those polygons is found anyway.
      - **Shadow fans, fixed.** A moby shadow's fan closes on a fifth corner word that repeats
        the first corner. Its nudged copy named the projection 0 back instead of 3 back, so it found
        nothing (62 on S, 591 on T). That never mattered, because the first corner's call holds
        the same point. Since #226 it names the right projection and finds it.
    - `own_full`: not kept because the store was full.
  - `vcache world:` (#217, D220) `<der_named> derived vertices at their key with a depth the
    order's projections named, the plane giving none; <hk_own> world splits placed from their ends'
    own points, <hk_noproj> not placed with an end behind the eye`.
    - `der_named`: a quad's vertex with no entry whose derive (#183) took no place and whose plane
      gave no depth. It keeps its key's place and takes a named projection's depth. It counts in
      `derived` too.
    - `hk_own`: `SplitLast`'s split points whose ends' keys gave no source (a corner the GTE
      clamped onto the screen's limit, which other clamped points share). They are placed from
      the ends' own points instead, after the hand-over's two passes fail. Such a place counts only
      where nothing else placed the key.
    - `hk_noproj`: split points with an end behind the eye. Their key is marked `HK_NOPROJ`, and
      their vertices are counted as exempt "no projection".
  - `vcache world no projection:` (#266, D257) `<np_poly> vertices with no entry exempt because
    their world polygon has a corner with no projection (drawn affine at its keys)`.
    - **How it works:** an EnvDraw polygon with a corner that has no projection (a split point with
      an end behind the eye, `hk_noproj`, or an own point that names none) has no depth there, so
      it can't be drawn perspective-correct. The PS1 draws it affine at its keys, and so does the
      port. Its other vertices with no entry (no entry and no hand-over found them) are counted as
      exempt "no projection" (`VCX_NO_PROJ`) too, not missed. A counting change only: no answer,
      place or depth changes.
    - `np_poly`: those other vertices. In spite of the name, it counts vertices, not polygons.
    - **Measured:** host T `np_poly` 2 (frames g6469 and g6475: a world GT3 whose other corner's
      `Sp` record, D223, lies 2,641 / 3,317 px off its key, so drawing it there would put the
      corner thousands of pixels from where the PS1 draws it). T's missed went 2 → 0 and its "no
      projection" 832 → 834. 0 on host S. Vita3K `toasty60`'s window 14,400: EnvDraw missed 2 → 0.
  - `vcache world own:` (#229, D223) `<sp_found> vertices found from their piece's own split point
    or moved corner; <sp_kept> kept, <sp_full> not kept (full); <sp_wide> split points paired
    across 4x depths, <sp_moved> corners the grid moved; <sp_spread> world polygons found from
    their own points drawn affine, their depths 4x apart; <sp_res> ambiguous corners resolved with
    them, <sp_part> moved corners found where they weren't (the polygon affine)`.
    - **How it works:** a world split point and a corner that GridCorrect moved are kept, with
      their place and depths, as their piece's own (the `Sp` store, 1,024 records a table). They're
      kept under the piece's anchor, which is all its corners' keys and u/v mixed (`VCD_PIECE_V`).
    - `sp_found`: vertices found from them. They count in `own_found` too.
    - `sp_kept`: records made: split points, their moves to each emitted GT3, and moved corners.
    - `sp_full`: records not kept because the store was full.
    - `sp_wide`: split points placed only by pairing ends whose depths are 4x apart or more.
    - `sp_moved`: corners the grid moved off their projection, kept at the projection that made
      them.
    - `sp_spread`: world polygons found from their own points whose depths no choice brings under
      4x apart. They're found and drawn affine, as any polygon found whole with depths that far
      apart is, and count in the `spread` figure too.
    - `sp_res`: a world quad's ambiguous corners resolved from the frame's order near its moved
      corner's own projection. They count in `resolved` too.
    - `sp_part`: moved corners found where those corners weren't. The polygon stays affine.
  - `vcache overflow:` (#221, D229) `<ov_kept> projections recorded in the overflow, their probe
    past 32 slots (none recorded before); <ov_found> vertices of SkyDraw polygons found there;
    <full> not recorded (table and overflow full) (ov=<0|1>)`.
    - **How it works:** a record whose 32-slot probe runs out makes its entry in a 64-entry
      overflow beside the table's slots. It isn't in the frame's order, it's worked out at once,
      and it's no hand-over's source.
    - `ov_found`: vertices that the walk found there. It reads the overflow only for a SkyDraw
      polygon's vertex not found in the slots.
    - `full`: projections with no entry at all.
    - `ov=0`: `psx_vcache_set_overflow(0)` (the host's `VC_OVERFLOW=0`) turns it off.
  - `vcache Spyro and shadows own:` (#242, D227) `<pk_found> vertices found from their polygon's
    own clip point of Spyro's; <pk_kept> kept, <pk_full> not kept (full); <own_corner> shadow
    corners' own points from their corner's projection, the source's dead; <own_centre> shadow
    centres found from their own point under their own anchor, their own under the centre's
    dead`.
    - **How it works:** while Spyro is clipped at the floor, his clip points and drawn vertices
      are kept as their primitive's own (`VCD_KEEP`, in the `Sp` store).
    - `pk_found`: a SpyroDraw polygon's vertices found from them. They count in `own_found` too.
    - `pk_kept`: records made.
    - `pk_full`: records not kept because the store was full.
    - `own_corner`: a far moby shadow's nudged corners whose source key holds two of its corners,
      so the source's own point is dead. They're kept from the corner's own projection instead.
      That point gives way to every other own point and is no hand-over's source.
    - `own_centre` (#226): moby shadows' centres found from their own point under their own
      anchor.
      - **The problem:** a moby shadow seen nearly edge-on has a corner on its centre's pixel.
        That corner's own point shares (centre, centre) with the centre's own point, so the pair is
        dead and the centre's key is ambiguous. This is what left MobyShadows' last 4 missed
        vertices on host S and Si.
      - **The fix:** the renderer also names the centre under an anchor of its own
        (`VCD_CENTRE`). The walk takes that point only for a shadow polygon whose centre nothing
        found and whose (centre, centre) point is missing or dead. Every earlier step, #216's own
        points included, leaves such a polygon unfound.
  - `vcache order past the log:` (#237, D253) `<ord_x> projections of frames whose order log was
    full (8192) placed past it, for the own points' names only; <ord_lost> with no place`.
    (Since #378 a moved corner is looked up past the log as well, not only the own points' names.)
    - **How it works:** each table logs the frame's projections in order, `VC_LOG` (8,192) places.
      The first time a table's log fills, it mallocs an `Xlog` store (84 KB: a `log[8192]` of its
      own and its answers, `lc[8192]` and `lfar[512]`). The frame's later projections (not the
      overflow's) take places `VC_LOG + n` there and are worked out at once, as before. Only the
      own points' names read those places (`own_self`, `own_src`, `own_corner`, `sp_point`, the
      walk's own entries...). Derive, `resolve` (still "log full" on the `vcache resolved:` line
      for such a frame) and the cut fraction read the log alone, so every answer the log gave is
      the same.
    - `ord_x`: projections placed past the log. Host (2x, 16:9) S 9,991, Si 19,896; 0 on P, Pi, Pf,
      Pfi, S60, T and O60. Only the host's 2x Stone Hill routes fill the log. Vita3K never does
      (0 in every window of #237's eight routes), so it never allocates the store (free RAM
      unchanged, `user 242688 KB`).
    - `ord_lost`: projections with no place (`Xlog` full, or no memory). After one, an own point's
      "p back" names no projection, as every projection past a full log did before D253. 0 on
      every route.
    - **Measured:** EnvDraw missed host S 6 → 0, Si 6 → 0 (frame g6742); `own_nosrc` S 618 → 0,
      Si 1,214 → 0.
  - `vcache handover:` and `vcache handover in-between:` (with `handover=1` to `4`; D339 to D342,
    D344) the draws whose corners their renderers hand to the walk themselves, the logic draw's and
    the presenter's; no line in a window without any. `<draws> draws handed over (<vertices>,
    <faces named>), <full> without room`: whole draws and single models that had none, which are
    looked up in the table as with `handover=0`. Then what the walk did with the faces, the models,
    the triangles dropped without area, and the pinned vertices' twins (#382).
    - **How full a set got (#387):** `the most in a set: 8184 of 8192 entries, 7 of 16 ranges, 17006
      of 262130 pool words`. A set is what the renderers hand over for one list: an entry a vertex,
      a range a draw, and the words of the record pool in use, every renderer's. Each of the three
      is the most any draw of the window left there, so they can be three different draws'. Entries
      a model gave back because it was dropped whole count too.
    - **What refused:** `refused for lack of entries 4, ranges 0, pool words 0`. Each refusal counts
      once, for the first of ranges, entries and pool words that didn't fit. Together they are
      `<full>`; what is missing had another reason (a model with more vertices than its renderer
      hands over, 256, or 128 for a lit one).
    - **A near miss** is a window with 0 refusals and entries close to 8,192. A draw or model asks
      for the most it could need, so it can be refused with some entries left.
    - On the host at 4x with the budget lifted (`--draw-distance 4 --tick60 --lod-budget 1000000`,
      `handover=4`, a walk in level 52): 157 refused, all for lack of entries, in 3 of the 9
      whole windows in the level; the fullest of the other 6 had 7,709 entries. In Artisans at 2x none
      refused, at most 3,959 entries, 7 ranges and 12,305 pool words.
    - A report's figures are its window's; the host's lines at exit are the whole run's.
  - `vita the ground: terrain_gpu=1, drawn by the GPU; the models' corners: handover=4, handed over
    (#404)`, once at the start: both are on without a line in `config.txt` since #404 (DNNN).
    `terrain_gpu=0` and `handover=0` there turn them off one by one, and the line then says `drawn by
    the CPU` and `looked up`.
    - **What each needs.** `terrain_gpu=1`: `gpu=1`, `native_draw=1` without `nd_ab`,
      `subpixel=1` and `tex_filter=0`. `handover=4`: `gpu=1`, `native_draw=1`, and `persp` or
      `subpixel`. Without `gpu` or `native_draw` a line of its own says `off, it needs ...` before it.
    - **A list cut after the ground.** With `terrain_gpu=1` the `gpu N: terrain_gpu=1:` line ends with
      three counts. `N went on without the ground's depth` has to be 0: in those lists something was
      drawn over the hills for one picture. The counts before it, `lists cut after the GPU's ground`,
      say why a list went to the GPU in more than one part once its ground was sent (the first cause
      only). `by a late frame shown`, `by one shown while idle` and `by another present` cost the
      depth, so they are 0 too; `by a VRAM upload` keeps it since #404. `N vblanks kept back until
      such a list's end` counts the vblanks at which a picture would have been shown in the middle of
      such a list. One that was a vblank late by then is shown right after the list. One that was only
      due waits for the next boundary, where the list's own picture may take its place.
    - **The menu's WOBBLE FIX row** turns both off and on again in the middle of a level. The log
      says `gpu: terrain_gpu=1: off, it needs subpixel=1 and tex_filter=0`, and later `on`;
      with the fix off no `vcache handover:` line comes.
  - `wobble fix: grid_corner=1 (...), sky_cut=1 (...)`, once at the start (#401): what these two
    rules are in this run. Both are on without a line in `config.txt`; `grid_corner=0` or
    `sky_cut=0` there turns one off, and the line then says `=0 (off`. `sky_cut` takes 0.35 MB, and
    none with 0 or with PSX WOBBLE on. Without that memory it says `no memory for its lists: off`.
    What they cost on a Vita isn't measured yet. An A/B run names both values itself.
  - `vita near_split=1: ...`, once at the start (#400, D349; `near_split=` is 0 by default): the ground's
    nearest pieces keep their corners in 3D. It needs `gpu=1`, `persp=1` and `subpixel=1`; without one of
    them the line says it is off. It is for `terrain_gpu=0`: with `terrain_gpu=1`, the default since
    #404, the GPU draws these pieces itself. A mirrored piece of wall over the picture means that this GPU doesn't cut a corner
    behind the camera as Vita3K's and the Mac's do.
  - `vcache grid corners:` and `vcache grid corners in-between:` (with `grid_corner=1`, D345): the
    ground's corners the game moved on the screen, the quads with one on such a pixel, those asked
    of the frame's order, and those drawn at their own point.
  - `vcache sky cut:` (with `sky_cut=1`, D346): the portals' skies, their corners made by a cut,
    the portals' flat faces (#404) and how many of them were left to the vertex table, and the
    triangles answered from the clipper's lists.
  Since #181 (D178) each report takes the counters since the last one (`psx_vcache_stats_take`)
  instead of resetting them, so a window no longer carries over another's polygons.
- `mixer N: M vblanks mixed, X ms each, worst Y ms; game thread waited W ms in K waits; E position
  mismatches; audio queue dry D, cut C` is the sound mixer's own core (D37). X is its time per
  vblank (not counted in `time`'s `spu`, which is now only what the game thread spends on the CD
  and SPU models). W/K are the game thread waiting for it: at loads (SPU RAM writes), otherwise 0.
  E (counted from start-up) must be 0. D counts mixes that found the audio queue empty (a gap you can hear), C the times
  it was cut back to 150 ms (the game ran ahead). With `mixer=3` (D88) D is the times the output
  ring ran out (the game stopped: a load), C the times it dropped back to its level.
- `mixer N: core 1 CPU per vblank (runClocks): mixer A ms, xa read-ahead B ms, audio out C ms` (D84)
  is each audio thread's own CPU time from the kernel, per vblank over the window: the mixer, the
  XA read-ahead (with `mixer=3` its PCM decode too) and, with `mixer=3`, the `sceAudioOut` thread.
  With `mixer=1` SDL2's own audio thread isn't counted.
- `mixer N: native: PCM blocks H0 from the cache, H1 from its second way, M decoded in the
  mix; XA sectors P from the read-ahead's PCM, R decoded here; SpuWrite K calls, T ms (B blocks
  to decode again); S output grains short` (`mixer=3`, D84, D88). H0 + H1 against M is how often a
  voice found its block already decoded for its history (M is each block's first play after a
  load); P against R the same for the music. T is the game thread's time in `SpuWrite` (since
  D88 it only forgets the blocks written; the decode happens in the mix). S counts 11.6 ms
  grains with any silence (the ring ran out, or is filling again after it did).
- `audio N: ring level L frames on average (low point W), playing R ppm, clocks C ppm; F frames
  dropped back to the level; S of G grains with silence` (`mixer=3`, D88): the output ring
  between the mixer and `sceAudioOut`. W is held near 2304 frames; R is the rate it plays at
  (frames read per frame played, from 1), C the controller's estimate of the two clocks'
  difference (the game's 735 frames a vblank at the display's rate against the port's 44,100 a
  second: about −1000 ppm on a Vita). F is what it dropped after running out or when it got more
  than 150 ms ahead.

At start-up the log says which renderer runs: `renderer: GPU (vitaGL, gpu=1)` then
`gpu: GPU renderer ready (gpu=1)`. Anything else on a `gpu:` line (`shader compiler error`,
`does not compile`, `using the software renderer`) is what to send back.

Encore's `targets/vita/tools/hw_log.py` (`third_party/encore`) reads the 300-vblank lines through
`tools/vita/hw_log.json`, its `--format` file: a window is a `vblank N:` line (pictures/s from P and
T), with `late` and `pictures` from that line, `game_ms` and `busy` from `time N:`, `walk_ms` and
`join_ms` from `parse N:`, and its scene is the level the last `where:` line before vblank N names.
`hw_log.py summary` over one level's windows with `--drop-loads` gives `fps60_summary.py`'s late
vblanks and busy %. Given several logs of one pad route (A runs, then `--vs` and the B runs) it prints
each run's level changes, groups the runs by them and warns when an A/B spans route timings (hardware
session 9; Encore kb `realtime-pad-route-splits-into-timings`):

    python3 third_party/encore/targets/vita/tools/hw_log.py summary logs/hw-X1/spyro.log \
      logs/hw-X2/spyro.log --vs logs/hw-X3/spyro.log --frames 11700-21000 --format tools/vita/hw_log.json

For #198 run `python3 tools/vita/fps60_summary.py spyro.log --check-game-over`. A 300-vblank window
ending in Game Over matches the historical slowdown when at least 50 vblanks were late and the presenter
waited for a free buffer at least 200 times. The display can still show 300 pictures while the game
advances only 240 ticks. Check the transition flag before attributing an entire window to Game Over.
Exit 1 indicates a match. Exit 2 means there was no full steady window or a reported window lacked
a complete sample. Exit 0 means no match in the sampled windows. Check the late counts separately
and compare the same route through Toasty before drawing conclusions about a change.

## Controls

The PS1 pad maps one to one: ✕ ○ □ △, START, SELECT, L, R, the d-pad. The pad is reported as
a DualShock in analog mode (decisions D46), so the left stick moves Spyro in any direction, as on a
PS1 with a DualShock; the d-pad still works and wins while pressed. **L2/R2 turn the camera: push
the right stick left (L2) or right (R2).** With `reartouch=1` in `config.txt` the rear touch pad's
left/right half does the same (read with `sceTouch` since D46; before, it did nothing with the
GPU renderer). A PS TV's DualShock has real L2/R2/L3/R3 (decisions D27).

In the options menu (SELECT+START), CONTROLS:
- `ANALOG STICK` OFF goes back to the digital pad (the left stick is the d-pad, 8 directions).
- `FREE CAMERA` ON makes the right stick turn the camera in proportion and tilt it up and down.
  Let go, and the game's camera swings back behind Spyro as after L2/R2 (with the passive camera,
  the game's default, it first holds still for 90 vblanks, about 1.5 s, as after L2/R2: D162). Look mode, cutscenes
  and scripted cameras are unchanged (D47).
- `INVERT CAMERA X` flips the turn. `INVERT CAMERA Y` flips the tilt and Triangle look mode
  together. OFF: up looks down, the game's own way in look mode and flight. ON: up looks up in both.
  Flight itself is unchanged.
- `CAMERA SPEED` sets the turn speed, 50–200%.
- `CAMERA RECENTRE` OFF: the camera no longer swings round behind Spyro by itself. It keeps its
  heading and follows him; the right stick and L2/R2 turn it. Its height and distance are still the
  game's. Flight levels always recentre (D162).
- `REAR TOUCH L2/R2` is `reartouch=`.
- `TOUCH TO OPEN MENU` (on by default): a short tap in the middle of the front touch screen opens
  the menu, and another tap closes it. Swipes, held fingers and touches near the edges don't count.

## What to expect (be direct)

- **The picture is drawn by the GPU** (decisions D35), 4:3 in the middle of the 960×544 screen, at
  the screen's resolution: sharper than the PS1, with the PS1's own textures, colours and
  semi-transparency. There is no dithering. The pause and inventory screens show the game frame
  at the PS1's resolution, as the game itself copies it. (Written for the first
  build: 16:9 and 60 fps are the defaults now.) Shader compilation adds a few seconds before the first picture.
  `gpu=0` gives the CPU picture of the earlier builds.
- **Speed on hardware (first test, 2026-10-30, build `a60dd0b`): too slow.** 14–20 vblanks per
  second in 3D scenes (60 is full speed): about 120 ms of CPU per game frame against 33 ms. Builds
  from `D28` on keep real time instead (the game catches up, the audio stays whole). The GPU
  renderer takes the rasterizer, about 60% of the CPU time, off the CPU (decisions D29, D35). Game
  logic is still on the CPU, so how close the GPU build gets to 30 pictures a second is what the
  next hardware log will tell.
- **Audio**: the software SPU and XA music go through SDL2. In Vita3K the WAV the build writes
  (`wav=1`, the same samples SDL2 gets) is byte-identical to the linux32 host's.
- What the linux32 host can do (M2: Artisans, saving and loading) is what this build can do at
  best. Anything the host hasn't reached hasn't been tried.

## Testing in Vita3K

Vita3K is not a Vita: something that runs there may still fail on hardware (memory limits,
stack size, timing, the real GPU).

1. Copy the extracted files into Vita3K's `ux0`:
   `~/Library/Application Support/Vita3K/Vita3K/fs/ux0/data/spyro/` on macOS. Runs from a disc
   image need them too: `DISC=DIR` (below) moves `manifest.json` aside for the run.
2. `tools/vita/vita3k_run.sh OUT_DIR [TIMEOUT_S] [config line]...` writes `config.txt`, installs
   and runs the VPK (`Vita3K --frontend sdl -c OUT_DIR/vita3k-config.yml -w
   build/vita/spyro-vita.vpk`, with a copy of Vita3K's config at log level ERROR), waits for
   `frames=` or the timeout, and copies `spyro.log` and the shots to `OUT_DIR`:

```bash
tools/vita/vita3k_run.sh logs/run2-vita-title 150 shot_every=120 frames=2400
```

Keep Vita3K's log level at ERROR (the default; `VITA3K_LOG=N` changes it): TRACE fills the disk.

`DISC=DIR` runs from a disc image (D60): the files directly in `DIR` are hard-linked into
`ux0:data/spyro` and `manifest.json` is moved aside, both undone when the script ends (and by the
next run if this one was SIGKILLed). `DIR` may hold a refused format, or nothing, to see a disc
screen; `frames=N` also ends the disc screen after N vblanks, and `GRAB=S` grabs the window S
seconds in as `win-grab.png`:

```bash
DISC=disc/image tools/vita/vita3k_run.sh logs/run2-vita-image 400 shot_every=600 frames=4200 wav=1
```

**With the GPU (`gpu=1`) in Vita3K:**

- `libshacccg.suprx` has to be in Vita3K's `fs/ur0/data/` (or, since D163, in its
  `fs/ux0/data/spyro/`).
- Vita3K returns zeros for anything read back from what the GPU drew (`glReadPixels`, so
  `shot_hd=1` and `gpu_readback=0`). The normal shots still work. They come from the readback
  replay, the PS1-exact picture the game sees through `StoreImage`, so they compare byte for byte
  with `gpu=0` and the host. They don't show the GPU's own output.
- To see the GPU's picture, capture the Vita3K window: `CAPTURE=1 tools/vita/vita3k_run.sh …`
  writes `win-V.png` for every shot V, the same frame as the shot. After each shot the game
  holds (`shot_hold=`), writes `hold.req`, and waits for the `hold.ack` the script writes once
  `tools/vita/vita3k_window.swift` has grabbed the window. (Not the log: Vita3K writes it to the
  host in 4 KB blocks, so a log line can show up long after the game wrote it.) A failed grab
  brings that Vita3K to the front and tries once more; failures go to `capture.log`. The holds
  count as game time, so don't take timings from capture runs.
- The shader cache (`shader_cache=1`, #201) lives in Vita3K's `fs/ux0/data/spyro/shader_cache/` and
  stays between runs (`v3k_run.sh` leaves files of other names alone), so only a VPK's first run
  with a new vitaGL, compiler or shader compiles; delete the folder to time a first start. Vita3K's
  compile and load times aren't the Vita's: from Vita3K take only the hit and miss counts.

**Work counters (D165):** every 300 vblanks the log has a `vpk-perfcount: w FIRST LAST FRAMES name=total ...`
line (draws, triangles, uploads, state changes, OT packets, the vertex cache's work, the presenter's frames). They
count work, not time, so a Vita3K run's lines compare with another run's and with the Vita's. One run's per-frame
means, or two runs compared (a counter more than 2% higher is worse):

```bash
python3 third_party/vita-port-kit/vita/tools/perf_report.py RUN/spyro.log --min-frame 6600 --max-frame 9000
python3 third_party/vita-port-kit/vita/tools/perf_report.py BASE/spyro.log NEW/spyro.log --min-frame 6600 --max-frame 9000
```

**The vertex cache's second line (D188, #179):** the kit's table holds 32 counters, so the vertex cache's record
split and what its lookups found again go on a `vpk-perfcount-vc: w FIRST LAST FRAMES name=total ...` line of their
own, in the same format and windows (`src/platform/vita/perfcount.c`). Without the wobble fix its counters are 0:

- `vc.rec.kept`, `vc.rec.once`, `vc.rec.game`: the logic draw's projections the game thread kept for the walk, worked
  out at once, and worked out in all (kept ones the walk needed are in `vc.walk.rec`, not here);
- `vc.rec.div`, `vc.rec.probe`, `vc.rec.lines`: what the game thread's records cost, the record part of `vc.div`,
  `vc.probe` and `vc.lines`; `vc.rec.store`: the store lines the kept ones were written to (not in `vc.lines`);
- `vc.walk.rec`, `vc.walk.div`, `vc.walk.lines`: the kept projections the walk worked out and their cost (on the walk's
  thread, not the game's). `vc.rec.kept` minus `vc.walk.rec` is the kept ones no lookup needed;
- `vc.resolved`, `vc.derived`, `vc.hooked`: the logic draw's vertices found again from the frame's order (#181), from
  their polygon (#183) and from their renderer's hand-over (#189); `vcp.resolved`, `vcp.derived`, `vcp.hooked`: the
  presenter's frames'.

Read it as the main line, with `--prefix`:

```bash
python3 third_party/vita-port-kit/vita/tools/perf_report.py RUN/spyro.log --prefix vpk-perfcount-vc --min-frame 6600 --max-frame 9000
python3 third_party/vita-port-kit/vita/tools/perf_report.py BASE/spyro.log NEW/spyro.log --prefix vpk-perfcount-vc --min-frame 6600 --max-frame 9000
```

With `vc_lazy_logic=0` `vc.rec.kept` and the `vc.walk.*` counters are 0 and `vc.rec.once` is
`vc.rec.game`. A higher `vc.rec.kept` is the game thread's gain; a high `vc.walk.*` with a long `parse N:` join means
the walk took more than it had time for. The `vcache records:` line every 300 vblanks gives the same split in words.
With `vc_lazy_logic=3` the `vcache quota:` line follows it: a walk often still running at the game thread's last
projections, with a `parse N:` join well above 0, means the quota took more than the walk had time for.

The autopilot's benchmark scenes (`autopilot/config.json` `benchmark`) are the pause route in Artisans, at 30 fps
(`pause-ws`) and at 60 fps with the vertex cache (`wobble60`), vblanks 6,600–9,000: play from 6,349, the pause
menu from 8,601.

**`stone60` (#210): the owner's settings through the portal into Stone Hill.** The settings of `owner60`
(`logs/owner-20261121-1200`: 16:9, `interp=4` 60 HZ, the wobble fix on, `draw_distance=200`; `stone60.cfg`) on
its own pad, `tools/vita/hw-routes/stone60.pad`: the pause route's boot and New Game, then from 6,422 a walk across
Artisans' lawn and a jump into Stone Hill's portal (gamestate 1, the fly-in, from 6,805; the entrance animation from
7,225), Stone Hill play from 7,293: up the hill into the ram, whose butt (about 7,780) puts the stars round Spyro,
particle case-3 quads; round the stone block, then run, flame, charge, jump and glide twice (#209's route S's
actions) to 9,349; a shot every 100 vblanks to 9,500 (about 160 s in Vita3K). It is the only route that draws the
particles' screen-facing quads (`particles` on the `vcache hooked:` line, 754 and 1,407 in the windows to 7,800 and
8,100) and the portal sky's merged cuts (`merged with another cut`, 6,599 in the windows to 6,600 and 6,900; how they
split between the two moved by 25 from run to run); the linux32 host, with the same pad
(`--tick60 --widescreen --draw-distance 2 --vcache`, the line in the pad's header), counts 2,161 and 6,600 by 9,500.
The pad is absolute vblanks with no pokes, steered on the host at 60 Hz logic (`--step`, `tools/steer.py`), so it
plays the same with virtual vblanks, the same as `pause-ws.pad`: three runs of one VPK gave the same 95 shots. Its
benchmark window is Stone Hill play, 7,300–9,400. In that window, between runs of one VPK, `vc.invalid` and
`vc.clamped` moved by up to 31% and 27%, and the lazy records' split (`vc.rec.kept`, `vc.rec.once`, `vc.rec.game`,
`vc.rec.div`, `vc.rec.store`, `vc.walk.*`) by up to 14%: they depend on the threads' timing, so a change is judged
on the other counters there (#210's runs a, b and the baseline). Its baseline, of the autopilot's head bac5699 (#209's VPK), is
`runtime/autopilot/runs/base-bac5699/stone60`. The host's own Stone Hill routes, S (`route_stone_s.txt`, 30 Hz
particles) and P (`route_portal_p.txt`, the portal fly-in; Pf, `route_portal_pf.txt`, with flame), run 16,500
frames, at 30 Hz and with `--interp`. Beside them, host route T (`route_toasty.txt`, D226: Toasty at `--tick60
--interp`, 10,000 frames) is the host's side of the Vita3K route `toasty60` (`o-toasty.pad`, `autopilot/config.json`). All four are in `tools/oracle/pads/` with their command lines, and
they are the routes the wobble issues measure `missed` on and run the host FNV pairs (D168) on (`docs/host-build.md`).

**When Vita3K crashes (exit 2, D166, issue #161):** the `Unhandled access to 0x…` line in `vita3k.txt` is a host
address, not the game's, and `Unhandled write protected region was valid. Address=…` lines are in every run, crashed
or not. The place it died is in the macOS crash report (`~/Library/Logs/DiagnosticReports/Vita3K-*.ips`, matched to
the run by its time; macOS keeps 25). The faulting thread's Vita3K frames are offsets into the binary: name them from
`nm -n /Applications/Vita3K.app/Contents/MacOS/Vita3K` (the symbol at or below 0x100000000 + offset). On the pause
routes it has always been Vita3K's render thread running a corrupted command (`process_batch`). Vita3K keeps an
immediate context's commands in the game's VDM ring buffer and its context object in the game's context host memory,
so a stray write by the game there would look the same; D166 lists the checks that found none. Before blaming a
change, run the base VPK as many times on the same route, interleaved: on 2026-11-19 wobble60 passed 1 run in 5 or
fewer on every build.

**Pass `vdm_ring=1024` on every Vita3K route (D166).** Those corrupted commands are ones the game overwrote in the
VDM ring before Vita3K's render thread ran them: the game gets ahead of Vita3K's renderer and wraps vitaGL's 128 KB
ring. `vdm_ring=KB` in `config.txt` sizes the ring (`gpu_gl.c`, before `vglInit*`; no line keeps vitaGL's default,
which is what the hardware runs). With 1 MB, `wobble60` passed 5 of 5 against 2 of 5 without it, and `title`,
`pause-ws` and `pause-ws-wobble` passed with pictures identical to the baseline's. `main.c` logs
`config: unknown key vdm_ring` for it; that is expected.

### Results so far (2026-10-30, Vita3K on an M3 Mac, firmware installed, NTSC-U disc)

Vita3K v0.2.1 build 4232, Vulkan via MoltenVK. Logs (gitignored) in `logs/`:

| Run | What | Result |
|---|---|---|
| `run1-vita-title` | boot to 2400 vblanks, before the tag fix | Title reached; picture right, but 352k PsyCross "bad GP0 command" errors from the sky renderer on (decisions D25, OT tags XORed with pointers). Kept as the record of the bug. |
| `run2-vita-title` | boot to the title, a shot every 120 vblanks | Title at ~1700 vblanks. **All 15 shots up to 1800 byte-identical** to the linux32 host's (`logs/run4-layout` on the M2 branch). No PsyCross error. ~60 vblanks/s. |
| `run3-vita-input` | START and ✕ pressed in the Vita3K window | `pad: buttons 0008` then `4000` in the log: START opens "create save file?", ✕ creates it (`save/card0`) and shows New Game / Load Game. Window captures `vita3k-window-*.jpg` show the 4:3 picture pillarboxed in 960×544. The run ended before New Game reached a level. |
| `run4-vita-demo` | no input, 12000 vblanks (title, attract demos in two levels) | **All 40 shots (every 300 vblanks) byte-identical** to the linux32 host's `logs/run4-demo`. No PsyCross error. 59.9 vblanks/s throughout. |

### On the M2 base (`b9492d7`), scripted with the host's pad scripts

Each run was replayed on the linux32 host from the same commit with the same script
(`logs/run6-host-base`, `logs/run7-host-*`), and compared file by file:

| Run | What | Result |
|---|---|---|
| `run5-vita-base` | no input, 12000 vblanks, shot every 120, `wav=1` | 100/100 shots and the 35 MB WAV byte-identical to the host. |
| `run6-vita-gems` | M2's gems script: New Game → intro → Artisans, walk to the waterfall pool, four gems | 36/36 shots and the memory card byte-identical. |
| `run7-vita-fairy` | M2's fairy script: free Nestor, save at the fairy ("GAME SAVED") | 37/37 shots and `save/card0/BASCUS-94228SPYRO` byte-identical. |
| `run8-vita-load` | M2's load script, starting from `run7-vita-fairy`'s card | 14/14 shots byte-identical: Load Game → Artisans with Nestor freed. |
| `run9`–`run11` | after each speed change (D29) | still byte-identical (shots, WAV). |
| `run12-vita-realtime` | `REALTIME=1`, no input, 7200 vblanks | ~60 vblanks/s kept, audio continuous (120 s for 7200 vblanks), no errors. |

### The GPU renderer (D35, on main `8662485`)

Compared with the same host runs (`run6-host-base`, `run7-host-gems` from the M3 session; this
change touches nothing the linux32 host builds), and with window captures of the GPU's own picture
(`logs/runN-*-win*.png`):

| Run | What | Result |
|---|---|---|
| `run44-vita-gpu-title`, `run45-vita-soft-title` | title, 2400 vblanks, shot every 120, `gpu=1` and `gpu=0` | 20/20 shots identical between the two. Window: the title and its intro at 725×544. |
| `run46-vita-gpu-gems` | gems script, `gpu=1` | 36/36 shots and the card byte-identical to the host. Window: Artisans textured, Spyro, Sparx, gems, semi-transparent waterfalls. |
| `run47-vita-gpu-pause` | gems script, then START, down, down, ✕ (inventory), `gpu=1` | The pause and inventory screens show the game frame in the game's green tint behind the menu (the `StoreImage` readback, replayed). |
| `run48-vita-gpu-demo` | no input, 12000 vblanks (attract demos), `gpu=1` | 100/100 shots byte-identical to the host. No PsyCross error. |
| `run49-vita-soft-demo` | no input, 12000 vblanks, `wav=1`, `gpu=0` | 100/100 shots and the 35 MB WAV byte-identical to the host. |
| `run50-vita-soft-gems` | gems script, `gpu=0` | 36/36 shots and the card byte-identical to the host. |
| `run51-vita-gpu-realtime`, `run52-vita-soft-realtime` | gems script, `REALTIME=1` | 60 vblanks/s in both. Busy CPU per vblank (`tools/vita/time_summary.py`): 2.79 ms with `gpu=1`, 6.82 ms with `gpu=0`. Raster 0.90 vs 4.85 ms, present 0.05 vs 0.55 ms. Vita3K's times, not the Vita's. |

### The mixer on its own core (D37)

Same host references (`run6-host-base`, `run7-host-gems`; this tree's linux32 build reproduces
`run6-host-base`'s WAV byte for byte, `logs/run63-host-base`):

| Run | What | Result |
|---|---|---|
| `run62-vita-gpu-base`, `run64`–`run66` | first try | WAV wrong from vblank 438 and a hang at 5640: the mixer's XA reset went through `--wrap` back into the queue (D37). Kept as the record. |
| `run67-vita-mixer1-short` | fixed, 1500 vblanks, `wav=1` | WAV byte-identical. |
| `run68-vita-gpu-base`, `run69-vita-soft-base` | no input, 12000 vblanks, shot every 120, `wav=1`, `gpu=1` / `gpu=0` | 100/100 shots and the 35 MB WAV byte-identical to the host, both. 0 position mismatches. |
| `run72-vita-gpu-gems`, `run71-vita-soft-gems` | gems script, `gpu=1` / `gpu=0` | 36/36 shots and the card byte-identical to the host, both. |
| `run73-vita-gpu-realtime`, `run74-vita-gpu-realtime-before` | gems script, `REALTIME=1`, `wav=1`, with and without this change | Both ~60 vblanks/s, WAV 8768 vblanks long. Game-thread `spu` 0.47 → 0.09 ms per vblank, busy 3.16 → 2.73 ms; mixer thread 0.4–0.6 ms per vblank. |
| `run75`–`run78` | the four runs above again after merging main (Vita widescreen and 60 fps) | all byte-identical again (shots, WAV, card); 0 position mismatches |
| `run79-vita-merged-realtime-ws` | gems script, `REALTIME=1`, `wav=1 widescreen=1 interp=1` | 58.6 vblanks/s, WAV 8768 vblanks long; `spu` 0.15 ms per vblank, mixer 0.5–0.7 ms; audio queue dry 0–11 times per 300 vblanks |

`run14`–`run43` were the bring-up (decisions D35's vitaGL findings) and are kept only as records.

### Texture filtering and perspective (D39, on main `3b4126a`)

Gems script plus the pause and inventory screens, window captures at the same 8 vblanks in every run
(`win-V.png`; the app holds each picture until it is captured):

| Run | What | Result |
|---|---|---|
| `run15-vita-mbase`, `run16-vita-moff` | main's `gpu_gl.c`, and this build with all three switches off | 8/8 captures pixel-identical (0 of 2,196,480 pixels differ). Replay shots byte-identical. |
| `run28-vita-mall2` | `tex_filter=1 persp=1 subpixel=1` | Textures smooth and straight; cut-outs keep clean edges; the waterfalls, sky, HUD, 3D font and menus are right. Replay shots byte-identical to off: the game sees the same pictures. 79–85% of Artisans' polygons perspective-correct. |
| `run18-vita-mfilt2`, `run19-vita-mpersp`, `run20-vita-mws-all` | bilinear only; perspective and sub-pixel only; all on with widescreen and 60 fps | as expected; with the presentation passes the cache follows each pass. |
| `run29`–`run33` | `REALTIME=1`, CPU cost | about +0.6 ms busy per vblank at 4:3 with all on, +0.2 with widescreen and 60 fps; `tex_filter` alone ~0 (D39). |

Not checked here: audio by ear (the SDL2 device opens, 44.1 kHz stereo); real-time play by hand
for long. Speed in Vita3K says little about the Vita's own speed (about 11× slower on hardware).

### Picture rows and draw distance (D48, D49, branch `claude/vita-picture-lod-423bd2`)

Vita3K, `realtime=0` unless noted. Logs in `logs/`:

| Run | What | Result |
|---|---|---|
| `run5`, `run12`, `run16`, `run21-vita3k-menu` | Stone Hill demo, `menu_test=4500 menu_keys=dddrdrdrdrdrro` (this branch's letters, before D50's names): bilinear, perspective, sub-pixel on, resolution PS1, draw distance 1.5X then 2X, from the menu | Bilinear shaders compiled on demand (2.7–3.2 s); `menu: saved ... tex_filter=1 persp=1 subpixel=1 res=1 draw_distance=200`; window captures show the filtered PS1-resolution picture at once. Shots at 4300 and 4700 byte-identical across the four builds; at 5300 they differ because the later builds' limiter (watching the world's bound too) holds a lower scale in that heavy Stone Hill stretch (`lod 5400`: x1.46, x1.03, x1.00). |
| `run6-vita3k-boot` | the same options in `config.txt` from boot | replay shots byte-identical to the menu run; window capture at 5300 byte-identical (at 4700 the draw distance was still growing after the menu) |
| `run13-vita3k-bench` | `bench=1` to vblank 13800 | 18 sets, `bench final` at 13560, configured options back. Vita3K's timings are not the Vita's. |
| `run17`, `run20-vita3k-gems-dd2` | gems script, 16:9, `draw_distance=200` | all 27 `lod` lines identical to the linux32 host's (`logs/run19-gems-dd2`: scale, buffer use, back-offs, extra mobys); memory card byte-identical to the host's at 1x |
| `run7-vita3k-rt-dd100/200` | `REALTIME=1`, title and demos | no usable cost difference: Vita3K's CPU is not the Vita's |
| `run24-vita3k-menu` | after merging main (#28 controls, #29 cheats, #30 quick save): as `run21`, with D50's `menu_keys=down,down,down,right,down,right,down,right,down,right,down,right,right,circle` and `widescreen=1` (the runner now writes `widescreen=0`) | shots and window captures at 4300, 4700, 5300 byte-identical to `run21`; the same `lod` line; shaders compiled in 2.8 s; the saved line also carries the CONTROLS, GAME and SAVE keys |
| `run28-vita3k-state-dd2` | gems, `draw_distance=200`, `state_test=8100:save:1,8250:load:1` | saved in 23 ms, loaded in 23 ms; the `lod` window across the load at ×2.00, lowest ×2.00 (no ramp after a load) |

On the host after the same merge (`logs/run22-*`, `run26-*`, `run27-*`, `run29-*`): oracle replay of the six renderers 213/213; gems script (8,601 rows) with traces byte-identical at 1×, at 2× and with main's binary, the 28 shots at 1× identical to main's, memory cards identical, the 27 `lod` lines identical to before the merge; a tour of levels 10, 11, 15, 23, 40, 44, 61 (11,500 vblanks) with traces byte-identical at 1×, 2× and 2× guards-only (2×: peak 86 KB, no bound fired; guards-only: the world bound fired 13,145 times, peak 88 KB, no crash); save and load at 2× as in D49 (light spot identical in every chunk; heavy spot differs only in stale primitive bytes).

### Cheats and skipping the logos (D50, 2026-10-31)

| Run | What | Result |
|---|---|---|
| `run413-vita3k-skip-title` | `skip_logos=1 widescreen=0`, 4800 vblanks, shot every 120; the menu opened on the title (`menu_test=600`) and ✕ ✕ on 99 LIVES | 40/40 shots byte-identical to the host's `--skip-logos` run (`run410`): PRESS START at once, then the first attract demo. The log refuses the cheat (`cheats only in a level`) and saves `skip_logos=1`. |
| `run420-vita3k-menu-lives` | new game (skip on), menu at 6300 in Artisans, ✕ ✕ on 99 LIVES | `99 LIVES queued` at 6300, `applied in the inventory` at 6311. 120/120 shots byte-identical to the host queuing it at the same vblank (`run418`, lives 4 → 99). |
| `run421-vita3k-menu-warp` | the same, WARP TO → TOWN SQUARE, ✕ ✕ on LEVEL WARP | applied at 6311, Spyro glides into Town Square. 120/120 shots byte-identical to the host (`run419`). |
| `run422-vita3k-default-boot` | no `skip_logos`, 1200 vblanks | the Sony and Universal logos as before: 10/10 shots identical to the host. |

Again after merging the controls (#28, D46/D47; the Vita now reports an analog DualShock and CONTROLS has seven rows, so GAME's rows are 7 further down: 99 LIVES is 11 downs from the top, WARP TO 14):

| Run | What | Result |
|---|---|---|
| `run444-m28-vita3k-skip-title` | as `run413`, `menu_keys` 11 downs | 40/40 shots byte-identical to the host (`run433`); both ✕ refused (`cheats only in a level`). |
| `run445-m28-vita3k-menu-lives` | as `run420` | queued at 6300, applied at 6311; 120/120 shots byte-identical to the host (`run436`). |
| `run446-m28-vita3k-menu-warp` | as `run421` | applied at 6311; 120/120 shots byte-identical to the host (`run437`). |
| `run443-m28-vita3k-default-boot` | as `run422` | 10/10 shots identical to the host (`run438`). |

(`run440`–`run442` used the old key sequences, which now land on CONTROLS rows; not results.)

## If the game freezes (D73)

A watchdog thread looks once a second at whether the game is still moving. From vblank 600 (10 s
of game, after the start-up's shader compile), if no vblank has passed for 10 s (60 s while the
options menu is open: turning on a texture filter or perspective compiles shaders, 4–10 s each),
`spyro.log` gets one line that starts with `hang:`. This one is from Vita3K with `hang_test=1500`
(the game thread made to spin at the title screen; Vita3K reports 0 ms CPU for every thread,
hardware shouldn't):

```
[  1500] vita hang: no vblank for 10 s (limit 10 s) at vblank 1500; in level 0, gamestate 13 title screen, load stage 10. game thread: play, game logic; running on core 0, 0 ms CPU in the last second. render thread: asleep, nothing posted (74783 started); waiting on semaphore spyro_render_run (count 0, wait type 0x20), 0 ms CPU in the last second; game thread doesn't wait for it. mixer: idle, 1499 packets posted, 1499 done; waiting on semaphore spyro_mix_ready (count 0, wait type 0x20), 0 ms CPU in the last second. xa read-ahead: waiting for work; waiting on semaphore spyro_xa_ahead (count 0, wait type 0x20), 0 ms CPU in the last second. cd: 792 reads
```

What it says:

- **Where:** the level (its name and id) and the game's gamestate (`playing`, `pause menu`,
  `level transition`, ...). Every change of level or gamestate also has its own `where:` line,
  so even a log without a `hang:` line says where the game was.
- **The game thread:** its context (`play`, `options menu`, `save state`), the part of the frame
  it was in (`game logic`, `OT walk`, `raster`, `SPU/CD`, `present`, `wait` for the display or
  the render thread), and its state from the kernel: `running` with ~1000 ms of CPU in the last
  second is a loop that never ends; `waiting on semaphore X` is a wait for another thread (or a
  lock) that never came.
- **The render thread** (GPU): the command it last started and whether the game thread waits for
  it, and why (`previous frame not shown yet`, `sync call`, ...). A render thread stuck in
  `present` while the game waits for it points at the GPU.
- **The mixer and the XA read-ahead** (sound and music), the same way.
- `hang: over` follows if the game moves again (then it was a long stall, not a freeze).

**The crash dump.** With `hang_dump=1` (the default), if the game is still stuck 20 s after the
`hang:` line, the log says `hang: stopping the app for a crash dump` and the app stops with an
error message (the usual one for a crashed app, e.g. `C2-12828-1`). The Vita then writes a crash
dump to `ux0:data/`, a file whose name starts with `psp2core-` and ends in `.psp2dmp`. It holds
every thread's registers and stack.
`hang_dump=0` in `config.txt` turns it off (the game then just stays frozen, as before).

**What to send back:** `ux0:data/spyro/spyro.log`, the `.psp2dmp` from `ux0:data/` (the newest
one), and which VPK it was (the release's version, or the CI run or commit it came from).

**Reading a dump** (developers): a dump is read against the unstripped ELF of the *same* build.
CI uploads it next to the VPK as the `spyro-vita-elf` artifact of the same run (it isn't attached
to releases); a local build leaves it at `build/vita/src/platform/vita/spyro_vita`. The tool is
[vita-parse-core](https://github.com/xyzz/vita-parse-core) (Python 2 per its README, with
`pyelftools`, and VitaSDK's `arm-vita-eabi-addr2line`/`objdump` on the `PATH`, which the
`vitasdk/vitasdk` Docker image has):

```
python2 main.py psp2core-...psp2dmp spyro_vita
```

It prints each thread (`spyro_render`, `spyro_mixer`, `spyro_xa_ahead`, `spyro_watchdog` and the
main thread, which is the game thread) with its registers, the function and source line of its PC
and LR, and a stack dump. The watchdog's own thread is the one that "crashed" (an undefined
instruction in `wd_main`, on purpose); the game thread's PC is where it was stuck.

## Hardware runs from the Mac (D77)

Since 2026-11-05 the scripts are vita-port-kit's (vendored in `third_party/vita-port-kit/vita/tools`, D103 in `docs/decisions-2.md`):
`tools/vita/hw_run.sh`, `hw_check.sh`, `hw_ftp.py` and `hw_mock.py` are wrappers that point them at this game's
settings in `tools/vita/hw.game` (title id, folders, log lines, the files set aside and fetched, and the hooks for the
config lines, `disc-verified.txt` and the shots). Usage is unchanged. Two differences: the run lock and the install
stamps live in `~/.cache/vita-port-kit` (one run at a time on the Vita across every game and checkout, kh1-decomp's
included), and a run's first promote install after the switch happens once because the old stamps are not read.

`tools/vita/hw_run.sh` is `tools/vita/vita3k_run.sh` for a real Vita: Claude (or you) can run a
test on the Vita from the Mac, over Wi-Fi, and get `spyro.log`, the shots and any crash dump back,
with nobody touching the Vita. It talks to [vitacompanion](https://github.com/devnoname120/vitacompanion):
its FTP server (port 1337) for the files and its command port (1338) to stop (`kill` or `quit
SPYV00001`) and start (`launch SPYV00001`) the app. It reads vitacompanion's `help` and uses the
commands that version has. It works over Wi-Fi only: VitaShell's USB mode can't run the game at the
same time.

**Once, on the Vita** (the owner does this; the scripts never install anything on it but Spyro
Vita itself):

1. **vitacompanion 1.05**, the last release with only the user module: `vitacompanion.suprx`
   from its 1.05 release, copied to `ur0:tai/`, and one line under `*main` in the taiHEN config:

   ```
   *main
   ur0:tai/vitacompanion.suprx
   ```

   Add the line under the existing `*main` header, not a second copy of it. taiHEN reads
   `ux0:tai/config.txt` when it exists and `ur0:tai/config.txt` only when it doesn't, so edit
   the one your Vita has. Reboot fully (hold power → Restart). Don't start VitaShell's own FTP
   server (SELECT) while you use it: it wants port 1337 too.

   **Not 1.06–1.08 here, for now.** Those add a kernel module (`vitacompanion_kernel.skprx` under
   `*KERNEL`). With it, they have `promote` (the runner then installs the app itself) and `quit`.
   On the owner's Vita (Settings showing 3.74, with `psvshell`, `nopowerlimits`, `kubridge`,
   `repatch`, `itls`, `yamt_helper`, `fd_fix` and others under `*KERNEL`), 1.08's kernel module
   hung the boot at the loading bubbles on the first boot it loaded (2026-11-02). Which plugin it
   clashes with, if any, isn't known. The 1.08 user module can't load without the kernel module
   (its `CMakeLists.txt` links the kernel module's stubs). So with a wrong `*KERNEL` line, neither
   loads, and the Vita answers ping but refuses 1337 and 1338.

   **If a plugin hangs the boot:** hold the Vita's power button ~30 s until it's off, then hold
   **L** while you power on, until the home screen. That skips the taiHEN plugins for that boot
   ([vita.hacks.guide, Troubleshooting](https://vita.hacks.guide/troubleshooting); it worked on
   the owner's Vita). Then remove the plugin's lines from the config in VitaShell and restart
   normally.
2. The Vita on the same Wi-Fi as the Mac. Its address is under Settings → Network → Wi-Fi Settings
   → the network you're on. A fixed address (a DHCP reservation in the router) saves editing
   `hw.env` again.
3. Power. vitacompanion (1.05 and later) holds off standby while it runs (`nosleep`, on from
   boot), so an idle Vita at LiveArea stays reachable. Check it with `tools/vita/hw_check.sh`. If it's off, send
   `nosleep on`, or reboot. Keep the Vita on its charger, and set Settings → Power Save Settings →
   Enter Standby Mode Automatically to its longest time, in case `nosleep` is ever off. In standby
   the Wi-Fi is off and nothing can reach the Vita: press PS to wake it. During a run the game
   also keeps the screen from dimming or turning off (`keep_awake=1`, which `hw_run.sh` writes).
4. The disc image or extracted files in `ux0:data/spyro/` and `ur0:data/libshacccg.suprx` (see
   "What you need"), and Spyro Vita installed once from its VPK with VitaShell. (With 1.06 or later,
   the first run installs it with `promote` instead.)

**Once, on the Mac:** `tools/vita/hw.env` (gitignored) with the Vita's address (a `VITA_IP` in the
environment wins over it), then the check:

```bash
echo VITA_IP=192.168.1.23 > tools/vita/hw.env
```

```bash
tools/vita/hw_check.sh
```

It lists `ux0:` over FTP and asks the command port for `help` (and `version` where there is one)
and `nosleep status`. It checks
that the app, the disc files and `libshacccg.suprx` are there, names any crash dumps already in
`ux0:data`, and names any `.hw-backup` files a killed run left. It only reads. When it can't
connect it says which case it is: no answer to ping (the Vita asleep or off: press PS), or ping
answered but the port refused (vitacompanion not loaded, or the address is another device).

**A run:** `tools/vita/hw_run.sh OUT_DIR [TIMEOUT_S] [config line | @FILE]...`, as
`vita3k_run.sh`, with `@FILE` for the config lines in a file. The sample route boots to the title
with five shots (plus the real 960×544 GPU picture of each, `shot_hd=1`) and quits at vblank 2700:

```bash
tools/vita/hw_run.sh logs/hw-run1-title 150 @tools/vita/hw-routes/title.cfg
```

What it does, in order:

1. Takes a lock on the Mac (`~/.cache/spyro-vita/hw.lock`, one run at a time across worktrees),
   reads vitacompanion's `help`, and sends `kill SPYV00001` (1.05) or `quit SPYV00001` (1.06 and
   later). Only this app is stopped; other apps are left open, never `destroy` or `quit all`.
2. Puts back anything a killed run left (below).
3. Uploads the VPK's `eboot.bin` to `ux0:app/SPYV00001/`. When the VPK's `sce_sys/` (LiveArea,
   bubble, `param.sfo`) differs from the last run to this Vita, it uploads the whole app instead.
   With 1.05 that goes over FTP, and a changed bubble or LiveArea then shows after VitaShell's
   "Refresh LiveArea". With `promote` (1.06 and later), the extracted VPK goes to
   `ux0:data/spyro/hw-promote` and is installed as VitaShell would, which also covers a first
   install.
4. Sets your files aside: `config.txt`, `save/`, `shots/`, `spyro.log`, `audio.wav` and
   `pad.txt` in `ux0:data/spyro` are renamed to `NAME.hw-backup` on the Vita (instant: nothing is
   copied off it). A copy of `config.txt` and the small save files (the memory card, not the
   3.8 MB states) also goes to `~/.cache/spyro-vita/backup-IP/`.
5. Writes the run's `config.txt`, the pad script (`PAD=`) and a starting save (`SAVE=`). The
   config is `vita3k_run.sh`'s: your `disc=` line if you have one, `realtime=0` (unless
   `REALTIME=1`), the host-comparable picture and camera (4:3, 30 fps, no free camera; unless
   `DEVICE_DEFAULTS=1`), `keep_awake=1`, then the lines given. Your `save/disc-verified.txt` is copied
   in, so a disc image isn't hashed again every run.
6. Sends `screen on` and `launch SPYV00001`, then fetches `spyro.log` every 3 s until it has
   `frames=N reached, exiting`, a `hang: stopping the app for a crash dump` line (it then waits
   until the dump is written), a new crash dump appears, or the timeout.
7. Sends `kill`/`quit SPYV00001` (harmless if the app has quit already). If the log still grows
   after that, it sends it again, and reboots the Vita only with `HW_REBOOT=1`. In 1.08,
   vitacompanion's `reboot` turns into a hard power cycle if the Vita hasn't restarted after
   ~6 s.
8. Copies `spyro.log`, the shots (`shot-V.png`, `shot-V-hd.png`), `save/`, `audio.wav` and any new
   `psp2core-*.psp2dmp` from `ux0:data/` to `OUT_DIR`. `OUT_DIR/hw-run.txt` is the script's own
   account. Crash dumps are left on the Vita.
9. Deletes the run's own files under those names and renames yours back. This happens however
   the script ends (`frames=`, timeout, error, Ctrl-C, SIGTERM, SIGHUP), as in `vita3k_run.sh`.

It exits with 0 only when the run reached `frames=`. Environment: `VITA_IP` (or `hw.env`),
`VITA_FTP_PORT`, `VITA_CMD_PORT`, `VPK=`, `PAD=`, `SAVE=`, `REALTIME=1`, `DEVICE_DEFAULTS=1` (for
timing runs at the device's defaults), `HW_POLL_S` (3), `HW_DUMP_WAIT` (90 s), `HW_LOCK_WAIT`
(1800 s), `HW_REBOOT=1`, `HW_STATE` (`~/.cache/spyro-vita`).

**What it touches on the Vita:** `ux0:app/SPYV00001/` (the app's files from the VPK, and its
install through `promote`) and, in `ux0:data/spyro`, only the names above and `hw-promote/`. It reads `ux0:data/` for crash dumps and never writes
there. The disc files, other apps and everything else are left alone. `hw_ftp.py` refuses any
write, rename or delete outside `ux0:data/spyro/` and `ux0:app/SPYV00001/`, whatever the script
asks. A run killed before it could put your files back (SIGKILL, the Wi-Fi gone) leaves them as
`NAME.hw-backup`. The next run, or `tools/vita/hw_run.sh --restore`, renames them back first, and
keeps whatever is in the way as `NAME.hw-left-TIME`, for you to look at and delete.

**Results on hardware (2026-11-02, the owner's Vita, vitacompanion 1.05, the disc image, branch
`claude/upbeat-kowalevski-b81129`; logs gitignored):**

| Run | What happened |
|---|---|
| `logs/hw-run0-check/` | `hw_check.sh` with 1.08: the port refused (wrong `*KERNEL` line), then the boot hang (above). With 1.05 under `*main` last and both VitaDB daemons off, `hw_check-4.txt`: ready (FTP, command port, `nosleep` on, the app, the image, `libshacccg.suprx`; 29 older crash dumps in `ux0:data`, left alone) |
| `logs/hw-run1-title/` | The sample route: the whole app uploaded over FTP (no LiveArea hash stored yet), launched, `frames=2700 reached` after 42 s, 10 shots fetched (5 readback shots, 5 `shot-V-hd.png` from the GPU: the flythrough, then the title with PRESS START at 2640). 100–145 vblanks a second with virtual vblanks, 150 pictures per 300, no late vblanks. Exit 0. The owner's `config.txt`, `save/` and `spyro.log` were back afterwards; `config.txt` byte-identical to the copy taken before |
| `logs/hw-run2-short/` | `frames=900 shot=600`: only `eboot.bin` uploaded, 21 s, exit 0. The copy on the Mac now has the memory card too (`save/card0/` is a folder; run 1's copy had missed it, the rename on the Vita kept it safe) |

With 1.05 in `*main` the boot hung while the two VitaDB daemons (`ux0:data/NeoVitaDB/vdb_daemon.suprx`
and `ux0:data/vitadb/vdb_daemon.suprx`) were loaded too. With both commented out and vitacompanion
last in `*main`, it boots. Why isn't known: 1.05 takes 1 MB of SceShell's memory for its FTP server
(`taipool_init`), and two daemons loaded at once may leave too little. Whether one daemon can stay
hasn't been tried.

**Without a Vita:** `tools/vita/hw_mock.py ROOT` is a pretend Vita (1.08's commands, or 1.05's with
`MOCK_VERSION=1.05`): an FTP server that spells
paths as vitacompanion does, over a folder, a command port, and a fake game that reads
`config.txt` and writes a log, shots and (with `hang_test=`) a crash dump. It's for testing the
scripts:

```bash
python3 -I tools/vita/hw_mock.py /tmp/fake-vita 2337 2338
```

```bash
VITA_IP=127.0.0.1 VITA_FTP_PORT=2337 VITA_CMD_PORT=2338 HW_STATE=/tmp/fake-vita-state tools/vita/hw_run.sh /tmp/hw-out 60 frames=600 shot_every=200
```

## On hardware

| Build | Who | Result |
|---|---|---|
| `a60dd0b` | user, 2026-10-30 | Boots, runs about 9 minutes with no errors (arena at 0x82000000). Too slow: 14–20 vblanks/s in 3D, 19–24 on the title (decisions D28, D29). |
| `2661415` | user, 2026-10-30 | GPU renderer (D35). Works well: about 3.5 minutes from boot through Artisans and the pause menu. 60 vblanks/s throughout, mostly 29–30 pictures/s (22–26 in the heaviest stretch). Busy CPU 60–93% of each vblank: game 2–5 ms, raster 5–6 ms (2.2 of it the per-frame VRAM upload), SPU 0.8–2.7 ms. About 8 s of shader compilation at start-up. Uploads cut afterwards (D35). |
| `c40c9cf` | user, 2026-10-30 | GPU renderer with uploads cut (D35). About 2.5 minutes through the title, Artisans and the pause menu. VRAM uploads 0 in nearly every 300-vblank window (4, 2, 1 at loads and the pause menu); raster 2.7–4 ms per vblank (was 5–6); busy CPU 43–78%; 143–150 pictures per 300 vblanks in every gameplay window, late vblanks mostly 0–15, worst vblank usually 24–29 ms. Per vblank in levels: game 3–5 ms, raster 3–4, SPU ~2.5, OT walk 1–1.5. Still ~8 s of shader compilation at start-up. |

**Testing the GPU build:** put `libshacccg.suprx` in `ur0:data/` first. In `spyro.log`, check:

1. `renderer: GPU (vitaGL, gpu=1)` and `gpu: GPU renderer ready (gpu=1)`. Any `gpu: shader
   compiler error` or `does not compile` line means the shaders failed on the device.
2. `vblank N: ... P pictures`: P/5 is the frame rate (30 is the PS1's).
3. `time N:` lines, in particular `busy` and `worst vblank`. Compare them with the CPU build by
   running once with `gpu=0` in `config.txt`.
4. `gpu N:` lines: `VRAM uploads` should be a handful per 300 vblanks (level loads, menus), not
   one per picture.
5. Open the pause menu and the inventory: the background should be the game's frame in green.
6. `mixer: thread on core 1` at start-up, then `mixer N:` lines: `position mismatches` 0,
   `audio queue dry` near 0 in gameplay, and the mixer's ms per vblank (the time `spu` had before).
   `spu` in the `time` lines should be well under 1 ms. If the sound is wrong, try `mixer=2`
   and `mixer=0` and say which ones are.

**Measuring the picture options: `bench=1`** (decisions D41), with the GPU build:

1. `config.txt`: just `bench=1` (keep `gpu=1`, the default). Start the game, don't touch the controller, and
   leave it about 4 minutes: it plays the title intro, the title and both attract demos while
   20 option sets take turns, at 4:3 and 16:9, native and PS1 resolution, and the draw distance
   at 1.5× and 2× (D49), at 30 fps (`bench=2` keeps your 60 fps setting).
2. Send `spyro.log` back. The `bench final:` lines (at vblank 15000, about 4.2 minutes in; 13560
   with the 18 sets before #182) give each option set's pictures per second and its GPU-timed
   frame and tail; `bench round N:` lines come every 4 rounds in case the run stops early. The
   `all off` sets are `PSX WOBBLE` ON (`persp=0 subpixel=0`), and the `tex_cache=0` /
   `tex_cache=1` pairs are that picture before and after the decoded-texture atlas. `4:3 native,
   persp subpixel` and `16:9 native, persp subpixel` (#182) are today's default, `PSX WOBBLE` OFF
   with no texture filter: what players get. The other sets are as before, so older bench logs
   compare set by set (by name).
3. After the bench the configured options are back: you can then play a minute with
   `tex_filter=1` (no `bench=`) and note any glitches (what, where, which option), ideally with a
   photo.

**Testing texture filtering and perspective** (decisions D39, D41; `persp` and `subpixel` on by default since #177, D194, the texture filter off), with the GPU build:

1. Play a minute of Artisans with `wobble=1` in `config.txt` (the PS1's look), then again with
   neither `wobble=` nor `persp=`/`subpixel=` lines (the default), then with `tex_filter=1` added
   (then `tex_filter=2` once, if there is time).
2. In the log: `gpu: tex_filter=1 persp=1 subpixel=1 (D39)`, no shader errors, and `vcache N:`
   lines (the share of polygons with every vertex found was about 80% at D39; 99.6% on `owner60`
   in Vita3K since D182).
3. Compare the runs' `time N:` lines (game and ot columns: the cost of persp and subpixel) and
   pictures per 300 vblanks (the GPU cost of the filter shows as fewer pictures and more wait).
4. Look for textures swimming or warping on the ground near Spyro (gone with `persp=1`), for
   flickering or stretched polygons (a wrong depth would show as one), and for dark or pink
   edges on plants and fences (there should be none).

**Testing the picture rows and the draw distance** (decisions D48, D49), with the GPU build:

1. `config.txt`: only `stats=1`. Start a game and go to Artisans.
2. **Picture rows:** open the menu (hold SELECT, press START). Under PICTURE, switch
   `PSX WOBBLE` on and off (it replaced `PERSPECTIVE TEXTURES` and `SUB-PIXEL VERTICES` with #177;
   `TEX FILTER` was a row here until D153); step `RESOLUTION` to PS1 and back to NATIVE. Each change
   should show behind the menu at once. The first change to programs not compiled yet (`PSX WOBBLE`
   ON, the first time) pauses a few seconds while its shaders compile; the
   log says `gpu: programs for ... compiled in N ms`. Any `don't compile` line is what to send back.
   Close the menu: the log's `menu: saved ...` line lists the values, and they come back after a restart.
3. **Draw distance:** set `DRAW DISTANCE` to MAX (ADAPTIVE) and close the menu. Walk and glide around Artisans
   and one open level (Stone Hill or Town Square). Look at what appears in the distance and at the left and
   right edges: textured hills and walls should reach further, and gems and objects should appear sooner. A
   frame with a missing patch of scenery can happen (a hard bound stopped the world draw before the
   buffer ran out); note where.
4. In the log, `lod N:` lines every 5 seconds:
   - `x4.00 average` means MAX's full distance held (since #261; at most `x2.00` at the title, in 30 Hz
     play or with `dd_budget=0`). Lower means the limiter backed off; it starts again at 1x at each new level.
   - `N back-offs (M for the budget, of them H held at 1x)`: how many draws the limiter backed off
     after, how many of those only the 60 Hz budget caused (with 60 HZ in play; always 0 with
     `dd_budget=0` or at 30 Hz), and how many of those the budget held at 1x: the scene's own 1x draw
     is over the budget, so 2x draws as 1x there (#200). Before #200 the M left out draws at 1x.
   - With `dd_budget=auto` (the default since #212), the line ends with the budget and why:
     `budget B KB (auto, LO-HI KB, worst W ms, L ms left; O over)`: B the window's average budget,
     LO and HI its lowest and highest, W the longest frame measured in the window (the game thread's
     work per logic frame: update plus logic draw, VSync waits left out), L what the average frame
     left of the 14.5 ms target (`ms over` past it), O the frames over the target, each of which cut
     the budget at once. Where the budget held most draws at 1x: `budget held at 1x: U ms used of
     14.5, worst W ms (LO-HI KB)`, U the average work: the scene's own 1x frame leaves no time for
     more. The range and W are there since #224: a window with a 48-120 KB range swung between the
     floor and a long distance, and a W well past 14.5 next to a small O is one long frame, not a
     scene that is over. Vita3K's times are relative only: judge U, W and the scale on hardware.
   - `primitives ... peak ... of 110 KB`: how full the game's primitive buffer got.
   - `stopped early: world W, mobys M`: how often a hard bound stopped a loop.
   - Compare the `vblank N: ... P pictures` and `time N:` lines with the same walk at OFF. The cost is
     CPU (more polygons to walk and submit) at a moment when 16:9 is already about 93% busy.
5. `bench=1` now also measures `16:9 native, draw_distance=150` and `=200` (the `bench final:` lines).

**First hardware test (main `3b4126a`, user):** red and green textures after the pause menu, the picture snapping between 16:9 and 4:3, scenery popping at the edges, 20–26 fps with widescreen. Causes and fixes: `docs/presentation.md` "Fixes from the first hardware test".

**Testing widescreen and 60 fps** (`docs/presentation.md`, decisions D30, D44; widescreen on by default, 60 fps experimental and off by default: turn it on in the menu for steps 5 and 6), with the GPU build:

1. `config.txt`: only `stats=1` (and `shot_hd=1`, `shot=1800,1801,4400,4401,4402` for 960x544
   pictures of the title and the first attract demo). Leave it at the title until the demo plays
   (about 75 s), then start a game.
2. **Red/green:** in Artisans, pause, open the inventory, close it, unpause, several times. The
   textures must stay right (this broke every texture before).
3. **Snapping:** play for a few minutes through busy spots. The picture must stay 16:9 the
   whole time (before, it jumped to 4:3 and back when the game slowed down). In the log,
   `present N:` lines end with `0 pictures from the 4:3 display` (a few are fine around level
   loads).
4. **Popping:** objects and scenery at the left and right edges should not flicker in and out.
5. **Speed:** `vblank N: … P pictures`: with widescreen on, P should be near 150 per 300 vblanks
   (30 fps) in gameplay, like 4:3 (before: 100-130). `present N:` lines show how many
   in-between frames fit (60 fps needs about 300 pictures).
6. **Menu:** hold SELECT, press START; switch widescreen off and on and 60 fps off and on; the
   log says `menu: closed after N ms`, and the picture follows each change.
7. Send back `spyro.log`, the shots, and anything that looked wrong (when, and what you did
   just before).

**Testing quick save** (decisions D51; the menu's SAVE section):

1. Play into Artisans, open the menu (SELECT+START), go to SAVE (the last section: ↑ twice from the top lands on it), `SAVE STATE` (✕). The menu closes and `STATE 1 SAVED` shows for about 2 seconds. In the log: `savestate: save took N ms` and `savestate: STATE 1 SAVED`. `ux0:data/spyro/save/state1.bin` is 3,806,132 bytes.
2. Move somewhere else (collect a gem, lose some health), then `LOAD STATE`. Spyro, the camera, the gem count, enemies and the music must be exactly as they were at the save, and the game must go on normally. Note how long the picture stops (the log's `load took N ms`).
3. Save in one level, go through a portal to another one, load: back in the first level as it was.
4. Save while the music plays and while flying (Sunny Flight), load later: the music goes on from where it was. Also save while running with the left stick and turning the camera with the right one (`FREE CAMERA` on): after the load the camera is where it was, and the sticks work at once.
5. **Quit the app (PS button, close) and start it again**, then `LOAD STATE` straight from the title screen. This is the important one: it works only if the Vita puts the game's memory at the same addresses every launch (the log's `game memory at 0x...` line, `arena at 0x...` in a moved-arena build, must be the same in both launches). If the menu shows `OTHER LAYOUT` instead of the level name, send the logs of both launches.
6. Check the game's own saving still works: save at a fairy, quit, Load Game from the title.
7. Send back `spyro.log` and anything that looked or sounded wrong after a load.

**Measuring what 60 fps costs** (`docs/presentation.md` "60 fps on the Vita"):

1. Play two minutes of Artisans free roam with 60 fps on (the menu's `60 FPS`: INTERPOLATED, `ON` before D148; widescreen stays on by default).
2. Then two minutes in the same places with `widescreen=0`.
3. Send `spyro.log`. Its `draw N:` lines split the game's CPU time per renderer (update, env, mobys, spyro, fx, particles, sky); `sky` is the whole sky, counted once since #190 (D181), and the bracket's `sky main` is its main draw (`func_8004EBA8`) on its own. `sky` figures from before #190 counted the main draw twice. `update` is the game's update; with 60 Hz logic in play that is `GamestateUpdate_60` (`tick60.c`), timed in the same column since #223: before #223 `update` read 0.00 in 60 Hz windows. These lines sit next to the `time` lines (ot, raster) and the `present` lines (how many in-between frames fit). Since #207 a `draw kb N:` line follows each `draw N:` line: `draw kb N: per vblank KB of primitives update U env E mobys M spyro S fx F particles P sky K`, the bytes of primitives each part wrote (the primitive pointer `D_800757B0`'s move across its calls, as the host's `--prof-draw` counts them; the HUD's mobys, drawn from the buffer's top, aren't counted). A part's ms per KB is its `draw` figure over its `draw kb` figure. The scripts in `tools/vita` that read `draw N:` lines don't match `draw kb`.

**Testing the render resolution** (`res=`, decisions D40), with the GPU build:

1. No `res=` line (the default, `res=native`): in the log, `gpu N: … 2 targets at 960x508` (16:9,
   the default) or `726x508` (`widescreen=0`), and a `gpu N: timed frame F ms, GPU tail after the CPU G
   ms` line every 300 vblanks. G is the GPU's cost beyond the CPU's; near 0 means the GPU keeps up.
2. Look at the boot logos (Sony, Universal: are they there, sharp and centred?), the title's
   PRESS START and the HUD in Artisans: letters should have hard edges, no soft or doubled rows,
   and no light line along the left or top edge of the 4:3 picture during fades.
3. Lose all lives once (or skip it): the frozen frame that darkens before GAME OVER should be as
   sharp as the game was, not blocky.
4. `res=ps1` in `config.txt`: the picture should look exactly like builds before D40 with
   `gpu_res=1` (softer, PS1 pixels scaled up). Compare `busy`, `P pictures` and the `timed frame`
   line with the default.
5. `res=2` (removed, D85): the log says `config: res=2 is no longer offered (D85): native`, and
   the picture is the default's.

### Quick save (D51, branch `claude/vita-quicksave-a54846`)

The gems script (M2's `run9-gems/replay_pad.txt`, tracked as `tools/oracle/pads/gems.txt`; older entries here and in the decisions name it `logs/pads/gems.txt`), with a state saved at vblank 7000 (Artisans, music playing) and loaded later; host references from the same tree (`--state-hash`: a hash of every chunk at every main loop top; `tools/savestate_compare.py`). Logs in `logs/`:

| Run | What | Result |
|---|---|---|
| `run1-state-A`, `run1-state-B` | host: save at 7000; B also loads it at 7602 | B after the load against A: 899 loop tops identical in every chunk (arena, VRAM, SPU, XA, CD, …), 30.0 s of audio byte-identical, 88/88 shots identical, same final trace row (4 gems). |
| `run1-state-C` | host: a new process loads A's `state1.bin` at its first loop top (vblank 437, during the boot logos) | 899 loop tops identical to A, 30.0 s of audio identical, all shots identical. |
| `run4-state-G` | host: save at 4003, in the New Game intro cutscene; load at 4603 | The replayed stretch (4003–4601) identical to the first pass: 300 loop tops, 10.0 s of audio. |
| `run12-state-F3` | host: Sunny Flight (`--tour 15`), save at 7602 while flying, load at 8002 | Replayed stretch identical: 200 loop tops, 6.7 s of audio. |
| `run12-state-E2` | host: save on the title screen (1503), play New Game → intro → Artisans, load at 7703 | Back on the title; the replayed stretch (title, New Game, intro cutscene, loading Artisans, the walk to the gems) identical to the first pass: 3,102 loop tops, 103 s of audio. Started with `run1-state-A`'s memory card, so the card was the same in both passes (see below). |
| `run9-ws-ref`, `run9-ws-load` | host, `--widescreen --interp`: save on the title, load from inside Artisans (after its loading screen) | The 960×544 pictures after the load (1600–1800) identical to the run without the load, in 16:9 (before `port_present_reset()`, the presenter would have stayed on the 4:3 display until the counter passed the loading screen's vblank). |
| `run2-vita-state` | Vita3K, `gpu=1`, mixer thread: save at 7000, load at 7602 | 88/88 shots byte-identical to host A; the WAV identical to A's before the load and for the 30 s after it. Save 45 ms, load 39 ms (Vita3K's times). |
| `run6-vita-relaunch` | Vita3K: a new launch loads `run2-vita-state`'s `state1.bin` at vblank 437 | Accepted (arena at 0x89000000 in both launches, same layout); 22/22 shots identical to host A, 30 s of audio identical; the memory card unchanged. |
| `run8-vita-soft-state` | Vita3K, `gpu=0`: save at 7000, load at 7602, to 8000 | 80/80 shots identical to host A, 16.6 s of audio after the load identical. Save 6 ms, load 5 ms. |
| `run14-state-*` | host, after merging the controls (#28) and cheats (#29): A, B, C, G, F3 and E2 again (as `run1`, `run4`, `run12`) | All identical again: B 899 loop tops, 30 s of audio, 88/88 shots; C (new process) 900 loop tops, 30 s; G 300, 10 s; F3 200, 6.7 s; E2 3,102 loop tops, 103 s. `state1.bin` is now 3,806,132 bytes (the cheat queue in `GLOB`). |
| `run14-state-H`, `run14-state-H2` | host, `--analog --free-camera`, `logs/pads/analog_cam.txt` (the gems script to 7000, then both sticks: running, jumping, charging, the camera turned and tilted): save at 7120 with both sticks held, load at 7700; H2, a new process, loads H's state at its first loop top | H: the replayed stretch identical, 290 loop tops, 9.7 s of audio. H2: 640 loop tops identical to H, 34/34 shots, the audio identical to both H's first pass and its replay (`savestate_compare.py` flags H2's audio only because H's own WAV restarts at its load). The free camera was turning at the save: `--peek 80075924` (`D_80075924`, the turn) reads 0x1F8, −0x3F8, 0x3F0 around it, and 0 throughout `run14-state-H0` (the same sticks without the free camera). |
| `run15-vita-state` | Vita3K, `gpu=1`, as `run2` | 80/80 shots and 16.6 s of audio after the load identical to `run14-state-A`. Save 23 ms, load 21 ms. |
| `run16-vita-analog` | Vita3K, `analog=1 free_camera=1`, `analog_cam.txt`, save at 7120, load at 7700 | 168/168 shots and the whole WAV (150 s, both sides of the load) identical to `run14-state-H`. |
| `run17-vita-menu-save`, `run18-vita-menu-load` | Vita3K, the real menu rows: `menu_test=7000 menu_keys=up,up,cross` (`SAVE STATE`); then a new launch from run17's save folder, `menu_test=7600 menu_keys=up,cross` (`LOAD STATE`) | run17: 77/77 shots identical to `run14-state-A`, the state saved at 7002 as with `state_test`. run18: started with run17's memory card, so from 2000 it went its own way (the title skipped "create save file?", below); after the load, shots 7100–8000 and 16.6 s of audio identical to `run14-state-A`. Arena at 0x89000000 in both launches. |
| `run7-vita-ws-notice` | Vita3K, `widescreen=1 interp=1`, window captures | Save and load work with the presenter on; the notice panel shows over the 16:9 picture (`win-7010.png`); textures right after the load. |

Two things the runs showed, neither a fault of the states:

- **The memory card isn't part of a state.** `run3-state-E` (the same as `run12-state-E2` but starting with no card) diverged at 1979 after the load: the first pass had created the card's save file at the title, so after loading the title-screen state the game found it and skipped its "create save file?" prompt, and the pad script went out of step. That is the intended behaviour (D51): loading never undoes or redoes card saves.
- **The mips2c stack holds host values.** Two separate processes can differ in a few bytes of the arena's emulated stack (0x80010000–0x8001FFFF) at the loop top, where it is dead: translated code leaves host values there (`0x407ffb18`, a qemu stack address, next to the one byte that differed in `run10-diag-E`). The game never reads them (host and Vita runs are byte-identical everywhere it matters). `--state-hash` hashes that range as `STAK`, apart from the rest of the arena, and `tools/savestate_compare.py` reports it but doesn't fail on it.

Not checked: on hardware (above). The menu rows are driven in Vita3K through `menu_keys=` (`run17`, `run18`), not by hand.

### The render thread, the XA read-ahead and the opaque path (D63–D66, branch `claude/fps-render-thread-dbf563`)

`realtime=0`, `widescreen=1` unless noted. "base" is the VPK built from the branch's base (`logs/vpk-base`). The switches are `render_thread=1`, `xa_ahead=1` and `gpu_opaque=1`; "all" is all three. Logs in `logs/`:

| Runs | What | Result |
|---|---|---|
| `vbase-gems-ws`, `vrt1-`, `vrt0-`, `vall-`, `vfin-gems-ws2`/`ws3` | gems script, shot every 200, `wav=1`: base, render thread, the same VPK with it off, all (two VPKs) | 44 shots, the WAV and the card byte-identical in every run |
| `*-gems-wsi0` | as above with `interp=1 interp_budget=0` (60 fps forced) | byte-identical; the same in-between frames in every window |
| `*-pause-ws` | the pause route (StoreImage readback for the pause and inventory backgrounds) | 70 shots and the card byte-identical |
| `*-demo` | 12,000 vblanks, the attract demos, `wav=1` | 24 shots and the 35 MB WAV byte-identical |
| `*-gems-state`, `vfin-gems-state-off` | save at 8100, load at 8250 | 85 shots identical; the state files with the thread on and off (same VPK) differ only in 3 dead bytes at the top of the emulated stack (0x8001FFFC) |
| `*-gems-cap`, `vfin-gems-cap2`, `vbase-gems-cap2` | `CAPTURE=1`, six window captures | byte-identical in all of them (all on, twice; base twice) |
| `*-gems-img` | from the disc image (`DISC=disc/image`) | byte-identical to the extracted files' run; with all on, 750 of 750 music sectors per window from the read-ahead |
| `vall-bench`, `vbase-bench` | `bench=1` to 14000 | 18 sets, shaders compiled through the sync call, options put back |
| `vall-menu`, `vbase-menu` | `menu_test=4500`: 60 fps on, widescreen off, close | captures after the menu identical (the base capture at 4400 shows Vita3K's own shader-compile overlay) |

Vita3K's GPU emulation failed in three runs ("Unimplemented command opcode", "already recording"): `vall-gems-cap` and `vfin-gems-ws` with the render thread, `vfin-gems-cap-off` with everything off. With the thread the game then waited for it (`render: still waiting`) instead of Vita3K exiting. Reruns passed. Vita3K's timings are not the Vita's.

### The new defaults and the 60 fps hold (D68, the same branch, after the D67 merge)

The defaults (`render_thread=1`, `xa_ahead=1`, `gpu_opaque=1`) against all three off in the same VPK, `realtime=0`, widescreen, 60 fps forced (`interp=1 interp_budget=0`). Logs in `logs/`:

| Runs | What | Result |
|---|---|---|
| `v68-gems-i0-on`, `-off` | gems script, shot every 200, `wav=1` | 44 shots, the WAV and the card byte-identical |
| `v68-pause-i0-on`, `-off` | the pause route | 70 shots and the card byte-identical |
| `v68-cap-i0-on`, `-off` | `CAPTURE=1`, six window captures | 4 byte-identical; at 5000, 732 pixels differ, all in the window's 16-pixel edge; at 1800 the "off" grab caught Vita3K's shader-compile overlay |
| `v68-gems-budget` | the default budget (26 ms) | Vita3K's render thread takes 15–35 ms a picture: one fall to a held 30 at the start, none after, no flipping |
| `v68-migrate` | `config_version=2 render_thread=0 gpu_opaque=0`, then the menu's save | both `0`s ignored with a log line; the save writes `config_version=3` without them |

### The render resolution (D40, branch `claude/recursing-wilbur-baad6f`)

Window captures (`CAPTURE=1`, the same frame as each shot) and replay shots, "old" = main
`4ced09a` (with PR #12) and "new" = this branch, `realtime=0` unless noted. Logs in `logs/`:

| Runs | What | Result |
|---|---|---|
| `run90`, `run91` | title, old vs new at `res=native` | Same frames (Spyro's pose matches); replay shots byte-identical. New: PRESS START's letters have hard row edges where old had in-between shaded rows (the 18.13-line offset), and the picture sits ~1 px differently (half a target pixel). |
| `run92`, `run93` | title, new `res=ps1` vs old `gpu_res=1` | Window captures pixel-identical (0 of 2,088,960 differ); replay shots byte-identical. |
| `run94`, `run95` | Artisans, pause, inventory (M2 pause script) | Replay shots and memory card byte-identical; pause and inventory backgrounds right in both (green frozen frame, sharp menu). |
| `run96`, `run97` | game over (`poke=` lives 0, Spyro under the floor) | Replay shots byte-identical; the log shows `1 moves between them`. The frozen frame is blocky (PS1 pixels) in old and at full resolution in new. |
| `run98`, `run99` | widescreen pause script, `res=native` vs `res=ps1` | `targets at 960x508`; the 16:9 picture fills the screen at native resolution; `res=ps1` softer as expected. |
| `run100`–`run103` | `REALTIME=1`, 6000 vblanks of title and attract demo: native, ps1, 2, widescreen+interp | 60 vblanks/s and 134–150 pictures per 300 vblanks at every resolution. Vita3K's GPU timings are not the Vita's: hardware decides the cost. |
| `run104` | `REALTIME=1`, boot logos, old and new | The 24-bit logos are black in the window in both builds (the replay shots show them): not caused by D37. |
| `run106`–`run110` | after merging main #13/#14: title native and `res=ps1`, game over, title with `widescreen=1 interp=1` | Replay shots byte-identical to `run91`/`run97`; title windows pixel-identical to `run91`/`run92`; ws+60 fps: `targets at 960x508`, `presentation frames 960x544`. One capture of the game-over freeze frame (`run108`, 6504) had a 1-px light column at the picture's right edge that `run97` (same frame, same path) didn't; reruns at that moment caught Vita3K's own "compiling shaders" overlay instead (`run110`). Settled in `run111`–`run117`, below. |
| `run111`–`run117` | captures now present the held frame again 3 times first (Vita3K could show an older swap buffer); 4:3 area 726 wide | Captures repeatable (two game-over runs pixel-identical). The light column was real: a 725-wide target never drew its last column (black at native in every capture, main's build too) and the game-over move left a stray colour there. 726 and 728 both fill it; with 726 every capture is lit to the last column, which matches the PS1 replay's column 511 at the freeze frame. Replay shots unchanged. |
| `run119`, `run120` | gems step script, `widescreen=1 interp=1`, `menu_test=6420,6520,6620` (three widescreen toggles in Artisans), before and after flushing pending copies in `drop_target()` | No red/green textures in either (the hardware report on `3b4126a` is not reproduced); shots and windows identical between the two. |

### The 28-byte vertex (D70, branch `claude/fps-cheap-interp-52b4c3`)

`gpu_lean=0` against `gpu_lean=1` in the same VPK, `realtime=0`, widescreen, 60 fps forced (`interp=1 interp_budget=0`). Logs in `logs/`:

| Runs | What | Result |
|---|---|---|
| `v69-gems-off`, `-on` | gems script, shot every 200, `wav=1` | 44 shots, the WAV and the card byte-identical; the same in-between frames in every window |
| `v69-pause-off`, `-on` | the pause route | 70 shots and the card byte-identical |
| `v69-cap-off`, `-on` | `CAPTURE=1`, six window captures | all six byte-identical |
| `v69-menu-persp-on`, `-off` | `menu_test=6000` turns `persp` on (28-byte → 40-byte vertex), or off | the other program set compiled in ~3 s; after the switch back, the captures byte-identical to `v69-cap-on` |
| `v69-rt-off`, `-on` | `REALTIME=1`, `gpu_time=2` | 40.0 → 28.0 bytes a vertex (1,389 → 967 MB); Vita3K's upload and `expand()` times unchanged (its own GL keeps the render thread 99% busy) |

## Reading a transition trace

With statistics enabled, each 300-vblank window retains up to eight of the busiest
vblanks taking at least 16,667 microseconds of CPU work. Read the number after
`slow vb` for the measured vblank. The timestamp at the left is when the report
was printed. The lines may be out of order.

For a short diagnostic run, add `io_trace=1` with `stats=1`. Each report
lists the first 32 vblanks with a completed CD read, native XA read-ahead miss, card file access or missed
display interval. It reports the number omitted if there are more. The default
is off. A vblank can appear in both the `io vb` and `slow vb` lines.

Read `late on entry` as the number of missed display intervals when the game
entered VSync. A catch-up sequence records this count on its first tick only.
The CD and card counters include work through the end of that tick. A read
that completed during the tick could have happened after the missed deadline.
Check adjacent events and the audio queue before attributing a delay to I/O.

- For #417 compare the same BIN/CUE with `cd_async=0` and `cd_async=1`. Record
  level changes and loading stages. CD wait covers time spent finishing reads
  on the game thread. The LBA and length describe the longest such wait.
  Compare the audio queue in frames at the end of the slow vblank with the
  window's count of grains containing silence. A queue sample alone cannot
  establish an audible dropout.
- For #418 use the state number to distinguish dragon (8), fairy (11) and
  ordinary play (0). Match `xa miss vb` by vblank number. It times raw music
  sectors read on the game thread when the native worker could not supply
  them. These reads can happen even when the CD and card counters are zero.
  The card counts cover reads and writes through
  `MemCardReadFile` and `MemCardWriteFile`. They exclude other operations such
  as directory creation. With tracing enabled, match the following `card vb`
  line by vblank number. Times sum across calls in that tick. Preparation
  covers the card check and path lookup. Transfer includes the seek and
  read or write, plus the flush on a successful write. Open and close are
  separate. The total also includes posting the result to `MemCardSync`.
  These are elapsed times, so thread scheduling can contribute to any phase.

  In `tools/vita/hw-routes/shemp-fairy-pal.cfg` the fairy checks the header,
  writes the slot and reads it back on separate gameplay frames. These calls
  finish before the next VSync samples the display. Compare the verification
  read with the header read and the write. Use an isolated card for this
  route and verify the saved slot after exit.
- For #390 the longest requested vertex range is measured before splitting.
  The two triangle draw paths split at 49,152 vertices. The split count
  records extra ranges. Neither counter describes the entire frame.

Use separate runs for timing and screenshots. A screenshot can itself force
a readback. Vita3K can return zero-filled GPU images, so matching software
replays only verify the fallback. Measure the direct path and inspect the
pause and inventory pictures on hardware before changing defaults.
