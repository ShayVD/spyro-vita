/* PS Vita entry point (docs/vita-testing.md, decisions D25-D26).
 * The folders come from Encore's enc_path (ENC_DIR_DATA, ENC_DIR_SAVE; #287):
 *
 *   ux0:data/spyro/            the user's own disc: its image (.bin + .cue,
 *                              or .img; read directly, D60), or the files
 *                              tools/extract_disc.py writes from it
 *                              (manifest.json, WAD.WAD, PETEXA*.STR, ...);
 *                              never in the VPK
 *   ux0:data/spyro/save/disc-verified.txt  the image whose WAD.WAD was
 *                              checked (D60)
 *   ux0:data/spyro/save/       memory cards: card0 (port A), card1 (port B),
 *                              and the save states; save/pal/ and save/jp/
 *                              hold the PAL and JP discs' own (D132)
 *   ux0:data/spyro/spyro.log   the log (send it back after a test)
 *   ux0:data/spyro/config.txt  optional key=value lines:
 *       disc=PATH       the disc image or extracted files somewhere else
 *       pal50=1         the PAL disc at its own 50 Hz timing, as the PS1
 *                       runs it (developers' test runs only: no menu row
 *                       writes it, D150); default 0: PAL with US timing at
 *                       60 Hz ("PAL 60", D138), the way players run it. A
 *                       pal60= line (D148's PAL 60 row) is no longer read;
 *                       the menu's next save drops it
 *       region_dev=1    open a release that isn't supported yet (JP; PAL
 *                       runs without it since D154) instead of
 *                       its "NOT SUPPORTED YET" panel (the host's
 *                       --region-dev; developers' test runs only: no menu
 *                       row writes it, D143); default 0
 *       frames=N        exit after N vblanks (default 0: never)
 *       keep_awake=1    no standby, dimming or screen off while it runs
 *                       (tools/vita/hw_run.sh writes it; D77)
 *       shot=V1,V2,...  PNGs of the picture at these vblanks, in shots/
 *       shot_every=N    and every N vblanks
 *       stats=N         0: no timing line; 1 (default): one every 300 vblanks;
 *                       2: also a line per pad change
 *       io_trace=1      with stats, log disc, card and missed vblank events
 *       filter=N        0: nearest-neighbour scaling; 1 (default): linear
 *       pad=PATH        a pad script in the linux32 host's --pad format
 *                       ("<vblank> <button>[+<button>...] | none"), played on
 *                       top of the controller (tests, docs/vita-testing.md)
 *       wav=1           also write the audio to ux0:data/spyro/audio.wav
 *       reartouch=1     the rear touch pad's left/right half is L2/R2
 *                       (the right stick's X is too, unless free_camera=1;
 *                       decisions D27)
 *       analog=0        a digital pad: the left stick is the d-pad, 8
 *                       directions (default 1: a DualShock in analog mode,
 *                       the game reads the sticks; D46)
 *       free_camera=0   the right stick is L2/R2 again (default 1: it turns
 *                       the camera in proportion and tilts it up and down;
 *                       let go, the game's own camera takes over again;
 *                       needs analog=1; D47, D53)
 *       cam_invert_x=0  the free camera turns the other way (default 1)
 *       cam_invert_y=0  up on the free camera and in Triangle look mode
 *                       looks down, as in the original (default 1: up
 *                       looks up)
 *       cam_speed=N     the free camera's turn speed, 50..200 percent
 *                       (default 100, L2/R2's)
 *       cam_recentre=0  the camera keeps its heading as Spyro runs: it no
 *                       longer swings back behind him; only the right
 *                       stick and L2/R2 turn it (default 1, as the
 *                       original; flight levels always recentre; D162)
 *                       (the controls are also in the menu, CONTROLS)
 *       realtime=0      virtual vblanks: VSync(0) is exactly one vblank, as
 *                       on the linux32 host, however long a frame takes (for
 *                       scripted runs compared with the host; D28)
 *       gpu=0           the software rasterizer instead of the GPU renderer
 *                       (gpu=1, the default, needs Sony's shader compiler,
 *                       libshacccg.suprx, in ur0:data, ur0:data/external or
 *                       the data folder, and falls back to gpu=0 without
 *                       it, after a screen that says so; D35, D163)
 *       shacc_ur0=0     a test of D163: ur0:data counts as unreadable, as
 *                       for a safe app on some set-ups (issue #152), so the
 *                       compiler is looked for in the data folder only
 *       res=native      gpu=1 draws at the screen's resolution (the default:
 *                       the 4:3 picture is 778x544 screen pixels, 16:9 is
 *                       960x544, from the 512x224 the game draws; D67);
 *                       res=ps1 (or 1): at the PS1's own 512x240,
 *                       scaled up when shown (filter=) (D40). res=2..4
 *                       (N times the PS1's) were removed and give native
 *                       (D85). gpu_res= is the old name.
 *       gpu_time=1      a GPU-timed frame in the "gpu" log lines every 300
 *                       vblanks (two glFinish: a hitch at 60 fps, so the
 *                       default is 0; D68); gpu_time=2 also times that
 *                       frame's scene on its own
 *                       and counts GL draw calls and vertex uploads
 *                       (measurement only, docs/fps-plan.md)
 *       shot_hd=1       with gpu=1, each shot also as a 960x544 PNG
 *       gpu_readback=0  with gpu=1, read drawn pixels back from the GPU
 *                       (glReadPixels) instead of replaying the draws in the
 *                       software rasterizer
 *       gpu_readback=1  replay all complete draw logs in software
 *       gpu_readback=2  default: try GPU copies for terrain logs only, replay on blank RGB (#412)
 *       widescreen=0    4:3 instead of the default 16:9 (a wider view; the
 *                       game logic is unchanged; docs/presentation.md, D30)
 *       interp=4        the menu's 60 FPS row (D148, D150): 4 (the
 *                       default since D150) is 60 HZ, 60 Hz logic in play
 *                       (D130, docs/tick60.md; the US disc and PAL at US
 *                       timing), read at start only; 1 INTERPOLATED, an
 *                       in-between frame per tick (camera, Spyro, mobys,
 *                       animation, particles); 0 OFF, 30 fps. 2 and 3 (D44's
 *                       diagnostic modes) are read as 1 (D148). Written as
 *                       a default, a line is read as today's (D150): an
 *                       interp=0 without config_version=4 is the old
 *                       default the menu wrote (off, D44 to D149), and an
 *                       interp=1 without config_version=2 the one before
 *                       it; either is read as 4
 *                       (widescreen, interp, interp_budget and the other
 *                       menu rows can also be set in the game: hold SELECT
 *                       and press START; the menu writes them back here,
 *                       with config_version=7 (2 at D45; 3: D68; 4: D150;
 *                       5: D153, tex_filter= and dynres= below; 6: #177,
 *                       wobble= below; 7: #267, draw_distance= below))
 *                       (The in-between frame, and the attract demos'
 *                       16:9 frame, are the presenter's: the game's draw
 *                       code built a second time over a snapshot,
 *                       src/game/pres/, stages 7e-7g, D125-D129, on a
 *                       thread of its own, pres_thread. Its 2.25 MB come
 *                       after the game's memory. interp_mode=, which chose
 *                       it over D30's pass, went with the pass, D129: a
 *                       line of it is logged as an unknown key.)
 *       interp_budget=0 no safety net: the in-between frame always runs.
 *                       Any other value (default 1): skip it only while the
 *                       game thread's own CPU time per tick would pass 15/16
 *                       of the tick (D75; the GPU never makes it skip)
 *       mixer=N         where the SPU mix and XA decode run (D37): 1 their
 *                       own thread; 2 that thread, but each vblank waits
 *                       for its mix; 0 the game thread, as before. 3
 *                       (default, D88): the native mix on that thread (D84:
 *                       SPU RAM decoded to PCM once, NEON, XA decoded on the
 *                       read-ahead thread; the same samples); 4: 3 in
 *                       lockstep. Every mixer's sound goes through Encore's
 *                       held-level ring to sceAudioOut (D288)
 *       render_thread=0 GL on the game thread, as before D63 (default 1:
 *                       with gpu=1, every GL call on a render thread of its
 *                       own on core 2, the game thread on core 0; D68)
 *       present_due=1   with realtime=1 and render_thread=1 (gpu=1): each
 *                       widescreen or 60 fps frame carries the vblank it's
 *                       due at, the render thread shows it at that display
 *                       vblank, and the game thread never waits for a
 *                       present; a render thread that falls behind skips
 *                       late frames' draws (in-between frames first) and
 *                       keeps their uploads (stage 7c, D112). Default 1
 *                       since its hardware runs 7C1-7C4; 0: VSync presents,
 *                       as before D112. realtime=0 is unchanged either way
 *       xa_ahead=0      with cd_native=0: the XA music's sectors read on
 *                       the game thread (default 1: read ahead of the CD
 *                       head on core 1; D64, D68)
 *       cd_native=0     the disc read through the CD model's sectors, as
 *                       before D93 (xa_ahead then applies). Default 1: a
 *                       CdRead is a read of a file at an offset on a worker
 *                       thread on core 1, and the XA stream is read ahead
 *                       from its start there (instead of xa_ahead's
 *                       windows); the same bytes, the same ticks (D93).
 *                       With the digital copy the worker is on core 2
 *                       instead (D158)
 *       cd_helper=0     with cd_native=1 and the digital copy: no helper
 *                       thread decoding the second half of a long read
 *                       (default 1; D158)
 *       cd_async=0|1    with cd_native=1: 0, a CdRead completes inside
 *                       CdRead; 1, at the first vblank after the worker is
 *                       done, so the loaders animate meanwhile (D159).
 *                       Defaults to 1 for digital copies and real-time disc
 *                       images, 0 for other sources and virtual-clock images.
 *       gpu_opaque=0    every atlas triangle drawn with the discard shader
 *                       (default 1: with gpu=1 and tex_cache=1, triangles
 *                       whose texture blocks have no transparent or
 *                       semi-transparent texel drawn by a shader without
 *                       discard, the same pixels; D65, D68). A 0 for any of
 *                       these three needs config_version=3 in the file too:
 *                       without it, it is taken as written before they were
 *                       on by default, and ignored
 *       fast_render=0   the arena build only: the renderers as translated
 *                       from the asm. Default 3 (D124, the owner's decision
 *                       after 7D2a/7D2b), the only choice in the native
 *                       build (D100): the hand-written renderers as
 *                       readable C, no GTE data registers, scratchpad,
 *                       spill area or hand stack. The register-file builds
 *                       of 1 and 2, and ngte_fx, went in D127; any other
 *                       value is taken as 3
 *       gpu_direct=0    with gpu=1, each widescreen or 60 fps picture copied
 *                       into its slot and the screen cleared before it, as
 *                       before D69 (default 1: a picture that is one target
 *                       whole is shown from it, or takes its texture when
 *                       the game clears it; the same pixels)
 *       gpu_lean=0      the 40-byte vertex everywhere (default 1: with gpu=1
 *                       and neither persp nor subpixel, a 28-byte vertex
 *                       instead of 40, the same pixels; D70, D74)
 *       gpu_fused=0     the render thread's work as before D92 (default 1:
 *                       with gpu_lean, the slab's vertices go to the lean
 *                       vertex in one pass, the atlas blocks found are kept
 *                       by page, CLUT and blocks, a draw's program is chosen
 *                       once per run of like triangles, and consecutive
 *                       untextured subtract draws are joined; the same GL
 *                       triangles and state). gpu_fused=2: the two ways in
 *                       turn, a vertex buffer each, timed ("gpu fused ab"
 *                       lines, tools/vita/fused_ab_summary.py; diagnostic)
 *       gpu_join=0      with gpu=1, each of PsyCross's draws its own GL draw
 *                       (default 1: consecutive draws with the same target,
 *                       clip, offset and blend joined into one, split only
 *                       where the program changes; the same pixels; D74)
 *       gpu_uber=1      with gpu=1 and the atlas, the opaque textured and
 *                       untextured triangles of a draw in one program, not a
 *                       switch at each change (the same pixels, but no faster
 *                       on a Vita once draws are joined: off; D74)
 *       gpu_fill=1      with gpu=1, log per picture the pixels each kind of
 *                       draw covers and what the GPU shades (diagnostic, D74)
 *       gpu_bench=1     with gpu=1, each 300-vblank window draws with one of
 *                       D74's variants in turn (two of them change the
 *                       picture) and logs the GPU's time for the scene
 *       parse_thread=0  PsyCross's OT walk on the game thread. 1: with
 *                       gpu=1 and render_thread=1, the walk on a thread of
 *                       its own, core 1, walking a copy of the frame's
 *                       primitives while the game goes on (D71, D74; the
 *                       default until #195). 2 (the default since #195): as
 *                       1, but a list handed over while a job of the
 *                       presenter's thread is pending (30 Hz with
 *                       in-between frames, the title, the attract demos) is
 *                       walked on the game thread from the copy, so it
 *                       doesn't preempt the presenter on core 1; the same
 *                       commands. The owner's 60 HZ play has no presenter
 *                       job, so there 2 is 1
 *       native_draw=0   the hand renderers' primitives parsed by
 *                       PsyCross's OT walk (default 1 since D91: with
 *                       fast_render=2 they reach the walk as native draw
 *                       lists, the same triangles; D82, D86, D91)
 *       native_draw=2   the renderers' PS1 primitives as with 0, parsed by
 *                       the walk with the native draw lists' converter
 *                       (D92). With 1 and 2 the walk also parses the other
 *                       polygon packets (particles, shadows, flame, HUD) so
 *       nd_fast=0       with native_draw 1 or 2, only the records go
 *                       through that converter (D92)
 *       nd_ab=1         with native_draw=1, timing: native_draw 0, 1 and 2
 *                       take turns, 8 lists each, and the "draw ab" and
 *                       "parse ab" lines time each (diagnostic, D91, D92)
 *       nd_direct=1     with native_draw 1 or 2 and the lean GL vertex
 *                       (gpu_lean, gpu_fused=1, no persp or subpixel): the
 *                       walk leaves its triangles in the GL's form and the
 *                       render thread draws them as they are, adding only
 *                       the atlas's part (D99; default 1 since D105). 0:
 *                       the render thread converts them (expand_lean). 2:
 *                       the walk lists them only, and the GL side converts
 *                       them as well and compares (diagnostic)
 *       gpu_clear=0     with gpu=1, the clears as before D111: each pixel
 *                       through the wrap, and each whole clear writing the
 *                       target log's base (default 2 since D111's hardware
 *                       runs: ClearImage's VRAM rect and the logs' replays
 *                       filled row by row with NEON, a whole clear's log base
 *                       kept as its colour, and a clear of a target whole
 *                       left to the target's read-back, which rewrites that
 *                       rect anyway; the same pixels). 1: the fills only.
 *                       3: 2's audit, poison where 2 writes nothing (a
 *                       picture that differs shows a reader; diagnostic)
 *       terrain_gpu=0   the opaque terrain projected, fogged and linked by the
 *                       CPU again. Default 1 (#404): with gpu=1,
 *                       native_draw=1, subpixel=1 and tex_filter=0 the GPU
 *                       draws it from the level's own buffers, near faces and
 *                       moving sectors too, and the CPU skips those faces
 *                       (#357 to #360, docs/terrain-gpu.md). See-through
 *                       faces, loads, the title and its 16:9 demos, cutscenes
 *                       and the credits stay the CPU's, and so does everything
 *                       while one of those settings is another (the menu's
 *                       WOBBLE FIX OFF): the picture is then the one with 0,
 *                       and the log says so. Not in the options menu
 *       terrain_check=1 with terrain_gpu=1: each level's vertices through the
 *                       real vertex shader and through the C stage it copies,
 *                       the differences logged (diagnostic; default 0)
 *       terrain_check=2 mark samples outside a terrain tile in magenta (#413)
 *       terrain_check=3 clamp to the tile without marking (#413)
 *       terrain_gpu=2   with gpu=1 and native_draw 1 or 2: the opaque terrain
 *                       drawn first with a depth, then the rest of the walk
 *                       in its order, testing it (#355, docs/terrain-gpu.md;
 *                       the trial of terrain on the GPU). 2: the depth is the
 *                       triangle's place in the walk (the same picture). 3:
 *                       its ordering-table slot, what drew before the terrain
 *                       a slot farther (differs only where two terrain faces
 *                       share a slot). Diagnostic: draws nothing faster
 *                       (default 0; not in the options menu)
 *       parse_core=3    that thread on core 3, the system's, if the start-up
 *                       check ("cores" line) found a thread of ours may run
 *                       there; else core 1 (default 1; D71)
 *       pres_thread=0   the presenter's in-between frame
 *                       on the game thread, as 7e (default 1: on a thread of
 *                       its own beside the logic draw, recording into the
 *                       render thread's buffers; stage 7f, D126). It needs
 *                       gpu=1 and render_thread=1, and with persp or
 *                       subpixel on (the vertex cache) the frame is drawn
 *                       on the game thread anyway
 *       pres_pressure=1  try a present hold after sustained buffer waits (#198)
 *       pres_core=3     that thread on core 3 if the start-up check allows
 *                       it; else core 1 (default 1; D126). 2: core 2,
 *                       behind the render thread (#195)
 *       pres_prio=N     that thread's priority, 0x40 to 0xBF (default 0x9A,
 *                       behind the parse thread's 0x98; 0x96 is ahead of
 *                       it; #195)
 *       pres_demo_inline=0  in an attract demo at 16:9, both presenter
 *                       frames on that thread, the in-between one waited
 *                       for before the real one starts (D211's order).
 *                       Default 1 (#227, D222): the in-between frame inline
 *                       on the game thread, only the real frame there
 *                       (the same pictures; #232)
 *       vc_lazy=1       with persp or subpixel, the presenter's projections
 *                       worked out when first read (#193, #195; the same
 *                       pictures). Default 0 (#198): as it makes them; the
 *                       lazy form locked the game-over screen at 60 late a 300
 *       vc_lazy_logic=N with persp or subpixel, the logic
 *                       draw's projections: 0 each one at once on the game
 *                       thread, 2 always kept for the walk, 1 (default)
 *                       kept while the walk has time (D188; the same
 *                       pictures; #196), 3 also a quota kept while the
 *                       walk runs, sized from its idle time (#204)
 *       vc_repeat=N     with persp or subpixel, an exact repeat's maths
 *                       skipped (#228): 0 never, 1 its record in each
 *                       table's rp array (D221), 2 (default) in the entry
 *                       itself (#259; the same pictures)
 *       vc_fast_rec=N   with persp or subpixel, the logic draw's native
 *                       record, bits: 1 its find and maths inlined (0:
 *                       called, as before #259); 2 without the cost model's
 *                       counts (vc.div, vc.probe, vc.lines and the vc.rec
 *                       ones of the game thread stay 0); 4 each record done
 *                       one late, after the next prefetched its entry (#259
 *                       attempt 2); any nonzero includes 1. Default 7 (D281:
 *                       0.62 ms off Artisans' game thread on hardware, D280);
 *                       1 for the counts. The same pictures in each
 *       found_fast=N    with persp or subpixel, the walk's lookup of a
 *                       polygon whose vertices are all found: 2 (default)
 *                       on its short path with each vertex's first probe
 *                       read up front, 1 the short path alone, 0 the full
 *                       body for every polygon (as before #233; D226; the
 *                       same pictures; #274)
 *       handover=0      the models' corners recorded in the vertex cache and
 *                       looked up by their pixels again. Default 4 (#404):
 *                       with persp or subpixel and native_draw=1 their
 *                       renderers give them to the walk at their exact places
 *                       with their records (docs/moby-gpu.md). 1 only Spyro's
 *                       (#375); 2 the regular and specular mobys' too (#376);
 *                       3 the shadows', the glows' and the dragon ring's too
 *                       (#329, #348); 4 the lit mobys' too (#380). Not in the
 *                       options menu. A vcache handover line with 1 to 4
 *       grid_corner=0   with persp or subpixel, a corner of the ground that
 *                       the game moved on the screen close to the camera
 *                       looked up by its pixel again, where it can get a
 *                       model's point; default 1, drawn at its own (#386,
 *                       #401; not in the options menu). A vcache grid
 *                       corners line with 1
 *       sky_cut=0       with persp or subpixel, the corners of the sky seen
 *                       through a portal looked up by their pixels again:
 *                       the horizon there tilts, and the portal's edge has
 *                       notches, for a frame; default 1, drawn with the
 *                       corners its clipper worked out (#381, #401; not in
 *                       the options menu; 0.35 MB, none with 0). A vcache
 *                       sky cut line with 1
 *       near_split=1    with persp=1 and subpixel=1, the ground's nearest pieces (the
 *                       renderer's last list) go to the walk with their
 *                       corners in 3D, also those behind the camera, where
 *                       the GPU cuts them: a wall beside the camera keeps
 *                       its texture straight, and no hole opens in it
 *                       (#400; not in the options menu); default 0. Off with
 *                       persp=0 or subpixel=0. A vcache handover line with 1
 *       handover_pins=0 with handover=1 to 4, the triangles dropped without
 *                       area pin no corner and aren't looked at (cracks;
 *                       it measures what that costs, #376); default 1
 *       vc_helper=N     with persp or subpixel, the logic draw's kept
 *                       projections: 1 worked out by a helper on core 2
 *                       while the game thread records (#272, D270), 2
 *                       every one kept for the walk while the store has
 *                       room (a diagnostic: the game thread's cost of a
 *                       kept projection), 0 (default) neither, as before.
 *                       The same pictures in each; a vchelp line with 1, 2
 *       tex_filter=N    with gpu=1, filter textures after the palette lookup:
 *                       1 bilinear (the GPU's own, cheap), 2 3-point (N64
 *                       style, by hand, slower) (default 0: off; D43;
 *                       decisions D39). A developer's key since D153 (the
 *                       menu's TEX FILTER row is gone): read only with
 *                       config_version=5 in the file, as dynres= is
 *       wobble=1        with gpu=1, the PS1's wobble: persp and subpixel
 *                       below both off. Default 0 (#177, the owner's
 *                       decision): both on, no wobble. The menu's WOBBLE FIX
 *                       row (OFF is wobble=1; PSX WOBBLE, ON for wobble=1,
 *                       until D282), which replaced their two rows (picture.c)
 *       persp=1         with gpu=1, perspective-correct textures on polygons
 *                       the GTE projected (D39)
 *       subpixel=1      with gpu=1, those polygons' vertices at their exact
 *                       sub-pixel positions (D39)
 *                       (both on by default since #177; developers' keys
 *                       since then: a line wins over wobble= for its own
 *                       half. An old menu's file, below config_version=6
 *                       with no wobble= line, has both: persp=1 subpixel=1
 *                       is read as wobble off, and persp=0 subpixel=0, the
 *                       old default the menu wrote, as today's default,
 *                       wobble off too; neither pair is taken, and the
 *                       menu's next save drops it. Mixed pairs migrate
 *                       only in a complete old menu block (#407))
 *                       (wobble, res, draw_distance are also options menu
 *                       rows: picture.c, D48)
 *       draw_distance=N the draw distance, percent: 100 (the default,
 *                       the original; the menu's NORMAL) or 400 (MAX
 *                       (ADAPTIVE), #261; 150 and 200 are still read): the
 *                       world's detail and the mobys, picture only
 *                       (src/game/lod.c, D49). A 200 in the block an older
 *                       menu wrote (below config_version=7, every line
 *                       after its config_version line a row's) was its
 *                       MAX (2X before #260): read as 400 (#267)
 *       dd_budget=auto  with 60 Hz logic in play, the longer draw
 *                       distance's work budget follows the game thread's
 *                       measured time per logic frame (the default, #212;
 *                       lod_time.c): 14.5 ms of the 16.7, from 48 KB of
 *                       primitives up to the draw's span; needs stats=1,
 *                       else a fixed 48 KB.
 *                       dd_budget=0: no work budget, only the buffer's
 *                       limits, as before #180 (#185). dd_budget=1: each
 *                       draw keeps under LOD_BUDGET_60, 48 KB of primitives,
 *                       as the default was until #212 (D175); dd_budget=N
 *                       (2-1024): under N KB
 *       dd_free=0       with a 60 Hz budget, a draw over it holds the
 *                       longer distance back as before #271. The default,
 *                       1, still lets the scale grow while each draw writes
 *                       no more bytes and vertex-cache records than the
 *                       last 1x draw, and backs off as soon as it writes
 *                       more (the owner's decision of 2026-11-26; lod.c)
 *       tex_cache=0     with gpu=1, sample textures from VRAM with the
 *                       palette lookup per pixel instead of the decoded
 *                       atlas (default 1; the same pixels; D41)
 *       shader_cache=0  with gpu=1, compile every shader program at each start
 *                       (default 1: a program compiled once is kept in
 *                       ux0:data/spyro/shader_cache and loaded from there
 *                       at later starts; gpu_gl.c, #201)
 *       bench=1         with gpu=1, leave the game alone (no input): from
 *                       vblank 600 it cycles res, tex_filter, persp and
 *                       subpixel through the intro, title and attract demos
 *                       and logs each set's speed ("bench" lines; D41), at
 *                       30 fps, 4:3 and 16:9; bench=2 keeps interp=
 *       shot_hold=MS    after each shot, hold the game (its picture on
 *                       screen) until hold.ack appears, at most MS ms
 *                       (tools/vita/vita3k_run.sh CAPTURE=1)
 *       poke=V:ADDR=VALUE  at vblank V, write a 32-bit word to PS1 RAM (hex
 *                       ADDR and VALUE; tests, as the linux32 host's --poke)
 *       hang_dump=0     no crash dump when the watchdog finds the game stuck
 *                       (default 1: 20 s after its "hang:" line; watchdog.c, D73)
 *       hang_test=V     tests: the game thread spins from vblank V
 *                       (hang_test=V,wait: blocks on a semaphore)
 *       vdm_ring=KB     GXM's VDM ring for vitaGL, in KB (default 0:
 *                       vitaGL's, 128 KB); Vita3K routes pass 1024 (D166).
 *                       gpu_gl.c reads it before vglInit*; here it is only
 *                       accepted
 *       vcount_test=N   tests: the display's 16-bit vblank counter wraps N
 *                       vblanks after start-up, not after up to 18 minutes
 *                       (vblank.c widens it; before D90 the game froze there)
 *       log_sync=1      each log line written by the thread that logs it
 *                       (default 0: a writer thread on cores 1-2; log.c, D75)
 *       atlas_cpu=0     with gpu=1 and the atlas, new texture blocks decoded
 *                       by a GPU pass into the atlas, as before D79 (default
 *                       1: decoded on the CPU straight into the atlas
 *                       texture's memory, the same texels, no GPU scene);
 *                       2: the GPU pass, then each block compared with the
 *                       CPU's decode and the differences logged (hardware)
 */
