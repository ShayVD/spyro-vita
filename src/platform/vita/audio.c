/* Vita audio (#285, #251 step 4). The software SPU mix (libspu.c, or the
 * native mix with mixer=3 and 4, D84; on the mixer thread, mixer.c) makes
 * 735 frames of 44.1 kHz s16 stereo each vblank and hands them to
 * psx_audio_out. With wav=1 they go to ux0:data/spyro/audio.wav first, in
 * the linux32 host's --wav format, so the two compare byte for byte.
 *
 * Then into Encore's sound ring (encore/audio_ring.h) in its held-level mode
 * (rate_control 1, D88), whatever the mixer: the game's vblanks follow the
 * display's 59.94 Hz while the port plays 44,100 frames a second, so a ring
 * that only passes frames on runs dry about 45 s after the last load,
 * whatever its size. The consumer, Encore's output thread (vpk_audio_out,
 * D107) on core 1, ahead of the mixer, pulls 512-frame grains for
 * sceAudioOut's BGM port and plays the ring within 0.5% of rate, holding its
 * low point at PSX_AUDIO_RING_LOW frames; only what the port plays is
 * resampled. The push never waits: one that doesn't fit (the consumer
 * stopped) is counted and dropped. Before #285, mixer=0-2 went to an SDL2
 * audio queue instead (a plain queue, cleared past ~150 ms).
 *
 * Not through enc_audio_* (gap G18): Encore's Vita backend (enc_vita.c)
 * puts enc_audio_push into a plain ring of its own (rate_control 0), the
 * kb's anti-pattern for a mixer paced by the vblank, and the interface has
 * no way to ask for the held level or to read the ring's counts. The
 * smallest addition: EncAudioConfig.paced (1: the producer is paced by the
 * vblank, so the backend runs its ring at the held level; low, prime and max
 * from latency_ms) and enc_audio_stats() for the counts below. Until then
 * the ring and the port are Encore's modules, called directly.
 *
 * Dropping queued audio (the PC's gap G9) needs no interface call here: a
 * stall that leaves more than PSX_AUDIO_RING_MAX frames queued (the game
 * catching up) drops the oldest back to PSX_AUDIO_RING_PRIME in the consumer,
 * and a loaded save state drops everything queued (vita_audio_clear). The
 * PC, on enc_audio_*, can only drop the newest. */
#include "vita.h"
#include "psx_audio_ring.h" /* the level settings tests/audio simulates */
#include "psx_spu.h"
#include "encore/audio_ring.h"
#include "../../../third_party/encore/targets/vita/runtime/audioout/vpk_audio_out.h"

#include <psp2/audioout.h>
#include <psp2/kernel/cpu.h>
#include <psp2/kernel/threadmgr.h>
#include <stdio.h>
#include <string.h>

const char *vita_data_dir(void); /* main.c: ux0:data/spyro through enc_path (#287) */

#define RATE 44100
#define GRAIN 512                 /* frames per sceAudioOutOutput: 11.6 ms */
#define OUT_PRIORITY 0x68         /* ahead of the mixer (0x70): it only copies and waits */

/* Held level (rate_control 1) at spyro's settings (D88). */
static const EncAudioRingConfig s_ring_cfg = {PSX_AUDIO_RING_FRAMES, 1,
                                              PSX_AUDIO_RING_LOW,    PSX_AUDIO_RING_PRIME,
                                              PSX_AUDIO_RING_MAX,    PSX_AUDIO_RING_WINDOW,
                                              PSX_AUDIO_RING_RISE};
static EncAudioRing s_ring;       /* pushed by the mixer, pulled by the output thread */
static int s_port = -1;
static SceUID s_out_thread;
static VpkAudioOut s_out;         /* the port and the output thread: a grain pulled, then played */
unsigned g_vita_audio_short;      /* grains the output thread padded with silence */

static FILE *s_wav;
static unsigned s_wav_frames;
unsigned g_vita_audio_dry, g_vita_audio_cleared; /* ring ran dry / dropped back (mixer line) */
static unsigned s_lost, s_lost_frames; /* the producer's: pushes that didn't fit, dropped */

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

