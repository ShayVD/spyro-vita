/* Vita audio (#285, #313, #251 step 4). The software SPU mix (libspu.c, or
 * the native mix with mixer=3 and 4, D84; on the mixer thread, mixer.c)
 * makes 735 frames of 44.1 kHz s16 stereo each vblank and hands them to
 * psx_audio_out. With wav=1 they go to ux0:data/spyro/audio.wav first, in
 * the linux32 host's --wav format, so the two compare byte for byte.
 *
 * Then to Encore's audio interface, enc_audio_push, opened with paced = 1
 * (gap G18, D298): the game's vblanks follow the display's 59.94 Hz while
 * the port plays 44,100 frames a second, so a ring that only passes frames
 * on runs dry about 45 s after the last load, whatever its size. Encore's
 * Vita backend (enc_vita.c) runs its ring at the held level (rate_control 1,
 * D88) and feeds it to sceAudioOut's BGM port in 512-frame grains from its
 * own output thread, playing the ring within 0.5% of rate and holding its
 * low point; only what the port plays is resampled. latency_ms 0 is the
 * backend's ~87 ms, which enc_audio_ring_paced_config makes exactly D88's
 * settings at 44,100 (psx_audio_ring.h; checked at the open). The push
 * never waits: one that doesn't fit (the consumer stopped) is dropped, and
 * the backend counts it (enc_audio_stats). Before #313 this file ran the
 * ring and Encore's vpk_audio_out itself (D288); before #285, mixer=0-2
 * went to an SDL2 audio queue.
 *
 * Dropping queued audio (the PC's gap G9) needs no interface call of its
 * own: a stall that leaves more than PSX_AUDIO_RING_MAX frames queued (the
 * game catching up) drops the oldest back to PSX_AUDIO_RING_PRIME in the
 * consumer, the backend drops what is queued at SUSPEND and RESUME, and a
 * loaded save state drops everything queued by closing and reopening the
 * interface (vita_audio_clear: a reopen clears the ring and keeps the port).
 * The PC, on a plain queue, can only drop the newest. */
#include "vita.h"
#include "psx_audio_ring.h" /* D88's level settings, the ones tests/audio simulates */
#include "psx_spu.h"
#include "encore/platform.h"
#include "encore/audio_ring.h"

#include <stdio.h>
#include <string.h>

const char *vita_data_dir(void); /* main.c: ux0:data/spyro through enc_path (#287) */

#define RATE 44100

/* The interface's open: s16 stereo at the mix's rate, paced by the vblank,
 * the backend's own latency (D88's levels at 44,100). */
static const EncAudioConfig s_audio_cfg = {.rate = RATE, .channels = 2, .latency_ms = 0, .paced = 1};
static int s_open;                /* enc_audio_open succeeded */
unsigned g_vita_audio_short;      /* grains the output thread padded with silence */

static FILE *s_wav;
static unsigned s_wav_frames;
unsigned g_vita_audio_dry, g_vita_audio_cleared; /* ring ran dry / dropped back (mixer line) */

static void put_le(uint8_t *p, uint32_t v, int n) {
  while (n--)
    *p++ = (uint8_t)v, v >>= 8;
}

static void wav_header(FILE *f, unsigned frames) {
  uint8_t h[44];
  memcpy(h, "RIFF", 4);
  put_le(h + 4, 36 + frames * 4, 4);
  memcpy(h + 8, "WAVEfmt ", 8);
  put_le(h + 16, 16, 4);
  put_le(h + 20, 1, 2); /* PCM */
  put_le(h + 22, 2, 2); /* stereo */
  put_le(h + 24, RATE, 4);
  put_le(h + 28, RATE * 4, 4);
  put_le(h + 32, 4, 2);
  put_le(h + 34, 16, 2);
  memcpy(h + 36, "data", 4);
  put_le(h + 40, frames * 4, 4);
  fseek(f, 0, SEEK_SET);
  fwrite(h, 1, 44, f);
  fseek(f, 0, SEEK_END);
}

void vita_audio_close(void) {
  vita_mixer_drain();
  if (s_wav) {
    wav_header(s_wav, s_wav_frames);
    fclose(s_wav);
    s_wav = NULL;
    vita_log("audio: %u frames in audio.wav", s_wav_frames);
  }
}