#define SDL_MAIN_HANDLED
#include "vita.h"
#include "vita_pc.h"
#include "watchdog.h"
#include "psx_arena.h"
#include "psx_cdimage.h"
#include "cd_policy.h"
#include "psx_cdnative.h"
#include "psx_hooks.h"
#include "psx_mcrd_import.h"
#include "psx_clock.h"
#include "psx_region.h"
#include "psx_spu.h"
#include "psx_vcache.h" /* vc_lazy= (#195) */
#include "../../game/cheats_port.h"
#include "../../game/present.h" /* port_present_pres_join (D126) */
#include "../../game/lod.h"     /* dd_budget= (D175, #185) */
#include "encore/platform.h"
#include "vpk_log.h"
/* lod_time.c: dd_budget=auto (#212) */
void vita_lod_time_set_auto(int on);
void vita_lod_time_init(void);

#include <SDL2/SDL.h>
#include <psp2/appmgr.h>
#include <psp2/display.h>
#include <psp2/io/stat.h>
#include <psp2/io/fcntl.h>
#include <psp2/kernel/processmgr.h>
#include <psp2/kernel/threadmgr.h>
#include <psp2/power.h>
#include <vitaGL.h>
#include <vitashark.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* newlib's heap (the arena's 16 MB-aligned 2 MB comes out of it, D25; the
 * native build's block, D106) and a
 * small main stack: the game's MIPS stack lives in the arena, and kh1's
 * 52 MiB stack failed on hardware while Vita3K took it (D7). */
