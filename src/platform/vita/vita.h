/* PS Vita platform layer (docs/vita-testing.md, decisions D25-D26): the calls
 * between its parts. The game data comes from ux0:data/spyro/ (the user's
 * disc image, or the files tools/extract_disc.py writes, with manifest.json;
 * D60), saves go to ux0:data/spyro/save/. */
#ifndef SPYRO_VITA_H
#define SPYRO_VITA_H

#include <stdint.h>

/* main.c's paths_init falls back on this only if Encore's platform interface
 * didn't start; everything else asks vita_data_dir() (#327) */
#define VITA_DATA_DIR "ux0:data/spyro"
#define VITA_MAX_SHOTS 32
#define VITA_MAX_POKES 16

typedef struct {
  char disc_dir[256]; /* disc=  (default ux0:data/spyro) */
  int frames;         /* frames= exit after this many vblanks; 0 = never */
  int keep_awake;     /* keep_awake=1: no standby, dimming or screen off (unattended runs, D77) */
  int shots[VITA_MAX_SHOTS]; /* shot=V1,V2,... PNGs of the picture in shots/ */
  int nshots;
  int shot_every;     /* shot_every=N */
  int io_trace;       /* trace disc, card and late display events with stats (#417) */
  int stats;          /* stats=0 drops the line every 5 s of vblanks */
  int filter;         /* filter=0 nearest-neighbour scaling, 1 (default) linear */
  char pad[256];      /* pad= a pad script (linux32 --pad format), ORed with the controller */
  int wav;            /* wav=1 also writes the audio to audio.wav */
  int reartouch;      /* reartouch=1: rear touch left/right half = L2/R2 */
  int analog;         /* analog=1 (default): a DualShock with real sticks; 0: digital (D46) */
  int free_camera;    /* free_camera=1 (default): the right stick turns and tilts the camera (D47, D53) */
  int cam_invert_x;   /* cam_invert_x=1, cam_invert_y=1 (both default): the free camera's axes */
  int cam_invert_y;   /*   flipped; Y also flips Triangle look mode's up/down (D47, D53) */
  int cam_speed;      /* cam_speed=50..200: the free camera's turn speed in % (default 100) */
  int cam_recentre;   /* cam_recentre=0: the camera keeps its heading, no swing back behind Spyro (D162) */
  int realtime;       /* realtime=0: virtual vblanks (D17) for exact test replays */
  int vcount_test;    /* vcount_test=N: the display's vcount wraps N vblanks in (D90) */
  int gpu;            /* gpu=1 (default): GPU renderer; 0: software rasterizer (D35) */
  int shacc_ur0;      /* shacc_ur0=0: ur0:data counts as unreadable, a test of the shader
                         compiler's other place, the data folder (D163; default 1) */
  int gpu_res;        /* res= (gpu_res=): GPU targets at 0 (default, res=native) the
                         screen's pixels; 1 (res=ps1) the PS1's (D40; 2-4 removed, D85) */
  int gpu_time;       /* gpu_time=0: no GPU-timed frame per report (default 1) */
  int shot_hold;      /* shot_hold=MS: hold each shot's picture for a window capture */
  struct { int vblank; uint32_t addr, value; } pokes[VITA_MAX_POKES]; /* poke=V:ADDR=VALUE */
  int npokes;
  int shot_hd;        /* shot_hd=1: with gpu=1, also a 960x544 PNG of the screen per shot */
  int gpu_dump;       /* gpu_dump=V: log every split drawn at vblanks V, V+1 (gpu=1) */
  int gpu_fill;       /* gpu_fill=1: count the pixels each kind of draw covers (D74, diagnostic) */
  int gpu_join;       /* gpu_join=0: each game draw its own GL draw (default 1: joined, D74) */
  int gpu_uber;       /* gpu_uber=1: plain and untextured triangles in one program (D74) */
  int gpu_bench;      /* gpu_bench=1: cycle the D74 draw variants by stats window, timing the GPU */
  int gpu_readback;   /* gpu_readback=0: read the GPU back with glReadPixels, not by replay */
  int widescreen;     /* widescreen=1 (default): 16:9 (docs/presentation.md) */
  int interp;         /* interp=1 (default): 60 fps; 2: no animation blending; 3: camera only; 0: off */
  int widescreen_exact; /* widescreen_exact=1: keep the original 4:3 logic in play too (a hidden
                           4:3 draw: costs CPU); attract demos always do */
  int interp_budget;  /* interp_budget=0: no safety net; else (default) the in-between frame is
                         skipped only if the game thread would run late (D75) */
  int menu_test[4];   /* menu_test=V1,V2,...: open the options menu at these vblanks and
                         play a fixed sequence (tests without a controller: menu.c) */
  int nmenu_test;
  int mixer;          /* mixer=1 (default): SPU mix on its own thread; 2: lockstep; 0: game thread (D37);
                         3: the native mix on that thread, 4: lockstep (D84) */
  int tex_filter;     /* tex_filter=1: bilinear, 2: 3-point texture filtering (gpu=1, D39, D43);
                         a developer's key, no menu row since D153 */
  int persp;          /* persp=1: perspective-correct textures (gpu=1, D39); on by default since
                         #177, with subpixel, as the menu's PSX WOBBLE OFF; a developer's key */
  int subpixel;       /* subpixel=1: sub-pixel vertex positions (gpu=1, D39); as persp */
  int wobble;         /* wobble=1: the PS1's wobble, persp and subpixel off (the menu's PSX
                         WOBBLE row, #177; default 0: both on). A persp= or subpixel= line wins
                         for its own half (main.c, read_config) */
  int bench;          /* bench=1: cycle the GPU picture options and time each (D41) */
  int tex_cache;      /* tex_cache=1: textures sampled from the decoded atlas (gpu=1, D41) */
  int shader_cache;   /* shader_cache=1: linked GPU programs kept in ux0:data/spyro/shader_cache
                         and loaded from there at the next start (gpu_gl.c, #201); 0: always compiled */
  int draw_distance;  /* draw_distance=N, percent (D49): 100 the original (the menu's NORMAL),
                         200 its MAX (ADAPTIVE) (#260); 150 still read (benches) */
  int render_thread;  /* render_thread=1: the GPU renderer's GL calls on their own core (D63) */
  int present_due;    /* present_due=1: with realtime=1 and the render thread, the render thread
                         shows each frame at its due vblank and the game never waits for a
                         present (stage 7c, D112; the default since 7C1-7C4); 0: presents from VSync,
                         as before */
  int xa_ahead;       /* xa_ahead=1: the XA music's sectors read ahead on core 1 (D64) */
  int cd_native;      /* cd_native=1: CdReads as file reads on a worker, the XA stream read ahead (D93) */
  int cd_async;       /* cd_async=1: a CdRead completes when the worker is done, the loaders animate meanwhile (D159);
                         0: inside CdRead; -1 (not set): on for digital copies and real-time disc images (#417) */
  int gpu_opaque;     /* gpu_opaque=1: textures with no transparent texel drawn without discard (D65) */
  int gpu_direct;     /* gpu_direct=1: presentation pictures shown from the targets, no staging copy (D69) */
  int gpu_lean;       /* gpu_lean=1: a 28-byte vertex without persp/subpixel (D70) */
  int gpu_fused;      /* gpu_fused=1: gpu_lean's vertices in one pass, programs per run, untextured
                         subtract draws joined (D92) */
  int gpu_parts;      /* gpu_parts=1: time the GL side's parts, the "gpu parts" line (D99) */
  int parse_thread;   /* 1: the OT walk on its own thread, from a copy (D71); 2 (default): also on the game thread while a presenter job is pending (D187) */
  int parse_core;     /* parse_core=3: that thread on core 3, if a user thread may run there (D71) */
  int pres_thread;    /* pres_thread=1 (default): the presenter's in-between frame on its own
                         thread (stage 7f, D126); 0: on the game thread (7e) */
  int pres_pressure;  /* #198 trial, default off */
  int pres_core;      /* pres_core=3: that thread on core 3, if a user thread may run there */
  int dynres;         /* dynres=0 (default): off; 1: auto, a lower render scale only when the GPU
                         can't keep up; 88, 75, 67: that scale, always (D75); a developer's
                         key, no menu row since D153 */
  int gpu_meter;      /* gpu_meter=1: the GPU time meter and its "dynres" lines with dynres off */
  int log_sync;       /* log_sync=1: each log line written on its own thread, not by the log's (D75) */
  int atlas_cpu;      /* atlas_cpu=1: atlas blocks decoded on the CPU into the texture; 0 the GPU
                         pass; 2 the GPU pass, checked against the CPU's decode (D79) */
} VitaOpts;

