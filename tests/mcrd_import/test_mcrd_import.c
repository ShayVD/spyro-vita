/* Memory-card import (src/platform/common/mcrd_import.c, issue #337).
 * Every card here is made by the test: a formatted card with another game's
 * two-block file and a Spyro save of three slots with good checksums, wrapped
 * as a raw .mcr, a DexDrive .gme, a VGS .mem and a PS1 Classics .vmp signed
 * by psx_vmp_mac, whose algorithm is pinned by a known answer computed apart
 * from this code. Each is copied into a data folder, imported through
 * libmcrd.c as the game's first card call does it, and read back with
 * MemCardReadFile as the title screen reads it. Damaged ones are refused and
 * leave nothing behind; the source files are never changed.
 *   test_mcrd_import WORK_DIR */
#include "psx_mcrd_import.h"
#include "psx_region.h"

#include <encore/discimage.h>

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>

/* libmcrd.c's */
void psx_mcrd_set_root(const char *dir);
int MemCardAccept(int chan);
int MemCardSync(int mode, int *cmds, int *rslt);
int MemCardReadFile(int chan, char *file, unsigned int *adrs, int ofs, int bytes);

static int s_fail;
static char s_work[400];

#define CHECK(cond, ...)                                                                           \
  do {                                                                                             \
    if (!(cond)) {                                                                                 \
      printf("  FAIL: ");                                                                          \
      printf(__VA_ARGS__);                                                                         \
      printf("\n");                                                                                \
      s_fail++;                                                                                    \
    }                                                                                              \
  } while (0)

static const char *code_name(int r) {
  switch (r) {
  case PSX_IMP_OK: return "PSX_IMP_OK";
  case PSX_IMP_FORMAT: return "PSX_IMP_FORMAT";
  case PSX_IMP_MAC: return "PSX_IMP_MAC";
  case PSX_IMP_CARD: return "PSX_IMP_CARD";
  case PSX_IMP_NO_SAVE: return "PSX_IMP_NO_SAVE";
  case PSX_IMP_BAD_SAVE: return "PSX_IMP_BAD_SAVE";
  case PSX_IMP_EXISTS: return "PSX_IMP_EXISTS";
  default: return "PSX_IMP_IO";
  }
}

static void expect(const char *what, int want, int got) {
  if (want != got) {
    printf("  FAIL: %s: want %d (%s) got %d (%s)\n", what, want, code_name(want), got,
           code_name(got));
    s_fail++;
  }
}

static unsigned s_rng = 0x1234567;
static unsigned char rnd(void) {
  s_rng = s_rng * 1103515245u + 12345u;
  return (unsigned char)(s_rng >> 16);
}

static void wr32(unsigned char *p, unsigned v) {
  p[0] = (unsigned char)v;
  p[1] = (unsigned char)(v >> 8);
  p[2] = (unsigned char)(v >> 16);
  p[3] = (unsigned char)(v >> 24);
}

static void frame_sum(unsigned char *f) {
  unsigned char x = 0;
  int i;
  for (i = 0; i < 127; i++)
    x ^= f[i];
  f[127] = x;
}

/* A Spyro save file of one block: the "SC" header and three slots, each
 * with SaveChecksum's sum at 0x58C */
static void make_save(unsigned char *save) {
  int i, j;
  for (i = 0; i < 0x2000; i++)
    save[i] = rnd();
  save[0] = 'S';
  save[1] = 'C';
  save[2] = 0x11; /* one icon frame */
  save[3] = 1;    /* one block */
  for (i = 0; i < 3; i++) {
    unsigned char *s = save + 0x200 + i * 0x600;
    unsigned sum = 0;
    for (j = 0; j < 0x58C; j++)
      sum += s[j];
    wr32(s + 0x58C, sum);
  }
}

static void dir_entry(unsigned char *card, int block, unsigned state, unsigned size,
                      unsigned next, const char *name) {
  unsigned char *e = card + block * 128;
  memset(e, 0, 128);
  wr32(e, state);
  wr32(e + 4, size);
  e[8] = (unsigned char)next;
  e[9] = (unsigned char)(next >> 8);
  if (name)
    memcpy(e + 0x0A, name, strlen(name));
  frame_sum(e);
}

