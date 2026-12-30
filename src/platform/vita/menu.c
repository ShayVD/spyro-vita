/* The port's options menu on the Vita (docs/presentation.md, decisions D30,
 * D45): hold SELECT and press START. The game stops where it is (the menu
 * runs inside its VSync wait, vblank.c) and the panel (src/platform/common/
 * menu_panel.c) is shown over the last picture. The rows are a table
 * (src/platform/common/menu_opts.h) that feature files add to; changes apply
 * at once and closing saves every row's key to config.txt. The game's code
 * is untouched: it never sees the menu's buttons. */
#include "vita.h"
#include "menu_opts.h"
#include "watchdog.h"

#include <psp2/kernel/processmgr.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { /* PS1 pad bits (pad.c) */
  B_SELECT = 0x0001, B_START = 0x0008, B_UP = 0x0010, B_RIGHT = 0x0020, B_DOWN = 0x0040,
  B_LEFT = 0x0080, B_TRIANGLE = 0x1000, B_CIRCLE = 0x2000, B_CROSS = 0x4000,
};

static int s_requested;
static uint16_t s_swallow; /* buttons hidden from the game until released */
static uint16_t s_prev;

int vita_pad_take_tap(void); /* pad.c: a tap on the front touch screen (ENC_BTN_MENU) */

/* The question shown in place of the rows (vita_menu_ask, D136), and its
 * choice under the bar. */
static const VitaMenuAsk *s_ask;
static int s_ask_sel;

void vita_menu_ask(const VitaMenuAsk *ask) {
  s_ask = ask;
  s_ask_sel = 0;
}

/* pad.c: a tap in the middle of the front touch screen (D46), or the
 * platform's ENC_BTN_MENU (#284). */
void vita_menu_request(void) { s_requested = 1; }

/* pad.c, every vblank: the controller's buttons (enc_pad_read's, as PS1
 * bits) -> what the game sees. */
uint16_t vita_menu_filter(uint16_t m) {
  uint16_t pressed = m & ~s_prev;
  s_prev = m;
  if ((m & B_SELECT) && (pressed & B_START)) {
    s_requested = 1;
    s_swallow |= B_SELECT | B_START;
  }
  s_swallow &= m;
  return m & ~s_swallow;
}

/* The rows (menu_opts.h, D45): each feature file defines its own list, and
 * the menu shows them by section (PICTURE, CONTROLS, GAME, SAVE), in this
 * order within a section. A list that isn't linked in is a null weak
 * reference and is skipped, so a feature file adds its rows by defining one
 * of these names without editing this file. g_menu_present comes first:
 * menu_test's sequence starts on its rows. */
extern const MenuOptionList g_menu_present;                         /* present_vita.c */
extern const MenuOptionList g_menu_picture __attribute__((weak));   /* picture, draw distance */
extern const MenuOptionList g_menu_controls __attribute__((weak));  /* pad.c */
extern const MenuOptionList g_menu_game __attribute__((weak));      /* cheats, logos */
extern const MenuOptionList g_menu_save __attribute__((weak));      /* quick save */
static const MenuOptionList *const k_lists[] = {
    &g_menu_present, &g_menu_picture, &g_menu_controls, &g_menu_game, &g_menu_save,
};
#define NLISTS (int)(sizeof k_lists / sizeof k_lists[0])
#define MAX_LINES 64

/* main.c's read_config: a menu row's key=value. Returns 1 if one took it. */
int vita_menu_load(const char *key, const char *v) {
  return menu_opts_load(k_lists, NLISTS, key, v);
}

/* main.c's read_config (#267): is `key` one the menu writes? 1 a row's key
 * now; 2 the key of a row an older menu wrote, gone since (tex_filter and
 * dynres: D153; persp and subpixel: #177; interp_budget: D75; pal60: D150);
 * 0 neither. Loads nothing. */
int vita_menu_key(const char *key) {
  static const char *const k_gone[] = {"tex_filter", "dynres",        "persp",
                                       "subpixel",   "interp_budget", "pal60"};
  int l, i;
  for (l = 0; l < NLISTS; l++)
    for (i = 0; k_lists[l] && i < k_lists[l]->n; i++)
      if (k_lists[l]->opts[i].key && k_lists[l]->opts[i].value &&
          !strcmp(k_lists[l]->opts[i].key, key))
        return 1;
  for (i = 0; i < (int)(sizeof k_gone / sizeof k_gone[0]); i++)
    if (!strcmp(k_gone[i], key))
      return 2;
  return 0;
}

