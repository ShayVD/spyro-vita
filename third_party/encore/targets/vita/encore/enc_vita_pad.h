/* The Vita's pad as an EncPad, for enc_vita.c (and its host test, targets/vita/encore/test/enc_vita_pad_test.c).
 *
 * Read the way SDL2's Vita joystick read it (SDL 2.32, src/joystick/vita/SDL_sysjoystick.c), which the ports that
 * left SDL2 for Encore were tuned on (gap G17, spyro-vita #308):
 *   - init sets both sampling modes, sceCtrlSetSamplingMode and sceCtrlSetSamplingModeExt, to ANALOG_WIDE;
 *   - the pad is sceCtrlPeekBufferPositive2 on port 1 (a PS TV's first pad; ports 0 and 1 are the same pad there),
 *     else on port 0 (a handheld); all zero when both fail;
 *   - Positive2's buttons are the extended set: a handheld's L and R shoulders come as SCE_CTRL_L1 / R1 (not as
 *     SCE_CTRL_LTRIGGER / RTRIGGER, which Positive2 leaves to a DualShock's L2 / R2), and L3 / R3 are a DualShock's
 *     stick clicks. Mapped as SDL's ext_button_map: L1 -> L1, R1 -> R1, L2 -> L2, R2 -> R2, L3 -> L3, R3 -> R3. The
 *     analog triggers are lt / rt (a DualShock's L2 / R2; 0 on a handheld).
 * A handheld reports no L2 / R2 / L3 / R3: a game takes those from the rear panel (vpk_touch_quarters) as before. */
#ifndef ENC_VITA_PAD_H
#define ENC_VITA_PAD_H

#include <psp2/ctrl.h>
#include <string.h>

#include "encore/platform.h"

/* Once a poll: the first pad's state into *c. */
static inline void enc_vita_pad_sample(SceCtrlData *c) {
#if ENC_VITA_PAD_MUTANT == 2 /* port 0 first: a PS TV's DualShock would never be asked */
  if (sceCtrlPeekBufferPositive2(0, c, 1) < 0 && sceCtrlPeekBufferPositive2(1, c, 1) < 0) memset(c, 0, sizeof *c);
#else
  if (sceCtrlPeekBufferPositive2(1, c, 1) < 0 && sceCtrlPeekBufferPositive2(0, c, 1) < 0) memset(c, 0, sizeof *c);
#endif
}

static inline int16_t enc_vita_stick(unsigned char v) { return (int16_t)(((int)v - 128) * 256); }

/* An analog trigger: the pad's value, else 255 while only the button says pressed (EncPad's rule) */
static inline uint8_t enc_vita_trigger(uint8_t v, int pressed) { return v ? v : pressed ? 255 : 0; }

/* A sample as an EncPad (pad 0, always connected: the handheld's own controls, or a PS TV's first pad) */
static inline void enc_vita_pad_map(const SceCtrlData *c, EncPad *pad) {
  static const struct { unsigned sce, enc; } map[] = {
      {SCE_CTRL_UP, ENC_BTN_UP},       {SCE_CTRL_DOWN, ENC_BTN_DOWN},       {SCE_CTRL_LEFT, ENC_BTN_LEFT},
      {SCE_CTRL_RIGHT, ENC_BTN_RIGHT}, {SCE_CTRL_CROSS, ENC_BTN_SOUTH},     {SCE_CTRL_CIRCLE, ENC_BTN_EAST},
      {SCE_CTRL_SQUARE, ENC_BTN_WEST}, {SCE_CTRL_TRIANGLE, ENC_BTN_NORTH},
#if ENC_VITA_PAD_MUTANT == 1 /* Positive's map read over Positive2: a DualShock's L2 / R2 as L1 / R1 */
      {SCE_CTRL_LTRIGGER, ENC_BTN_L1}, {SCE_CTRL_RTRIGGER, ENC_BTN_R1},
#else
      {SCE_CTRL_L1, ENC_BTN_L1},       {SCE_CTRL_R1, ENC_BTN_R1},           {SCE_CTRL_L2, ENC_BTN_L2},
      {SCE_CTRL_R2, ENC_BTN_R2},
#endif
      {SCE_CTRL_L3, ENC_BTN_L3},       {SCE_CTRL_R3, ENC_BTN_R3},           {SCE_CTRL_START, ENC_BTN_START},
      {SCE_CTRL_SELECT, ENC_BTN_SELECT}};
  unsigned i;
  memset(pad, 0, sizeof *pad);
  for (i = 0; i < sizeof map / sizeof map[0]; i++)
    if (c->buttons & map[i].sce) pad->buttons |= map[i].enc;
  pad->lx = enc_vita_stick(c->lx), pad->ly = enc_vita_stick(c->ly);
  pad->rx = enc_vita_stick(c->rx), pad->ry = enc_vita_stick(c->ry);
  pad->l2 = enc_vita_trigger(c->lt, (c->buttons & SCE_CTRL_L2) != 0);
  pad->r2 = enc_vita_trigger(c->rt, (c->buttons & SCE_CTRL_R2) != 0);
  pad->connected = 1;
}

#endif
