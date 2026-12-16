# Decisions, part 4

Decisions from D286 on; D1–D102 are in [decisions.md](decisions.md), D103–D161 in [decisions-2.md](decisions-2.md), D162–D285 in [decisions-3.md](decisions-3.md). Record each decision with its date, what was chosen, and why.

### D286. The Vita reads its pad and touch panels through Encore's platform interface (#284, #251 step 3, 2026-12-16)

- **Why:** #251 (owner, 2026-11-26) moves the Vita build onto Encore's platform interface one area per PR, in the PC's order (D247); input is step 3.
- **Chosen:**
  - `src/platform/vita/pad.c` calls `enc_input_poll` once a poll (each vblank and each menu picture), then `enc_pad_read(0)` and `enc_touch_read` for both panels. SDL2's game controller and the direct `vpk_touch_read` calls are gone from it; `vpk_tap_poll` still judges taps.
  - The front-touch tap is the port's `ENC_BTN_MENU`; a backend's own `ENC_BTN_MENU` press counts as one (Encore's Vita backend sets none today). With gpu=0 the pad starts the interface itself (`enc_start`), since `video.c` starts it only for gpu=1 (#307 moves the start into `main.c`).
  - **Same stick bytes as before:** SDL2 2.32.8's Vita joystick passed each byte through a smoothstep curve and held back changes within 409 of the first value until the stick moved once. Encore's sticks are linear, which would change 249 of 256 bytes, so `pad.c` rebuilds SDL's curve and axis start from Encore's raw bytes (`curve_init`, `sdl_axis`). Linear sticks are an owner question (#309; the curve is kept meanwhile).
  - **Gap G17:** Encore's Vita backend reads `sceCtrlPeekBufferPositive(0)` and leaves L2/R2/L3/R3 and the analog `l2`/`r2` at 0. `pad.c`'s `gap_ext` takes them from `sceCtrlPeekBufferPositive2` (port 1, then 0) as SDL did, so a PS TV DualShock keeps them. The Encore fix (`enc_vita.c` reading `Positive2`, no API change) is #308.
- **Checked:** Vita build clean; against develop, 3 of 400 stripped objects differ (`pad.c`, and build stamps in `main.c` and `savestate.c`); `.text` +582 B, `.rodata` +192 B, `.bss` +1 KB. Vita3K, 8 routes against `base-e603aaa`: 685 shots identical (`shots_cmp` 0/0/0), toasty60's menu test passes. A tap pad (centre tap, second tap, hold, edge tap) gives the same menu sequence and shots on develop and the branch. Host ctest 45/45; `noassets` passes. Runs in `runtime/autopilot/runs/vita/issue-284-1/`.
- **Not checked:** SELECT+START in a run (pad scripts are ORed in after `vita_menu_filter`; the path is unchanged by reading); real sticks, real touch and a PS TV on hardware. `enc_input_poll` now runs on the game thread while video runs on the render thread, against Encore's one-thread rule; harmless today (suspend handling only touches atomics and an unread event queue).
- **Also:** Vita3K's SDL audio backend crashed every run on this Mac (CoreAudio -66681, then an access to 0x0), old VPKs too; the loop's Vita3K runs now use a config with `audio-backend: Cubeb` (`V3K_CONFIG` in `runtime/autopilot/env.sh`).

### D287. The Vita starts Encore's platform interface once, in `main.c`, and the boot panels read the pad through it (#307, #251, 2026-12-16)

- **Why:** D277 planned one start in `main.c`. After D286, `video.c` started the interface for gpu=1 and `pad.c` for gpu=0, and `panel_wait` (the boot panels: no shader compiler, no disc) still read SDL's game controller.
- **Chosen:**
  - `main.c`'s `enc_start()` calls `enc_platform_init` once on the main thread, right after `SDL_Init` and before the boot panels, the pad and the video, with either renderer; Encore's `vpk_log_*` hooks move there with it. `pad.c`'s `enc_start` and `video.c`'s `enc_up` are gone; gpu=1 checks `enc_platform_info()` and fails as before if the start failed. With gpu=0 a failed start leaves no pad, and the panels wait as they did with no controller.
  - `panel_wait` polls `enc_input_poll` + `enc_pad_read(0)` once a vblank for X, O or Start (`ENC_BTN_SOUTH | ENC_BTN_EAST | ENC_BTN_START`); a button held from the start still doesn't count, and `frames>0` still times out.
  - `SDL_Init` no longer takes `SDL_INIT_GAMECONTROLLER`: SDL is now only gpu=0's video and, for mixer below 3, audio (#314 drops that too).
  - SDL's Vita joystick used to set `sceCtrlSetSamplingModeExt` (wide analog), which G17's `sceCtrlPeekBufferPositive2` (`gap_ext`, D286) reads, so `vita_pad_init` now sets it itself. Encore's G17 fix (#308) should set the Ext mode too; then this line goes with `gap_ext`.
- **Checked:** Vita build clean. Gate: host tests 1,843 s ok, `noassets` ok. Vita3K, 8 routes against `base-e603aaa`: 685 shots identical (`shots_cmp` 0/0/0); toasty60's menu test passes. gpu=0 title against develop: 5 shots identical. The no-disc panel with `frames=120`, gpu=0 and gpu=1: times out the same on develop and the branch. Runs in `runtime/autopilot/runs/vita/issue-307-1/`.
- **Not checked:** a real press through a boot panel (pad scripts load after the panels); a PS TV's L3/R3/L2/R2 on hardware.
