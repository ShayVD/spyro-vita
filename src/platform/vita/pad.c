/* Vita controls through Encore's platform interface (#284, #251 step 3):
 * enc_input_poll once a poll, enc_pad_read for the buttons and sticks,
 * enc_touch_read for both touch panels; made into a PS1 pad on port 1
 * (status 0, buttons active-low; the same buffer layout as
 * src/platform/linux32/pad.c). The Vita's buttons map one to one.
 * - analog=1 (default, decisions D46): a DualShock in analog mode (id 0x73)
 *   with both sticks' bytes; the game's own gamepad.c calibrates them, and
 *   Spyro walks, flies and looks with the left stick in any direction (the
 *   game turns a stick pushed past its threshold into the d-pad itself).
 * - analog=0: a digital pad (id 0x41); the left stick drives the d-pad (8
 *   directions), as before D46.
 * L2/R2 turn Spyro's camera (camera.c func_80035F58): a handheld Vita has
 * neither, so the right stick's X axis is L2 (left) / R2 (right), unless
 * free_camera=1 (D47: the game's camera reads the right stick itself, in
 * analog mode), and with reartouch=1 the rear touch pad's left / right half
 * too (D27). A PS TV's DualShock L2/R2/L3/R3 work as themselves (gap_ext).
 * A short tap in the middle of the front touch screen opens the options
 * menu, as SELECT+START does (touch_menu=1, the default; D46); so does
 * ENC_BTN_MENU, should the backend ever report it. The controls are rows of
 * the options menu (menu.c, CONTROLS).
 *
 * Until #284 this file read SDL2's game controller. Everything it saw then,
 * it sees now: sdl_axis keeps SDL2's stick response curve and the way its
 * axes start, so the game gets the same stick bytes and buttons as before
 * from the same sceCtrl data. */
#include "vita.h"
#include "../../game/port_controls.h"
#include "menu_opts.h"
#include "psx_pad.h"

#include "encore/platform.h"
#include "vpk_touch.h"

#include <psp2/ctrl.h>
#include <psp2/kernel/processmgr.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum {
  PSX_SELECT = 0x0001, PSX_L3 = 0x0002, PSX_R3 = 0x0004, PSX_START = 0x0008,
  PSX_UP = 0x0010, PSX_RIGHT = 0x0020, PSX_DOWN = 0x0040, PSX_LEFT = 0x0080,
  PSX_L2 = 0x0100, PSX_R2 = 0x0200, PSX_L1 = 0x0400, PSX_R1 = 0x0800,
  PSX_TRIANGLE = 0x1000, PSX_CIRCLE = 0x2000, PSX_CROSS = 0x4000, PSX_SQUARE = 0x8000,
};

/* EncPad's buttons (positions: SOUTH is Cross) as the PS1's. */
static const struct {
  uint32_t enc;
  uint16_t bit;
} k_map[] = {
    {ENC_BTN_SOUTH, PSX_CROSS},   {ENC_BTN_EAST, PSX_CIRCLE},   {ENC_BTN_WEST, PSX_SQUARE},
    {ENC_BTN_NORTH, PSX_TRIANGLE}, {ENC_BTN_SELECT, PSX_SELECT}, {ENC_BTN_START, PSX_START},
    {ENC_BTN_L1, PSX_L1},         {ENC_BTN_R1, PSX_R1},         {ENC_BTN_L3, PSX_L3},
    {ENC_BTN_R3, PSX_R3},         {ENC_BTN_UP, PSX_UP},         {ENC_BTN_DOWN, PSX_DOWN},
    {ENC_BTN_LEFT, PSX_LEFT},     {ENC_BTN_RIGHT, PSX_RIGHT},
};

#define STICK_DEAD 16000

static EncPad s_enc;   /* the last enc_pad_read (pad_sample) */
static int s_enc_ok;   /* it read a connected pad */
static uint32_t s_enc_prev; /* its buttons the poll before (ENC_BTN_MENU's press) */
static unsigned char *s_pad[2];
static uint16_t s_last;
static int s_settle; /* vblanks left reporting centred sticks (read_sticks) */

