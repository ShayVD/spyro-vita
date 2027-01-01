/* PsyQ libmcrd over a directory per card (docs/porting-plan.md §6 item 4):
 * <save root>/card0 is port A, card1 port B; each memory-card file is a host
 * file of blocks * 8 KB. Port A always has a formatted card (its directory
 * is created on first use); port B has one only if card1/ exists. Async
 * calls (Exist, Accept, ReadFile, WriteFile) complete at the next
 * MemCardSync, which reports them once and then returns -1 (idle).
 * Replaces PsyCross's LIBMCRD.C, which has no files behind it.
 * Port A's first use also imports the game's save from a card the player
 * copied next to the save folder (a .vmp, .gme, .mem or raw .mcr; an unsafe
 * Vita app also the PS1 Classics' own .vmp in ux0:pspemu), when port A has
 * none yet (mcrd_import.c, issue #337). */
#include "psx_hooks.h"
#include "psx_mcrd_import.h"
#include "psx_region.h"
#include "psx_state.h"

#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/types.h>
#ifdef _WIN32 /* the PC's Windows build (D241): mkdir takes no mode there */
#include <direct.h>
#define mkdir(path, mode) _mkdir(path)
#endif

#define McFuncExist 1
#define McFuncAccept 2
#define McFuncReadFile 3
#define McFuncWriteFile 4
#define McErrNone 0
#define McErrCardNotExist 1
#define McErrFileNotExist 5
#define McErrAlreadyExist 6
#define McErrBlockFull 7

#define CARD_BLOCKS 15
#define BLOCK_SIZE 8192

typedef void (*MemCB)(int, int);

static char s_root[512] = "save";
static int s_pending_cmd, s_pending_rslt, s_have_pending;
static int s_import_tried; /* per root: the import looks once */

/* Save states (D51): the async result not yet reported. The cards' files
 * are the player's and stay as they are. */
void psx_mcrd_state(PsxStateIO *io) {
  psx_state_io(io, &s_pending_cmd, sizeof s_pending_cmd);
  psx_state_io(io, &s_pending_rslt, sizeof s_pending_rslt);
  psx_state_io(io, &s_have_pending, sizeof s_have_pending);
}

void psx_mcrd_set_root(const char *dir) {
  snprintf(s_root, sizeof s_root, "%s", dir);
  s_import_tried = 0;
}
const char *psx_mcrd_root(void) { return s_root; } /* save states go there too (D51) */

static int card_index(int chan) { return (chan >> 4) & 1; }

static void card_dir(int chan, char *out, size_t n) {
  snprintf(out, n, "%s/card%d", s_root, card_index(chan));
}

/* The folder the player copies a card into: the data folder holding the
 * save folder (ux0:data/spyro for ux0:data/spyro/save, and for the PAL
 * disc's save/pal), else the save root itself. */
static void import_dir(char *out, size_t n) {
  const char *sub = psx_region()->save_dir;
  size_t len, sl = strlen(sub);
  char *slash;
  snprintf(out, n, "%s", s_root);
  len = strlen(out);
  if (sl && len > sl && out[len - sl - 1] == '/' && strcmp(out + len - sl, sub) == 0)
    out[len - sl - 1] = 0;
  slash = strrchr(out, '/');
  if (strcmp(slash ? slash + 1 : out, "save") != 0)
    snprintf(out, n, "%s", s_root); /* not a save folder: only the root is looked in */
  else if (slash)
    *slash = 0;
  else
    snprintf(out, n, ".");
}

static void import_once(void) {
  char from[512], card[600], msg[1000];
  const char *name = psx_region()->card;
  int r;
  if (s_import_tried)
    return;
  s_import_tried = 1;
  snprintf(card, sizeof card, "%s/card0", s_root);
  import_dir(from, sizeof from);
  r = psx_mcrd_import_dir(from, card, name, msg, sizeof msg);
  if (r == PSX_IMP_NO_SAVE && strcmp(from, s_root) != 0)
    r = psx_mcrd_import_dir(s_root, card, name, msg, sizeof msg);
  if (r == PSX_IMP_NO_SAVE && psx_mcrd_import_installed_on())
    r = psx_mcrd_import_pspemu(card, name, msg, sizeof msg);
  if (r != PSX_IMP_NO_SAVE && msg[0])
    fprintf(stderr, "%s\n", msg);
}

static int card_present(int chan) {
  char d[600];
  struct stat st;
  if (card_index(chan) == 0) {
    import_once();
    return 1;
  }
  card_dir(chan, d, sizeof d);
  return stat(d, &st) == 0 && S_ISDIR(st.st_mode);
}

