# Autopilot state: Spyro the Dragon (spyro-vita)

Written by the port-autopilot coordinator (vita-port-kit `playbooks/port-autopilot`) at the end of every tick and
committed on the `autopilot` branch. The JSON block is what the tools read
(`autopilot.py check autopilot/state.md`); the notes under it are for people.

```json
{
  "version": 1,
  "game": "spyro",
  "phase": 5,
  "workers": [
    {
      "issue": 404,
      "attempt": 1,
      "agent": "a2a92bd15a71edc4b",
      "branch": "feat/404-terrain-gpu-1-and-handover-4-on-by",
      "worktree": "/Users/shayvandam/Projects/spyro-vita-issue-404",
      "files": [
        "src/platform/vita/main.c",
        "src/platform/vita/gpu_gl.c",
        "src/platform/vita/terrain_gl.c",
        "src/platform/linux32/main.c",
        "src/platform/common/vcache.c",
        "src/platform/common/psx_vcache.h",
        "src/platform/common/gpu_walk.c",
        "src/game/env_hand.c",
        "tests/sweep/",
        "tests/terrain/",
        "tests/vcache/",
        "docs/vita-testing.md",
        "docs/host-build.md",
        "docs/terrain-gpu.md",
        "docs/moby-gpu.md",
        "docs/translation-log.md",
        "tests/walk/",
        "src/game/present.c",
        "src/platform/common/terrain_mesh.c",
        "src/platform/common/psx_gpu.h",
        "src/game/present.h",
        "src/platform/common/psx_terrain.h",
        "src/game/sky_clip_hand.c",
        "src/game/cyclorama_hand.c",
        "src/platform/common/psx_sky_cut.h",
        "src/platform/common/sky_cut.c",
        "tests/sky_cut/",
        "tests/pres/",
        "src/platform/vita/gpu_thread.c",
        "src/game/lod.h",
        "src/platform/linux32/CMakeLists.txt"
      ],
      "started_at": "2026-12-28T22:52+0000",
      "reported": false
    }
  ],
  "last_good": "e603aaa7036fd47a059218dd50c3b6722ec2357d",
  "hardware_runs": [
    {
      "date": "2026-11-21 12:00",
      "what": "owner OK: pulled spyro.log, spyro-prev.log, config.txt (read only); owner's play on b1a41ac, PAL, 60 HZ 2x: late/300 Artisans 19.6->1.4, Stone Hill 20.6->1.2 vs b604db4; 2x held at 1x by the 60 Hz budget (#200); shaders 10 s a boot (#201); wobble 99.8% whole in Stone Hill (#202)",
      "log": "logs/owner-20261121-1200/"
    },
    {
      "date": "2026-11-21 ~10:05",
      "what": "owner's yes ('Yes, install it'): b1a41ac (D197, vc_lazy=0 default) eboot installed, READBACK IDENTICAL (SHA-1 a9cb468c), left on the Vita",
      "log": "logs/hw-put-b1a41ac.out"
    },
    {
      "date": "2026-11-21 09:35-09:55",
      "what": "session 5 (owner's yes 'sure run them'): #198 bisect AP15a parse_thread=1 / AP15b vc_lazy=0 / AP15c vc_lazy_logic=0; only vc_lazy=0 clears the game-over lock (0 late/300), D197",
      "log": "logs/hw-ap15a..c"
    },
    {
      "date": "2026-11-21 09:03-09:30",
      "what": "session 4 (owner's yes 'vita is available for you, go'): AP11 owner60 on 63d80f4 (found whole 98.63->99.27%, busy 60->53%, 0 late), AP12 shot_hd (close walls/ground only), AP13 Toasty 30 Hz (Toasty late/300 30.7->3.5), AP14a/b owner60 on Toasty ca4450e vs 63d80f4 (opening 78->0 late/300); regression on the game-over screen at 30 Hz: 0 -> 60 late/300 (#198); 63d80f4 left on the Vita (READBACK IDENTICAL, SHA-1 f102a69c)",
      "log": "logs/hw-ap11..hw-ap14b, D192"
    },
    {
      "date": "2026-11-20 17:15-17:36",
      "what": "session 3 (owner's yes): AP8a/b owner60 b604db4 vs ca4450e (sky 1.54->1.03 ms, found whole 96.36->98.20%, 0 late both), AP9a/b shot_hd (changes only on close walls/ground), AP10 Toasty vs AP2 (presenter saturates in Toasty: late/300 1.2->30.7, #193); ca4450e left on the Vita (READBACK IDENTICAL)",
      "log": "logs/hw-ap8a..hw-ap10, D179"
    },
    {
      "date": "2026-11-20 13:49",
      "what": "owner OK: pulled spyro.log, spyro-prev.log, config.txt from the Vita (read only)",
      "log": "logs/owner-20261120-1349/"
    },
    {
      "date": "2026-11-20 13:45",
      "what": "owner asked for the current build to test by hand: autopilot b604db4 (#177 PSX WOBBLE row, #178 edge vertices) eboot installed, READBACK IDENTICAL (SHA-1 9eb4795b), left on the Vita",
      "log": "logs/hw-put-b604db4.out"
    },
    {
      "date": "2026-11-20",
      "commit": "37c3a95",
      "runs": "AP1-AP7 (tools/vita/fps-runs/README.md)",
      "result": "D172: PAL OK; wobble fix +2.6 ms game thread at 60 fps; presenter on core 1 -35%; GL shadow no time; cheaper cache below noise; vdm_ring=1024 harmless, default off"
    },
    {
      "date": "2026-11-22",
      "commit": "85a7b2c",
      "runs": "AP16a-d, AP16t (runtime/autopilot/hw-session6.sh)",
      "result": "D209: shader cache 10.3 s -> 0.14 s second boot; Stone Hill play busy 73.2 -> 71.5% but 48 KB budget holds 1x with 15-28% spare (#212); vc_lazy_logic=3 no gain; Artisans late 16.5 -> 0.5/300; attract demo ~177 late/300 inline presenter (#220)"
    },
    {
      "date": "2026-11-23",
      "commit": "687ca1d",
      "runs": "AP18a-c, AP18o, AP18t (runtime/autopilot/hw-session7b.sh)",
      "result": "D219: dd_budget=auto x1.03-1.41 vs 48 KB x1.00-1.31, held at 1x by measured time (15.2 ms of 14.5); D216-D218 cost nothing; attract demo 166 late/300, game waits 12 ms/vblank on presenter worker (#227); 60 Hz Artisans/Toasty over 14.5 ms at 1x, Artisans sky +0.5 ms, late 2.5/0.9 per 300 (#228)"
    },
    {
      "target": "vita",
      "date": "2026-11-25",
      "vpk": "runtime/autopilot/artifacts/vita/80b8450.vpk",
      "sha1": "0a83b44352b88915627b76a5dcb87573cdbcc32c",
      "commit": "80b8450",
      "runs": "ap19a, ap19b, ap19t (runtime/autopilot/hw-session8.sh)",
      "fps": {
        "artisans_late_per_300": 1.0,
        "toasty_late_per_300": 0.2,
        "attract_demo_late_per_300": 162.6
      },
      "result": "D252: wobble fixes since 687ca1d cost nothing (busy 69.0 vs 69.1%); 2x held at 1x in Artisans (15.1-16.3 ms of 14.5) -> #259; attract demo 162.6 late -> #232"
    },
    {
      "target": "vita",
      "date": "2026-11-26",
      "vpk": "runtime/autopilot/artifacts/vita/ded47d3.vpk",
      "sha1": "8dea8f5d542b1a7a14d1c0323931797e8bc28bcd",
      "commit": "ded47d3",
      "runs": "ap23a1-a4, s1, t1-t7, d1-d4, x1-x2 (runtime/autopilot/hw-session9.sh)",
      "fps": {
        "artisans_late_per_300": 0.5,
        "toasty_late_per_300": 0.15,
        "attract_demo_pictures_per_300": 218
      },
      "result": "D264: #259 gain 0.72 ms/vblank (Artisans still 1x: 15.4 of 14.5); #232 gain +24 pictures/300 in demos; #274 short path -0.4 ms walk and join, probes no gain; MAX 400 holds 60 fps"
    },
    {
      "target": "vita",
      "date": "2026-11-27",
      "vpk": "runtime/autopilot/runs/vita/issue-259-2/spyro-vita-259-2.vpk",
      "sha1": "9c6d2d0630452324e14034e04d16232ade294c9b",
      "eboot_sha1": "4adc47b71c5cc3afddac67e60ba57d8d0c18f339",
      "commit": "bb41e76",
      "issue": 259,
      "runs": "logs/hw-ap24a1..a8, t1, t2",
      "game_ms": {
        "artisans_6600_7800": {
          "1": 12.33,
          "3": 11.85,
          "5": 12.06,
          "7": 11.71
        }
      },
      "late_per_300": {
        "toasty_10800_13200": {
          "1": 8.78,
          "7": 5.89
        }
      },
      "owner_yes": "Yes, run #259"
    },
    {
      "target": "vita",
      "date": "2026-12-16",
      "vpk": "runtime/autopilot/artifacts/vita/210da0c.vpk",
      "sha1": "88f12d81536b4a8a53b9cefbb4a2747f79e03b6a",
      "eboot_sha1": "afafb8c5e8804a9f76a3be45836421fecbee7b7c",
      "commit": "210da0c",
      "runs": "hw10a1, hw10a2, hw10t, hw10k, hw10h (runtime/autopilot/hw-session10.sh, hw-session10b.sh)",
      "fps": {
        "artisans_6600_7800_pics_per_s": 59.6,
        "artisans_late_per_300": 0
      },
      "result": "D290: Artisans clamped among several 971->471, game 12.33->11.70 ms; boot/pad via Encore ok; audio 0 pushes lost, 0 dry in 18000 vblanks; Dark Hollow hedges, SELECT+START, crackle left to the owner",
      "owner_yes": "yes, run the Vita checks on develop's build"
    },
    {
      "target": "vita",
      "date": "2026-12-16",
      "vpk": "runtime/autopilot/artifacts/vita/1f9b635.vpk",
      "sha1": "870ba7e1aaa4",
      "eboot_sha1": "b8b9d6ca552c258153f8114e5e41ff41ea60cd48",
      "commit": "1f9b635",
      "runs": "put-eboot only (logs/hw-put-1f9b635/), no routes; run by the parent session local_a25042ef",
      "fps": null,
      "result": "develop 1f9b635 (1237509 + #317, tools only) installed as the Vita eboot: READBACK IDENTICAL; sce_sys unchanged; lock released",
      "owner_yes": "put the latest version on the vita (typed in the parent session, ~21:20Z)"
    },
    {
      "date": "2026-12-17",
      "issue": 323,
      "vpk": "artifacts/vita/1f9b635.vpk",
      "sha1": "870ba7e1aaa4",
      "routes": "pause-ws x4, o-toasty x4 (dd_free 1,0,0,1)",
      "logs": "logs/hw-f271*",
      "yes": "vita is free for testing if you need it",
      "result": "D302"
    },
    {
      "date": "2026-12-17",
      "issue": "320/328",
      "vpk": "artifacts/vita/16257a4.vpk",
      "eboot_sha1": "cb2c4d465f4501e1f902b1d47dda2dcd66489a24",
      "put": "READBACK IDENTICAL",
      "logs": "logs/hw-put-16257a4",
      "yes": "yes install it",
      "note": "config.txt + stats=2, original kept as config.txt.before-16257a4"
    },
    {
      "date": "2026-12-17",
      "issue": "320/328",
      "vpk": "artifacts/vita/16257a4.vpk",
      "logs": "logs/hw-owner-16257a4-1217b",
      "yes": "yes install it",
      "result": "D303: pad, audio, suspend pass; config restored"
    },
    {
      "date": "2026-12-17",
      "issue": 328,
      "vpk": "artifacts/vita/16257a4.vpk",
      "logs": "runtime/autopilot/runs/vita/hw-1217/first-start",
      "yes": "yes, you do it",
      "result": "D304: first start pass; owner files restored, listing identical"
    },
    {
      "date": "2026-12-17",
      "issue": "release",
      "vpk": "artifacts/vita/16257a4.vpk",
      "routes": "title, pause-ws, o-toasty (REALTIME=1, owner settings)",
      "logs": "logs/hw-rel1217-*",
      "yes": "then you will do a hardware test and get a pr into main",
      "result": "D305: all rc 0, no hangs"
    },
    {
      "date": "2026-12-19/20",
      "issue": 272,
      "vpk": "runtime/autopilot/runs/vita/issue-272-2/hw/spyro-vita-272-2.vpk (80d5b8e796bf)",
      "routes": "Artisans pause-ws.pad (ap20-art, virtual vblanks, DD MAX) x12; o-toasty REALTIME x4",
      "logs": "logs/hw-vh272b1..b12, logs/hw-vh272t1..t4",
      "yes": "Yes, run the A/B (2026-12-20, resume of b5-t4; b1-b4 on 12-19 under the earlier yes)",
      "result": "game+ot ms per vblank 6,600-9,000: mode 0 9.70 (6 runs, 9.69-9.70), mode 1 helper 10.23 (3 runs), mode 2 keep-all 12.45 (3 runs); Toasty late vblanks: mode 0 1487/1474, mode 2 2127, mode 1 1666. The helper loses: #272 not adopted."
    },
    {
      "date": "2026-12-20",
      "issue": "install",
      "vpk": "build/vita/spyro-vita.vpk from develop aeb666f (VPK SHA-1 cac2ac8d, eboot ee6917ac)",
      "routes": "none: --put-eboot only",
      "logs": "runtime/autopilot/runs/vita/install-aeb666f/put.log",
      "yes": "stop loop and put the most up to date port on vita",
      "result": "eboot installed to ux0:app/SPYV00001, read back identical"
    },
    {
      "date": "2026-12-23",
      "target": "vita",
      "issue": "355, 354, 259",
      "vpk": "355-2 (9afc42f8), 57c8c6d9 (ead188b1), 354-2 (ba56cd0c), ab225 base (bc6dcbac) and fix (ab10aa9c)",
      "routes": "Artisans, Stone Hill, Toasty",
      "logs": "logs/hw-vh355*, hw-vh354*, hw-vh259*; runs/vita/hw-1223/session.log",
      "yes": "Test on vita 192.168.2.20",
      "result": "D332: depth order passes (GPU -0.27 ms), fill rule +0.5 ms a vblank (#368), #225 no gain; the installed eboot ee6917ac put back"
    }
  ],
  "perf_candidates": [
    {
      "title": "Presenter thread with the vertex cache on",
      "expected": "in-between frame's cache work off the game thread at 60 fps",
      "issue": 162
    },
    {
      "title": "Hardware cost of the wobble fix at 60 fps after #158",
      "expected": "owner-approved run: fps-runs t1-subpixel-60 style, Toasty, persp=1 subpixel=1 interp on",
      "issue": 0
    },
    {
      "title": "Hardware check of vdm_ring=1024 (D166) before making it the default",
      "expected": "no fps or picture change, +896 KB RAM; owner-approved run only",
      "issue": 0
    },
    {
      "title": "Hardware A/B for #162 (presenter on core 1 with the cache on)",
      "expected": "about half of D89's ~4.5 ms/vblank cache work leaves the game thread; s7f3-toasty60-pres + o-toasty + persp=1 subpixel=1, A this path vs B pres_thread=0",
      "issue": 162
    },
    {
      "title": "Hardware run for #159 (cheaper vertex cache)",
      "expected": "less game- and presenter-thread time with persp+subpixel at 60 fps; D167's form on the merged VPK vs 8dab625",
      "issue": 159
    },
    {
      "title": "Hardware run for #169 (redundant GL state skipped)",
      "expected": "less render-thread time per picture; pause-ws and wobble60, merged VPK vs autopilot-bbc36b1.vpk",
      "issue": 169
    },
    {
      "title": "Smaller expanded vertex when persp/subpixel are on without tex_filter (drop the UV box)",
      "expected": "wobble60 vbo.bytes 274 KB -> ~219 KB a frame (~16 -> ~13 MB/s at 60 fps): too small to matter on the Vita's bandwidth; not filed",
      "issue": 0
    },
    {
      "title": "Fewer program switches (wobble60 95/frame, all real after #169's dedup)",
      "expected": "needs draw reordering, which changes blending order: not byte-identical; not filed",
      "issue": 0
    },
    {
      "title": "README known issues: the wobble options' cost at 60 fps (after the hardware session)",
      "expected": "one line once AP1-AP3 are measured; the README already lists both options and their defaults",
      "issue": 0
    },
    {
      "title": "Hardware: start-up shader compile time and the 30/60 fps cost with PSX WOBBLE off (the fix) as the default",
      "expected": "owner-approved run after #177-#180 merge: AP1/AP2-style Toasty pair plus a cold start",
      "issue": 177
    },
    {
      "title": "Hardware: #181 owner60 at dd200 for the owner's 'changing' (ambiguous keys resolved, grid x16 depths)",
      "expected": "owner-approved: fewer perspective/affine flips; vcache clamps found whole ~98%",
      "issue": 181
    },
    {
      "title": "Hardware: #187 OT walk overlap (owner60/AP8 at 60 HZ, plus a heavy Artisans window at 1x)",
      "expected": "owner-approved: 'waited for the walk' ~0, game thread ~12 ms a tick in heavy windows, ~300 pictures/300",
      "issue": 187
    },
    {
      "title": "Hardware: #189/#181 pictures and cost (shot_hd at owner60 holds; vc.probe/lines +3-5%) on the owner's settings",
      "expected": "owner-approved: shadows/glows/portal edge drawn exactly; found whole ~99.6%",
      "issue": 189
    },
    {
      "title": "Hardware: AP10 rerun (Toasty 30 Hz + in-between) after #193 and #195",
      "expected": "owner-approved: pres busy down, passed-by ~0, Toasty late/300 back toward AP2's ~1",
      "issue": 193
    },
    {
      "title": "Hardware: #179 logic-frame deferral at 60 HZ (owner60-like heavy Artisans: game thread vs walk balance)",
      "expected": "owner-approved: logic draw ~2 ms a tick lower in heavy windows; walk takes it while idle",
      "issue": 179
    },
    {
      "issue": 203,
      "what": "hardware: 30 Hz still holds where 2x now draws more (title flyby, attract demos); if not, give 30 Hz a budget (D201)"
    },
    {
      "issue": 201,
      "what": "hardware: second boot reads 17 shader-cache hits; black-screen time (D200)"
    },
    {
      "issue": 204,
      "what": "hardware A/B: vc_lazy_logic=1 vs 3 in the owner 60 HZ Stone Hill and Artisans windows; if 3 wins make it the default (D206)"
    },
    {
      "title": "Hardware A/B for #212 (dd_budget=auto vs 48 KB) on owner60/stone60-style 60 Hz 2x",
      "expected": "2x holds at 60 Hz where the frame has room, no FPS loss; owner-approved run only",
      "issue": 212
    },
    {
      "title": "Hardware A/B for #271 (dd_free=1 vs 0): MAX grows over the 60 Hz budget where a draw writes no more than 1x",
      "expected": "no more late vblanks per 300 with dd_free=1 in Artisans and Toasty, at x2.00 where 1x was held",
      "issue": 271,
      "needs": "hardware",
      "status": "gain",
      "target": "vita",
      "ab": "owner60 and o-toasty pads in real time, MAX 400, dd_budget=auto; dd_free=1,0,0,1; late vblanks per 300 and the lod lines; needs #295 (the key) merged first; script runs/vita/issue-271-1/hw/hw-session-271.sh",
      "result": "D302 (2026-12-17): draws farther at the same late count; dd_free=1 stays the default"
    },
    {
      "title": "#259 vc_fast_rec lean/ahead record modes (D278)",
      "expected": "3, 5 or 7 takes ~0.9 ms off the Artisans game thread at 2x",
      "issue": 259,
      "needs": "hardware",
      "status": "gain",
      "target": "vita",
      "ab": "runs/vita/issue-259-2/hw/hw-session-259-2.sh: Artisans owner60 virtual vblanks vc_fast_rec 1,7,3,5,7,1,5,3 at MAX 400; Toasty real time 1 then 7; win = game ms below mode 1 by more than the two mode-1 runs spread",
      "result": "2026-11-27 hw (logs/hw-ap24*, runs/vita/issue-259-2/hw/RESULTS.md): Artisans 6600-7800 game ms mode 1 12.33/12.33, 3 11.85 (-0.48), 5 12.06 (-0.28), 7 11.71 (-0.62; heaviest window -0.79); spread 0.00. Toasty real time 1 vs 7: late per 300 8.78 vs 5.89, lod x1.00 vs x1.5 in 12000-12600 (one run each). Short of the 0.9 ms for 2x; default change is the owner's call."
    },
    {
      "title": "Hardware check of #285 (held-level ring for every mixer)",
      "expected": "no silent grains, no pushes that did not fit, no dry counts outside loads over minutes of play; mixer=3 and mixer=1",
      "issue": 315,
      "needs": "hardware",
      "status": "no-gain",
      "target": "vita",
      "ab": "minutes of play without loads, read the audio N: lines; owner listens for crackle",
      "result": "D303 (2026-12-17): owner: sound was fine; dry 6, cut 7 in 2.8 min"
    },
    {
      "title": "Hardware A/B for #272 (core-2 vertex-cache helper, D311)",
      "expected": "Artisans game ms lower with vc_helper=1 or 2 than 0 by more than the mode-0 runs spread; Toasty late vblanks per 300 no worse",
      "issue": 272,
      "needs": "hardware",
      "status": "no-gain",
      "target": "vita",
      "ab": "runs/vita/issue-272-2/hw/hw-session-272-2.sh: Artisans owner60 virtual vblanks MAX 400, vc_helper 0/2 x3 then 1/0 x3; Toasty real time 0,2,0,1; ~1h30; VPK runs/vita/issue-272-2/hw/spyro-vita-272-2.vpk (80d5b8e7)",
      "result": "D321 (2026-12-20): the helper makes the game thread slower; vc_helper stays 0"
    },
    {
      "title": "Hardware check for #288 (sleep and wake through enc_event_poll, D312)",
      "expected": "one suspend and one resume line per sleep, no hang or event-queue-full line, the window holding the sleep ~5,000 ms and 59.9 vblanks/s, sound plays on after the wake",
      "issue": 288,
      "needs": "hardware",
      "status": "queued",
      "target": "vita",
      "ab": "runs/vita/issue-288-1/hw-suspend-288.sh run, owner sleeps the Vita ~30 s once play starts, then hw-suspend-288.sh check; VPK runs/vita/issue-288-1/branch.vpk"
    },
    {
      "title": "Hardware A/B of #225 (D322: the walk decides without dividing), for #259",
      "expected": "Artisans game + OT ms per vblank lower with the fix by more than either side spread; Toasty late vblanks no worse",
      "issue": 259,
      "needs": "hardware",
      "status": "no-gain",
      "target": "vita",
      "ab": "runs/vita/issue-259-2/hw-session-259-2.sh (SHA-1 9622a736): base 3cbbb8a (VPK bc6dcbac) vs fix d561282 (VPK ab10aa9c), Artisans x3 each, Toasty x2 each, ~50 min; read with read-259-2.py. D322 is merged and has no switch: its speed is measured in Vita3K counters only",
      "result": "2026-12-23 hw (D332): Artisans 9.74 to 9.79 ms a vblank (+0.05, spread 0.00), Toasty late no better; revert to weigh on #259 after #358"
    },
    {
      "title": "Hardware A/B of #355 (D328: terrain ordered by depth, terrain_gpu 0, 2, 3)",
      "expected": "GPU ms a picture up by at most 1.0 (drop above 2.0), captures of mode 2 the same as mode 0",
      "issue": 355,
      "needs": "hardware",
      "status": "gain",
      "target": "vita",
      "ab": "runs/vita/issue-355-1/hw-session-355-2.sh (SHA-1 cdcfd878), VPK spyro-vita-355-2.vpk (9afc42f8), Artisans and Toasty, ~60 min; read with read-355-1.py; not the .broken files",
      "result": "2026-12-23 hw (D332): GPU 6.88 to 6.60 ms a picture in Artisans, 6.37 to 6.09 in Toasty; passes; no default changed"
    },
    {
      "title": "Hardware check of #367 (indexed draws on the SGX)",
      "expected": "PASS for every case but t-6-rebase (should FAIL); time a frame for 1 and 6 indexed draws against 114 ranges",
      "issue": 367,
      "needs": "hardware",
      "status": "queued",
      "target": "vita",
      "ab": "runs/vita/issue-367-1/hw-session-367-1.sh (SHA-1 163ecda5), VPK drawpath-367-1.vpk (b363fba1), ~3 min; installs a second app SPYT00367, delete it afterwards; the program's readback has never been seen working"
    },
    {
      "title": "Hardware A/B of #354 (the fill rule)",
      "expected": "cost of building the marks in the 48 draws after a load, cost of the extra low-poly faces, and the scale dd_budget=auto holds",
      "issue": 354,
      "needs": "hardware",
      "status": "no-gain",
      "target": "vita",
      "ab": "runs/vita/issue-354-2/hw-session-354-2.sh (SHA-1 7d571adb), ~40 min; base-57c8c6d9.vpk (ead188b1) against spyro-vita-354-2.vpk (ba56cd0c)",
      "result": "2026-12-23 hw (D332): env +0.5 ms a vblank in Artisans at 4x, +1.4 ms a draw on the title; the rule stays, #368 makes it cheaper"
    },
    {
      "title": "Hardware A/B of #357 (D331: terrain_gpu=1, the far and middle land from GPU buffers)",
      "expected": "game thread plus walk at least 2.0 ms a vblank less, GPU worst window at most 11 ms, no more late vblanks (drop under 1.0 ms or GPU over 13 ms)",
      "issue": 357,
      "needs": "hardware",
      "status": "dropped",
      "target": "vita",
      "ab": "runs/vita/issue-357-1/hw-session-357-1.sh (SHA-1 624b8a1f), VPK spyro-vita-357-1.vpk (9241a511), 19 runs, ~80 min; read run c1 (terrain_check=1) first, then read-357-1.py",
      "result": "not run: replaced by #359's A/B, which has its code in (D335)"
    },
    {
      "title": "Hardware A/B of #358 (D333: terrain_gpu=1 with moving terrain and in-between frames)",
      "expected": "moving terrain whole on the SGX (the 3-swap rule); presenter core time down; no more late vblanks. After the A/B of #357",
      "issue": 358,
      "needs": "hardware",
      "status": "dropped",
      "target": "vita",
      "ab": "runs/vita/issue-358-1/hw-session-358-1.sh (SHA-1 764019ce), VPK spyro-vita-358-1.vpk (6d8ccea5), 21 runs, ~80 min; read-358-1.py",
      "result": "not run: replaced by #359's A/B, which has its code in (D335)"
    },
    {
      "title": "Hardware A/B of #368 (D334: the fill rule transforms only its marked faces)",
      "expected": "the environment time #354 added (about 0.5 ms a vblank past 1x) mostly gone",
      "issue": 368,
      "needs": "hardware",
      "status": "queued",
      "target": "vita",
      "ab": "runs/vita/issue-368-1/hw-session-368-1.sh (SHA-1 a1901e22), three VPKs, 18 runs, ~60 min; read-368.py"
    },
    {
      "title": "Hardware A/B of #359 (D335: terrain_gpu=1 with steps 3 to 5, all opaque terrain on the GPU)",
      "expected": "game thread plus walk at least 2.0 ms a vblank less, GPU worst window at most 11 ms, no more late vblanks (drop under 1.0 ms or GPU over 13 ms); faces through the camera drawn right on the SGX",
      "issue": 359,
      "needs": "hardware",
      "status": "queued",
      "target": "vita",
      "ab": "runs/vita/issue-359-1/hw-session-359-1.sh (SHA-1 7f8fb150), VPKs spyro-vita-359-1.vpk (215897f5) and -wclamp-off (5e035a5a), 19 runs, ~75 min; pictures first, then read-359-1.py. Replaces the A/Bs of #357 and #358"
    },
    {
      "title": "Hardware A/B of #360 (D336: the GPU terrain with its own draw distance)",
      "expected": "GPU ms per 1,000 vertices, which sets LOD_GPU_VERTS; late vblanks level with the longer distance; whether 30 Hz logic may pass 2x. After the A/B of #359",
      "issue": 360,
      "needs": "hardware",
      "status": "queued",
      "target": "vita",
      "ab": "runs/vita/issue-360-1/hw-session-360-1.sh (SHA-1 0f314d2d), VPKs spyro-vita-360-1.vpk (9d09ed5b) and -tied (117df8c8), 18 runs, ~80 min; read-360-1.py"
    },
    {
      "title": "Hardware A/B of the hand-over (D342, D341, D340, D339: handover 0, 3, 4)",
      "expected": "handover=4: the mobys', Spyro's and shadows' lines and the walk together clearly lower than with 0, and no worse than with 3; no more late vblanks. If it doesn't pay, #329's session (0, 2, 3) and #376's (1, and 2 without pins) say why",
      "issue": 380,
      "needs": "hardware",
      "status": "queued",
      "target": "vita",
      "ab": "runs/vita/issue-382-1/hw-session-382-1.sh (SHA-1 948835bc), VPK spyro-vita-382-1.vpk (6c2a9340, b763ce5b with #378, #379 and #382), 15 runs, ~70 min; read-382-1.py; replaces hw-session-347-1.sh (its VPK has the balloon slit), #329's and #376's, all kept"
    }
  ],
  "owner_decisions": [
    "2026-11-26: owner answered the open decisions before the next loop: #271 MAX is at least 1x and draws farther wherever it can, so grow where the extra distance costs nothing even when 1x is over budget (default on as MAX's behaviour, off switch dd_free=0, hardware A/B for the owner's yes); #272 yes, design issue first (claim protocol + host race test) then implement; #251 yes, in this loop, one area per PR in the PC's order; #175 option 2 (re-check the execute bit in the tools that run binaries). Loop to run all remaining issues; #264, #276, #279-#281 go to their own sessions.",
    "2026-11-22: owner asked to fix the known wobble-fix and draw-distance issues and loop until fully fixed; filed #211-#219 (phase-8). Done = missed (non-exempt) wobble vertices at 0 on host routes S/P/Pf, 2x holding at 60 Hz on the owner's settings on hardware.",
    "2026-11-21 07:05: round 9 ended (all phase-8 issues merged, D175-D197 (with D194, D195, D196)). owner60 vs base-3ba4fd2: vc.misses -97.8%, gl.draws -6.0%, vc.proj -7.2%, vc.lines +13.5% -> no gain by rule (rounds_without_gain 1). Round 10 opened; its investigation needs hardware numbers (FPS only from hardware), so the loop pauses for the owner's yes on a hardware session.",
    "2026-11-21 02:45: coordinator: #196 rescoped to this repo (vc_lazy_logic= key, docs). Raising the vendored kit's VPK_PC_MAX would need a change in ../vita-port-kit and a re-vendor (VENDORED: change the kit, re-vendor); left for the owner.",
    "2026-11-20 16:55: owner said yes to the Vita runs, then 'actually ask me again when you have the builds ready'. Session 3 (runtime/autopilot/hw-session3.sh: AP8a/b owner60 on hardware b604db4 vs ca4450e, AP9a/b shot_hd pictures, AP10 Toasty vs hw-ap2, then put-eboot ca4450e) is prepared and NOT run; ask again before running.",
    "2026-11-20 15:40: coordinator: two workers (#181, #186; no shared files) now that other sessions' containers are down to one restarting salsaas container. Baseline 5cdfccb running.",
    "2026-11-20 14:20: coordinator: #183 dispatched before #181 (pick gave #181; both p0 and share vcache.c, #183's no-entry is the larger share of the owner's stretching). Baseline re-run at 474d375 (after #177, #178, #180) into runs/base-474d375.",
    "2026-11-20 13:55: owner (b604db4 on hardware, PAL 60 HZ 16:9 dd200, PSX WOBBLE OFF): still sees textures stretching and changing; eliminate it completely. Log logs/owner-20261120-1349: 90.6-96% of polygons found whole in play, no entry 12-38k and ambiguous up to 24k per 300 vblanks. #181 and #183 raised to p0 (next after #180, before #179), evidence and stronger Done-when on both issues.",
    "2026-11-20 13:50: owner: push everything as you go. Push autopilot (PR #176) after every merge and state tick; still never push main, workers still never push.",
    {
      "issue": 0,
      "question": "Where does the autopilot start on spyro-vita?",
      "default_taken": "phase 8 (owner, 2026-11-19: the port is basically done, look for optimisations; wobble removal as a menu option)",
      "switch": "state.phase"
    },
    {
      "issue": 175,
      "question": "colima's sshfs mount loses execute bits after the link: keep the launcher, re-check in the run tools, build/ on a Docker volume, or colima virtiofs?",
      "default_taken": "owner 2026-11-26: option 2 (re-check in the tools that run binaries)",
      "switch": "none"
    },
    {
      "issue": 0,
      "question": "Hardware session for the six pending measurements (configs AP1-AP6b in tools/vita/fps-runs, #170)",
      "default_taken": "done 2026-11-20 on the owner's yes (D172); results in hardware_runs",
      "switch": "none"
    },
    {
      "issue": 0,
      "question": "Restart after D172 (2026-11-20)",
      "default_taken": "owner: one PSX WOBBLE row, no wobble by default (#177); no wobble at all and no FPS drop (#178, #179, #181); fix draw distance 2x (#180); start the loop again",
      "switch": "state.phase"
    },
    {
      "issue": 208,
      "question": "at 2x, pass-2 (far) mobys skip the vertex cache to save 2-3 ms?",
      "default": "keep the wobble fix on far mobys (no change)",
      "status": "open"
    },
    {
      "issue": 260,
      "question": "Draw distance option after D252 (2x held at 1x in heavy scenes)",
      "default_taken": "owner 2026-11-25: keep it; the row is DRAW DISTANCE with NORMAL / MAX (ADAPTIVE)",
      "switch": "draw_distance="
    },
    {
      "issue": 261,
      "question": "Should MAX (ADAPTIVE) draw past 2x?",
      "default_taken": "owner 2026-11-25: yes, up to the most it can measure and keep 60 fps stable; after #260",
      "switch": "draw_distance="
    },
    {
      "at": "2026-11-26T07:10:00Z",
      "issue": 271,
      "question": "let MAX grow where extra distance writes no more than 1x when 1x is over budget",
      "pick": "yes, behind dd_free, default off until a hardware A/B",
      "status": "open"
    },
    {
      "at": "2026-11-26T07:10:00Z",
      "issue": 272,
      "question": "work out kept vcache projections on core 2 (large restructure)",
      "pick": "after #259 hardware A/B",
      "status": "open"
    },
    "2026-11-26: #251 split into step 1 (#251) and #283-#288 (one area per PR, chained); #272 design split out as #282 (#272 depends on it). #264, #276, #279, #280, #281 run in their own sessions (pc-menu-279, pc-load-280, offset-vc-281, ps4-image-264, encore-zsh-276): left without a phase label so pick never takes them.",
    "2026-11-27 08:40: owner: wait for the remaining work (#283 gate, #259 attempt 2) to finish, dispatch nothing new, then stop the loop, run the retro (Encore draft PR) and open the release PR to main.",
    {
      "question": "#309 Vita analog sticks: SDL curve or Encore linear",
      "default_taken": "SDL2 2.32 curve kept in pad.c (#284)",
      "switch": "none (today's behaviour)",
      "issue": 309
    },
    {
      "issue": 315,
      "date": "2026-12-16",
      "decision": "no crackling on hardware (D290's session build)",
      "owner_words": "sound is fine, no crackling",
      "switch": null
    },
    {
      "issue": 308,
      "date": "2026-12-16",
      "decision": "Encore side in its own session (PR to ShayVD/encore main); spyro-vita side here after it merges",
      "owner_words": "make changes to encore side in a new session for 308 and 313 if you need",
      "switch": null
    },
    {
      "issue": 313,
      "date": "2026-12-16",
      "decision": "as #308",
      "owner_words": "make changes to encore side in a new session for 308 and 313 if you need",
      "switch": null
    },
    "2026-12-22: owner: continue autopilot to fully implement the OpenPete solutions. Order: #335, #336, #340 (design, then trial, then the rest if it works), #352 (audit of older OpenPete fixes) and what it files; #329/#347/#348/#351 wait for the verdict of #340. #259 is held (outside this scope, needs a hardware yes).",
    "2026-12-22: owner (relayed by the session that started this one): vita is not available for a while, continue without it. Until the owner says it is back: nothing touches the Vita (no run, FTP, check or ping), no job waits to start a run. Hardware A/Bs are queued with build, script and SHA-1; the issue says what is unmeasured; no speed gain is recorded as proven and no speed option goes on by default without a hardware run. Once it is back, each run needs the owner yes in the coordinator session."
  ],
  "attempts": {
    "161": 1,
    "261": 1,
    "266": 1,
    "243": 1,
    "267": 1,
    "262": 1,
    "268": 1,
    "269": 1,
    "259": 1,
    "270": 1,
    "244": 1,
    "232": 1,
    "274": 1,
    "272": 2
  },
  "blocked": [],
  "issues_filed": {
    "date": "2026-11-20",
    "phase": 9,
    "count": 6
  },
  "round": {
    "n": 13,
    "target": "vita",
    "base_run_dir": "/Users/shayvandam/Projects/spyro-vita/runtime/autopilot/runs/vita/base-20d3514",
    "base_commit": "20d3514589db959121604783a5876ea91f152ad9",
    "started_at": "2026-11-26T22:46:15Z",
    "filed": 7,
    "investigated": true
  },
  "rounds_without_gain": 0,
  "hardware_pending": null,
  "job": null,
  "batch": null,
  "lanes": [
    5
  ],
  "targets": {
    "vita": {
      "phase": 8,
      "lanes": [
        8
      ],
      "baselines": {
        "run_dir": "/Users/shayvandam/Projects/spyro-vita/runtime/autopilot/runs/vita/base-e603aaa",
        "commit": "e603aaa7036fd47a059218dd50c3b6722ec2357d"
      }
    }
  },
  "published": [
    {
      "branch": "release/encore-resume-d244",
      "commit": "7b6e66da036fe5639009c4a0b6f6b318387d9262",
      "pr": 248,
      "merged_at": "2026-11-24T14:17:12Z"
    },
    {
      "branch": "release/phase8-portal-sky-d248",
      "commit": "bf43540d16729645fa3752161bca6c62276f0cb3",
      "pr": 258,
      "merged_at": "2026-11-25T09:43:35Z"
    },
    {
      "branch": "release/phase8-wobble-draw-distance-d264",
      "commit": "31a47eb",
      "pr": 275,
      "merged_at": "2026-11-26T10:51:04Z"
    },
    {
      "branch": "release/phase8-round13-encore-d278",
      "commit": "af1b951ebd3dcc8c36153f3386ec406daa285141",
      "pr": 298,
      "merged_at": "2026-11-27T10:20:51Z"
    },
    {
      "pr": 300,
      "branch": "release/phase8-d281-vc-fast-rec-7",
      "head": "a6cf0ac3452fc638bfe1225b2dbef04c0cfd7a7d",
      "opened": "2026-11-27",
      "merged_at": "2026-11-27T15:59:16Z"
    },
    {
      "branch": "release/phase8-balloon-fix-d283",
      "commit": "5ffb8bac28ebf23bf0b1b71cfe4d7c5c69cafc35",
      "pr": 305,
      "merged_at": "2026-12-14T17:25:21Z"
    },
    {
      "branch": "release/phase8-encore-platform-d305",
      "commit": "35de08ccebd5c5aa66e2b0fc3b531e1e9a720336",
      "pr": 332,
      "merged_at": "2026-12-17T16:39:14Z"
    }
  ]
}
```

