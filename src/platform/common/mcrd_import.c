/* Memory-card import (issue #337, D306; psx_mcrd_import.h). A card file in
 * another player's format is read, never written: its container's header
 * checked (a .vmp's signature too), the card's own directory walked as the
 * nocash PSX specs describe it, and the game's save file copied out into the
 * port's card folder, which libmcrd.c serves as port A.
 *
 * The containers' sizes, header lengths and magics follow OpenPete's
 * core/host/memcard.c (k_containers, commit 8bc1e67, MIT; see
 * THIRD_PARTY_NOTICES.md and docs/translation-log.md). OpenPete loads them
 * read-only and does not check a .vmp's signature; the check here is the
 * PS1 Classics' HMAC-SHA1 as public tools (vita-mcr2vmp, pop-fe) compute it:
 * a 64-byte key built from the header's seed with AES-128, over the whole
 * file with the signature's 20 bytes zeroed. */
#if defined(__linux__) && defined(__i386__)
/* A directory offset or inode can exceed 32 bits even for a tiny card.
 * Use the wide readdir and stat interfaces so the scan reaches every entry. */
#define _FILE_OFFSET_BITS 64
#endif

#include "psx_mcrd_import.h"
#include "psx_aes128.h"

#include "psx_cdimage.h" /* psx_sha1_*: Encore's SHA-1 */

#include <dirent.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/types.h>
#ifdef _WIN32
#include <direct.h>
#define mkdir(path, mode) _mkdir(path)
#endif

#define GME_HEADER 3904
#define VGS_HEADER 64
#define VMP_HEADER 0x80
#define VMP_SEED 0x0C
#define VMP_MAC 0x20
#define FRAME 128
#define SAVE_SLOT 0x600
#define SAVE_SLOTS_AT 0x200
#define SAVE_SUM_AT 0x58C

static const unsigned char k_vmp_key[16] = {0xAB, 0x5A, 0xBC, 0x9F, 0xC1, 0xF4, 0x9D, 0xE6,
                                            0xA0, 0x51, 0xDB, 0xAE, 0xFA, 0x51, 0x88, 0x59};
static const unsigned char k_vmp_iv[16] = {0xB3, 0x0F, 0xFE, 0xED, 0xB7, 0xDC, 0x5E, 0xB7,
                                           0x13, 0x3D, 0xA6, 0x0D, 0x1B, 0x6B, 0x2C, 0xDC};

const char *psx_card_format_name(PsxCardFormat f) {
  switch (f) {
  case PSX_CARD_RAW: return "a raw card image";
  case PSX_CARD_GME: return "a DexDrive .gme";
  case PSX_CARD_VGS: return "a VGS .mem";
  case PSX_CARD_VMP: return "a PS1 Classics .vmp";
  default: return "not a memory card";
  }
}

const char *psx_mcrd_import_error(int code) {
  switch (code) {
  case PSX_IMP_OK: return "imported";
  case PSX_IMP_FORMAT: return "not a memory card file of a known format";
  case PSX_IMP_MAC: return "its signature does not match (the .vmp was changed or damaged)";
  case PSX_IMP_CARD: return "the card's header or directory is damaged";
  case PSX_IMP_NO_SAVE: return "no Spyro save on it";
  case PSX_IMP_BAD_SAVE: return "the Spyro save on it is damaged";
  case PSX_IMP_EXISTS: return "a save is already there, left as it is";
  default: return "a file could not be read or written";
  }
}

static unsigned rd16(const unsigned char *p) { return p[0] | (unsigned)p[1] << 8; }
static unsigned rd32(const unsigned char *p) {
  return p[0] | (unsigned)p[1] << 8 | (unsigned)p[2] << 16 | (unsigned)p[3] << 24;
}

static void sha1_bytes(PsxSha1 *s, unsigned char out[20]) {
  char hex[41];
  int i;
  psx_sha1_hex(s, hex);
  for (i = 0; i < 20; i++) {
    char two[3] = {hex[i * 2], hex[i * 2 + 1], 0};
    out[i] = (unsigned char)strtoul(two, NULL, 16);
  }
}