int _newlib_heap_size_user = 128 * 1024 * 1024;
unsigned int sceUserMainThreadStackSize = 4 * 1024 * 1024;

/* disc_dir: the data folder, set in main from enc_path (#287) */
VitaOpts g_vita_opts = {.stats = 1, .filter = 1, .realtime = 1,
                        .gpu = 1, .gpu_readback = 2, .gpu_time = 0, .widescreen = 1, .interp = 4 /* D150 */,
                        .persp = 1, .subpixel = 1, .wobble = 0, /* #177: PSX WOBBLE off, the fix on */
                        .interp_budget = 1, .mixer = 3, .tex_cache = 1, .analog = 1,
                        .shader_cache = 1, /* #201 */
                        .render_thread = 1, .xa_ahead = 1, .gpu_opaque = 1, /* D68 */
                        .gpu_direct = 1, /* D69 */
                        .present_due = 1, /* D112: the default after hardware runs 7C1-7C4 */
                        .gpu_join = 1, .gpu_lean = 1, /* D74 */
                        .parse_thread = 2, /* #195: 1 since D74 */
                        .dynres = 0, /* D75: off by default after hardware run J6 */
                        .atlas_cpu = 1, /* D79 */
                        .gpu_fused = 1, /* D92 */
                        .cd_native = 1, /* D93: on after hardware runs V1/V2 */
                        .cd_async = -1, /* D159, #417: choose after opening the disc */
                        .parse_core = 1, .pres_thread = 1, .pres_core = 1, /* D126 */
                        .shacc_ur0 = 1, /* D163 */
                        .free_camera = 1, .cam_invert_x = 1, .cam_invert_y = 1, /* D53 */
                        .cam_speed = 100, .cam_recentre = 1, .draw_distance = 100};

