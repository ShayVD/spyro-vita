/* Longer draw distance (src/game/lod.c, decisions D49): optional, off by
 * default. The game's render-side distances are scaled as the renderers read
 * them (tools/mips2c/hints.yaml `before`): the world's high-detail distance,
 * the mobys' detail distance, and the mobys' draw distance, the last through
 * an extra pass that never touches what the game logic reads. */
#ifndef SPYRO_LOD_H
#define SPYRO_LOD_H

#ifdef __cplusplus
extern "C" {
#endif

#define LOD_ONE 256 /* scales are x256 */
#define LOD_TWO 512 /* 2x: the most a draw takes where no 60 Hz budget measures
                       it (lod.c scale_top, #261) */

typedef struct {
  int scale; /* LOD_ONE: off (the original distances); 384: 1.5x, 512: 2x;
                 the menu's MAX (ADAPTIVE) is DD_MAX_PCT (picture.c, #261) */
  int stats; /* collect the numbers port_lod_report() logs */
  int guards_only; /* tests: no limiter and no reset at a new level, only the
                      hard bounds keep the buffer (host --lod-guards-only) */
  int budget; /* with 60 Hz logic: the bytes of primitives a draw may reach
                 before the longer distance backs off (0: no budget, only
                 the buffer's limits; the Vita's dd_budget=0, the host's
                 --lod-budget 0, #185). With the Vita's dd_budget=auto
                 (#212) lod_set_budget sets it every logic frame */
  int grow_free; /* dd_free (#271, the owner's decision of 2026-11-26; on by
                    default): with a 60 Hz budget, a draw over it still lets
                    the scale grow while it writes no more bytes of
                    primitives and no more vertex-cache records than the
                    last 1x draw, and backs off as soon as it writes more.
                    0 (the Vita's dd_free=0, the host's --dd-free 0): the
                    budget alone, as before #271 */
  int load_rule_off; /* tests: the longer distance also while a level loads,
                        as before D283 (host --lod-no-load-rule, the
                        mutant of tests/lod lod_balloon_load) */
  int fog_rule_off; /* tests: the longer distance also in a fog level, as
                       before #334 (host --lod-no-fog-rule, the mutant of
                       tests/lod lod_fog) */
  int gpu_own; /* terrain_gpu=1 (#360): the GPU's terrain has a distance of its
                  own; LOD_GPU_OWN */
  unsigned gpu_verts; /* ... and the most of its vertices a picture may have;
                         LOD_GPU_VERTS */
} LodConfig;

/* terrain_gpu=1 (#360, docs/terrain-gpu.md 5f, lod.c limit_terrain).
 * LOD_GPU_OWN 0 ties the GPU's terrain back to the mobys' distance. */
#ifndef LOD_GPU_OWN
#define LOD_GPU_OWN 1
#endif
/* What that terrain may cost the GPU, the one number that keeps a longer
 * distance from taking the GPU's part of a frame: from 7/8 of it on no
 * distance grows, over it they come back. The Vita has room for it (#404,
 * docs/terrain-gpu.md section 6, whose line for giving the design up it is). */
#ifndef LOD_GPU_VERTS
#define LOD_GPU_VERTS 20000
#endif

#define LOD_BUDGET_60 0xC000 /* 48 KB: the default budget (lod.c, #180), and the
                                least the Vita's dd_budget=auto sets (#212) */
#define LOD_BUDGET_GPU 0x800 /* the least it sets after a draw whose terrain the GPU
                                had (#360): that one may write so little that 48 KB
                                would never tell of a frame over its time */
#define LOD_LATE_FRAMES 4 /* ... and only once this many frames in a row were over it:
                             one hitch isn't the terrain's doing */

extern LodConfig g_lod;

/* dd_budget=auto (the Vita's default, src/platform/vita/lod_time.c, #212):
 * the platform sizes the 60 Hz budget from the game thread's measured time
 * per logic frame; lod.c still does all the limiting. The game's copy only
 * (not the presenter's, lod_pres.c).
 *  - lod_last_draw: 1 if the last shown draw kept to the 60 Hz budget (60 Hz
 *    logic in play, the option on), with the bytes of primitives it wrote
 *    (what the budget is compared with) and the budget it had;
 *  - lod_set_budget: the budget for the next draws, clamped here between
 *    LOD_BUDGET_60 (LOD_BUDGET_GPU when the GPU had that draw's terrain) and
 *    the span the draw has (draw_room), with the frame's
 *    time it was sized from (used_us of target_us) for the lod line (its
 *    average, its longest and the budget's range per window, #224). Returns
 *    the budget as clamped. The host never calls it: its budget stays the
 *    fixed one (--lod-budget). */
int lod_last_draw(int *bytes, int *budget);
int lod_set_budget(int bytes, int used_us, int target_us);
/* The platform's call at the start of every shown draw with the option on,
 * on the game thread, before the limiter's scale is taken: where it sizes the
 * budget from the frame just done. Once a logic frame at 60 Hz too, where
 * the update is GamestateUpdate_60 (tick60.c). None by default (the host). */
void lod_set_budget_hook(void (*fn)(void));

/* present.c, around every GamestateDraw: shown = its picture is shown (not
 * the hidden 4:3 logic draw of attract demos). pres_draw.c's lod_begin calls
 * port_lod_draw_begin(1) for each presenter frame and puts the state back.
 * In an attract demo every draw is at 1x until the game's last draw is one
 * of the demo's own shown draws, so the demos' 16:9 presenter frames, whose
 * logic draws are hidden, are at 1x (the demo rule, D224, #236). */
void port_lod_draw_begin(int shown);
void port_lod_draw_end(int shown);

/* Around the terrain's draw (env_hand.c EnvDraw), for the terrain's own
 * distance with terrain_gpu=1 (#360). begin: gpu 1 when the GPU draws this
 * list's terrain, before anything reads a distance; until end the renderer's
 * reads give the terrain's, for the faces the CPU draws of it too. end: the
 * bytes of primitives the terrain wrote all the same, and the vertices the
 * GPU gets for it (0 without a claim). */
#ifdef RENDER_PRES
#define port_lod_terrain_begin pres_lod_terrain_begin
#define port_lod_terrain_end pres_lod_terrain_end
#endif
void port_lod_terrain_begin(int gpu);
void port_lod_terrain_end(unsigned bytes, unsigned verts);

/* A save state was loaded (src/game/savestate.c, D51): the next draw is at
 * the chosen scale at once (the limiter backs off after it if that spot is
 * heavy; the hard bounds hold the buffer either way), with no moby kept from
 * before. g_lod, the player's setting, stays. */
void port_lod_reset(void);

/* One line of statistics since the last call (empty when nothing was drawn
 * with the option on); resets them. */
void port_lod_report(char *out, unsigned len);
/* All of lod.c's state, for the presenter's copy (lod_pres.c, D123).
 * LOD_STATE_MAX bounds it on every target: lod.c static_asserts it, and
 * pres_draw.c's lod_begin sizes its copies by it. Until D282 those copies were
 * 512 bytes and lod_begin returned silently when the state was bigger: #271's
 * fields made it 516 bytes where 64-bit fields are 8-aligned (the Vita, the PC,
 * the PS4; 512 on the i686 host), so the presenter's frames kept a 1x draw
 * distance and the 60 fps in-between frames flashed against the real ones. */
#define LOD_STATE_MAX 1024
unsigned port_lod_state_size(void);
void port_lod_state_get(unsigned char *p);
void port_lod_state_set(const unsigned char *p);

#ifdef __cplusplus
}
#endif

#endif