void psx_vmp_mac(const unsigned char *vmp, unsigned char mac[20]) {
  static const unsigned char zero[20];
  const unsigned char *seed = vmp + VMP_SEED;
  unsigned char key[64], pad[64], dec[16], enc[16], inner[20];
  PsxAes128 aes;
  PsxSha1 s;
  int i;
  /* the HMAC key: the seed's first block decrypted and whitened with the IV,
   * then its first block encrypted, mixed with the seed's last 4 bytes, 4
   * bytes kept; the rest zero */
  psx_aes128_init(&aes, k_vmp_key);
  psx_aes128_decrypt(&aes, seed, dec);
  psx_aes128_encrypt(&aes, seed, enc);
  memset(key, 0, sizeof key);
  for (i = 0; i < 16; i++)
    key[i] = dec[i] ^ k_vmp_iv[i];
  for (i = 0; i < 4; i++)
    key[16 + i] = enc[i] ^ seed[16 + i];
  /* HMAC-SHA1 over the file with the signature zeroed */
  for (i = 0; i < 64; i++)
    pad[i] = key[i] ^ 0x36;
  psx_sha1_init(&s);
  psx_sha1_update(&s, pad, 64);
  psx_sha1_update(&s, vmp, VMP_MAC);
  psx_sha1_update(&s, zero, 20);
  psx_sha1_update(&s, vmp + VMP_MAC + 20, VMP_HEADER + PSX_CARD_SIZE - (VMP_MAC + 20));
  sha1_bytes(&s, inner);
  for (i = 0; i < 64; i++)
    pad[i] = key[i] ^ 0x5C;
  psx_sha1_init(&s);
  psx_sha1_update(&s, pad, 64);
  psx_sha1_update(&s, inner, 20);
  sha1_bytes(&s, mac);
}

int psx_card_unwrap(const unsigned char *file, long size, unsigned char *card,
                    PsxCardFormat *fmt) {
  static const struct {
    PsxCardFormat f;
    long header;
    const char *magic;
    size_t magic_len;
  } k[] = {
      {PSX_CARD_GME, GME_HEADER, "123-456-STD", 11},
      {PSX_CARD_VGS, VGS_HEADER, "VgsM", 4},
      {PSX_CARD_VMP, VMP_HEADER, "\0PMV", 4},
      {PSX_CARD_RAW, 0, "MC", 2},
  };
  size_t i;
  *fmt = PSX_CARD_NONE;
  for (i = 0; i < sizeof k / sizeof *k; i++) {
    if (size != k[i].header + PSX_CARD_SIZE || memcmp(file, k[i].magic, k[i].magic_len) != 0)
      continue;
    *fmt = k[i].f;
    if (k[i].f == PSX_CARD_VMP) {
      unsigned char mac[20];
      if (rd32(file + 4) != VMP_HEADER)
        return PSX_IMP_FORMAT;
      psx_vmp_mac(file, mac);
#ifndef PSX_MCRD_IMPORT_MUTANT /* tests/mcrd_import's mutant: the signature not compared */
      if (memcmp(mac, file + VMP_MAC, 20) != 0)
        return PSX_IMP_MAC;
#endif
    }
    memcpy(card, file + k[i].header, PSX_CARD_SIZE);
    return PSX_IMP_OK;
  }
  return PSX_IMP_FORMAT;
}

static int frame_ok(const unsigned char *f) {
  unsigned char x = 0;
  int i;
  for (i = 0; i < FRAME - 1; i++)
    x ^= f[i];
  return x == f[FRAME - 1];
}

int psx_card_find_file(const unsigned char *card, const char *name, unsigned char *out, int cap,
                       int *bytes) {
  int b, first = -1;
  if (card[0] != 'M' || card[1] != 'C' || !frame_ok(card))
    return PSX_IMP_CARD;
  for (b = 1; b < 16; b++) {
    const unsigned char *e = card + b * FRAME;
    char ename[22];
    if ((rd32(e) & 0xFF) != 0x51)
      continue;
    memcpy(ename, e + 0x0A, 21);
    ename[21] = 0;
    if (strcmp(ename, name) == 0) {
      first = b;
      break;
    }
  }
  if (first < 0)
    return PSX_IMP_NO_SAVE;
  {
    const unsigned char *e = card + first * FRAME;
    unsigned size = rd32(e + 4);
    int nblocks = (int)(size / PSX_CARD_BLOCK), k;
    if (!frame_ok(e) || size == 0 || size % PSX_CARD_BLOCK || nblocks > 15 ||
        (int)size > cap)
      return PSX_IMP_CARD;
    b = first;
    for (k = 0; k < nblocks; k++) {
      unsigned state, next;
      e = card + b * FRAME;
      state = rd32(e) & 0xFF;
      next = rd16(e + 8);
      if (!frame_ok(e) || (k > 0 && state != 0x52 && state != 0x53))
        return PSX_IMP_CARD;
      memcpy(out + k * PSX_CARD_BLOCK, card + b * PSX_CARD_BLOCK, PSX_CARD_BLOCK);
      if (k == nblocks - 1) {
        if (next != 0xFFFF)
          return PSX_IMP_CARD;
      } else {
        if (next > 14)
          return PSX_IMP_CARD;
        b = (int)next + 1;
      }
    }
    *bytes = (int)size;
  }
  return PSX_IMP_OK;
}