Fields: `workers[]` = {issue, branch, worktree, pids, started_at, last_commit_at, files, agent, reported} (`agent` is
the coordinator's Agent id for the worker; `reported` is true once it has reported and waits for its gate);
`baselines` = the Vita3K run folder (an absolute path) and commit the gate compares against; `hardware_runs[]` =
{date, commit, vpk, sha1, fps: {scene: n}}; `perf_candidates[]` = {title, expected, issue}; `owner_decisions[]` =
{issue, question, default_taken, switch}; `attempts` = {"issue number": tries}; `blocked` = the issue numbers the
coordinator labelled `blocked` (a number whose label is gone was unblocked by the owner); `round` = {n, base_run_dir,
base_commit, started_at, filed, investigated}: the current round in phases 8-9, measured against `base_run_dir`;
`hardware_pending` = {since, commit, step} while a hardware checkpoint pauses dispatch, else null; `job` = {kind,
issue, step, pid, out, started_at} while a coordinator job runs in the background, else null; `batch` = {n, branch,
base, issues, merges, step} while `build_mode` is `batched` and gated branches wait for one shared build, else null. Times (`started_at`,
`last_commit_at`) are ISO 8601; with no offset they are UTC.

`issues_filed` = {date, phase, count}: how many issues were filed on that **UTC** date (YYYY-MM-DD) in that
phase. The limit (`max_issues_per_day`, 20) applies per phase per day; a stale date or another phase leaves the
full limit.

Tool exit codes (`autopilot.py`): 0 ok, 1 check errors, 2 usage, 3 unreadable input; for `stop-check`, 10 =
continue.

## Notes

(The coordinator's short log: one line per tick that changed something.)
- 2026-11-19 phase 8: autopilot started at phase 8 on the owner's word (optimisations; PS1 wobble removal as a menu option). Disc: runtime/disc links to the gitignored disc/image (CLAUDE.md keeps it there).
- 2026-11-19 phase 8: filed #158 (wobble fix missing on the presenter's frames), #159 (vertex cache cost), #160 (perfcount counters); worker on #158; baseline build and routes running. Vita3K: none yet.
- 11:53Z phase 8: baseline build failed on setup (main checkout's build/vita has a non-Docker CMake cache); rerun into build/vita-ap. Vita3K: none yet.
- 12:36Z phase 8: the vitasdk/vitasdk image is amd64 (emulated on this arm64 Mac: 76/505 in 42 min); build command switched to the native VitaSDK (docs/vita-testing.md), baseline restarted into build/ap-native. The stopped Docker build's container (elegant_shaw) is left to finish: docker stop was refused by the permission check. Vita3K: none yet.
- 13:03Z phase 8: baseline f7aeb43 (native build): title pass, pause-ws pass, pause-ws-wobble crashed in Vita3K at vblank ~6300 (host EXC_BAD_ACCESS; game log clean, vcache 99% found); flakiness rerun into pause-ws-wobble-r2. Docker container elegant_shaw stopped on the owner's yes. Vita3K: 1 crash pending check.
- 13:05Z phase 8: pause-ws-wobble crashed again on the baseline VPK (r2, ~7800): filed #161; it is autopilot's, not a branch's. Baseline base-f7aeb43 set (title, pause-ws pass); last_good stays empty until the wobble route passes. Round 1 started. Vita3K: 2 crashes (wobble route, same VPK).
- 14:12Z phase 8: #158 reported done (report runtime/autopilot/reports/158-1.md): presenter frames 0% -> logic's share found; on Vita3K at 60 fps both kinds had been 100% side_lost since D125. Gate running (runs/gate-158-1). Vita3K (worker's): pause-ws 1 crash, pause-ws-wobble 2 crashes (#161).
- 14:22Z phase 8: merged #158 (0525e1f; gate all routes pass, shots identical). Added route wobble60 (60 fps with persp+subpixel); baseline base-0525e1f = the gate's runs + wobble60 (running). Filed #162 (presenter thread with the cache on), #163 (ctest exec bits). Vita3K: 2 crashes in the gate (pause-ws, pause-ws-wobble first tries; reruns passed).
- 14:25Z phase 8: baseline base-0525e1f set (gate-158-1's runs + wobble60, which crashed in Vita3K both tries: the 73-picture run kept as the baseline). last_good = 0525e1f: every route reached its stop line or crashed only with #161's Vita3K signature on the same VPK. Vita3K: 2 crashes (wobble60).
- 15:35Z phase 8: #160 worker flagged 'Interfere With Workloads' by the harness; checked its commands: no kills, no docker stops, Vita3K config untouched, only its own build/ copies and Vita3K runs. Found another project's autopilot (atv2-vita) running Vita3K concurrently (lock is per game): lead added to #161; worker told to stop measuring crash rates and commit. Vita3K: none of ours new.
- 15:49Z phase 8: #160 reported (reports/160-1.md); wobble60 was non-deterministic (interp_budget=1 skips by measured time): route now interp_budget=0, re-baselining it on 0525e1f's VPK, then gating #160 (one job). .gitignore runtime/ anchored to /runtime/ (it hid the kit's vita/runtime/). Filed #164 (gems pad untracked). Vita3K (worker's): 4 crashes, 1 overlapped atv2-vita's Vita3K.
- 15:58Z phase 8: wobble60 re-baselined with interp_budget=0 on 0525e1f: deterministic (runs b and d 91/91 same; base-0525e1f/wobble60 = run b). #160 gate: merge and build pass; route step rerun (coordinator script bug: run folder missing, every route exit 1 before Vita3K started; not the branch's). Vita3K: 2 crashes (wobble60 baseline tries a and c).
- 16:10Z phase 8: merged #160 (cfe0d45; gate: title/pause-ws/pause-ws-wobble pass, identical pictures; wobble60 crashed 3/3 with #161's signature at the baseline's own crash points, pictures identical up to them, another project's Vita3K overlapping: autopilot's, not the branch's). Baseline base-cfe0d45 with counters: gate runs + wobble60 (running). Vita3K: 3 crashes (wobble60).
- phase 8: workers on #161 (Vita3K crash, with the concurrent-Vita3K confound to separate) and #163 (ctest exec bits).
- 16:17Z phase 8: baseline base-cfe0d45: title/pause-ws/pause-ws-wobble from gate-160-1 (with counters); wobble60 crashed 4/4 on cfe0d45's VPK (0/7 with the gate's), against 2/4 on 0525e1f: suspected regression from #160, not proven (atv2-vita's Vita3K overlapped both sets). wobble60's picture baseline stays 0525e1f's complete run; no wobble60 counters baseline yet. last_good stays 0525e1f; the A/B handed to #161's worker before any bisect/revert. Vita3K: 4 crashes (wobble60).
- 18:01Z phase 8: #161 interim D166 (0ec1ba6): the crash is on Vita3K's render thread running corrupted renderer::Commands (host fault; Vita3K keeps them in the guest's VDM ring); every setting crashes; crashes also with no other Vita3K running; 0525e1f vs cfe0d45 3/9 vs 0/12 overall but 1/5 vs 0/5 interleaved and a clean cfe0d45-code build 1/5: #160 not shown to raise the rate. A diagnostic build passed 4/5 (layout or timing?). Suspected-regression note on #160 stands down for now.
- 18:04Z phase 8: #161 attempt 1 incomplete (reports/161-1.md): the crash is Vita3K's render thread running corrupted commands; no guest write found; every setting crashes, solo too; #160 cleared; a read-only diagnostic build passed 4/5 (unexplained). Attempt counted, branch auto/161-1 kept for attempt 2. Gate policy meanwhile: a route ending in exit 2 with this signature is Vita3K's; compare pictures up to the crash and run autopilot's VPK interleaved. Vita3K: 21 crashes in the worker's 26 runs.
- phase 8: #161 attempt 2 started (auto/161-2): diag1 vs clean interleaved, bisect the diag patch, vglSetVDMBufferSize probe; ~20 runs.
- 18:06Z phase 8: #163 reported done (reports/163-1.md: colima reverse-sshfs drops ld's chmod; link_exec.sh launcher + regex-checked mutants; ctest 29/29). Gate running: merge, VPK build, title and pause-ws only (the change is inside if(linux32), and the wobble routes crash ~80% in Vita3K while #161 needs the runner). Filed #165 (docs for it).
- 18:18Z phase 8: merged #163 (ad697c3; host-only by construction, title 10/10 same, pause-ws 3 crashes with #161's signature and identical pictures before them). last_good stays 0525e1f: no route can pass reliably in Vita3K until #161. Vita3K: 3 crashes (pause-ws, cache off).
- 19:06Z phase 8: #161 attempt 2 done (reports/161-2.md): Vita3K's crash is the game wrapping vitaGL's 128 KB VDM ring over commands Vita3K's render thread hasn't run; vdm_ring=1024 passed 5/5 vs 2/5. Every route now passes vdm_ring=1024. Gate running (gate.py, all four routes). Filed #166 (main.c unknown-key line).
- 19:14Z phase 8: merged #161 (5eb8423; every route exit 0 first try with vdm_ring=1024, pictures identical). Baseline base-5eb8423 = the gate's runs, the first with every route complete and counters on all of them; last_good = 5eb8423. Vita3K: 0 crashes.
- phase 8: workers on #162 (presenter thread with the cache on), #164 (gems pad), #166 (main.c vdm_ring key).
- 19:26Z phase 8: #166 reported done (reports/166-1.md); gate running (gate.py, four routes).
- 19:47Z phase 8: merged #166 (every route passes, pictures and counters unchanged). Vita3K: 1 start-up crash (title, MoltenVK device lost at the first acquire; gotchas 24), rerun passed.
- 19:49Z phase 8: #164 out of scope (three more scripts and a second pad use logs/pads/): closed without an attempt, branch auto/164-1 kept, continued in a new issue that starts by merging it.
- phase 8: worker on #167 (pad scripts, from auto/164-1).
- 21:12Z phase 8: #162 reported done (reports/162-1.md): presenter on core 1 with the cache on, pictures identical, game thread's vc.* -50% on wobble60. Gate running. #167's worker stopped on the API weekly limit (resets 21:00 Dublin); its commits are on auto/167-1, to resume by message.
- 21:21Z phase 8: merged #162 (every route first try, pictures identical, wobble60 vc.* -50% on the game thread). New baseline = the gate's runs; last_good moved. Vita3K: 0 crashes.
- phase 8: worker on #159 (cheaper vertex cache); #167's worker resumed after the API limit.
- 21:30Z phase 8: merged #167 (6a92241; tools/pads/docs only: scope, merge, noassets; worker's host A/B checks all identical). Filed #168 (fast_render_ab gems run loads a vblank late with --prof-draw).
- 22:37Z phase 8: #159 reported done (reports/159-1.md): same answers (checksums identical over 91 M vertices), divisions/vertex ~1.0 -> ~0.4, table lines -15%. Gate running.
- 22:44Z phase 8: merged #159 (every route first try, pictures and counters unchanged; same answers with ~60% fewer divisions per vertex). New baseline from the gate; last_good moved. Vita3K: 0 crashes.
- phase 8: worker on #168 (host determinism with --prof-draw; the profiler is src/platform/linux32/prof_draw.c, not src/game/).
- 23:48Z phase 8: merged #168 (bec34cc; the gems runs shared ./save, so only the first reached the gems; each run now gets its own card and a gems check). Script/docs only.
- phase 8: worker on #165 (docs for #163), the last open issue.
- 23:55Z phase 8: merged #165 (docs). Round 1 ended with a gain: wobble60 vc.proj/polys/verts/misses -50% (base-5eb8423, the first wobble60 counters, vs base-bbc36b1), none worse; rounds_without_gain 0. last_good = head (no src/cmake/kit change since bbc36b1, whose gate is the regression run). Round 2 started; first candidate from the counters: redundant GL state calls (programs 105 vs draws 84 per frame).
- phase 8: removed a stale worker entry for #165 (left after its merge; it made pick skip #169). Worker on #169 (redundant GL state calls).
- 00:33Z phase 8: #169 reported done (reports/169-1.md): wobble60 attribs 421->15, uniforms 187->26, tex_binds 44->2, gl.state 316->243 per frame, draws/tris identical, pictures identical. Gate running.
- 00:44Z phase 8: merged #169 (9d42dac; every route first try, pictures identical, 5 counters better on both benchmarks). Round 2 ended with a gain (base-bbc36b1 vs base-9d42dac: gl.state/programs/tex_binds/uniforms/attribs better, none worse); rounds_without_gain 0. Round 3 started. Five hardware measurements now wait for the owner (perf_candidates).
- 01:15Z phase 8: round 3 investigated the benchmarks' upload counters (one VBO upload a frame: pause-ws 96 KB, wobble60 274 KB at ~40 B/vertex; textures 11 KB once): nothing worth filing. Round 3 ended with nothing merged and nothing filed: no gain, rounds_without_gain 1. Round 4 started. The remaining levers need hardware timing (6 candidates wait for the owner).
- 01:47Z phase 8: round 4 investigated gl.programs (95/frame on wobble60): every bind already goes through gs_use_program's dedup (#169), so the rest are real switches between joined draws' formats and kinds; cutting them needs reordering draws (blend order): not filed. Round 4 ended without a gain: rounds_without_gain 2 of 3. Round 5 started.
- 02:20Z phase 8 -> 9: round 5 investigated ot.packets (wobble60 463 = two pictures a tick x 232, the cost of 60 fps itself): nothing filed, third round without a gain: phase 8's exit. Phase 9 started (round 6): filed #170 (hardware run configs for the six pending measurements), #171 (stale comments), #172 (cache cost counters into vpk-perfcount), #173 (host ./save warning).
- phase 9: workers on #170, #171, #172, #173.
- 02:36Z phase 9: merged #170 (hardware run configs AP1-AP6b, parsed against hw_mock; no Vita touched). The hardware session is ready when the owner says yes.
- 02:39Z phase 9: #172 reported done (reports/172-1.md): six vcache cost counters in vpk-perfcount, pictures and older counters unchanged. Gate running.
- 02:44Z phase 9: merged #171 (comments only; objects byte-identical).
- 02:49Z phase 9: merged #173 (host ./save warning; host only). Filed #174 (host_checks.sh demo run without --save).
- 02:50Z phase 9: merged #172 (all routes first try, pictures identical, older counters same; new counters). New baseline from its gate; last_good moved. Worker on #174.
- 03:12Z phase 9: merged #174 (host_checks.sh demo gets its own --save). Filed #175 (needs-owner: colima's sshfs mount loses an execute bit after link_exec.sh's check). No workers running.
- 03:13Z phase 9: round 6 ended (polish merges #170-#174, no counter better: rounds_without_gain 1 of 3). README checked: it lists PERSPECTIVE TEXTURES and SUB-PIXEL VERTICES with defaults; the 60 fps cost line waits for the hardware session. Round 7 started. Waiting on the owner: hardware session, #175, merging autopilot into main.
- 04:13Z phase 9: round 7 investigated the dead interp_mode key in fps-runs: the s7f*/s7g* files record past hardware runs and keep the lines those runs used; nothing filed. No gain: rounds_without_gain 2 of 3. Round 8 started. #175 unanswered; no owner reply on the hardware session.
- 05:14Z phase 9: round 8 investigated whether autopilot's changes reach the CI VPK build (.github/workflows build.yml runs tools/ci/build_vpk.sh, unchanged; the new perfcount source goes through the same CMake the native gates built): nothing filed. No gain: rounds_without_gain 3 of 3.
- 05:15Z phase 9: stop-check printed stop (phase 9, no workers, 3 rounds without a gain, only #175 open and it needs the owner). Final report: autopilot/report.md. Loop ended.
- 2026-11-20T11:03Z phase 8 again (owner, 2026-11-20, after D172's merge and hardware session): filed #177-#181 (PSX WOBBLE row, clamped vertices, hook cost, draw distance 2x, remaining misses); route and benchmark owner60 added; Vita3K: 0
- 2026-11-20T11:05Z phase 8: round 9 started (owner's issues); baseline job base-3ba4fd2 running; worker #177 started (one worker: other sessions' containers running); Vita3K: 0
- 2026-11-20T11:27Z phase 8: baseline base-3ba4fd2 built (wobble60 needed a rerun: Vita3K crash); pause-ws-wobble's title shots differed from merge-m1 by interp_budget skips (Vita3K timing, 60 HZ default since D150): title, pause-ws, pause-ws-wobble now pin interp_budget=0, re-running; Vita3K: 1 crash
- 2026-11-20T11:32Z phase 8: tick - #177 working (no commit yet, running Vita3K routes), baseline re-run queued behind it on the Vita3K lock; one worker (other sessions' containers); Vita3K: 0
- 2026-11-20T11:50Z phase 8: #177 reported (code done; gate waits for the re-baseline job), worker #178 started, filed the docs/bench follow-up; Vita3K: 0
- 2026-11-20T12:00Z phase 8: merged #177 (D194; 5 routes the same against base-3ba4fd2); re-baseline done, pinned routes deterministic (91/91 repeat); worker #178 running; Vita3K: 0
- 2026-11-20T12:26Z phase 8: tick - #178 committed (clamped vertices drawn at their exact position), running its checks; one worker (other sessions' containers); Vita3K: 0
- 2026-11-20T12:47Z phase 8: #178 reported (clamped vertices exact; owner60 fallbacks 4,068 -> 621, found 93.30 -> 93.36%); gate job: GPU window captures (CAPTURE=1) base vs #178 on wobble60's lines; filed #183 (no-entry vertices, ~75% of misses) and #184 (stats race); Vita3K: 0
- 2026-11-20T12:48Z phase 8: worker #180 started (draw distance 2x); #178 gate waits for the GPU captures; Vita3K: 0
- 2026-11-20T12:52Z phase 8: tick - #178 captures: base done, #178's running; #180 working (no commit yet); Vita3K: 0
- 2026-11-20T12:54Z phase 8: merged #178 (D195; GPU window grabs identical to the baseline's); #180 running; Vita3K: 0
- 2026-11-20T13:10Z phase 8: #180's worker drew a security warning (interfere with workloads); its 32 commands checked: reads, two buildlock builds, Vita3K route runs under perl alarm waiting for the lock; no kill, no docker, no Vita; it goes on; Vita3K: 0
- 2026-11-20T13:18Z phase 8: tick - #180 running experiments (no commit yet); 6 containers of other sessions: one worker; queued #179, #182, #183, #181, #184; Vita3K: 0
- 12:33Z phase 8: round 11 started (owner 2026-11-21: flawless and fully optimized); #200-#202 rewritten as tasks; worker #200 started (others wait: other sessions' containers running)
- 12:59Z phase 8: worker #200 running (no commit yet); PR #176 merge checks green (vita, linux32 32/32, linux64, noassets; CI pass); pick empty (other sessions' containers)
- 13:30Z phase 8: #200 worker committed the lod-line fix (680ad01), profiling continues; pick empty
- 14:01Z phase 8: #200 worker still profiling (host runs live); pick empty
- 14:31Z phase 8: merged #200 (D199); filed #203-#207, #208 needs-owner
- 14:33Z phase 8: workers started for #201, #203, #205
- 15:04Z phase 8: #201 #203 #205 running, no commits yet; pick empty; #208 unanswered
- 15:35Z phase 8: #201 #203 #205 still running (long host/Vita3K runs), no commits yet; #203 ran up to 4 host runs at once (flagged, benign: own processes only)
- 16:06Z phase 8: #201 #203 #205 have uncommitted edits in scope; #205 Files path corrected (src/game/render_ctx_names.h)
- 16:37Z phase 8: stall check flagged #201 #203 #205 (no commit in 2 h) but all three are alive with in-scope edits; asked each for a WIP commit instead of stopping them
- 17:10Z phase 8: merged #201 (D200)
- 17:11Z phase 8: gate #203 running; worker #207 started
- 17:39Z phase 8: merged #203 (D201); owner60 30 Hz shots changed as expected (2x now grows there)
- 18:11Z phase 8: #205 gate running; #207 reported, gate queued
- 18:19Z phase 8: merged #205 (D202)
- 18:20Z phase 8: gate #207 running; worker #206 started (#202, #204 wait: docs/vita-testing.md with #207, vcache.c with #206)
- 19:05Z phase 8: merged #207 (D203)
- 19:37Z phase 8: #206 running (WIP commit 2e1cfb3); #202 #204 wait on vcache.c
- 20:08Z phase 8: #206 committed 69fafd6, running its checks; #202 #204 wait
- 20:39Z phase 8: #206 still running its checks (last commit 19:39Z); #202 #204 wait
- 21:10Z phase 8: #206 still running its checks; #202 #204 wait
- 21:41Z phase 8: stall check flagged #206 (last commit 19:39Z) but it is alive in its final checks (Vita build done, routes owner60/pause-ws running, ctest log present): not stopped
- 21:56Z phase 8: merged #206 (D204)
- 21:57Z phase 8: worker #202 started; #204 waits on vcache.c
- 22:29Z phase 8: #202 running (no commit yet, started 21:55Z); #204 waits
- 22:59Z phase 8: #202 WIP commit 3ad4e46 (sky clip cuts merged at one edge pixel; temporary diagnostics, uncommitted linux32 diag edits outside Files to be removed); #204 waits
- 23:31Z phase 8: #202 still investigating (WIP 3ad4e46); #204 waits
- 00:02Z phase 8: #202 second WIP 878f25c (merged cuts never move a point placed without them); #204 waits
- 00:33Z phase 8: #202 final commit 0137ab6 (last misses in a portal fly-in and Stone Hill), running its checks; #204 waits
- 01:04Z phase 8: #202 checks running (final 0137ab6); #204 waits
- 01:35Z phase 8: #202 still in final checks (0137ab6); #204 waits
- 02:01Z phase 8: merged #202 (D205); filed #209 (particles hand-over)
- 02:02Z phase 8: worker #204 started; #209 waits on vcache.c
- 02:34Z phase 8: #204 running (no commit yet, started ~02:04Z); #209 waits
- 03:05Z phase 8: #204 WIP ec05cb8 (vc_lazy_logic=3, a quota sized from the walk idle time); #209 waits
- 03:41Z phase 8: merged #204 (D206); coordinator raised main.c vc_lazy_logic clamp to 3
- 03:42Z phase 8: worker #209 started
- 04:13Z phase 8: #209 committed 5e3c295 (particles hand-over), checks running
- 04:44Z phase 8: #209 second commit 9eec614 (a particle corner gives way to other hand-overs), checks running
- 05:19Z phase 8: merged #209 (D207); vita-testing.md particles line updated
- 05:20Z phase 8: worker #210 started (stone60 Vita3K route)
- 05:51Z phase 8: #210 running (no commit yet)
- 06:22Z phase 8: #210 committed 628469d (stone60 route, host pads S/P/Pf) and 53c9fa0 (docs); finishing checks
- 06:40Z phase 8: merged #210 (D208): stone60 route, baseline base-bac5699/stone60
- 06:41Z phase 8: round 11 backlog done (D199-D208); round-end baseline running
- 06:56Z phase 8: round 11 ended (D199-D208, 10 merges). base-63d80f4 -> base-85a7b2c: vc.misses -15.5% (wobble60) / -21.6% (owner60) better; vcp.div +4.6..+17.7% worse (D197: presenter eager, deliberate); stone60 vc.invalid/clamped/div move as timing noise (D208). Shots same except owner60 30 Hz 2x (D201). Rule: no gain -> rounds_without_gain 2. The round s speed-ups (D202, D204, D206) cut cost per operation, invisible to Vita3K counters: round 12 waits for a hardware run (owner yes)
- 2026-11-22T08:30Z phase 8: filed #211-#219 (owner: wobble and draw distance until fully fixed), Vita3K: none
- 2026-11-22T17:24:53Z phase 8: started #211 (missed/exempt split); #212-#219 wait on its files; hardware session (hw-session5.sh) waits for the owner, Vita3K: none
- 2026-11-22T17:56:19Z phase 8: #211 committed 85dbac2, running its Vita3K routes; nothing else pickable (files overlap), Vita3K: none
- 2026-11-22T19:04:52Z phase 8: hardware session 6 recorded (D209), filed #220, rounds_without_gain 0, Vita3K: none
- 2026-11-22T19:11:37Z phase 8: #211 reported (incomplete: hook outside Files); coordinator widened Files, applied the hook (429ac24), gate running; filed #221, #222, Vita3K: none
- 2026-11-22T19:25:00Z phase 8: #211 scripted gate PASS; Vita build + routes with the hook running (check-211.sh), Vita3K: none yet
- 2026-11-22T19:40:55Z phase 8: merged #211 (D210), Vita3K: none
- 2026-11-22T19:42:42Z phase 8: started #212, #215, #220, Vita3K: none
- 2026-11-22T20:45:41Z phase 8: WIP commits on #212, #215, #220; all still checking, Vita3K: none
- 2026-11-22T22:12:21Z phase 8: #212 and #215 committed more; #220 still on its WIP; all checking, Vita3K: none
- 2026-11-22T22:35:26Z phase 8: #220 reported done; gate running, Vita3K: none
- 2026-11-22T23:02:47Z phase 8: #212 reported done (Vita3K stone60 x1.00 -> x1.82-2.00); gate waits for #220 gate, Vita3K: none
- 2026-11-22T23:11:40Z phase 8: merged #220 (D211), Vita3K: none
- 2026-11-22T23:20:09Z phase 8: #215 reported done (PortalSkyPlain S/P 1,230 -> 0); gate after #212, Vita3K: none
- 2026-11-22T23:24:37Z phase 8: merged #212 (D212; pictures change in 60 Hz windows: baseline rebuild after #215), gating #215, Vita3K: none
- 2026-11-22T23:25:53Z phase 8: filed #223, started #223; #215 gating, Vita3K: none
- 2026-11-22T23:55:19Z phase 8: merged #215 (D213), Vita3K: none
- 2026-11-22T23:57:48Z phase 8: started #213; baseline base-278ebf8 building; hw-session7.sh written (needs the owner yes), Vita3K: none
- 2026-11-23T00:24:06Z phase 8: baseline base-278ebf8 built (title, pause-ws, pause-ws-wobble, wobble60 = base-85a7b2c; demo60 new); owner60/stone60 pinned to dd_budget=1 (auto varies run to run in Vita3K) and rerunning, Vita3K: none
- 2026-11-23T00:34:50Z phase 8: #223 reported done; gate waits for the baseline rerun job, Vita3K: none
- 2026-11-23T00:54:10Z phase 8: base-278ebf8 complete (owner60/stone60 dd_budget=1 = base-85a7b2c); gating #223, Vita3K: none
- 2026-11-23T01:49:13Z phase 8: merged #223 (D214), filed #224, Vita3K: none
- 2026-11-23T01:50:06Z phase 8: started #224, Vita3K: none
- 2026-11-23T02:30:25Z phase 8: #213 committed (ae5cdfe, 53f4ddd) after the stall nudge; #224 checking, Vita3K: none
- 2026-11-23T03:10:52Z phase 8: #224 reported done; gating, Vita3K: none
- 2026-11-23T03:33:15Z phase 8: merged #224 (D215); presentation.md lod text updated, Vita3K: none
- 2026-11-23T03:34:11Z phase 8: hw-session7 VPK rebuilt as autopilot-53a6a5d (with D214, D215 lod text); waits for the owner yes, Vita3K: none
- 2026-11-23T03:38:46Z phase 8: #213 reported done (sky records by name; host gprof sky record -6..-22%); gating, Vita3K: none
- 2026-11-23T03:47:48Z phase 8: merged #213 (D216), Vita3K: none
- 2026-11-23T03:48:37Z phase 8: started #214, Vita3K: none
- 2026-11-23T05:03:11Z phase 8: #214 reported done (host lookup divisions -92..94%, vc.div -41..43%); gating, Vita3K: none
- 2026-11-23T05:13:01Z phase 8: merged #214 (D217), filed #225, Vita3K: none
- 2026-11-23T05:13:53Z phase 8: started #216, Vita3K: none
- 2026-11-23T06:16:43Z phase 8: #216 WIP c675447 (glows and moby shadows hand over their own points); checking, Vita3K: none
- 2026-11-23T07:49:39Z phase 8: #216 WIP a884349 (an unfound glow/shadow polygon's found vertices take their own point too); checking, Vita3K: none
- 2026-11-23T08:20:41Z phase 8: #216 reported done (GlowsAndSparkles 0 on all routes; MobyShadows 0 except S 4/5); gating, Vita3K: none
- 2026-11-23T08:26:57Z phase 8: merged #216 (D218), filed #226, Vita3K: none
- 2026-11-23T08:27:34Z phase 8: started #217, Vita3K: none
- 2026-11-24T10:34:33Z phase 8: merged #222 (D230), filed #244, #245; owner asked to stop the loop after this and open a PR. Vita3K: 9 runs (worker's), hardware: none
- 2026-11-24T10:49:10Z phase 8: owner decided #208 no and #235 no (closed); PR #246 merged into main; loop stays stopped. Vita3K: none, hardware: none
- 2026-11-24T11:17:45Z shared 5, vita 8: resumed under Encore (KIT=../encore); migrated autopilot -> develop, per-target state, source ps1; started #226 (vcache.c holds #219/#225/#230/#231/#237/#243; #244/#245 have no Files:), Vita3K: none, hardware: none
- 2026-11-24T11:49:23Z shared 5, vita 8: #226 WIP 2eacdce (docs), worker busy; pick empty (vcache.c held), Vita3K: none
- 2026-11-24T12:20:13Z shared 5, vita 8: #226 WIP f07763b (moby shadow centre own anchor), checking; Vita3K: none
- 2026-11-24T12:51:14Z shared 5, vita 8: #226 WIP 3069180 (own_nosrc split), checking; Vita3K: none
- 2026-11-24T13:22:13Z shared 5, vita 8: #226 in a long check (PID 45157, 54 min), docs edits; Vita3K: none
- 2026-11-24T13:53:14Z shared 5, vita 8: #226 alive (new vcache.c edits, fresh PID), last commit 12:27; Vita3K: none
- 2026-11-24T14:10:06Z shared 5, vita 8: merged #226 (D244), filed #247, commented #237, started #230; vcache.c still holds the queue (8 issues). Vita3K: 8 runs (worker's, 0 own failures), hardware: none
- 2026-11-24T14:14:43Z shared 5, vita 8: owner said stop; #230's attempt 1 stopped before any commit (worktree and branch removed, no attempt counted, its 4 host containers stopped); loop ended; Vita3K: none, hardware: none
- 2026-11-24T23:13:52Z shared 5, vita 8: resumed (owner: finish wobble and draw distance until no misses); develop fast-forwarded to origin fc5bf71 (#252 PC on Encore D247, #253 docker queue); #251 labelled phase-8 needs-owner (Vita on Encore, out of this loop's scope); started #230 attempt 1 (vcache.c holds the other 8), Vita3K: none, hardware: none
- 2026-11-24T23:49:28Z shared 5, vita 8: #230 alive (base host ctest in its background job; docker queue held by the arm64 session), no commit yet; Vita3K: none, hardware: none
- 2026-11-25T00:20:18Z shared 5, vita 8: #230 alive (tagging runs on head diag binaries, docker queue its own), no commit yet; Vita3K: none, hardware: none
- 2026-11-25T00:51:33Z shared 5, vita 8: #230 alive (tagging run 5 of its head-diag batch, dh-S60), no edits or commit yet at 96 min; Vita3K: none, hardware: none
- 2026-11-25T01:22:35Z shared 5, vita 8: #230 flagged by stall check (2 h 05, no commit) but alive (tagging batch on dh-Si, live PID 31969); nudged for a WIP commit, nothing stopped; Vita3K: none, hardware: none
- 2026-11-25T02:01:19Z shared 5, vita 8: #230 WIP fa63379, 33da221 (portal sky cut fallback place and depths), building fix2 for checks; Vita3K: none, hardware: none
- 2026-11-25T02:32:24Z shared 5, vita 8: #230 checking fix2 diag on host routes (d2-O60 newest), last commit 01:53; Vita3K: none, hardware: none
- 2026-11-25T03:03:24Z shared 5, vita 8: #230 building its FNV base binary (docker queue held by the arm64 session's PC build since 02:38), new vcache.c edits uncommitted, last commit 01:53; Vita3K: none, hardware: none
- 2026-11-25T03:34:23Z shared 5, vita 8: #230 running its per-polygon FNV compare (base vs fix2) on host routes, last commit 01:53; Vita3K: none, hardware: none
- 2026-11-25T04:05:25Z shared 5, vita 8: #230 flagged by stall check (last commit 01:53) but alive in its FNV compare (fnv-S60, clean tree); nudged, nothing stopped; Vita3K: none, hardware: none
- 2026-11-25T04:39:20Z shared 5, vita 8: #230 Vita build and Vita3K routes done on fix2 (run folder fix2, perf reports for owner60/stone60/toasty60), FNV compare finishing (S, P); last commit 01:53; Vita3K: worker's runs
- 2026-11-25T05:01:30Z shared 5, vita 8: #230 reported done (PortalSkyPlain/Fog 0 on host S/P/Pf/S60, stone60 window 6600 missed 38->0, FNV 0 changed, shots identical 8/8 re-checked by coordinator); scripted gate running; Vita3K: 8 runs (worker's, 0 own failures)
- 2026-11-25T05:14:51Z shared 5, vita 8: merged #230 (D248): PortalSkyPlain/Fog 0 on host S/P/Pf/S60, stone60 window 6600 missed 38->0; regression = the worker's 8-route run (code identical to head 29d857a): last_good and vita baseline -> base-29d857a; filed #257 (docs); Vita3K: 8 runs (worker's, 0 own failures), hardware: none
- 2026-11-25T05:15:56Z shared 5, vita 8: started #231 (ParticlesDraw, vcache.c) and #257 (docs); others held on vcache.c; Vita3K: none, hardware: none
- 2026-11-25T05:21:33Z shared 5, vita 8: merged #257 (docs, cut fraction line; host test step skipped: docs only); fa_seed note added to #247; #231 running; Vita3K: none, hardware: none
- 2026-11-25T05:53:11Z shared 5, vita 8: #231 tagging runs on head diag binaries (S, Si, S60, P in one container), no commit yet at ~40 min; Vita3K: none, hardware: none
- 2026-11-25T06:24:13Z shared 5, vita 8: #231 testing a first fix (fix1 diag on S, Si, S60, Pf; edits in particles_hand.c, vcache.c, psx_vcache.h uncommitted), ~70 min in; Vita3K: none, hardware: none
- 2026-11-25T06:55:13Z shared 5, vita 8: #231 WIP 6d200a3 (particle quads name their points by the projection that made them); checking fix1b on S, S60; Vita3K: none, hardware: none
- 2026-11-25T07:26:19Z shared 5, vita 8: #231 Vita build and Vita3K routes on fix1 done (run folder fix1), FNV compare running (Si, Pi done; S60, T, O60 next); last commit 06:36; Vita3K: worker's runs
- 2026-11-25T07:57:14Z shared 5, vita 8: #231 FNV compare continuing (S, Pfi now), perf reports written; last commit 06:36; Vita3K: none new, hardware: none
- 2026-11-25T08:28:16Z shared 5, vita 8: #231 FNV compare on its last routes (P now; 1 h 16 in one container), clean tree, last commit 06:36; Vita3K: none new, hardware: none
- 2026-11-25T09:05:00Z retro 8 (interim, owner asked): +6 entries, 0 bumped, 0 signatures, coverage n/a, branch retro/spyro-vita-phase-8 (encore draft PR #92); main PR #258 (release/phase8-portal-sky-d248) open; #231 still in its FNV compare
- 2026-11-25T09:26:00Z shared 5, vita 8: #231 no commit 2 h 48 but alive (S60 FNV pair writing), nudged; PR #258 open; Vita3K: none new, hardware: none
- 2026-11-25T09:50:00Z merged origin/main into develop for PR #258 (D246 clash: ARM64 plan renumbered D250, #231 now D251; main's bare P32 respelled P32F); pushed on the owner's word before the merge builds finished; encore #92 merged 09:32; started encore sessions fnvcmp, docker queue, autopilot sync
- 2026-11-25T10:25:00Z hardware session 8: owner yes ("Yes, run it") for runtime/autopilot/hw-session8.sh on 80b8450.vpk (SHA-1 0a83b443): ap19a, ap19b, ap19t, put-eboot
- 2026-11-25T10:55:00Z hardware session 8 recorded (D252): busy 69.0% (69.1), Artisans 1.0 late, Toasty 0.2, 2x held at 1x in Artisans 15.1-16.3 ms of 14.5 -> filed #259; attract demo 162.6 late (#232 next); dispatch resumed; #231 still on its FNV pairs
- 2026-11-25T11:10:00Z owner: keep draw distance, row DRAW DISTANCE NORMAL / MAX (ADAPTIVE): filed #260, worker started (no shared files with #231)
- 2026-11-25T11:20:00Z owner: MAX (ADAPTIVE) should go past 2x where it keeps 60 fps: filed #261 (after #260, shares picture.c); told #260 to keep MAX in one constant
- 2026-11-25T12:12:00Z #231 reported done (ParticlesDraw missed 0; shots identical vs base-29d857a, checked); gate 1 FAIL tests exit 124: the whole hour was Docker queue wait (ARM64 build, encore queue test, the #258 merge check), rerun with --timeout 9000; filed #262 (docs), noted #243's last 3
- 2026-11-25T13:40:00Z merged #231 (D251): gate 2 PASS (ctest 33/33); ParticlesDraw missed 0 on host S/Si/P*/S60; host missed now S 6, Si 6, T 2 (all EnvDraw, #237); baseline base-44e82e8 (copy of issue-231-1/fix1); next #237
- 2026-11-25T13:45:00Z started #237 (EnvDraw log-full frames; decision D253) beside #260
- 2026-11-25T14:08:00Z #237 WIP e2f2c41 (a log-full frame's later projections placed past the log for names); #260 in its Vita3K/perf reruns; queue: ARM64 session
- 2026-11-25T15:12:00Z #260 no commit 2 h 50 but alive (second ctest queued behind the ARM64 session), nudged; #237 in its routes/perf reruns
- 2026-11-25T15:30:00Z #260 reported done (host ctest never ran: queue timeouts); shots identical vs base-44e82e8 (checked); gate running with --timeout 10800; decision D255 (D253 #237, D254 PR #263); filed #264 (stale spyro-ps4 image)
- 2026-11-25T16:08:00Z #237 no commit 2 h 05, alive (host base build queued behind the ARM64 session), nudged; #260 gate queued for ctest
- 2026-11-25T18:35:00Z merged #260 (D255): gate PASS (ctest 33/33); baseline base-7724255 (issue-260-1 routes, identical to base-44e82e8); next #261 (MAX past 2x) beside #237
- 2026-11-25T18:45:00Z started #261 (MAX past 2x, measure first; decision D256) beside #237; no hardware run without the owner's yes
- 2026-11-25T19:05:00Z #237 reported done (S/Si missed 0, own_nosrc 0; FNV 0 changed; shots identical vs base-7724255, checked); gate running (--timeout 14400); filed #266 (T's 2 EnvDraw, not log-full); docs note added to #262
- 2026-11-25T19:30:00Z merged #237 (D253): gate PASS (ctest 33/33); host missed 0 on every route but T (2 EnvDraw, #266); baseline base-4c8a009 (issue-237-1/fix1); next #266
- 2026-11-25T19:35:00Z started #266 (T's 2 EnvDraw, the last host misses; decision D257) beside #261
- 2026-11-25T20:12:00Z #261 WIP ed54ce5 (MAX past 2x where a 60 Hz budget measures the draw), measuring T at 4x; #266 editing vcache.c
- 2026-11-25T21:14:00Z #261 WIP 84dbc5a (docs), host T at 4x holding the queue since 20:10; #266 uncommitted vcache.c edits, waiting on the queue
- 2026-11-25T21:46:00Z #266 no commit 2 h 10, alive (waiting behind #261's host batch since 20:10), nudged to commit WIP; asked #261 to split long container batches
- 2026-11-26 10:55 UTC: stop on the owner's word ("we should wrap up the loop") after hardware session 9 (D264); report.md updated; release PR to main and the retro next.
- 2026-11-26 11:15 UTC retro 8 (wrap-up): +3 entries, 0 bumped, 0 signatures, branch retro/spyro-vita-phase-8b (Encore draft PR #122); promotion issue #276; release PR #275 to main.
- 2026-11-26T22:47Z shared 5, vita 8: round 13 opened on the owner's answers (#271, #272, #251, #175); filed #282 (#272 design) and #283-#288 (#251 steps 2-7); fixed Files/kb lines on #175 #219 #225 #245 #247 #251 #259 #271 #272; dispatched #245 (one worker: other sessions' crash and salsaas containers busy); env.sh re-copied from the kit template; config decisions_log set
- 2026-11-27T01:07Z shared 5, vita 8: other sessions' containers idle; dispatched #271, #282, #251 beside #245 (in its final ctest). PR #290 (#279, session) took D266.
- 2026-11-27T03:46Z shared 5, vita 8: #245, #251 (step 1; vita-port-kit removal filed as #294: the worker's apply was refused by the permission classifier), #282 reported; #245 gate rerun after build_dirs took logs/ and disc; #175 moved to phase-8 and dispatched.
- 2026-11-27T03:53Z shared 5, vita 8: merged #245 (D269); #271 reported (key patch outside Files filed as #295: the worker's apply was refused by the permission classifier); gating #282, then #251, #271.
- 2026-11-27T04:23Z shared 5, vita 8: merged #282 (D270); filed #296 (#272 step 1); gating #251.
- 2026-11-27T04:53Z shared 5, vita 8: merged #251 step 1 (D271); #175 reported; gating #271 (then #175).
- 2026-11-27T05:05Z shared 5, vita 8: dispatched #296 (#272 step 1; one worker: other sessions' containers busy); #271 in gate.
- 2026-11-27T05:12Z shared 5, vita 8: merged #271 (D272; pictures change as intended, baseline rebuild due); hardware A/B for #271 queued (needs #295); gating #175.
- 2026-11-27T05:26Z shared 5, vita 8: merged #175 (D273); rebuilding the Vita baseline at the develop head (after #271's intended picture change).
- 2026-11-27T06:29Z shared 5, vita 8: #296 reported; baseline routes then #296 gate running; dispatched #283 and #294 (machine quiet).
- 2026-11-27T07:02Z shared 5, vita 8: baseline base-e603aaa (8/8 routes), last_good e603aaa; merged #296 (D274). pick offers #259; held (another session busy, #283 and #294 running).
- 2026-11-27T07:30Z shared 5, vita 8: #294 security warning (Untrusted Code Integration) checked: path-only edits inside its Files from #251's patch, no push, no Vita, own PIDs only; let it run. Dispatched #259 attempt 2 (machine quiet).
- 2026-11-27T07:56Z shared 5, vita 8: merged #294 (D276; D275 went to PR #290, renumbered by its session); #283 reported (stopgap header, vendoring filed as #297: the worker's vendor.sh was refused by the permission classifier); gating #283.
- 2026-11-27T08:23Z vita 8: owner merged PRs #289, #290, #293 into develop (synced 10 commits); #283 gate in host tests; #259 attempt 2 waiting on its FNV batches and host prof-draw (Vita3K routes done); nothing dispatchable (vcache.c / #283 deps)
- 2026-11-27T08:34Z vita 8: owner: finish #283 and #259, dispatch nothing more, then stop, retro, release PR. #275 recorded merged.
- 2026-11-27T09:43Z vita 8: merged #283 (D277); waiting for #259 attempt 2, then stop, retro, release PR.
- 2026-11-27T09:48Z vita 8: #259 attempt 2 reported (vc_fast_rec bits 2 lean and 4 ahead, same answers, default unchanged; hardware A/B package ready, not run); gating #259.
- 2026-11-27T09:55Z vita 8: merged #259 attempt 2 (D278; default unchanged, hardware A/B queued, #259 open with needs-owner). All remaining work done per the owner's plan: stopping for retro and release PR.
- 2026-11-27T09:57Z retro 8 (round 13): +4 entries, 1 bumped, 0 signatures, branch retro/spyro-vita-phase-8c (Encore draft PR #151); kit tasks encore#149, encore#150; no new promotion issue.
- 2026-11-27T10:05Z stop on the owner's plan: #283 (D277) and #259 (D278) merged; retro 8c is Encore draft PR #151; release PR #298 to main (host ctest 38/38 on 266a2b0). Loop stopped; resume with #284-#288, #295, #297, #272, #247, #225, #219 and the two hardware A/Bs (#259, #271).
- 2026-11-27T14:51Z hw: the owner said "Yes, run #259"; running runs/vita/issue-259-2/hw/hw-session-259-2.sh as prepared (VPK 9c6d2d063045, 10 runs, ~1 h); hw_check ready.
- 2026-11-27T15:29Z hw: #259 A/B done (10 runs, all at frames=). Artisans 6600-7800 game ms: 1 12.33/12.33, 3 11.85, 5 12.06, 7 11.71 (-0.62); Toasty real time late/300 8.78 (1) vs 5.89 (7). D280; candidate gain; default change asked of the owner; hardware_pending cleared.
- 2026-11-27T15:40Z owner: "Yes, default to 7"; merged perf/259-vc-fast-rec-default-7 (D281: the Vita's vc_fast_rec defaults to 7; host keeps 1). Vita build 0, noassets 0. #259 stays open for #272.
- 2026-11-27T15:52Z hw: the owner asked for the newest game on the Vita; put-eboot of develop 4c8ab8b (VPK 2e5669d874c1, eboot b2fa484aa22a, read back identical; sce_sys unchanged). No route run.
- 2026-11-27T20:05Z hw: the owner asked for the fixed build on the Vita; put-eboot of develop 5ca2261 (#301 merged; VPK 8179f9ddcabc, eboot 52f2edc4798f, read back identical; LiveArea left as installed). No route run.
- 2026-12-14T10:40Z hw: owner "when vita is free ... you install and test what you need". Balloon crash route (D283) on the Vita at 192.168.1.11: 5ca2261 crashed at vblank 7812 in the ride (logs/hw-balloon-base, dump); develop e81d4b7 reached Peace Keepers (8514) and frames=8800 (logs/hw-balloon-fix). e81d4b7 installed (eboot 7ddd7c8aa160, read back identical). The first run to the new IP uploaded the whole app, so sce_sys is now the committed assets/livearea art.
- 2026-12-15T23:40Z shared 5, vita 8: resumed (env.sh refreshed from template, env-check ok); #302 labelled phase-8 p1 fix, scoped (Files/Done when/Notes), earlier session's WIP saved to runs/issue-302-prior and that session stood down; #276 closed (done in Encore aee773f); dispatched #302, #284; Vita3K: none
- 2026-12-16T03:20Z shared 5, vita 8: merged #284 (D286; decisions-4.md started); filed #307, #308 (needs-owner), #309 (needs-owner, SDL stick curve kept); Vita3K now uses Cubeb audio (V3K_CONFIG) after CoreAudio crashes on every run; #302 still working
- 2026-12-16T06:20Z shared 5, vita 8: #302 incomplete-but-useful (6273 -> 2990 clamped among several, same answers PASS) gating with intent to merge; follow-ups #310 (p1, renderers name projections), #311 (route H to the fairy + Vita3K twin), #312 (depths 4x apart); #307 and #285 done, gating (gates queued behind #302 on the locks); filed #313 (Encore G18, needs-owner), #314 (SDL audio cleanup), #315 (hardware check, needs-owner, queued in perf_candidates; no config.hw_routes so no hw key)
- 2026-12-16T07:30Z shared 5, vita 8: merged #307 (D287); #302 gate scripted PASS (tests 2978 s), its Vita build and routes pending; #285 gate queued; kb hits recorded for #307, #302, #285 (from their reports)
- 2026-12-16T07:50Z shared 5, vita 8: merged #285 (D288); #302 Vita build and routes running
- 2026-12-16T08:30Z shared 5, vita 8: merged #302 (D289; part one, 6273 -> 2990 on route H, 685 Vita3K shots identical); #310-#312 unblocked
- 2026-12-16T11:25Z hardware session 10 (owner's yes): develop 210da0c, D290; dispatch resumed
- 2026-12-16T12:00Z owner (relayed): #315 closed, no crackling; #309 closed, SDL curve kept; #308/#313 blocked on Encore PRs from their own sessions, then vendor Encore and finish here
- 2026-12-16T13:00Z merged #314 (a line under D288); CLAUDE.md's Audio and CD line still says SDL2 audio on the Vita (the edit was refused by the permission check: left for the owner)
- 2026-12-16T15:10Z #311 reported (route H to the fairy, Vita3K dark-hollow twin); gate running; filed #316 (--moby-dump segfault), #317 (tools/tc queue held after a guest crash), #318 (talk-end 713 invalid projections near, after #310)
- 2026-12-16T15:30Z merged #286 (D291); filed #319 (Encore G19, blocked), #320 (hw suspend/resume, needs-owner), #321 (vita.h comment)
- 2026-12-16T19:15Z #295 and #317 reported, gating; #311 re-gate (timeout 7200) running; #317's first gate failed on its own crash-test core files in the worktree (removed, re-gated); filed #322 (sweep TC_TIMEOUT + host-build docs, after #317)
- 2026-12-16T19:40Z merged #311 (D292); dark-hollow route baseline: runs/vita/issue-311-1/dark-hollow (develop 210da0c)
- 2026-12-16T19:55Z #319: Encore session started (owner's yes in the parent session); keep blocked until its Encore PR merges, then vendor + vblank.c here
- 2026-12-16T20:10Z merged #295 (D293); filed #323 (hw A/B dd_free, needs-owner)
- 2026-12-16T20:30Z merged #317 (D294). From now on run the sweep as tools/tc env TC_TIMEOUT=14400 ... (or TC_TIMEOUT=14400 tools/tc ...) until #322 lands
- 2026-12-16T20:50Z #322 reported, gating; brief-common-r14.md's sweep line now TC_TIMEOUT=14400 tools/tc env SPYRO_SWEEP=1 ...; after #322 merges, apply runs/vita/issue-322-1/whole-game-host-sweep.patch on develop (docs/whole-game-host.md:213)
- 2026-12-16T21:00Z Encore #163/#164/#165 merged (main c51130f); #308/#313/#319 unblocked: #308 also moves the Encore pin d265f963 -> c51130f (after #297), then #313 and #319. Parent session is building develop in MAIN for a --put-eboot (owner's yes there)
- 2026-12-16T21:25Z hardware (parent session, owner's yes there): develop 1f9b635 put on the Vita (--put-eboot, eboot b8b9d6ca, READBACK IDENTICAL, logs/hw-put-1f9b635/); no routes
- 2026-12-16T21:45Z merged #297 (D295); filed #324 (Encore vendor.sh, blocked)
- 2026-12-16T22:00Z merged #322 (documents D294); whole-game-host.md sweep line fixed; sweep command: TC_TIMEOUT=14400 tools/tc env SPYRO_SWEEP=1 ctest --test-dir build/linux32 -L sweep -j5 --output-on-failure
- 2026-12-16T22:05Z dispatched #316; closed #321 (folded into #319, which now lists vita.h)
- 2026-12-16T22:30Z merged #310 (D296; route H clamped among several 2,990 -> 264); filed #325
- 2026-12-16T23:30Z merged #316 (trace.c moby dump in a dragon talk; no decision)
- 2026-12-17T01:20Z merged #287 (D297); filed #326 (Encore G20, blocked), #327 (vita_data_dir cleanup, after #319), #328 (hw first start/Store PBP/pad, needs-owner)
- 2026-12-17T01:25Z #288 now depends on #319 (same vblank.c, needs G19 in use first)
- 2026-12-17T01:45Z merged #308 (D298; Encore pin c51130f)
- 2026-12-17T02:20Z merged #318 (D299); filed #329 (SpyroShadow/DragonRing naming, after #325)
- 2026-12-17T02:30Z #259 now depends on #272 (its remaining ~0.3 ms is the core-2 helper); dispatched #272 (D270 steps 2-4)
- 2026-12-17T11:00Z merged #313 (D300); filed #330 (Encore G21, blocked); hw listen added to #328; #288 commented (audio clear at RESUME now Encore's). Gates waited ~6.8 h for a test slot behind #272's same-answers script (asked the worker to take one testlock per run)
- 2026-12-17T12:10Z owner (in this conversation): "vita is free for testing if you need it". Started #323's unattended A/B (dd_free 1,0,0,1 on pause-ws and o-toasty, REALTIME=1) on artifacts/vita/1f9b635.vpk (sha1 870ba7e1aaa4, already installed, has D293's key), VITA_IP=192.168.1.11, Vita lock respected; runs/vita/issue-323-1/, logs/hw-f271*. #320 and #328 need the owner's hands: asked.
- 2026-12-17T13:35Z merged #319 (D301); #323 hw A/B finished 13:05 (8 runs rc=0); owner chose the hands-on session after it, with first start + Store copy
- 2026-12-17T14:20Z D303: owner's hand-played run on develop 16257a4 (installed, readback identical): pad, audio ("sound was fine"), suspend ~30 s pass; closed #320; #328 keeps first start, Store copy, PS TV. Owner's config.txt restored (stats=2 removed).
- 2026-12-17T14:35Z tick: #272 worker bisecting its Si polygon (testlock); #327 next (unblocked by #319) but held: another session's container busy (salsaas-arq-worker-1 ~108% CPU), so one worker at a time; disk 14 GB free
- 2026-12-17T14:25Z D304: first start on hw (emptied data folder) pass, owner files restored (identical listing). #328 needs-owner: Store PBP not on the Vita or host; PS TV pad.
- 2026-12-17T15:00Z #272 attempt 1 incomplete (reports/272-1.md): helper answers identical across modes, but route Si differs from develop by 1 polygon in every mode (layout-dependent read in pre-#272 vcache code) -> filed #331 (blocks #272); branch perf/272-... and worktree spyro-vita-issue-272 kept for attempt 2 (+ perfcount patch)
- 2026-12-17T15:10Z worker on #331 (branch fix/331-vertex-cache-a-layout-dependent-read, brief-common-r15 + brief-331); #327 still held (one worker while a foreign container is busy)
- 2026-12-17T16:40Z #331 attempt 1 incomplete (reports/331-1.md, stopped on the owner's wrap-up): not an uninit local in platform_common; trace binaries built (worktree spyro-vita-issue-331, gitignored build/) for attempt 2. Owner: finish up, stop the loop, then a hardware test and a PR to main. Loop stopped.
- 2026-12-17T17:00Z D305 release hw check pass; host tests 45/45 at 0009297; opened PR #332 (release/phase8-encore-platform-d305 -> main) on the owner's ask; not merged. Loop stopped.
- 2026-12-18 loop restarted on the owner's yes (D306: OpenPete MIT with credit; issues #334-#339). Workers: #331 attempt 2 (trace), #337 (card import), #338 (SPU envelopes); brief-common-r16 carries D306's rules. #334-#336 and #339 wait (they touch src/platform/common/ broadly, colliding with #331). PR #332 merged into main 2026-12-17T16:39Z.
- 2026-12-18T18:15Z tick: disk 9.8 GB free (under 10 GB: nothing new started); workers #331, #337 (committed b3c2c66), #338 running; two other sessions' containers busy. Asked the owner whether to prune closed issues' gate run folders (~20 GB).
- 2026-12-18T18:30Z cleanup (owner: "Yes delete every closed issues stuff. Do a good clean up"): removed the run folders of 37 closed issues, 5 old vita baselines and 4 pre-targets folders (26 GB); kept base-e603aaa, issue-311-1 and issue-318-1 (dark-hollow/counters), open issues' runs, and the hw route files (moved to runs/vita/hw-kept/, release-check.sh updated); pruned worktree metadata, deleted merged branches of closed issues, kept the 2 newest VPKs. Disk 38 GB free.
- 2026-12-18T18:35Z owner: "Start again": worker on #339 (bug-report recorder; told to keep off #331/#337/#338's files). #334-#336 wait for #331 (vcache/wobble/draw-distance code). Machine load ~21 on 8 cores.
- 2026-12-18T20:00Z merged #337 (D307, card import; routes 795/795 identical); filed the real-.vmp hardware check. #339 will collide on README.md.
- 2026-12-18T21:30Z merged #339 (D308, bug reports; 796/796 pictures identical); filed its replay and hardware follow-ups. #331 and #338 gating.
- 2026-12-18T21:45Z merged #331 (D309, names table probes to a free place; Si one answer in 8 layouts) and #338 (D310, envelopes stay a gate, docs only). Retro: Encore ps1_spu_env.c misses the decay dip (338-1 report). Next: #272 attempt 2.
- 2026-12-18T21:55Z #272 attempt 2 started (develop with D309 merged into its branch at f7b18b1; perfcount.c added to Files). #334-#336 wait: they need PCSX-Redux, which isn't installed (tools/oracle/fetch_redux.sh downloads a 50 MB dmg: owner's yes), and they share src/platform/common/ with #272.
- 2026-12-19T02:00Z #272 attempt 2 reported done (plan B: helper works on a copy; 21 same-answers routes strict, 25 Vita3K runs identical, ctest 54/54, TSan clean on arm64). Gating with the transition sweep. Hardware A/B script: runs/vita/issue-272-2/hw/hw-session-272-2.sh (owner's yes).
- 2026-12-19T02:50Z merged #272 (D311, core-2 helper on a copy, default 0; sweep 5/5, 25 Vita3K runs identical); hardware A/B queued (owner's yes). Next: #334-#336 wait for the owner's yes to fetch PCSX-Redux; the rest of the list goes on meanwhile.
- 2026-12-19T03:05Z #259 labelled blocked (closes with #272's hardware A/B). Started #312 (wobble 4x depths), #288 (suspend/resume events) and #342 (bug-report replay). Waiting on the owner: PCSX-Redux fetch (#334-#336, #344), hardware A/Bs (#272, #341, #343).
- 2026-12-19T04:30Z merged #288 (D312, SUSPEND/RESUME via enc_event_poll; 796/796 pictures identical); hardware sleep check queued.
- 2026-12-19T04:35Z started #327 (vita_data_dir in vita.h). Running: #312, #342, #327.
- 2026-12-19T07:15Z merged #312 (D313, spread polygons kept where the data allows; sweep 5/5, 796/796 pictures identical); filed #346, #347, #348.
- 2026-12-19T07:20Z started #325 (SpecDraw/MobyDraw identical keys); labelled #341, #343, #344 needs-owner. Running: #342, #325; #327 at its gate.
- 2026-12-19T07:45Z merged #327 (D314, vita_data_dir in vita.h; 796/796 pictures identical).
- 2026-12-19T08:30Z merged #342 (D315, session replay with --schedule; 796/796 pictures identical); filed #349, #350. Scope fix: psx_bugrep.h added to #342's Files.
- 2026-12-19T08:40Z started #346 (bugrep_vita.c decls) and #350 (README, vcache=1 option); labelled #346-#350 phase-8/p3. Running: #325, #346, #350.
- 2026-12-19T09:20Z merged #346 (bugrep_vita.c decls; recorded under D314, object byte-identical).
- 2026-12-19T09:50Z merged #350 (D316, vcache=1 replays without a host option; README on format 2 reports).
- 2026-12-19T10:10Z owner: "yes, fetch PCSX-Redux and yes to hardware run". PCSX-Redux a5d621af fetched (SHA-1 checked, .tools/); #344 started against it; needs-owner off #344. Hardware: the Vita lock is held by PID 86822 (CRSH00001); waiting (poll every 3 min, never overriding). Plan when it frees: #272's A/B (unattended, ~1.5 h, runs/vita/issue-272-2/hw/hw-session-272-2.sh); #288, #343, #341 need the owner at the Vita.
- 2026-12-19T10:20Z owner: "Unattended A/B first". When the Vita lock frees: runs/vita/issue-272-2/hw/hw-session-272-2.sh (VPK spyro-vita-272-2.vpk); then #288, #343, #341 when the owner says ready.
- 2026-12-19T10:40Z #272 A/B at 10:33: every run NOT ANSWERING (no reply on 192.168.1.11:1338; ping and FTP 1337 dead). Nothing ran or was installed. hw.env corrected 1.4 -> 1.11. Script fixed (rc capture, stop on exit 4), hw-script-check SHA-1 9946c4de; a rerun needs the owner's new yes once the Vita answers. Logs renamed *-noanswer-1033.
- 2026-12-19T10:55Z owner: "Yes, it's awake now" (rerun of #272's A/B, script 9946c4de) and "ip is 192.168.1.96". hw.env set to 1.96; the Vita answers (ping, 1337, 1338). The lock went back to CRSH00001 (PID 56709): waiting, then the A/B starts.
- 2026-12-19T14:40Z #272 A/B (11:22): vh272b1-b4 ran to frames= (vc_helper 0,2,0,2); b5 launched and the Vita stopped answering after 39 s (Network is unreachable), so the owner's files stay as ux0:data/spyro/*.hw-backup (Mac copy ~/.cache/vita-port-kit/backup-SPYV00001-192.168.1.96); b6 NOT ANSWERING, session stopped. Needs --restore when the Vita answers. #325 gate PASS, sweep 5/5.
- 2026-12-19T19:45Z merged #325 (D317, faces with identical keys by the halfword after x/y; H SpecDraw 222 -> 0; sweep 5/5, 796/796 identical); filed #351. #344 reported (no libspu change; test only; Redux silences too). The Mac moved to 192.168.5.x: the Vita (192.168.1.96) unreachable; owner's files still *.hw-backup on the Vita.
- 2026-12-20T00:10Z #344 gate: first run failed 'ignored' on .tools/ (fetch_redux.sh installed a second copy into the worktree); removed, gate rerunning. Started #219 (dead pres_ngte_vcache). Running: #344 gate, #219.
- 2026-12-20T15:35Z the Mac rebooted ~15:04 (colima stopped; #344's gate timed out in tests, #219's vita_both.sh died); restarted colima kh1fast. Merged #344 (D318, spu_keys test, libspu unchanged), closed. #219 committed 3c7b5ea; its Vita base/fix builds (PID 42043) running; object compare, host ctest, native build and same answers pending. Mac still on 192.168.5.173: Vita unreachable.
- 2026-12-20T16:10Z merged #219 (D319, dead pres_ngte_vcache removed; 405 stripped Vita objects: only render_ctx.c's function and build stamps differ; gate ok), closed. No workers running.
- 2026-12-20T16:20Z started #334 (OpenPete widescreen edge culling, draw-distance terrain animation and fog; reproduce first, then narrow Files). Everything else is held behind its broad Files.
- 2026-12-20T16:00Z #334 narrowed after reproduction (cases 1 and 2 absent; fog is a port bug; Files lod.c/h, linux32 main.c, tests/lod, docs). Started #225 (vcache divisions and near8). Running: #334, #225.
- 2026-12-20T18:30Z merged #334 (D320, fog levels keep 1x; edge culling and terrain animation absent here), closed. Owner: Vita at 192.168.5.236; files restored (hw-left-* kept for the owner); owner's yes 'Yes, run the A/B': #272 resume script e5a2cb66 running since 17:58 (b5-b10 rc=0 so far). #225 running.
- 2026-12-20T18:55Z #272 hardware A/B done (b5-t4 rc 0): helper loses (D321), vc_helper stays 0; hardware_runs recorded, hardware_pending cleared. #259 unblocked (next: #225 hardware A/B after merge, owner's yes). #225 reported done; gate running.
- 2026-12-20T19:10Z merged #225 (D322, walk lookups without dividing; vc.div -67..-95%), closed. No workers running.
- 2026-12-20T19:20Z started #259 attempt 2 (prepare the hardware A/B of #225: base 3cbbb8a vs d561282; Files = its run folder) and #335 (OpenPete interpolation bugs; reproduce first, then narrow Files). Running: #259, #335.
- 2026-12-20T19:30Z owner: stop. Stopped workers #259 (A/B prep: VPKs built in runs/vita/issue-259-2, script not finished) and #335 (stage 1 diagnostic uncommitted in its worktree); branches and worktrees kept; loop ended. Installed develop aeb666f's eboot on the Vita (read back identical).
- 2026-12-22T13:33Z owner: resume for OpenPete's solutions. Filed #352 (audit of its older Spyro 1 fixes). #336 and #340 split into a first stage with no shared files. Running: #335 (continued), #336 (class the cases), #340 (design), #352. #259's worker entry dropped, branch and VPKs kept. tyscorp's comment on #336: OpenPete's sunken-moby fix is expensive; the worker prices it.
- 2026-12-22T14:03Z #335 stage 1: letterbox bars are a port bug (bars step at 30 Hz in the in-between frames); moby colours, distant fog, HUD eggs absent here. Files narrowed, fix running. #336, #340, #352 running.
- 2026-12-22T14:12Z Vita unavailable (owner, relayed): continue on host, Vita3K and PCSX-Redux only; no job was waiting on it. Hardware queue corrected: #271 (D302), #315 (D303), #272 (D321) were already run; queued now: #288 sleep/wake (hw-suspend-288.sh, VPK cc95523a) and #259's A/B of #225 (script 9622a736). Waiting on the owner's hands or files too: #328, #341, #343.
- 2026-12-22T14:40Z #352 reported: 17 older OpenPete fixes classed (4 shared, 1 original, 10 absent, 2 not seen) plus one bug of ours (line sparks). Filed #353 (four in-between-frame bugs, after #335) and #354 (low-poly-only faces, after #340). Gate running; D323 claimed. #335 in checks, #336 redoing GPU shots as window grabs, #340 design.
- 2026-12-22T14:45Z #340 design reported (docs/terrain-gpu.md: the OT slot as depth; trial recommended), gate queued behind #352's. Filed the trial as #355-#360; #340 keeps the verdict; #329, #347, #348, #351 now depend on #340; #259 labelled needs-owner. Started #355; #356 when a slot frees.
- 2026-12-22T15:20Z #336 stage 1: one port bug (mobys very close to the camera, wobble fix on: faces picked at the GTE's capped place, drawn at the exact one); sunk mobys, double-sided walls, atlas bleed, Sparx order absent. Files widened, fix running. Filed #361 (tex_filter seams), #362 (wrong textures for one frame after a camera jump), both p3. Finding: the Vita3K picture gate compares the CPU replay, not the GPU's picture; GPU-side changes need CAPTURE=1 window grabs. #352's gate is in its test run, #340's behind it.
- 2026-12-22T15:23Z merged #352 (D323, audit), closed. Host tests now run -j3 (57 tests, each with its own folder). Started #356. Running: #335, #336, #355, #356; #340's design in its gate.
- 2026-12-22T16:11Z stopped my own gate of #340's design (no attempt counted): it held build.lock 85 min while waiting for kh1's Docker job, with 7 builds behind it. Rerun it when the queue is short. Kit lesson: the gate should not hold the build lock while it waits for the test slot or Docker.
- 2026-12-22T16:35Z Mac at 3% battery, discharging; told #335 and #355 to commit and stop their own heavy jobs. #336 (037edfe) and #356 (f64f3e1) are committed, their checks queued. On power: resume all four, then rerun #340's gate.
- 2026-12-22T21:00Z on AC again after sleeping 17:40-22:00 local (no reboot); resumed #335 and #355; #336 and #356 have live jobs. #340's gate still to rerun when the queue is short.
- 2026-12-22T21:19Z filed #363 (p1): the PC build doesn't link on develop since #342; fix it before the release PR, whose CI builds the PC. One line, src/platform/pc/vblank.c; start it when a worker slot is free.
- 2026-12-22T22:28Z #335 reported, all checks pass (reports/335-1.md), gate waiting. #340's design is on #355's branch in full, so it lands and is gated with #355: worktree and worker entry removed, branch kept until then. Started #363 in the free slot.
- 2026-12-23T00:13Z #363 reported (0aa0e09, reports/363-1.md): the PC links on macOS, Linux and Windows. Gate it after #335 merges, with develop merged in. #336: ctest 60 of 60, its other linux32 jobs queued. Follow-up to weigh: the local gate never links the PC build; the macOS one is native and takes under 10 min.
- 2026-12-23T00:27Z #356 reported (1dbf7b6, reports/356-1.md): decoder and C vertex stage, all 35 levels, slot never more than one off. Gates one at a time, each after the last merge: #335 (running), #356, #363. #357 waits for #355's verdict; its brief takes 'What step 3 should know' from 356-1.md.
- 2026-12-23T00:33Z merged #335 (D324; gate PASS, host tests 259 s at -j3 against 1,045 s serial). D325 is #356's (claimed twice by mistake: claim-decision prints the previous highest number too, read only its first line). Started #353. Gates: #356 then #363, back to back (no shared files).
- 2026-12-23T00:49Z merged #356 (D325) and #363; both gates PASS (74/74, 59/59).
- 2026-12-23T00:50Z started #354 stage 1 (search only, no code: is the hole reachable in play?); it doesn't need #340's verdict. The fix, if any, does.
- 2026-12-23T03:32+01:00 #354 stage 1: YES, the missing land shows in normal play (Stone Hill hilltops, 2x and 4x; reports/354-1.md). Stage 2 (brief-354-2.md) goes after #355 and before #357. Filed #364 (sweep step 62 with fewer options; out of scope, held). #353 reported, diff reviewed, gate running. brief-357.md written.
- 2026-12-23T03:31+01:00 merged #353 (D326; gate 59+ tests ok, 1,407 s). Filed the particle-slot check as its own issue (held, out of scope). Running: #336, #355.
- 2026-12-23T03:56+0100 merged #336 (D327; gate ok, tests 1,206 s). Filed #366 (near-model rule lost across a 16 MB boundary; taken into scope since #336 depends on it) and started it. #355's Vita3K grabs so far: mode 2 differs as rarely as mode 0 against itself (2 and 3 of 193); mode 3 has small slot-tie differences.
- 2026-12-23T04:35+0100 merged #366 (gate ok). Only #355 runs.
- 2026-12-23T04:46+0100 merged #355 with #340's design (D328): GO for the slot as depth, terrain_gpu 0 by default; hardware A/B queued. Filed #367 (glDrawElements draws wrong triangles in Vita3K; #357 waits for it). Started #354 stage 2 and #367.
- 2026-12-23T05:38+0100 merged #367 (D329: Vita3K's 64 MB ring, step 3 keeps glDrawElements; hardware check queued). Kit candidate: kb vita3k-macos-indexed-draws-overrun-64mb-vertex-ring (text in reports/367-1.md). Vita3K window grabs can miss menu text; atlas_cpu=0 avoids it. Running: #354 stage 2.
- 2026-12-23T07:03+0100 merged #354 (D330, the fill rule; hardware A/B queued; base-e603aaa is stale for longer-distance routes). Lesson: a worker entry's files must include the tests the brief asks for, the gate's scope check reads it. Starting #357.
- 2026-12-23T07:47+0100 #357: seam where CPU and GPU sectors meet (cache key shared by two points, vertex at the whole pixel). Allowed vcache.c/psx_vcache.h for a mode-1-only fix, ~2 h cap, else counted and handed over.
- 2026-12-23 11:46: owner: "Test on vita 192.168.2.20". Queued A/Bs #355, #354, #259 run by runs/vita/hw-1223/session.sh after kh1's session; #367 (second app) and #288 (owner at the power button) not in it.
- 2026-12-23T14:49+0100 merged #357 (D331, terrain_gpu=1 draws the far and middle land; hardware A/B queued, asked the owner). Its gate waited an hour in the Docker queue behind kh1. Lesson: a presenter copy of env_hand.c must not touch the game's note sets or counters; render_ctx_link (linux32 only) catches it. Starting #358.
- 2026-12-23T15:22+0100 hw session (partial): #355 GPU -0.27 ms Artisans; #354 costs env +0.5 ms a vblank in play at 4x, +1.4 ms a draw on the title (filed #368, after #358: both edit env_hand.c); #225/#259 Artisans +0.05 ms with the fix (no gain), Toasty still running.
- 2026-12-23T15:45+0100 Vita session done (D332), hardware_pending cleared. When #358 merges: put #355's measured cost into docs/terrain-gpu.md (status line and 5a), then start #368.
- 2026-12-23T18:59+0100 #358 merged (D333, gate PASS 18:58). Its hardware A/B queued after #357's. #368 started. #369 (one test script) waits for its gate. brief-359.md drafted (with #370).
- 2026-12-23T19:59+0100 #369 merged (gate PASS; the first gate failed because main made the worktree without worktree-setup).
- 2026-12-23T22:24+0100 #368 merged (D334, form A; its hardware A/B queued after #357's and #358's). #359 with #370 started. brief-360.md drafted. To file when its place is known: the same-answers hash should leave out the vertex cache's slot number (reports/368-1.md, New work 1).
- 2026-12-24T04:55+0100 #359 with #370 merged (D335, gate PASS 04:51). Its hardware A/B replaces #357's and #358's. Filed #371, #372 (held, p3). #360 starts next.
- 2026-12-24T09:02+0100 #373 filed and started (docs only: mobys, Spyro, shadows, glows, particles, sky on the GPU). #360's sweeps passed in both modes; its last linux32 ctest waits behind two kh1 Docker jobs.
- 2026-12-24T09:24+0100 #360 and #373 reported. #360's gate waits for the Docker queue (kh1's job may run until 11:47); #373's comes after it. #373's answer: the sky goes to the GPU after the terrain's hardware numbers (#377, blocked); mobys, Spyro and effects stay on the CPU and hand their exact corners to the walk (#375 started, then #376; #329, #347, #348, #351 follow from them). Filed #374 (two camera-in-a-wall views against the PS1, held).
- 2026-12-24T09:27+0100 #360 merged (gate PASS 09:25, D336); #340's verdict is D337: keep, default 0, needs-owner for #359's Vita run. #373 at the gate.
- 2026-12-24T09:38+0100 #373 merged (D338, gate PASS). Running: #375.
- 2026-12-24T10:40+0100 tick: #375 has five commits (code read by main, ok so far), comparisons running. Disk was 19 GB free: removed the test-route pictures of closed #272, #353 and #357 (logs, VPKs, scripts, keep/ and hw/ stay).
- 2026-12-24T12:38+0100 tick: #375 code complete at 28551eeb and read; off changes nothing (same answers 8 of 8 at 1x and 2x, 796 Vita3K shots the same). Its first Linux job (before 28551eeb, which only adds counters) is running: build, ctest, traces and saves ok in both modes, sweep with 0 5 of 5, sweep with 1 under way.
- 2026-12-24T14:00+0100 #375 reported and checked (cause (c) settled: reports/375-1b.md); its gate waits for the Docker queue behind kh1 (its job may run until 15:59). #376 started on top of #375's branch. Filed #378 (the order log fills up, held until #376 is in).
- 2026-12-24T14:04+0100 stopped #375's gate by hand (third in the Docker queue, nothing run yet): it held the build lock while it waited, so #376 couldn't build. Restart it (runtime/autopilot/tmp/gate-375.sh into reports/gate-375.log) once #376's worker says it has its builds. Kit lesson: a gate should not hold the build lock while it waits in the Docker queue, only the test slot is given up.
- 2026-12-24T14:10+0100 #376's table and plan in (at most 3,509 vertices and 50 mobys a list; shadows, glows, terrain find a moby's point by accident as far as read); approved with four points: the shadows on H, the cost of the no-area pins, memory, mixed lists.
- 2026-12-24T15:02+0100 #375: main added 5b584443 (no room in a pool past its limit); its gate is queued for Docker again. #376: code in, mode 2 runs on S, H and the demo with nothing lost; shadows go to their own places; open pixels inside mobys fewer than before; Spyro's drops get the same pin rule.
- 2026-12-24T15:09+0100 #375 merged (D339, gate PASS 15:09). Running: #376.
- 2026-12-24T16:11+0100 #376: main read its pin code (ok) and its logs: Vita3K 9 of 9 routes the same with 0, same answers 8 of 8 at 1x and 2x, sweep with 0 passed, sweep with 2 running. Asked which mode bends a wall at S vb 14146 (keep/env-14146.png). brief-329.md is ready for step 4 (#329 with #348).
- 2026-12-24T17:02+0100 #376: the sweep with 2 passed 5 of 5. The bent wall at S vb 14146 is develop's (modes 0 and 1); 2 draws it straight. Open before the gate: stone60's PC shots don't repeat in mode 2 under load (looks like another in-between frame; main asked for proof by the walk's answers per list and the threads' guard from the code).
- 2026-12-24T17:30+0100 #376: report in (reports/376-1.md), no race (main compared the answers per list: the same with the walk threaded, inline and delayed). Its gate runs since 17:29 (task by85mc4b6, reports/gate-376.log). On PASS: merge, tmp/d-376.md is the decision text, translation-log entry and docs/moby-gpu.md text in the report (sections 11 and 12), its A/B replaces #375's in perf_candidates, close #376 and #351. Filed #379 (a crowded table bends a wall on develop; with #378 after step 4).
- 2026-12-24T18:00+0100 #376 merged (D340, gate PASS 17:59); #351 closed by it. Next: step 4, #329 with #348 (handover=3).
- 2026-12-24T18:01+0100 #329 with #348: worker a9643e13134992812 started on brief-329.md (handover=3), run folder runs/vita/issue-329-1.
- 2026-12-24T18:07+0100 #329: plan for handover=3 approved. Cause of the affine shadows: MobyShadows work in quarter units, so a foreign point is 4x off, and stacked shadows cancel each other's points. To prove: moved corners take the line back, units, far glows, PortalFace's 84 corners on S, sparkles and the limiter.
- 2026-12-24T19:00+0100 #329: main read its code up to 5e52aa96 (ok). Same answers 8 of 8 in modes 0 (1x, 2x), 1 and 2; affine moby shadow corners on S 24 before, 0 with 3; limiter and traces the same on the tour. Vita3K regression and pictures running; its Linux job waits behind a kh1 job.
- 2026-12-24T20:01+0100 #329: 9 Vita3K routes the same with 0, traces and saves the same in every mode, the sweep with 0 passed, with 3 running; main viewed its crops (glow whole again, shadows right, PortalFace unchanged). Filed #380 (lit mobys), to be worked with #347 as handover=4; brief-347.md is ready.
- 2026-12-24T20:13+0100 #329: report in (reports/329-1.md), logs, tests and pictures checked by main; its gate runs since 20:12 (reports/gate-329.log), first behind a kh1 job in the Docker queue. On PASS: tmp/d-329.md (decision), tl-329.md (translation log), doc-329.py, st-329.py are ready (DNNN = the claimed number); close #329 and #348; then step 5 (#347 with #380, brief-347.md).
- 2026-12-24T20:43+0100 #329 merged (D341, gate PASS 20:42); #348 closed with it. Its A/B (0, 2, 3) replaces #376's in the hardware queue. Running: step 5, #347 (portal sky) with #380 (lit mobys), handover=4. Main answers its question whether the portal sky is worth building. Then #378 with #379.
- 2026-12-24T21:10+0100 #347: the portal sky's affine polygons can't be seen (2,245 on S, none over 4 levels wrong): close as won't do when the branch merges. A cut corner with another point's depth does kink the horizon (vb 6710, main looked): filed #381, after #378 and #379. #380 (lit mobys, handover=4) goes on; main read its draft 79b7aade (ok) and asked for five proofs.
- 2026-12-24T21:35+0100 #380: main read 753c3616 (code and tests, ok); same answers 8 of 8 with 0 at 2x, Vita3K regression running. brief-378.md is ready: the projections past the log (#237) and in the overflow (#221) are kept already, only not read where #378 and #379 need them.
- 2026-12-24T22:34+0100 #380: 9 Vita3K routes the same with 0, same answers 8 of 8 in modes 0 to 3, Linux checks and the sweep with 0 passed, the sweep with 4 running; main viewed keep/ (counters, pause menu, letters: edge pixels). kh1 has four jobs waiting in the Docker queue: the gate comes after them.
- 2026-12-24T23:13+0100 #380: report in (reports/347-1.md), logs and pictures checked by main; its gate runs since 23:12 (reports/gate-347.log), behind kh1 in the Docker queue. On PASS: tmp/d-347.md, tl-347.md, doc-347.py, st-347.py are ready; close #380 (done) and #347 (won't do, counts); then #378 with #379.
- 2026-12-24T23:26+0100 #380's gate waits for Docker, second behind kh1's issue-504 (kh1-459 runs). brief-378.md: what derive_place misses past the log, added.
- 2026-12-24T23:58+0100 #380 merged (D342, gate PASS 23:57); #347 closed as won't do. The hand-over is complete (0 to 4). Its A/B (0, 3, 4) replaces #329's in the hardware queue. Running: #378 with #379 (a full log or table with today's defaults). Then #381.
- 2026-12-25T00:13+0100 #378: step 1 in. Changed polygons on S 222 (2x) and 4,117 (4x), all classed; the two known corners and vb 14146 right. Main allowed a third commit: resolve reads the longer order in frames with a full log (53,000 polygons on S at 2x lose their perspective there today), proven against a build that never runs out. Correction: the 35-level tour 'at 4x' of #376, #329 and #380 ran at 2x (docs corrected); the worker measures the hand-over's room at a real 4x.
- 2026-12-25T00:26+0100 correction, larger than the last: `--tour levels` never leaves Artisans, so the '35 levels' of #375, #376, #329 and #380 are Artisans (docs corrected in D342; the terrain's and #373's tours were real; the sweep covers every level's transitions). Filed #382: the hand-over over the real 35 levels, before any default changes; part 1 comes from #378's worker. Order after #378: #382, then #381.
- 2026-12-25T00:52+0100 #378's worker, the real 35 levels at 4x: handover=4 has 0 fallbacks but uses up to 90% of a set (level 20; on #382). With today's defaults the order log is full in 11 of 35 levels (12, 20-23, 44, 50-53, 64) nearly every frame; the three commits change 2.0 million polygons there, 0 unexplained, corners up to 791 px off put right. Main asked for pictures of the worst, a mutant for the stale read, and the cost in those levels.
- 2026-12-25T01:05+0100 #378: the linux32 job hung in --native-draw-check (chains read from an array not yet written when the log fills between two walks of one frame); worker's fifth commit 51eed49f indexes again. Main found a second case of the class (a stale place past the array's end in a frame indexed early) and asked for one rule that closes both, a mutant, the address sanitizer, and a count showing the game never walks a list still being recorded. Linux32 checks run again on the final commit.
- 2026-12-25T01:09+0100 #378: 51eed49f replaced by 03651190 (log_index compares the whole order's length; chains argued to stay in the array and end; mutant 32; ASan and UBSan clean on the Mac's vcache tests). A count under the threaded presenter and the helper is running in Vita3K. fr_src's full-log rule noted on #381.
- 2026-12-25T01:34+0100 #378: interim hand-back (reports/378-1-interim.md), code final at 03651190, NOT ready to merge. Passed: build, ctest 167/167, --native-draw-check at handover 0 and 4 (the hang is gone), unit tests with five mutants. On S at 2x and 4x all but 1 and 21 polygons equal the build that never runs out; those 22 come from overflow entries having no place in the order (new work). Open: the threaded grown count, the thread sanitizer, the 1 and 3 polygons at 1x, the 35 levels against the reference, the sweep, pictures, 9 Vita3K routes. Cost: a full frame takes the walk about 7,100 chain steps on S (develop gives up: 180 to 350; a busy frame that isn't full 4,200 to 4,800), at most 39,813 in the 35 levels; to watch in the next hardware run. Worker resumed for the rest. Corrections: overflow in 11 levels, not 12; level 51 fills the log in 78 frames only.
- 2026-12-25T02:05+0100 #378: the frame-grown count is 0 in Vita3K with the presenter thread and the helper (S 7,297 frames, H too); main asked for a control that the counter counts. The 1 and 3 polygons at 1x are #379's: a particle's corner whose projection was in the overflow, 0.26 to 0.63 px, now at its own place. Open: thread sanitizer, sweep, 35 levels against the reference, pictures, 9 Vita3K routes.
- 2026-12-25T02:26+0100 #378: grown count's control counts (2,035), 0 in Vita3K with 351 and 220 full frames; thread sanitizer clean; linux32 all passed on 03651190 (sweep 5/5). But resolve on a full log costs the walk 16,390 chain steps a frame on average over the 35 levels (busy and not full: 3,827), and its effect can't be seen so far. Main takes back its yes to that commit: it leaves the branch and becomes #383 (patch kept in runs/vita/issue-378-1/keep-resolve-5e74c0c1.patch). The two proven fixes go on alone; the final commit is checked again.
- 2026-12-25T03:25+0100 #378 at c31481ea: main viewed the pictures: torn floors at 4x on develop in levels 20, 52 and 64 (10 of 35 levels have the stale read), whole with the fix. Cost in full frames 304 chain steps against develop's 178. Passed: thread sanitizer, strict at 1x, handover 0 against 4 on the 35 levels, 8 of 9 Vita3K routes. Open: strict at 2x, dark-hollow, a short grown count, the linux32 job (in line behind kh1's container, started 02:15).
- 2026-12-25T03:32+0100 #378: final report in (reports/378-1.md, c31481ea), all passed but the linux32 job, still in line behind kh1. The gate refused it at once: the report names a clean-up command (rm -rf with variable paths, the worker's own leftovers) that the permission check refused. Held as needs-owner until the owner settles it; the merge texts are ready (tmp/d-378.md, tl-378.md). Filed #384 (an overflow entry has no place in the order). #382's worker started on develop plus #378's branch: Mac measurements first.
- 2026-12-25T04:03+0100 #382 part 1 (moving camera): a hand-over set runs out at a real 4x with the budget lifted in levels 52 (9,640 of 8,192) and 53 (8,442); at 2x at most 6,252, at 48 KB 4,293; fallback counted. The order log fills with handover=4 as well (23, 32, 51, 62), so #378 is needed there. Main asked for pictures of the fallback before choosing a larger set.
- 2026-12-25T04:32+0100 #382: main decided the hand-over's sets stay at 8,192 with the counted fallback (not visible in 52 and 53; the Vita's largest draw seen fits). With handover=4 #378's two fixes take wrong corners in full-log levels from 5,101 to 4 at most. All-level comparison and pictures still running.
- 2026-12-25T04:34+0100 #382: the Vita's log already prints the hand-over's refusals each window (no new VPK needed); 31 levels at 4x have the same traces, saves and limiter values with 0 and 4. The 28 px corner is #384's gap: a hole in the order makes derive_place name the neighbour (noted there).
- 2026-12-25T05:27+0100 #382: 70 of 70 level pairs same state with handover 0 and 4; one fault found: a slit in the balloons (levels 30, 60) from D340's pin rule, two copies of one vertex of which only one is pinned. Main said yes to pinning the exact twins too, on #382's branch. It needs a new VPK for the hand-over's hardware session (the one in issue-347-1 has the slit).
- 2026-12-25T05:27+0100 #378: linux32 job on c31481ea ended with exit 0: native-draw check, ctest, all routes, sweep 5/5, every chain step checked (runs/vita/issue-378-1/keep-lx/*-c31481ea.log). Nothing left before its gate but the owner's word on the refused clean-up.
- 2026-12-25T05:30+0100 #382: the twin-pin rule runs from handover=2 on, Spyro included; 0 and 1 keep their answers (main's choice). More than half the twins aren't neighbours, so the full rule, by a hash on the pixel.
- 2026-12-25T05:53+0100 #382: the twin rule is built (b763ce5b, read by main, no changes asked); the balloons of levels 30 and 60 are whole in the pictures main viewed. Flight and boss levels: no fault seen; with 4 a yellow beam under Sparx (level 14, mode 0) is gone. Left: a slit on Spyro's head in level 34 (another cause, being traced), the 149 polygons, the 8 routes, 9 Vita3K routes, linux32 with the sweep.
- 2026-12-25T06:19+0100 #382: b763ce5b is final. The slit on Spyro's head is a face culled on whole pixels that faces the camera exactly; its fix costs a test for every culled face, so it is 385 (blocked until the hand-over's hardware A/B). In total 4 has fewer open pixels than 0 (Spyro -14%, mobys -18% over 11 levels), but more for mobys in 23, 21 and 15: 23 being traced.
- 2026-12-25T06:49+0100 #382: level 23's extra open pixels are a far object whose parts touch without a shared face (not seen in the seven frames looked at), and a visible gap at Spyro's body in level 15 (vb 7441, a face with two cut corners): both to #385. Passed on b763ce5b: 8 of 8 routes the same with 0 and 1 at 1x and 2x, thread sanitizer with 0 and 4.
- 2026-12-25T07:07+0100 #382's worker found a fault in its redraw tool (draw4.c, two corners on one pixel swapped): level 15's gap wasn't real (#385 corrected), the balloon fix holds in the redrawn pictures main viewed; all 47 frames are being redrawn. #378's pictures a to e came from the same tool: main redraws them (runs/vita/issue-378-1/redraw/redraw.sh, background task). Level 51's 103 polygons explained (mode 0's vertex table is full there). linux32 on b763ce5b is running. Disk 17 GB: the worker frees its own files.
- 2026-12-25T07:13+0100 #378's pictures redrawn with the fixed tool (runs/vita/issue-378-1/redraw): byte-identical to the old ones, develop torn, fix whole; the tool's fault only matters with handover on. #378 stands as it was, held for the owner.
- 2026-12-25T07:16+0100 #382: the beam under Sparx (level 14, vb 7718, 2x, in-between) is real with 0 and gone with 4: one glow corner placed 277 px too low, shared by two triangles; redrawn picture viewed by main. Vita3K 6 of 9 routes the same so far; the worker freed 8 GB.
- 2026-12-25T07:31+0100 Briefs written for #383 with #384's pictures (one worker, first), #384 (only if it shows) and #381; they start after #382's worker is done (the Mac is full).
- 2026-12-25T07:53+0100 #382: all 47 frames redrawn and judged again, no fault but the known head slit (#385). A new count of shared world edges found a slit in level 23's water with 4 (vb 6890): a moved corner takes a lone far point on its pixel, an older weakness of the lookup, now 386; over the first 11 levels 0 has far more such edges than 4. 9 Vita3K routes the same; linux32 sweep with 0 5 of 5, with 4 running.
- 2026-12-25T08:28+0100 #382: linux32 done on b763ce5b (build, ctest, 14 check runs exit 0; sweep 5 of 5 with 0 and with 4, read by main in runs/vita/issue-382-1/lxlogs/). Shared world edges that don't meet, 35 levels at 4x: 59 only with 4, 5,091 only with 0, 3,619 both; two causes, both older than the hand-over (level 23's tower wall at 2x has the same hole with 0 and 4, viewed by main). #386 rewritten with both causes; order after #382: #383 with #384's pictures, #386, #381.
- 2026-12-25T08:30+0100 Brief written for #386.
- 2026-12-25T09:15+0100 #382's worker is done (reports/382-1.md, read by main; b763ce5b): handover=4 holds in all 35 levels, state the same, one fault fixed (twins), #385 and #386 are older weaknesses. Its merge waits for #378's (gate script tmp/gate-382.sh, texts tmp/d-382.md, tl-382.md). The hand-over's hardware session is now issue-382-1/hw-session-382-1.sh.
- 2026-12-25T09:16+0100 #383 with #384's pictures: worker started (brief-383.md). #387 filed: the hand-over's log line should show near misses.
- 2026-12-25T09:25+0100 #383: visible at a held 4x (level 22, vb 8991: a wall's border bends for one frame, up to 32 px; viewed by main), so it stays open. Worker asked to count a version for large polygons only; levels 20, 21, 44, 52, 53, 62, S at 2x and #384 still running.
- 2026-12-25T09:36+0100 #383: over seven levels at a held 4x 270 of 21,840 pictures show it (worker's measure: over 100 px moved 4 px or more); perspective past the full log only for polygons of 24 PS1 px or more leaves 6, for 336 to 831 chain steps a full frame (today 225 to 720, full version 10,132 to 32,823; worked out from run pairs, to be confirmed by a real run). Main said yes to building it with 24.
- 2026-12-25T09:46+0100 #383 also shows at the default 2x with in-betweens (worker's counts, host): 92 pictures over 6 of 7 levels and 5 on route S; with the 24 px limit 5 and 0 left (to be confirmed). Built on its branch as 2f27e7b9; no check group run yet.
- 2026-12-25T09:47+0100 #383: 2f27e7b9 read by main, no changes asked; its five check groups and #384's pictures are running.
- 2026-12-25T09:56+0100 #384 can be seen (4x: a hole in level 52's grass, a jagged edge in level 51, one frame each; viewed by main): it stays open, issue and brief corrected, next after #383.
- 2026-12-25T10:01+0100 CORRECTION: #383's 2x counts (92 pictures, 5 on route S, 5 left) are withdrawn: the measuring copy dropped the game frames' answers at 2x with in-betweens (drawn 240 lines lower). The 4x table and pictures and the fix 2f27e7b9 stand; 2x is being measured again. Asked whether #378's and #382's tools share that check.
- 2026-12-25T10:03+0100 #378's and #382's 2x results aren't touched by #383's measuring fault: no pixel test in their stream code (ed382.py, ed382f.py, ed382g.py, diag2.py, read by main and the worker), and #382's 2x totals over 35 levels are 36,396,322 shared edges in game frames against 36,435,250 in-between (edges-table-2x.txt).
- 2026-12-25T10:24+0100 OWNER: "vita is free, run hw runs on it. clean up old wroktrees and files to clear space. and continue loop". Hardware: runs/vita/hw-1225/session.sh runs #367, #359, #382, #368, #360 in that order (log session.log), the installed eboot saved first and put back last. Clean-up: also settles #378's refused clean-up.
- 2026-12-25T10:27+0100 Clean-up done: 23 to 64 GB free (runtime/autopilot/tmp/cleanup-1225.log; the old worktrees' logs are in runs/old-worktrees-1225/). Kept: worktree same-answers (2 commits not in develop, an untracked doc). #367's Vita test couldn't start: SPYT00367 must be installed once with VitaShell. #378's gate started on the owner's words.
- 2026-12-25T10:30+0100 #359's c1 on the Vita: far land exact in all 4 checks (0 differ); near land only partly checked, the check itself reads past vitaGL's 49,152 index list over 16,384 vertices (filed #388, worker started; run it again on the Vita as hw-vh388c1 at the end of today's session).
- 2026-12-25T10:50+0100 #383 at 2x redone with a guard (worker's table; main viewed 22-9344-2x, S-13200-2x-zoom, left-52-8330): 179 pictures over the count today, 6 with the 24 px limit (2f27e7b9), none of the 6 seen; plain at a glance in level 22 only. #359 pictures on the Vita, Stone Hill (main compared 31 pairs, viewed 5): no holes, no stray triangles; clearly different pixels at most 1.3%; W clamp on and off 0.00% apart in all 31.
- 2026-12-25T10:56+0100 #359 pictures on the Vita, Twilight Harbor (main viewed 6 of the pairs): GPU land is right; at 7800 and 9000 it's better than today (today: two holes in the floor at the camera and smeared texels; view/hw-twilight-old-gpu.png).
- 2026-12-25T11:30+0100 #359 on the Vita, times (2 runs a side, spread at most 0.04 ms): Metalhead game -4.96, walk -4.08, GPU -2.04 ms (worst window 6.03 to 3.95); Artisans 60 Hz game -2.71, walk -2.68, GPU -1.73 (8.40 to 6.69), 0 late in both modes; CDRAM -5.1 to -5.5 MB. Toasty running. Go lines met in Artisans; Toasty decides.
- 2026-12-25T11:32+0100 #383 confirmed at 4x (270 to 6), comment commit 33766f9c; the fix adds 10 slightly wrong triangles in 3 pictures (hardly visible). Filed https://github.com/ShayVD/spyro-vita/issues/389 (moved corner takes another vertex's depth, there today); example added to #386. Before building #384, #386 or that one: do they still show with terrain_gpu=1 or handover=4?
- 2026-12-25T11:44+0100 #384's three pictures (52 vb 23611, 51 vb 22977, 62 vb 8855) are clean with handover=4 and with probe 128 (viewed by main); #389's 62 vb 8856 isn't. #383's fix does act with handover=4, only in level 62 at 4x (243 full of 3,339, 214 changed, none visible). Vita: another project's run (CRSH00001) got the lock at 11:28 between t1 and t2; ours waits its turn (HW_LOCK_WAIT 3 h), kh1 queued too.
- 2026-12-25T11:58+0100 #384 is plain in moving play (384-play-h4.png viewed by main; 285 of ~3,150 pictures in 51 at 4x, 47 in 62 at 2x; none with handover=4): now p2. HOLD #378's MERGE, whatever its gate says, until #383's worker answers whether develop has the same holes without #378/#379.
- 2026-12-25T12:08+0100 #378's GATE STOPPED BY MAIN (12:08; log gate-378-stopped.log): with handover=0 the stack #378/#379/#382 makes holes develop doesn't have (384-develop.png viewed by main; 51 at 4x 174 to 285 pictures, 62 at 2x 6 to 47). NOT TO BE MERGED until reworked; #382 and #383 stand on it and wait too. #383's worker splits the change, gives the mechanism and proposes a rule (nowhere worse than develop, 35 levels, 2x and 4x, every picture). Every 'today' of #383/#384/#389 was measured on the stack, not on develop: being checked.
- 2026-12-25T12:20+0100 #388's worker reported (37780331; reports/388-1.md); diff and tests read by main; gate running into reports/gate-388.log. After the merge the issue stays open for its Vita run (runs/vita/issue-388-1/hw-session-388-1.sh, after today's session). Found by it, p4, to file once #388 merged: gpu_gl.c draw() (3517, 3545) and draw_ranges() may pass up to 65,535 vertices to one glDrawArrays, past vitaGL's 49,152; the highest average seen is 23,469.
- 2026-12-25T12:20+0100 #388's first gate stopped at 'refused' on a false alarm: the report's 'No command was refused' matches autopilot.py's REFUSED pattern. Main checked the worker's transcript (39 tool results, none refused), reworded that line with a note, and started the gate again. Kit candidate: the pattern should not match 'no command was refused'.
- 2026-12-25T12:29+0100 #378's holes explained: overflow and dropped projections have no place in the order, so derive_place's a + b - o slips onto the next point. Rule approved by main ON CONDITION that no picture in the 35 levels at 2x and 4x is worse than develop: #383's worker then commits it on #378's branch as attempt 2 (report 378-2.md) and merges it up into #382 and #383. To file later: the full table (VC_MAX) in 51 at 4x, 431 visible pictures, develop has it too.
- 2026-12-25T12:34+0100 Vita queue: hw_run.sh's lock has no order (mkdir tried again after a sleep), so another project's next run can get in before one that has waited an hour (#359's t2 since 11:27). Kit candidate: tickets, as env.sh's runlock has.
- 2026-12-25T12:58+0100 #378's rule gets a third part (approved by main): a key whose own projection was dropped (table full) isn't derived; one bit a key, 8 KB, made only when a table first drops. Found by the worker's new tools/vcache_check.sh (base, new, strict reference; pixels and hidden polygons; about 70 s), which fails the first version (186 pictures worse in 51 at 4x) and passes the three parts on its default walks. All 35 levels at 2x and 4x again before the commit. Main runs that check before every vcache merge from now on.
- 2026-12-25T13:04+0100 REFUSED (#378's worker): the permission check refused writing tools/vcache_check.sh because of 'rm -f "$out/$r.0" "$out/$r.1"' (its own pipes); nothing ran. Main's answer: no removal at all (a new mktemp -d folder a run). The report carries a refused: line, so the gate stops until the owner settles it; the owner was asked.
- 2026-12-25T13:27+0100 #378 attempt 2, draft (no branch yet), against develop f5881f54 with a corrected reference (VC_CHECK=2; the old one overflowed in 51 at 4x: 574/431 and 36 to 0 are withdrawn): wrong pictures by pixels 51-4 583 to 432, 62-2 679 to 2, 52-2 591 to 0; by polygons 591 to 432, 865 to 3, 622 to 0; 0 worse by both. 35 levels at 2x and 4x running. The refused script's earlier version kept running in one child (PID 8055) until about 13:16, unknown to the worker; it removed only its own files; results unused.
- 2026-12-25T13:37+0100 #378's open question: the parent session relays that the owner typed "yes to both" there. A relay, not typed here, so the report's refused: line isn't settled yet; asked the owner to confirm here. Nothing waits on it until attempt 2 is ready.
- 2026-12-25T13:39+0100 OWNER, typed here: "yes" to 'Are you OK with the busy-picture fix (#378) going to its merge check once it's ready, with the test script rewritten so that it deletes nothing?'. When reports/378-2.md is saved, add to its refused: line: settled by the owner 2026-12-25: "yes". Covers only that: every check still has to pass; main checks that the committed tools/vcache_check.sh removes nothing.
- 2026-12-25T13:43+0100 The parent session builds develop's head (runtime/install-develop-1225/build.sh, read by main: fine) under the build lock, behind #388's gate and #383's ts2.sh, and will install it on the Vita with hw_run.sh --put-eboot (it says the owner asked for it there). For main: (1) don't commit or merge on develop while its build holds the build lock (exit 4 there), so merge #388 after it; state.md may be edited. (2) hw-1225/session.sh's last step puts back eboot-before.bin (6d98f15d), which would undo that install: once the install's log says READBACK IDENTICAL, keep the old file as eboot-before-6d98f15d.bin and make eboot-before.bin the installed VPK's eboot.bin; not before. (3) The owner was asked here whether the remaining Vita tests wait while they play.
- 2026-12-25T14:03+0100 Main stopped its own #388 gate (its ctest was still waiting for Docker; gate-388-stopped.log's FAIL is that stop) so the owner's develop build goes first, and started it again behind it.
- 2026-12-25T14:05+0100 No hold on the Vita tests: the owner's typed yes of this morning stands (the parent session relays "Keep testing"). The question here is withdrawn.
- 2026-12-25T14:31+0100 #359's t2 (Toasty, terrain_gpu=1) NOT RUN: gave up at 14:28 after 3 h behind kh1; run it again after the session (its out: logs/hw-vh359t2.out). t3 waits since. The owner's develop build is done (a434a032, eboot f1f96306, runtime/install-develop-1225); its install waits since 14:10, five projects' runs in all on the lock. Put-back file not changed yet.
- 2026-12-25T14:32+0100 Correction: the owner's install waits until about 20:10 (the parent session exported HW_LOCK_WAIT=21600). Main had read 14:41 from ps, which hides the environment of /bin/bash here (its own run shows none either).
- 2026-12-25T15:01+0100 #378 attempt 2, 35 levels against develop f5881f54: done, 0 pictures worse at 2x and 4x by pixels and by polygons (runs/vita/issue-383-1/all2.out, totals counted by main). Not on the branch yet.
- 2026-12-25T15:19+0100 #378 attempt 2: 4x 7,251 to 794 of 116,397, 2x 2,514 to 158 of 116,413 wrong, 0 worse (main's first totals had counted the three default walks twice). Commits after the native-draw check and 1x. Found on the way: test_vcache_near's memcmp over padding can fail at random (own commit on #378's branch); hand_begin rewrites s_hands' base and bytes each frame while the walk reads them (same values, by main's reading; fix on #382's branch).
- 2026-12-25T15:54+0100 The owner's develop (a434a032, eboot f1f96306) is installed, READBACK IDENTICAL at 15:53:58 (read by main in runtime/install-develop-1225/put/hw-run.txt). hw-1225/eboot-before.bin is now that eboot.bin, so the session's last step puts it back; the old one is eboot-before-6d98f15d.bin.
- 2026-12-25T16:02+0100 #359 Toasty: t3 (terrain_gpu=1) rc=0; t4 running; t2 to be run again. read-359-1.py's Toasty means are NOT fair: the route plays in real time and ends on Game Over (t1 from 20,078, t3 from 18,009), which has no land. Use runs/vita/issue-359-1/read-toasty.py RUN... (windows with 200+ terrain draws, docs/terrain-gpu.md section 3's rule). t1 against t3: game -2.79, walk -2.74 (together -5.53, go line -2.0), GPU mean -1.82, worst GPU window 8.47 to 6.04 (go line 11), late a window 3.25 to 2.00. Render thread +5.13 is waiting for the display inside the present (12300: present 0.84 to 5.14 ms, expand 910 to 447 ms; unlocked at 16200: 7.52 to 5.49). Not a verdict before t4 and the new t2.
- The Game Over screen locks at 60 late vblanks a 300 (80% speed) again: t3 from 19,500, and ap23t6, f271t1, t3, t4 before it, all without terrain_gpu. That is #198, closed without a hardware rerun of its fix (vc_lazy=0): reopen with these logs.
- 2026-12-25T16:03+0100 #198 reopened with five logs (its fix vc_lazy=0 was on in all). Outside the owner's scope of 12-22: not dispatched.
- 2026-12-25T16:06+0100 #378: the rule is committed (c6ccecec, test 1f81b70c); the committed vcache.c is the one main read at 15:35 (blob 4bfbfb90); main read test_vcache_full.c, vcache_check.c and .sh (removes nothing). Still to do: the worker's report, pictures, main's own vcache_check.sh run (its three builds need the build lock, which #388's gate holds), the gate.
- #359 t4 (terrain_gpu=0) with t1 against t3 (read-toasty.py t1 t3 t4): game 11.56 to 8.62, walk 10.65 to 7.76, GPU 6.77 to 4.92, worst GPU window 8.44 to 6.04, late a window 3.41 to 2.00. The two runs with 0 agree within 0.3 ms. t2 to be run again before the verdict.
- 2026-12-25T16:07+0100 #359's session ended at 16:06:52 (t4 rc=0; t2 the only one missing). #382's started.
- 2026-12-25T16:10+0100 #388's gate ended FAIL at 16:10: no test failed, its 7,200 s ran out while it waited in the Docker queue (the build had just ended, "no work to do"). third_party/encore-docker's queue.py is older than ENCORE_DQ_WAITLOG, so the gate counts those waits as run time ("queued 0 s"): small tool item, vendor the kit's newer queue.py. Running again as tmp/gate-388b.sh (--timeout 21600, all else the same); old log reports/gate-388-timeout.log.
- 2026-12-25T16:10+0100 main's own run of tools/vcache_check.sh on 1f81b70c (own builds, base = the worker's develop f5881f54 with VC_CHECK, issue-383-1/bin2/spyro-kd), folder tmp/vcache-check.
- 2026-12-25T16:17+0100 main's own vcache_check.sh run on 1f81b70c PASSED (tmp/vcache-check/run-Gc2fQW, own builds): 9,494 pictures, 0 worse by pixels and polygons; wrong by pixels 51-4 591 to 449, 62-2 687 to 30, 52-2 594 to 19, the worker's numbers. #382's s0 on the Vita rc=0 (16:12).
- 2026-12-25T16:23+0100 main showed vcache_check.sh fails when it should: 93018fa4 (62-2: worse 1 and 4, 51-4: worse 186 by polygons, 158 by pixels), mutant 44 on 62-2 (as 93018fa4 there), mutant 45 on 51-4 (worse 17 and 15). Mutant 45 on 62-2 passes: no moved corner behind its keys with no entry there (lists identical); the three default walks together catch all of them. d-378.md and tl-378.md rewritten, gate-378.sh takes reports/378-2.md and 21600 s.
- 2026-12-25T16:24+0100 #378: main viewed the worker's sheets (issue-383-1/view/378-cured-a, b, c, e, f and 378-left-a, b, e, f): the torn floors are whole and equal the reference; what is left looks as develop's (bent wall lines: #383's lost perspective). Asked the worker for the report now (its lx4 waits for the test lock #388's gate holds; #378's gate runs the same ctest); told it: builds through buildlock, one vcache_check.sh at a time. Vita: #382's s0, s3, s4 rc=0.
- 2026-12-25T16:25+0100 #382's picture runs (vh382s0, s3, s4) DON'T ANSWER their question: hw-session-382-1.sh has no shot_hd=1, so they saved only the readback replay (512x256, the PS1-exact picture, docs/vita-testing.md "The normal shots"), without the wobble fix or the hand-over. All 31 pictures from 6500 to 9500 are identical in 0, 3 and 4: that shows the game's own picture doesn't change, nothing about corners. The timing runs (a, t) are not affected; #368's and #360's sessions are timing only. Needed before handover=4 can be a default: the three Stone Hill runs again with shot_hd=1 shot_every=300, on a VPK with #378's final rule and #382 merged. That is beyond the approved 15 runs: ASKED THE OWNER (16:26). hw-session-347-1.sh has the same fault (never run).
- 2026-12-25T16:42+0100 #378's report in (reports/378-2.md, reported, issues-gate-378.json fresh, worktree-clean ok, merges cleanly). Holes sheets viewed: gone in all five. NOT covered by ctest: the game itself under qemu-i386 with --native-draw-check and --walk-check, where the first attempt hung: main runs it (runs/linux32/nd-378/run.sh, on the gate's linux32 build in the worktree) after the gate's PASS and BEFORE the merge; every line must be exit 0 with the Mac's counts (1,140 of 7,043; 4,633 of 20,576; 492 of 751,099). #382's hand_begin fix read: b090714d (values were always the same; now written once, relaxed atomics); TSan 17 to 0 reports at handover=4.
- 2026-12-25T16:42+0100 #382 on the Vita, Artisans, six runs, spread at most 0.03 ms: handover 0 > 3 > 4: game 10.25 > 8.87 > 8.44 ms, walk 8.37 > 6.72 > 6.45, mobys 3.30 > 2.39 > 2.15, present 2.67 > 2.73 > 1.44, 0 late in all. Toasty (t1 to t6) runs. NOT a verdict: its pictures are still missing (question to the owner open).
- 2026-12-25T16:42+0100 kh1's session asked for a 2-minute gap for its own install (the owner's words there); runs/vita/hw-1225/gap.sh holds only our next run after vh382t1 until their install2.sh has ended, at most 8 minutes (gap.log), then goes on by itself. If #382's session stands still after 16:56: kill -CONT 57870. Left-over q4.sh of #378's first worker (31694, idle since 00:52) stopped by PID.
- 2026-12-26T00:33+0100 THE MAC SLEPT from 2026-12-25 16:43:34 to 2026-12-26 00:33:03 (battery at 1%, unplugged; now on a 35 W charger). #388's gate FAILED only by its wall-clock limit (exit 124 after 29,752 s, most of it asleep, still in the Docker queue; no test ran): log kept as gate-388-sleep.log; to be run again. Vita run vh382t1 was cut in two by the sleep: don't use its numbers before the log is checked. New order: #378's gate first (it unblocks #382, #383, #381, #387), then #388's.
- 2026-12-26T01:07+0100 VITA SESSION OVER, UNFINISHED: vh382t1 broke off (no answer from the Vita, off or asleep), so session.sh ended by itself at 00:50:41; #382's t1 to t6, all of #368 and #360, #359's t2 and #388's run are still to do. NOT PUT BACK YET on the Vita: the owner's config.txt, spyro.log, pad.txt and save are ux0:data/spyro/*.hw-backup, and #382's test eboot is installed. runs/vita/hw-1225/put-back.sh waits in the background until the Vita answers (24 h), fetches t1's whole log (t1-rest.log), and only if nobody started Spyro since puts the files and the owner's develop eboot (f1f96306) back; exit 7 = somebody did: look first (by hand: hw_run.sh --restore, then --put-eboot eboot-before.bin). The rest of the runs: ask the owner first whether the Vita is still free.
- 2026-12-26T01:07+0100 The Mac sleeps with its lid closed since 00:33:58 (dark wakes of 45 s every 15 min; the owner was told). #378's gate starts by itself when the Mac is awake and its battery at 25% or more (gate-378.sh, wall-clock limit now 43200 s), then main runs runs/linux32/nd-378/run.sh, then merges; #388's gate after it. Mobile push is off in /config.
- 2026-12-26T02:01+0100 THE VITA ANSWERS AGAIN and THE OWNER'S FILES AND EBOOT ARE BACK: put-back.sh at 01:48 (restore rc=0; eboot f1f96306 READBACK IDENTICAL; config.txt compared with the backup: same; saves there). vh382t1 had gone on by itself to its end: its whole log fetched (966,792 bytes, goes on where the cut one stops) and put in logs/hw-vh382t1/spyro.log (the cut one kept as spyro-cut.log): t1 counts, no rerun. vh382t2 never started (rc 4; moved to hw-vh382t2-noanswer). Still to run after the owner's OK: #382 t2 to t6, #359 t2, #388, #368, #360. The owner's pad.txt is an old Toasty route from an earlier test (their config has no pad=). kh1's session told that the Vita is free for its install.
- 2026-12-26T08:36+0100 HOLD #378's MERGE (its gate may run): the worker found that vcache_check judges each polygon alone and can't see two neighbours part at a shared edge. Seen with #383's fix e78e421f in level 43 at 4x, vb 7720 (Sparx's glow torn; issue-383-1/view/383-43-7720.png), not with #378's rule there. The worker counts newly torn edges, develop > #378's rule > #383's fix, 35 levels at 4x and 2x and four at 1x. #378 merges only if its own new tears are 0 or explained picture by picture; the measure becomes the third one of tools/vcache_check. #383 not ready for a gate: otherwise 794 > 458 (4x) and 158 > 5 (2x) wrong by pixels, 0 worse by the two old measures, TSan 0.
- 2026-12-26T09:03+0100 #378's rule itself tears edges: 51-4 has 148 newly torn (146 whole in the reference, 59 pictures, up to 5.7 px, 107 healed); 52-4, 52-2 and 51-2 only edges the reference tears too. Its waiting gate stopped (nothing had run); the worker traces one, changes the rule on #378's branch so that neighbours decide alike, moves the third measure of vcache_check there. #388's gate (code final) waits instead for the Mac to wake (tmp/gate-388c.sh, reports/gate-388.log).
- 2026-12-26T10:22+0100 #378: cause of the torn edges traced by the worker (51-4, vb 9713: a quad with one moved corner derived it, its neighbour with that one and a dropped one can't derive and stays on the pixel) and the rule changed, uncommitted on its branch: in a frame with drops a world corner's place comes from its key alone (NameMoved's record, moved_place). 51-4: 146 torn to 0; 62-2, 52-2, 43-4, 50-4, 62-4: 0. Main read the diff: right, but the new loop also runs for #266's polygons with a corner behind the eye (Sp record up to 1,024 px off): asked for a skip or a proof, a unit test and level 14 at 4x before the commit. Then: main's own run, gate, nd-378, merge.
- 2026-12-26T11:43+0100 #378's changed rule committed by the worker (1f58e443, 3aefcbf4) and read by main: a world corner's place by its pixel key alone in a frame with dropped keys. Worker's check: 0 worse by three measures in 14-4, 51-4, 62-2, 52-2, 43-4, 50-4, 62-4, no edge torn that is whole in the reference; mutants 43 to 52 caught. Main's own run from the commit started (runs/vita/issue-378-3/own.out). Then the worker's rest of the 35 levels, ThreadSanitizer, pictures; the gate after #388's (reports/378-3.md); nd-378; merge. The Mac still sleeps with its lid closed.
- 2026-12-26T12:06+0100 #378's pictures judged by main: 51-4 vb 9713 had a clear black wedge in 1f81b70c, closed in 3aefcbf4; 52-4's 12.0 px edge is #386's (noted there), not visible; the slid edges not visible. A gap in the check: its 4x walks run --tick60, so in-between pictures at 4x were never checked; the worker runs 51, 62 and 52 that way before the rest of the 35 levels.
- 2026-12-26T12:23+0100 #378: main's own check from the commit passed (own: exit 0; 51-4 62-2 52-2 52-4 51-2 32-4: 0 worse by the three measures, every newly torn edge is in the reference too; the lines of 51-4, 62-2 and 52-2 equal the worker's). Next: the worker's 4x with 30 Hz logic, ThreadSanitizer, the rest of the levels.
- 2026-12-26T12:24+0100 Correction: there is no gap at 4x with 30 Hz logic. lod.c's scale_top holds a draw at 2x there (#261), and the worker's 51-4i lines equal 51-2's in every number. The run was stopped, no new option; the rest of the 35 levels goes on.
- 2026-12-26T12:42+0100 3aefcbf4 merged up by the worker into #382 (54746b30) and #383 (42ceabb7), unit tests and mutants pass on both. ThreadSanitizer on 3aefcbf4, 51 at 4x, handover 0: 0 reports (289,481 projections without an entry); handover 4, 62 at 2x and the control still run, then the rest of the 35 levels.
- 2026-12-26T13:01+0100 ThreadSanitizer on 3aefcbf4 (runs/vita/issue-383-1/ts4.out): 51 at 4x handover 0: 0 reports; handover 4: 3, all hand_begin's race that #382's b090714d fixes; 62 at 2x to vb 7700: 0, but before any key drops, so it runs again to vb 8870; the control still runs. #383's torn glow (43-4): one fan gets its corners from two steps, the resolved one on its pixel, the refused one at its own point (#216); proposal to come: own points first in a full frame, the limit decides only the perspective.
- 2026-12-26T13:06+0100 #383: the worker's proposal accepted (not measured yet): in a frame with a full log every polygon first gets #382's answers; one still not found and 24 px or larger gets a second pass that may add perspective only and never moves a corner; near models left out. Bar: 0 worse by three measures, 0 polygons placed elsewhere, 43-4 vb 7720 whole; the cures left and the cost in the fullest frames to be reported. If most cures go, weigh #381 first.
- 2026-12-26T13:41+0100 The Mac is awake again (lid opened, 13:41:15); #388's gate started at 13:41:18 (reports/gate-388.log). No commits on develop until it ends.
- 2026-12-26T13:42+0100 OWNER (typed here): "continue loop, vita not available atm". No Vita runs; the queue there (#382 t2 to t6, #359 t2, #388, #368, #360, three picture runs) waits until the owner says it is available. Everything else goes on.
- 2026-12-26T13:44+0100 #383's second form written by the worker as a patch (runs/vita/issue-383-1/p383/), unit tests pass with mutants 53 to 57, no game run yet; a corner that moves in the second pass stops a VC_CHECK build. The rest of #378's 35 levels starts now beside ThreadSanitizer (nice), the Mac is awake.
- 2026-12-26T13:46+0100 #388's gate PASSED (13:46:40, 313 s of tests); merging. The issue stays open for its Vita run (go: every line "0 without a pixel").
- 2026-12-26T13:48+0100 #388 merged (58984635, docs 12cbab45), worktree and branch removed, issue open with label blocked (its Vita run); its follow-up filed as #390 (gpu_gl.c's single draws past 49,152 vertices). Next gate: #378 (tmp/gate-378.sh waits for a load under 9: another project builds too); its merge waits for the rest of the 35 levels (ck10.out) and nd-378.
- 2026-12-26T13:51+0100 #378 (3aefcbf4) FAILS the edge measure in 22-4: vb 7140 and 7396, one edge each newly torn by 7.4 and 7.6 px that the reference has whole, at the top of the screen; both pictures far better otherwise (53,709 to 490 and 48,903 to 426 wrong pixels). No key dropped there: the worker's guess is the full log (resolve gives up for one polygon). Asked: trace, picture, then the place by key in frames whose log ran past its end too, measured before it is committed. The gate runs since 13:50:18 but isn't the final one. ThreadSanitizer: control 874 races, 3aefcbf4 0 with handover 0.
- 2026-12-26T13:58+0100 The gate on 3aefcbf4 passed (13:58:33, 481 s of tests; reports/gate-378-3aefcbf4.log), only as an early test: NOT merged, 22-4's two torn edges come first. The branch's head is now 67c412a5 (develop merged in by the gate).
- 2026-12-26T14:16+0100 #378, decided: it is merged as 3aefcbf4 (head 67c412a5, gate passed) once the rest of the 35 levels is through. Main looked at 22-4's torn edges (view/378-22-edge.png): no hole, cleaner than develop; 53-4 vb 9682 is the third (3.5 px, 56,827 wrong pixels to 0). Bar for such a picture: better than develop by pixels and polygons, and seen by main. The wider rule (names in full-log frames: 0 to 2 torn edges but 34 pictures worse against the reference, which is itself wrong in the four traced) goes to #386 with a second reference beside the old one, never instead of it.
- 2026-12-26T14:25+0100 #378: main looked at level 53's three pictures with torn edges (4x vb 9682, 2x vb 9674 and in-between vb 9546; up to 3.5 px): no fault to be seen, they pass. Bar reworded: not worse than develop by pixels and polygons, and seen. The rest run (ck19.out) has 0 worse by pixels or polygons in 64, 53-2, 44, 21, 11-4 so far. nd-378's container run is going; main's Mac half needed the reference build (mac2.sh).
- 2026-12-26T14:28+0100 nd-378 in the container so far: ndcheck handover 0 and 4 and the walk check exit 0, no hang, but 219 of 7,043 calls differ there, where the Mac's reference build has 1,140 (develop's 1,138): the two environments don't count alike, so the container's numbers need develop's own run there (base.sh, queued, with mac3.sh: the Mac's reference build needs SPYRO_NATIVE_MEM=OFF). The Mac's load is 40 to 60 (three projects), ours is niced and waits.
- 2026-12-26T14:31+0100 nd-378 in the container done for 3aefcbf4: four routes exit 0, no hang; differ 219 of 7,043 (handover 0 and 4), 884 of 20,576 (62 at 2x, 489 projections without an entry, so the new code ran), walk check 492 of 751,099 as before. develop's own run on the same routes started (base.sh); the Mac half is dropped (its reference build needs hand patches; the worker's numbers for 1f81b70c stay the Mac's).
- 2026-12-26T14:36+0100 nd-378: develop in the same container differs in 217 of 7,043 (handover 0 and 4) against #378's 219, the same +2 as on the Mac (1,138 and 1,140); walk check exit 0. Its 62-2 route needed #378's walk script (develop has none): base62.sh runs it. Rest run: 24 of 53 level-scales, 0 worse by pixels or polygons. Merge script ready (tmp/merge-378.sh, stops while a TODO is left; totals from tmp/tot-378.py), the full vertex table's issue text in tmp/issue-fulltable.md. #386: the worker's draft (runs/vita/issue-383-1/issue-386.txt) shows with the terrain's C stage that the wider rule's places are right in 53-4 and the reference's are not.
- 2026-12-26T14:44+0100 nd-378 done: develop in the container 844 of 20,576 on 62 at 2x, #378 884 (func_800258F0 509 to 598, func_8004EBA8 49 to 0; the Mac went 4,531 to 4,633 the same way), walk check 492 of 751,099 in both, all exit 0: this part of the merge bar is met. Rest run at 37 of 53, 0 worse by pixels or polygons, no new torn pictures.
- 2026-12-26T14:51+0100 #378's checks are through (totals recounted by main from ck9, ck10-3aefcbf4 and ck19): 35 levels at 4x and 2x and four at 1x, 246,240 pictures, 0 worse by pixels or polygons (wrong 7,251 to 794, 2,514 to 158, 69 to 2); 6 torn edges in 5 pictures, all seen by main, vcache_check exits 1 for them alone; ThreadSanitizer 62-2 to vb 8870: 0 reports with 623 dropped projections, control 874. Merging.
- 2026-12-26T14:53+0100 #378 and #379 MERGED and closed (D343, f40d764a, develop 68f81f58 pushed; the merged source equals the gated head's). Filed #391 (level 51 at 4x: the vertex table is full). Figures corrected in #383, #384, #389. #378's worktree and branch are gone; its drawing-check logs are in runs/linux32/nd-378/{head,develop}. Next #382: its gate now, the telling walks (ck12.sh) after it.
- 2026-12-26T15:06+0100 #382's gate: PASS (15:06:12, 697 s of tests; reports/gate-382.log, branch head 02751fac = 54746b30 plus develop with #388). Left: the worker's walks (ck12.sh), then tmp/merge-382.sh 02751fac once TODO-WALKS in tmp/dec-382.md is filled.
- 2026-12-26T15:08+0100 #386: the count is in and posted there: of the 39 polygons the wider rule was marked worse for, the terrain's own C stage has the wider rule's place in 28 (to 0.01 px), the reference's in 0, and lacks the face in 11 (one spot in level 62). Try variant N first (the renderer's named place in every step), with a second reference. Order: #382's walks (ck12, building on 02751fac), #383's second form, then #386.
- 2026-12-26T15:22+0100 #382's walks (ck12.out): handover 0: seven lists equal 3aefcbf4's byte for byte. Handover 4, new against develop's code with 4: 0 worse by pixels or polygons; 354 edges newly apart by 1.0 to 1.5 px (under one PS1 pixel), 5,416 closed. The script's reference runs with handover 0, so its columns say nothing about the hand-over. Asked before the merge: one edge traced, the widths of the closed ones, 21 sheets. Found: 51-4 has 449 wrong pictures with 0 and 12 with 4, no key without an entry: noted in #391; #383's telling walks also with handover 4, to see whether #383 is still worth it then.
- 2026-12-26T15:44+0100 #382: the 354 edges traced by the worker: none is a common edge of two faces (the check pairs corners by pixel; hk382.out: both ends the same point 0, one 65, none 289); of the 5,416 closed 1,831 are real. Main looked at the sheets of the widest three in 14-4, 52-2, 43-4, 62-2, 50-4 and at the largest other differences (51-4's and 62-4's crops have no differing pixel, by the worker's count): nothing to be seen. Merging 02751fac.
- 2026-12-26T15:46+0100 #382 MERGED as D344 (bdb7ebec, develop 4824dd1e pushed); it stays open and blocked for its Vita runs. Worktree and branch gone. #383's worker measures its walks with handover 4: 51 at 4x has 0 wrong pictures left there, the other level-scales follow.
- 2026-12-26T15:50+0100 #383 measured with handover 4 in base, new and reference (ck20.out, 24,937 pictures): 0 wrong pictures left in the eight telling level-scales, against 671 with 0 (#383's first form would leave 445). So the second form isn't run: #383 waits for the hand-over's Vita verdict, like #391. The worker still runs the other 22 level-scales. #386 started (brief-386.md, variant N, second reference).
- 2026-12-26T15:52+0100 #381 step 1 started (worker a1b60b7769ba0cf2c, look only, at most 2 heavy processes, no source changes): is the portal horizon's kink still there after D343, and can it be seen in motion?
- 2026-12-26T16:16+0100 handover=4 is right where today's default is wrong: of 674 land polygons placed 4 px or more apart the terrain's C stage has 650 at 4's place, 0 at 0's (hoc.out, hojt/). Main looked at view/ho-land-1.png and ho-land-2.png: 52 at 2x vb 8238 is a visible slit in the grass with handover 0, whole with 4. ck21: 794 and 158 become 1 and 0. #383's text posted, labelled blocked (waits for the hand-over's Vita verdict). #386's main question is now whether the renderer's name in every frame cures this with handover 0.
- 2026-12-26T16:33+0100 #391 labelled blocked with #383 (both wait for the hand-over's Vita verdict); #383's worker entry removed, its branch 42ceabb7 and worktree kept. #386's worker runs the terrain stage's 674 polygons and 22-4, 53-4 on variant N; #381's looks at the other home worlds' portals. For the Vita a new VPK is needed after #386: spyro-vita-382-1.vpk has #378's second version.
- 2026-12-26T16:41+0100 #386, decided by main: the worker's "grid rule" (a corner takes the renderer's named place, also over a lone entry on its pixel, when two of the polygon's other corners prove by the frame's order that it is a piece of that grid) instead of variant N: of the 650 land polygons with a verdict it puts 650 at the stage's place with handover 0 (develop 1, N in every frame 333); over five walks 13,370 right, 9 wrong, 1,631 fit both, 110 without a face. It changes 7 to 31% of ordinary pictures and costs a lookup for land quads, so: behind a switch, default 0, until a Vita run of all four (handover 0 and 4, rule 0 and 1). Asked before the long run: slits at T-junctions counted in the picture, the 9 and the 8 left over explained, chance matches, lookup counts.
- 2026-12-26T17:20+0100 #386's worker has the grid rule and its switch uncommitted in its worktree (src/platform/vita/main.c added to its files and to the issue) and counts slits (hol3); #381's still looks at the home worlds' portals. No reports yet; nothing else could start without crowding the Mac (load 17 to 26, other projects).
- 2026-12-26T18:02+0100 #386: grid_corner= (VC_GRID_CORNER, default 0) written, uncommitted. Main looked at view/cases-1, cases-2, open-1: the rule closes 52-2 vb 8238's slit, straightens 43-4 vb 9269 and 62-4 vb 8856 (#389's case; handover 4 alone doesn't), closes 23-2 vb 7540's hole. handover=4 ALONE opens visible slits at 23-4 vb 6890 and 63-4 vb 9440, both closed with the rule on too: 4 should not become the default without it. The worker found and fixed its own hole in 51-4 (1,489 px opened, now 0; 677 closed). Asked: opened pixels split by the terrain stage, and how often 4 alone tears.
- 2026-12-26T18:08+0100 #381 step 1 decided by main from the strips in runs/vita/issue-381-1/pics: the fault shows in motion. Stone Hill portal, fl-6708-6713: the horizon rises toward the pillar at 6708, 6710, 6711 and is straight at 6709, 6712, 6713, with handover 0 and 4 alike; the portal's edge also has notches (6710, i10-6539, off-h50), so a cut corner takes another point's place as well as its depth. Step 2 is to be planned (cause, smallest change, cost) before any source change, in sky_clip_hand.c and cyclorama_hand.c if possible: vcache.c stays #386's until its merge. #386's worker counts on (load 15, disk 52 GB).
- 2026-12-26T18:09+0100 #386: open-1's five spots by the terrain stage: of 912 opened px 518 were today's spill, 178 the stage has land (123 of them one row of an edge-on strip's outline, 11 a slit), 216 neither. 12-2 vb 8894 is cured too, but hidden behind nearer ground. Main has seen open-1 to open-4; asked for the stage's answer on open-2 rows 3 to 6 (a wall loses a band there) before the commit, and slits opened against closed per level-scale.
- 2026-12-26T18:15+0100 #386 form settled (main saw view/open2-stage.png and slit-1.png): the wall band at 22-4 vb 7127 is today's spill (moved corner 0.00 px from the stage's with the rule, 89.2 px today). Corrected count over the eleven largest opened spots: 2,661 px opened, 2,464 a spill gone, 197 land in front (outline), 0 slits; the 11 slit px of the note before came from a fault in the count. The worker commits now; the 35-level run carries the slit count, telling walks first.
- 2026-12-26T18:17+0100 #381 step 1 reported and accepted (comment on the issue, body updated): the fault shows in motion, handover 0 and 4 alike: horizon up to 6 rows off at Stone Hill vb 6710/6711 and exact in the pictures round them; 712 of 8,136 frames over 1,000 px off, 374 with handover 4. Decided: a list of the sky clipper's own corners, read by one test in psx_vcache_poly, behind a switch, default 0 until a Vita run. Worker a1b60b7769ba0cf2c resumed for part A (the list, no file of #386's; brief-381-2.md); part B after #386's merge.
- 2026-12-26T18:54+0100 #386 committed on its branch (b24005f6), its level run is going; main read the diff: no fault found, two questions sent (quads taken with only unknown corners in a full table; the range of the name's place back). #381 part A: a first commit (9223a420) and its tests in work. Load 40, mostly other projects; 49 GB free.
- 2026-12-26T19:30+0100 #386, 7 of 12 telling walks in, handover 0: the rule moved 5,650 points; the terrain stage has 5,544 at the rule's place, 0 at today's, 3 both, 54 of two minds, 49 open. 0 pictures worse against both references; with the rule off every stream equals develop's (handover 0 and 4). Quads taken with only unknown corners in 51-4's full table: 1,054 moved, 1,053 right, 0 wrong. The name's place back is always 4, 6, 8, 16 or 18. No code change needed. #381's linux32 build held our build lock for 30 minutes while queueing for Docker behind kh1: asked to give it up (part A needs no container).
- 2026-12-26T19:49+0100 #381 part A reported (d3e9697f): the sky clipper's own corner list behind VC_SKY_CUT, default 0; 22,320 pictures of two scans the same by hash with 0; 312,775 portal-sky polygons all answered with 1; 50 unit checks, 15 + 3 mutants, sanitizers clean; 355 KB on the Vita, only with the switch on; no linux32 run yet. Decided: the fallback place is the clipper's own pixel (at most 1.29 px off the line, the outline is pushed 2 px out), not its own fraction (up to 7.3 px inside, 47 corners could show as notches). Worker resumed for that; part B after #386's merge.
- 2026-12-26T20:07+0100 #381 part A's second commit 5ad12d11 accepted: fallback corners on the clipper's own pixel, 0 of 5,078 over 2 px off the line (77 before), furthest inside 1.05 px; 58 unit checks, 18 + 5 mutants, sanitizers clean; 22,320 pictures the same by hash with 0. New and not looked at: 1,243 of 312,775 polygons fold over, 94 of them over 1 px thick. The worker makes those pictures and part B's now with a throwaway reader.
- 2026-12-26T20:33+0100 #386's numbers accepted (b24005f6, 3a467063), 12 telling level-scales, rule 0 and 1 at handover 0 and 4: rule 0 is develop by hash; slits opened 27 pictures/57 px, closed 574/33,577 at handover 0 (27/56 and 428/31,412 at 4); 10,973 points moved, 10,775 at the rule's place by the terrain stage, 0 at today's; 0 worse against both references by pixels, polygons and shared edges. Main has seen the four sheets. handover=4 alone still opens slits and thins Spyro's crest (62 at 4x vb 8931, noted on #385): not a default without grid_corner. Filed #392 (rim corner) and #393 (near pieces, blocked). Left: ThreadSanitizer, drawing check, ctest, 58 level-scales; the gate starts beside the walks. vcache.c is frozen on that branch, so #381 part B can start from it.
- 2026-12-26T20:44+0100 #381: pictures of part A seen by main (p40-fallback-kink, folds-1-3, w30-worst, on-the-line-rest). The old faults are gone in all six worlds (Stone Hill's horizon at most 0.2 rows from exact, today 6.2); folds only overlap. The pixel fallback of 5ad12d11 bends the portal's edge up to 6 rows (Beast Makers 12108, 12111): replaced by the pixel moved onto the outline's line (3,955 corners, all 0.00 px off in the trial). Pictures that differ from exact over nine routes: today 122 of 278, on the line 23, and in the 14 of those looked at the reference is the crooked one. The worker does that change and then part B, from #386's branch at 3a467063 (vcache.c frozen there).
- 2026-12-26T21:29+0100 #386: ThreadSanitizer 0 reports in three runs (control 316), the drawing check the same counts with the rule 0 and 1 at both hand-overs. The walk check differs in 22,970 packets with the rule against 492 without: the worker has to show that each is a corner the rule moved before the gate starts. The other level-scales run with all2.sh (four hosts instead of seven, the same comparisons, 51-4's 12 hashes the same); 10-4 took 2,177 s and 11-4 420 s at a load of 30. The gate starts beside them, the merge waits for all 70.
- 2026-12-26T21:51+0100 #386: report in (reports/386-1.md), branch at b5f0e8c8 (docs only over 3a467063). The walk check's 22,970 are explained and accepted: its reference reads copies of the packets, for which the cache doesn't know the renderer; with the packets' own addresses told the count is 0. 44 corners in 19 of the rule's quads changed without being moved by it: they stay in place and only gain a better depth, accepted. Filed #394 (p3, outside the scope: the checks should pass the addresses). 22 of 70 level-scales in, all clean, about 2.5 hours left. The gate starts now; the merge waits for all 70.
- 2026-12-26T22:29+0100 #386: gate: PASS at 3242d5c4 (b5f0e8c8 with develop merged in; reports/gate-386.log, ran 2,197 s). NOT merged yet: 11-4 counts more shared edges torn than healed (167/119, h0), at hand-over 4 also 14-4, 20-4 and 21-4; the worker judges every counted edge by the terrain's stage. And 23 of 70 level-scales are in. Level 12 at 4x vb 9137: a blue spike of ground into Spyro today, gone with the rule.
- 2026-12-26T22:29+0100 #381: steps 1 and 2 committed (b07679aa on #386's 3a467063), the pictures accepted by main. With sky_cut 0 all 40,070 pictures are develop's by hash, with 1 only the portal sky changes; Stone Hill's horizon at most 0.2 rows from exact (today 6.2). Left: linux32, 7 of 336,056 shared sides on Beast Makers torn by about a pixel, --render-ctx-check's differences on the Mac against develop, 8 routes, Vita3K. Its gate comes after #386's merge.
- 2026-12-26T22:48+0100 #386: the shared edges are answered, all counted ones judged by the terrain's stage: of 294 newly torn at 4x in 11, 14, 20 and 21 (h0) 249 were never a common edge, 29 are torn by the rule in 15 pictures (no slit, no hole; pictures seen by main), 16 not decided. Cause of 12 of them: two corners on one pixel count as two proofs, filed as #395 (p3, blocked on grid_corner's Vita run). No change to vcache.c, the gate's pass stands. The merge waits for the other level-scales (new counting tool). Level 12 at 4x: a blue wedge over the meadow for 54 pictures in a row today (vb 7579 to 7632), gone with the rule.
- 2026-12-26T23:22+0100 Vita: the owner had develop 8b317dbb installed through the parent session (program only, about 23:22, not started; eboot.bin SHA-1 2a7ce4b33f9e1ca2ebc707bd0d5b4cbf63bc4447, 4,170,214 bytes, read back identical; runtime/install-develop-1226/). That is now the version to put back after a test session, no longer runs/vita/hw-1225/eboot-before.bin; fetch the installed one again before any session. No yes for a test run: the Vita queue still waits for the owner here.
- 2026-12-27T00:02+0100 #386: 51 of 70 level-scales in (all 35 levels at 4x): 0 pictures worse against both references, 0 slits opened in the new ones, a few edges really torn without a slit (54-4 1, 11-2 2, 20-2 10). #381: linux32 build, this change's tests, five host checks and the full ctest exit 0, --render-ctx-check 0 differences in all ten renderers there; the sweep with 0 and 1 runs. The Mac's differences are the check's own: filed as #396 (p3, outside the scope).
- 2026-12-27T01:31+0100 #386 MERGED (07e5be2a, D345), behind grid_corner, default 0; gate: PASS at 3242d5c4. All 70 level-scales: 0 of 232,810 pictures worse against both references, 90,385 px of slits closed in 1,923 pictures, 159 px opened in 30; 46 edges really torn by the rule, none with a slit. #386 stays open, blocked for its Vita run; #389 and #384 closed. Filed: #397 (p3, a slit beside clipped ground, there today), #398 (p3, the Mac host crashes on loading a save state). The worker's last job: ten pictures with handover 4 alone (for #385). #381 merges develop now, its sweep with 1 runs, then its gate.
- 2026-12-27T01:37+0100 #381: ready at 0b3c5b0a (develop with #386 merged in; code as at b07679aa). linux32: build, 37 tests, full ctest and the sweep with sky_cut 0 and 1 pass; --render-ctx-check 0. Its gate starts now. Before the merge: the window capture at vblank 1300 that differs with 1 explained, the 8 routes at 2x, Vita3K's other five routes.
- 2026-12-27T02:51+0100 #381: gate: PASS at 9930afe1, merged as D346 (sky_cut, default 0), open and blocked for its Vita run; worktree and branch removed, linux32's logs in runs/vita/issue-381-1/lxout. New #399 (p1): with the wobble fix on (the default) pieces of near ground are missing at the picture's edge (SplitLast drops by whole-pixel midpoints; 108 of 2,725 pictures of level 25 at 2x): worker a2a92bd15a71edc4b counts it over the levels and proposes the fix, then gets a worktree of its own. #387: worker a298bea4b9fcd5282, the only one on vcache. #362: new evidence (Vita3K, opening film, vb 1096, 7 of 11 runs). Then: a new VPK from develop for the Vita queue.
- 2026-12-27T03:35+0100 #387: ready at 102ec07d, diff read by main: the hand-over's log line gains the most entries, ranges and pool words of a set and the refusals by limit; answers develop's at handover 0 and 4; linux32 ctest 222 passed, 8 skipped (the report's "230 of 230" counts the skipped ones); Vita3K shows the line. Level 52 at 4x: 157 refused, all entries. Its gate starts now. #399: the count is still running.
- 2026-12-27T04:30+0100 #387: gate: PASS at 90ea206d, merged (9ca409a5) and closed: the hand-over's log line shows how full a set got and which limit refused; no decision of its own, a line under D344. #399's count corrected: level 25 at 2x has 103 pictures with a hole (640,274 px), not 108; SplitLast's drop is 411,706 px of it, 161,908 are open without the wobble fix too, the rest is the depth pairing of a split point (vcache.c). 25-4 vb 7225 and 51-4 vb 8914 with handover 4 are the same drop. Running: worker a2a92bd15a71edc4b, the count at 1x and 2x and the proposal; then its own worktree. The new VPK for the Vita queue waits for #399.
- 2026-12-27T04:48+0100 #399 counted at 1x with the defaults (35 levels, 105,037 pictures, 16:9): 3,455 pictures (3.3 %) have a hole of 100 px or more, 19.5 Mpx; the trial of SplitLast's rule closes 1,611 of them (12.0 Mpx, 1,547 whole), 1,813 are the original's own (6.7 Mpx), about 0.84 Mpx have another cause: new #400 (p2: the depth pairing with near corners left on whole pixels, together, after #399). The rule approved by main (a split point is off a side only when both ends of its edge are): worker a2a92bd15a71edc4b, worktree spyro-vita-issue-399, brief-399.md; its worktree of #386 stays until the trial host isn't needed. The ten hand-over pictures posted on #385: nothing against handover 4 but lines 1 px high.
- 2026-12-27T05:23+0100 #399: the rule is in env_hand.c (e13bd9cb), diff read by main; unit test over 1.45 million pieces, six mutants caught; with the wobble fix off 88,349 environment draws in 11 runs are develop's, 0 differ. 2x, 35 levels: 3,471 pictures with a hole (3.3 %), the rule closes 12.1 of 19.7 Mpx, 1,550 pictures whole, 6.8 of the 7.6 Mpx left are the original's own. src/game/render_ctx_check.c added to its files (the check only). Now 4x, the sweep, Vita3K.
- 2026-12-27T06:47+0100 #399: 4x with the final build, 35 levels: 3,097 of 104,967 pictures with a hole, the rule closes 7.5 of 14.7 Mpx, 825 pictures whole; of the 7.1 Mpx left 3.6 are the original's own, 3.4 more in level 61 (#400). A build that drops nothing closes not one pixel more (14 levels at 1x). ThreadSanitizer: no report in the renderer, 3 in the control. linux32: --render-ctx-check 0; full ctest one failure of 237, savestate_globals, which wants the new array named: tools/savestate_globals.py added to its files. Left: Vita3K, terrain_gpu=1, 60 Hz, the sweep. Its gate also waits for the owner's answer about a refused removal of a 24 KB folder (asked 05:36).
- 2026-12-27T08:59+0100 #399: finished at c70d6c2a, report and decision text read by main: ctest 229 passed, 8 skipped; the sweep 5 of 5; Vita3K 789 of 796 shots the same, the other 7 by the draw distance (the same with it held); window captures of level 61 show the hole gone; the distance shown changes in 0.7 % of the draws of 19 of 70 level-scales. Its gate has NOT run: the report has a refused command (a removal of the worker's own 24 KB folder, nothing ran), which only the owner can settle; asked since 05:36. #400: the same worker, part A (look only), worktree spyro-vita-issue-400 on #399's branch. #386's worktree and branch and #383's build/ removed.
- 2026-12-27T09:09+0100 #399: the owner settled the refused removal in chat ("Yes, go ahead"): its gate starts now.
- 2026-12-28T09:13+0000 #399 merged as D347 (gate: PASS at 017a7837 on 12-27 11:26, the refused removal settled by the owner). It stays open and blocked: its cost on a real Vita isn't measured. D344 and D345 have what the ten hand-over pictures showed. #401 filed (p1): grid_corner and sky_cut on by default, the owner's wish as the parent session passed it on; the owner's own word in this session is asked before its merge. #400 part A goes on.
- 2026-12-28T09:41+0000 #400 part A read and decided by main: the last split's pieces take their corners' 3D places by name, also behind the eye (trial: level 61 at 1x 832,917 > 3,761 px missing, 0 opened; one picture of 21,107 worse, 888 px); the scale from the renderer (env_hand.c in the Files), a switch with default 0. #402 filed (p2): whole polygons with a corner in the wrong scale. The worker is on #401 now, then #400 part B.
- 2026-12-28T09:42+0000 #401: src/platform/pc/main.c and pc.h added to its Files: the PC's config.txt doesn't know grid_corner and sky_cut yet, so a 0 line would do nothing there. The walk checks run with both rules off, as with handover (#394 has the rest).
- 2026-12-28T10:11+0000 #401: first commit 6680551c read by main (one place for both defaults, a 0 line wins, PC and PS4 read the lines); tools/host_checks.sh added to its Files. Its checks run. The Mac is at a load of 33, mostly other projects'.
- 2026-12-28T12:24+0000 #401: its cover count is mended (a reading fault of its first version, only 12-4 and 51-4 ran with it, both again); #399's and #400's tables don't use it. The 4x tables hold the game's own pictures only, no in-between ones: said in D347 now. develop doesn't compile for the PS4 since e3f01de7 (#357), a cast missing in env_hand.c: goes along with #401 as its own commit.
- 2026-12-28T12:26+0000 #401: the owner said yes in this session ("Yes, both on"): grid_corner and sky_cut on by default for everyone in develop once #401 passes its checks and its gate, before their speed is measured on a Vita. handover stays 0.
- 2026-12-28T12:31+0000 #401: 72c64d2c mends the PS4 build (one cast; the Vita's objects the same byte for byte, the PS4 package builds). D345 says now what the terrain's vertex stage couldn't judge at 4x and 2x. The Linux builds wait in the Docker queue behind kh1's; Vita3K's routes run.
- 2026-12-28T15:14+0000 AIM FOR A RELEASE (the owner's answer "Aim for release", passed on by the parent session on 12-28): #400 and #401 are the last fixes, no other is taken on unless it blocks the release. Then: a release candidate from develop, ONE request to the owner for the remaining Vita tests, the defaults (terrain_gpu, handover, #400's switch), the owner's own playthrough, then main, the release and the bounty claim, each only on the owner's own yes here. #402 is p3 now, after the release. No blocker known; #362 is to be looked at on a real Vita. docs/bounty-claim.md brought up to date (still a draft, nothing sent).
- 2026-12-28T16:18+0000 #401: the walks of all 35 levels at 2x and 4x are done (missing ground closed 99,458 and 132,741 px, opened 0 and 9; the 9 can't be found in the picture); report and decision text read by main, good; two additions asked (ckchk.py's widened limits, h64.out's exit 2 = only the object comparison). LEFT: mutants 48/49/51, env_hand's linux32 object, the sweep: all wait for Docker behind kh1's job kh1-linux136, whose docker client runs without a container (kh1's session told, not touched). Disk was at 15 GB: 1,901 old screenshots in finished run folders written again with compressed data (same pixels, runs/vita/PNG-COMPRESSED.txt) and the largest old lists gzipped, about 2.8 GB; nothing deleted. The release's Vita session script drafted: runs/vita/release-1/session.sh (DRY=1 prints its 18 runs; rc.vpk and the routes for levels 61 and 52 missing). After #401's merge main adds grid_corner and sky_cut to docs/pc-build.md line 39.
- 2026-12-28T16:19+0000 CORRECTION: kh1's job kh1-linux136 is NOT stuck. It runs in the second colima VM, kh1fast, which a plain docker ps doesn't show (DOCKER_HOST=unix://$HOME/.colima/kh1fast/docker.sock docker ps); kh1's session expects it to end between 16:30 and 16:35, and its next job (about 35 minutes) queues behind ours.
- 2026-12-28T17:08+0000 #401 at b5030821 (two tests mended, mutants 48/49/51 caught, env_hand's objects compared): the sweep's five rows passed with the macOS build in 10 minutes (the mutant caught); on linux32 only the owner's row runs again, because the worker stopped its own five-row run after hours in the queue. Accepted for #401 (no level transition changes); the RELEASE CANDIDATE gets the full five-row sweep on linux32. tmp/docs-401.py puts dec-401.md's notes into D345 and D346 at the merge (tried on a copy). Prepared for the release: runs/vita/release-1/session.sh (23 runs, DRY=1 prints them) and read.py (same numbers as read-toasty.py on #359's logs), a draft of the release notes in build/release-next/release-notes.md.
- 2026-12-28T17:09+0000 #401 handed back at b5030821 (report 401-1.md; the sweep's owner row on linux32 exit 0). Its gate starts now; the gate runs all 242 tests on the merged code, which the worker hadn't after its two test repairs. The same worker begins #400 part B with the step that doesn't need #401: does a GPU clip a negative depth.
- 2026-12-28T17:23+0000 #401 MERGED as D348 (a1376c6e, docs 635a1ad3): gate: PASS at fc731426 (12 minutes; 243 of 243 tests passed, 185 of them mutants that were caught); the merged code equals the gated code. grid_corner and sky_cut are on by default; handover, terrain_gpu stay 0. #386 and #381 stay open and blocked for their cost on a Vita (run A against B in release-1/session.sh). develop's PS4 and linux64 builds compile again. Next free decision number: D349. NEXT: #400 part B (worker a2a92bd15a71edc4b, first the negative depth on a GPU), then the release candidate.
- 2026-12-28T17:55+0000 #400 part B: a corner with a negative depth is cut rightly by the Mac's GPU and by Vita3K with persp=1 (runs/vita/issue-400-1/pc/gpu.png, looked at by main: the wall in level 61 is straight), and persp=0 subpixel=1 ruins the picture (s6.png). Main's decisions: the pieces go through #375's hand-over (no ring, no names in the tables); near_split= (default 0) counts only with persp=1, tested at start on the Vita; linux32/main.c is in the Files; an extra split only while the last list has room (the original has no bound); one run shows whether terrain_gpu=1 already mends it. 61-1: 830,643 to 1,487 px missing, 52-2: 2,877 to 1,554, 23-2 unchanged, 0 opened. Left: the 35 levels, the tests, the report.
- 2026-12-28T18:57+0000 Tick: the Mac is awake but busy (load 25: Crash's Vita3K, kh1's container, #400's walks at nice 10). #400's worker: tests and docs written, not committed yet, 35 levels at 1x running. The release candidate's builds are one script now, runs/vita/release-1/rc.sh (setup, then all: both VPKs, the PS4 fpkg, the PC's three, linux32's ctest and sweep, each step skipped when done for the commit; it publishes and installs nothing); not run yet, it waits for #400. Checked for it: all 6 PS4 shaders have a binary for develop's sources, the PC images are in the kh1fast VM. Disk 14 GB: our four build folders of issue-378-3 removed (rebuildable from 3aefcbf4), 174 old files over 4 MB gzipped (runs/vita/gz-1228.txt); what is left is other projects' and Docker's images.
- 2026-12-28T19:11+0000 #400: the 35-level check found that near_split=1 opened gaps where the original drops near pieces (level 25 up to 63,600 px in one picture); mended in env_hand.c (such a piece is judged again in 3D). Seven levels at 1x: missing 2,579,534 to 946,883 px, 0 opened away from an edge. FOUND: with terrain_gpu=1 the wall in level 61 is straight without near_split (Vita3K, one run each), so near_split only matters while terrain_gpu is off. Main's decisions: near_split needs persp=1 AND subpixel=1, stays 0 by default; the scope is closed (narrow lines accepted); another KIND of fault = #400 waits until after the release. Trial builds of the RC's native parts (unsafe VPK, PS4 fpkg, VPK) run at develop 1ac936ed in spyro-vita-rc, only to find a break early.
- 2026-12-28T19:46+0000 Trial builds at develop 1ac936ed: the safe VPK, the unsafe VPK (their eboot authorities are right) and the PS4 release fpkg (two clean builds the same) all exit 0; the PC builds wait for the Docker queue (#400's tests go first). The Vita session's script is complete as a draft: level 52 is left out (grid_corner=1 closes its slit, reports/386-1.md), REHEARSE=1 runs the same list in Vita3K, a real run needs owner-yes.txt with the owner's own words. film1, p12 and a1 rehearse now. A test of that guard by starting the script in its real mode was refused by auto mode, rightly: the guard is checked by reading only, never by a plain start. #400: committed at 19174adb, its long runs are under way.
- 2026-12-28T19:55+0000 Rehearsal in Vita3K with the trial build (develop 1ac936ed): film1, p12 and a1 all end with rc 0 (25 to 150 s each), read.py reads a1's log (8 windows). Looked at by main: level 12 at 4x has no wedge (vb 7330, 7360). The film at vb 1096 shows #362's fault in the window with today's defaults: a piece of the sign lies on the snow; the CPU's picture of the same vblank has clean snow. Still only ever seen in Vita3K, so the session's three film runs decide whether it holds up the release. psh, d1 and tb rehearse now.
- 2026-12-28T20:06+0000 Rehearsal, second part: psh, d1 (terrain_gpu=1) and tb (Toasty in real time) end with rc 0 (114, 148, 350 s); read.py reads them all (8, 8 and 21 windows). Stone Hill's horizon is level in all six pictures (main looked). The full list again with the RC. Next: #400's hand-over; the PC builds wait for a quiet Mac.
- 2026-12-28T20:44+0000 The PC trial builds (develop 1ac936ed): Linux on ARM exit 0; WINDOWS FAILS TO COMPILE (terrain_gl.c names a variable near, a macro in windef.h; broken since #359): #403, p1, it blocks the release (the PR to main builds Windows); fixed by main on fix/403-... (b3780f89, a rename), built next, then its gate. Linux x86-64 stopped once with "Illegal instruction" in a Python step under Rosetta: tried again now. #400 goes on.
- 2026-12-28T22:08Z #403 merged (gate PASS, 22:04:57; no decision number): the Windows version compiles again; the Linux x86-64 build is good too (second try; the "illegal instruction" was the emulation). #400 handed back at 9bd37a29 (259 tests, 35 levels at 1x and 4x, 0 pixels opened), its gate is next. VITA SESSION since 22:01Z on the owner's typed "vita is free for testing now" (runs/vita/release-1/session.sh, 192.168.1.11): p12 and p61 with near3.vpk (9bd37a29) launched but never wrote a log, no crash dump; a434a032 (a1) runs. Being looked at: a build that does not start on a real Vita blocks the release.
- 2026-12-28T22:18Z #400 merged as D349 (gate PASS): near_split, 0 by default. #393 goes with it. Both stay open until the Vita's own wall pictures (hw-rel-wall0 to 2, this session) are looked at. VITA SESSION: p12 seen (no blue wedge on the real GPU, #386), p61 and p614 done; the first two starts at 22:02Z never wrote a log, the same build started at 22:08Z (cause not known).
- 2026-12-28T22:36Z VITA PICTURES, all ten runs seen by main, build near3.vpk (9bd37a29): p12 no blue wedge (#386); p61, p614 no hole (#399); film1 to 3 the same by SHA-1, no piece of the sign on the snow (#362 is Vita3K's only); psh a level horizon (#381); wall0 smeared, wall1 (near_split=1) and wall2 (terrain_gpu=1) straight (#400), the GPU cuts corners behind the eye rightly. #400 and #393 closed. The speed runs go on (a1 was done at 22:05Z).
- 2026-12-28T22:54Z OWNER typed (22:46Z) "you do 1 and put the build on my vita": 1 = set the defaults, build the release version, run all tests on it; then install it in place of their version and see that it starts. The Vita's first speed runs (Artisans, one each): terrain_gpu=1 with handover=4 game 10.42 -> 5.70 ms, walk 8.69 -> 3.70, GPU 6.89 -> 5.15. #404 filed (p1) and given to the worker: both on by default on the Vita, and the two checked together, which was never done over the 35 levels. Toasty decides (about 23:40Z).
- 2026-12-28T22:52Z OWNER typed (about 22:49Z) "i want to play on my vita now, so put the new build on now, and stop any hw tests": session stopped by main (c2 cut off, kept as logs/hw-rel-c2-stopped; its files put back). NOT RUN: c2, b2, a2 and all of Toasty (ta tb tc td te tb2). INSTALLED on the owner's Vita, READBACK IDENTICAL: near3's eboot.bin 508708882c74 (develop f734608d's program: near_split in, terrain_gpu still 0 by default; runtime/install-develop-1228), config.txt unchanged (PAL disc, handover=4), saves there; the owner started it at once. NO Vita runs until the owner says it is free again: Toasty has to be asked for. #404 goes on on the Mac.
- 2026-12-28T23:18Z OWNER typed "continue loop with testing on vita3k only for now": no real Vita runs. #404 step 1: 7 of 35 levels at 1x, no fault of the two together; an older fault in terrain_gpu=1 fixed on the branch (cdafb7c6: a list without GPU terrain goes out in its own order); tests/walk/ added to its Files; handover stays on with a texture filter (its own conditions are met). Toasty with both on ran to its end in Vita3K. A read-only review of the fix and the release texts runs.
- 2026-12-28T23:36Z THE REVIEW (5 readers, 5 sceptics, read-only; runtime/autopilot/runs/review-1228) found two things that block the release: a bug report's folder holds a save state with the disc's data (129 of 150 blocks in WAD.WAD) and the README asked players to post it: #405, README corrected at once; CI builds the VPKs with vitaGL r1574 (vitasdk:latest), every test here ran with r1488: #406 (pin v1.2.2's image; the tag must be SPYRO_APP_VER). For #404: GPU land stays off for good after two attract demos (terrain_frame returns NULL when nobody took two meshes; read, to be reproduced), the portal face's corners, no GL run of cdafb7c6 yet: given to its worker, Files widened (present.c, terrain_mesh.c, psx_gpu.h). #407 (p3, after the release): WOBBLE FIX doesn't hold for players who had one of v1.2.2's two rows on; it is in the notes' Good to know. README, SETUP, bounty-claim and the notes draft corrected with the wording both readers confirmed.
- 2026-12-28T23:36Z THE VITA'S REMAINING RUNS are planned anew (runtime/autopilot/vita-release-tests.md, NOW): every speed run so far had dd_budget=0, which holds the land at 2x; MAX with dd_budget=auto goes to 4x and was never measured with terrain_gpu=1. Seven runs, about 50 minutes, instead of the nine left: Toasty base and both on (twice each), Toasty as a new player and as the owner has it, Ice Cavern. Needs the owner's yes.
- 2026-12-28T23:40Z One worker has #405 and then #406 (brief-405.md; worktrees spyro-vita-issue-405 and -406). docs/vita-testing.md and docs/translation-log.md stay with #404's worker: their lines for these two come in the reports, main pastes them. GitHub refused a push once with "fatal error in commit_refs_rules"; the same push went through 20 s later.
- 2026-12-29T00:12Z #404: the fault after two attract demos reproduced (no GPU land 2,400 vblanks into Artisans, no line in the log) and fixed on the branch (ce7e0638, read by main: a hidden logic draw builds no mesh; test with mutant 28). Both on at 4x: 284 of 146,570 models in level 52 and 1,882 of 132,966 in 53 find no room in the hand-over and are looked up as before; the sizes stay. #405's first two commits are on its branch.
- 2026-12-29T00:20Z Toasty in Vita3K (runs/vita/v3k-toasty, develop f734608d): both on, terrain_gpu=1 alone and handover=4 alone played it to vblank 21,000 (result=stop, 5 windows of play, no crash, no mesh refused). With both off the run never reached Toasty: at vblank 11,400 the overloaded Mac had the game outside a level, the menu refused the warp and stayed open until the time limit (3,000 s, holding Vita3K's lock); not repeated, both off is develop's default and has the gates' routes. run.sh printed rc=0 for it (the exit code was read after a $(date)); repaired. For the new Vita script: a run counts only when its log has "where: TOASTY", and it ends when the warp is refused.
- 2026-12-29T00:45Z #406 finished on its branch (04eb7ef6; report and diff read by main: CI's two Vita jobs name v1.2.2's image by digest, build_vpk.sh stops when a library isn't the notices' version, the tag has to be SPYRO_APP_VER, the draft waits for all 8 jobs; 12 mutants caught): its gate runs. #404: the defaults are in a commit of their own (0d22ab80), pictures of the portals with the GPU's land in them say both on is the better of the three; GL run, F and G left. #405: three commits, its Vita3K runs go on.
- 2026-12-29T02:42Z #406's first gate ended after 7,200 s with "timeout" and ran no test: spyro's vendored queue.py doesn't tell the gate how long it waits for Docker, so the wait counted, and each of the three steps queued anew behind other jobs while the gate held the build lock. Now commands.host_tests takes the Docker queue once for the same three steps, and tmp/gate.sh N starts a gate only when both locks are free (--timeout 28800; a container still ends after tools/tc's 7,200 s). Taking Encore's newer queue.py is for after the release.
- 2026-12-29T02:42Z #404: save states load across the two settings on the Vita build in Vita3K (same settings and crossed from the title screen, 31 of 31 shots the same as the control's, checked by main; from a game-over screen and in play in level 61 with both on; the last one, both on to both off in play, is repeated after the Mac's GPU timed out before any level). On the 64-bit builds a load in a new run crashes: #408, older than #404, no release had those files.
- 2026-12-29T02:42Z Pieces with another texture in Vita3K's window (runs/vita/release-2/eye): 12 of 21 runs with atlas_cpu=1, 0 of 10 with 0. Likely Vita3K losing a CPU write between its copy of the atlas and its page protection; not proven: eye/diag.sh (a test build, never for a release) runs, its outcomes are in runtime/autopilot/vita-release-tests.md.
- 2026-12-29T03:05Z #404, the portals' faces (level 30 at 1x, 484 to 493 pictures with a face in view, recounted by main): gaps of 4 px or more in 75 pictures with both off, 69 with handover=4, 55 with terrain_gpu=1, 41 with both; of 8 px or more in 1, 2, 3 and 12, the deepest 8.0, 8.0, 8.1 and 12.0 px; the longest run 4, 4, 5 and 4 shown pictures. Main's rule (no run over 2 pictures) isn't met, so: a small fix in a commit of its own, only if the trace shows #381's cause for the face (its cut corners looked up by their pixel); conditions fixed before the numbers (sent to the worker, in tmp/loop-details.md); else one setting off or the owner's choice. The Vita's VPK waits for it. Save states: every crossed load passes on the Vita build in Vita3K (the last one too, 21 of 21 shots the same after the load).
- 2026-12-29T03:24Z The pieces with another texture in Vita3K's window are Vita3K's own (runs/vita/release-2/eye/diag.sh, outcomes fixed beforehand): with a test build that writes one texel back with its own value after each decode 6 of 6 runs are clean, without that write 7 of 10 are not. Vita3K copies the atlas and protects its pages only afterwards, so a CPU write in between is lost; the Vita's GPU reads the atlas in place. The Vita session gets two picture runs instead of four, about 55 minutes in all; another texture there would still block the release.
- 2026-12-29T03:24Z #404's gaps at far portals: the wobble fix takes no exact place more than 8 pixels from the clipper's (vcache.c hk_place) and the face's first cuts lie far outside the portal, so one end of a side stays behind and the side runs askew (200 of 206 wrong corners in the worker's trace; the other 6 by another point on the pixel). All four settings have it. A remedy is worked out on paper before any code. #405: its replays end in a mismatch, a report with both settings off is replayed as the control; not #349's words.
- 2026-12-29T03:31Z #404, the portals' faces: the fix is approved by main on paper numbers (level 30 at 1x: gaps of 4 px or more 75 to 2, of 8 or more 1 to 0; level 10 at 1x 8 to 0, at 4x 10 to 1; no overlap). Each corner of the face keeps which sides of the outline and of the picture it lies on and gets its place from those, not cut by cut; behind sky_cut, nothing in the vertex table's rules changes. Paths added to the entry and the issue. The proof is pictures with the arch in them: the paper tool measures against the outline the rule uses. Then a review that tries to break it, and the sweep again.
- 2026-12-29T03:37Z #405 is accepted by main at 7e5f0ed4 (report, decision text and diff read, self-test passes); only the linux32 verdict of its control is left, in the Docker queue. Its replays with terrain_gpu=1 differ in 3 to 35 single pixels (the tool says NOT REPLAYED EXACTLY), all else it can compare is the same. The other big difference is the Vita's: a report made as the inventory opens draws the older picture again with today's textures (replay() in gpu_gl.c, as old as the save states). Both are filed for after the release. #405's gate starts once #406 is merged, so that it tests the two together.
- 2026-12-29T04:48Z CORRECTION for #404's portal gaps: the worker's counter was wrong with terrain_gpu=1 (the land 240 lines off in every second logic picture; the port's own pictures are right), so the numbers for both settings on and for terrain_gpu alone, and with them the reason for a fix ("both on has deeper gaps than both off"), don't stand. Both at 0 and handover=4 alone stand. All ten walks are counted again, without and with the fix (8f0a3ffc on the branch, a checkpoint); main then decides whether the fix goes into this release. With both at 0 the built fix takes level 30's 75 pictures with a gap of 4 px or more to 0, level 10's 8 to 0.
- 2026-12-29T04:48Z #405's control is through: with both settings off both reports replay the same on linux32 (exit 0). Save states on linux32 (#404): the loads differed from the saver only because the test's button script doesn't rewind with a load; with the same buttons a load is the same as the saver in all 699 lines (macOS host, runs/vita/release-2/pad-proof). The run counts again on #404's final commit.
- 2026-12-29T04:48Z The gates of #406 and #405 now queue for Docker first and take the build and the test lock only at their turn (runtime/autopilot/tmp/gate.sh): before, a waiting gate kept every build of ours waiting.
- 2026-12-29T05:12Z #404: the corrected counter passes its check on all ten walks (a portal is seen in the same pictures but for level 30's cracks one pixel wide and a few in level 10), recounted by main. Without the fix both on has fewer gaps than both off but deeper ones (8 px or more: 21 pictures against 6; deepest 12.0 against 9.1), nearly all in level 30: the fix of the portals' faces goes into the release if both on passes all ten walks with it. Both off and handover alone pass with it but for one picture (level 50, 8282 in between: 17 pixels in the top two rows, the same in every setting, before and with the fix), a named exception.
- 2026-12-29T05:37Z #404: with the fix of the portals' faces (8f0a3ffc) all four settings pass all ten walks, recounted by main from the 40 count files: no gap and no overlap of 4 px or more, deepest 3.0 and 1.0, but for the named exception (level 50, 8282 in between; its reason corrected: the clipper's polygon there has no height). Window grabs of the Vita build in Vita3K, level 30, both on, 31 pairs without and with the fix: the arch's open foot is closed, nothing outside the portals changed. A review of the fix's code by four readers and four verifiers runs. Still open: the other settings' and levels' grabs, 4:3, PAL, sky_cut=0 to the byte, linux32's tests, the sweep, the polygon comparison over 35 levels.
- 2026-12-29T06:29Z #406 is merged (D350): gate PASS (tests ran 1,796 s), a release is built with the tested libraries and only from a tag that is the version. cmake/version.cmake still says 01.22: it has to say the release's version before the tag. The image named by digest and the draft step run for the first time at the release PR and the tag. #405's gate is next.
- 2026-12-29T06:29Z The review of #404's fix (four readers, four verifiers, 15 findings, all confirmed) found nothing that blocks the release or has to change before the merge; the rare cases and test gaps are #411, for after the release. Level 20's portals aren't flat and no counted walk saw one: they are counted before the merge.
- 2026-12-29T06:31Z #405 waits for the owner, not for work: its gate refused to start because the worker reported one refused command (a cleanup of its own run folder with rm -rf and a shell variable, stopped by the built-in safety check; nothing deleted, nothing rerun, no code depends on it). Asked in the session; the issue has needs-owner. On the owner's yes: their words with the date on the report's line, the label off, the gate again.
- 2026-12-29T06:47Z #404's full linux32 run found one failure so far, pres_link: its tool doesn't follow a file's static functions (outline_area, called by psx_sky_face_end), so it says "not found". Main reproduced it on the Mac, and a copy that follows statics passes (129 functions, 214 outside names, none writable): the program stays 8f0a3ffc's, tests/pres/ is in the entry for the tool's correction with a mutant.
- 2026-12-29T07:01Z #404's walk past level 20's portals: two of main's conditions FAILED as worded (4x: a gap in five pictures in a row, 1x and 4x: gaps of 8 px or more, up to 18.4, at the portal to 22 with a point behind the eye). Main read the counts: the same to the tenth without the fix and with both settings off, no picture is worse with it. Accepted as a second named exception, in #411. The outlines that aren't flat were never in view: neither shown nor ruled out.
- 2026-12-29T07:01Z #404's full linux32 run: 2 of 275 failed, both faults of tests: pres_link (its tool didn't follow static functions, b1fe5803) and vcache_sky (its triangle is the wrong way round, last run before the program's last change). The program stays 8f0a3ffc's.
- 2026-12-29T07:22Z #404: the save state test on linux32 (sl32) failed because its loaders don't get the tour's Cross in level 25's flight results (main checked the traces: the same up to there, 580 lines); it is repeated with that button. PAL walks with the fix: nothing of 4 px or more. Head fe6da0eb is 8f0a3ffc's program, tests and comments corrected. Mac tests: 193 passed, 3 walk_synth not run there (linux32 only).
- 2026-12-29T07:22Z rehearsal of the Vita session in Vita3K with 8f0a3ffc's program: e1, t5, t6 run to the end with #404's defaults, pictures whole; t7 still running. The release candidate's build name has to be the commit's (an old build folder keeps the first configure's).
- 2026-12-29T07:27Z rehearsal done: e1, t5, t6 and t7 run to the end in Vita3K with 8f0a3ffc's program and #404's defaults. It found a fault of the results reader (read.py stopped at t5, whose log names no draw distance at NORMAL), fixed and tried with seven runs. Vita3K is the worker's again.
- 2026-12-29T07:37Z #404: ThreadSanitizer names one flag of #357 (s_noted); harmless by reading the code (worker and main), left for #411 because the fix would change the measured program. The polygon comparison of 23-4 and 32-4 isn't clean yet: main set the rule before the counts (tmp/loop-details.md). Passed: the three linux32 checks, pres_thread=0, two of the sweep's rows, the PS4 and macOS builds. Head c3c07205.
- 2026-12-29T07:59Z tick: #404's checks run on: four of the sweep's five rows passed on the Mac, the PS4 and macOS builds too; the 32-bit sweep row holds the Docker queue (since 07:32), the repeated save state test and the corrected tests wait behind it. The nine Vita3K routes against develop have begun. No answer from the owner on #405 yet.
- 2026-12-29T08:24Z #404: a fault of the new default found by reading the Vita's renderer: a late present in the middle of a list loses the ground's depth, the rest is drawn over the ground for one picture. Main's decision: it blocks the release (late presents are common on a Vita), fixed in #404 in src/platform/vita only, proved by a forced case first. ThreadSanitizer's six variables are harmless on the Vita by reading (#411). The Vita3K runs are repeated with the new program, the host results stay valid.
- 2026-12-29T08:58Z tick: #404's fault with late pictures is counted in Vita3K (4 of 4,342 lists), the forced case and the fix are being built. The sweep on the Mac is complete (four rows passed, the mutant caught); its 32-bit repeat of one row was too slow (stopped, the same as the Mac's for 286 of 638 events) and comes back as the whole sweep, last in the Docker queue. No answer from the owner on #405 yet.
- 2026-12-29T09:11Z tick: #404's fault is seen in forced pictures (a wizard in front of the tower that should hide him); in play the emulator cut 2 of 4,342 lists, not 4 (2 were forced). The fix is being checked. Three small tests failed in the 32-bit container because their samples lack the game's compiler flag; being corrected. The Vita session gets a third picture run that reaches a level, about 60 minutes now.
- 2026-12-29T09:48Z tick: #404's fault at the same moments: a late picture right after the ground lets the sky cover half the level for one picture, an upload lets objects show through walls. In play the emulator cuts 4 lists a run, all by uploads. The fix is under review (three readers) while its pictures are taken. The save state test on linux32 passed (four combinations). Disk 15 GB, 18 after sharing and compressing our own finished runs.
- 2026-12-29T09:55Z THE OWNER: "Yes, both" (typed here): the gates of #405 and #404 may run and each is merged into develop if it passes, although a safety check refused one command in each. #405's gate goes into the Docker queue now; #404's waits for its fix, its tests and the Vita session, which is asked separately.
- 2026-12-29T10:08Z tick: the review of #404's fix is done (three readers, no blocker); its pictures are the uncut ones in 15 of 15, forced late pictures cut no list any more. Three small changes are being made (a held picture is shown right after the list, a counter of lists without the ground's depth, the kept-back number). #405's gate waits in the Docker queue, third.
- 2026-12-29T10:30Z tick: #404's fix is committed on its branch (b9b39de2) after two reviews; its counter for the Vita is proven (2,053 of 2,053 damaged lists counted without the hold, 0 of 4,125 with the fix). Its emulator runs wait for the PC builds; #405's gate comes after one more job in the Docker queue.
- 2026-12-29T11:00Z MERGED #405 (e54370c7, D351) on the owner's "Yes, both": gate: PASS, ctest 252 of 260 passed, 8 skipped, 0 failed. A bug report holds no save state any more. Left for the release: #404 (its fix b9b39de2 is on the branch; emulator runs, the sweep on linux32, the polygon comparison, the Vita session).
- 2026-12-29T11:05Z #404: develop with #405 is merged into its branch (42982f6e) and its final program is built (final2.vpk, a30bd541). t5 to t7 in Vita3K: no list lost its ground's depth, 108 pictures kept back in t7 with nothing forced. The sweep on linux32 is in the Docker queue. The Vita session's reader counts late pictures now.
- 2026-12-29T11:13Z THE OWNER FREED THE VITA ("vita is free for testing now", typed about 11:09Z). The release session runs on it since 11:12Z with #404's final program (final2.vpk a30bd541, eboot fc6e397b): e1 e2 e3 t1 to t7, about 60 minutes, runtime/autopilot/runs/vita/release-2/hw.out. Their eboot.bin (508708882c74) and config.txt are saved there in before/ and the eboot goes back at the end.
- 2026-12-29T12:07Z THE VITA SESSION IS OVER (11:12 to 12:06Z, final2.vpk a30bd541): ten of ten runs count and every rule written before is met: both settings on take 11.8 ms less a vblank (game + walk), the GPU's worst window 6.1 ms, late vblanks 42 a run against 139, late pictures 19 against 1,176, no list lost its ground's depth, the pictures are right. The owner's eboot.bin and config.txt are back (read back, identical). Open for #404: a rare fault of terrain_gpu=1 (camera inside a wall: it covers part of Spyro), counted next by a rule set before; the sweep on linux32; the polygon comparison; the report.
- 2026-12-29T12:23Z The independent check of the Vita session holds its verdict on speed and pictures (the gain is 10.5 ms, not 11.8: a wait was counted twice) and found a cost the rules didn't measure: terrain_gpu=1 makes each respawn, level change and pause 0.12 to 0.17 s longer and the sound cuts out about 0.1 s (#412). The owner is asked: fix it before the release or after. Also filed: #413 (single wrong pixels), #414 (measure the display queue).
- 2026-12-29T12:25Z #404's wall fault counted by the rule set before: Spyro hidden in 0 of 14,072 lists over four routes, so a known difference (on #411). Open for #404: the sweep on linux32 (since 12:11Z), the polygon comparison, docs corrections, the report. The owner's answer on #412 is open.
- 2026-12-29T12:37Z The owner, typed: "After the release" on #412 (the stall and sound gap at respawns with terrain_gpu=1): no fix before the release, the first one after it; the release notes name it.
- 2026-12-29T12:58Z #404's sweep on linux32: us_1x and pal_1x passed; the three rows with both settings on are too slow under qemu (the ground in software with x87 maths; 17 min before, over 3 h now). gpu_soft.c gets SSE maths on linux32 only, higher limits, and all five rows run again in the same Docker slot. The polygon comparison passes for level 32.
- 2026-12-29T18:50Z PAUSED on the owner's word; the hand-over is autopilot/next-session.md. #404's sweep on linux32 passed (five of five rows on 7aabae46, 14:35Z). Its worker ended early (API error), its branch is clean at 7aabae46. Left for #404: the polygon comparison of the other levels, the SSE pixel tests, the report, the gate. Nothing of ours runs.