/* main.c's read_config (#267): the value of a named row's last name (the
 * DRAW DISTANCE row's MAX (ADAPTIVE), picture.c's DD_MAX_PCT); -1 with no
 * such row. */
int vita_menu_last_value(const char *key) {
  int l, i;
  for (l = 0; l < NLISTS; l++)
    for (i = 0; k_lists[l] && i < k_lists[l]->n; i++) {
      const MenuOption *o = &k_lists[l]->opts[i];
      if (o->key && o->value && o->names && o->count > 0 && !strcmp(o->key, key))
        return o->values ? o->values[o->count - 1] : o->count - 1;
    }
  return -1;
}

/* config.txt with the rows' keys replaced (other lines kept). */
static void save(void) {
  const char *drop[12] = {"config_version"};
  char config[160]; /* the data folder's top (main.c's paths_init, D297, G20) */
  char line[512] = "";
  size_t n = 0;
  int l, i, nd = 1;
  /* config_version=7: this interp= is the player's (main.c, read_config;
   * D44, D150), and so is a 0 for the D68 switches: the stale ones go, and
   * D148's pal60= (D150), and a tex_filter= or dynres= line the rows gone
   * with D153 wrote (5: one written after it is a developer's), and an old
   * menu's persp= and subpixel= pair, the rows PSX WOBBLE replaced (#177;
   * 6: the file has wobble=, and lines beside it are a developer's), and
   * this draw_distance=200 is 200%, not the MAX (ADAPTIVE) an older menu
   * wrote as 200 (#267; 7) */
  for (i = 0; i < 3; i++)
    if (g_vita_config_stale[i])
      drop[nd++] = g_vita_config_stale[i];
  if (g_vita_config_pal60)
    drop[nd++] = "pal60";
  for (i = 0; i < 4 && g_vita_config_rows_gone[i]; i++)
    drop[nd++] = g_vita_config_rows_gone[i];
  snprintf(config, sizeof config, "%s/config.txt", vita_data_dir());
  if (menu_opts_save(k_lists, NLISTS, config, drop, "config_version=7\n") != 0) {
    vita_log("menu: cannot write %s", config);
    return;
  }
  for (l = 0; l < NLISTS; l++)
    for (i = 0; k_lists[l] && i < k_lists[l]->n && n < sizeof line - 40; i++) {
      const MenuOption *o = &k_lists[l]->opts[i];
      if (o->key && o->value)
        n += (size_t)snprintf(line + n, sizeof line - n, " %s=%d", o->key, *o->value);
    }
  vita_log("menu: saved%s", line);
}

void vita_menu_restart(void) {
  save();
  vita_log("menu: restarting the app (D136)");
  vita_restart();
}

/* The question's panel: its text, a blank line, its choices. Returns its
 * height. */
static int ask_draw(uint8_t *panel) {
  MenuRow rows[8];
  int n = 0, i, first;
  for (i = 0; i < 3 && s_ask->text[i]; i++)
    rows[n].label = s_ask->text[i], rows[n++].value = "";
  rows[n].label = "", rows[n++].value = "";
  first = n;
  for (i = 0; i < s_ask->nchoice; i++)
    rows[n].label = s_ask->choice[i], rows[n++].value = s_ask->hint[i] ? s_ask->hint[i] : "";
  menu_panel_draw(panel, s_ask->title, rows, n, first + s_ask_sel, 0, n, s_ask->footer);
  return menu_panel_height(n);
}

/* The next row from line `sel` in direction dir, skipping headers. */
static int step_row(const MenuOption *const *opts, int n, int sel, int dir) {
  int i;
  for (i = 0; i < n; i++) {
    sel = (sel + n + dir) % n;
    if (opts[sel])
      break;
  }
  return sel;
}

/* menu_test=V: what a player would press, one button per 4 pictures
 * (pressed for 2, released for 2), after letting go of the combo: 60 fps
 * one step right (off -> on from the default), widescreen toggled, close
 * (the first two rows: g_menu_present's). */
