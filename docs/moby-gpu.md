# Mobys, Spyro, shadows, glows, particles and the sky on the GPU: the design (#373)

**Status:** a design (D338). Its hand-over is built (#375, #376, #329, #380: `handover=1` to `4`), and **`handover=4` is on by default on the Vita since #404 (DNNN)**, with `terrain_gpu=1`; `handover=0` in `config.txt` turns it off. On the PC and the PS4 it stays 0. Step 1, the level sky (#377), isn't built. The Vita has measured `handover=4` alone (Artisans) and together with `terrain_gpu=1` (Artisans, Toasty, Ice Cavern): `docs/terrain-gpu.md`, section 6. Below, "off by default" and "not measured yet" are what was true when each part was built. It follows `docs/terrain-gpu.md` (#340).

Each claim is marked: **read** (in code or a document), **measured** (hardware log or host count, named) or **inferred** (my estimate). No speed gain here is proven.

## Short answer

| Class | Put it on the GPU? | What to do instead or as well | Expected gain, game thread + walk, ms a vblank (inferred) |
|---|---|---|---|
| Level sky | **Yes, first** | One static mesh, one draw, drawn where its packets are now | 0.6 to 0.8 + 2.5 to 2.8 |
| Mobys | **Not now** | Hand each corner's exact float place to the walk with the face | 1.0 to 1.3 + 0.8 to 1.2 |
| Spyro | **No** | The same hand-over; a cheap first test of it | 0.2 to 0.3 + 0.4 to 0.5 |
| Shadows, flame, glows, sparkles | **No** | The same hand-over, for correctness more than speed | 0.1 to 0.2 + 0.1 |
| Particles | **No** | Leave as they are | none |
| Portal sky | **No** | Hand-over for #347, or leave | none, except for the flight into a portal |

- **Order isn't what stops mobys.** The PS1's order fits in a depth value (section 4).
- **What stops them** is the amount of data rewritten every vblank, the vertex count on top of the terrain's, and the draw count in Vita3K (section 6).
- **About half of these classes' game-thread time is the wobble fix's bookkeeping,** not drawing (section 1). The hand-over removes most of that without a new draw, vertex or buffer on the GPU.

## 1. What each class costs today

### On the game thread (measured on the Vita)
Settings: 16:9, 60 Hz logic, wobble fix on, 4x draw distance asked for. Each cell is the mean, then the worst 300-vblank window. Source: the "vita draw", "vita draw kb" and "vita draw vc" lines.

| ms a vblank | Artisans, `logs/hw-vh354a3f`, 6,600–8,700, 8 windows | Stone Hill, `logs/hw-vh354s3f`, 7,800–9,000, 5 windows | Toasty and back, `logs/hw-vh259t4`, 11,700–20,700, 31 windows |
|---|---|---|---|
| Terrain, for scale | 4.07 / 5.91 | 6.53 / 7.41 | 3.55 / 5.61 |
| Mobys (culls, all kinds, HUD models) | 3.31 / 4.51 | 2.58 / 3.40 | 2.84 / 4.22 |
| Spyro | 0.74 / 0.81 | 0.78 / 0.80 | 0.76 / 0.97 |
| Shadows, flame, glows, sparkles | 0.29 / 0.37 | 0.21 / 0.25 | 0.26 / 0.34 |
| Particles | 0.06 / 0.08 | 0.08 / 0.12 | 0.08 / 0.26 |
| Sky with portal skies | 1.10 / 1.49 | 0.78 / 0.89 | 0.95 / 1.07 |
| Level sky alone ("sky main") | 0.90 / 1.16 | 0.77 / 0.88 | 0.94 / 1.06 |
| Whole game thread | 10.77 / 13.33 | 12.17 / 14.09 | 9.44 / 12.22 |
| Walk, core 1 ("vita parse") | 9.93 / 12.58 | 10.34 / 12.67 | 10.26 / 15.09 |

| Mean a vblank: KB, wobble-fix records | Artisans | Stone Hill | Toasty |
|---|---|---|---|
| Terrain | 24.3, 1,888 | 28.7, 2,991 | 19.3, 1,697 |
| Mobys | 12.6, 1,179 | 9.7, 926 | 12.1, 1,028 |
| Spyro | 6.5, 232 | 7.2, 242 | 6.9, 239 |
| Shadows, flame, glows | 1.3, 46 | 0.9, 46 | 1.1, 44 |
| Particles | 0.4, 27 | 0.5, 36 | 0.4, 34 |
| Sky | 12.8, 398 | 11.4, 337 | 11.8, 382 |
| Polygons, all classes | 1,556 | 1,550 | 1,451 |

**Portal sky** is about 0.2 ms in Artisans (sky minus "sky main") and 0.01 ms elsewhere. While flying into a portal it takes about 1.7 ms (`logs/hw-vh354s3f`, window 6,900: 2.40 less 0.72).

### On the walk (inferred)
The log times the walk as a whole. This splits it by each class's share of polygon corners, from the KB above and the host's bytes and corners a polygon:

| ms a vblank | Terrain | Mobys | Spyro | Shadows, glows | Sky |
|---|---|---|---|---|---|
| Artisans | 3.7 | 2.4 | 0.9 | 0.2 | 2.7 |
| Stone Hill | 4.6 | 1.9 | 1.1 | 0.2 | 2.5 |
| Toasty | 3.4 | 2.6 | 1.1 | 0.2 | 2.8 |

**The sky is 27 to 30% of all polygons on these routes** (inferred from the KB). Once the terrain has left the walk it is the largest class there, or level with the mobys.

### Half of it is the wobble fix (measured)
`logs/hw-ap23a1` (fix on) against `logs/hw-ap23x1` (`persp=0 subpixel=0`), same Artisans route. Only these two windows are shown because their KB agree, so both runs drew the same things.

| ms a vblank, on / off | Window 8,100 | Window 8,400 |
|---|---|---|
| Mobys | 2.57 / 1.32 | 2.24 / 1.17 |
| Spyro | 0.73 / 0.40 | 0.72 / 0.41 |
| Shadows, flame, glows | 0.34 / 0.08 | 0.23 / 0.06 |
| Sky | 0.82 / 0.43 | 0.80 / 0.42 |
| Walk | 6.90 / 2.05 | 5.92 / 1.76 |

- A projection recorded at once cost 1.28 to 1.40 µs (`docs/vcache-core2.md`). These logs predate `vc_fast_rec=7` (D281), which took about 0.6 ms a vblank off the whole record.
- **These runs turned off two things at once:** the exact places (`subpixel`) and the perspective-correct drawing (`persp`). The hand-over replaces the filing and the lookup, not the perspective work, so not all of this difference is there to win. No log separates the two; step 2 measures it.
- The cost is a table keyed by screen pixel: the game thread writes each vertex into it, and the walk looks each corner up again on another core.

## 2. Counts we didn't have (measured on the host)

**How:** a throwaway counting build of the macOS host, 16:9, 60 Hz logic, 4x asked. Routes to Toasty, Stone Hill, Dark Hollow and a portal, plus a tour of 35 levels (39,915 draws). Patch, scripts and logs are in the run folder (section 11). The HUD's own list isn't walked, so HUD models have object and vertex counts but no polygons.

| Mean a draw | 35 levels | Toasty | Stone Hill | Dark Hollow | Worst 300-draw window |
|---|---|---|---|---|---|
| Regular moby polygons | 276 | 379 | 131 | 265 | 647 |
| Specular and metal moby polygons | 80 | 5 | 50 | 184 | 545 |
| Lit moby polygons (gems and the like) | 34 | 40 | 20 | 17 | – |
| Spyro polygons | 142 | 164 | 173 | 145 | – |
| Shadow polygons | 19 | 29 | 18 | 21 | 40 |
| Glow and sparkle polygons | 6 | 7 | 8 | 6 | 20 |
| Particle polygons | 1 | 1 | 1 | 2 | 18 |
| Sky polygons | 393 | 458 | 489 | 405 | 860 |
| Objects: regular, specular, lit | 14.0, 2.0, 4.6 | 7.6, 0.1, 5.1 | 8.8, 1.8, 2.5 | 11.5, 3.2, 2.6 | 28, 9, – |
| Moby face corners before culling (regular + specular) | 3,643 | 4,062 | 1,990 | 4,994 | 6,840 in the tour; route H 6,277 regular and 5,322 specular, maybe not in one window |
| Spyro face corners before culling | 1,063 | 1,236 | 1,293 | 1,111 | 1,293 |

- **Semi-transparent moby faces hardly exist:** under 1 regular, 3 specular and 1 lit a draw.
- **Two frames blended:** 7.3 of 29 objects a draw (HUD models included). Per-frame face replacements: 0.2 a draw.
- **Near:** 0.02 objects a draw have a vertex closer than H/2, where D327's rule applies.
- **The fogged sky** (`func_8004F000`) was never drawn on any of these runs. It belongs to transitions and cutscenes in `gamestates/draw.c`.

## 3. The data

| | Mobys: regular, specular | Lit mobys | Spyro | Sky |
|---|---|---|---|---|
| Model | Animated: one packed word a vertex, or a half-word delta from the vertex before; high- and low-detail face lists | Static, 3-byte vertices | Body, head and tail, each with its own frame and matrix, delta-packed | Static sectors, one word a vertex, triangles only, no texture |
| Decoded in | `moby_hand.c` `MobyDrawRecord`, `SpecDrawRecord` | `moby_hand.c` `LitMoby` | `pete_render_hand.c` `PartStreams`, `PartVertices` | `sky_hand.c` `SkyDraw` |
| Blend | Two frames by the record's progress | None | Two frames a part | None |
| Changes each tick | Matrix, frame pair, progress, detail | Matrix, light | Matrices, frame pairs, colour filter, floor clip | The camera only |
| Special faces | Two-sided, screen-facing sprites, colour fade to low detail, fog, lit and metal faces whose texture place comes from each vertex's camera-space position | Lit by normals; flat, shiny and see-through | Clipped at the floor when he sinks | None |

**Size of one level's moby data** (35 levels, regular and specular, high-detail faces only):

| | Least | Middle | Most |
|---|---|---|---|
| Different face corners | 2,985 | 11,310 | 15,849 |
| Frames × vertices | 17,022 | 86,731 | 182,412 (231,420 in the opening scene) |
| Frames × face corners | 69,408 | 407,433 | 806,931 (1,253,700 in the opening scene) |

- Colours and texture places belong to face corners, not vertices, so a buffer the GPU can index needs a position for each **corner** of each frame. At 8 bytes that is up to **6.5 MB** in a level and 10 MB in the opening scene. The Vita had 15,024 KB free before the terrain took 5.5 MB (`docs/terrain-gpu.md`), so it doesn't fit safely.
- **The whole sky** is at most 4,278 triangles (3,452 vertices) a level. As unshared corners at 12 bytes: at most **154 KB**.

## 4. Order

### What the PS1 does (read)
- **Regular and specular mobys** sort each face into a fine local bucket by its corners' summed depth plus a signed bias stored in the face. `LinkBuckets` then spreads those buckets over consecutive world slots around the moby's own depth. So one moby takes many slots, and its faces interleave with terrain. **Spyro** does the same.
- **Lit mobys** sort locally too, but the whole object goes into **one** slot. `docs/terrain-gpu.md` section 1 says "the whole moby in one slot"; that is right for lit mobys only.
- **Shadows** take the slot of their depth less a bias, **glows** and **particles** the slot of theirs.
- **The sky** goes into the last slot in list order, so it is painted before nearly everything.
- Within a slot, whatever was added first is painted first.

### How often it matters (measured)
- **Shared slots:** of 263 slots used a draw, 49 hold two or more objects; 15 hold two mobys, 39 a moby or Spyro together with terrain.
- **It rarely decides a pixel.** I drew every tenth list into a 512×240 image twice, in the PS1's order and by a depth value, and counted the pixels where another **opaque** face wins. Texture holes are ignored. Terrain keeps its slot as its depth, as `terrain_gpu` does today.

| Share of the class's pixels, mean of 35 levels | Mobys | Specular | Lit | Spyro |
|---|---|---|---|---|
| Two objects in one slot, decided by who was added first | 0.01% | 0.01% | 0.00% | 0.00% |
| **A key a face** (its local bucket): another face of the same object wins | **0.00%** | **0.00%** | **0.00%** | **0.00%** |
| The same key: another object or the terrain wins | 0.07% | 0.01% | 0.08% | 0.00% |
| **True depth at each pixel**, plus the face's bias: same object | 1.9% | 1.3% | 2.4% | 3.0% |
| True depth: another object or the terrain | 0.12% | 0.01% | 0.08% | 0.00% |

- **Worst level** (classes with at least 100 pixels): true depth picks another face of the same object on 7.8% of a moby's pixels, 12.2% of a specular one's and 4.2% of Spyro's. Same-slot order decides at most 1.4% (specular, Gnasty's Loot).
- **Blended faces** under true depth would appear or vanish on 3% of glow pixels and 1.8% of shadow pixels.