extern VitaOpts g_vita_opts;

/* main.c: the data folder and its save/ (ux0:data/spyro, ux0:data/spyro/save)
 * through Encore's enc_path, asked once at start-up (paths_init, D297); any
 * thread. What players and the tools look for (config.txt, spyro.log, shots/,
 * shader_cache/, audio.wav) stays at the data folder's top (gap G20) */
const char *vita_data_dir(void);
const char *vita_save_dir(void);

/* log.c: ux0:data/spyro/spyro.log through sceIoWrite (D7) */
void vita_log_open(void);
void vita_log_start(int sync); /* the writer thread (D75), after config.txt */
void vita_log_flush(void);
void vita_log(const char *fmt, ...);  /* one line, no trailing \n needed */

/* vblank.c */
int vita_vblank_count(void);
void vita_set_vblank(int vblank); /* a save state's count (D51) */

/* video.c: the PS1 display rect, scaled 4:3 into 960x544 (either renderer) */
int vita_video_init(void); /* 0 = ok */
int vita_video_present(void); /* 1 = a new picture */

/* bootscreen.c: the disc screens before any renderer (D60) */
int vita_boot_panel(const char *title, const char *text, const char *footer); /* 0 = shown */
void vita_boot_close(void); /* frees it; at the renderer's first picture */

