# Terrain in float on the GPU: the design (#340, stage 1)

**Status:** step 1 is built, and its pictures pass on the PC and in Vita3K (#355; section 5a). Its cost on the Vita isn't measured. The switch is `terrain_gpu` (default 0).

**The idea.** Today the game's code projects each terrain vertex to a whole pixel, and the wobble fix (`src/platform/common/vcache.c`) looks up the exact position afterwards. Here the terrain's static data goes into GPU buffers once per level, and the vertex shader transforms it in float. OpenPete does this (`github.com/tyscorp/openpete` at f5ec9f6f, MIT).

**Proposal in short**
- **Order comes from a depth buffer that holds the PS1's own painter's order**, not distance. A face's depth is its place in the ordering table (OT). Terrain writes it; everything else is drawn as today and only tests it.
- **Step 1 needs no terrain data at all.** It draws today's terrain triangles through that depth buffer. The picture must be identical to today's, so it tests the riskiest idea alone, pixel for pixel.
- **The GPU takes the middle and far faces first.** Near faces, semi-transparent faces and sectors at the camera stay on today's path until a later step. That first cut removes about half of the terrain's CPU work, not all of it (section 3).
- **No speed gain is proven.** Only a hardware run can show one, and the switch stays off until then.

Units: "HP units" are world/4, the high-poly transform's units. Function and line claims are for develop at 8f6ecf8. Numbers marked *estimate* were not measured.

## 1. The order problem

### What the PS1 does
- `func_800258F0` (`src/game/env_hand.c`) gives each face one OT slot from its corners' depth: `slot = (zsum >> 7) + bias`. `zsum` is the sum of four corner depths (a triangle counts its third corner twice). One slot is 128 world units.
- `func_80016784` (`src/game/order_table.c`) chains the 2,048 slots from far to near. Inside a slot, the first inserted is drawn first.
- Everything shares those slots:

| What | Its slot |
|---|---|
| Terrain, high-poly (HP) | per face, plus 0–28 from the face's bias bits |
| Terrain, low-poly (LP) | per face, plus 0x40 and the face's own bias, so it lies behind the HP |
| Mobys | the whole moby in one slot (`moby_hand.c`) |
| Shadows, flame, particles | their own depth slot |
| Portals | slot `D_80075934` |
| Sky | the last slot |
| HUD | a second table, chained after the world |

A moby standing on the ground cuts through it in true depth. On the PS1 it doesn't matter: the whole moby is drawn after the ground.

### How OpenPete settles it, and the cost
OpenPete stores true view depth. That breaks the PS1's order wherever the two disagree, so it adds repairs:
- a second raster of the terrain into an "OT key" image, which other fragments sample to decide who wins (`terrain_key.vert`, `terrain_key_cache.frag`, `psx_key_contest.glsl`);
- a depth pre-pass, used for shadow decals;
- stencil marks so LP only fills holes, and a stencil mask for portals;
- a "snap" for mobys sunk into the ground (`psx_moby_snap.glsl`). The CPU tests each pulled moby's triangles against the terrain's, and the shader writes depth per fragment (0d557bd8, bff833b4, f45dde8e, bfbb089e).

84 of its commits mention the key image or contest. On the SGX543 each part is costly: a second terrain pass, a dependent texture read per fragment, and per-fragment depth, which turns off the chip's early hidden-surface removal.

### Proposal: the OT slot is the depth
1. **Opaque terrain first**, depth test and write on. Each face writes one constant depth, its key: `zsum / 128 + bias`. The shader outputs `z = key_ndc * w`, so depth is flat over the face while colour and texture stay perspective-correct.
2. **Then today's OT walk**, in today's order, depth test on and **write off**. Each primitive carries its slot as its depth.

Why this gives the PS1's picture:
- Walk against walk: the order is unchanged, because none of them writes depth.
- Walk against terrain: a primitive shows only where its slot is nearer than the nearest terrain face at that pixel. That is what painting in slot order leaves, because opaque terrain covers everything painted before it.
- So a moby can't sink into the ground (#336's case). No key image, stencil, pre-pass or fragment depth is needed.