extern void spyro_main(void);
extern int g_fast_render; /* src/game/mips2c_rt.h, D72 */
extern int g_native_draw; /* src/game/native_draw.c, D82 */
extern int g_nd_fast;     /* D92 */
extern int g_nd_ab; /* D91 */
extern int g_nd_direct; /* D99 */
extern int g_gpu_clear; /* gpu_soft.c, D111 */
int psx_terrain_gpu(int mode); /* gpu_walk.c (#355) */
extern int g_terrain_gpu, g_terrain_exact; /* gpu_walk.c, terrain_mesh.c */
extern int g_terrain_check;    /* terrain_gl.c (#357) */
static int s_terrain_gpu = 1;  /* terrain_gpu= (#355, #357; on since #404): 0 to 3 */
extern int g_vita_pres_prio; /* pres_thread.c, pres_prio= (#195) */
static int s_vc_lazy = 0;    /* vc_lazy= (#195): psx_vcache_set_lazy (#193); off since #198 */
static int s_vc_lazy_logic = 1; /* vc_lazy_logic= (#196): psx_vcache_set_lazy_logic (D188) */
static int s_vc_repeat = 2;     /* vc_repeat= (#228, #259): psx_vcache_set_repeat */
static int s_vc_fast_rec = 7;   /* vc_fast_rec= (#259, D281): psx_vcache_set_fast_record */
static int s_found_fast = 2;    /* found_fast= (#274): psx_vcache_set_found_fast (D226) */
static int s_vc_helper = 0;     /* vc_helper= (#272, D270): psx_vcache_set_helper */
static int s_handover = 4;      /* handover= (#375; on since #404): psx_vcache_set_handover */
static int s_near_split = 0;    /* near_split= (#400): psx_vcache_set_near_split */
int vita_vchelp_init(void);     /* pres_thread.c (#272) */
void nd_init(void (*log)(const char *fmt, ...));

/* src/game/port.c: the data labels' pointers into the arena (D25). */
void port_arena_symbols(void (*log)(const char *fmt, ...));

/* vitaGL's runtime shader compiler, Sony's libshacccg.suprx (D35, D163).
 * The places: vitaGL's own two in ur0:data, then the data folder, for the
 * set-ups where a safe app is refused ur0:data (issue #152: a PS TV whose
 * safe apps get 0x80010002, "no such file", there for a stat and for a
 * module load alike, with the module installed; the owner's Vita reads it).
 *   1: in one of vitaGL's places by a stat, as before D163: vitaGL loads it
 *      at its start and nothing here changes.
 *   2: loaded here, with the libshark vitaGL links and the allocators
 *      vitaGL's own start gives it (start_shader_compiler: vglMalloc and
 *      vglFree, which the compiler calls from the first compile on, after
 *      vglInit). shark_init does nothing once the module is loaded, so
 *      vitaGL's start finds the compiler there and loads nothing again.
 *   0: none. s_shacc_code is then the first place's code, for the screen.
 * Every refusal goes to the log with its code. */
static void *shacc_malloc(size_t size) { return vglMalloc(size); }
static void shacc_free(void *p) { vglFree(p); }
static int s_shacc_code;

static int shader_compiler(void) {
  char own[160];
  const char *const paths[3] = {"ur0:data/libshacccg.suprx", "ur0:data/external/libshacccg.suprx",
                                own};
  int first = g_vita_opts.shacc_ur0 ? 0 : 2, i, r;
  int stat_code[2] = {0, 0};
  snprintf(own, sizeof own, "%s/libshacccg.suprx", vita_data_dir());
  if (!g_vita_opts.shacc_ur0)
    vita_log("gpu: shacc_ur0=0: ur0:data counts as unreadable (a test of D163)");
  for (i = first; i < 2; i++) {
    SceIoStat st;
    if ((stat_code[i] = sceIoGetstat(paths[i], &st)) >= 0)
      return 1;
  }
  s_shacc_code = 0;
  for (i = first; i < 3; i++) {
    shark_set_allocators(shacc_malloc, shacc_free);
    if ((r = shark_init(paths[i])) >= 0) {
      vita_log("gpu: shader compiler loaded from %s (D163)", paths[i]);
      return 2;
    }
    if (i < 2)
      vita_log("gpu: %s: stat %08x, load %08x", paths[i], (unsigned)stat_code[i], (unsigned)r);
    else
      vita_log("gpu: %s: load %08x", paths[i], (unsigned)r);
    if (!s_shacc_code)
      s_shacc_code = i < 2 ? stat_code[i] : r;
  }
  return 0;
}

static void parse_list(const char *v, int *out, int *n, int max) {
  char buf[512], *tok;
  snprintf(buf, sizeof buf, "%s", v);
  for (tok = strtok(buf, ","); tok && *n < max; tok = strtok(NULL, ","))
    out[(*n)++] = atoi(tok);
}

/* res=native | ps1 (or 1); anything else is native once the file is read (D85) */
static int parse_res(const char *v) {
  if (!strcmp(v, "native"))
    return 0;
  if (!strcmp(v, "ps1"))
    return 1;
  return atoi(v);
}

static void parse_poke(const char *v) {
  unsigned vb, addr, value;
  if (g_vita_opts.npokes < VITA_MAX_POKES && sscanf(v, "%u:%x=%x", &vb, &addr, &value) == 3 &&
      PSX_MEM_OK(addr, 4u)) {
    g_vita_opts.pokes[g_vita_opts.npokes].vblank = (int)vb;
    g_vita_opts.pokes[g_vita_opts.npokes].addr = addr;
    g_vita_opts.pokes[g_vita_opts.npokes++].value = value;
  } else {
    vita_log("config: bad poke %s", v);
  }
}

/* render_thread=0, xa_ahead=0 and gpu_opaque=0 lines in a file older than
 * config_version=3, not taken (D68): the menu's save drops them (menu.c) */
const char *g_vita_config_stale[4];
/* a pal60= line (D148's PAL 60 row, gone with D150): the menu's save drops it */
int g_vita_config_pal60;
/* tex_filter= and dynres= lines in a file older than config_version=5: the
 * rows the menu had until D153 wrote them, so they aren't taken and the
 * menu's save drops them; and an old menu's persp= and subpixel= lines,
 * the rows PSX WOBBLE replaced (#177) (NULL-ended) */
const char *g_vita_config_rows_gone[5];

void pres_draw_want(void); /* src/game/pres/pres_draw.c */
int vita_menu_key(const char *key);        /* menu.c (#267) */
int vita_menu_last_value(const char *key); /* menu.c (#267) */

/* #267: the rows every options menu has written since its DRAW DISTANCE
 * row came (D48, with RESOLUTION; the others from D45-D47). The test tools'
 * base lines write some of them (widescreen, interp, free_camera,
 * cam_invert_x, cam_invert_y), never res, analog or cam_speed. */
static const char *const k_menu_since_d48[] = {
    "widescreen", "interp",       "res",          "draw_distance", "analog",
    "free_camera", "cam_invert_x", "cam_invert_y", "cam_speed",
};
#define MENU_SINCE_D48_ALL ((1u << (sizeof k_menu_since_d48 / sizeof k_menu_since_d48[0])) - 1)