/* gpu.c: which renderer the GR_* calls reach, and who presents (D35) */
extern int g_vita_gpu;
extern int g_vita_gl;

/* gpu_gl.c: the GPU renderer on vitaGL */
int vita_gpu_init(void); /* 0 = ok, 1 = only presenting works (use gpu=0), <0 = failed */
int vita_gpu_present(void);
void vita_gpu_sync_display(void); /* VRAM gets what the GPU drew under the display */
void vita_gpu_shot_hd(int vblank); /* a 960x544 PNG at the next present */
void vita_gpu_report(int vblank); /* "gpu" line in the log */
int vita_gpu_set_options(int res, int filter, int persp, int subpixel, int cache); /* bench (D41), menu (D48) */
void vita_gpu_arm_sample(void);   /* GPU-time the next picture too */
int vita_gpu_take_sample(unsigned *frame_us, unsigned *tail_us); /* 1 = a new one */
/* gpu_thread.c: the render thread stopped and joined before the app's own
 * exit (D120): 1 stopped, 0 none running, <0 sceKernelWaitThreadEnd's error */
int vita_gpu_stop(void);
int vita_gpu_meter_quiet(unsigned max_us); /* gpu_meter.c: every scene seen done; 1 = quiet */
/* main.c: every exit the app makes itself (frames=, no disc, start-up
 * errors): the render thread stopped and the GPU idle first, then
 * sceKernelExitProcess(res) (D120). Not the PS button's close: the system's */
void vita_exit(int res) __attribute__((noreturn));
/* main.c: the app started again in its own place (the menu's RESTART NOW,
 * D136): stopped as for an exit, the log flushed, then app0:eboot.bin
 * loaded (sceAppMgrLoadExec); if that fails, an exit */
void vita_restart(void) __attribute__((noreturn));

/* bench.c: bench=1 (D41) */
void vita_bench_vblank(int v);
void vita_bench_present(int shown);

/* present_vita.c: widescreen and 60 fps (D30) */
void vita_present_init(void); /* after vita_video_init */
void vita_present_apply(void); /* g_vita_opts' switches -> the game's presenter */
void vita_present_report(int vblank);

/* picture.c: the menu's picture rows and the draw distance (D48, D49) */
void vita_picture_init(void); /* after vita_video_init */
void vita_picture_apply(void);
void vita_picture_report(int vblank);

/* menu.c: the port's options menu (hold SELECT, press START) */
uint16_t vita_menu_filter(uint16_t buttons); /* pad.c: hides the menu's buttons */
int vita_menu_service(void); /* vblank.c: 1 if the menu ran (the game was paused) */
int vita_menu_load(const char *key, const char *v); /* main.c: 1 if a menu row's key */
extern const char *g_vita_config_stale[4]; /* main.c: stale switch lines (D68), NULL-ended */
extern int g_vita_config_pal60; /* main.c: a pal60= line, dropped at the next save (D150) */
/* main.c: tex_filter= and dynres= lines from the rows gone with D153, and persp= and subpixel=
 * lines from the rows PSX WOBBLE replaced (#177), dropped too (NULL-ended) */