int psx_card_check_spyro_save(const unsigned char *save, int bytes) {
  int i, j;
  if (bytes < SAVE_SLOTS_AT + 3 * SAVE_SLOT || save[0] != 'S' || save[1] != 'C')
    return PSX_IMP_BAD_SAVE;
  for (i = 0; i < 3; i++) {
    const unsigned char *s = save + SAVE_SLOTS_AT + i * SAVE_SLOT;
    unsigned sum = 0; /* SaveChecksum (save_file.c): the bytes before the checksum, summed */
    for (j = 0; j < SAVE_SUM_AT; j++)
      sum += s[j];
    if (sum != rd32(s + SAVE_SUM_AT))
      return PSX_IMP_BAD_SAVE;
  }
  return PSX_IMP_OK;
}

static int read_whole(const char *path, unsigned char **data, long *size) {
  FILE *f = fopen(path, "rb");
  long n;
  *data = NULL;
  if (!f)
    return PSX_IMP_IO;
  if (fseek(f, 0, SEEK_END) != 0 || (n = ftell(f)) < 0 || fseek(f, 0, SEEK_SET) != 0) {
    fclose(f);
    return PSX_IMP_IO;
  }
  /* every known format is the card and a header of at most 3,904 bytes */
  if (n < PSX_CARD_SIZE || n > PSX_CARD_SIZE + GME_HEADER) {
    fclose(f);
    *size = n;
    return PSX_IMP_FORMAT;
  }
  if (!(*data = malloc((size_t)n)) || fread(*data, 1, (size_t)n, f) != (size_t)n) {
    free(*data);
    *data = NULL;
    fclose(f);
    return PSX_IMP_IO;
  }
  fclose(f);
  *size = n;
  return PSX_IMP_OK;
}

static int file_exists(const char *path) {
  struct stat st;
  return stat(path, &st) == 0;
}

int psx_mcrd_import_file(const char *src, const char *card_dir, const char *name, char *msg,
                         size_t n) {
  unsigned char *data = NULL, *card = NULL, *save = NULL;
  long size = 0;
  int bytes = 0, r;
  PsxCardFormat fmt = PSX_CARD_NONE;
  char dst[700], tmp[720];
  snprintf(dst, sizeof dst, "%s/%s", card_dir, name);
  if (file_exists(dst)) {
    r = PSX_IMP_EXISTS;
    goto done;
  }
  if ((r = read_whole(src, &data, &size)) != PSX_IMP_OK)
    goto done;
  card = malloc(PSX_CARD_SIZE);
  save = malloc(15 * PSX_CARD_BLOCK);
  if (!card || !save) {
    r = PSX_IMP_IO;
    goto done;
  }
  if ((r = psx_card_unwrap(data, size, card, &fmt)) != PSX_IMP_OK ||
      (r = psx_card_find_file(card, name, save, 15 * PSX_CARD_BLOCK, &bytes)) != PSX_IMP_OK ||
      (r = psx_card_check_spyro_save(save, bytes)) != PSX_IMP_OK)
    goto done;
  {
    /* a new name first, so a failed write leaves no half save under the game's */
    FILE *f;
    mkdir(card_dir, 0777);
    snprintf(tmp, sizeof tmp, "%s.import", dst);
    if (!(f = fopen(tmp, "wb"))) {
      r = PSX_IMP_IO;
      goto done;
    }
    if (fwrite(save, 1, (size_t)bytes, f) != (size_t)bytes || fclose(f) != 0 ||
        rename(tmp, dst) != 0) {
      remove(tmp);
      r = PSX_IMP_IO;
      goto done;
    }
  }
done:
  if (msg && n) {
    if (r == PSX_IMP_OK)
      snprintf(msg, n, "memory card: imported %s (%d blocks) from %s (%s) into %s", name,
               bytes / PSX_CARD_BLOCK, src, psx_card_format_name(fmt), card_dir);
    else
      snprintf(msg, n, "memory card: %s not imported: %s", src, psx_mcrd_import_error(r));
  }
  free(data);
  free(card);
  free(save);
  return r;
}

