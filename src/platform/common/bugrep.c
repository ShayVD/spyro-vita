/* The bug-report recorder's input log (issue #339; psx_bugrep.h). Each
 * vblank's pad bytes are compared with the last ones kept (two words); only
 * a change is stored, 12 bytes. A session's log is small: the sticks move
 * most vblanks only while they are held off centre, and the buttons change
 * a few times a second at most. Blocks of BLOCK_EVENTS events are chained;
 * at the cap the oldest block is freed. */
#include "psx_bugrep.h"

#include <stdarg.h>
#include <stdlib.h>
#include <string.h>

enum { EV_PAD, EV_STEPS, EV_SET, EV_STATE, EV_CHEAT };

/* 12 bytes. EV_PAD: id the pad's id byte (0x41 digital, 0x73 analog), mask
 * the buttons pressed (active-high), sticks right X, right Y, left X, left
 * Y. EV_STEPS: mask the vblanks VSync ran (at most 0xFFFF), value too.
 * EV_SET: id the setting, value its new value. EV_STATE: id the slot, mask
 * PSX_BUGREP_SAVE/LOAD/LOAD_OTHER. EV_CHEAT: id the cheat, mask the level. */
typedef struct {
  int32_t vblank;
  uint8_t kind; /* EV_* */
  uint8_t id;
  uint16_t mask;
  union {
    uint8_t sticks[4];
    int32_t value;
  } u;
} Event;

#define BLOCK_EVENTS 4096

typedef struct Block {
  struct Block *next;
  int n;
  Event ev[BLOCK_EVENTS];
} Block;

static int s_on;
static Block *s_head, *s_tail;
static int s_blocks, s_max_blocks;
static PsxBugrepStats s_st = {.first_vblank = -1, .from_boot = 1};
static uint32_t s_last[2]; /* the last pad bytes kept */
static int s_have_last;
static char s_notes[PSX_BUGREP_NOTES][96];

void psx_bugrep_init(int on, int cap_kb) {
  s_on = on;
  s_max_blocks = (int)((long long)cap_kb * 1024 / (long long)sizeof(Block));
  if (s_max_blocks < 2)
    s_max_blocks = 2;
}

int psx_bugrep_on(void) { return s_on; }

static Event *append(int vblank) {
  Event *e;
  if (!s_tail || s_tail->n == BLOCK_EVENTS) {
    Block *b;
    if (s_blocks >= s_max_blocks) { /* the cap: the oldest block makes room */
      b = s_head;
      s_head = b->next;
      s_st.dropped += (unsigned)b->n;
      s_st.events -= (unsigned)b->n;
      s_st.from_boot = 0;
      s_blocks--;
      s_st.first_vblank = s_head ? s_head->ev[0].vblank : -1;
    } else if (!(b = malloc(sizeof *b))) {
      s_on = 0; /* no memory: the recorder stops, the game goes on */
      return NULL;
    }
    b->next = NULL;
    b->n = 0;
    if (s_tail && s_tail != b)
      s_tail->next = b;
    s_tail = b;
    if (!s_head)
      s_head = b;
    s_blocks++;
    s_st.bytes = (unsigned)(s_blocks * sizeof(Block));
  }
  e = &s_tail->ev[s_tail->n++];
  memset(e, 0, sizeof *e);
  e->vblank = vblank;
  if (s_st.first_vblank < 0)
    s_st.first_vblank = vblank;
  s_st.events++;
  return e;
}

void psx_bugrep_pad(int vblank, const unsigned char *p) {
  uint32_t w[2];
  Event *e;
  if (!s_on || !p)
    return;
  s_st.work++;
  memcpy(w, p, 8);
  if (s_have_last && w[0] == s_last[0] && w[1] == s_last[1])
    return;
  s_last[0] = w[0];
  s_last[1] = w[1];
  s_have_last = 1;
  if (!(e = append(vblank)))
    return;
  e->kind = EV_PAD;
  e->id = p[0] == 0xFF ? 0 : p[1];
  e->mask = (uint16_t)~(p[2] | p[3] << 8);
  memcpy(e->u.sticks, p + 4, 4);
  if (e->id == 0x41)
    s_st.pad_types |= 1;
  else if (e->id == 0x73)
    s_st.pad_types |= 2;
}

void psx_bugrep_steps(int vblank, int n) {
  Event *e;
  if (!s_on || n < 2 || !(e = append(vblank)))
    return;
  e->kind = EV_STEPS;
  e->mask = (uint16_t)(n > 0xFFFF ? 0xFFFF : n);
  e->u.value = n;
  s_st.steps++;
}

void psx_bugrep_set(int vblank, int setting, int32_t value) {
  Event *e;
  if (!s_on || setting < 0 || setting > 255 || !(e = append(vblank)))
    return;
  e->kind = EV_SET;
  e->id = (uint8_t)setting;
  e->u.value = value;
  s_st.changes++;
}

void psx_bugrep_state(int vblank, int what, int slot) {
  Event *e;
  if (!s_on || !(e = append(vblank)))
    return;
  e->kind = EV_STATE;
  e->id = (uint8_t)slot;
  e->mask = (uint16_t)what;
  if (what == PSX_BUGREP_SAVE)
    s_st.saves++;
  else
    s_st.loads++;
  if (what == PSX_BUGREP_LOAD_OTHER)
    s_st.loads_other++;
}