static void read_config(void) {
  char line[512];
  int version = 1, version_max = 1, interp_line = 0, wobble_line = 0, i;
  /* #267: the lines after the last config_version line are all the menu's
   * rows' keys (tail_rows), and which of k_menu_since_d48 they hold */
  int version_line = 0, tail_rows = 0;
  unsigned tail_d48 = 0, tail_pic = 0;
  /* #177: persp= and subpixel= lines, taken after the loop over wobble= */
  int pic_line[2] = {0, 0}, pic_value[2] = {0, 0};
  /* D153: the two keys whose menu rows are gone; taken after the loop, once
   * the file's version is known */
  static const char *const k_gone_keys[2] = {"tex_filter", "dynres"};
  static const char *const k_gone_rows[2] = {"TEX FILTER", "DYNAMIC RES"};
  int *const gone[2] = {&g_vita_opts.tex_filter, &g_vita_opts.dynres};
  int gone_line[2] = {0, 0}, gone_value[2] = {0, 0}, ngone = 0;
  /* D68: the three switches' lines; a 0 before config_version=3 was the
   * old default or a test file's (tools/vita/fps-runs) */
  static const char *const k_switch_keys[3] = {"render_thread", "xa_ahead", "gpu_opaque"};
  int *const switches[3] = {&g_vita_opts.render_thread, &g_vita_opts.xa_ahead,
                            &g_vita_opts.gpu_opaque};
  int switch_line[3] = {0, 0, 0};
  FILE *f;
  snprintf(line, sizeof line, "%s/config.txt", vita_data_dir());
  f = fopen(line, "r");
  if (!f)
    return;
  while (fgets(line, sizeof line, f)) {
    char *eq = strchr(line, '='), *v, *e;
    if (line[0] == '#' || !eq)
      continue;
    *eq = 0;
    v = eq + 1;
    for (e = v + strlen(v); e > v && (e[-1] == '\n' || e[-1] == '\r' || e[-1] == ' '); )
      *--e = 0;
    if (!strcmp(line, "interp"))
      interp_line = 1; /* D44, below */
    if (!strcmp(line, "wobble"))
      wobble_line = 1; /* #177, below */
    if (!strcmp(line, "config_version")) { /* #267, below */
      version_line = tail_rows = 1;
      tail_d48 = tail_pic = 0;
    } else if (!vita_menu_key(line)) {
      tail_rows = 0;
    } else {
      for (i = 0; i < (int)(sizeof k_menu_since_d48 / sizeof k_menu_since_d48[0]); i++)
        if (!strcmp(line, k_menu_since_d48[i]))
          tail_d48 |= 1u << i;
    }
    if (vita_menu_load(line, v))
      ; /* a menu row's key: widescreen, interp, interp_budget, ... (menu.c, D45) */
    else if (!strcmp(line, "pal50"))
      g_RegionPal50 = atoi(v) != 0; /* the host's --pal50 (D150) */
    else if (!strcmp(line, "pal60"))
      g_vita_config_pal60 = 1; /* D148's PAL 60 row, gone with D150: dropped at the next save */
    else if (!strcmp(line, k_gone_keys[0]) || !strcmp(line, k_gone_keys[1])) {
      i = strcmp(line, k_gone_keys[0]) != 0;
      gone_line[i] = 1;
      gone_value[i] = atoi(v);
    }
    else if (!strcmp(line, "persp") || !strcmp(line, "subpixel")) {
      i = strcmp(line, "persp") != 0;
      tail_pic |= 1u << i;
      pic_line[i] = 1;
      pic_value[i] = atoi(v) != 0;
    }
    else if (!strcmp(line, "disc"))
      snprintf(g_vita_opts.disc_dir, sizeof g_vita_opts.disc_dir, "%s", v);
    else if (!strcmp(line, "region_dev"))
      g_RegionDev = atoi(v) != 0; /* the host's --region-dev (D133, D143) */
    else if (!strcmp(line, "frames"))
      g_vita_opts.frames = atoi(v);
    else if (!strcmp(line, "keep_awake"))
      g_vita_opts.keep_awake = atoi(v);
    else if (!strcmp(line, "shot"))
      parse_list(v, g_vita_opts.shots, &g_vita_opts.nshots, VITA_MAX_SHOTS);
    else if (!strcmp(line, "shot_every"))
      g_vita_opts.shot_every = atoi(v);
    else if (!strcmp(line, "io_trace"))
      g_vita_opts.io_trace = atoi(v) != 0;
    else if (!strcmp(line, "stats"))
      g_vita_opts.stats = atoi(v);
    else if (!strcmp(line, "filter"))
      g_vita_opts.filter = atoi(v);
    else if (!strcmp(line, "pad"))
      snprintf(g_vita_opts.pad, sizeof g_vita_opts.pad, "%s", v);
    else if (!strcmp(line, "wav"))
      g_vita_opts.wav = atoi(v);
    else if (!strcmp(line, "realtime"))
      g_vita_opts.realtime = atoi(v);
    else if (!strcmp(line, "vcount_test"))
      g_vita_opts.vcount_test = atoi(v);
    else if (!strcmp(line, "gpu"))
      g_vita_opts.gpu = atoi(v);
    else if (!strcmp(line, "shacc_ur0"))
      g_vita_opts.shacc_ur0 = atoi(v); /* D163 */
    else if (!strcmp(line, "gpu_res")) /* res='s old name; res= is a menu row */
      g_vita_opts.gpu_res = parse_res(v);
    else if (!strcmp(line, "gpu_time"))
      g_vita_opts.gpu_time = atoi(v);
    else if (!strcmp(line, "shot_hold"))
      g_vita_opts.shot_hold = atoi(v);
    else if (!strcmp(line, "poke"))
      parse_poke(v);
    else if (!strcmp(line, "gpu_dump"))
      g_vita_opts.gpu_dump = atoi(v);
    else if (!strcmp(line, "gpu_fill"))
      g_vita_opts.gpu_fill = atoi(v);
    else if (!strcmp(line, "gpu_join"))
      g_vita_opts.gpu_join = atoi(v);
    else if (!strcmp(line, "gpu_uber"))
      g_vita_opts.gpu_uber = atoi(v);
    else if (!strcmp(line, "gpu_bench"))
      g_vita_opts.gpu_bench = atoi(v);
    else if (!strcmp(line, "gpu_readback"))
      g_vita_opts.gpu_readback = atoi(v);
    else if (!strcmp(line, "mixer"))
      g_vita_opts.mixer = atoi(v);
    else if (!strcmp(line, "render_thread"))
      g_vita_opts.render_thread = atoi(v), switch_line[0] = 1;
    else if (!strcmp(line, "present_due"))
      g_vita_opts.present_due = atoi(v);
    else if (!strcmp(line, "xa_ahead"))
      g_vita_opts.xa_ahead = atoi(v), switch_line[1] = 1;
    else if (!strcmp(line, "cd_native"))
      g_vita_opts.cd_native = atoi(v);
    else if (!strcmp(line, "cd_helper"))
      g_psx_cdn_helper = atoi(v); /* D158 */
    else if (!strcmp(line, "cd_async"))
      g_vita_opts.cd_async = atoi(v); /* D159 */
    else if (!strcmp(line, "gpu_opaque"))
      g_vita_opts.gpu_opaque = atoi(v), switch_line[2] = 1;
    else if (!strcmp(line, "fast_render"))
#if SPYRO_NATIVE_MEM
      g_fast_render = 3; /* no mips2c units in a native build (D100); 1 and 2 went in D127 */
#else
      g_fast_render = atoi(v) ? 3 : 0; /* 0 the units; 1 and 2 went in D127 */
#endif
    else if (!strcmp(line, "gpu_direct"))
      g_vita_opts.gpu_direct = atoi(v);
    else if (!strcmp(line, "gpu_lean"))
      g_vita_opts.gpu_lean = atoi(v);
    else if (!strcmp(line, "gpu_fused"))
      g_vita_opts.gpu_fused = atoi(v);
    else if (!strcmp(line, "gpu_parts"))
      g_vita_opts.gpu_parts = atoi(v);
    else if (!strcmp(line, "gpu_clear"))
      g_gpu_clear = atoi(v);
    else if (!strcmp(line, "terrain_gpu")) /* #355, #357: 0 to 3 */
      s_terrain_gpu = atoi(v);
    else if (!strcmp(line, "terrain_check")) /* #357 */
      g_terrain_check = atoi(v);
    else if (!strcmp(line, "parse_thread"))
      g_vita_opts.parse_thread = atoi(v);
    else if (!strcmp(line, "native_draw"))
      g_native_draw = atoi(v);
    else if (!strcmp(line, "nd_fast"))
      g_nd_fast = atoi(v);
    else if (!strcmp(line, "nd_ab"))
      g_nd_ab = atoi(v);
    else if (!strcmp(line, "nd_direct"))
      g_nd_direct = atoi(v);
    else if (!strcmp(line, "parse_core"))
      g_vita_opts.parse_core = atoi(v);
    else if (!strcmp(line, "pres_thread"))
      g_vita_opts.pres_thread = atoi(v);
    else if (!strcmp(line, "pres_pressure"))
      g_vita_opts.pres_pressure = atoi(v) == 1;
    else if (!strcmp(line, "pres_core"))
      g_vita_opts.pres_core = atoi(v);
    else if (!strcmp(line, "pres_prio")) /* #195 */
      g_vita_pres_prio = (int)strtol(v, NULL, 0);
    else if (!strcmp(line, "pres_demo_inline")) /* #227 (D222), #232 */
      g_present_demo_inline = atoi(v) != 0;
    else if (!strcmp(line, "vc_lazy")) /* #195 */
      s_vc_lazy = atoi(v) != 0;
    else if (!strcmp(line, "vc_lazy_logic")) { /* #196, #204: 0 to 3 */
      const int m = atoi(v);
      s_vc_lazy_logic = m < 0 ? 0 : m > 3 ? 3 : m;
    }
    else if (!strcmp(line, "vc_repeat")) { /* #228, #259: 0 to 2 */
      const int m = atoi(v);
      s_vc_repeat = m < 0 ? 0 : m > 2 ? 2 : m;
    }
    else if (!strcmp(line, "vc_fast_rec")) { /* #259: 0 to 7 (vcache.c FR_*) */
      const int m = atoi(v);
      s_vc_fast_rec = m < 0 ? 0 : m > 7 ? 7 : m;
    }
    else if (!strcmp(line, "found_fast")) { /* #233 (D226), #274: 0 to 2 */
      const int m = atoi(v);
      s_found_fast = m < 0 ? 0 : m > 2 ? 2 : m;
    }
    else if (!strcmp(line, "handover")) { /* #375, #376, #329, #380: 0 to 4 */
      const int m = atoi(v);
      s_handover = m < 0 ? 0 : m > 4 ? 4 : m;
    }
    else if (!strcmp(line, "near_split")) /* #400 */
      s_near_split = atoi(v) != 0;
    else if (!strcmp(line, "grid_corner")) /* #386 */
      psx_vcache_set_grid_corner(atoi(v));
    else if (!strcmp(line, "sky_cut")) /* #381 */
      psx_vcache_set_sky_cut(atoi(v));
    else if (!strcmp(line, "handover_pins")) /* #376: 0 only measures the pins' cost */
      g_vc_hand_pins = atoi(v) != 0;
    else if (!strcmp(line, "vc_helper")) { /* #272: 0 to 2 */
      const int m = atoi(v);
      s_vc_helper = m < 0 ? 0 : m > 2 ? 2 : m;
    }
    else if (!strcmp(line, "interp_budget")) /* a menu row until D75 */
      g_vita_opts.interp_budget = atoi(v);
    else if (!strcmp(line, "gpu_meter"))
      g_vita_opts.gpu_meter = atoi(v);
    else if (!strcmp(line, "log_sync"))
      g_vita_opts.log_sync = atoi(v);
    else if (!strcmp(line, "atlas_cpu"))
      g_vita_opts.atlas_cpu = atoi(v);
    else if (!strcmp(line, "shot_hd"))
      g_vita_opts.shot_hd = atoi(v);
    else if (!strcmp(line, "widescreen_exact"))
      g_vita_opts.widescreen_exact = atoi(v);
    else if (!strcmp(line, "menu_test"))
      parse_list(v, g_vita_opts.menu_test, &g_vita_opts.nmenu_test, 4);
    else if (!strcmp(line, "menu_keys")) {
      if (vita_menu_test_keys(v) != 0)
        vita_log("config: menu_keys: unknown button in %s", v);
    }
    else if (!strcmp(line, "bench"))
      g_vita_opts.bench = atoi(v);
    else if (!strcmp(line, "tex_cache"))
      g_vita_opts.tex_cache = atoi(v);
    else if (!strcmp(line, "shader_cache"))
      g_vita_opts.shader_cache = atoi(v); /* gpu_gl.c's program cache (#201) */
    else if (!strcmp(line, "dd_budget")) { /* the 60 Hz work budget (D175, #185, #212) */
      const int kb = atoi(v);
      vita_lod_time_set_auto(!strcmp(v, "auto")); /* sized from the frame's time (lod_time.c) */
      g_lod.budget = !strcmp(v, "auto") || kb == 1 ? LOD_BUDGET_60 /* where auto starts; 1: D175's */
                     : kb > 0                      ? (kb > 1024 ? 1024 : kb) * 1024
                                                   : 0;
    }
    else if (!strcmp(line, "dd_free")) /* #271: 0 the 60 Hz budget alone, as before */
      g_lod.grow_free = atoi(v) != 0;
    else if (!strcmp(line, "state_test"))
      vita_savestate_config(v);
    else if (vita_bugrep_config(line, v))
      ; /* bug_report_secs=, bug_report_kb=, bug_report_test= (bugrep_vita.c, #339) */
    else if (vita_watchdog_config(line, v))
      ; /* hang_dump=, hang_test= (watchdog.c, D73) */
    else if (!strcmp(line, "vdm_ring"))
      ; /* read and applied by gpu_gl.c before vglInit* (vdm_ring_kb, D166) */
    else if (!strcmp(line, "config_version")) {
      version = atoi(v);
      if (version > version_max)
        version_max = version; /* #177, below */
    }
    else
      vita_log("config: unknown key %s", line);
  }
  fclose(f);
  /* The menu writes every row's key on every save, so a default it wrote
   * isn't the player's choice: read as today's default, 60 HZ (D150), as D68
   * did for its switches. Before 60 fps went experimental (D44) it was the
   * default, and the menu wrote interp=1 (config_version 1); from D44 to D149
   * off was, and it wrote interp=0 (config_version 2 and 3). A 1 written
   * since D44, a 4, or any value with config_version=4 is the player's. */
  if (interp_line && ((g_vita_opts.interp == 1 && version < 2) ||
                      (g_vita_opts.interp == 0 && version < 4))) {
    vita_log("config: interp=%d without config_version=%d is an old default: 60 HZ, the "
             "default since D150 (interp=4; change it in the menu, SELECT+START)",
             g_vita_opts.interp, g_vita_opts.interp == 1 ? 2 : 4);
    g_vita_opts.interp = 4;
  }
  /* The menu's MAX (ADAPTIVE) was 200 from #260 to #261 (D255; 2X from D49
   * until #260), and is 400 (DD_MAX_PCT) since: a 200 that menu saved would
   * show 200% and step to NORMAL. So a draw_distance=200 in the block an
   * older menu wrote is read as today's MAX. The menu writes the file's other
   * lines, then config_version=N, then every row's key and nothing else: here
   * the last config_version line is below 7, and every line after it is a
   * row's key (or a gone row's), with the nine rows every menu has written
   * since D48 among them. The test tools put their run's lines (frames=,
   * shot=, pad=, dd_budget=, ...) after their config_version line, or write
   * none (the kit's v3k_run.sh), so a developer's 200 stays 200, as does a
   * 200 with config_version=7 (the menu writes back a value it didn't
   * change). */
  if (version_line && version < 7 && tail_rows && tail_d48 == MENU_SINCE_D48_ALL &&
      g_vita_opts.draw_distance == 200) {
    const int max = vita_menu_last_value("draw_distance");
    if (max > 200) {
      vita_log("config: draw_distance=200 from the options menu before config_version=7 is its "
               "MAX (ADAPTIVE): %d%% (#267)", max);
      g_vita_opts.draw_distance = max;
    }
  }
  if (g_vita_config_pal60)
    vita_log("config: pal60= is no longer read (D150): the PAL disc runs at US timing, and the "
             "60 FPS row's 60 HZ is 60 Hz logic on it too");
  /* The menu's TEX FILTER and DYNAMIC RES rows are gone (D153), and the menu
   * wrote every row's key at every save: a line from before config_version=5
   * may be a row's, with no row left to change it, so it isn't taken (both
   * stay off, the defaults) and goes at the menu's next save. With
   * config_version=5 the line is a developer's (the test tools write it). */
  for (i = 0; i < 2; i++) {
    if (!gone_line[i])
      continue;
    if (version >= 5) {
      *gone[i] = gone_value[i];
    } else {
      g_vita_config_rows_gone[ngone++] = k_gone_keys[i];
      if (gone_value[i] != 0)
        vita_log("config: %s=%d without config_version=5 is from the menu's %s row, gone "
                 "since D153: off", k_gone_keys[i], gone_value[i], k_gone_rows[i]);
    }
  }
  /* PSX WOBBLE (#177): one row for the PS1's wobble, perspective-correct
   * textures and sub-pixel vertices together, off by default (both on).
   * wobble=1 is the PS1's look, both off. persp= and subpixel= stay as
   * developers' keys (the test tools and fps-runs files write them): a line
   * wins over wobble= for its own half, wherever it is in the file. An old
   * menu's file (config_version below 6 in every config_version line, and no
   * wobble= line: the tools write config_version=6 or wobble=1 in their base
   * lines, so a run file's own config_version=5 after them doesn't count)
   * has both lines, as the menu wrote every row: persp=1 subpixel=1 is the
   * fix, wobble off, and persp=0 subpixel=0 was the default before #177, so
   * it is read as today's, wobble off too. Either pair isn't taken and goes
   * at the menu's next save. A mixed pair also came from the menu if
   * both keys are inside its complete final block (#407). Preserve
   * partial files and developer overrides outside that block. */
  g_vita_opts.persp = g_vita_opts.subpixel = !g_vita_opts.wobble;
  if (!wobble_line && version_max < 6 && pic_line[0] && pic_line[1] &&
      (pic_value[0] == pic_value[1] ||
       (tail_rows && tail_d48 == MENU_SINCE_D48_ALL && tail_pic == 3))) {
    g_vita_config_rows_gone[ngone++] = "persp";
    g_vita_config_rows_gone[ngone++] = "subpixel";
    vita_log("config: persp=%d subpixel=%d without config_version=6 is from the menu's two rows "
             "before PSX WOBBLE (#177): %s",
             pic_value[0], pic_value[1],
             pic_value[0] != pic_value[1] ? "mixed old menu rows, WOBBLE FIX ON (#407)" :
             pic_value[0] ? "WOBBLE FIX ON" : "the old default, read as today's: WOBBLE FIX ON");
  } else {
    if (pic_line[0])
      g_vita_opts.persp = pic_value[0];
    if (pic_line[1])
      g_vita_opts.subpixel = pic_value[1];
    if (g_vita_opts.persp == g_vita_opts.subpixel)
      g_vita_opts.wobble = !g_vita_opts.persp; /* the row shows what is drawn */
  }
  /* D44's diagnostic 60 fps values, no animation blending (2) and camera
   * only (3), left the menu with D148: either is INTERPOLATED now. The menu
   * writes the 1 back at its next save; nothing else reads a version for it. */
  if (g_vita_opts.interp == 2 || g_vita_opts.interp == 3) {
    vita_log("config: interp=%d (%s) is no longer offered (D148): INTERPOLATED (interp=1)",
             g_vita_opts.interp, g_vita_opts.interp == 2 ? "no animation blending" : "camera only");
    g_vita_opts.interp = 1;
  }
  /* The render thread, the XA read-ahead and the opaque path were off by
   * default until their hardware run (D63-D66); a 0 written before that
   * isn't the player's choice (D68). */
  for (i = 0; i < 3; i++)
    if (switch_line[i] && *switches[i] == 0 && version < 3) {
      *switches[i] = 1;
      g_vita_config_stale[i] = k_switch_keys[i]; /* NULL-ended: [3] stays NULL */
      vita_log("config: %s=0 without config_version=3 is from before the switch was on by "
               "default: on (D68)", k_switch_keys[i]);
    }
  /* res=2..4 (supersampled) were removed (D85): too slow on the Vita's GPU */
  if (g_vita_opts.gpu_res < 0 || g_vita_opts.gpu_res > 1) {
    vita_log("config: res=%d is no longer offered (D85): native", g_vita_opts.gpu_res);
    g_vita_opts.gpu_res = 0;
  }
}