**Ties in one slot.** A walk primitive inserted after the terrain gets depth S. One inserted before it gets S + 1, so terrain in slot S covers it. "Before" is known from the primitive buffer pointer `D_800757B0` when `EnvDraw` starts.

**What differs from the PS1:**
- *Terrain against terrain in one slot:* the PS1 uses insertion order; the key orders by the fraction of a slot.
- *Rounding:* the GTE truncates each corner's depth. I compared the slot from one float centroid with the PS1's for 150,433 real faces (Artisans, Toasty, High Caves, Twilight Harbour, 96 random cameras; `keysim.txt`):

| Decision | Faces that differ |
|---|---|
| OT slot | 0.44%, always by one |
| Near or far band | 0.002% |
| Fog row | 0.024% |

**Cost on the SGX.** The chip resolves hidden surfaces per tile before shading, so opaque terrain in any order shades about once per pixel. vitaGL already gives every render target a 32-bit depth surface (`gxm.c`, `init_depth_stencil_buffer`), and the default build neither loads nor stores it (D74). So no new memory or bandwidth is expected. Not known: the cost of testing depth without writing it, and Vita3K's precision. Step 1 answers both.

**Rejected:**
- *OpenPete's true depth plus repairs:* the cost above.
- *No depth buffer, terrain cut into runs between other primitives:* the per-face slots change with the camera, so index buffers would be sorted and rebuilt every frame.

## 2. The data

`func_800258F0` reads a sector as:

| Offset | Content |
|---|---|
| 0x00 | bounding sphere x, y |
| 0x04 | sphere z; flags (0x2000 no LP, 0x4000 no HP, 0x8000 LP always); radius |
| 0x08, 0x0C | origin; index of its face flags |
| 0x10, 0x14 | LP and HP counts: vertices, colours, faces |
| 0x18 | four animation markers |
| 0x1C | LP vertices (11/11/10 bits), colours, 8-byte faces; HP vertices, near colours, far colours, 16-byte faces |

A 16-byte HP face holds four vertex and four colour indices, a texture byte (0xFF none, bit 7 semi-transparent) and flags: no fog, reversed winding, double-sided, OT bias, never subdivided. The format is also in the decomp's `include/environment.h`.

**By average depth**, an HP face is:

| `zsum` | Drawn as |
|---|---|
| under 0x2000 | cut 2×2, or 4×4 when a corner is under 0x140, with the 64×64 texture and a slot per piece |
| 0x2000–0x4000 | whole, 32×32 texture, no fog |
| 0x4000–0x8000 | whole, fogged |
| over 0x8000 | dropped; LP only |

### Measured, all 35 levels of the disc
From `decode.py` and `sizes.py` in the run folder (counts only, no data kept). Buffers use 4 vertices a quad and 3 a triangle.

| | Mean | Worst |
|---|---|---|
| Sectors | 183 | 255, Tree Tops |
| HP vertices in the data | 8,005 | 11,400, Twilight Harbour |
| Buffer vertices | 29,867 | 40,516, High Caves |
| Vertex buffers (32 B HP, 24 B LP) | 864 KB | 1,160 KB, High Caves |
| Index buffers | 82 KB | 112 KB, High Caves |
| Two copies of animated sectors | 223 KB | 1,285 KB, Tree Tops |
| Texture atlas (32² and 64² tiles, 1-texel border, RGBA8) | 1,255 KB | 2,045 KB, Gnorc Cove |
| **All together, one level** | | **4,141 KB, Tree Tops** |

The Vita had 15,024 KB of video memory free in Artisans (`logs/hw-vh272b1/spyro.log`). A 1024×2048 atlas texture would take 8 MB, so the atlas should be packed to its real size or kept at 16 bits.

| Faces, all levels | Opaque | Semi-transparent |
|---|---|---|
| HP | 192,606 | 2,327 |
| LP | 81,809 | 1,592 |