void psx_bugrep_cheat(int vblank, int cheat, int level) {
  Event *e;
  if (!s_on || !(e = append(vblank)))
    return;
  e->kind = EV_CHEAT;
  e->id = (uint8_t)cheat;
  e->mask = (uint16_t)level;
  s_st.cheats++;
}

void psx_bugrep_note(int vblank, const char *fmt, ...) {
  va_list ap;
  int n;
  if (!s_on)
    return;
  if (s_st.notes >= PSX_BUGREP_NOTES) {
    s_st.notes++;
    return;
  }
  n = snprintf(s_notes[s_st.notes], sizeof s_notes[0], "%d ", vblank);
  va_start(ap, fmt);
  vsnprintf(s_notes[s_st.notes] + n, sizeof s_notes[0] - (size_t)n, fmt, ap);
  va_end(ap);
  s_st.notes++;
}

void psx_bugrep_stats(PsxBugrepStats *st) { *st = s_st; }

/* ---- the writers ---- */

static const char *const k_buttons[16] = {
    "select", "l3", "r3", "start", "up", "right", "down", "left",
    "l2", "r2", "l1", "r1", "triangle", "circle", "cross", "square",
};

static void write_line(FILE *f, int vblank, const Event *e) {
  static const char *const sticks[4] = {"rx", "ry", "lx", "ly"};
  int i, any = 0;
  fprintf(f, "%d ", vblank);
  for (i = 0; i < 16; i++)
    if (e->mask & (1u << i)) {
      fprintf(f, "%s%s", any ? "+" : "", k_buttons[i]);
      any = 1;
    }
  if (e->id == 0x73)
    for (i = 0; i < 4; i++)
      if (e->u.sticks[i] != 0x80) {
        fprintf(f, "%s%s=%d", any ? "+" : "", sticks[i], e->u.sticks[i]);
        any = 1;
      }
  fprintf(f, "%s\n", any ? "" : "none");
}

int psx_bugrep_write_pad(FILE *f, int from, int to) {
  const Block *b;
  const Event *held = NULL;
  int i, lines = 0;
  for (b = s_head; b; b = b->next)
    for (i = 0; i < b->n; i++) {
      const Event *e = &b->ev[i];
      if (e->kind != EV_PAD)
        continue;
      if (e->vblank <= from) {
        held = e;
        continue;
      }
      if (e->vblank > to)
        break;
      if (held) { /* what was held at `from` first */
        write_line(f, from, held);
        held = NULL;
        lines++;
      }
      write_line(f, e->vblank, e);
      lines++;
    }
  if (held) {
    write_line(f, from, held);
    lines++;
  }
  return lines;
}

int psx_bugrep_write_steps(FILE *f, int from, int to) {
  const Block *b;
  int i, n = 0;
  for (b = s_head; b; b = b->next)
    for (i = 0; i < b->n; i++) {
      const Event *e = &b->ev[i];
      if (e->kind == EV_STEPS && e->vblank >= from && e->vblank <= to) {
        fprintf(f, "%d:%d\n", e->vblank, (int)e->u.value - 1);
        n++;
      }
    }
  return n;
}

int psx_bugrep_write_session(FILE *f, const char *const *settings, int nsettings) {
  static const char *const cheats[] = {"none", "lives", "levels", "credits", "warp"};
  const Block *b;
  int i, lines = 0;
  for (b = s_head; b; b = b->next)
    for (i = 0; i < b->n; i++, lines++) {
      const Event *e = &b->ev[i];
      switch (e->kind) {
      case EV_PAD:
        write_line(f, e->vblank, e);
        break;
      case EV_STEPS:
        fprintf(f, "%d late %d\n", e->vblank, (int)e->u.value - 1);
        break;
      case EV_SET:
        if (e->id < nsettings)
          fprintf(f, "%d set %s=%d\n", e->vblank, settings[e->id], (int)e->u.value);
        else
          fprintf(f, "%d set setting%d=%d\n", e->vblank, e->id, (int)e->u.value);
        break;
      case EV_STATE:
        fprintf(f, "%d %s %d\n", e->vblank,
                e->mask == PSX_BUGREP_SAVE   ? "save"
                : e->mask == PSX_BUGREP_LOAD ? "load"
                                             : "load-other",
                e->id);
        break;
      case EV_CHEAT:
        if (e->id == 4)
          fprintf(f, "%d cheat warp:%d\n", e->vblank, e->mask);
        else
          fprintf(f, "%d cheat %s\n", e->vblank, e->id < 4 ? cheats[e->id] : "none");
        break;
      default:
        lines--;
      }
    }
  return lines;
}

void psx_bugrep_write_notes(FILE *f) {
  unsigned i;
  for (i = 0; i < s_st.notes && i < PSX_BUGREP_NOTES; i++)
    fprintf(f, "%s\n", s_notes[i]);
  if (s_st.notes > PSX_BUGREP_NOTES)
    fprintf(f, "(%u more notes not kept)\n", s_st.notes - PSX_BUGREP_NOTES);
}
