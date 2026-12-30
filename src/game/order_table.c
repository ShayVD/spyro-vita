/* asm/order_table.s by hand (docs/porting-plan.md §2.2 rank 7, §5).
 * The world OT is 2048 buckets of {tail, head}; primitives are appended FIFO
 * per bucket and chained from the highest bucket down, with PS1 24-bit
 * links. The chain ends at D_8006BBE0, a NOP primitive whose tag is the
 * 0xFFFFFF terminator; OT links can only reach the game's memory block, so
 * the port keeps its copy there (port.c; psx_arena.h PSX_OT_TERMINATOR:
 * at its PS1 address in the arena, in the native build's block). */
#include "native_draw.h" /* u32; terrain_gpu's slots (#355) */
#include "present.h"
#include "psx_arena.h"

#include <stdint.h>

extern P32F(u32 *) g_WorldOT;
extern P32F(u32 *) g_HudOT;

#define OT_TERMINATOR ((u32 *)PSX_OT_TERMINATOR)

#ifdef PRES_DRAW
extern int g_pres_walk_nd; /* pres_draw.c: the records' mode of the presenter's list */
#else
extern int g_psx_walk_nd; /* walk.c: ... of the game's */
#endif

#if SPYRO_MEM_AUDIT
#include "psx_mem.h"
/* decisions D106: every primitive the linked list reaches, through the
 * walk's decode (psx_mem.h), so the audit sees each one outside overlay
 * space. */
static void *audit_list(void *head) {
  const u32 *p = head;
  while ((*p & 0xFFFFFFu) != 0xFFFFFFu)
    p = (const u32 *)MEM_OT_NEXT(*p);
  return head;
}
#else
#define audit_list(head) (head)
#endif

/* sh to, 0(from); sb to >> 16, 2(from): the PS1 link, leaving the length byte. */
static void link24(u32 *from, void *to) {
  unsigned char *p = (unsigned char *)from;
  u32 a = (u32)(uintptr_t)P32_ENC(to);
  p[0] = (unsigned char)a;
  p[1] = (unsigned char)(a >> 8);
  p[2] = (unsigned char)(a >> 16);
}

/* terrain_gpu=1, 2 and 3 (#355): the table of the list being linked (native_draw.h),
 * started, a bucket's first packet noted, and handed to the walk with the
 * records' mode nd_list_linked has just set; it needs native_draw's. */
static OtSlots *slots_begin(void) {
  OtSlots *const t = OT_SLOTS_NOW();
  if (!t)
    return NULL;
  if (t->linked) /* no terrain since the last list */
    t->bad = 0, t->lo = t->hi = t->gpu = 0;
  t->linked = 1;
  t->n = t->has_hud = 0;
  return t;
}

static inline void slots_note(OtSlots *t, u32 head, u32 slot) {
  if (!t)
    return;
  if (t->n == OT_SLOTS_MAX) {
    t->bad = 1;
    return;
  }
  t->b[t->n].head = head & 0xFFFFFFu;
  t->b[t->n++].slot = slot;
}

static inline void slots_hud(OtSlots *t, u32 head) {
  if (t)
    t->has_hud = 1, t->hud = head & 0xFFFFFFu;
}

static void slots_end(OtSlots *t) {
  if (!t)
    return;
#ifdef PRES_DRAW
  if (g_pres_walk_nd)
    g_pres_walk_nd |= 3 << ND_WALK_SLOTS;
#else
  if (g_psx_walk_nd)
    g_psx_walk_nd |= (g_ot_slots_cur + 1) << ND_WALK_SLOTS;
  g_ot_slots_cur ^= 1;
#endif
}

/* func_80016784: link the OT's buckets (highest first), then the HUD OT,
 * then the terminator; clears every bucket. Returns the head for DrawOTag. */
void *func_80016784(int size) {
  u32 *base = P32_GET(g_WorldOT), *at = base + size * 2, *hud = P32_GET(g_HudOT);
  u32 *tail, *head, *next;
  OtSlots *ts;

  nd_list_linked();
  ts = slots_begin();
  for (;;) {
    if (at == base) {
      /* World OT empty: draw the HUD OT alone. */
      tail = (u32 *)P32_DEC((uintptr_t)hud[0]);
      head = (u32 *)P32_DEC((uintptr_t)hud[1]);
      hud[0] = 0;
      if (!tail)
        return OT_TERMINATOR;
      slots_hud(ts, hud[1]);
      slots_end(ts);
      hud[1] = 0;
      link24(tail, OT_TERMINATOR);
      return audit_list(head);
    }
    tail = (u32 *)P32_DEC((uintptr_t)at[-2]);
    at -= 2;
    if (tail)
      break;
  }
  head = (u32 *)P32_DEC((uintptr_t)at[1]);
  slots_note(ts, at[1], (u32)(at - base) / 2);
  at[0] = 0;
  at[1] = 0;
  while (at != base) {
    next = (u32 *)P32_DEC((uintptr_t)at[-1]);
    at -= 2;
    if (!next)
      continue;
    slots_note(ts, at[1], (u32)(at - base) / 2);
    link24(tail, next);
    tail = (u32 *)P32_DEC((uintptr_t)at[0]);
    at[1] = 0;
    at[0] = 0;
  }
  if (hud[1]) {
    slots_hud(ts, hud[1]);
    link24(tail, (void *)P32_DEC((uintptr_t)hud[1]));
    tail = (u32 *)P32_DEC((uintptr_t)hud[0]);
    hud[1] = 0;
    hud[0] = 0;
  }
  link24(tail, OT_TERMINATOR);
  slots_end(ts);
  return audit_list(head);
}

/* func_800168A0: append a primitive to world OT bucket pOTIndex. */
void func_800168A0(void *pPoly, int pOTIndex) {
  u32 *bucket = P32_GET(g_WorldOT) + pOTIndex * 2;
  u32 *tail = (u32 *)P32_DEC((uintptr_t)bucket[0]);
  bucket[0] = (u32)(uintptr_t)P32_ENC(pPoly);
  if (tail)
    link24(tail, pPoly);
  else
    bucket[1] = (u32)(uintptr_t)P32_ENC(pPoly);
}

/* func_800168DC: append a primitive to the HUD OT. Only C code calls it,
 * with 2D primitives: widescreen keeps their shape (present.c). */
void func_800168DC(void *pPoly) {
  u32 *tail = (u32 *)P32_DEC((uintptr_t)P32_GET(g_HudOT)[0]);
  port_present_note_2d(pPoly);
  P32_GET(g_HudOT)[0] = (u32)(uintptr_t)P32_ENC(pPoly);
  if (tail)
    link24(tail, pPoly);
  else
    P32_GET(g_HudOT)[1] = (u32)(uintptr_t)P32_ENC(pPoly);
}
