/* The bug-report recorder's input log (issue #339): what the game's pad
 * buffer held, vblank by vblank, kept as changes, so a report can replay the
 * session on the deterministic linux32 host (tools/bugrep_replay.py). The
 * platform calls psx_bugrep_pad once a vblank with the 8 bytes it filled in,
 * psx_bugrep_steps when one VSync(0) ran more than one vblank (real time,
 * a late tick), and psx_bugrep_note for anything a replay can't follow (a
 * setting changed, a state loaded). Nothing here knows the platform: the
 * writer takes a stdio FILE.
 *
 * Memory: events in blocks, at most the cap given to psx_bugrep_init; when
 * the cap is reached the oldest block goes (the log is then a ring, no
 * longer from boot, and a report says so). */
#ifndef PSX_BUGREP_H
#define PSX_BUGREP_H

#include <stdint.h>
#include <stdio.h>

#ifdef __cplusplus
extern "C" {
#endif

/* on: record from now; cap_kb: the most memory the events may take. */
void psx_bugrep_init(int on, int cap_kb);
int psx_bugrep_on(void);

/* Once a vblank, after the pad buffer was filled for `vblank`: p is the
 * game's port-1 buffer (status, id, buttons low, high, rx, ry, lx, ly), or
 * NULL when nothing was filled (the game's pad communication off). */
void psx_bugrep_pad(int vblank, const unsigned char *p);

/* VSync(0) ran n > 1 vblanks, the first of them `vblank` (real time). */
void psx_bugrep_steps(int vblank, int n);

/* A line for the report's notes (at most PSX_BUGREP_NOTES are kept, the
 * later ones counted). */
#define PSX_BUGREP_NOTES 32
void psx_bugrep_note(int vblank, const char *fmt, ...)
#if defined(__GNUC__)
    __attribute__((format(printf, 2, 3)))
#endif
    ;

typedef struct {
  unsigned events;     /* pad changes and steps kept */
  unsigned dropped;    /* events dropped from the front (the cap) */
  unsigned bytes;      /* memory the blocks take */
  int first_vblank;    /* the first event's vblank, -1 none */
  int from_boot;       /* the log starts at the first vblank */
  unsigned steps;      /* VSync calls that ran more than one vblank */
  int pad_types;       /* the pad ids seen, a bit each: 1 digital (0x41), 2 analog (0x73) */
  unsigned notes;      /* notes made (more than PSX_BUGREP_NOTES are counted only) */
  unsigned long long work; /* psx_bugrep_pad calls, for the counter line */
} PsxBugrepStats;
void psx_bugrep_stats(PsxBugrepStats *st);

/* The log from `from` to `to` (vblanks, inclusive) as a pad script in the
 * linux32 host's --pad format (and the Vita's pad=): "<vblank> <buttons>"
 * lines with the sticks as lx=/ly=/rx=/ry= when off centre. The first line
 * gives the buttons held at `from`. Returns the number of lines. */
int psx_bugrep_write_pad(FILE *f, int from, int to);

/* The late VSyncs from `from` to `to` as "V:N" (N more vblanks at V, the
 * host's --hitch), one a line. Returns how many. */
int psx_bugrep_write_steps(FILE *f, int from, int to);

/* The notes, one a line ("<vblank> <text>"). */
void psx_bugrep_write_notes(FILE *f);

#ifdef __cplusplus
}
#endif

#endif