- Semi-transparent terrain is in 6 levels: Crystal Flight, Dream Weavers, Lofty Castle, Icy Flight, Twilight Harbour and Gnasty's Loot.
- **No terrain texture has a transparent texel**, so opaque terrain never needs `discard`.
- **The fog palettes are straight lines.** Row 0 to row 15 of each tile fades linearly to a nearly constant colour (mean error 0.28 of 31 levels; one tile in Dry Canyon is off by 7.5). So the fragment is `texel * A + B`, with A and B from the vertex shader and one texture read.
- 546 sectors are animated; 163 of them move vertices.

## 3. What a frame costs today

Hardware logs, real Vita, 16:9, 60 Hz logic, wobble fix on. Each cell is the mean, then the worst 300-vblank window. Milliseconds are per vblank; the budget is 16.7.

| | Artisans, `logs/hw-vh272b1`, 9 windows | Toasty, `logs/hw-vh272t1`, 24 windows |
|---|---|---|
| Game thread, total | 9.5 / 13.0 | 10.2 / 14.9 |
| of which terrain | **3.3 / 5.7** | **4.0 / 7.0** |
| Terrain primitives | 21.6 / 37.5 KB | 21.0 / 39.8 KB |
| OT walk on core 1 | 8.4 / 12.0 | 10.6 / 14.8 |
| Render thread's `expand` | 2.5 / 3.8 | 2.3 / 3.7 |
| GPU, per picture | 6.9 / 8.4 | 6.7 / 8.2 |

- The Toasty column has only the windows with 200 or more terrain draws in 300 vblanks.
- Terrain is 48% of the wobble fix's records in both logs. If the walk's time follows records, terrain costs 4–5 ms of it (*estimate*).

### How much of it the first cut removes
Measured with a throwaway copy of `env_hand.c` that counts each pass, on the macOS host at 16:9, 60 Hz logic, maximum draw distance (`diag.py`, `passes.py`, `passes.txt`, `diag-out/`). The times are a Mac's, so only the shares mean anything, and the Vita's shares may differ.

| Share of `func_800258F0` | Artisans (Toasty route) | Toasty | Stone Hill | 29 levels, mean (range) |
|---|---|---|---|---|
| Time in LP and in sectors with no near face | 41% | 51% | 38% | 55% (28–87%) |
| Primitive bytes from those | 52% | 58% | 44% | 51% (19–69%) |
| Primitive bytes of all whole faces | 68% | 68% | 62% | 68% (47–85%) |

- **Step 3 removes the first two rows:** about half. The rest is near sectors and cut faces, and needs step 5.
- A picture has few near sectors (11 on average) and few cut faces (42), but those cost about 40% of the time.
- If the Vita's shares are like the Mac's, step 3 saves 1.4–2.0 ms of the game thread's terrain time, plus part of the walk (*estimate*).

Per picture, over the 29 levels:

| | Mean | Worst level |
|---|---|---|
| Visible sectors, LP and HP counted apart | 66 | 114, Misty Bog |
| Corners of their faces | 5,821 | 10,542, Lofty Castle |

In the tour each level is seen from its start only, for one or two windows of 300 draws. Artisans, Stone Hill and Toasty have longer routes.

## 4. The terrain path

### Claiming
A sector's opaque faces are drawn by the GPU or by the CPU walk. The unit is a sector **and a depth band**:

| Sector or face | Drawn by |
|---|---|
| Sector whose nearest edge is under 0x400 (the "close" flag) | CPU, whole |
| Face with `zsum` under 0x2000 | CPU until step 5 |
| Other opaque faces | GPU |
| Semi-transparent faces | CPU, from a short per-sector list |

- `SectorLists` still runs in full. It writes the visibility bytes and steps the animations in the level data, so the game's state stays the same. It also hands the GPU path a list of visible sectors and a copy of the camera.
- `DrawLowSectors` and `DrawHighSectors` skip what is claimed. A sector with nothing near and nothing semi-transparent skips its transform and face loop too. That is the saving.
- The band is decided twice, by the CPU in whole numbers and the shader in float. The GPU's limit is set 4 units low, so a face at the limit is drawn twice with the same key, never missed.
- The claim is a table per frame, not a change to level data.