void vita_menu_request(void); /* menu.c: open the menu at the next VSync */

/* The sticks as SDL2's Vita joystick gave them (SDL 2.32, vitasdk), which
 * the game and the thresholds here were tuned on (D46, D47): each raw
 * sceCtrl byte (0..255) through a smoothstep curve (a cubic Bezier evaluated
 * with whole-number lerps, so 127 and 128 are both 0 and the first steps
 * out are 6, 23, 53 ...), then SDL's axis start: the first value is taken
 * as is, and later ones within 409 of it are held back until the stick has
 * really moved once. A changed byte only (the driver's cache starts at 0).
 * The axes: SDL's 0-5, lx ly rx ry and a PS TV's lt rt. Not Encore's
 * linear stick: 249 of the 256 bytes would reach the game differently. */
enum { AX_LX, AX_LY, AX_RX, AX_RY, AX_LT, AX_RT, AX_N };
typedef struct {
  unsigned char raw;
  unsigned char has_first, moved, sent_first;
  int16_t first, value;
} SdlAxis;
static int16_t s_curve[256];
static SdlAxis s_axes[AX_N];

static int lerp_i(int a, int b, float t) { return (int)(a + (b - a) * t); }

static void curve_init(void) {
  int i;
  for (i = 0; i < 128; i++) {
    float t = (float)i / 127.0f;
    /* control points' y 0, 0, 32767, 32767 (x is unused) */
    int ab = lerp_i(0, 0, t), bc = lerp_i(0, 32767, t), cd = lerp_i(32767, 32767, t);
    int y = lerp_i(lerp_i(ab, bc, t), lerp_i(bc, cd, t), t);
    s_curve[128 + i] = (int16_t)y;
    s_curve[127 - i] = (int16_t)-y;
  }
}

static void sdl_axis(SdlAxis *a, unsigned char raw) {
  int v;
  if (raw == a->raw)
    return;
  a->raw = raw;
  v = s_curve[raw];
  if (!a->has_first ||
      (!a->moved && (a->first <= -32767 || a->first == 32767) && abs(v) < 32767 / 4)) {
    a->first = a->value = (int16_t)v; /* the first value, or a first one at an end replaced */
    a->has_first = 1;
  } else if (v == a->value) {
    return;
  } else {
    a->moved = 1;
  }
  if (!a->sent_first) {
    if (abs(v - a->value) <= 32767 / 80)
      return; /* jitter around the first value */
    a->sent_first = 1;
  }
  a->value = (int16_t)v;
}

/* Gap (#284; docs/pc-build.md's table, G17): Encore's Vita backend reads
 * sceCtrlPeekBufferPositive on port 0 and leaves EncPad's L2/R2/L3/R3 and
 * its triggers at 0. SDL2 read sceCtrlPeekBufferPositive2 (port 1, else 0),
 * which has a PS TV DualShock's L3/R3 and its analog L2/R2 (lt, rt). Only
 * those come from here; on a handheld they stay 0. */
static SceCtrlData s_ext;

static void gap_ext(void) {
  if (sceCtrlPeekBufferPositive2(1, &s_ext, 1) < 0 && sceCtrlPeekBufferPositive2(0, &s_ext, 1) < 0)
    memset(&s_ext, 0, sizeof s_ext);
}

/* Once a poll: the platform's pad (and the PS TV gap) into s_enc and the
 * SDL-shaped axes. */