/* The presenter's frame, the render thread and the GPU done (D120). */
static void stop_threads(const char *why) {
  unsigned long long t0 = sceKernelGetProcessTimeWide();
  int r;
  port_present_pres_join(); /* the presenter's frame first (stage 7f, D126) */
  r = vita_gpu_stop();
  int quiet = vita_gpu_meter_quiet(100000);
  vita_log("%s: render thread %s, GPU meter %s, in %u ms (D120)", why,
           r > 0 ? "stopped" : r < 0 ? "not stopped" : "none", quiet ? "quiet" : "still polling",
           (unsigned)((sceKernelGetProcessTimeWide() - t0) / 1000));
  if (r < 0)
    vita_log("%s: sceKernelWaitThreadEnd: %08x", why, (unsigned)r);
  vita_pc_flush(); /* the work counters' last window, the render thread's work in it (D165) */
}

void vita_exit(int res) {
  stop_threads("exit");
  sceKernelExitProcess(res);
  for (;;)
    sceKernelDelayThread(1000000);
}

/* D136: the menu's RESTART NOW. The memory cards' files are written whole
 * when the game asks (libmcrd.c), a save state at the main loop's top
 * (D51), and the menu runs in the game's VSync wait: none is half written. */
void vita_restart(void) {
  int r;
  stop_threads("restart");
  vita_log("restart: loading app0:eboot.bin in this app's place (D136)");
  vita_log_flush();
  r = sceAppMgrLoadExec("app0:eboot.bin", NULL, NULL);
  /* 0: the system replaces this process when it is ready (Vita3K returns
   * first); it's given 5 s before an exit */
  if (r >= 0) {
    int i;
    for (i = 0; i < 50; i++)
      sceKernelDelayThread(100000);
  }
  vita_log("restart: sceAppMgrLoadExec: %08x, and this app still runs: exiting instead (start "
           "it again)", (unsigned)r);
  sceKernelExitProcess(0); /* the threads are already stopped */
  for (;;)
    sceKernelDelayThread(1000000);
}

/* Encore's Vita backend logs through these three (enc_vita.c's enc_log):
 * here they write into this log (log.c), so there is one log, not the
 * backend's own ux0:data/spyro/log/spyro.log beside it (the PC's G14), and
 * stdout and stderr stay log.c's (vpk_log.c's open would take them). The
 * backend's lines from enc_platform_init come before the log opens (the
 * log's folder is enc_path's, #287): log.c keeps them until it does. The
 * backend still makes an empty log/ folder at its start (G14). */
int vpk_log_open(const char *path, const char *first_line) {
  (void)path;
  (void)first_line;
  return 0;
}

void vpk_log_write(const void *buf, int n) {
  vita_log("%.*s", n, (const char *)buf); /* a line ending \n, which vita_log drops */
}

int vpk_log_flush(void) {
  vita_log_flush();
  return 1;
}

