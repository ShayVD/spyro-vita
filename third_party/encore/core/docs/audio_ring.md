# audio_ring

The ring between a sound mixer and the sound device's output thread: s16 stereo frames, one producer, one
consumer, no locks. Portable C (`core/include/encore/audio_ring.h`, `core/src/enc_audio_ring.c`); the Vita's
output thread that plays it is `targets/vita/runtime/audioout`.

One producer thread (the mixer), one consumer (the output thread), no locks. Two ways to play it, set by
`EncAudioRingConfig.rate_control`:

- **0, plain.** The consumer takes what is there, up to a grain, and pads the rest with silence (counted in
  `underruns`). For a mixer that is paced by the output: it mixes while `enc_audio_ring_level` is below its lead
  and waits otherwise, so its samples come at the device's own rate. kh1-decomp works this way (its IOP sound
  driver ticks and mixes 64 ms ahead of a 48 kHz port).
- **1, held level.** For a producer paced by another clock: a game that pushes a vblank's samples each vblank runs
  on the display's 59.94 Hz, while the port plays 44,100 or 48,000 frames a second by its own clock. A ring that only
  passes frames on runs dry by about 1 ms a second whatever its size. So the consumer plays at a rate within 0.5% of
  1, linearly interpolated, set by a slow controller that holds the ring's low point at `low` frames. When the ring
  runs out (a load stops the game) it plays silence until it holds `prime` again and drops what is above that;
  above `max` it drops back to `prime`. spyro-vita works this way, with `{16384, 1, 2304, 3840, 6615, 16384,
  2.0f}` at 44.1 kHz and 735 frames a vblank.

`enc_audio_ring_paced_config(&cfg, rate, latency_ms)` fills a held-level config from the port's rate and what to keep
queued: spyro-vita's prime (3840 frames at 44.1 kHz, ~87 ms, scaled to the rate) at `latency_ms` 0 or anything below
it, more above it up to 7132 frames; low and max stay at spyro-vita's 3/5 and 441/256 of prime. At 44.1 kHz and 0 it
is spyro-vita's configuration exactly. Below ~75 ms the model runs dry (its low point no longer covers a 512-frame
pull and the late vblanks), so less is not offered. The Vita backend uses it for `enc_audio_open` with
`EncAudioConfig.paced` 1 (and a plain 8192-frame ring otherwise), and `enc_audio_stats` returns the ring's counts.

`enc_audio_ring_clear` drops what was pushed so far (a save state was loaded). The buffer is inside the struct
(`ENC_AUDIO_RING_MAX_FRAMES` frames, 64 KiB); `cfg.frames` may use less of it.

**From:** spyro-vita `src/platform/common/psx_audio_ring.h` / `audio_ring.c` (the held level, decisions D88) and
`src/platform/vita/audio.c` @ `987363e`; kh1-decomp `host/vita/audio.c` @ `85befa4a` (the plain ring, the volume). The
held level's constants became the config; the code is otherwise spyro-vita's, and its simulation gives the same
numbers.

**Test:** `core/test/audio_ring_test.c` is spyro-vita's model of the Vita's clocks (59.94, 60 and 60.1 Hz, loads)
for the held level, plus the plain ring's cases (`core/test/run_tests.sh`). It also runs the paced configs
(`enc_audio_ring_paced_config` at 44.1 and 48 kHz, the default, 100 ms and 120 ms with loads, 59.94 and 60.1 Hz) for 10
simulated minutes with no underrun and no refused push, and shows the backend's unpaced 8192-frame ring running dry
under the same vblank-paced producer.