static int make_card_dir(int chan) {
  char d[600];
  mkdir(s_root, 0777);
  card_dir(chan, d, sizeof d);
  return mkdir(d, 0777) == 0 || errno == EEXIST ? 0 : -1;
}

static void file_path(int chan, const char *name, char *out, size_t n) {
  char d[600];
  card_dir(chan, d, sizeof d);
  snprintf(out, n, "%s/%s", d, name);
}

static void post(int cmd, int rslt) {
  s_pending_cmd = cmd;
  s_pending_rslt = rslt;
  s_have_pending = 1;
}

void MemCardInit(int val) { (void)val; }
void MemCardEnd(void) {}
void MemCardStart(void) {}
void MemCardStop(void) {}
MemCB MemCardCallback(MemCB func) { (void)func; return 0; }

int MemCardExist(int chan) {
  post(McFuncExist, card_present(chan) ? McErrNone : McErrCardNotExist);
  return 1;
}

int MemCardAccept(int chan) {
  post(McFuncAccept, card_present(chan) ? McErrNone : McErrCardNotExist);
  return 1;
}

int MemCardSync(int mode, int *cmds, int *rslt) {
  (void)mode; /* everything is already done; Sync and Async behave alike */
  if (!s_have_pending)
    return -1;
  if (cmds)
    *cmds = s_pending_cmd;
  if (rslt)
    *rslt = s_pending_rslt;
  s_have_pending = 0;
  return 1;
}

int MemCardReadFile(int chan, char *file, unsigned int *adrs, int ofs, int bytes) {
  char p[700];
  FILE *f;
  int r = McErrFileNotExist;
  if (!card_present(chan)) {
    post(McFuncReadFile, McErrCardNotExist);
    return 1;
  }
  file_path(chan, file, p, sizeof p);
  psx_platform_card_phase(CARD_PREP);
  f = fopen(p, "rb");
  psx_platform_card_phase(CARD_OPEN);
  if (f) {
    if (fseek(f, ofs, SEEK_SET) == 0 && fread(adrs, 1, (size_t)bytes, f) == (size_t)bytes)
      r = McErrNone;
    psx_platform_card_phase(CARD_TRANSFER);
    fclose(f);
    psx_platform_card_phase(CARD_CLOSE);
  }
  post(McFuncReadFile, r);
  return 1;
}

int MemCardWriteFile(int chan, char *file, unsigned int *adrs, int ofs, int bytes) {
  char p[700];
  FILE *f;
  int r = McErrFileNotExist;
  if (!card_present(chan)) {
    post(McFuncWriteFile, McErrCardNotExist);
    return 1;
  }
  file_path(chan, file, p, sizeof p);
  psx_platform_card_phase(CARD_PREP);
  f = fopen(p, "r+b");
  psx_platform_card_phase(CARD_OPEN);
  if (f) {
    if (fseek(f, ofs, SEEK_SET) == 0 && fwrite(adrs, 1, (size_t)bytes, f) == (size_t)bytes &&
        fflush(f) == 0)
      r = McErrNone;
    psx_platform_card_phase(CARD_TRANSFER);
    fclose(f);
    psx_platform_card_phase(CARD_CLOSE);
  }
  post(McFuncWriteFile, r);
  return 1;
}

int MemCardCreateFile(int chan, char *file, int blocks) {
  char p[700];
  static const char zero[BLOCK_SIZE];
  FILE *f;
  int i;
  if (!card_present(chan))
    return McErrCardNotExist;
  if (blocks < 1 || blocks > CARD_BLOCKS)
    return McErrBlockFull;
  if (make_card_dir(chan) != 0)
    return McErrBlockFull;
  file_path(chan, file, p, sizeof p);
  if ((f = fopen(p, "rb")) != NULL) {
    fclose(f);
    return McErrAlreadyExist;
  }
  if (!(f = fopen(p, "wb")))
    return McErrBlockFull;
  for (i = 0; i < blocks; i++)
    fwrite(zero, 1, sizeof zero, f);
  fclose(f);
  return McErrNone;
}

int MemCardDeleteFile(int chan, char *file) {
  char p[700];
  file_path(chan, file, p, sizeof p);
  return remove(p) == 0 ? McErrNone : McErrFileNotExist;
}

int MemCardFormat(int chan) {
  return make_card_dir(chan) == 0 ? McErrNone : McErrCardNotExist;
}

int MemCardUnformat(int chan) { (void)chan; return McErrNone; }