static void pad_sample(void) {
  s_enc_ok = enc_input_poll() == ENC_OK && enc_pad_read(0, &s_enc) == ENC_OK && s_enc.connected;
  if (!s_enc_ok) {
    memset(&s_enc, 0, sizeof s_enc);
    return;
  }
  gap_ext();
  if (s_ext.buttons & SCE_CTRL_L3)
    s_enc.buttons |= ENC_BTN_L3;
  if (s_ext.buttons & SCE_CTRL_R3)
    s_enc.buttons |= ENC_BTN_R3;
  /* Encore's sticks are the raw bytes, (b - 128) * 256 */
  sdl_axis(&s_axes[AX_LX], (unsigned char)(s_enc.lx / 256 + 128));
  sdl_axis(&s_axes[AX_LY], (unsigned char)(s_enc.ly / 256 + 128));
  sdl_axis(&s_axes[AX_RX], (unsigned char)(s_enc.rx / 256 + 128));
  sdl_axis(&s_axes[AX_RY], (unsigned char)(s_enc.ry / 256 + 128));
  sdl_axis(&s_axes[AX_LT], s_ext.lt);
  sdl_axis(&s_axes[AX_RT], s_ext.rt);
}

/* A trigger as L2/R2: SDL's game controller scaled the axis to 0..32767 and
 * spyro took over 16384, which is any curve value over 0 (from byte 129;
 * the curve jumps from 0 to 6). */
static int trigger_on(const SdlAxis *a) { return a->value > 0; }

/* Touch through enc_touch_read (both panels, as sampled by the last
 * enc_input_poll). Positions are 0..1 across a panel's active area. The
 * tap judge below is Encore's touch module (targets/vita/runtime/touch,
 * D109). */

/* A panel's fingers now: up to max (x, y) pairs and ids; returns how many. */
static int touch_read(int panel, float *xy, int *ids, int max) {
  EncTouch t[4];
  int i, n = enc_touch_read(panel, t, max < 4 ? max : 4);
  for (i = 0; i < n; i++) {
    xy[2 * i] = t[i].x;
    xy[2 * i + 1] = t[i].y;
    ids[i] = t[i].id;
  }
  return n < 0 ? 0 : n;
}

/* Front touch taps (touch_menu=, D46), judged once a poll: one finger, down
 * and up within TAP_US, moving less than TAP_MOVE, starting and ending in
 * the middle third of the screen. Anything else (a swipe, a hold, a second
 * finger, the edges) is no tap. The game never sees the front panel. A tap
 * is the port's ENC_BTN_MENU: the backend's own, if it ever sets it, counts
 * as one (touch_poll). */
#define TAP_US 300000
#define TAP_MOVE 0.04f
static int s_touch_menu = 1; /* a menu row's value (k_rows): config.txt touch_menu= */
static VpkTap s_touch = {TAP_US, TAP_MOVE, 1}; /* a second finger: no tap */
static int s_tap; /* a tap seen, not yet taken */

static int in_middle(float x, float y) {
  return x >= 1.0f / 3 && x <= 2.0f / 3 && y >= 1.0f / 3 && y <= 2.0f / 3;
}

static void touch_sample(int n, const float *xy, const int *ids) {
  SceUInt64 now = sceKernelGetProcessTimeWide();
  if (vpk_tap_poll(&s_touch, n, n ? xy[0] : 0, n ? xy[1] : 0, n ? ids[0] : 0, now) &&
      in_middle(s_touch.x0, s_touch.y0) && in_middle(s_touch.x, s_touch.y)) {
    s_tap = 1;
    vita_log("pad: tap at %.2f,%.2f (%u ms)", s_touch.x, s_touch.y,
             (unsigned)((now - s_touch.t0) / 1000));
  }
}

/* pad= gestures (tests): played one after another, a poll per step, in
 * place of the front panel's own fingers, so touch_sample judges them as it
 * judges a finger. A tap lasts 4 polls, a hold 90 (well over TAP_US), a
 * swipe 4 polls moving 20% right; 30 polls between gestures. Polls go on
 * while the menu is open, so a second tap queued just after the first
 * closes it. Returns 1 while a gesture is playing (*n, xy: its finger). */
static struct {
  char kind;
  float x, y;
} s_gest[8];
static int s_ngest, s_gpoll;

static int synth_touch(int *n, float *xy) {
  int len;
  if (!s_ngest)
    return 0;
  len = s_gest[0].kind == 'h' ? 90 : 4;
  *n = s_gpoll < len;
  xy[0] = s_gest[0].x + (s_gest[0].kind == 's' && s_gpoll >= 2 ? 0.2f : 0);
  xy[1] = s_gest[0].y;
  if (++s_gpoll > len + 30) {
    memmove(s_gest, s_gest + 1, --s_ngest * sizeof s_gest[0]);
    s_gpoll = 0;
  }
  return 1;
}

