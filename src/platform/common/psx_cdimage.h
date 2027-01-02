/* The game's disc read straight from a raw disc image in the data folder
 * (src/platform/common/cdimage.c, decisions D60): a .cue and its .bin, or a
 * bare .bin/.img, 2352- or 2448-byte sectors, any pregap. Its ISO9660
 * directory gives libcd the same file table as tools/extract_disc.py's
 * manifest.json. Plain C and stdio, for every host. */
#ifndef PSX_CDIMAGE_H
#define PSX_CDIMAGE_H

/* The sector reader, sniffing, directory walk and SHA-1 are Encore's disc
 * image layer (enc_dimg, third_party/encore/core, D108);
 * cdimage.c keeps the image search, the messages and the disc check. */
#include "../../../third_party/encore/core/include/encore/discimage.h"
#include "psx_region.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Why the disc couldn't be opened (psx_cd_error). */
enum {
  PSX_CD_OK,
  PSX_CD_ERR_NOT_FOUND,  /* no manifest.json and no disc image */
  PSX_CD_ERR_ISO,        /* a 2048-byte .iso: the XA music is gone */
  PSX_CD_ERR_CONVERT,    /* .chd, .pbp, .ecm: convert to bin/cue first */
  PSX_CD_ERR_WRONG_DISC, /* another game or release, or a bad dump */
  PSX_CD_ERR_BAD_IMAGE,  /* unreadable, damaged or cut short */
  PSX_CD_ERR_MANIFEST,   /* manifest.json there but unreadable */
  PSX_CD_ERR_NOT_SUPPORTED, /* a known release not run yet: JP (D132; PAL runs, D154) */
};

typedef struct {
  int code;        /* PSX_CD_* */
  char title[40];  /* a few words, upper case fits the menu panel */
  char text[512];  /* plain sentences; '\n' starts a new line */
} PsxCdError;

/* After psx_cd_open (psx_hooks.h) returns non-zero: why, for the log and the
 * screen. code is PSX_CD_OK after a successful open. */
const PsxCdError *psx_cd_error(void);

/* What the last psx_cd_open opened: "files" (manifest.json) or the image's
 * path. */
const char *psx_cd_source(void);

/* WAD.WAD is hashed only when a marker path is set: the first open of an
 * image hashes it, and on a match writes the marker (the image's name, size
 * and modification time); later opens of the same image skip the hash.
 * SCUS_942.28 is hashed on every open. progress (may be NULL) is called
 * during the WAD.WAD hash with 0..100. Set before psx_cd_open. */
void psx_cd_set_verify(const char *marker_path, void (*progress)(int percent));

/* Disc reads so far (both backends): calls that went to the file system,
 * bytes they returned, and the time they took when a clock is set; and the
 * CdReads completed, with the time the game thread spent completing them
 * (waiting for cd_native's worker, D93). */
typedef struct {
  unsigned reads, kbytes;
  unsigned long long us;
  unsigned loads;
  unsigned long long wait_us;
} PsxCdIo;
void psx_cd_set_clock(unsigned long long (*now_us)(void));
void psx_cd_io(PsxCdIo *out);

/* Game thread only. Take and reset completions since the previous call,
 * independently of PsxCdIo. The first longest wait identifies the read.
 * With async reads this measures time spent finishing, not time in flight. */
typedef struct {
  unsigned loads;
  unsigned long long wait_us, longest_us;
  int lba, sectors;
} PsxCdWait;
void psx_cd_wait_take(PsxCdWait *out);

/* ---- cdimage.c, used by libcd.c ---- */

typedef struct {
  char path[128]; /* "WAD.WAD", "S0/CRASH.EXE" */
  int lba, size;  /* size: the directory's, 2048 bytes a sector */
  int xa;         /* Form 2 / interleaved: read as 2336-byte raw sectors */
} PsxCdImageFile;

/* Looks for an image in dir, opens it, walks its ISO9660 directory and
 * checks it is a release the region table knows (psx_region.h, D132), whose
 * region it puts in g_Region. On success returns 0 and the file table (sorted by
 * LBA, malloc'd, the caller frees it); otherwise fills *err. */
int psx_cdimage_open(const char *dir, PsxCdImageFile **files, int *nfiles, PsxCdError *err);
void psx_cdimage_close(void);
const char *psx_cdimage_path(void);
/* The open image's sector size (2352 or 2448) and first LBA */
void psx_cdimage_layout(int *sector, int *base);
/* The Vita only, and only for an unsafe app (-DSPYRO_UNSAFE=ON), which can
 * read them: 1 has psx_cdimage_open look, when the data folder holds nothing
 * usable, for the digital copy where the PlayStation Store installed it
 * (<root>pspemu/PSP/GAME/<ID>/EBOOT.PBP). 0, the default: only the data
 * folder is searched, nothing outside it is opened, and the messages name
 * the data folder alone. Set before psx_cd_open. */
void psx_cdimage_scan_installed(int on);
/* The digital copy (psx_pbp.h, D157) when the open "image" is a PS1
 * Classic's EBOOT.PBP, else NULL. Its sectors come from psx_cdimage_read as
 * an image's; another thread reads it through psx_pbp_clone. */
struct PsxPbp;
struct PsxPbp *psx_cdimage_pbp(void);
/* The game thread's handle's counts (psx_pbp.h; zeros without a copy): the
 * open, the hashes and the sector reads the worker doesn't serve (D158). */
#include "psx_pbp.h"
void psx_cdimage_pbp_stats(PsxPbpStats *out);

/* n bytes from offset off of the 2352-byte raw sector at lba (off 16: the
 * subheader, 24: Form 1 data). Returns n, or -1 past the end of the image. */
int psx_cdimage_read(int lba, int off, void *buf, int n);

/* r's executable has SHA-1 exe_sha1 (hex): 0 and g_Region = r's region if
 * it is r's release and r is supported; otherwise fills *err ("WRONG VERSION
 * OF THE GAME", or "NOT SUPPORTED YET" with g_Region set). Both backends'
 * check (D132). */
int psx_cd_check_release(const PsxRegion *r, const char *exe_sha1, PsxCdError *err);

/* SHA-1, for the disc check and the tests: Encore's (D108). */
typedef EncSha1 PsxSha1;
#define psx_sha1_init enc_sha1_init
#define psx_sha1_update enc_sha1_update
#define psx_sha1_hex enc_sha1_hex

/* libcd.c's I/O accounting, for cdimage.c's reads */
void psx_cd_io_add(unsigned bytes, unsigned long long t0);
unsigned long long psx_cd_now(void);

#ifdef __cplusplus
}
#endif

#endif