static const uint16_t k_test[] = {0, B_DOWN, B_RIGHT, B_UP, B_RIGHT, B_CIRCLE};
#define NTEST (int)(sizeof k_test / sizeof k_test[0])

/* menu_keys=down,down,cross,...: menu_test presses these instead (the
 * buttons by their pad-script names: up down left right cross circle
 * triangle start), for tests of other rows. */
static uint16_t s_keys[48];
static int s_nkeys;

int vita_menu_test_keys(const char *list) {
  static const struct { const char *name; uint16_t bit; } k_names[] = {
      {"up", B_UP},       {"down", B_DOWN},     {"left", B_LEFT},         {"right", B_RIGHT},
      {"cross", B_CROSS}, {"circle", B_CIRCLE}, {"triangle", B_TRIANGLE}, {"start", B_START},
  };
  char buf[512], *tok, *save = NULL;
  size_t k;
  snprintf(buf, sizeof buf, "%s", list);
  s_keys[0] = 0; /* let go of the combo first, as k_test does */
  s_nkeys = 1;
  for (tok = strtok_r(buf, ",", &save); tok && s_nkeys < (int)(sizeof s_keys / sizeof s_keys[0]);
       tok = strtok_r(NULL, ",", &save)) {
    for (k = 0; k < sizeof k_names / sizeof k_names[0] && strcmp(tok, k_names[k].name); k++)
      ;
    if (k == sizeof k_names / sizeof k_names[0])
      return -1;
    s_keys[s_nkeys++] = k_names[k].bit;
  }
  return 0;
}

/* The lines again after a change (a row's `visible` may have changed: the
 * 60 HZ LOGIC row, D136), the same row kept selected. Returns the count. */
static int relayout(MenuRow *rows, const MenuOption **opts, int *sel) {
  const MenuOption *was = opts[*sel];
  int i, m = menu_opts_layout(k_lists, NLISTS, rows, opts, MAX_LINES);
  for (i = 0; i < m && opts[i] != was; i++)
    ;
  if (i < m)
    *sel = i;
  else if (*sel < m) /* it went: the row now in its place (or the next) */
    *sel = step_row(opts, m, *sel - 1, 1);
  else /* or the last */
    *sel = step_row(opts, m, m, -1);
  return m;
}

/* vblank.c, at each VSync: runs the menu if it was asked for. Returns 1 if
 * it ran (the game was paused). */