### Buffers and shader
- **Built at level load** from the level's data in RAM, on the game thread, uploaded by the render thread. Freed at the next load.
- **HP vertex, 32 bytes:** position in level coordinates, the offset to the face's centroid (the shader's one input for key, band and fog row), near and far colours, atlas position, flags. **LP, 24 bytes.**
- **No per-sector constants.** Level coordinates are whole numbers of at most 18 bits, so a 32-bit float holds them and the camera's exactly, and `position - camera` loses nothing.
- **Vertex shader:** transform; key from the centroid; collapse the face when it is outside its band or past the distance limit; fog into A and B.
- **Fragment shader:** one texture read, `texel * A + B`. A second, untextured program for LP and plain faces.
- **One merged draw per class.** A draw per visible sector would add up to 114 to today's 104 a picture, and on the SGX the draw count drove GPU time (D74). So the visible sectors' indices are copied into one small index buffer per frame: at most 32 KB in the worst level measured. Every level has under 65,536 buffer vertices, so 16-bit indices are enough. `glDrawElements` with the indices in client memory (section 5b).
- **Winding** is fixed when the buffer is built. Double-sided faces get their own range with culling off.
- **LP** may be drawn a little inside the HP's range. It sits at least 0x40 slots behind, so the HP covers it.

### Near plane
In steps 3 and 4 no GPU face can reach the camera: close sectors stay on the CPU, so `w` is always positive. Step 5 removes that and relies on the hardware's clipping. vitaGL's W-clamp setting must be tested then.

### Animated sectors
`env_update_hand.c` rewrites vertices, colours, texture records and scroll offsets in the level data.
- Moving vertices and colours: a small dynamic buffer per animated sector, holding the previous and current values. The shader blends them.
- Changing textures: the tile's atlas position is looked up again.
- Scrolling: a vertical offset per tile.

### 60 fps
With 60 Hz logic (`interp=4`, the default) most pictures are real frames. The in-between frame comes from the presenter (`src/game/pres/`), which draws from a snapshot on its own core. It uses the same static buffers with its own blended camera and visible-sector list, and a blend factor of one half for animated sectors. The buffers are read-only, so the two draws share them safely.

### Longer draw distance
`lod.c` lengthens the HP range today by filling more of the primitive buffer. On the GPU path the limit is a shader value, so the primitive buffer isn't used. Culling, "was drawn" and the fog levels' 1× rule (D320) stay as they are. The game must not see a different distance (D30, D49).

### What stays on today's pipeline
Sky, portals, mobys, Spyro, shadows, particles, flame, HUD, menus, semi-transparent terrain and the title and credits scenes.

### The pause screen
The pause menu copies the last picture. Today the software rasterizer replays the frame's draw log for it (`gpu_soft.c`, D35), and it wouldn't know GPU terrain. The C reference of the vertex stage (step 2) feeds it ordinary triangles.

## 5. Steps

Each is its own merge. With `terrain_gpu=0` every step must give the same answers (0 changed) and pixel-identical Vita3K routes.

**The real Vita is not available for now** (owner, 2026-12-22). So the order below lets the host, Vita3K and PCSX-Redux decide every merge. `terrain_gpu` stays 0 by default until a hardware run, whatever those show. Vita3K shows pictures and counts, never speed.

