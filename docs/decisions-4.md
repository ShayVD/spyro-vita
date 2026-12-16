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
