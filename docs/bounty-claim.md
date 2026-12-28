# Bounty claim (DRAFT, not submitted)

Draft for the zealouschuck.com bounty **"Spyro 1 Decomp (Open Pete)"**, the PS Vita port. The
bounty's poster confirmed that a native port built on the Spyro 1 decomp counts, with no extra
rules (2026-10-29; `docs/research.md`, "Bounty").

**Status: draft, brought up to date on 2026-12-29.** Nothing here has been posted or sent.
Everything in `[[double brackets]]` is for the user to fill in or check before submitting. The
user submits.

---

## Before submitting: checklist

- [x] Licence: MIT for the port's own code, confirmed by the user on 2026-10-31 (decisions D56).
- [x] The repository is public (checked 2026-12-28), so users can rebuild the VPK, which statically
      links LGPL libraries (vitaGL, vitaShaRK, SceShaccCgExt; `THIRD_PARTY_NOTICES.md`).
- [x] The credits crash with widescreen on (decisions D54) is fixed, since v1.0.
- [ ] The release the claim is about: version `[[v...]]`, commit `[[sha]]`, its VPKs built by CI from
      the tag (`.github/workflows/build.yml`). The latest public one is v1.2.2 (2026-11-17).
- [ ] That exact VPK, as CI attached it to the release, played on hardware from a new game to the
      end credits (evidence below). Until then the "whole game" bullet stays out of the post: no
      record shows the game finished by play yet.
- [ ] Videos and screenshots uploaded: `[[links]]`.
- [ ] The bounty's page read once more: still open, same terms, how to submit. (2026-12-29: still
      listed at $32.50, no extra terms shown.)
- [ ] The user's choice: one sentence in the post that AI was used. Other bounties on that page have
      an AI rule, this one shows none, and the public repository shows it anyway.

---

## The claim (text to post)