| Step | Scope | Files | Gate without hardware |
|---|---|---|---|
| **1. Order by depth** | Today's terrain triangles drawn first with a depth; the walk tests it. No level data, no new shader maths. Two test modes: `terrain_gpu=2` uses the primitive's place in the walk as its depth, `terrain_gpu=3` its slot with the tie rule | `src/game/order_table.c`, `src/game/native_draw.h`, `src/platform/common/gpu_walk.c`, `src/platform/vita/gpu_gl.c`, `src/platform/pc/gpu_gl.c` | Vita3K routes against mode 0: mode 2 **must be identical**; mode 3 may differ only where two terrain faces share a slot. The PC's OpenGL renderer gives the same result |
| **2. Decoder and C reference** | Level data to buffers; the vertex stage in C | new `src/platform/common/terrain_mesh.c`, `src/platform/common/psx_terrain.h`, `tests/terrain/` | Host tests: synthetic sectors built by the test; every level read from the user's disc; slot, band and fog against `env_hand.c`; mutants |
| **3. Far terrain on the GPU** | Claims, buffers, atlas, shaders; still sectors only | `src/game/env_hand.c` (the claim), new `src/platform/vita/terrain_gl.c` and `src/platform/pc/terrain_gl.c`, both `gpu_gl.c`, the `gpu_soft.c` replay | Every picture difference listed and classed, with PCSX-Redux shots for the doubtful ones; game state on against off; the counters in section 6 |
| **4. Animation and in-between frames** | Dynamic buffers, scroll, texture changes, presenter | step 3's files, `src/game/pres/`, `src/game/render_ctx.c` | Tree Tops, Metalhead, Gnasty Gnorc; the presenter's write check |
| **5. Near faces** | 64×64 textures, a key per piece, clipping by the GPU | step 3's files | Routes S and H, with walls at the camera. Vita3K's clipping may differ from the SGX's |
| **6. Longer distance** | A shader limit instead of primitive space | `src/game/lod.c`, step 3's files | The `lod` tests; game state identical at 1×, 2× and 4× |
| **7. Verdict on pictures and counts** | Everything section 6 can settle without hardware | docs only | The full route set of #340 |

- **What each can show:** step 1 the whole game, unchanged; step 3 steady far and middle ground; step 4 moving terrain; step 5 all opaque terrain steady.
- Steps 1 and 2 share no files and can run side by side.
- Every step also runs the vertex-cache host check, because the byte-for-byte host checks only see the software rasterizer.

### 5a. Step 1 as built (#355)

**Result: the order works, so go on.** Mode 2 draws what mode 0 draws, and mode 3 differs only by small patches of terrain. Nothing has run on a real Vita, and speed isn't measured.

| Check | Mode 2 against 0 | Mode 3 against 0 |
|---|---|---|
| Vita3K, window grabs, 8 routes (270 grabs) | 269 the same; the other was missing its text, and two reruns were the same | 135 differ. With `persp=0` (`pause-ws`) none, after a rerun of 2. With it, at most 1,296 of 2,088,960 pixels, usually under 700 |
| PC, OpenGL on a Mac's GPU, 13 routes | the same | 7 pictures differ, by 1 to 189 pixels (and one of a rerun's, by 6) |

- **How pictures were judged.** Two runs of mode 0 don't always give the same picture either: the PC's window can show a frame from a vblank or more away. Each odd PC picture in mode 2 was matched, bit for bit, to one of mode 0's own frames.
- **Mode 3's differences** come from two terrain faces in one slot. The depth is `key * w` and the GPU divides by `w` again, so two equal keys can differ in the last bit where `w` differs per vertex (`persp=1`). On the PC, a trial build that wrote the depth flat over the triangle gave mode 0's picture at all 7. A Vita fragment shader that writes depth would cost the SGX its hidden-surface removal, so that isn't a fix.
- **If same-slot terrain is drawn in reverse order** (the PC trial build), most pictures change, usually by a few hundred to a few thousand pixels. That is about what step 3 will see if its buffers keep no order inside a slot.
- **Mode 0 is unchanged.** Nine Vita3K routes are pixel-identical to the baseline, the GPU counters equal those of a build without the switch, and the host gives the same answers (0 changed on five routes).

**`glDrawElements` doesn't work here, and step 3 planned on it.** The first Vita version sent each pass as indices. In Vita3K, terrain was then missing or drawn between the wrong points in most level scenes. It also failed in one pass without the depth test, and with the indices in a bound buffer. The same triangles as ranges of vertices are right. The cause is Vita3K's, and step 3 can use indexed draws (5b).

**What modes 2 and 3 cost in counters** (Vita3K, Artisans and Toasty): no vertex bytes, 22 to 35% more draws a picture (70 to 94, 89 to 109), 16 to 26% fewer program changes, and about 5% more list packets, because terrain and other triangles no longer share one.