/* Encore's platform interface (#251; D277 planned it here, #307), started
 * once on the main thread, with either renderer: before the boot panels
 * read the pad (panel_wait), the pad (pad.c), and the video with gpu=1
 * (video.c, gpu_gl.c's GLES mode on the render thread). The backend also
 * sets sceCtrl's wide analog mode, starts the touch panels and sceMotion,
 * and runs its power callback's thread, whose SUSPEND and RESUME the game
 * thread reads each vblank (vblank.c's events, #288). If it fails, gpu=1 can't start
 * (video.c) and gpu=0 runs with no pad, as with no controller before. */
static void enc_start(void) {
  static const EncPlatformConfig cfg = {"spyro", "Spyro Vita", 0, NULL};
  int r = enc_platform_init(&cfg);
  if (r != ENC_OK)
    vita_log("encore: the platform interface didn't start: %s", enc_error_name(r));
}

/* The data folder and its save/ (#287, #251 step 6): Encore's enc_path
 * names them, ENC_DIR_DATA and ENC_DIR_SAVE (ux0:data/spyro and
 * ux0:data/spyro/save: the backend's root is ux0:data/<game>, so the
 * folders are the ones players have used since D7). Asked once, right after
 * enc_start and before the log and config.txt, and kept: enc_path makes the
 * folders at every call, and other threads read them later (the shader
 * cache, savestate_vita.c). If the interface didn't start, the same folders
 * are named here and made by hand.
 * Gap G20: what players and the tools look for at the data folder's top
 * (config.txt, spyro.log, shots/, shader_cache/, audio.wav, pad.txt,
 * libshacccg.suprx) stays there, inside ENC_DIR_DATA, not in the backend's
 * ENC_DIR_CONFIG, ENC_DIR_LOG and ENC_DIR_CACHE (its config/, log/ and
 * cache/), which would move the files the README, config.txt's users and
 * tools/vita/hw.game (HW_LOG, HW_NAMES) name. */
static char s_dir_data[128], s_dir_save[128];

static void paths_init(void) {
  if (enc_path(ENC_DIR_DATA, "", s_dir_data, sizeof s_dir_data) != ENC_OK ||
      enc_path(ENC_DIR_SAVE, "", s_dir_save, sizeof s_dir_save) != ENC_OK) {
    snprintf(s_dir_data, sizeof s_dir_data, "%s", VITA_DATA_DIR);
    snprintf(s_dir_save, sizeof s_dir_save, "%s/save", VITA_DATA_DIR);
    sceIoMkdir(s_dir_data, 0777); /* a first start has no data folder yet (an unsafe build may start
                                   * from the installed Store copy alone, D158) */
    sceIoMkdir(s_dir_save, 0777);
    vita_log("files: no enc_path (the platform interface is down): %s and %s", s_dir_data,
             s_dir_save);
  }
}

const char *vita_data_dir(void) { return s_dir_data; }
const char *vita_save_dir(void) { return s_dir_save; }

/* A boot panel is up (bootscreen.c): wait for a press of X, O or Start, not
 * a button held since the bubble. 1: pressed; 0: `frames` vblanks went by
 * without one (frames > 0: a scripted run). The pad through Encore, as
 * pad.c reads it (#307; SDL's game controller until then). */
static int panel_wait(int frames) {
  const uint32_t buttons = ENC_BTN_SOUTH | ENC_BTN_EAST | ENC_BTN_START; /* X, O, Start */
  int held = 1, frame = 0, pressed = 0;
  for (;; frame++) {
    EncPad p;
    int down = enc_input_poll() == ENC_OK && enc_pad_read(0, &p) == ENC_OK && p.connected &&
               (p.buttons & buttons) != 0;
    pressed = down && !held;
    held = down;
    if (pressed)
      break;
    sceDisplayWaitVblankStart(); /* the buttons once a vblank, not a spinning core */
    if (frames > 0 && frame >= frames)
      break;
  }
  return pressed;
}

/* Without a disc there is nothing to run: say why on screen (bootscreen.c)
 * and in the log (psx_cd_error: no image, an .iso, a wrong disc, ...) and
 * wait for a button to quit. frames= quits after that many vblanks (Vita3K
 * tests). */
static void no_disc(void) {
  const PsxCdError *e = psx_cd_error();
  vita_log("disc: %s: %s", e->title, e->text);
  vita_boot_panel(e->title, e->text, "PRESS X TO EXIT");
  if (!panel_wait(g_vita_opts.frames))
    vita_log("frames=%d reached, exiting", g_vita_opts.frames);
  vita_exit(0);
}

/* gpu=1 was wanted and no shader compiler loaded (shader_compiler): the
 * game runs on the software rasterizer, several times slower, so say so
 * before it starts instead of only in the log (issue #152, D163). gpu=0 in
 * config.txt never comes here. A scripted run (frames=) goes on by itself
 * after 5 s. */
#define NO_SHACC_FRAMES 300
static void no_shader_compiler(void) {
  char text[512];
  snprintf(text, sizeof text,
           "The GPU renderer needs Sony's shader compiler, libshacccg.suprx, and it could not "
           "be loaded (%08X). The game will run on the software renderer, which is much "
           "slower.\n\nInstall it as the README's step 3 says. If it is already in ur0:data, "
           "this app can't read it there: copy it to %s/ as well.",
           (unsigned)s_shacc_code, vita_data_dir());
  vita_boot_panel("NO SHADER COMPILER", text, "PRESS X TO CONTINUE");
  if (!panel_wait(g_vita_opts.frames > 0 ? NO_SHACC_FRAMES : 0))
    vita_log("gpu: the shader compiler's screen left after %d vblanks (frames=)", NO_SHACC_FRAMES);
}

/* The first start with a disc image hashes WAD.WAD (D60): a few seconds. */
static void disc_progress(int percent) {
  char text[200];
  if (percent % 4)
    return;
  snprintf(text, sizeof text,
           "First start: checking that your disc image is a good dump of %s. This is "
           "done once.\n\n%d%%",
           psx_region()->serial, percent);
  vita_boot_panel("CHECKING THE DISC IMAGE", text, "");
}

static unsigned long long now_us(void) { return sceKernelGetProcessTimeWide(); }