/* The backend's counts (enc_audio_stats) since the last call into the mixer
 * line's (dry: ran out; cut: dropped back to its level; short: grains with
 * silence), and its own line. Read without a lock from the output thread's
 * counts: only approximate within a window. */
static EncAudioStats s_rep;

void vita_audio_report(int vblank) {
  EncAudioStats st;
  unsigned n;
  if (!s_open || enc_audio_stats(&st) != ENC_OK)
    return;
  n = st.grains - s_rep.grains;
  g_vita_audio_dry = st.underruns - s_rep.underruns;
  g_vita_audio_cleared = st.trims - s_rep.trims;
  g_vita_audio_short = st.silent - s_rep.silent;
  vita_log("audio %d: ring level %u frames on average (low point %d), playing %+d ppm, clocks "
           "%+d ppm; %u frames dropped back to the level; %u of %u grains with silence; "
           "%u pushes didn't fit (%u frames) (D88, enc_audio_stats)",
           vblank, n ? (unsigned)((st.level_sum - s_rep.level_sum) / n) : 0, st.low, st.play_ppm,
           st.clock_ppm, st.trimmed - s_rep.trimmed, g_vita_audio_short, n,
           st.refused - s_rep.refused, st.refused_frames - s_rep.refused_frames);
  s_rep = st;
}

static void out_init(void) {
  EncAudioRingConfig c;
  int r = enc_audio_open(&s_audio_cfg);
  if (r != ENC_OK) {
    vita_log("audio: enc_audio_open failed: %s; no sound", enc_error_name(r));
    return;
  }
  s_open = 1;
  enc_audio_ring_paced_config(&c, RATE, s_audio_cfg.latency_ms); /* what the backend runs */
  vita_log("audio: Encore's enc_audio_open, paced: sceAudioOut BGM port, %d Hz, 2 channels, 512 "
           "frames a grain, from the backend's output thread (mixer=%d, D84); its ring held at a "
           "low point of %u frames, %u after running out, %u at most (D88, #313)",
           RATE, g_vita_opts.mixer, c.low, c.prime, c.max);
  if (c.frames != PSX_AUDIO_RING_FRAMES || c.rate_control != 1 || c.low != PSX_AUDIO_RING_LOW ||
      c.prime != PSX_AUDIO_RING_PRIME || c.max != PSX_AUDIO_RING_MAX ||
      c.window != PSX_AUDIO_RING_WINDOW || c.rise != PSX_AUDIO_RING_RISE)
    vita_log("audio: the backend's held level differs from D88's (psx_audio_ring.h: %d, %d, %d)",
             PSX_AUDIO_RING_LOW, PSX_AUDIO_RING_PRIME, PSX_AUDIO_RING_MAX);
}

/* The output thread is the backend's now, and the interface doesn't name
 * it: mixer.c's CPU line says "no audio out thread". */
int vita_audio_out_thread(void) { return 0; }

void vita_audio_init(void) {
  vita_mixer_init();
  if (g_vita_opts.wav) {
    char path[160];
    snprintf(path, sizeof path, "%s/audio.wav", vita_data_dir()); /* the data folder's top (G20) */
    s_wav = fopen(path, "wb");
    if (s_wav)
      wav_header(s_wav, 0);
    else
      vita_log("audio: cannot write audio.wav");
  }
  out_init();
}

/* A save state was loaded (D51): what is queued is from before it. The
 * reopen clears the backend's ring (enc_audio_ring_clear, as before #313)
 * and keeps its port and thread; the mixer is drained (savestate_vita.c),
 * so no push runs meanwhile. */
void vita_audio_clear(void) {
  if (s_open) {
    enc_audio_close();
    if (enc_audio_open(&s_audio_cfg) != ENC_OK) {
      s_open = 0;
      vita_log("audio: enc_audio_open again after a load failed; no sound");
    }
  }
}

/* The mixer's thread (the game thread with mixer=0): never waits. */
void psx_audio_out(const short *pcm, int frames) {
  if (s_wav) {
    fwrite(pcm, 4, (size_t)frames, s_wav);
    s_wav_frames += (unsigned)frames;
  }
  if (s_open && frames > 0)
    enc_audio_push(pcm, frames); /* a push that doesn't fit is the backend's to count */
}
