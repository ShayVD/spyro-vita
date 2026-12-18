/* Memory-card import (issue #337, D306): a card from another PS1 player's
 * format - a raw 128 KiB image (.mcr/.mcd), DexDrive .gme, VGS .mem or the
 * PSP/PS3/Vita PS1 Classics' signed .vmp - is read (never written) and the
 * game's save file on it is copied into the port's card folder
 * (libmcrd.c: <save root>/card0/<file name>). mcrd_import.c. */
#ifndef PSX_MCRD_IMPORT_H
#define PSX_MCRD_IMPORT_H

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

#define PSX_CARD_SIZE 0x20000 /* 16 blocks of 8 KiB; block 0 is the directory */
#define PSX_CARD_BLOCK 0x2000

typedef enum {
  PSX_CARD_NONE,
  PSX_CARD_RAW, /* .mcr / .mcd: the card alone */
  PSX_CARD_GME, /* DexDrive: a 3,904-byte header, "123-456-STD" */
  PSX_CARD_VGS, /* Connectix VGS: a 64-byte header, "VgsM" */
  PSX_CARD_VMP  /* PSP/PS3/Vita PS1 Classics: a 128-byte header, "\0PMV", signed */
} PsxCardFormat;

enum {
  PSX_IMP_OK = 0,
  PSX_IMP_FORMAT = -1,  /* not a card of a known format (size, magic, header size) */
  PSX_IMP_MAC = -2,     /* a .vmp whose signature does not match its contents */
  PSX_IMP_CARD = -3,    /* the card's own header or a directory frame is bad */
  PSX_IMP_NO_SAVE = -4, /* no file of the game's name on the card */
  PSX_IMP_BAD_SAVE = -5, /* the file is there but not a save the game would load */
  PSX_IMP_EXISTS = -6,  /* the port already has that save: left alone */
  PSX_IMP_IO = -7       /* a file could not be read or written */
};

const char *psx_card_format_name(PsxCardFormat f);
const char *psx_mcrd_import_error(int code);

/* The .vmp signature of a whole file (0x80 + PSX_CARD_SIZE bytes): the
 * HMAC-SHA1 its header holds at 0x20, keyed from the seed at 0x0C. */
void psx_vmp_mac(const unsigned char *vmp, unsigned char mac[20]);

/* The card inside a file of size bytes: its format by size and magic (a .vmp
 * also by its header size and signature). PSX_IMP_OK with card filled. */
int psx_card_unwrap(const unsigned char *file, long size, unsigned char *card,
                    PsxCardFormat *fmt);

/* The file called name on a card: the header frame and the file's directory
 * frames checked (their XOR bytes, the block chain); its bytes copied to out
 * (cap at least 15 blocks' worth is enough for any file), *bytes its size. */
int psx_card_find_file(const unsigned char *card, const char *name, unsigned char *out, int cap,
                       int *bytes);

/* Spyro the Dragon's save file as the title screen loads it: the "SC"
 * header, then three 0x600-byte saves at 0x200, each with its checksum. */
int psx_card_check_spyro_save(const unsigned char *save, int bytes);

/* Import name from the card file src into card_dir (created if missing):
 * written only when card_dir/name does not exist yet. msg gets one line. */
int psx_mcrd_import_file(const char *src, const char *card_dir, const char *name, char *msg,
                         size_t n);

/* Every card file (.vmp .gme .mem .mcr .mcd, any case) directly in dir, in
 * name order, until one imports. PSX_IMP_NO_SAVE when none had the save. */
int psx_mcrd_import_dir(const char *dir, const char *card_dir, const char *name, char *msg,
                        size_t n);

/* The Vita only, for an unsafe app (-DSPYRO_UNSAFE=ON, D157): 1 also looks
 * in <root>pspemu/PSP/SAVEDATA/<any>/SCEVMC0.VMP and SCEVMC1.VMP (the PS1
 * Classics' cards). 0, the default: nothing outside the data folder. */
void psx_mcrd_import_installed(int on);
int psx_mcrd_import_installed_on(void);
int psx_mcrd_import_pspemu(const char *card_dir, const char *name, char *msg, size_t n);

#ifdef __cplusplus
}
#endif

#endif
