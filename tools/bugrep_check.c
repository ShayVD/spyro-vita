/* A check of the bug-report recorder's input log (src/platform/common/bugrep.c,
 * issue #339), run by ctest (tools/CMakeLists.txt, bugrep_log): pad bytes
 * fed vblank by vblank must come out as the host's --pad script that fills
 * the same bytes, the late VSyncs as --hitch lines, and the cap must turn
 * the log into a ring that says it no longer starts at boot.
 * Exit 0 when all hold; it prints what it compared. */
#include "psx_bugrep.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int s_fail;

static void expect(const char *what, const char *got, const char *want) {
  if (strcmp(got, want)) {
    printf("bugrep_check: %s:\n--- got\n%s--- want\n%s", what, got, want);
    s_fail = 1;
  } else {
    printf("bugrep_check: %s: ok\n", what);
  }
}

/* the port-1 buffer for buttons (active-high) and sticks, as pad.c fills it */
static void pad(unsigned char *p, int analog, unsigned mask, int rx, int ry, int lx, int ly) {
  p[0] = 0;
  p[1] = analog ? 0x73 : 0x41;
  p[2] = (unsigned char)~mask;
  p[3] = (unsigned char)(~mask >> 8);
  p[4] = (unsigned char)rx, p[5] = (unsigned char)ry, p[6] = (unsigned char)lx, p[7] = (unsigned char)ly;
}

static void capture(char *out, size_t n, int (*fn)(FILE *, int, int), int from, int to) {
  FILE *f = tmpfile();
  size_t got;
  fn(f, from, to);
  rewind(f);
  got = fread(out, 1, n - 1, f);
  out[got] = 0;
  fclose(f);
}

int main(void) {
  unsigned char p[8];
  char buf[4096];
  PsxBugrepStats st;
  int v;

  psx_bugrep_init(1, 1); /* the smallest cap: two blocks */
  for (v = 1; v <= 100; v++) {
    if (v < 10)
      pad(p, 1, 0, 0x80, 0x80, 0x80, 0x80);
    else if (v < 20)
      pad(p, 1, 0x4000, 0x80, 0x80, 0x80, 0x80); /* cross */
    else if (v < 30)
      pad(p, 1, 0x4000 | 0x0010, 0x80, 0x80, 200, 0x80); /* cross+up, left stick right */
    else if (v == 50)
      continue; /* the game's pad communication off: nothing filled */
    else
      pad(p, 1, 0, 0x80, 0x30, 0x80, 0x80);
    psx_bugrep_pad(v, v == 50 ? NULL : p);
  }
  psx_bugrep_steps(61, 3);
  psx_bugrep_note(70, "the settings changed");

  capture(buf, sizeof buf, psx_bugrep_write_pad, 0, 100);
  expect("from boot", buf, "1 none\n10 cross\n20 up+cross+lx=200\n30 ry=48\n");
  capture(buf, sizeof buf, psx_bugrep_write_pad, 25, 100);
  expect("from vblank 25 (the buttons held first)", buf, "25 up+cross+lx=200\n30 ry=48\n");
  capture(buf, sizeof buf, psx_bugrep_write_pad, 12, 25);
  expect("vblanks 12 to 25", buf, "12 cross\n20 up+cross+lx=200\n");
  capture(buf, sizeof buf, psx_bugrep_write_pad, 40, 100);
  expect("after the last change", buf, "40 ry=48\n");
  capture(buf, sizeof buf, psx_bugrep_write_steps, 0, 100);
  expect("late VSyncs as --hitch", buf, "61:2\n");

  pad(p, 0, 0x0008, 0x80, 0x80, 0x80, 0x80); /* digital: no stick tokens */
  psx_bugrep_pad(101, p);
  capture(buf, sizeof buf, psx_bugrep_write_pad, 100, 101);
  expect("a digital pad", buf, "100 ry=48\n101 start\n");

  psx_bugrep_stats(&st);
  printf("bugrep_check: %u events, %u bytes, from_boot %d, pad types %d\n", st.events, st.bytes,
         st.from_boot, st.pad_types);
  if (st.events != 6 || !st.from_boot || st.pad_types != 3 || st.steps != 1) {
    printf("bugrep_check: stats wrong\n");
    s_fail = 1;
  }

  /* the cap: two blocks of 4096; 10,000 changes drop the oldest block */
  for (v = 200; v < 10200; v++) {
    pad(p, 1, (unsigned)(v & 1) << 14, 0x80, 0x80, 0x80, 0x80);
    psx_bugrep_pad(v, p);
  }
  psx_bugrep_stats(&st);
  printf("bugrep_check: after 10,000 more: %u events, %u dropped, first vblank %d, from_boot %d\n",
         st.events, st.dropped, st.first_vblank, st.from_boot);
  if (st.from_boot || st.dropped == 0 || st.events + st.dropped != 10006 || st.first_vblank <= 200) {
    printf("bugrep_check: the cap didn't make a ring\n");
    s_fail = 1;
  }
  capture(buf, sizeof buf, psx_bugrep_write_pad, 10197, 10199);
  expect("the ring's end", buf, "10197 cross\n10198 none\n10199 cross\n");
  printf("bugrep_check: %s\n", s_fail ? "FAILED" : "all ok");
  return s_fail;
}