extern const char *g_vita_config_rows_gone[5];
int vita_menu_test_keys(const char *list); /* main.c: menu_keys= for menu_test; 0 = ok */
/* A question over the menu (D136): the text, a blank line, the choices
 * (UP/DOWN, X answers with the one chosen: 0..nchoice-1; O, START,
 * TRIANGLE or a tap with -1). From a row's on_change or action: the menu
 * shows it in place of the rows and calls done(answer) in its loop. */
typedef struct {
  const char *title;
  const char *text[3];   /* lines (at most 33 characters), NULL: fewer */
  const char *choice[2]; /* labels */
  const char *hint[2];   /* their values, shown on the right */
  int nchoice;
  const char *footer;
  void (*done)(int answer);
} VitaMenuAsk;
void vita_menu_ask(const VitaMenuAsk *ask);
void vita_menu_restart(void) __attribute__((noreturn)); /* the options saved, then vita_restart */

/* video.c: an RGB panel over the picture (NULL: none), drawn 1:1 in the
 * middle; and a redraw even when the picture didn't change (the menu) */
void vita_video_overlay(const uint8_t *rgb, int w, int h);
void vita_video_force_redraw(void);
void vita_gpu_overlay(const uint8_t *rgb, int w, int h); /* gpu_gl.c */
void vita_gpu_force_redraw(void);
void vita_gpu_repeat(void); /* the picture on screen again (shot_hold) */
void vita_gpu_rescale(void); /* targets again at the current widescreen width */
uint16_t *vita_gpu_vram_take(void); /* save states: targets dropped, s_vram complete (D51) */
void vita_gpu_vram_loaded(void);    /* s_vram was overwritten */
/* gpu_gl.c: presentation frames captured and kept on the GPU */
struct PresentCapture;
const struct PresentCapture *vita_gpu_present_capture(void);
/* gpu_thread.c, stage 7c (D112): present_due=1 in effect (realtime=1, gpu=1,
 * the render thread). Then the game thread takes the frame due at each
 * vblank (vita_gpu_due_vblank, which also serves shots) and, once per
 * VSync, posts only what isn't a due frame: the PS1 display
 * (vita_gpu_present_due). The render thread shows the frames. */
int vita_gpu_due_mode(void);
void vita_gpu_due_vblank(int vblank);
int vita_gpu_present_due(void); /* the pictures shown since the last call */
int vita_gpu_due_report(char *buf, int size); /* the present line's 7c part; 0: none */
/* vblank.c: how many vblanks the display is past `due`, in our vblanks
 * (negative: before it); any thread. Large while our clock isn't counted
 * against the display (start-up, after the menu). */
int vita_vblank_past_due(int due);
/* The low 16 bits of the game's display count (vblank.c's vcount), any
 * thread: Encore's enc_vblank_peek, which leaves out the vblanks spent
 * suspended as enc_vblank_count does (D291's suspend skip, G19); with
 * vcount_test=N or no Encore, the display's counter plus vcount_test's
 * offset. */
unsigned vita_display_vcount(void);
#define VITA_DUE_UNCOUNTED 0x7fff /* vita_vblank_past_due: no count against the display yet */

/* pad.c: Encore's pad and touch panels -> PS1 pad (D286) */
void vita_pad_init(void);
void vita_pad_vblank(void);
void vita_pad_poll(void); /* the devices sampled, the front panel's tap judged */

/* pad.c: pad= script */
int vita_pad_load(const char *path); /* 0 = ok */
uint16_t vita_pad_read(void); /* the controller's buttons now (PS1 bits) */
void vita_pad_rewind(int vblank); /* a save state loaded: the script from vblank (D51) */

/* audio.c: the SPU mix (psx_audio_out) -> wav=1's audio.wav, then Encore's
 * held-level ring and sceAudioOut, whatever the mixer (D84, D88, D288) */