static int is_card_name(const char *s) {
  static const char *const ext[] = {".vmp", ".gme", ".mem", ".mcr", ".mcd"};
  size_t len = strlen(s), i, j;
  if (len < 5 || s[0] == '.')
    return 0;
  for (i = 0; i < sizeof ext / sizeof *ext; i++) {
    for (j = 0; j < 4; j++) {
      char c = s[len - 4 + j];
      if (c >= 'A' && c <= 'Z')
        c = (char)(c - 'A' + 'a');
      if (c != ext[i][j])
        break;
    }
    if (j == 4)
      return 1;
  }
  return 0;
}

static int cmp_names(const void *a, const void *b) {
  return strcmp((const char *)a, (const char *)b);
}

/* Up to 32 card files of one folder, in name order, so the pick is the same every start */
enum { MAX_CARDS = 32, NAME_MAX_ = 256 };

int psx_mcrd_import_dir(const char *dir, const char *card_dir, const char *name, char *msg,
                        size_t n) {
  char (*names)[NAME_MAX_];
  int count = 0, i, r = PSX_IMP_NO_SAVE, best = PSX_IMP_NO_SAVE;
  DIR *d;
  struct dirent *e;
  if (msg && n)
    msg[0] = 0;
  if (!(d = opendir(dir)))
    return PSX_IMP_NO_SAVE;
  if (!(names = malloc(sizeof *names * MAX_CARDS))) {
    closedir(d);
    return PSX_IMP_IO;
  }
  while ((e = readdir(d)) && count < MAX_CARDS)
    if (is_card_name(e->d_name) && strlen(e->d_name) < NAME_MAX_)
      snprintf(names[count++], NAME_MAX_, "%s", e->d_name);
  closedir(d);
  qsort(names, (size_t)count, sizeof *names, cmp_names);
  for (i = 0; i < count; i++) {
    char path[600], line[900];
    snprintf(path, sizeof path, "%s/%s", dir, names[i]);
    r = psx_mcrd_import_file(path, card_dir, name, line, sizeof line);
    if (r == PSX_IMP_EXISTS || r == PSX_IMP_OK) {
      best = r;
      if (msg && n)
        snprintf(msg, n, "%s", line);
      break;
    }
    /* a refused card is said once; the next one may still hold the save */
    fprintf(stderr, "%s\n", line);
    if (best == PSX_IMP_NO_SAVE)
      best = r;
  }
  free(names);
  return best;
}

static int s_installed;
void psx_mcrd_import_installed(int on) { s_installed = on != 0; }
int psx_mcrd_import_installed_on(void) { return s_installed; }

int psx_mcrd_import_pspemu(const char *card_dir, const char *name, char *msg, size_t n) {
#ifdef __vita__
  /* the PS1 Classics keep each game's two cards as SCEVMC0.VMP and SCEVMC1.VMP
   * in a SAVEDATA folder named for the game; every folder is looked at, as the
   * name differs by release and store */
  static const char *const roots[] = {"ux0:", "uma0:", "imc0:", "xmc0:", "ur0:", "grw0:"};
  int i, r = PSX_IMP_NO_SAVE;
  if (msg && n)
    msg[0] = 0;
  if (!s_installed)
    return PSX_IMP_NO_SAVE;
  for (i = 0; i < (int)(sizeof roots / sizeof *roots); i++) {
    char dir[64];
    DIR *d;
    struct dirent *e;
    snprintf(dir, sizeof dir, "%spspemu/PSP/SAVEDATA", roots[i]);
    if (!(d = opendir(dir)))
      continue;
    while ((e = readdir(d))) {
      int c;
      if (e->d_name[0] == '.')
        continue;
      for (c = 0; c < 2; c++) {
        char path[512], line[900];
        snprintf(path, sizeof path, "%s/%s/SCEVMC%d.VMP", dir, e->d_name, c);
        if (!file_exists(path))
          continue;
        r = psx_mcrd_import_file(path, card_dir, name, line, sizeof line);
        if (r == PSX_IMP_OK || r == PSX_IMP_EXISTS) {
          if (msg && n)
            snprintf(msg, n, "%s", line);
          closedir(d);
          return r;
        }
        if (r != PSX_IMP_NO_SAVE)
          fprintf(stderr, "%s\n", line);
      }
    }
    closedir(d);
  }
  return PSX_IMP_NO_SAVE;
#else
  (void)card_dir;
  (void)name;
  if (msg && n)
    msg[0] = 0;
  return PSX_IMP_NO_SAVE;
#endif
}