### What a depth value can and can't express
- **Can:** the PS1's order between a moby and the terrain, and between a moby's own faces, with one key for the whole face. A key a face needs every corner's depth in every vertex (3 or 4 corners, two frames).
- **Not alone:** "added first" between two objects at the same key, without fixing the draw order by class. It is rare enough to accept.
- **Can't:** true depth can't reproduce the painter's choice where a model's faces cut through each other. The game's models rely on that choice. OpenPete reached the same conclusion: `moby_rank.h` replays the game's paint key because true depth showed such faces.

## 5. What these renderers write that the game reads

A GPU path must leave every line here as it is. All of it is **read** in code.

| Written | By | Read by |
|---|---|---|
| `m_WasDrawn` (moby +0x51) | The culls `func_8001F158`, `func_800208FC`; **for lit mobys inside the draw**, `LitMoby` | `func_80051FEC` (which mobys update at all); `UpdateMoby` in `overlays/moby_update.c` (about 40 reads, enemies' attack checks among them) |
| The moby shadow list | The same culls and `LitMoby` | `MobyShadows` |
| Particle "was rendered" byte | `ParticlesDraw` | `overlays/particle_update.c`, 33 places: decides when a particle dies |
| Sparkle life and angle | `GlowsAndSparkles` steps them **in the draw** | `UpdateMoby`: at `m_Life < 5` a gem or key lets its sparkle go, and the wait for the next one calls `rand()` |
| Spyro's head matrix (`g_SpyroFlame` +0xB8) | `SpyroDraw`, when byte 0x9A is set | `FlameDraw` |
| Face replacements in the model data | `ReplaceFaces`, undone by `RestoreFaces` | The draw itself |
| Primitive pointer `D_800757B0`, "buffer full" `D_800758B0` | Every renderer; the skies | The draw's own limits. The draw distance limiter reads the bytes used |

- **The level sky writes nothing the logic reads.** That is one more reason to start there.
- Sector visibility `D_800771C8` is the terrain's and is covered in `docs/terrain-gpu.md`.

## 6. Class by class

**OpenPete doesn't draw any of these on the GPU** (read at f5ec9f6f). Only its terrain comes from GPU buffers. The rest is transformed in float on the CPU and handed on as screen triangles (`openpete_native_scene_add_tri`). Its moby vertex stage (`moby_stage.glsl`, `native_moby_gstage.c`) is a diagnostic that reads results back. So there is no proven design to adapt here, but its CPU floats are the same idea as the hand-over below.

### The hand-over
**Today:** a renderer computes an exact place, stores a whole pixel, and files the exact place in a table under that pixel. The walk looks it up and guesses when two vertices share a pixel.

**Proposal:** each object keeps a small array of its vertices' exact places (`dx, dy, w`: 12 bytes), and each native record names the face's entries. The walk reads them directly.
- **Room:** the record's kind word uses 4 of its 32 bits (`native_draw.h` `ND_REC`). About 1,400 vertices and 550 faces a vblank come to some 21 KB (inferred).
- **Precedent:** the terrain's seam notes (`psx_vcache.h` `VcNotes`) already hand exact corners past the table.
- **Why it wasn't done at first (inferred):** the table dates from D39, when the renderers were translated assembly that spoke only through the GTE. They have been readable C since D124.
- **The table stays** for terrain faces the CPU draws, HUD and anything not converted.
- **Must keep:** D327's rule for models nearer than H/2, and "behind the eye" as a known answer instead of a guess.
- **GPU cost:** no draw, vertex, video memory or Vita3K copy.

### Level sky: on the GPU
- **Today:** 393 polygons a draw, 0.8 to 0.9 ms on the game thread, about 2.5 to 2.8 ms on the walk (inferred).
- **OpenPete:** float on the CPU, screen triangles (`cyclorama.c`).
- **Proposal:** one static buffer a level: position and colour a corner, 12 bytes. The CPU still picks the sectors in front of the camera (`SkyVisibleSectors`, with the occlusion group), then copies their 16-bit indices **in today's order**. One draw. The shader does the matrix and nothing else.
- **Order:** the walk meets a marker where the sky's packets are now and issues the draw there. Nothing about order or depth changes, so this doesn't need `terrain_gpu=1`'s depth buffer.
- **Cost:** 1 draw; 604 triangles (1,813 vertices) a draw on average, 3,243 in the worst window, against 1,180 vertices drawn today; at most 154 KB of video memory; about 0.3 MB of Vita3K copies (inferred: two attributes).
- **Side effect:** 11 to 13 KB less in the primitive buffer. The limiter has 48 KB to spend at 60 Hz, so mobys and CPU terrain could be drawn farther.
- **Leave on the CPU:** `func_8004F000`, the title and the credits, until a count shows they matter.

### Mobys: hand-over now, GPU perhaps later
- **Today:** the largest class after the terrain: 2.6 to 3.3 ms and about 1.9 to 2.6 ms of walk (inferred).
- **OpenPete:** float on the CPU, plus the rank replay for order.
- **Why not the GPU now:**

| Way | What stops it |
|---|---|
| Every frame's positions in video memory | Up to 6.5 MB in a level, 10 MB in the opening (section 3) |
| One draw a moby, matrices as constants | About 16 added draws on average, 30 or more at worst. Vita3K copies each attribute from the buffer's start at every draw: 16 draws of a 500 KB buffer with several attributes pass what the terrain leaves of 21 MB |
| One draw, corners written by the CPU each vblank | 3,600 corners on average and 6,800 or more at worst. At about 40 bytes with the key's extra corners that is 145 to 270 KB a vblank: about the work it should save (inferred) |

- **Vertices:** 6,800 more on top of the terrain's 17,140 passes the 20,000 line of `docs/terrain-gpu.md`, whose real cost nobody has measured.
- **Special faces:** metal faces, lit faces, sprites and the fade to low detail each need shader work for a few objects a draw.
- **Proposal:** the hand-over for `MobyDraw` and `SpecDraw`, then `LitDraw`. Look at the GPU again after step 6.
- **Built in #376 as `handover=2` (D340), off by default.** On S, H, the demo and a longer stay in Artisans (not the 35 levels, corrected 2026-12-25: see D342), all MobyDraw and SpecDraw polygons are answered from their own sets, with no table records. The record pool peaks at 121 of 1,024 KB; the three sets take 288 KB. On S the table works out 32% fewer projections and its overflow goes from 56 to 0. Speed on the Vita: not measured yet. Lessons for shadows and glows:
  - They were the main users of the mobys' points. Most shadow corners now get their own exact point, but a few triangles lose perspective because their centre has no usable projection of its own.
  - No-area triangles need the pin rule, in-line ones too. Without it mobys have more open pixels than before the hand-over.
  - A crowded table can bend a wall in modes 0 and 1 (S, vb 14146), because only the sky may read the overflow (#379).
- **Lit mobys: built in #380 as `handover=4` (D342), off by default.** On S, H, the demo and a longer stay in Artisans (not the 35 levels, corrected 2026-12-25: see D342), all LitDraw polygons are answered from their own sets, with no table records. That takes 6 to 9% of the projections out of the table; `EnvDraw` (79 to 83%) and `SkyDraw` (15 to 20%) are nearly all that is left. The most used on those routes is 4,184 of 8,192 entries and 8 of 16 ranges (Dark Hollow at 4x); all 35 levels at 4x are still to be measured (#382). Speed on the Vita: not measured yet.
- **All 35 levels (#382, D344).** At 2x a set needs at most 6,252 of 8,192 entries. At 4x with the budget lifted, only levels 52 (9,640) and 53 (8,442) need more; the next is 51 (7,729). At most 8 of 16 ranges and 23,635 of 262,144 pool words are used. A model without room is looked up in the table as before and counted, and in the eight frames compared that didn't show (models at most 0.78 px, their shadows at most 1.29 px). So the sets stay at 8,192, with no entries kept back for Spyro, although he is drawn late and was refused in all 41 frames looked at (alone in 26). At 122 KB, the most one draw has written on the Vita, 52 needs 7,225 entries and 53 needs 6,624; at 150 KB 52 needs 9,162. Limit: the Vita's logs name levels 10 to 14 and 20 only, so what it draws in 52 and 53 isn't known. From `handover=2` on, a dropped face pins every vertex of the model at the same point (its twins). This works on the frame's own set, on the thread that records, before the walk reads it. `handover=1` keeps the old rule and Spyro's few slits (5,969 corners at 4x would move).

### Spyro: hand-over only
- **Today:** 0.75 ms, always 242 records and about 160 polygons.
- **OpenPete:** float on the CPU (`player.c`).
- **Why not the GPU:** one object, at most about 1.8 ms on both threads together, with three matrices, a floor clip and a colour filter to rebuild in a shader.
- **It makes the best test of the hand-over:** one renderer, a constant load, one line in the log.
- **Built in #375 as `handover=1` (D339), off by default.** On routes S and H all his polygons are answered from his own set, with no table records. The record pool peaks at 156 of 1,024 KB in Artisans (not over the 35 levels, corrected 2026-12-25: see D342). Speed on the Vita: not measured yet. Two lessons for step 3:
  - A triangle culled for having no area must pin its corners that share a pixel, or cracks open.
  - Taking a renderer's records out changes others' corners that shared its pixels, or that its records pushed out of the order log (8,192 entries, #378). On S the largest is 26 px in the game's frame and 37 px in between, both to the place those corners usually get.

### Shadows, flame, glows, sparkles, dragon ring: hand-over only
- **Today:** 0.2 to 0.3 ms and about 30 polygons. A draw of their own can't pay for itself.
- **OpenPete:** shadows as footprint decals, glows as additive fans, all in float on the CPU (`shadow.c`, `shadow_player.c`, `glow.c`).
- **Proposal:** the hand-over, because these corners are built from other points and the table can't always tell whose they are. That is what #329 and #348 are about.
- **Built in #329 with #348 as `handover=3` (D341), off by default.** Entries: Spyro's shadow 17 (centre and 16 rim points), a moby's shadow 5, a glow 1, the ring 17. No table records or lookups are left for these four, and no polygon of theirs has mixed depths. Speed on the Vita: not measured yet. Lessons for lit mobys and the portal sky:
  - Moby shadows are in quarter units and glows in full units. That is safe because the depth is only used as a ratio within a polygon, and a polygon's corners all come from one set or all from the table.
  - `PortalFace` and `PortalSkyPlain` got better without being touched: they had been taking sparkles' points.
  - `psx_vc_hand_point` takes any single exact corner, uncapped, and a set can give an object's entries back when it is dropped midway.

### Particles: leave them
0.06 to 0.08 ms and 1 or 2 polygons a draw. Their "was rendered" byte is game state. OpenPete also draws them from the CPU (`particles.c`).

### Portal sky: leave it on the CPU
- Close to nothing except in the flight into a portal.
- It is clipped on screen against the portal's outline (`sky_clip_hand.c`). On the GPU that needs a stencil pass for one short scene.
- **OpenPete:** the sky meshes in `cyclorama.c`, the portal's plane in `portal_plane.c`, both CPU.
- **Proposal:** name the clipped points as part of #347.
- **Not built (#347, D342).** On S 2,245 of 198,109 polygons are affine, none more than 4 colour levels wrong. The fault that can be seen is a cut corner with another point's depth (#381).

## 7. The in-between frame

- **Read:** the presenter (`src/game/pres/`) runs the same renderers, compiled a second time, over a snapshot. It blends the camera; each moby's place, turn and animation track; Spyro's; and the particles. Shadows, flame and texture animation aren't blended (`docs/presentation.md`).
- **Hand-over:** comes with the second compile. The presenter needs its own array.
- **Sky:** same buffer, the presenter's own camera and sector list. Nothing in the sky moves by itself.
- **Mobys on the GPU, if ever:** the blend stays where it is, on the snapshot. The shader would only blend the two frames of the record it gets.

## 8. Budgets

| | Terrain (`docs/terrain-gpu.md` 5f) | + sky | Limit |
|---|---|---|---|
| Added draws a picture | 6 | 7 | – |
| Vertices, Ice Cavern | 17,140 | about 17,600 | 20,000 |
| Vertices, Lofty Castle | 15,463 | about 17,900 | 20,000 |
| Video memory | 5.5 MB | under 5.7 MB | 10 MB (drop line) |
| Vita3K copies | 12.1 MB | about 12.4 MB | 21 MB |

The sky's vertices are each level's worst window in the tour. The hand-over adds nothing to this table. `LOD_GPU_VERTS` must count the sky too.

## 9. What must be in first

| Work | Terrain results needed (`docs/terrain-gpu.md` section 6) |
|---|---|
| Sky | **Step 3, CPU:** game thread plus walk down at least 2.0 ms in Artisans and Toasty. It proves that taking polygons off the walk pays. **Step 3, GPU:** worst window at most 11 ms a picture. **Frame rate:** no more late vblanks |
| Hand-over | None. It touches no GPU code and is worth trying whichever way the terrain goes |
| Mobys on the GPU | All of the above, **and** step 6's answer on how many vertices the Vita takes, **and** step 6 below |

- If the terrain is dropped for its **pictures or order**, the sky can still go ahead: it has neither problem.
- If it is dropped for **vertices or draws**, don't build the sky without a hardware test of one static draw.

## 10. Steps

The sky wins most for least, so it is step 1. If its terrain results are late, start with step 2, which waits for nothing.

| # | One issue each | Go on if | Stop if |
|---|---|---|---|
| 1 | **Sky on the GPU** behind a switch: static buffer, marker in the walk, both frames, and a C reference of the shader for the pause screen | **Host:** no sky records or polygons in the walk; game state the same; pictures differ only in the sky's own edges; copies under 21 MB. **Hardware:** game thread plus walk down at least 2.0 ms in Artisans and Toasty, GPU up at most 0.5 ms a picture | Hardware saves under 1.0 ms, or the GPU rises more than 1.0 ms |
| 2 | **Hand-over, Spyro only**, behind a switch | **Host:** 242 fewer records; state the same; pictures differ by at most the table's rounding, or are better. **Hardware:** Spyro's line falls by at least 0.15 ms and the walk doesn't rise | Spyro's line falls by under 0.08 ms: the hand-over doesn't pay, so keep it for correctness only |
| 3 | **Hand-over, regular and specular mobys** | **Host:** their records gone, #351's 31 vertices placed. **Hardware:** mobys down at least 0.7 ms, walk down at least 0.5 ms in Artisans | Under 0.3 ms together |
| 4 | **Hand-over, shadows, glows, dragon ring** | #329's and #348's counts fall as those issues ask; pictures reviewed | It needs more than these renderers and the walk |
| 5 | **Hand-over, lit mobys**, then the portal sky's clip points (#347) | As step 4; mobys' line not up | #347 alone isn't worth it: close it as "won't do" with the count |
| 6 | **Decide on mobys on the GPU:** one hardware run of the terrain's draw with 7,000 extra vertices, and one with 20 extra draws. No renderer is written | Mobys still cost over 2.5 ms on the two threads together **and** the GPU takes the load within 11 ms a picture | Either fails: don't build it |

The thresholds are my judgement, set well under the estimates in the first table.

## 11. The four waiting issues

| Issue | Closed by |
|---|---|
| **#329** saturated points in `SpyroShadow` and `DragonRing`, and 4 of `SpyroDraw`'s | Steps 4 and 2. The vertex names itself, so a point behind the eye is known to be one |
| **#347** portal sky clip points | Step 5, or worked as written. Not by a GPU sky: the level sky's mesh doesn't touch the portal's clipping |
| **#348** shadow and glow corners 4x apart | Step 4 |
| **#351** 31 `MobyDraw` vertices at a clamped point | Step 3 |

If step 2 fails on correctness, all four are worked as written. If it only fails on speed, steps 3 to 5 can still close them.

This replaces section 8 of `docs/terrain-gpu.md`, which expected GPU mobys to close #351, float corners from the same matrices #329 and #348, and a static mesh #347.

## 12. Risks and what I couldn't find out

- **No hardware number splits the walk by class.** The sky's 2.5 to 2.8 ms there rests on corner shares. Step 1's hardware run settles it.
- **The hand-over's cost on the Vita is a guess:** about 0.3 µs a vertex against 1.2 to 1.4 today. Step 2 is there to measure it.
- **Same answers won't be strict.** The table rounds to 1/256 pixel and gives up on shared pixels; the hand-over does neither. Changed pictures need review, not a byte compare.
- **The count's image is rough:** 512×240, no texture holes, each object's depth shifted by one constant to line up with its slots. It shows how often another face wins, not how visible that is.
- **The tour stands at each level's start.** Fights and crowds are only in the four routes.
- **Anything else in the last slot** (a very far glow, say) keeps its place because the marker sits where the packets were. Not checked in a picture.
- **Constant arrays** (a moby's positions in shader constants, one static corner buffer) might avoid both the big buffer and the rewriting, but not the draw a moby. vitaGL's limit for them wasn't checked.

## 13. Sources

- **Our code:** `src/game/moby_hand.c`, `moby_cull_hand.c`, `moby_lists_hand.c`, `pete_render_hand.c`, `shadows_hand.c`, `particles_hand.c`, `flame_hand.c`, `sky_hand.c`, `sky_clip_hand.c`, `cyclorama_hand.c`, `order_table.c`, `native_draw.h`, `render_ctx_names.h`, `src/platform/common/vcache.c`, `psx_vcache.h`. The large ones in part.
- **Documents:** `docs/terrain-gpu.md` (with #360's changes), `docs/vcache-core2.md`, `docs/presentation.md`; D39, D124, D281, D327.
- **OpenPete** (MIT, © its authors), read at f5ec9f6f, mostly the file heads: in `games/common/renderer/`: `moby.h`, `moby.c`, `moby_rank.h`, `player.c`, `shadow.c`, `shadow_player.c`, `glow.c`, `particles.c`, `cyclorama.c`, `flame.c`, `portal_plane.c`, `glint.c`, `tracers.c`; `core/include/openpete_moby_gstage.h`, `openpete_native_render.h`; `core/renderer/native_moby_gstage.c`; `core/rhi/shaders/moby_stage.glsl`, `moby_rank.vert`, `moby_rank.frag`, `psx_scene.vert`; `CHANGELOG.md`. No code is copied.
- **Run folder** (not in git): `runtime/autopilot/runs/vita/issue-373-1/`: `hwtab.py` and `drawms.py` (hardware tables), `diag373.inc`, `diagpatch.py`, `mac.sh`, `run.sh` (the counting build), `diagtab.py` (its tables), `a35.txt`, `routes.txt`, `host/*/spyro.log`.