/* Once a poll: the front panel (or a pad= gesture) through the tap test,
 * and the backend's ENC_BTN_MENU (none on the Vita yet: enc_vita.c) pressed
 * as a tap. */
static void touch_poll(void) {
  float xy[8];
  int ids[4] = {0}, n;
  if (!synth_touch(&n, xy))
    n = touch_read(ENC_TOUCH_FRONT, xy, ids, 4);
  if (s_touch_menu)
    touch_sample(n, xy, ids);
  else
    s_touch.down = 0;
  if (s_enc.buttons & ~s_enc_prev & ENC_BTN_MENU) {
    s_tap = 1;
    vita_log("pad: the menu button");
  }
  s_enc_prev = s_enc.buttons;
}

/* menu.c: 1 once per tap (the menu closes on it, and drops one from before
 * it opened). */
int vita_pad_take_tap(void) {
  int t = s_tap;
  s_tap = 0;
  return t;
}

/* pad= script, the linux32 host's --pad format (src/platform/linux32/pad.c):
 *   <vblank> <button>[+<button>...] | none     # comment
 * A line's buttons hold from its vblank until the next line. With analog=1
 * a line may also set the sticks, as the host's with --analog: lx=N ly=N
 * rx=N ry=N (0..255, 128 centred); a stick the script moves off centre
 * replaces the controller's. tap=X,Y, hold=X,Y and swipe=X,Y (percent of
 * the screen) queue a gesture on the front touch screen (synth_touch). */
typedef struct {
  int vblank;
  uint16_t mask;
  unsigned char sticks[4]; /* right X, right Y, left X, left Y */
  char gesture;            /* 't'ap, 'h'old, 's'wipe or 0 */
  float gx, gy;
} PadEvent;

static const struct {
  const char *name;
  uint16_t bit;
} k_names[] = {
    {"select", PSX_SELECT}, {"l3", PSX_L3}, {"r3", PSX_R3}, {"start", PSX_START},
    {"up", PSX_UP}, {"right", PSX_RIGHT}, {"down", PSX_DOWN}, {"left", PSX_LEFT},
    {"l2", PSX_L2}, {"r2", PSX_R2}, {"l1", PSX_L1}, {"r1", PSX_R1},
    {"triangle", PSX_TRIANGLE}, {"circle", PSX_CIRCLE}, {"cross", PSX_CROSS},
    {"square", PSX_SQUARE},
};

static PadEvent *s_events;
static int s_nevents, s_next;
static uint16_t s_script;
static unsigned char s_script_sticks[4] = {0x80, 0x80, 0x80, 0x80};

static int parse_buttons(char *text, uint16_t *mask, unsigned char sticks[4], PadEvent *ev) {
  static const char *const stick_names[4] = {"rx=", "ry=", "lx=", "ly="};
  char *tok;
  *mask = 0;
  memset(sticks, 0x80, 4);
  ev->gesture = 0;
  if (!strcmp(text, "none"))
    return 0;
  for (tok = strtok(text, "+"); tok; tok = strtok(NULL, "+")) {
    size_t i;
    int gx, gy;
    if ((!strncmp(tok, "tap=", 4) || !strncmp(tok, "hold=", 5) || !strncmp(tok, "swipe=", 6)) &&
        sscanf(strchr(tok, '=') + 1, "%d,%d", &gx, &gy) == 2) {
      ev->gesture = tok[0];
      ev->gx = gx / 100.0f, ev->gy = gy / 100.0f;
      continue;
    }
    for (i = 0; i < 4 && strncmp(tok, stick_names[i], 3) != 0; i++)
      ;
    if (i < 4) {
      int v = atoi(tok + 3);
      if (v < 0 || v > 255)
        return -1;
      sticks[i] = (unsigned char)v;
      continue;
    }
    for (i = 0; i < sizeof k_names / sizeof k_names[0]; i++)
      if (!strcmp(tok, k_names[i].name))
        break;
    if (i == sizeof k_names / sizeof k_names[0])
      return -1;
    *mask |= k_names[i].bit;
  }
  return 0;
}

