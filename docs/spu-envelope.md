# Spyro's SPU envelopes against measured envelopes (issue #338)

Work in progress. Our software SPU (`src/platform/common/libspu.c`) plays every voice as a gate: full level
(`envx` 0x7FFF) from key-on until key-off or the sample's end. This file checks that against the envelope
levels OpenPete measured, voice by voice, over the level tour.

## The ADSR Spyro sets

- **Statically:** one store. `spu.c:39-58` (the decomp) sets all 24 voices once at init: `a_mode` LINEARIncN,
  `s_mode` LINEARIncN, `r_mode` LINEARDecN, ar dr sr rr 0, sl 15. No other code in the decomp, the overlays or
  `src/game` writes an ADSR field. PlaySound (`spu.c:146`) and the volume update (`spu.c:480`) leave the ADSR
  fields out of their masks.
- **Register words:** PsyQ 4.0's `SpuSetVoiceAttr` (`asm/psyq.s` `func_8005CFEC`) encodes them as ADSR1 `000F`,
  ADSR2 `0000`.
- **Over the runs (host, instrumented build, not committed):**

| Run | vblanks | `SpuSetVoiceAttr` calls | with ADSR fields | ADSR words | key-ons | key-ons with other words |
|---|---|---|---|---|---|---|
| Whole-game tour | 100,000 | 29,794 | 1 (mask FF13, all 24 voices) | 000F / 0000 | 416 | 0 |
| Attract demos | 12,000 | 5,532 | 1 | 000F / 0000 | 442 | 0 |
| Route A | 13,000 | 4,946 | 1 | 000F / 0000 | 242 | 0 |

## The measured envelope of 000F / 0000

OpenPete's `tests/unit/data/spu-envelope/reference.env` (commit `8bc1e67`) measured voice 0's ENVX at every
44.1 kHz boundary on its reference, DuckStation with the retail SCPH1001 BIOS. It is an emulator, not a console:
OpenPete calls it its proxy for hardware (`docs/src/developer/duckstation-oracle.md`).

Its cases `attack_lin_s00_st0` (ADSR1 000F) and `release_lin_s00` (release linear, shift 0) cover Spyro's attack,
decay and release exactly. Spyro's sustain (ADSR2 0000: linear increase, shift 0, step 0) has no case of its own.

Still to write: the envelope those cases give for Spyro's words, the comparison with the gate, the audio
difference on the host, and the answer.