void vita_audio_init(void);
void vita_audio_close(void); /* finish audio.wav */
void vita_audio_clear(void); /* drop what is queued (a save state loaded) */
extern unsigned g_vita_audio_dry, g_vita_audio_cleared; /* ring ran dry / dropped back, since the last report */
extern unsigned g_vita_audio_short; /* sceAudioOut grains padded with silence */
void vita_audio_report(int vblank); /* the output ring's line (D88); sets the three counts above */
int vita_audio_out_thread(void); /* the sceAudioOut thread's id, else 0 */

/* mixer.c: the SPU mix and XA decode on their own thread (D37) */
void vita_mixer_init(void);
void vita_mixer_vblank(void); /* once per vblank, in place of psx_spu_vblank */
void vita_mixer_drain(void);  /* wait until everything posted is mixed */
void vita_mixer_report(int vblank); /* "mixer" line in the log */
void vita_mixer_state(int load); /* save states: decoder state in or out of g_psx_spu (D51) */

/* xa_ahead.c: the XA music read ahead of the CD head (D64) */
void vita_xa_ahead_init(void);
/* psx_xa_accept, from the read-ahead; with pcm, also the sector's PCM if
 * the read-ahead decoded it (D84), pinned until vita_xa_release, else NULL */
struct PsxXaPcm;
int vita_xa_accept(int lba, unsigned char *raw, const struct PsxXaPcm **pcm);
void vita_xa_release(const struct PsxXaPcm *pcm); /* any thread */
int vita_xa_ahead_thread(void); /* its thread id, 0 if none (the mixer's CPU line) */
void vita_xa_ahead_report(int vblank);

/* parse.c: the OT walk on its own thread (D71), and the start-up check of
 * core 3 */
void vita_cores_probe(void); /* logs whether a user thread runs on core 3 */
void vita_parse_init(void);  /* after vita_video_init (the render thread) */
int vita_parse_on_walker(void); /* 1 on the parse thread */
void vita_parse_report(int vblank);
int vita_core3_ok(void); /* the start-up check found a thread of ours may run on core 3 */

/* pres_thread.c: the presenter's thread (stage 7f, D126) */
void vita_pres_init(void); /* after vita_parse_init, before vita_present_init */
int vita_pres_thread_up(void);
void vita_pres_post(void (*fn)(void));
void vita_pres_wait(void);
void vita_pres_report(int vblank);
/* gpu_thread.c: its buffers in the render thread's command ring */
struct PresentPresOut;
const struct PresentPresOut *vita_gpu_pres_out(void);
void vita_gpu_pres_report(uint32_t out[6]);
void nd_report(int vblank); /* src/game/native_draw.c, D82 */
void vita_gpu_walk_submitted(void); /* gpu_thread.c: the display state for that walk */

/* savestate_vita.c: save states (D51) */
void vita_savestate_init(void);
void vita_savestate_config(const char *v); /* config.txt state_test= */
/* bugrep_vita.c: bug reports (#339) */
extern int g_vita_bugrep_on;              /* bug_report= (savestate_vita.c's BUG REPORTS row) */
void vita_bugrep_on_change(void);
int vita_bugrep_report_now(void);         /* the menu's SAVE BUG REPORT */
int vita_bugrep_config(const char *key, const char *v); /* config.txt bug_report_*=; 1 = taken */
void vita_bugrep_init(void);
void vita_bugrep_vblank(int vblank, uint16_t buttons, const unsigned char *filled); /* pad.c */
void vita_bugrep_steps(int vblank, int n); /* vblank.c: VSync(0) ran n vblanks from vblank */
void vita_bugrep_tick(int vblank);         /* savestate_vita.c, every loop top */
const char *vita_bugrep_saved(const char *msg, int vblank); /* savestate_vita.c */

/* prof.c: per-vblank CPU time by part ("time" lines in the log) */
enum { PROF_GAME, PROF_OT, PROF_RASTER, PROF_SPU, PROF_PRESENT, PROF_WAIT, PROF_COUNT };
void prof_enter(int part);
void prof_leave(void);
void prof_vblank(int vb, int late);
void prof_report(int vblank);
void prof_draw_report(int vblank, int vblanks); /* prof_draw.c: "draw" lines */
unsigned prof_vram_gen(void); /* changes whenever the rasterizer writes VRAM */
void prof_vram_touch(void);   /* VRAM was written some other way (a save state loaded) */

#endif