int vita_pad_load(const char *path) {
  char line[256], name[200];
  int v, cap = 0;
  FILE *f = fopen(path, "r");
  if (!f) {
    vita_log("pad: cannot open %s", path);
    return -1;
  }
  while (fgets(line, sizeof line, f)) {
    char *hash = strchr(line, '#');
    uint16_t mask;
    unsigned char sticks[4];
    PadEvent ev;
    if (hash)
      *hash = 0;
    if (sscanf(line, "%d %199s", &v, name) != 2)
      continue;
    if (parse_buttons(name, &mask, sticks, &ev) != 0) {
      vita_log("pad: bad buttons in %s: %s", path, line);
      fclose(f);
      return -1;
    }
    if (s_nevents == cap) {
      cap = cap ? cap * 2 : 64;
      s_events = realloc(s_events, cap * sizeof *s_events);
    }
    s_events[s_nevents] = ev;
    s_events[s_nevents].vblank = v;
    memcpy(s_events[s_nevents].sticks, sticks, 4);
    s_events[s_nevents++].mask = mask;
  }
  fclose(f);
  vita_log("pad: %d events from %s", s_nevents, path);
  return 0;
}

/* A save state was loaded and the vblank counter set back (D51): the script
 * plays again from there, with the buttons and sticks held at that vblank.
 * Touch gestures already played are not queued again: they only drive the
 * port's menu. */
void vita_pad_rewind(int vblank) {
  s_script = 0;
  memset(s_script_sticks, 0x80, 4);
  for (s_next = 0; s_next < s_nevents && s_events[s_next].vblank <= vblank; s_next++) {
    s_script = s_events[s_next].mask;
    memcpy(s_script_sticks, s_events[s_next].sticks, 4);
  }
}

/* sticks: right X, right Y, left X, left Y (0..255, 0x80 centred), the
 * PS1's byte order (gamepad.h GamepadSticks). */
static void fill(unsigned char *p, int connected, uint16_t mask, const unsigned char *sticks) {
  if (!p)
    return;
  if (!connected) {
    p[0] = 0xFF;
    return;
  }
  p[0] = 0x00; /* ok */
  p[1] = sticks ? 0x73 : 0x41; /* type 7 (analog), 3 halfwords; type 4 (digital), 1 */
  p[2] = (unsigned char)~mask;
  p[3] = (unsigned char)(~mask >> 8);
  p[4] = p[5] = p[6] = p[7] = 0x80;
  if (sticks)
    memcpy(p + 4, sticks, 4);
}

/* An axis (-32768..32767) as a PS1 stick byte. */
static unsigned char stick_byte(int v) { return (unsigned char)((v + 32768) >> 8); }

/* g_vita_opts' controls -> the game's camera (port_controls.h); at start
 * and from the menu. Turning analog on centres the sticks a few vblanks
 * first (read_sticks). */
static void controls_apply(void) {
  static int analog;
  if (g_vita_opts.analog && !analog)
    s_settle = 4;
  analog = g_vita_opts.analog;
  g_port_controls.free_camera = g_vita_opts.free_camera;
  g_port_controls.invert_x = g_vita_opts.cam_invert_x;
  g_port_controls.invert_y = g_vita_opts.cam_invert_y;
  if (g_vita_opts.cam_speed < 50 || g_vita_opts.cam_speed > 200) /* config.txt by hand */
    g_vita_opts.cam_speed = g_vita_opts.cam_speed < 50 ? 50 : 200;
  g_port_controls.speed = g_vita_opts.cam_speed;
  g_port_controls.no_recentre = !g_vita_opts.cam_recentre;
}

/* Encore's platform interface is up from video.c with gpu=1 (#283); with
 * gpu=0 (SDL's renderer) the pad starts it, the same game folder. */
