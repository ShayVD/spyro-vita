/* A voice keyed on and off in one SpuUpdate stays silent (issue #344).
 * Spyro's SpuUpdate (third_party/spyro-1/src/spu.c) calls SpuSetKey(SPU_ON)
 * and then SpuSetKey(SPU_OFF) when a sound starts and stops in one game
 * frame; the attract demos do it three times on voice 0 or 1. libspu.c
 * applies the key-off last, so the voice is silent from the next mix and
 * reports SPU_OFF. PCSX-Redux does the same in its own timing, where the
 * key-off lands one sample after the key-on; it keeps the voice playing
 * only when both land in one sample (runtime/autopilot/runs/vita/issue-344-1).
 * The checks: key on, then off -> silent and SPU_OFF; key on alone (the
 * control: the voice can be heard) -> sound and SPU_ON; key off, then on ->
 * sound and SPU_ON. */
#include "psx_cd.h"
#include "psx_spu.h"
#include "psx_xa.h"

#include <libspu.h>

#include <stdio.h>
#include <string.h>

/* What xa.c and libspu.c need from libcd.c and cdnative.c (off here). */
static PsxCdStream s_stream = {0, 0, 0, 0, 0, 0, {0x80, 0, 0x80, 0}};
const PsxCdStream *psx_cd_stream(void) { return &s_stream; }
int psx_cd_read_raw(int lba, unsigned char raw[PSX_CD_RAW_SECTOR]) {
  (void)lba;
  memset(raw, 0, PSX_CD_RAW_SECTOR);
  return -1;
}
int g_psx_cd_native;
int psx_cdn_xa_accept(int lba, unsigned char *raw, const struct PsxXaPcm **pcm) {
  (void)lba, (void)raw, (void)pcm;
  return 0;
}
void psx_audio_out(const short *pcm, int frames) {
  (void)pcm;
  (void)frames;
}

#define SAMPLE_AT 0x1010u
#define BLOCKS 64

/* A looping sample: shift 0, filter 0, every nibble 7; the last block has
 * the end and repeat flags, the first the loop start. */
static void load_sample(void) {
  static unsigned char buf[BLOCKS * 16];
  int b;
  for (b = 0; b < BLOCKS; b++) {
    unsigned char *p = buf + b * 16;
    p[0] = 0x00;
    p[1] = (unsigned char)(b == 0 ? 4 : b == BLOCKS - 1 ? 3 : 0);
    memset(p + 2, 0x77, 14);
  }
  SpuSetTransferStartAddr(SAMPLE_AT);
  SpuWrite(buf, sizeof buf);
}

static void setup_voice0(void) {
  SpuVoiceAttr a;
  memset(&a, 0, sizeof a);
  a.voice = SPU_0CH;
  a.mask = SPU_VOICE_VOLL | SPU_VOICE_VOLR | SPU_VOICE_PITCH | SPU_VOICE_WDSA | SPU_VOICE_LSAX;
  a.volume.left = 0x3FFF;
  a.volume.right = 0x3FFF;
  a.pitch = 0x1000;
  a.addr = SAMPLE_AT;
  a.loop_addr = SAMPLE_AT;
  SpuSetVoiceAttr(&a);
}

/* Peak of one vblank's mix. */
static int mix_peak(void) {
  static short out[PSX_SPU_VBLANK_SAMPLES_MAX * 2];
  PsxSpuMixRegs reg;
  int i, peak = 0;
  memset(&reg, 0, sizeof reg);
  reg.mvol_l = reg.mvol_r = 0x3FFF;
  psx_spu_mix(g_psx_spu.voice, &reg, out);
  for (i = 0; i < g_psx_spu_vblank_samples * 2; i++) {
    int s = out[i] < 0 ? -out[i] : out[i];
    if (s > peak)
      peak = s;
  }
  return peak;
}

static int fails;

static void check(const char *what, int first, int second, int want_sound, int want_status) {
  int peak, status;
  SpuInit();
  load_sample();
  setup_voice0();
  if (first >= 0)
    SpuSetKey(first, SPU_0CH);
  if (second >= 0)
    SpuSetKey(second, SPU_0CH);
  status = SpuGetKeyStatus(SPU_0CH);
  peak = mix_peak();
  if ((peak != 0) != want_sound || status != want_status) {
    printf("FAIL %s: peak %d, status %d (want %s, status %d)\n", what, peak, status,
           want_sound ? "sound" : "silence", want_status);
    fails++;
  } else
    printf("ok %s: peak %d, status %d\n", what, peak, status);
}

int main(void) {
  check("key on, then off in one update", SPU_ON, SPU_OFF, 0, SPU_OFF);
  check("key on alone (control)", SPU_ON, -1, 1, SPU_ON);
  check("key off, then on in one update", SPU_OFF, SPU_ON, 1, SPU_ON);
  return fails != 0;
}
