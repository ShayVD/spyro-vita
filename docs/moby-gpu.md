# Mobys, Spyro, shadows, glows, particles and the sky on the GPU: the design (#373)

**Status:** a design in progress. Nothing here is built. First version: hardware times and what the code shows; counts, order and steps follow.

## 1. What each class costs today

Hardware logs, real Vita, 16:9, 60 Hz logic, wobble fix on, 4x draw distance asked for. Each cell is the mean, then the worst 300-vblank window, in ms a vblank on the game thread ("vita draw").

| | Artisans, `logs/hw-vh354a3f`, 8 windows | Stone Hill, `logs/hw-vh354s3f`, 5 windows | Toasty and back, `logs/hw-vh259t4`, 31 windows |
|---|---|---|---|
| Terrain | 4.07 / 5.91 | 6.53 / 7.41 | 3.55 / 5.61 |
| Mobys | 3.31 / 4.51 | 2.58 / 3.40 | 2.84 / 4.22 |
| Spyro | 0.74 / 0.81 | 0.78 / 0.80 | 0.76 / 0.97 |
| Shadows, flame, glows | 0.29 / 0.37 | 0.21 / 0.25 | 0.26 / 0.34 |
| Particles | 0.06 / 0.08 | 0.08 / 0.12 | 0.08 / 0.26 |
| Sky with portal skies | 1.10 / 1.49 | 0.78 / 0.89 | 0.95 / 1.07 |

## 2. OpenPete doesn't draw these classes on the GPU either

Read at f5ec9f6f: only terrain comes from GPU buffers. Mobys, Spyro, shadows, glows, particles, flame and the sky are transformed in float on the CPU and handed on as screen triangles (`openpete_native_scene_add_tri`, called from `moby.c`, `player.c`, `shadow.c`, `shadow_player.c`, `glow.c`, `flame.c`, `cyclorama.c` in `games/common/renderer/`). Its moby vertex stage (`core/rhi/shaders/moby_stage.glsl`) is used only by a diagnostic readback (`core/renderer/native_moby_gstage.c`).