static void enc_start(void) {
  static const EncPlatformConfig cfg = {"spyro", "Spyro Vita", 0, NULL};
  int r;
  if (enc_platform_info())
    return;
  r = enc_platform_init(&cfg);
  if (r != ENC_OK)
    vita_log("pad: Encore's platform interface didn't start: %s", enc_error_name(r));
}

void vita_pad_init(void) {
  EncPad p; /* only to say whether there is one: the axes take their first
               * values at the first poll, as SDL's did */
  enc_start();
  curve_init();
  if (enc_input_poll() != ENC_OK || enc_pad_read(0, &p) != ENC_OK || !p.connected)
    vita_log("pad: no game controller");
  else
    vita_log("pad: %s pad 0 (Encore's platform interface)", enc_platform_info()->target);
  controls_apply();
  vita_log("pad: %s; free camera %d (invert x %d, y %d, speed %d%%), recentre %d, rear touch %d",
           g_vita_opts.analog ? "analog (DualShock)" : "digital", g_vita_opts.free_camera,
           g_vita_opts.cam_invert_x, g_vita_opts.cam_invert_y, g_vita_opts.cam_speed,
           g_vita_opts.cam_recentre, g_vita_opts.reartouch);
}

/* The options menu's CONTROLS rows (menu.c, D45-D47). */
static const MenuOption k_rows[] = {
    {.section = MENU_CONTROLS, .label = "ANALOG STICK", .key = "analog",
     .value = &g_vita_opts.analog, .names = g_menu_off_on, .count = 2,
     .on_change = controls_apply},
    {.section = MENU_CONTROLS, .label = "FREE CAMERA", .key = "free_camera",
     .value = &g_vita_opts.free_camera, .names = g_menu_off_on, .count = 2,
     .on_change = controls_apply},
    {.section = MENU_CONTROLS, .label = "INVERT CAMERA X", .key = "cam_invert_x",
     .value = &g_vita_opts.cam_invert_x, .names = g_menu_off_on, .count = 2,
     .on_change = controls_apply},
    {.section = MENU_CONTROLS, .label = "INVERT CAMERA Y", .key = "cam_invert_y",
     .value = &g_vita_opts.cam_invert_y, .names = g_menu_off_on, .count = 2,
     .on_change = controls_apply},
    {.section = MENU_CONTROLS, .label = "CAMERA SPEED", .key = "cam_speed",
     .value = &g_vita_opts.cam_speed, .min = 50, .max = 200, .step = 25, .fmt = "%d%%",
     .on_change = controls_apply},
    {.section = MENU_CONTROLS, .label = "CAMERA RECENTRE", .key = "cam_recentre",
     .value = &g_vita_opts.cam_recentre, .names = g_menu_off_on, .count = 2,
     .on_change = controls_apply},
    {.section = MENU_CONTROLS, .label = "REAR TOUCH L2/R2", .key = "reartouch",
     .value = &g_vita_opts.reartouch, .names = g_menu_off_on, .count = 2},
    {.section = MENU_CONTROLS, .label = "TOUCH TO OPEN MENU", .key = "touch_menu",
     .value = &s_touch_menu, .names = g_menu_off_on, .count = 2},
};
MENU_OPTION_LIST(g_menu_controls, k_rows);

/* Once a vblank (vblank.c) and once a menu picture (menu.c): the devices
 * sampled, the front panel's tap judged. */
void vita_pad_poll(void) {
  pad_sample();
  touch_poll();
}

/* The buttons. game: what the game gets (in analog mode the left stick
 * isn't the d-pad, and with the free camera the right stick isn't L2/R2);
 * else what the menu gets (both sticks also move its selection). */