/* A formatted card: another game's file on blocks 1-2, the save on block 3 */
static void make_card(unsigned char *card, const unsigned char *save, const char *name) {
  int b, i;
  memset(card, 0, PSX_CARD_SIZE);
  card[0] = 'M';
  card[1] = 'C';
  frame_sum(card);
  for (b = 1; b < 16; b++)
    dir_entry(card, b, 0xA0, 0, 0xFFFF, NULL);
  dir_entry(card, 1, 0x51, 2 * PSX_CARD_BLOCK, 1, "BASLUS-00000OTHER");
  dir_entry(card, 2, 0x53, 0, 0xFFFF, NULL);
  for (i = 0; i < 2 * PSX_CARD_BLOCK; i++)
    card[PSX_CARD_BLOCK + i] = rnd();
  if (save) {
    dir_entry(card, 3, 0x51, PSX_CARD_BLOCK, 0xFFFF, name);
    memcpy(card + 3 * PSX_CARD_BLOCK, save, PSX_CARD_BLOCK);
  }
}

/* The card in a container: *size set; the caller frees */
static unsigned char *wrap(PsxCardFormat f, const unsigned char *card, long *size) {
  long h = f == PSX_CARD_GME ? 3904 : f == PSX_CARD_VGS ? 64 : f == PSX_CARD_VMP ? 0x80 : 0;
  unsigned char *b = calloc(1, (size_t)(h + PSX_CARD_SIZE));
  int i;
  memcpy(b + h, card, PSX_CARD_SIZE);
  if (f == PSX_CARD_GME) {
    memcpy(b, "123-456-STD", 11);
  } else if (f == PSX_CARD_VGS) {
    memcpy(b, "VgsM", 4);
    b[4] = 1;
  } else if (f == PSX_CARD_VMP) {
    memcpy(b, "\0PMV", 4);
    wr32(b + 4, 0x80);
    for (i = 0; i < 20; i++)
      b[0x0C + i] = rnd();
    psx_vmp_mac(b, b + 0x20);
  }
  *size = h + PSX_CARD_SIZE;
  return b;
}

static void mkdirs(const char *path) {
  char p[600], *s;
  snprintf(p, sizeof p, "%s", path);
  for (s = p + 1; *s; s++)
    if (*s == '/') {
      *s = 0;
      mkdir(p, 0777);
      *s = '/';
    }
  mkdir(p, 0777);
}

static void rmtree(const char *path) {
  char cmd[700];
  snprintf(cmd, sizeof cmd, "rm -rf '%s'", path);
  if (system(cmd) != 0)
    printf("  (could not clear %s)\n", path);
}

static void write_file(const char *path, const unsigned char *b, long n) {
  FILE *f = fopen(path, "wb");
  if (!f || fwrite(b, 1, (size_t)n, f) != (size_t)n) {
    printf("  cannot write %s\n", path);
    exit(2);
  }
  fclose(f);
}

static void sha1_file(const char *path, char hex[41]) {
  unsigned char buf[4096];
  size_t n;
  EncSha1 s;
  FILE *f = fopen(path, "rb");
  enc_sha1_init(&s);
  while (f && (n = fread(buf, 1, sizeof buf, f)) > 0)
    enc_sha1_update(&s, buf, (unsigned)n);
  if (f)
    fclose(f);
  enc_sha1_hex(&s, hex);
}

static int exists(const char *path) {
  struct stat st;
  return stat(path, &st) == 0;
}

/* The title screen's read through libmcrd: Accept, then the save file */
static int game_reads(const char *root, const char *name, unsigned char *out) {
  int cmd = 0, rslt = -1;
  psx_mcrd_set_root(root);
  MemCardAccept(0);
  if (MemCardSync(1, &cmd, &rslt) != 1 || rslt != 0)
    return -1;
  MemCardReadFile(0, (char *)name, (unsigned int *)out, 0, 0x2000);
  if (MemCardSync(1, &cmd, &rslt) != 1)
    return -1;
  return rslt;
}

