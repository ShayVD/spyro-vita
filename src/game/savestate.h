/* Save states (src/game/savestate.c, decisions D51): the whole game saved to
 * <save dir>/state<N>.bin and loaded back, at the top of the game's main
 * loop. Separate from the game's own memory card. */
#ifndef SPYRO_SAVESTATE_H
#define SPYRO_SAVESTATE_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define SAVESTATE_SLOTS 3 /* slots 1..3 */

/* Ask for a save or load of `slot`; it happens at the next main loop top
 * (savestate_point). A newer request replaces one not yet done. */
void savestate_request(int load, int slot);
int savestate_pending(void); /* a request is waiting */

/* Ask for the next main loop top where a state could be saved, without
 * saving one (a bug report, #405: a state holds the disc's data). The
 * outcome is a message as a save's, "STATE READY"; in the tick hook of that
 * loop top savestate_hash gives the hashes the state's chunks would have. */
void savestate_request_ready(void);

/* PortPresentBeforeUpdate (present.c): the main loop top. */
void savestate_point(void);

/* The last request's outcome, for the platform to show ("STATE 1 SAVED",
 * "STATE IS FROM ANOTHER BUILD"); serial goes up by one per outcome. */
const char *savestate_message(int *serial);

/* What a slot holds, from its header (the menu). 0 = a usable state; -1 none;
 * -2 from another build or layout (msg says which). */
typedef struct {
  int vblank, gamestate, level;
} SaveStateInfo;
int savestate_info(int slot, SaveStateInfo *info, const char **msg);
void savestate_now(SaveStateInfo *info); /* what a state saved now would say */

/* Where a state is, for the menu: "STONE HILL", "ARTISANS", "TITLE". */
const char *savestate_label(const SaveStateInfo *info);

/* The save directory (default: the memory cards' root, libmcrd.c). */
void savestate_set_dir(const char *dir);

/* Called at the end of every savestate_point (tests on the linux32 host). */
extern void (*g_savestate_tick_hook)(void);

/* The state's chunks hashed now, in memory, without writing a file: tag and
 * 32-bit hash per chunk, then the whole (linux32 --state-hash, and a bug
 * report's hashes). max: SAVESTATE_HASHES holds them all; with less, the
 * last chunks are left out. */
#define SAVESTATE_HASHES 20
int savestate_hash(char tags[][5], uint32_t *hashes, int max);

/* The VRAM's hash in four parts: the game's two pictures (x 0-511, y 0-239 and
 * 240-479), the pause copy (x 512-767, y 0-223) and the rest. PAL uses 256
 * rows per picture and 256 for the copy. A difference in the pictures alone
 * is one of drawing, even when the report has no saved state. */
void savestate_vram_hash(uint32_t h[4]);

#ifdef __cplusplus
}
#endif

#endif