int vita_menu_service(void) {
  static uint8_t *panel;
  static MenuRow rows[MAX_LINES];
  static const MenuOption *opts[MAX_LINES];
  static char texts[MAX_LINES][32];
  int n, lines, h, sel, top = 0, dirty = 1, open = 1;
  uint16_t prev = 0xFFFF; /* what opened the menu is already held */
  int test = 0, step = 0, i;
  for (i = 0; i < g_vita_opts.nmenu_test; i++)
    if (g_vita_opts.menu_test[i] > 0 && vita_vblank_count() >= g_vita_opts.menu_test[i]) {
      g_vita_opts.menu_test[i] = 0;
      s_requested = test = 1;
      break;
    }
  if (!s_requested)
    return 0;
  s_requested = 0;
  for (i = 0; i < NLISTS; i++)
    if (k_lists[i] && k_lists[i]->on_open)
      k_lists[i]->on_open();
  n = menu_opts_layout(k_lists, NLISTS, rows, opts, MAX_LINES);
  if (n == 0)
    return 0;
  lines = n < MENU_PANEL_LINES ? n : MENU_PANEL_LINES;
  h = menu_panel_height(lines);
  sel = step_row(opts, n, n - 1, 1); /* the first row */
  if (!panel)
    panel = malloc((size_t)MENU_PANEL_W * menu_panel_height(MENU_PANEL_LINES) * 3);
  SceUInt64 t0 = sceKernelGetProcessTimeWide();
  vita_pad_take_tap(); /* the tap that opened it, if one did */
  vita_log("menu: open%s", test ? " (menu_test)" : "");
  g_wd.game_ctx = WD_CTX_MENU; /* the vblanks stop: the watchdog counts frames (D73) */
  while (open) {
    uint16_t m, pressed;
    g_wd.menu_frames++;
    vita_pad_poll();
    m = vita_pad_read();
    if (test) {
      const uint16_t *keys = s_nkeys ? s_keys : k_test;
      int nkeys = s_nkeys ? s_nkeys : NTEST;
      m = step / 4 < nkeys && step % 4 < 2 ? keys[step / 4] : 0;
      step++;
    }
    pressed = m & ~prev;
    prev = m;
    if (s_ask) { /* a question (D136): its choices, or O for none */
      int answer = -2;
      if (pressed & (B_UP | B_DOWN))
        s_ask_sel = (s_ask_sel + (pressed & B_UP ? s_ask->nchoice - 1 : 1)) % s_ask->nchoice, dirty = 1;
      if (pressed & B_CROSS)
        answer = s_ask_sel;
      if ((pressed & (B_CIRCLE | B_START | B_TRIANGLE)) || vita_pad_take_tap())
        answer = -1;
      if (answer != -2) {
        const VitaMenuAsk *a = s_ask;
        s_ask = NULL;
        vita_log("menu: \"%s\": %s", a->title, answer < 0 ? "none (O)" : a->choice[answer]);
        a->done(answer); /* may not return: RESTART NOW */
        n = relayout(rows, opts, &sel);
        lines = n < MENU_PANEL_LINES ? n : MENU_PANEL_LINES;
        h = menu_panel_height(lines);
        dirty = 1;
      }
      pressed = 0;
    }
    if (pressed & B_UP)
      sel = step_row(opts, n, sel, -1), dirty = 1;
    if (pressed & B_DOWN)
      sel = step_row(opts, n, sel, 1), dirty = 1;
    if (opts[sel] && (pressed & (B_RIGHT | B_CROSS)))
      open = menu_opt_change(opts[sel], 1) != 2, dirty = 1;
    if (opts[sel] && (pressed & B_LEFT))
      menu_opt_change(opts[sel], -1), dirty = 1;
    if (pressed & (B_RIGHT | B_CROSS | B_LEFT)) { /* rows may have come or gone */
      n = relayout(rows, opts, &sel);
      lines = n < MENU_PANEL_LINES ? n : MENU_PANEL_LINES;
      h = menu_panel_height(lines);
    }
    if (!s_ask && ((pressed & (B_CIRCLE | B_START | B_TRIANGLE)) || vita_pad_take_tap()))
      open = 0; /* or a tap again */
    if (dirty && open && s_ask) {
      vita_video_overlay(panel, MENU_PANEL_W, ask_draw(panel));
      dirty = 0;
    }
    if (dirty && open) {
      for (i = 0; i < n; i++)
        if (opts[i])
          rows[i].value = menu_opt_text(opts[i], texts[i], sizeof texts[i]);
      top = menu_panel_top(n, sel, top, lines);
      menu_panel_draw(panel, "SPYRO VITA OPTIONS", rows, n, sel, top, lines,
                      "UP/DOWN: CHOOSE  LEFT/RIGHT: CHANGE  O: CLOSE");
      vita_video_overlay(panel, MENU_PANEL_W, h);
      dirty = 0;
      if (test && step <= 1) { /* menu_test: the rows as first shown, for the log (#267) */
        char shown[640];
        size_t k = 0;
        for (i = 0; i < n && k < sizeof shown - 64; i++)
          if (opts[i])
            k += (size_t)snprintf(shown + k, sizeof shown - k, "%s%s: %s", k ? ", " : "",
                                  rows[i].label, rows[i].value);
        vita_log("menu: shown %s", shown);
      }
    }
    if (open) {
      vita_video_force_redraw();
      vita_video_present(); /* waits for the display's vblank */
    }
  }
  vita_video_overlay(NULL, 0, 0);
  vita_video_force_redraw();
  vita_video_present();
  g_wd.game_ctx = WD_CTX_PLAY;
  s_swallow = prev; /* what closed it stays away from the game until released */
  s_prev = prev;
  save();
  /* the game was paused this long: the next stats line's vblank rate and
   * presents include it */
  vita_log("menu: closed after %u ms", (unsigned)((sceKernelGetProcessTimeWide() - t0) / 1000));
  return 1;
}
