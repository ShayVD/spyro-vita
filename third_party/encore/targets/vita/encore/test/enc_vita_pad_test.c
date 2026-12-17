/* enc_vita_pad.h against a fake sceCtrl (gap G17, spyro-vita #308): which port is read (1, then 0, else nothing),
 * a handheld's shoulders through Positive2 (L1 / R1, never L2 / R2), a PS TV DualShock's L2 / R2 / L3 / R3 and its
 * analog triggers, a digital-only trigger at 255, every button to exactly one EncPad bit, and the sticks.
 * Built and run by targets/vita/runtime/test/run_host_tests.sh, with two mutants that must fail:
 * ENC_VITA_PAD_MUTANT=1 (Positive's map over Positive2: L2 / R2 reported as L1 / R1) and =2 (port 0 first). */
#include <stdio.h>
#include <string.h>

#include "../enc_vita_pad.h"

static int fails;
#define CHECK(c) do { if (!(c)) { printf("enc_vita_pad_test: FAIL line %d: %s\n", __LINE__, #c); fails++; } } while (0)

static int ok[2], calls[2]; /* per port: answers, and how often asked */
static SceCtrlData data[2];
int sceCtrlPeekBufferPositive2(int port, SceCtrlData *pad_data, int count) {
  if (port < 0 || port > 1 || count != 1) return -1;
  calls[port]++;
  if (!ok[port]) return (int)0x80340001; /* SCE_CTRL_ERROR_INVALID_ARG */
  *pad_data = data[port];
  return 1;
}

static void reset(int ok0, int ok1) {
  memset(data, 0, sizeof data), memset(calls, 0, sizeof calls);
  ok[0] = ok0, ok[1] = ok1;
  data[0].lx = data[0].ly = data[0].rx = data[0].ry = 128;
  data[1].lx = data[1].ly = data[1].rx = data[1].ry = 128;
}

static EncPad read_pad(void) {
  SceCtrlData c;
  EncPad p;
  memset(&c, 0xa5, sizeof c); /* what a failed read leaves must not show */
  enc_vita_pad_sample(&c);
  enc_vita_pad_map(&c, &p);
  return p;
}

int main(void) {
  static const struct { unsigned sce, enc; } every[] = {
      {SCE_CTRL_UP, ENC_BTN_UP},       {SCE_CTRL_DOWN, ENC_BTN_DOWN},     {SCE_CTRL_LEFT, ENC_BTN_LEFT},
      {SCE_CTRL_RIGHT, ENC_BTN_RIGHT}, {SCE_CTRL_CROSS, ENC_BTN_SOUTH},   {SCE_CTRL_CIRCLE, ENC_BTN_EAST},
      {SCE_CTRL_SQUARE, ENC_BTN_WEST}, {SCE_CTRL_TRIANGLE, ENC_BTN_NORTH}, {SCE_CTRL_L1, ENC_BTN_L1},
      {SCE_CTRL_R1, ENC_BTN_R1},       {SCE_CTRL_L2, ENC_BTN_L2},         {SCE_CTRL_R2, ENC_BTN_R2},
      {SCE_CTRL_L3, ENC_BTN_L3},       {SCE_CTRL_R3, ENC_BTN_R3},         {SCE_CTRL_START, ENC_BTN_START},
      {SCE_CTRL_SELECT, ENC_BTN_SELECT}};
  EncPad p;
  unsigned i;

  /* a handheld: port 1 answers nothing, port 0 is the console; Positive2 gives its L / R as L1 / R1 */
  reset(1, 0);
  data[0].buttons = SCE_CTRL_L1 | SCE_CTRL_R1 | SCE_CTRL_CROSS;
  p = read_pad();
  CHECK(calls[1] == 1 && calls[0] == 1);
  CHECK(p.buttons == (ENC_BTN_L1 | ENC_BTN_R1 | ENC_BTN_SOUTH));
  CHECK(p.l2 == 0 && p.r2 == 0 && p.connected == 1);

  /* a PS TV: port 1 is the DualShock, port 0 (the same pad there) is not asked. L2 / R2 are not L1 / R1. */
  reset(1, 1);
  data[0].buttons = SCE_CTRL_START; /* must not show */
  data[1].buttons = SCE_CTRL_L2 | SCE_CTRL_R2 | SCE_CTRL_L3 | SCE_CTRL_R3;
  data[1].lt = 200, data[1].rt = 17;
  p = read_pad();
  CHECK(calls[1] == 1 && calls[0] == 0);
  CHECK(p.buttons == (ENC_BTN_L2 | ENC_BTN_R2 | ENC_BTN_L3 | ENC_BTN_R3));
  CHECK(!(p.buttons & (ENC_BTN_L1 | ENC_BTN_R1)));
  CHECK(p.l2 == 200 && p.r2 == 17);

  /* L1 and L2 together are both reported, each once */
  reset(1, 1);
  data[1].buttons = SCE_CTRL_L1 | SCE_CTRL_L2;
  data[1].lt = 255;
  p = read_pad();
  CHECK(p.buttons == (ENC_BTN_L1 | ENC_BTN_L2) && p.l2 == 255 && p.r2 == 0);

  /* a trigger whose pad gives no analog value: 255 while pressed; an analog value without the button stays */
  reset(1, 1);
  data[1].buttons = SCE_CTRL_R2;
  data[1].lt = 40;
  p = read_pad();
  CHECK(p.buttons == ENC_BTN_R2 && p.r2 == 255 && p.l2 == 40);

  /* neither port answers: nothing pressed (the sample is zeroed, as the Positive read's failure was) */
  reset(0, 0);
  p = read_pad();
  CHECK(calls[1] == 1 && calls[0] == 1);
  CHECK(p.buttons == 0 && p.l2 == 0 && p.r2 == 0 && p.connected == 1);

  /* every button to exactly its own bit; the PS button and the rest of the word to nothing */
  for (i = 0; i < sizeof every / sizeof every[0]; i++) {
    reset(1, 0);
    data[0].buttons = every[i].sce;
    p = read_pad();
    if (p.buttons != every[i].enc) printf("enc_vita_pad_test: sce 0x%05x -> 0x%05x, want 0x%05x\n", every[i].sce,
                                          (unsigned)p.buttons, every[i].enc);
    CHECK(p.buttons == every[i].enc);
  }
  reset(1, 0);
  data[0].buttons = SCE_CTRL_PSBUTTON | 0x40000000u;
  CHECK(read_pad().buttons == 0);

  /* the sticks, (byte - 128) * 256, +y down as sceCtrl gives it */
  reset(1, 0);
  data[0].lx = 0, data[0].ly = 255, data[0].rx = 128, data[0].ry = 129;
  p = read_pad();
  CHECK(p.lx == -32768 && p.ly == 32512 && p.rx == 0 && p.ry == 256);

  if (fails) {
    printf("enc_vita_pad_test: %d failed\n", fails);
    return 1;
  }
  printf("enc_vita_pad_test: ok\n");
  return 0;
}
