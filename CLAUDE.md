# Spyro the Dragon (PS1, NTSC-U SCUS-94228) → PS Vita native port

## Goal
A native PS Vita homebrew port of Spyro the Dragon (1998), released as a VPK. It must play the whole game to the end, faithfully, at 960×544 / 16:9, with logic running at the original ~30 Hz and presentation as high as the hardware allows: aim for 60 fps (interpolated). Players supply their own disc. Target: claim the zealouschuck.com "Spyro 1 Decomp (Open Pete)" Vita bounty. The poster confirmed that a decomp-based native port counts, with no extra rules.

## Foundation (and what is off-limits)
- **Use:** `third_party/spyro-1` (TheMobyCollective decomp, CC0) and `third_party/PsyCross` (PsyQ reimplementation, MIT).
- **Reference only:** `../psxrecomp-ref` (PolyForm Noncommercial 1.0.0, see its `LICENSE`). Read it to learn techniques. Don't copy its code into this repo.
- **Usable with credit (D306):** OpenPete (`github.com/tyscorp/openpete`, MIT since it went public 2026-11-20; the owner's yes 2026-12-18). Its own files may be copied or adapted, with the MIT notice kept (`THIRD_PARTY_NOTICES.md`) and the source commit named in the translation log. **Not** its `third_party/` trees, anything under or derived from `third_party/psxrecomp` (PolyForm Noncommercial, same rule as `../psxrecomp-ref`), its DuckStation patches, or anything needing Sony's PsyQ headers. Never its assets.
- **Never commit copyrighted game data:** no disc images, PSX.EXE, WAD.WAD, extracted assets or BIOS. All of it lives in the gitignored `disc/` folder. The BIOS for the emulator oracle is `disc/bios/SCPH1001.BIN`.
  - **One exception, the owner's decision (2026-10-31, D59):** the three LiveArea images in `assets/livearea/` (the Spyro the Dragon logo and Simon Kopp's Reignited Trilogy concept art). They aren't under MIT; see `assets/livearea/README.md`. Add nothing else there without asking.
- **Never depend on Sony's PsyQ headers** (`third_party/spyro-1/psyq/include`, user-supplied) outside the matching build. The port compiles against PsyCross's `include/psx` headers.

## Known state of the decomp (Oct 2026)
- **Main executable:** 254/270 functions matched (94.1%), but only 65% of bytes. All level overlays are matched. Two credits-overlay functions remain.
- **What's left is the big, hard code**, in `asm/nonmatchings/`:
  - `pete/` (the player controller; `func_80043FE4` is a 227 KB `.s` file, but only 3,865 instructions)
  - `gamestates/update`
  - `camera/`
  - `cyclorama` (the skybox)
  - `moby_helpers`
- **For the port, these only need to be functionally equivalent, not byte-matching.** Get them to C by hand-decompiling or with a MIPS→C translator in `tools/`. Check each against the original's behaviour.
- **The repo also has `asm/` code that was originally written in assembly, plus PsyQ 4.0 libraries in disassembled form.** Replace the PsyQ libraries with PsyCross. Translate the hand-written assembly. At ~24,500 instructions (renderers, `collision.s`, `math.s`), it's a bigger job than the ~20,000 instructions of unmatched functions. See `docs/porting-plan.md`.
- **Overlays** are built from `src/overlays/` according to `overlays/*.yaml`. The port links all overlay code statically and dispatches by level instead of loading code into RAM. The Vita doesn't allow JIT for this project, so never generate code at run time.

## Platform facts
- **CPU:** ARMv7 Cortex-A9, 4 cores at 333 MHz (444 MHz overclocked), **32-bit**. The game's 32-bit pointers fit as-is. Never assume `sizeof(void*)==8`, and never write code that only works where it's 4: keep the host debug build honest.
- **GPU:** SGX543MP4+ via vitaGL. Keep draw calls batched. Don't do per-primitive state changes.
- **Rendering:** PS1 primitives, in the **PS1-native layout** (PsyCross's headers with `USE_EXTENDED_PRIM_POINTERS=0`, `USE_PGXP=0`), go through our own OT walk (`src/platform/common/gpu_walk.c`, D117) into vitaGL. Since stage 8 (D118) the native and Vita builds link no PsyCross code, only its `include/psx` headers (behind `patches/PsyCross`); its GTE and walk stay as the checks' reference library (`psycross_ref`). The game's dynamic RAM is one 2 MB arena at a 16 MB-aligned address (24-bit OT links; see `docs/porting-plan.md` §4). Depth-buffer or perspective-correct improvements come later and must be optional.
- **Files:** `ux0:data/spyro/`: the user's disc image (`.bin` + `.cue`), read directly (D60), or the files `tools/extract_disc.py` extracts from it (with `manifest.json`, which wins), or the PlayStation Store copy's `EBOOT.PBP` copied there (D157; the VPK is a safe app, and only a `-DSPYRO_UNSAFE=ON` build reads it from `ux0:pspemu`). Saves go to `ux0:data/spyro/save/`.
- **Disc data on the host** (gitignored):
  - `disc/image/` holds the original bin/cue.
  - `disc/files/` holds the extracted files, written by `tools/extract_disc.py`, with a `manifest.json` of each file's LBA, size and type.
  - `disc/psn/<ID>/EBOOT.PBP` holds the owner's PlayStation Store copies (the PS1 Classics, from the Vita's `ux0:pspemu/PSP/GAME/<ID>/`: NPUI94228 and NPEE00076 are both the USA disc, NPJI00062 the Japanese one), which the port reads in place (D157, D158); `tests/pbp` runs every copy there.
  - The executable on the disc is `SCUS_942.28`. It's the same file the decomp builds as `PSX.EXE` (SHA-1 verified).
  - Level overlays live inside `WAD.WAD`.
  - The `PETEXA*.STR` music streams are XA, stored as 2336-byte sectors (subheader + data).
