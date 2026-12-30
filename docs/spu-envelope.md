# Spyro's SPU envelopes against measured envelopes (issue #338)

Our software SPU (`src/platform/common/libspu.c`) plays every voice as a gate: `envx` is 0x7FFF from key-on until
key-off or until the sample's end flag without repeat, then 0. This file checks that against the envelope levels
OpenPete measured, over the level tour. **Answer: every voice Spyro keys on uses one ADSR, and that ADSR is a gate
except for the first 6 samples after a key-on and the 2 after a key-off. No voice needs an envelope model, and the
SPU is unchanged.**

## The ADSR Spyro sets

- **In the code:** one store. `spu.c:39-58` (the decomp) sets all 24 voices once, at init: `a_mode` LINEARIncN,
  `s_mode` LINEARIncN, `r_mode` LINEARDecN, ar dr sr rr 0, sl 15. No other code writes an ADSR field: not the decomp,
  not the overlays, not `src/game`. The masks of PlaySound (`spu.c:146`) and of the per-frame volume and pitch update
  (`spu.c:480`) leave the ADSR fields out. The pres layer drops its `SpuSetVoiceAttr` (`src/game/pres/pres_ovl.c`).
- **Register words:** PsyQ 4.0's `SpuSetVoiceAttr` (`asm/psyq.s` `func_8005CFEC`) packs those fields into
  **ADSR1 `000F`, ADSR2 `0000`**. ADSR1 is a linear attack with shift 0 and step 0, decay shift 0 and sustain level
  15. ADSR2 is a linear increasing sustain with shift 0 and step 0, and a linear release with shift 0.
- **At run time:** a temporary counter in `libspu.c`, not committed (`$RUNS/vita/issue-338-1/diag-s338-v3.patch`). It
  packs each voice's fields as `func_8005CFEC` does, at every ADSR store and at every key-on. Results, from the host
  linux32 build of develop 689e4e0 plus the patch (`logs/s338/v3-*`, gitignored):