**Where the key comes from.**
- `EnvDraw` marks where the terrain's packets begin and end in the primitive buffer (`ot_slots_terrain_begin`, `_end`, `src/game/native_draw.h`).
- `func_80016784` notes each filled bucket's first packet and slot while it chains the buckets (`OtSlots`).
- The walk (`gpu_walk.c`, `walk_keyed`) follows the chain against that table, so it knows each packet's slot, whether it is terrain, and whether it went in before the terrain.
- A list whose table doesn't match its head is walked without keys and drawn as with 0. The `terrain_gpu=` log line counts those.

**The key** is 16 bits, larger is nearer, and bit 0 is 0 for opaque terrain and 1 for everything else. So a primitive in the terrain's own slot is half a step nearer than the terrain, and rounding can't turn the tie.

| Mode | Key above bit 0 |
|---|---|
| 2 | the triangle's number in the walk |
| 3 | `2050 - slot`, one less for what went in before the terrain; the HUD is nearer than every slot |

**Room for the slot: none was added.** The GPU's vertex has two bytes no GPU renderer reads: `dither` and the colour's `a`. They hold the key. The vertex stays the size it was in every mode.

**The renderers** hold a target's draws back until something else needs the GPU, then send them twice through: the opaque terrain with the test and the write, then the rest in order with the test only. Each pass goes out as ranges of vertices (`glMultiDrawArrays` on the Vita). The Vita's clears the depth with each whole clear of the target. On the PC the switch is the environment variable `SPYRO_TERRAIN_GPU`, which also turns `native_draw` on.

**What each special case does**

| Case | Why it holds |
|---|---|
| Semi-transparent terrain | keyed as "other": stays in the walk's order, tests, never writes |
| Portals, their sky, shadows, fades | ordinary packets with their slot |
| HUD table | nearest keys; it is chained after the world |
| Pause screen's copied picture | replayed by the CPU from the draw log, which stays in the walk's order |
| In-between frame | the presenter has a table of its own (`g_pres_ot_slots`) |
| Title, credits, no terrain | nothing is terrain, so nothing is held to two passes |
| A second list, or the same one again, over the first | keyed nearer than everything before it, with no terrain |

### 5b. The draw path for step 3 (#367)

**Step 3 uses `glDrawElements`: one draw per class, 16-bit indices in client memory, vertices in the two static buffers.** Step 1's wrong triangles came from Vita3K running out of room, not from our code or vitaGL. Not run on a real Vita yet; a check is prepared.

**The cause.** On macOS, Vita3K (92bda548) can't let the host's GPU read the Vita's memory (`renderer/src/vulkan/renderer.cpp` turns the mapping off), so it copies vertices for every draw:
- For each attribute it copies from the start of the buffer to the draw's **highest index** (`SceGxm.cpp`, `gxmDrawElementGeneral`; `vulkan/scene.cpp`, `bind_vertex_streams`). vitaGL makes every attribute a stream of its own, so six attributes mean six copies.
- The copies go into one 64 MB ring (`vulkan/creation.cpp`). `RingBuffer::allocate` (`vkutil/src/objects.cpp`) starts again at 0 when it is full, without waiting for the GPU. Earlier draws then read later draws' vertices.
- `glDrawArrays` and `glMultiDrawArrays` move the stream's start to the range's first vertex, so only the range is copied. That is why they were right.

The SGX reads the vertices in place and has no such copy, so it should draw indexed draws correctly. That is from the code, not from a run.

**The test** is `tools/vita/drawpath/`, a program without game data: 2,666 or 13,505 known triangles, every cell of the picture checked. "Copies" is a picture's, by the rule above. Six attributes and one picture in flight unless noted.