/* The ring's counts since the last call into the mixer line's (dry: ran
 * out; cut: dropped back to its level; short: grains with silence), and its
 * own line. The output thread's counts, read here without a lock: only
 * approximate within a window. */
static unsigned s_rep_underruns, s_rep_trims, s_rep_trimmed, s_rep_silent, s_rep_grains;
static unsigned s_rep_lost, s_rep_lost_frames;
static unsigned long long s_rep_level;

void vita_audio_report(int vblank) {
  const EncAudioRing *r = &s_ring;
  unsigned underruns = r->underruns, trims = r->trims, trimmed = r->trimmed, silent = r->silent,
           grains = r->grains, lost = s_lost, lost_frames = s_lost_frames;
  unsigned long long level = r->level_sum;
  unsigned n = grains - s_rep_grains;
  if (s_port < 0)
    return;
  g_vita_audio_dry = underruns - s_rep_underruns;
  g_vita_audio_cleared = trims - s_rep_trims;
  g_vita_audio_short = silent - s_rep_silent;
  vita_log("audio %d: ring level %u frames on average (low point %d), playing %+d ppm, clocks "
           "%+d ppm; %u frames dropped back to the level; %u of %u grains with silence; "
           "%u pushes didn't fit (%u frames) (D88)",
           vblank, n ? (unsigned)((level - s_rep_level) / n) : 0, (int)r->low,
           (int)(r->rate * 1e6f), enc_audio_ring_ppm(r), trimmed - s_rep_trimmed,
           g_vita_audio_short, n, lost - s_rep_lost, lost_frames - s_rep_lost_frames);
  s_rep_underruns = underruns;
  s_rep_trims = trims;
  s_rep_trimmed = trimmed;
  s_rep_silent = silent;
  s_rep_grains = grains;
  s_rep_level = level;
  s_rep_lost = lost;
  s_rep_lost_frames = lost_frames;
}

static void out_init(void) {
  static const VpkAudioOutConfig c = {SCE_AUDIO_OUT_PORT_TYPE_BGM, GRAIN, RATE, 100, "spyro_audio_out",
                                      OUT_PRIORITY, SCE_KERNEL_CPU_MASK_USER_1, 0x4000, NULL, NULL};
  SceUID th;
  s_port = vpk_audio_out_open(&s_out, &s_ring, &c); /* 100% of 0 dB */
  if (s_port < 0) {
    vita_log("audio: sceAudioOutOpenPort failed: %08x", (unsigned)s_port);
    return;
  }
  enc_audio_ring_init(&s_ring, &s_ring_cfg);
  th = vpk_audio_out_start(&s_out);
  if (th < 0) {
    vita_log("audio: no output thread (%08x)", (unsigned)th);
    vpk_audio_out_close(&s_out);
    s_port = -1;
    return;
  }
  s_out_thread = th;
  vita_log("audio: sceAudioOut BGM port, %d Hz, 2 channels, %d frames a grain; output thread on "
           "core 1, priority 0x%x (mixer=%d, D84); Encore's ring held at a low point of %d frames, "
           "%d after running out (D88, #285)",
           RATE, GRAIN, OUT_PRIORITY, g_vita_opts.mixer, PSX_AUDIO_RING_LOW, PSX_AUDIO_RING_PRIME);
}

SceUID vita_audio_out_thread(void) { return s_port >= 0 ? s_out_thread : 0; }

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

/* A save state was loaded (D51): what is queued is from before it. */
void vita_audio_clear(void) {
  if (s_port >= 0)
    enc_audio_ring_clear(&s_ring);
}

/* The mixer's thread (the game thread with mixer=0): never waits. */
void psx_audio_out(const short *pcm, int frames) {
  if (s_wav) {
    fwrite(pcm, 4, (size_t)frames, s_wav);
    s_wav_frames += (unsigned)frames;
  }
  if (s_port >= 0 && frames > 0 && enc_audio_ring_push(&s_ring, pcm, frames) != frames) {
    s_lost++;
    s_lost_frames += (unsigned)frames;
  }
}