- **Audio and CD:** our own software SPU, XA decoder and file-based `libcd` (PsyCross's OpenAL libspu and image-based libcd don't cover Spyro), output through SDL2 audio on the host and, on the Vita, Encore's held-level ring to sceAudioOut (D288, #314).

## Builds
1. **Matching build:** run `tools/build_matching.sh`. It builds a patched copy in `build/s1-matching` with Docker (native arm64; the decomp's own Makefile under `pipefail`) and checks the SHA-1. This is the oracle for symbols and layouts. It must stay green. Known upstream problems are in `docs/upstream-notes.md`.
2. **Host debug build:** 32-bit Linux (i686) in a native arm64 Docker image with a cross compiler; the game binary runs under qemu-i386 (D14). It's headless, with deterministic vblanks, a pad script and PNG screenshots, and it uses the same `src/` code. Use it for gdb and quick iteration. Compile with `-funsigned-char` (as the decomp does). How-to: `docs/host-build.md`.
3. **Vita build:** VitaSDK, CMake, vitaGL, SDL2, packaged as a VPK. Test in Vita3K first. A milestone only counts as done on real hardware.
4. **Behaviour oracle:** PCSX-Redux, run out of process (Lua scripts in `tools/oracle/`). It's never linked.

## Conventions
- **Never edit submodules in place.** Our changes live in `patches/` and are applied by CMake or a script.
- **Code we write** goes in `src/game/` (translated functions, keeping the original `func_XXXXXXXX` names plus a short comment saying where they came from) and in `src/platform/<target>/`.
- **Every translated function** gets a note in `docs/translation-log.md`: method used, how it was verified, known differences.
- **Logs and screenshots** from runs go in `logs/runN-*`, the same as the KH ports.
- **Record decisions** with their reasons in `docs/decisions-4.md` (D286 on; D1–D102 are in `docs/decisions.md`, D103–D161 in `docs/decisions-2.md` and D162–D285 in `docs/decisions-3.md`, all full: the 512 KiB file limit in `tools/check_no_assets.sh`).

## Reference projects (ours)
- `~/Projects/kh1-decomp`: decomp layout, host shims, data relocations (`data_relocs.tsv`), overlay handling (`docs/native-overlays.md`), Vita packaging and logging (`tools/vita/build.py`, `host/vita/`; raw sceGxm, not vitaGL).
- `~/Projects/kh-bbs-vita`: CMake layout and host switch, Docker `tools/tc` wrapper, runtime and host layering, test harness, out-of-process emulator oracle (`tools/oracle/`). Its Vita side (vitaGL init, Vita CMake target) is only a plan: `hosts/vita/` is empty.
- `~/Projects/duke-nukem-advance-tc-vita`: EDuke32 Vita port (`platform/PSVita`, `package/`). Input mapping, LiveArea, release packaging, the vitaGL + SDL2 link list, and a README for user-supplied game data.

Copy build and packaging patterns from these instead of inventing new ones. None of them calls `vglInit`, so vitaGL initialisation is new work.

## Milestones
- **M0:** repo, toolchains, matching build passing, disc extracted and hash checked, porting plan written.
- **M1:** host 32-bit build boots to the title screen. Unmatched functions may be stubs.
- **M2:** all unmatched or assembly-only functions translated to C. Artisans home world fully playable on host.
- **M3:** Vita build reaches the title screen, then plays a level, with input, audio and saves working.
- **M4:** the whole game can be finished on hardware. Stable 30 Hz logic, then 60 fps interpolated presentation (the goal) and widescreen field of view.
- **M5:** VPK ("Spyro Vita", title ID `SPYV00001`), LiveArea, README with disc-dump instructions, bounty claim.

## Working rules for Claude
- Investigate before building. Say which file and function a claim comes from.
- Report test results as they happened, with log paths. "Builds" is not "runs", and "runs in Vita3K" is not "runs on hardware".
- Ask before large restructures, new dependencies, or anything touching licensing.