| Run | vblanks | `SpuSetVoiceAttr` calls | with ADSR fields | ADSR words | key-ons | key-ons with other words |
|---|---|---|---|---|---|---|
| Whole-game tour (`host_checks.sh`'s `whole`: every level, both endings, credits) | 100,000 | 29,794 | 1 (mask `FF13`, 24 voices) | `000F` / `0000` | 416 | 0 |
| Attract demos | 12,000 | 5,532 | 1 | `000F` / `0000` | 442 | 0 |
| Route A | 13,000 | 4,946 | 1 | `000F` / `0000` | 242 | 0 |

  The other masks seen are `00010093` (PlaySound) and `00000013` (the volume and pitch update). No key-on
  restarted a voice that was still playing.

## The measured envelope of `000F` / `0000`

- **Source:** OpenPete's `tests/unit/data/spu-envelope/reference.env` (commit `8bc1e67`, MIT). Its
  `tools/spu_envelope_probe` program and `tools/spu_envelope_measure.py` script produced it: voice 0's ENVX at every
  44.1 kHz boundary, over 68 cases.
- **The reference is an emulator, not a console.** OpenPete's oracle is DuckStation with the retail SCPH1001 BIOS,
  which OpenPete treats as its proxy for hardware (`docs/src/developer/duckstation-oracle.md`). So these
  measurements are DuckStation's.
- **Spyro's own words in the measured cases:**
  - Attack and decay are case `attack_lin_s00_st0`, ADSR1 `000F`.
  - Release is case `release_lin_s00`, a linear release with shift 0.
  - The decay with sustain level 15 into a sustain that falls is case `sustain_lin_dec_s00_st3_slf`.
  - Spyro's own sustain, ADSR2 `0000`, has no case.
- **Checking a generator against the data:** a scratch driver (not committed) ran Encore's
  `packs/ps1/runtime/spu/ps1_spu_env.c` (Encore `933d6f8`) through every case. It used the stepping the data's
  header describes: register stores take effect at once; a key-on or key-off is latched; at each boundary the
  envelope ticks, then a latched key-off applies, then a latched key-on.
  - **Encore as it is:** 29 of 68 cases match.
  - **With one change:** a decay always takes its step before comparing the level with its target. Encore's
    generator skips the decay when the attack's end already meets the sustain level, as it does with level 15.
    With that change, 62 of 68 cases match, including every case above and every attack, decay, sustain, release,
    key-off and key-on-during-release case that Spyro's words touch.
  - **The 6 cases still apart:** two exponential attacks above 6000h, one ADSR1 write during a decay and three
    volume sweeps. Spyro uses none of these.
- **Spyro's envelope:** that changed generator, run on `000F` / `0000`, gives the following ENVX at the boundaries
  after the key-on store (boundary 1 first):

  `0, 14336, 28672, 32767, 16383, 30719, 32767, 32767, ...`

  After a key-off store it gives `32767, 16383, 0`.
- **How much of that is measured:**
  - Measured: the first five values, including the dip to 16383 (the decay's one step from 0x7FFF, then sustain).
    So is the release: one more boundary at the sustain level, then 16383, then 0.
  - Derived: the climb back from 16383 (30719, then 32767). It uses the same linear-increase rule at shift 0 and
    step 0 as the measured attack.
  - Not run: PCSX-Redux, which could have filled that gap. It isn't installed on this machine, and fetching it is a
    download.

## Against our gate

| | Measured reference (DuckStation) | Our gate |
|---|---|---|
| After key-on | 0, 0.44, 0.87, 1.0, **0.50**, 0.94, then 1.0 (6 samples, 136 µs) | 1.0 from the first sample |
| After key-off | 1.0, 0.50, then 0 (2 samples, 45 µs) | 0 at once |
| Sample end (end flag, no repeat) | 0 at once | 0 at once |

- **Where they differ:** only in the first 6 samples of a sound and the 2 after its key-off. The 50% dip at sample 4
  is new. Neither the `libspu.c` comment nor Encore's README ("full level within a few samples") has it.
- **Game logic:** unchanged. The game reads a voice's status in two places, `SoundsUpdate` (`spu.c:348`) and
  `KillOrphans` (`spu.c:751`).
  - Over the three runs, 24 of 260,373 status reads came in the same vblank as that voice's key-on or key-off,
    before any sample was mixed on the host. All came from those two functions.
  - **After a key-on**, the measured ENVX is 0 for one boundary, so the status could read `SPU_ON_ENV_OFF` (3)
    where ours reads `SPU_ON` (1). `SoundsUpdate` treats both alike for a sound that is starting: it sets flag 0x2.
    `KillOrphans` skips any voice with flag 0x1. A sound already marked as playing reads 3 only if less than one
    sample (23 µs) has passed since its key-on. That would take two game frames in under 23 µs.
  - **After a key-off**, the status is `SPU_OFF` (0) here and `SPU_OFF_ENV_ON` (2) on the reference during the
    2-sample release. The game tests only for 1 and 3.
- **Audio:** inaudible.
  - **The A/B:** a scratch patch (`$RUNS/vita/issue-338-1/ab-s338-env.patch`, not committed) puts the measured
    envelope into the host's reference mixer, behind `SPYRO_S338_ENV=1`. Each key-on plays the onset above. Each
    key-off of a playing voice plays the 2-sample release, from a copy of the voice taken at the key-off, so the next
    frame's PlaySound can't move its loop address.
  - **The runs:** the attract demos and route A, both ways, each with its own memory card (`logs/s338/ab{0,1}-*`,
    gitignored).
  - **The gate's run is unchanged:** with the switch off, the WAVs are byte-identical to the build without the patch.
    Game logic is also unchanged: the traces are identical both ways.

| Run (WAV, 44.1 kHz stereo) | Length | Frames that differ | Runs of them | Peak difference | RMS of the mix | RMS of the difference | Ratio |
|---|---|---|---|---|---|---|---|
| Attract demos | 200.0 s | 48 (0.001%) | 24, 3 frames at most | 3,511 | 4,304 | 1.44 | 69.5 dB |
| Route A | 216.7 s | 14 | 7, 2 frames at most | 390 | 2,979 | 0.19 | 84.1 dB |

  - **Why so few:** of 442 and 242 key-ons, only 24 and 7 changed a sample. Most of Spyro's sounds start from
    silent ADPCM, so scaling their first 6 samples changes nothing. Few key-offs stop a voice that is still playing
    (28 and 9). Every difference is a click of 2 or 3 samples, under 70 µs.

**Decision:** no voice is wrong. Spyro keys every voice with ADSR `000F` / `0000`, and against the measured
reference that is a gate except for 6 samples at the start and 2 at the end. The gate stays, with no switch and no
envelope model. The one-sample dip and the release tail are documented here instead. Recheck if a measurement from a
real console disagrees with DuckStation's.

## Not ADSR, found on the way: a key-on and key-off in one `SpuUpdate`

`SpuUpdate` (`spu.c:769-780`) writes the frame's key-ons, then its key-offs.

- **How often:** in the attract demos, three times (vblanks 8709, 9051 and 10149, voice 0) the same voice was in
  both. None did this in the tour or route A.
- **Ours:** the voice is off.
- **The reference:** OpenPete's case `koff_with_kon` stores a key-on and a key-off in one sample, and the voice plays,
  because the key-off is applied before the key-on at the boundary. The two `SpuSetKey` calls are likely within one
  768-cycle sample.
- **So:** if the console does what DuckStation does, those three sounds play there and not here. Whether it does is
  open: there is no measurement from a console.