int main(int argc, char **argv) {
  int no_shacc = 0;
  (void)argc;
  (void)argv;
  scePowerSetArmClockFrequency(444);
  scePowerSetBusClockFrequency(222);
  scePowerSetGpuClockFrequency(222);
  scePowerSetGpuXbarClockFrequency(166);

  /* the arena first, before anything else uses the heap: save states hold
   * pointers into it, so it should land at the same address every launch,
   * whatever config.txt turns on (D51); the presenter's area comes after
   * it (D125), always since D129 (60 fps and widescreen can be turned on
   * in the menu, and only the presenter draws their frames) */
  pres_draw_want();
  psx_arena_init();
  /* the one start of Encore's platform interface (#307), then the folders
   * it names (#287): before the log and config.txt, which live there. Its
   * own lines wait in log.c until the log opens (G14: one log) */
  enc_start();
  paths_init();
  snprintf(g_vita_opts.disc_dir, sizeof g_vita_opts.disc_dir, "%s", s_dir_data); /* disc= may move it */
  vita_log_open();
  vita_log("Spyro Vita (" __DATE__ " " __TIME__ ")");
  /* what the clocks above came to (docs/fps-plan.md) */
  vita_log("clocks: ARM %d MHz, bus %d, GPU %d, GPU crossbar %d", scePowerGetArmClockFrequency(),
           scePowerGetBusClockFrequency(), scePowerGetGpuClockFrequency(),
           scePowerGetGpuXbarClockFrequency());
  g_native_draw = 1; /* the Vita's default since D91; the host's stays 0 */
  g_nd_direct = 1;   /* the Vita's default since D105; the host's stays 0 */
  g_gpu_clear = 2;   /* the Vita's default since D111's Y9-Y12; the host's stays 0 */
  g_fast_render = 3; /* the default since D124 (the owner, 2026-11-09, after 7D2a/7D2b) */
  read_config();
  vita_log_start(g_vita_opts.log_sync);
  vita_pc_init(); /* the work counters (perfcount.c, D165) */
  vita_log("fast_render=%d: %s", g_fast_render,
           g_fast_render ? "hand-written renderers as readable C (D124)"
                         : "translated renderers, PsyCross's GTE_operator");
  vita_cores_probe(); /* may a thread of ours run on core 3? (D71) */
  if (g_vita_opts.bench == 1) /* the GPU options measured at 30 fps */
    g_vita_opts.interp = 0;
  if (g_vita_opts.nshots || g_vita_opts.shot_every) {
    char shots[160];
    snprintf(shots, sizeof shots, "%s/shots", s_dir_data);
    sceIoMkdir(shots, 0777);
  }

  /* gpu=1 needs vitaGL's runtime shader compiler; without it, gpu=0 */
  if (g_vita_opts.gpu && !shader_compiler()) {
    vita_log("gpu: no shader compiler (libshacccg.suprx) could be loaded: "
             "using the software renderer (gpu=0)");
    g_vita_opts.gpu = 0;
    no_shacc = 1;
  }
  g_vita_gpu = g_vita_opts.gpu != 0;
  vita_log("renderer: %s", g_vita_gpu ? "GPU (vitaGL, gpu=1)" : "software (gpu=0)");

  SDL_SetMainReady();
  /* SDL is only gpu=0's video: with gpu=1 vitaGL owns the GXM display, the
   * pad is Encore's (#284, #307), and every mixer sends its audio through
   * Encore's held-level ring to sceAudioOut (audio.c, D84, D288) */
  if (SDL_Init(g_vita_gpu ? 0 : SDL_INIT_VIDEO) != 0) {
    vita_log("SDL_Init failed: %s", SDL_GetError());
    vita_exit(1);
  }
  if (no_shacc)
    no_shader_compiler(); /* needs the pad; before the disc's own screens */
  /* the disc before the renderer: its screens (a first-start check, or why
   * the game can't start) go straight to the display (bootscreen.c, D60) */
  {
    char marker[160];
    snprintf(marker, sizeof marker, "%s/disc-verified.txt", s_dir_save);
    psx_cd_set_verify(marker, disc_progress); /* copied */
  }
  psx_cd_set_clock(now_us);
#ifdef SPYRO_UNSAFE
  /* an unsafe app (-DSPYRO_UNSAFE=ON) can read the PSP emulator's folders: with no image in the
   * data folder, the PlayStation Store's copy is looked for where it was installed (D157) */
  psx_cdimage_scan_installed(1);
  vita_log("disc: an unsafe build: with no image in %s, ux0:pspemu is searched for the digital copy "
           "(SPYRO_UNSAFE, D157)", g_vita_opts.disc_dir);
  /* and the PS1 Classics' own memory cards (SCEVMC0/1.VMP in pspemu/PSP/SAVEDATA), which the
   * card import reads when port A has no save yet (libmcrd.c, #337) */
  psx_mcrd_import_installed(1);
#endif
  {
    unsigned long long t0 = now_us();
    PsxCdIo io;
    if (psx_cd_open(g_vita_opts.disc_dir) != 0) {
      vita_log("psx_cd_open(%s) failed", g_vita_opts.disc_dir);
      no_disc();
    }
    psx_cd_io(&io); /* the check's reads, which the "cd:" lines include */
    vita_log("disc: %s, opened in %u ms (%u reads, %u KB)", psx_cd_source(),
             (unsigned)((now_us() - t0) / 1000), io.reads, io.kbytes);
  }
  /* the game's vblank rate: 50 Hz for PAL at its own timing, 5 for every 6
   * of the display's (regions plan §6.3, D138) */
  psx_clock_set_hz(psx_region_vblank_hz());
  g_psx_spu_vblank_samples = PSX_SPU_RATE / psx_region_vblank_hz();
  if (g_Region != PSX_REGION_US)
    vita_log("region: %s, %d Hz vblanks%s", psx_region()->serial, psx_region_vblank_hz(),
             g_Region == PSX_REGION_PAL ? (g_RegionTiming ? " (PAL timing)" : " (PAL 60)") : "");
  if (g_vita_opts.cd_native) {
    if (psx_cdn_start() == 0) {
      int core, priority, copy = psx_cdimage_pbp() != NULL;
      psx_cdn_where(&core, &priority); /* core 1 at 0x90, or core 2 at 0x88 for the digital copy (D158) */
      vita_watchdog_thread(WD_T_XA, (SceUID)psx_cdn_thread());
      vita_log("cd: native file reads and the XA stream on a worker on core %d, priority 0x%x "
               "(cd_native=1, D93)", core, priority);
      if (vita_cd_async(g_vita_opts.cd_async, g_vita_opts.realtime, psx_cdimage_path() != NULL, copy)) {
        psx_cd_set_read_async(1);
        vita_log("cd: a CdRead completes at the first vblank after the worker is done; the loaders "
                 "animate meanwhile (cd_async=1, D159%s)",
                 g_vita_opts.cd_async >= 0 ? "" : copy ? ": the digital copy's default" :
                                                        ": real-time disc image default, #417");
      }
    } else {
      vita_log("cd: no worker thread for cd_native=1: the sector reads as before");
    }
  }
  /* #404. 1's land is what EnvDraw leaves out of its records (env_hand.c
   * GpuBegin); 2 and 3 only sort a walk that has some */
  if (s_terrain_gpu && !(g_vita_gpu && (s_terrain_gpu == 1 ? g_native_draw == 1 && !g_nd_ab
                                                          : g_native_draw == 1 || g_native_draw == 2))) {
    vita_log("terrain_gpu=%d: off, it needs gpu=1 and %s", s_terrain_gpu,
             s_terrain_gpu == 1 ? "native_draw=1 without nd_ab" : "native_draw 1 or 2");
    s_terrain_gpu = 0;
  }
  if (s_terrain_gpu) /* before the shaders and the first list */
    vita_log("terrain_gpu=%d: %s (#355)", s_terrain_gpu,
             !psx_terrain_gpu(s_terrain_gpu) ? "not a mode: off"
             : s_terrain_gpu == 1 ? "the opaque terrain from the GPU's own buffers"
                                  : "the opaque terrain first, with a depth from its "
                                    "place in the OT walk (2) or its OT slot (3)");
  if (vita_video_init() != 0) {
    /* once vitaGL has the display, SDL's renderer can't take it */
    vita_log("video: renderer set-up failed%s", g_vita_gpu ? " (try gpu=0 in config.txt)" : "");
    vita_exit(1);
  }
  vita_parse_init(); /* after the render thread (D71) */
  vita_pres_init();  /* stage 7f (D126) */
  psx_vcache_set_lazy(s_vc_lazy);
  psx_vcache_set_lazy_logic(s_vc_lazy_logic);
  psx_vcache_set_repeat(s_vc_repeat);         /* #228, #259 */
  psx_vcache_set_fast_record(s_vc_fast_rec); /* #259 */
  psx_vcache_set_found_fast(s_found_fast);   /* #233 (D226), #274 */
  psx_vcache_set_helper(s_vc_helper);         /* #272 (D270) */
  if (s_handover && !(g_vita_gpu && g_native_draw == 1)) { /* #404 */
    vita_log("handover=%d: off, it needs gpu=1 and native_draw=1", s_handover);
    s_handover = 0;
  }
  psx_vcache_set_handover(s_handover);        /* #375 */
  { /* #386, #381: read_config has set them, else vcache.c's default (#401) */
    char line[320];
    psx_vcache_rules_line(line, sizeof line);
    vita_log("%s", line);
  }
  if (s_near_split && !(g_vita_gpu && g_vita_opts.persp && g_vita_opts.subpixel)) {
    /* #400: a corner behind the eye needs its depth (psx_vcache.h). The menu's
     * WOBBLE FIX row turns persp and subpixel on or off together, so one
     * without the other is only ever a line in config.txt, read by now. */
    vita_log("near_split=1: off, it needs gpu=1, persp=1 and subpixel=1 (#400)");
    s_near_split = 0;
  }
  psx_vcache_set_near_split(s_near_split);
  if (s_near_split)
    vita_log("near_split=1: the ground's nearest pieces go to the walk with their corners in 3D (#400)");
  if (s_handover)
    vita_log("handover=%d: Spyro's%s corners go to the walk with their records (#375, #376, #329, #380)%s", s_handover,
             s_handover > 3   ? ", the mobys', the lit mobys', the shadows', the glows' and the dragon ring's"
             : s_handover > 2 ? ", the regular and specular mobys', the shadows', the glows' and the dragon ring's"
             : s_handover > 1 ? " and the regular and specular mobys'"
                              : "", g_vc_hand_pins ? "" : "; handover_pins=0: with cracks");
  vita_log("the ground: terrain_gpu=%d, %s; the models' corners: handover=%d, %s (#404)", g_terrain_gpu,
           g_terrain_gpu != 1 ? "drawn by the CPU"
           : g_terrain_exact  ? "drawn by the GPU"
                              : "off until subpixel=1 and tex_filter=0",
           g_vc_handover,
           !g_vc_handover                              ? "looked up"
           : g_vita_opts.persp || g_vita_opts.subpixel ? "handed over"
                                                       : "off until the wobble fix is on");
  if (s_vc_helper == 1 && vita_vchelp_init() != 0) {
    s_vc_helper = 0;
    psx_vcache_set_helper(0);
  }
  vita_log("threads: parse_thread=%d pres_thread=%d pres_core=%d pres_prio=0x%x "
           "pres_demo_inline=%d vc_lazy=%d vc_lazy_logic=%d vc_repeat=%d vc_fast_rec=%d "
           "found_fast=%d vc_helper=%d: the presenter's placement, the projections' deferral, "
           "the record's form, the walk's lookup and the kept projections' helper (#195, D222, "
           "#193, D188, #259, D226, #272)",
           g_vita_opts.parse_thread, g_vita_opts.pres_thread, g_vita_opts.pres_core,
           (unsigned)g_vita_pres_prio, g_present_demo_inline, s_vc_lazy, s_vc_lazy_logic,
           s_vc_repeat, s_vc_fast_rec, s_found_fast, s_vc_helper);
  nd_init(vita_log);
  vita_log("native_draw=%d nd_fast=%d nd_ab=%d nd_direct=%d: %s", g_native_draw, g_nd_fast,
           g_nd_ab, g_nd_direct,
           !g_native_draw         ? "the renderers' primitives parsed by PsyCross's OT walk"
           : g_native_draw == 2   ? "the renderers' PS1 primitives parsed by the walk with the "
                                    "native draw lists' converter (D92)"
           : g_fast_render        ? "the hand renderers' primitives as native draw lists (D82)"
                                  : "needs fast_render=3: off");
  vita_log("gpu_clear=%d: %s", g_gpu_clear,
           g_gpu_clear >= 3   ? "the clears row by row, a target's whole clear left to its "
                                "read-back, poison in its place (audit, D111)"
           : g_gpu_clear == 2 ? "the clears row by row, a target's whole clear left to its "
                                "read-back (D111)"
           : g_gpu_clear      ? "the clears row by row (D111)"
                              : "the clears pixel by pixel");
  vita_present_init();
  vita_picture_init();
  vita_lod_time_init(); /* the 60 Hz budget's line (dd_budget=, lod_time.c) */
  vita_pad_init();
  if (g_vita_opts.pad[0] && vita_pad_load(g_vita_opts.pad) != 0)
    vita_exit(1);
  vita_audio_init();
  vita_xa_ahead_init();

#if SPYRO_ARENA_MOVED
  port_arena_symbols(vita_log);
#else
  vita_log("game memory at %p, data labels at %p (native, D106)", (void *)g_psx_arena_base,
           (void *)s1_labels);
#endif
  { /* the disc's region's folder (D132): save/ for the US disc, save/pal, save/jp */
    char dir[256];
    psx_mcrd_set_root(psx_region_path(dir, sizeof dir, s_dir_save, NULL, 1));
    vita_log("disc: Spyro the Dragon (%s), %s; saves in %s", psx_region()->area,
             psx_region()->serial, dir);
  }
  /* reads complete inside CdRead, as on the linux32 host (D17) */
  psx_cd_set_read_latency(0);
  vita_log("disc %s, frames %d", g_vita_opts.disc_dir, g_vita_opts.frames);
  port_cheats_set_log(vita_log); /* menu_game.c's cheats (D50) */
  vita_savestate_init();
  vita_watchdog_start(); /* D73 */
  spyro_main(); /* never returns */
  return 0;
}