static uint16_t read_mask(int game) {
  uint16_t m = 0;
  size_t i;
  int x, y, analog = game && g_vita_opts.analog;
  if (!s_enc_ok)
    return 0;
  for (i = 0; i < sizeof k_map / sizeof k_map[0]; i++)
    if (s_enc.buttons & k_map[i].enc)
      m |= k_map[i].bit;
  if (trigger_on(&s_axes[AX_LT]))
    m |= PSX_L2;
  if (trigger_on(&s_axes[AX_RT]))
    m |= PSX_R2;
  x = s_axes[AX_LX].value;
  y = s_axes[AX_LY].value;
  if (!analog) {
    if (x < -STICK_DEAD) m |= PSX_LEFT;
    if (x > STICK_DEAD) m |= PSX_RIGHT;
    if (y < -STICK_DEAD) m |= PSX_UP;
    if (y > STICK_DEAD) m |= PSX_DOWN;
  }
  x = s_axes[AX_RX].value;
  if (!(analog && g_vita_opts.free_camera)) {
    if (x < -STICK_DEAD) m |= PSX_L2;
    if (x > STICK_DEAD) m |= PSX_R2;
  }
  if (g_vita_opts.reartouch) {
    float xy[8];
    int ids[4], j, n = touch_read(ENC_TOUCH_REAR, xy, ids, 4);
    for (j = 0; j < n; j++)
      m |= xy[2 * j] < 0.5f ? PSX_L2 : PSX_R2;
  }
  return m;
}

/* The controller at the last poll, for the port's menu (menu.c). */
uint16_t vita_pad_read(void) { return read_mask(0); }

/* Both sticks in the PS1's order, or centred while s_settle runs: the game
 * takes its first analog reading as the sticks' centre (gamepad.c,
 * PadVSync -> PadCaliInit), so a stick held when the pad turns analog
 * would be read as centred from then on. */
static void read_sticks(unsigned char *sticks) {
  static const int axes[4] = {AX_RX, AX_RY, AX_LX, AX_LY};
  int i;
  for (i = 0; i < 4; i++) {
    sticks[i] = s_enc_ok && !s_settle ? stick_byte(s_axes[axes[i]].value) : 0x80;
    if (s_script_sticks[i] != 0x80 && !s_settle)
      sticks[i] = s_script_sticks[i]; /* pad= */
  }
  if (s_settle)
    s_settle--;
}

void vita_pad_vblank(void) {
  uint16_t m;
  int v = vita_vblank_count();
  while (s_next < s_nevents && s_events[s_next].vblank <= v) {
    if (s_events[s_next].gesture && s_ngest < 8) {
      s_gest[s_ngest].kind = s_events[s_next].gesture;
      s_gest[s_ngest].x = s_events[s_next].gx, s_gest[s_ngest++].y = s_events[s_next].gy;
    }
    memcpy(s_script_sticks, s_events[s_next].sticks, 4);
    s_script = s_events[s_next++].mask;
  }
  if (vita_pad_take_tap())
    vita_menu_request(); /* a tap: the menu, as SELECT+START */
  m = vita_menu_filter(read_mask(1)) | s_script; /* SELECT+START: the port's menu */
  if (m != s_last && g_vita_opts.stats > 1)
    vita_log("pad: buttons %04x", m);
  s_last = m;
  if (!g_padCommEnable)
    return;
  if (g_vita_opts.analog) {
    unsigned char sticks[4];
    read_sticks(sticks);
    fill(s_pad[0], 1, m, sticks);
  } else {
    fill(s_pad[0], 1, m, NULL);
  }
  fill(s_pad[1], 0, 0, NULL);
}

/* The psx_pad_* calls our libpad makes (psx_pad.h, D114). */
void psx_pad_init(int slot, unsigned char *padData) {
  if (slot < 0 || slot > 1)
    return;
  static const unsigned char centred[4] = {0x80, 0x80, 0x80, 0x80};
  s_pad[slot] = padData;
  fill(padData, slot == 0, 0, g_vita_opts.analog ? centred : NULL);
}

int psx_pad_status(int mtap, int slot) {
  (void)mtap;
  return slot == 0;
}

void psx_pad_vibrate(int mtap, int slot, unsigned char *table, int len) {
  (void)mtap;
  (void)slot;
  (void)table;
  (void)len;
}