/* The known answer: a file of "\0PMV", header size 0x80, seed 0x10..0x23
 * and its card bytes (j * 31 + (j >> 8)) & 0xFF, signed by Python's hashlib
 * with OpenSSL's AES-128-ECB (the issue's report) */
static void test_known_answer(void) {
  static const unsigned char want[20] = {0xbe, 0x23, 0x3a, 0x46, 0xb4, 0x92, 0x97,
                                         0x61, 0x3d, 0xad, 0xdb, 0xb4, 0xe1, 0x6f,
                                         0x04, 0x1c, 0x02, 0x71, 0x9b, 0x99};
  unsigned char *b = calloc(1, 0x80 + PSX_CARD_SIZE), mac[20];
  int i;
  memcpy(b, "\0PMV", 4);
  wr32(b + 4, 0x80);
  for (i = 0; i < 20; i++)
    b[0x0C + i] = (unsigned char)(0x10 + i);
  for (i = 0; i < PSX_CARD_SIZE; i++)
    b[0x80 + i] = (unsigned char)(i * 31 + (i >> 8));
  psx_vmp_mac(b, mac);
  CHECK(memcmp(mac, want, 20) == 0, "vmp signature: not the known answer");
  /* a signature already in place does not change it (it is zeroed for the hash) */
  memcpy(b + 0x20, want, 20);
  psx_vmp_mac(b, mac);
  CHECK(memcmp(mac, want, 20) == 0, "vmp signature: depends on the signature field");
  free(b);
}

/* Each format: imported into an empty port card and read back as the game reads it */
static void test_formats(int region, const char *sub) {
  static const struct {
    PsxCardFormat f;
    const char *file;
  } k[] = {{PSX_CARD_RAW, "card.mcr"},
           {PSX_CARD_GME, "Spyro.GME"},
           {PSX_CARD_VGS, "spyro.mem"},
           {PSX_CARD_VMP, "SCEVMC0.VMP"}};
  const char *name;
  unsigned char *save = malloc(0x2000), *card = malloc(PSX_CARD_SIZE), *got = malloc(0x2000);
  size_t i;
  g_Region = region;
  name = psx_region()->card;
  make_save(save);
  make_card(card, save, name);
  for (i = 0; i < sizeof k / sizeof *k; i++) {
    char data[500], root[600], path[700], before[41], after[41], dst[800];
    long size;
    unsigned char *file = wrap(k[i].f, card, &size);
    int r;
    snprintf(data, sizeof data, "%s/%s-%d/data", s_work, sub, (int)i);
    snprintf(root, sizeof root, "%s/save%s%s", data, *psx_region()->save_dir ? "/" : "",
             psx_region()->save_dir);
    mkdirs(root);
    snprintf(path, sizeof path, "%s/%s", data, k[i].file);
    write_file(path, file, size);
    sha1_file(path, before);
    memset(got, 0, 0x2000);
    r = game_reads(root, name, got);
    CHECK(r == 0, "%s %s: the game's read after the import gave %d", sub, k[i].file, r);
    CHECK(memcmp(got, save, 0x2000) == 0, "%s %s: the save read back differs", sub, k[i].file);
    expect("the save's checks as the title screen makes them", PSX_IMP_OK,
           psx_card_check_spyro_save(got, 0x2000));
    sha1_file(path, after);
    CHECK(strcmp(before, after) == 0, "%s %s: the source card changed", sub, k[i].file);
    snprintf(dst, sizeof dst, "%s/card0/%s.import", root, name);
    CHECK(!exists(dst), "%s %s: a temporary file was left", sub, k[i].file);
    {
      PsxCardFormat f;
      unsigned char *c = malloc(PSX_CARD_SIZE);
      expect("unwrap", PSX_IMP_OK, psx_card_unwrap(file, size, c, &f));
      CHECK(f == k[i].f, "%s: format %d, want %d", k[i].file, (int)f, (int)k[i].f);
      free(c);
    }
    printf("  %s %-12s %s: imported and read back\n", sub, k[i].file,
           psx_card_format_name(k[i].f));
    free(file);
  }
  /* a card put in the save folder itself is found too */
  {
    char root[600], path[700];
    long size;
    unsigned char *file = wrap(PSX_CARD_RAW, card, &size);
    snprintf(root, sizeof root, "%s/%s-inroot/save", s_work, sub);
    mkdirs(root);
    snprintf(path, sizeof path, "%s/backup.MCD", root);
    write_file(path, file, size);
    memset(got, 0, 0x2000);
    CHECK(game_reads(root, name, got) == 0 && memcmp(got, save, 0x2000) == 0,
          "%s: a card in the save folder was not imported", sub);
    free(file);
  }
  g_Region = PSX_REGION_US;
  free(save);
  free(card);
  free(got);
}