> **Spyro Vita: a native PS Vita port of Spyro the Dragon, built on the Spyro 1 decomp**
>
> https://github.com/ShayVD/spyro-vita · `[[Release link]]` · `[[Video link]]`
>
> Spyro Vita runs *Spyro the Dragon* natively on the PS Vita, from the USA disc (SCUS-94228) or
> the European one (SCES-01438). It is not an emulator. The game's own code from
> TheMobyCollective's Spyro 1 decompilation, plus C translations of the parts still in assembly, is
> compiled for the Vita's ARM CPU. The port's own code stands in for Sony's PlayStation libraries,
> and the Vita's GPU draws through vitaGL. Players use their own copy; the VPK contains no files from
> the disc.
>
> - **Native:** one ARM executable. Every level overlay is linked in statically. No emulator, no
>   JIT, no recompiled PS1 code. (Only the GPU's shaders are compiled on the Vita, at the first start.)
> - **The whole game plays to the end:** every homeworld and level with its boss, Gnasty Gnorc,
>   Gnasty's Loot, both endings and both credits sequences. `[[Played start to finish on hardware: date, model, firmware]]`.
> - **16:9 at 960×544:** the picture fills the Vita's screen at its native resolution. The wider
>   view shows more of the world.
> - **60 fps:** by default the game's logic itself runs at 60 Hz in play, with the original's
>   speeds. The original's 30 Hz, tick for tick, is one option away, with or without blended
>   pictures in between.
> - **A steady picture:** perspective-correct textures and sub-pixel vertices instead of the PS1's
>   warping and wobble. The PS1's look is one option away too.
> - **Longer draw distance** as an option: up to 4× the original's, as far as the frame rate allows.
> - **Faithful audio:** the PS1's sound chip and XA music in software.
> - **Vita extras:** analog movement and a free camera on the right stick, an options menu (SELECT +
>   START or a tap), save states in three slots, the game's cheats, skip intro logos, bug reports.
> - **Your own copy, as you have it:** a disc image is read directly, and so is the PlayStation
>   Store copy's `EBOOT.PBP`.
>
> Install: copy your disc image to `ux0:data/spyro/`, install the VPK, add `libshacccg.suprx`. The
> README has every step.
>
> `[[Short personal note / thanks]]`

---

## How it meets the requirements

| Requirement | How | Evidence |
|---|---|---|
| Built on the Spyro 1 decomp | `third_party/spyro-1` (TheMobyCollective, CC0) is compiled for ARM. Its unmatched and hand-written assembly is translated to C (`tools/mips2c`, and hand-written C for the renderers, the player and the camera; `docs/translation-log.md`) | `docs/porting-plan.md`, `docs/translation-log.md` |
| Native Vita build | VitaSDK + vitaGL + SDL2, `eboot.bin` in a VPK; overlays linked statically (D3); no CPU code generated at run time | `src/platform/vita/`, [CI](https://github.com/ShayVD/spyro-vita/actions/workflows/build.yml), `[[the tag's run]]` |
| Whole game, to the end | Host (a 32-bit Linux build of the same code, not a Vita): every level overlay 10–64 entered with the game's own warp cheat, and both endings and both credits sequences started by setting the state the game sets when you win (D31). Every portal, exit and balloon ride between levels played in one run (D285, `tests/sweep`). The game's functions compared with the PS1's in PCSX-Redux: 7,155 samples from 21 captures match, 0 fail (November 2026, `docs/translation-log.md`). Vita: `[[hardware playthrough]]` | `docs/whole-game-host.md`, `[[hardware video]]` |
| 16:9, 960×544 | Widescreen and native resolution are the defaults (D30, D40, D53) | `[[screenshots]]` |
| Frame rate | 60 Hz logic in play is the default (D130, D150). The original's ~30 Hz logic, once per game tick as on the PS1, is the menu's 60 FPS row at OFF or INTERPOLATED (D30, D44) | `docs/tick60.md`; `spyro.log`'s `vblank` lines of the release: `[[numbers from the playthrough]]` |
| Players use their own copy | No game data in the repository or the VPK; `tools/check_no_assets.sh` runs in CI; the game checks the executable and `WAD.WAD` against known hashes | `README.md`, CI |

## Evidence to gather

What exists already:

- Host whole-game run: `docs/whole-game-host.md` (method, a table per level, its limits). Its logs of
  2026-10-30 are no longer kept: `[[a new run of the tour and the sweep on the release commit,
  attached to the release]]`.
- Store copy: played on a contributor's PCH-1000 in November (D159, v1.2.1): `[[repeated with the
  release VPK, #328]]`.
- Hardware results since then: `docs/vita-testing.md` "On hardware", and the measured decisions in
  `docs/decisions-2.md` to `docs/decisions-4.md`. The logs of those runs are in the gitignored
  `logs/`. They are from earlier builds: the claim needs the release's own.

What only the user can provide:

- [ ] `[[Video: boot → title → new game → Artisans, on hardware, with the default settings]]`
- [ ] `[[Video or timestamped series: the final boss and the ending/credits, on hardware]]`
- [ ] `[[Full playthrough proof: the spyro.log of the run (it records every level loaded), or a
      long video, or 100% save screenshots]]`
- [ ] `[[Screenshots: LiveArea bubble and gate, title screen, 16:9 gameplay in 2–3 worlds, the
      options menu]]`
- [ ] `[[Device: Vita model (1000/2000/PS TV); firmware 3.74, as docs/vita-testing.md has it: right?;
      HENkaku/Ensō]]`
- [ ] `[[spyro.log from the release VPK's playthrough, attached or linked]]`

## Build and install (for the claim's readers)

**Install (players):** `README.md`, "Install" to "Play":

1. Dump your own *Spyro the Dragon* disc (USA or Europe) to bin/cue, or take the PlayStation Store
   copy's `EBOOT.PBP`.
2. Copy it to `ux0:data/spyro/`. Nothing needs extracting.
3. Install `spyro-vita.vpk` with VitaShell.
4. Put `libshacccg.suprx` in `ur0:data/`.

**Build (anyone):** VitaSDK with vitaGL and SDL2, then

```bash
cmake -S . -B build/vita -G Ninja -DSPYRO_HOST=vita -DCMAKE_TOOLCHAIN_FILE=$VITASDK/share/vita.toolchain.cmake
```

```bash
cmake --build build/vita
```

or `tools/ci/build_vpk.sh` in the `vitasdk/vitasdk` Docker image, as CI does. No game data is
needed to build.

## Credits to include

TheMobyCollective (the Spyro 1 decompilation), the REDRIVER2 / OpenDriver2 project (PsyCross),
tyscorp and the OpenPete project (the memory card container formats, and the methods for fog levels
at a longer draw distance and for three details of the 60 fps pictures; MIT),
Rinnegatamante (vitaGL, vitaShaRK), bythos14 (SceShaccCgExt), the SDL project, the VitaSDK team,
kokke (tiny-AES-c), the PCSX-Redux team (used as the behaviour reference), and mistial-dev and
aaerays-boop (code and reports).