| Path | Vertices | Draws | Copies | Result |
|---|---|---|---|---|
| `glDrawArrays`, `glMultiDrawArrays` | 7,998, new each frame | 94 | 1.3 MB | right |
| the same | 40,515, static | 114 | 7.4 MB | right |
| `glDrawElements`, indices in client memory | 7,998, new each frame | 1, 20, 40, 47 | up to 59.7 MB | right |
| the same | | 52 | 66.0 MB | 104 triangles wrong |
| the same, also from a buffer or with 32-bit indices | | 94 | 118.3 MB | about 1,240 wrong |
| the same, two attributes | | 94 | 39.4 MB | right |
| the same, 3,000 vertices | 3,000, new each frame | 94 | 43.1 MB | right |
| `glDrawElements`, client memory or a buffer | 40,515, static | 1, 6, 8 | up to 59.3 MB | right |
| the same | | 10 | 74.2 MB | 2,702 wrong |
| the same, only indices under or only over 32,768 | | 6 | 36.0, 44.5 MB | right |
| the same, frames not waited for | | 1, 2, 4, 6 | up to 44.5 MB | right |
| `glDrawElements` with attribute pointers moved per draw | either | 6, 20, 94 | 1.3, 7.4 MB | **wrong**: see the first rule below |

- Where indices live, their size and refilling the array straight after the call make no difference.
- **In the game** (Artisans, 30 window grabs, `terrain_gpu=2` with `glDrawElements` put back): the 11 pictures with up to 61.5 MB of copies were right. Of the 19 with 65.6 to 369 MB, 14 were broken. With indexed draws only up to 20 MB of copies a picture, 13 of the 14 were identical again and one differed by a single Vita pixel (4 of the grab's).
- Two others (1800 and 2100) had wrong menu text, with the cap too. It isn't the draw path: it also came in runs with ranges (2 of 3 short ones) and in #355's with `terrain_gpu=0`. With the texture atlas decoded by the GPU (`atlas_cpu=0`) it didn't come in 3 runs, so Vita3K probably misses some of the CPU's writes to the atlas.

**What it costs** (all 35 levels, from the decoder's buffers):

| | Mean | Worst |
|---|---|---|
| Draws a picture (classes a level has) | 2.5 | 5, Artisans and Peace Keepers |
| Index bytes a picture | | 32 KB (section 4) |
| Vita3K's copies a picture, HP with 6 attributes and LP with 4 | 6.1 MB | 12.3 MB, Artisans (High Caves 11.1, Toasty 2.7) |
| Vertex bytes a picture | 0 | 0 |

vitaGL copies the indices once, into its own memory for the frame. With every attribute in a buffer it doesn't scan them.

Ranges (`glMultiDrawArrays`) would also be right, but each range is a GXM draw: at least one per visible sector, 66 a picture on average and 114 at worst, and each quad would need six vertices, not four. They stay the way back if the hardware check fails.

**Rules for step 3**
- **Don't move an attribute's pointer past 64 KB into a buffer.** vitaGL keeps the offset in 16 bits (`custom_shaders.c`, `handle_packed_vbo_attrib`, into `SceGxmVertexAttribute.offset`) and draws the wrong vertices, on a real Vita too by the code. Keep HP and LP in separate buffers with pointers at the start, as the decoder's are.
- **Don't use `glDrawElementsBaseVertex`:** vitaGL adds the base to GXM's index-format value (`draw.c`; read, not tested).
- **Keep a picture's copies under 21 MB** by the rule above, all indexed draws together. Vita3K can have three pictures in flight, so 64 MB is only safe for one. Artisans, at 12.3 MB, can't have every class drawn twice.

### Hardware runs to queue
Each needs the owner's yes. The step's report leaves the script, the VPK and its SHA-1.

| Ready after | A/B, one VPK | Measures | Question |
|---|---|---|---|
| **#367** | `tools/vita/drawpath`, a program of its own | Right or wrong per path; time a frame for 1 and 6 indexed draws against 114 ranges | Does the SGX draw indexed triangles right, as 5b expects? |
| **Step 1** | `terrain_gpu` 0, 2, 3 on Artisans and Toasty | GPU ms per picture, render thread ms, late vblanks; window captures | Does the depth test cost anything on the SGX, and is the order right there too? |
| **Step 3** (the main one) | `terrain_gpu` 0 and 1, same routes, distance 1× and maximum | The same, plus game thread, terrain, walk and `expand` ms; free video memory | Is it faster, and by how much? |
| **Step 5** | 0 and 1, routes with walls at the camera | The same; captures of clipped faces | Does the SGX clip as Vita3K does? |

Step 1's run is worth queuing first: if the depth test is dear on the SGX, steps 3 to 6 change. Steps 2 and 3 can go on meanwhile, at the risk of that rework.

## 6. Go or no-go

### What the host, Vita3K and PCSX-Redux can settle

| After | Continue if | Drop if |
|---|---|---|
| Step 1, pictures: **passed** (5a) | Mode 2 is identical to mode 0, and mode 3 differs only in terrain ties | Differences remain that need a key image or a second pass |
| Step 3, pictures | Every difference is wobble removed, or a bug with a known fix | Order or crack errors remain that only the CPU walk can avoid |
| Step 3, CPU work | At least 45% of the terrain's primitive bytes and wobble-fix records gone in Artisans and Toasty at maximum distance (section 3 predicts 52% and 58% of the bytes) | Under 25% |
| Step 3, GPU work | At most 12,000 terrain vertices and 6 added draws a picture; pixels shaded (`gpu_fill=1`'s model) within 5% of today | Over 20,000 vertices, or a draw per sector is needed |
| Step 3, Vita3K's copies (5b) | Under 21 MB a picture in every level | They can't be kept under 64 MB: then Vita3K can't judge it |
| Step 3, memory | At most 6 MB of video memory in the worst level | Over 10 MB |
| Any step | Game state identical on and off | The game must read or write differently |

Passing these means "worth a hardware run". It doesn't mean faster.

### What only hardware can settle

| After | Turn it on if | Drop if |
|---|---|---|
| Step 1 | GPU time rises at most 1.0 ms a picture (6.9 mean today) | It rises more than 2.0 ms |
| Step 3, CPU | Game thread plus walk fall by at least 2.0 ms a vblank in Artisans and Toasty at maximum distance | They fall by less than 1.0 ms and the picture isn't clearly better |
| Step 3, GPU | Worst window at most 11 ms a picture | Over 13 ms |
| Step 3, frame rate | No more late vblanks than with 0 | More, on either route |

The thresholds are my judgement. 11 ms leaves about 5 ms of a 16.7 ms frame. Between two columns, the pictures decide.

## 7. Risks

- **Cracks** where a CPU-drawn near face meets a GPU-drawn far one: the two positions come from different arithmetic. Step 3 counts them; step 5 removes most.
- **Folded quads.** The PS1 culls a quad only when both halves face away; the GPU culls each half. List the cases in step 3.
- **Vita3K** gets some shader divisions and branches wrong (notes in `gpu_gl.c`). Keep the shaders free of both.
- **Vertex load.** The GPU gets whole sectors, including faces it then collapses: up to 10,542 vertices a picture, against 2,831 triangles in all today (Artisans).
- **Room for the slot:** solved in step 1. Two bytes no GPU renderer read hold it.
- **Indexed draws in Vita3K:** right only while a picture's copies stay under 64 MB, and sure to be under 21 MB (5b). Count them in every step; a level that goes over needs fewer attributes or draws, not another path.
- **Draw count.** Step 1's two passes add 20 to 24 draws a picture, and the draw count drove GPU time on the SGX before (D74). Only a hardware run can tell.

## 8. If it works

- **Mobys:** the same static buffers and shader, with the animation blend between two frames in the shader and one key per moby. This would close #351.
- **Shadows and glows:** float corners from the same matrices would close #329 and #348.
- **Portal sky:** a static mesh at the last slot would close #347.
- Terrain itself would need no wobble-fix lookups, about half of its records today.

## 9. Sources

- **OpenPete** (MIT, © its authors), read at f5ec9f6f: `core/include/openpete_terrain_cache.h`, `core/include/no_lod.h`, `core/include/openpete_native_render.h`, `core/renderer/native_render.c`, `core/renderer/native_terrain_cache.c`, `core/renderer/no_lod.c`, `games/common/renderer/terrain.c`, and the shaders `terrain.vert`, `terrain_key.vert`, `terrain_key_cache.frag`, `psx_key_contest.glsl` and `psx_moby_snap.glsl` in `core/rhi/shaders/`. The large files were read in part. No code is copied here; a step that adapts some follows D306.
- **Run folder** (not in git): `runtime/autopilot/runs/vita/issue-340-1/`.