/* Refused cards: each import fails with its reason and writes nothing */
static void test_refused(void) {
  const char *name = psx_region()->card;
  unsigned char *save = malloc(0x2000), *card = malloc(PSX_CARD_SIZE), *bad = NULL;
  char dir[500], cards[600], path[700], dst[800], msg[1000];
  long size;
  int r;
  g_Region = PSX_REGION_US;
  make_save(save);
  make_card(card, save, name);
  snprintf(dir, sizeof dir, "%s/refused", s_work);
  rmtree(dir);
  mkdirs(dir);
  snprintf(cards, sizeof cards, "%s/card0", dir);
  snprintf(dst, sizeof dst, "%s/%s", cards, name);
  snprintf(path, sizeof path, "%s/in.bin", dir);

#define REFUSE(what, want, buf, n)                                                                 \
  do {                                                                                             \
    write_file(path, buf, n);                                                                      \
    r = psx_mcrd_import_file(path, cards, name, msg, sizeof msg);                                  \
    expect(what, want, r);                                                                         \
    CHECK(!exists(dst), "%s: a save was written", what);                                           \
    printf("  refused: %-44s %s\n", what, msg);                                                    \
  } while (0)

  /* .vmp: a signature byte, a card byte, the header size */
  bad = wrap(PSX_CARD_VMP, card, &size);
  bad[0x20 + 7] ^= 0x01;
  REFUSE("vmp, a signature byte changed", PSX_IMP_MAC, bad, size);
  bad[0x20 + 7] ^= 0x01;
  bad[0x80 + 3 * PSX_CARD_BLOCK + 0x300] ^= 0x40;
  REFUSE("vmp, a save byte changed after signing", PSX_IMP_MAC, bad, size);
  bad[0x80 + 3 * PSX_CARD_BLOCK + 0x300] ^= 0x40;
  bad[0x0C] ^= 0x80;
  REFUSE("vmp, the seed changed after signing", PSX_IMP_MAC, bad, size);
  bad[0x0C] ^= 0x80;
  wr32(bad + 4, 0x40);
  REFUSE("vmp, header size 0x40", PSX_IMP_FORMAT, bad, size);
  wr32(bad + 4, 0x80);
  bad[1] = 'Q';
  REFUSE("vmp, magic \\0QMV", PSX_IMP_FORMAT, bad, size);
  bad[1] = 'P';
  REFUSE("vmp, one byte short", PSX_IMP_FORMAT, bad, size - 1);
  free(bad);
  /* .gme and .mem headers */
  bad = wrap(PSX_CARD_GME, card, &size);
  bad[4] = '7';
  REFUSE("gme, magic 123-756-STD", PSX_IMP_FORMAT, bad, size);
  free(bad);
  bad = wrap(PSX_CARD_VGS, card, &size);
  bad[0] = 'v';
  REFUSE("mem, magic vgsM", PSX_IMP_FORMAT, bad, size);
  free(bad);
  bad = calloc(1, 64 + PSX_CARD_SIZE + 1);
  memcpy(bad, "VgsM", 4);
  memcpy(bad + 64, card, PSX_CARD_SIZE);
  REFUSE("mem, one byte too many", PSX_IMP_FORMAT, bad, 64 + PSX_CARD_SIZE + 1);
  free(bad);
  /* the card inside: its header, a directory frame, the chain */
  bad = wrap(PSX_CARD_RAW, card, &size);
  bad[127] ^= 1;
  REFUSE("raw, the header frame's XOR", PSX_IMP_CARD, bad, size);
  bad[127] ^= 1;
  bad[0] = 'X';
  REFUSE("raw, no MC header", PSX_IMP_FORMAT, bad, size);
  bad[0] = 'M';
  bad[3 * 128 + 0x40] ^= 1;
  REFUSE("raw, the save's directory frame XOR", PSX_IMP_CARD, bad, size);
  bad[3 * 128 + 0x40] ^= 1;
  wr32(bad + 3 * 128 + 4, 3 * PSX_CARD_BLOCK); /* three blocks, but its chain ends at one */
  frame_sum(bad + 3 * 128);
  REFUSE("raw, a chain shorter than the size", PSX_IMP_CARD, bad, size);
  free(bad);
  /* the save itself */
  {
    unsigned char *c2 = malloc(PSX_CARD_SIZE), *s2 = malloc(0x2000);
    memcpy(s2, save, 0x2000);
    s2[0x200 + 0x600 + 0x10] ^= 1; /* slot 2's checksum no longer adds up */
    make_card(c2, s2, name);
    bad = wrap(PSX_CARD_VMP, c2, &size);
    REFUSE("vmp, a save slot's checksum", PSX_IMP_BAD_SAVE, bad, size);
    free(bad);
    memcpy(s2, save, 0x2000);
    s2[0] = 'X';
    make_card(c2, s2, name);
    bad = wrap(PSX_CARD_GME, c2, &size);
    REFUSE("gme, no SC header", PSX_IMP_BAD_SAVE, bad, size);
    free(bad);
    make_card(c2, NULL, name);
    bad = wrap(PSX_CARD_VGS, c2, &size);
    REFUSE("mem, another game's card only", PSX_IMP_NO_SAVE, bad, size);
    free(bad);
    make_card(c2, save, "BESCES-01438SPYRO");
    bad = wrap(PSX_CARD_RAW, c2, &size);
    REFUSE("raw, the PAL save on a USA run", PSX_IMP_NO_SAVE, bad, size);
    free(bad);
    free(c2);
    free(s2);
  }
  /* an existing save is never overwritten */
  {
    char before[41], after[41];
    unsigned char *other = malloc(0x2000);
    mkdirs(cards);
    make_save(other);
    write_file(dst, other, 0x2000);
    sha1_file(dst, before);
    bad = wrap(PSX_CARD_VMP, card, &size);
    write_file(path, bad, size);
    r = psx_mcrd_import_file(path, cards, name, msg, sizeof msg);
    expect("vmp onto an existing save", PSX_IMP_EXISTS, r);
    sha1_file(dst, after);
    CHECK(strcmp(before, after) == 0, "an existing save was changed");
    printf("  kept:    %-44s %s\n", "an existing save", msg);
    free(bad);
    free(other);
  }
  /* a safe app never looks in ux0:pspemu (here: no host has one) */
  CHECK(!psx_mcrd_import_installed_on(), "the pspemu scan is on by default");
  expect("pspemu with the scan off", PSX_IMP_NO_SAVE,
         psx_mcrd_import_pspemu(cards, name, msg, sizeof msg));
  free(save);
  free(card);
#undef REFUSE
}

int main(int argc, char **argv) {
  snprintf(s_work, sizeof s_work, "%s", argc > 1 ? argv[1] : "mcrd-import-work");
  rmtree(s_work);
  mkdirs(s_work);
  printf("mcrd_import: known answer\n");
  test_known_answer();
  printf("mcrd_import: USA cards\n");
  test_formats(PSX_REGION_US, "us");
  printf("mcrd_import: PAL cards (save/pal)\n");
  test_formats(PSX_REGION_PAL, "pal");
  printf("mcrd_import: refused cards\n");
  test_refused();
  if (s_fail) {
    printf("test_mcrd_import: FAILED (%d)\n", s_fail);
    return 1;
  }
  printf("test_mcrd_import: passed\n");
  return 0;
}
