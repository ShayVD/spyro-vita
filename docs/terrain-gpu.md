# Terrain in float on the GPU: the design (#340, stage 1)

**Status:** steps 1 to 6 are built (#355, section 5a; #356; #357, section 5c; #358, section 5d; #359, section 5e; #360, section 5f). With `terrain_gpu=1` the GPU draws all opaque terrain of a level from buffers, near faces, moving terrain and the in-between frame included, at a distance of its own. **On the Vita it is on by default since #404 (DNNN)**, with `handover=4` (`docs/moby-gpu.md`); `terrain_gpu=0` in `config.txt` turns it off. The Vita has measured the two together in Artisans, Toasty and Ice Cavern, the longest distance included (section 6, "Measured on the Vita"), with the US disc and on one Vita; the PAL disc isn't measured. On the PC and the PS4, where nothing is measured, it stays 0. Below, "off by default" and "not measured" are what was true when each step was built.

**The idea.** Today the game's code projects each terrain vertex to a whole pixel, and the wobble fix (`src/platform/common/vcache.c`) looks up the exact position afterwards. Here the terrain's static data goes into GPU buffers once per level, and the vertex shader transforms it in float. OpenPete does this (`github.com/tyscorp/openpete` at f5ec9f6f, MIT).

**Proposal in short**
- **Order comes from a depth buffer that holds the PS1's own painter's order**, not distance. A face's depth is its place in the ordering table (OT). Terrain writes it; everything else is drawn as today and only tests it.
- **Step 1 needs no terrain data at all.** It draws today's terrain triangles through that depth buffer. The picture must be identical to today's, so it tests the riskiest idea alone, pixel for pixel.
- **The GPU takes the middle and far faces first.** Near faces, semi-transparent faces and sectors at the camera stay on today's path until a later step. That first cut removes about half of the terrain's CPU work, not all of it (section 3).
- **The speed gain was open here.** Only a hardware run could show one, so the switch stayed off until #404.
- **Step 1 on the real Vita (D332, 2026-12-23): the depth order costs the GPU nothing.** A picture takes 6.88 ms with `terrain_gpu=0`, 6.61 with 2 and 6.60 with 3 in Artisans (three runs each, within 0.01), and 6.37, 6.09, 6.09 in Toasty (one run each). Late vblanks in Toasty were 45, 54 and 64: one run each, so not yet told from chance.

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
| Mobys | lit ones: the whole moby in one slot; regular and specular ones: each face in its own, around the moby's depth (`moby_hand.c`; `docs/moby-gpu.md`, section 4) |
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
| Vertex buffers (32 B HP, 24 B LP; 36 B since #370, 5e) | 864 KB | 1,160 KB, High Caves |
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
- **The fog palettes are straight lines** to one colour, a level of 16 in each channel (one tile in Dry Canyon differs). **Corrected in step 3:** row k is `(k - 1/2) / 16` of the way there and row 0 none of it, not `k / 15` of the way to row 15's own colour. The palettes' levels are rounded down, which the half row takes up. The first form left dark texels too light and bright ones too dark by 0.7 of a level; the new one leaves 0.02 (Artisans; the mean error of a texel falls from 0.33 to 0.23 of a level). So the fragment is `texel * A + B`, with A and B from the vertex shader and one texture read.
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
- **HP vertex, 32 bytes:** position in level coordinates, the offset to the face's centroid (the shader's one input for key, band and fog row), near and far colours, atlas position, flags. **LP, 24 bytes; 36 since #370,** with the offsets to two more of the face's corners (5e).
- **No per-sector constants.** Level coordinates are whole numbers of at most 18 bits, so a 32-bit float holds them and the camera's exactly, and `position - camera` loses nothing.
- **Vertex shader:** transform; key from the centroid; collapse the face when it is outside its band or past the distance limit; fog into A and B.
- **Fragment shader:** one texture read, `texel * A + B`. A second, untextured program for LP and plain faces.
- **One merged draw per class.** A draw per visible sector would add up to 114 to today's 104 a picture, and on the SGX the draw count drove GPU time (D74). So the visible sectors' indices are copied into one small index buffer per frame: at most 32 KB in the worst level measured. Every level has under 65,536 buffer vertices, so 16-bit indices are enough. `glDrawElements` with the indices in client memory (section 5b).
- **Winding** is fixed when the buffer is built. Double-sided faces get their own range with culling off.
- **LP** was drawn a little inside the HP's range until #370: the HP covers it, except where the LP's outline is the wider one (5d). Now the shader drops the faces the game drops (5e).

### Near plane
In steps 3 and 4 no GPU face can reach the camera: close sectors stay on the CPU, so `w` is always positive. Step 5 (5e) removes that and relies on the hardware's clipping. vitaGL's W-clamp setting stays on (5e).

### Animated sectors
The plan was a dynamic buffer per animated sector with two values a vertex, blended in the shader. **Step 4 built something smaller (5d):** only the faces that changed are sent, and nothing is blended, because the CPU path shows moving vertices at the game tick's place too.

### 60 fps
With 60 Hz logic (`interp=4`, the default) most pictures are real frames. The in-between frame comes from the presenter (`src/game/pres/`), which draws from a snapshot on its own core. It uses the same buffers with its own blended camera and visible-sector list (5d).

### Longer draw distance
`lod.c` lengthens the HP range today by filling more of the primitive buffer. On the GPU path the limit is a shader value, so the primitive buffer isn't used. Since step 6 that terrain also has a distance of its own (5f). Culling, "was drawn" and the fog levels' 1× rule (D320) stay as they are. The game must not see a different distance (D30, D49).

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
- With mode 1 a list with none of the GPU's terrain in it goes the same way since #404: the wobble fix off, a texture filter, a level that loads, the title, an attract demo in 16:9 (5d), cutscenes, the credits. Before, it was drawn with mode 3's keys, which can swap two terrain faces in one slot when one is see-through. `tests/walk` compares such lists with mode 0's, alone and beside a keyed one.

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
| A picture due in the middle of a list (Vita, `present_due=1`) | modes 2 and 3: a later part's keys are all nearer, so the depth lost with the scene isn't missed. Mode 1 sends the whole ground first and needs its depth until the list's end, so the picture waits for that end (#404, `s_ground` in `gpu_thread.c`; section 5e) |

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

### 5c. Step 3 as built (#357)

**What the GPU draws with `terrain_gpu=1`:** every opaque face from 0x2000 of `zsum` out, HP and LP, in at most one draw per class. **What stays with the CPU:**

| Stays | Why |
|---|---|
| Sectors with the "close" flag, whole | they can reach the camera |
| HP faces under 0x2000 that the game may cut up | step 5 |
| Semi-transparent faces | they blend in the walk's order |
| Sectors whose data changed since the mesh was built, for the rest of the level | done in step 4 (5d) |
| The presenter's in-between frame | done in step 4 (5d) |
| Everything while a level loads, on the title, in cutscenes and in the credits | the data isn't settled |
| Everything with `subpixel=0`, and on the Vita with `tex_filter=1` | the GPU's faces have exact places and exact texels only |
| Everything when the mesh is refused (malformed sector, no room) | never a hole |

**How a frame goes**
- `EnvDraw` asks `terrain_frame` for a packet: the camera and the visible sectors. A sector is claimed only when the renderer has said that it holds the mesh.
- `DrawLowSectors` and `DrawHighSectors` skip what is claimed, face by face. A sector with nothing left skips its transform and loop. The drawn-faces table (`D_8006FCF4`) still gets its 1s, because near neighbours read it.
- The packet travels in the list as a split of its own (`PSX_TERRAIN_TEXTURE`). The renderers draw it at the start of the first pass of 5a, with the same depth keys.
- **Inside a slot** the key also holds up to 0.75 of a step for the face's place in the slot. So two terrain faces in one slot are ordered by depth, where the PS1 orders them by insertion.
- **The fill rule's marks (#354)** finish some 48 draws after the mesh. The renderer then writes them into the LP vertices and uploads that one buffer again, once (`terrain_marks`; `tests/terrain`, mutant 8). On its examples 1 to 3 mode 1 shows the same land as mode 0 at 2x and at 4x, with the drawn distance logged in both (`g_lod_k` 512 and 1,024 throughout). What differs is texture and sub-pixel edges, and in example 3 mode 0's one-pixel strip of sky in the far water is gone.
- **The textures** are 32x32 tiles in a 512x256 atlas, decoded from the PS1 VRAM. A tile is decoded again when its pixels or colours in VRAM change.

**The seam** (`VcNotes` in `psx_vcache.h`). In a list with GPU terrain, each terrain face the CPU still draws leaves a note: where its record is and its corners as the GTE took them, 28 bytes. The walk uses it only for a corner that the vertex cache couldn't place, and works that one out exactly. Corners behind the eye or clamped stay as they were.
- With `terrain_gpu` 0, 2 or 3 nothing is noted and the walk takes its old path.
- The notes live in two sets, one per native-draw record pool, with the records' own rule: a pool isn't written while its list is walked. In step 3 the presenter had no notes; since step 4 it has a set of its own (5d). `tests/render_ctx` (`render_ctx_link`, linux32) holds the first half; it caught a presenter's call that could close the game's open set.
- `tests/vcache/test_vcache_seam.c` holds two vertices on one pixel. Its mutant is the old behaviour, and it fails.

**Counters.** Mode 0 against 1 on the headless host, 270 lists a level from each level's start (Artisans: 7,400), draw distance held at 4x. "Net" counts the seam notes as cost. No times.

| | Terrain's primitive bytes gone | Net of the notes | Wobble-fix records gone |
|---|---|---|---|
| Artisans | 58% | **54%** | 50% |
| Toasty | 68% | **67%** | 58% |
| All 35 levels | 62% | 59% | 54% |
| The three lowest: Tree Tops, Twilight Harbor, Metalhead | 5, 15, 20% | -7, 5, 7% | 3, 8, 19% |

- **These are views from where a level starts.** The Vita3K routes move about, at up to 2x and the same distance in both modes:

| Route | Bytes gone | Net of the notes | Records gone |
|---|---|---|---|
| Artisans | 52% | 47% | **36%** |
| Toasty (with Artisans before it) | 64% | 62% | 52% |
| Stone Hill (with Artisans before it) | 65% | 62% | 58% |
| Dark Hollow | 59% | 55% | 44% |

- The three lowest keep most of their terrain on the CPU at the start (near or changed sectors, steps 4 and 5). In Tree Tops the notes cost more bytes than the claim saves.
- At 2x the shares are nearly the same (Artisans 54%, Toasty 67% net).
- **GPU work a picture:** 2 draws in Vita3K, at most 3 for a short while in Stone Hill. Vertices, the most in any picture on the Vita3K routes: 4,985 in Artisans, 9,327 in Stone Hill. In the tour of all levels (host) 31 of 35 stay under 12,000 at every distance. Four go over it in some pictures: Gnasty's Loot at 1x (12,145), Sunny Flight at 2x (13,469) and 4x (14,236), Ice Cavern at 2x (12,288) and 4x (15,049), and Crystal Flight at 4x (12,956). Indices: at most 17,652 (35 KB).
- **The picture's draws in all fall**, for example from 251 to 183 in Toasty and from 244 to 120 in Stone Hill, because the batches between terrain faces join.
- **Pixels shaded** (`gpu_fill=1`, Vita3K at 2x): within 2.2% of mode 0 on the Artisans and Toasty routes, never more than 0.6% above it. The meter doesn't model the depth test.
- **Memory:** at most 1,309 KB of vertices and indices in a level, plus the 512 KB atlas. No level was refused.
- **Vita3K's copies:** at most 10.6 MB a picture over all levels at 1x, 2x and 4x (Icy Flight).

**Pictures.** With the distance held on both sides (`dd_budget=0`), nothing is missing on any route. On the PC each difference was split with diagnostic builds. Pixels of 2,088,960, over 0 / 8 / 32 steps:

| Shot | All | Wobble removed: the CPU's faces at exact places give the same | Ties in a slot | Left |
|---|---|---|---|---|
| Artisans, 7180 | 92,350 / 39,612 / 6,664 | 85,021 / 36,734 / 5,696 | 0 | 8,087 / 2,950 / 929 |
| Artisans, 6800 | 131,445 / 59,486 / 8,598 | 125,188 / 55,843 / 7,534 | 177 | 14,398 / 5,918 / 1,312 |
| Stone Hill, 8340 | 70,452 / 33,115 / 9,739 | 54,120 / 26,825 / 8,484 | 43 | 18,440 / 6,702 / 1,301 |
| Stone Hill, 8720 | 50,110 / 22,094 / 2,667 | 44,665 / 19,897 / 2,440 | 1 | 6,731 / 2,474 / 247 |
| Toasty, 13940 | 27,336 / 8,436 / 966 | 12,243 / 3,026 / 527 | 0 | 13,087 / 4,615 / 170 |

What is left has these causes: faces drawn affine by the CPU and in perspective here; faces so thin that the GTE's whole-pixel test culls them and the GPU doesn't; faint colour differences on far faces (below); and corners of mobys, whose pixel is no longer shared with a terrain vertex, so the wobble fix finds their place.

**The faint differences cover most at 1x**, up to 17% of a picture (Artisans, 352,871 pixels on the PC, 14,694 of them over 8 steps; Vita3K the same). Two causes:
- **2 to 8 steps: the fog palettes' rounding.** With the fog's palette row held at 0 on both sides, 284,590 such pixels become 12,655.
- **One step:** 207,184 pixels keep it without the fog. By the code it is the vertex colours, which the CPU cuts to whole numbers after fading and the shader doesn't. Not tested on its own.

Where nothing is claimed (the title, menus) mode 1 is mode 0 since #404: a list without a packet goes out without keys. Until then 4 to 624 pixels of a Vita3K grab differed there along edges between two terrain faces: mode 3's tie (5a), because the CPU's terrain went through the same depth pass. What is left of it are the few lists that bring a new mesh to the renderer: they have a packet, nothing is claimed in them yet, and they are still keyed (on the PC one for each mesh, on the Vita 3 to 4).

**The draw-distance limiter can hold a longer distance with `terrain_gpu=1`.** It measures the primitive bytes and records of a draw, and there are fewer (Stone Hill in Vita3K with `dd_budget=1`: 1.09x against 1.57x in one window). So compare pictures with `dd_budget=0`. The game's state doesn't see it: traces and saves are the same.

**A check that needs hardware:** `terrain_check=1` draws every vertex of a level through the shader and compares it with the C stage. On the PC 0 differ. Vita3K reads back zeros (D35), so there it checks nothing and says so.

For the isolated edge pixels in #413, compare three matching Vita runs with `terrain_gpu=1` and `shot_hd=1`.
Use `terrain_check=0` for the reference. With `terrain_check=2` a textured fragment whose UV falls outside its
32×32 tile turns magenta. With `terrain_check=3` it takes the nearest edge texel. Both probes clamp the UV to
the first and last texel centres. Each triangle names a single tile, from the tile number for ordinary faces
and the absolute UVs for near pieces. Rounding the interpolated tile number recovers that common integer.
The probes add a varying and may change interpolation precision. A missing marker alone cannot rule out a
sampler precision difference or a coverage gap.

Match the camera and settings of the original captures before comparing. Run
`python3 tools/vita/terrain_pixels.py --compare toasty REFERENCE MARKED CLAMPED` with the three capture folders.
The Toasty route needs HD shots at 11700, 12000, 12300, 12600, 13200, 13500 and 13700.
Use `stone` for Stone Hill at 8400 and 9000. The distance is the smallest maximum RGB channel difference
from the four adjacent pixels. The comparison counts new magenta pixels absent from both other captures,
lists up to five examples outside the targets and counts all RGB changes between reference and clamp.
Check any unexplained differences between mark and clamp before interpreting a changed target. An object
moving between captures can also change the counts.

At Stone Hill 8400 the two GPU captures in `hw-vh359s1` and `hw-vh359s2` match across the entire RGB frame.
Four more isolated blue pixels at (538,351), (577,340), (584,338) and (708,303) line up with the two
original points at (446,377) and (492,364). All six are within 0.04 pixels vertically of the line through
the endpoints. They differ from every adjacent pixel by at least 93 in one channel. In the CPU capture
`hw-vh359s0` each has a neighbour within 13. This locates a repeatable edge but does not distinguish an
out-of-tile texture sample from a gap between faces.


The check draws each vertex three times with `glDrawArrays`, and vitaGL's own index list for that holds 49,152 entries (`MAX_IDX_NUMBER`). Until #388 it drew a level in one call, so with over 16,384 near vertices (29 of the 35 levels) it read past the list: in Metalhead 3,753 of 20,137 and 10,031 of 26,415 vertices had no pixel, and up to 2,429 differed. The far shader, under the limit, had 0 differences. It now draws at most 16,384 vertices a call and says so when a level has more than its target's 32,768 pixels (the disc's most is 27,359). The game's terrain uses `glDrawElements` with its own indices and never had this limit. The new check hasn't run on hardware yet; until it has, the near shader there is unproven.

### 5d. Step 4 as built (#358)

**New on the GPU with `terrain_gpu=1`:** sectors the game moves, recolours or retextures, and the presenter's in-between frame. **Still on the CPU:** the rest of 5c's table, and a sector whose *faces* changed (none in the 35 levels' tour).

**Changed sectors**
- `SectorLists` tells the mesh which sectors it has just animated. Six more sectors a frame are compared with what was built, in case something else writes them; after a jump in the game's tick (a loaded state) all are. An earlier tick or another level builds a new mesh.
- A sector that may have moved is compared word by word with what its mesh was built from. The faces that name a changed vertex or colour are decoded again. The renderer draws those from a small dynamic buffer and the sector's other faces from the static one, in the same class draws' two halves.
- **Why only the changed faces:** the first version sent whole sectors. In Tree Tops and Metalhead it sent more bytes than it saved (net -53% and -46%). A light changes the colours of 3 to 24% of a sector's vertices in most levels.
- The near test uses the reach of the vertices as they are now, so a face that moves towards the camera goes back to the CPU in the same frame.
- **Textures:** each packet carries its frame's texture records. A tile whose record or pixels changed is decoded again, alone.

**No buffer in flight is written**
- There are four pools of 4,096 HP and 1,024 LP vertices (152 KB each; 8,192 HP since step 5). A pool is only appended to, each picture starting on a fresh 64-byte line, and it is refilled only when its last picture is at least 3 swaps old.
- **Vita:** 3 swaps is what vitaGL's own circular pool relies on. If a pool is due earlier, it gets new memory; if there is none, the renderer waits for the GPU. This never happened in Vita3K. The atlas has four copies under the same rule.
- **PC:** `glBufferSubData` and `glTexSubImage2D`, which OpenGL orders after earlier draws.
- A frame's data waits in a 512 KB ring per side until the renderer has placed it. No room means the CPU draws that sector (0 times in every run).

**The in-between frame**
- The game thread checks before the presenter starts that the mesh is this level's and ready. The presenter then claims sectors with its own camera, from its snapshot, and keeps its own packets, notes and counters.
- Moving vertices are drawn at the game tick's place, as on the CPU path.
- Both frames share the pools. A version is sent once, so the game's frame after an in-between one usually sends nothing.
- **A logic draw whose list nobody sees builds no mesh** (#404, `terrain_frame_hidden`). In an attract demo at 16:9 the picture is the presenter's and the logic draw is hidden (D129), so its packet reaches no renderer. A mesh was built there all the same, and a level's mesh is only replaced once the renderer has taken it: after two demos, or a level and a demo, the GPU drew no land until the program ended, without a word in the log. Now the demos' land is the CPU's, as it always was on the screen, and the first shown draw after them builds.
- `pal50=1` on a 60 Hz display hides the logic draw too (D148). There the GPU draws the land of a level only after a cut in it has shown a logic draw: in the host's walk through Stone Hill's portal it never did, before #404 or since. The picture is right; it only costs what it did. The PAL disc as it runs by default (US timing) isn't concerned.

**Counters, game frame**, as in 5c (host, 60 Hz logic, 4x held, 270 lists a level). "Sent" counts the uploads as cost too.

| | Bytes gone | Net of the notes | Net of the notes and what is sent | Records gone | Step 3, net |
|---|---|---|---|---|---|
| Tree Tops | 40% | 38% | **22%** | 26% | -7% |
| Twilight Harbor | 35% | 30% | **30%** | 8% | 5% |
| Metalhead | 66% | 64% | **56%** | 47% | 7% |
| Artisans | 62% | 60% | **60%** | 53% | 54% |
| Toasty | 68% | 67% | **67%** | 58% | 67% |
| All 35 levels | 69% | 67% | **66%** | 59% | 59% |

- Most sent a list: 15.4 KB on average in Peace Keepers, then 12.5 in Terrace Village, 9.3 in Tree Tops, 7.5 in Metalhead.

Vita3K, the owner's routes at 60 Hz logic (`dd_budget=0`), windows with GPU terrain:

| | Bytes gone | Net of the notes | Records gone (step 3) | Most vertices |
|---|---|---|---|---|
| Artisans, moving | 60% | 58% | 42% (36%) | 4,757 |
| Toasty | 65% | 63% | 53% (52%) | 4,934 |
| Stone Hill | 69% | 67% | 61% (58%) | 9,607 |
| Dark Hollow | 65% | 63% | 49% (44%) | 4,722 |

Artisans' records are still under the 45% aim: its near and wall faces are step 5's.

- **Draws:** at most 4 (Jacques, Icy Flight). **Vita3K's copies:** at most 10.4 MB a picture over all levels at 1x, 2x and 4x.
- **Vertices over 12,000 in a picture:** Gnasty's Loot 12,167 (1x) and 12,213 (2x), Sunny Flight 13,469 (2x) and 14,236 (4x), Ice Cavern 12,288 (2x) and **15,049** (4x), Crystal Flight 12,956 (4x). New, because their moving sectors now count: Dream Weavers 12,996 (2x) and 12,622 (4x), Lofty Castle 12,199 (2x) and 12,299 (4x).
- **Memory in the worst level:** 1,386 KB of vertices and indices, 608 KB of pools and 2 MB of atlases: 3.9 MB of video memory.

**Pictures**
- **Compare the same moment.** A PC shot isn't tied to a tick: two runs of mode 0 can differ by 1.8 million pixels while the camera moves. The log gives the vblank each shot was really taken at. The figures below are from pairs taken at the same moment.
- Pixels of 2,088,960 on the PC, over 0 / 8 / 32 steps, mode 0 against 1 at 2x:

| Shot | Differs | Cause |
|---|---|---|
| Tree Tops 8105 | 172,697 / 52,695 / 31,744 | wobble removed: the CPU's faces at exact places give the same |
| Metalhead 8100 | 87,144 / 6,375 / 1,248 | wobble removed about half. The rest, by the pattern: step 3's faint colours, corners of the CPU's own terrain, and the LP's outline beside a far tower |
| Metalhead 8100, in-between | 41,122 / 6,072 / 1,132 | the same |
| Metalhead 8580, in-between | 14,553 / 2,522 / 1,238 | the LP's outline |
| Gnasty Gnorc, most in a level shot | 582 / 280 / 30 | corners of mobys |
| Gnasty Gnorc 7700, in-between | 13,945 / 540 / 5 | corners of the CPU's own terrain, by the pattern (the door before the camera) |
| Blowhard 7700 | 30,429 / 3,297 / 557 | corners of the CPU's own terrain (below) |
| Blowhard 8100 | 58,315 / 30,755 / 113 | the same; no GPU face is in view |

- **Corners of the CPU's own terrain.** When two terrain vertices share a pixel, the wobble fix leaves a CPU corner on the whole pixel. If the other vertex is in a claimed sector, the CPU no longer transforms it, so the corner gets its exact place and its face's texels move by up to a pixel. In a dump of Blowhard's CPU corners, 1,217 of the 1,239 that changed did so this way. Mode 1 is the more exact one. Step 3's build gives the same pictures at 8100, bit for bit.
- Measured with a diagnostic build: wobble removed, Blowhard's corners, and the LP's outline (gone when the LP isn't drawn). The others are read from the pictures.
- Vita3K shows the same classes in Tree Tops, Metalhead and Gnasty Gnorc, real and in-between frames. Nothing is missing.

**A difference that step 3 has too** (the same at 20a98ba4): far, small things such as Metalhead's towers get a strip up to two PS1 pixels wide beside them. It is the LP model. The game drops an LP face when all its corners are too near; the shader knows only the centroid, so it draws faces up to 0x20 slots inside the HP's range. 5c took them to be covered by the HP, but the LP's outline can be the wider one. **Fixed in step 5 (#370, 5e).**

**Checks for stale terrain.** A diagnostic build compared every sector taken as unmoved with the game's data, in the tour of all levels, over a level change, two deaths and three loaded states: 1.6 million comparisons in the tour, 0 stale. `tests/terrain` (`check_moving`, `check_parts`) moves random words and compares every triangle with a fresh mesh's. Mutants 9 to 14 cover a stale version, the fence, the ring, the near test, a texture record and the runs of moved faces.

### 5e. Step 5 as built (#359)

**The low-poly strip beside far towers is gone (#370).** An LP vertex now also holds the offsets to two more corners of its face. The fourth is four times the centroid's offset less both, so the shader has every corner's depth and applies `DrawLowSectors`' own rule: past the near limit by the centroid, or up to 0x20 slots short of it with one corner past it.
- **Cost:** 12 bytes an LP vertex and two attributes. Vertex buffers are 967 KB on average and 1,319 KB at worst (864 and 1,160 before). No draw is added.
- **Checked** in `tests/terrain` against `env_hand.c`: of 39,020 LP faces in that range the game drops 24,272 for their corners. The stage gives another answer for none of them, and for 5 whose centroid is on the limit itself. Mutant 15 leaves the rule out.
- Metalhead 8580, in-between, on the PC: 12,521 / 2,173 / 1,036 pixels over 0 / 8 / 32 (14,553 / 2,522 / 1,238 before). The strip is gone there and in Vita3K.
- **What is left there is a line on the horizon,** one to three pixels high, that develop has too. It is far ground that mode 0 loses: the game drops an LP face whose area is 0 after its corners are cut to whole pixels, and the GPU doesn't cut them. With such faces drawn in a diagnostic build of the CPU path, the horizon's pixels over 32 fall from 630 to 3.

**Near faces and close sectors are the GPU's too.** With `terrain_gpu=1` it now draws all opaque terrain of a level. **What stays with the CPU:**

| Stays | Why |
|---|---|
| Semi-transparent faces (6 levels, section 2) | they blend in the walk's order |
| A sector whose faces changed, or that the mesh refused | the buffers don't hold it. None in the tour of 35 levels |
| A sector with no room for its near faces (4,096 vertices a picture, or a full pool) | the CPU has the right order, where a whole face hasn't. Counted in the log as "not cut"; none in any run |
| Loads, the title, cutscenes, the credits; `subpixel=0`; the Vita's `tex_filter=1` | as in 5c |

**Why pieces, not whole faces with a finer texture.** The game gives each piece of a cut face its own OT slot. One slot for the whole face puts it on the wrong side of Spyro in 812 of 2,786 lists on the Stone Hill route, and in every list at the start of Beast Makers and Alpine Ridge.

**How**
- **Whoever draws the frame picks the faces** (`side_cut`), as part of the claim: the game thread, or the presenter with its own camera. A face goes in when its zsum is under 0x2000, it isn't wholly outside the picture (with 16 pixels to spare) and its front is towards the eye. The packet holds only its number, 2x2 or 4x4, and the texture's records.
- **The renderer makes the pieces** (`terrain_place`, `pieces`) the first time a picture needs them and keeps them in the moving faces' pool until the pool comes round. The points, colours and texture corners are halved in the game's order and rounding. The two frames of a pair share the pieces of a face.
- **The hardware clips them.** No near limit applies to a piece, so one whose middle is behind the camera still shows its front part.
- **Closed edges.** A cut face's middle points don't lie exactly on its edge, and its neighbour may not have them. Each edge gets flat triangles between its points, like the game's `EdgeTriangle`, but always: the renderer doesn't know the neighbour. **They are needed on the GPU too:** without them a dotted line of sky shows where a cut face meets a whole one (Stone Hill 7960 on the PC, 390 pixels over 32). With them it is gone, as in mode 0.
- **An edge's triangles are left out where the face shows its back** all along that edge. They are drawn both ways round, so nothing else hides them, and beside the camera they aren't thin: with the camera inside a tree one crossed the whole picture as a dark line (mutant 24). Along an edge of a cut quad the side the eye is on changes evenly from corner to corner, so the triangles at the two corners decide it.
- **A moved sector's pieces are known by its whole version.** A 32-bit mix of it kept old pieces after about one move in 128, because a vertex that moves along x changes only the version's top bits (mutant 25).
- **Textures.** One 512x512 atlas of 64 places of 64x64, a place for a 2x2's picture or for a quarter of the sharper 4x4 one that 48 textures have. A texture that changes, or whose VRAM does, gets another place. A place is used again only when its last picture is 3 swaps old. When none is free, the pieces keep their order and show their part of the 32x32 texture (counted as "soft"; none in any run).

**The seam notes (5c) stay in the code but have nothing to do:** a list whose opaque terrain is all the GPU's notes only its semi-transparent faces. They are still needed for the table's other rows.

**Against the game's own primitives** (`tests/terrain/test_terrain_env.c`, 35 levels, 30 random cameras a sector, walls at the camera among them): 18,413 near faces. The packet has every one the game shows and cuts each the same way. Of 30,929 pieces inside the picture all have the game's texels, colours and corners (to 1.5 pixels, but for the points the game moves on the screen); 272 are one slot off, as in the 0.7% of whole faces. No piece of the game's is missing.

**Two things differ on purpose.** `GridCorrect` moves the inner points of a cut quad on the screen to make up for affine textures; the GPU's textures are in perspective, so its points stay where they are. And a corner behind the camera counts as depth 0 in the game but by its true, negative depth here, so a piece across the camera's plane can be a slot or so nearer. That one can be seen when the camera stands in a wall: the wall covers a part of Spyro that the game draws in front of it, and single pieces of him can stick out (Gnorc Cove; #404's report, left for #411).

**Counters, game frame**, as in 5d (host, 60 Hz logic, 4x held, 269 lists a level):

| | Bytes gone, net of the notes and what is sent | Step 4 | Records gone | Step 4 |
|---|---|---|---|---|
| All 35 levels | **97%** | 66% | **97%** | 59% |
| Artisans, Toasty, Stone Hill, Dark Hollow | 100% | 60%, 67% (Artisans, Toasty) | 100% | 53%, 58% |
| Metalhead | 84% | 56% | 100% | 47% |
| Tree Tops | 50% | 22% | 100% | 26% |
| Twilight Harbor | 82% | 30% | 30% | 8% |

- **Records left** are the semi-transparent faces: Icy Flight 71%, Twilight Harbor 70%, Crystal Flight 46%, Gnasty's Loot 25%, Lofty Castle 15%, Dream Weavers 13%. The other 29 levels have none.
- **Most sent a list:** Tree Tops 29.4 KB (net 50%, the least of all) and Peace Keepers 25.4 KB (net 70%). Their lights change colours every frame, and any change in a sector remakes its near faces.
- These are counts, not times.

Vita3K, the owner's routes at 60 Hz logic (`dd_budget=0`), per vblank over the windows with GPU terrain:

| | Terrain's KB | Records | Gone (step 4: bytes net, records) | Most vertices | Copies |
|---|---|---|---|---|---|
| Artisans, moving | 21.9 to 0.0 | 1,615 to 3 | 100% (58%, 42%) | 8,414 | 9.1 MB |
| Toasty | 25.9 to 0.0 | 2,048 to 4 | 100% (63%, 53%) | 8,414 | 6.3 MB |
| Stone Hill | 29.1 to 0.0 | 2,559 to 3 | 100% (67%, 61%) | 11,969 | 8.2 MB |
| Dark Hollow | 16.7 to 0.0 | 1,247 to 3 | 100% (63%, 49%) | 8,414 | 5.5 MB |

No faces were noted, so net of the notes is the same.

**Limits** (all levels at 1x, 2x and 4x): at most 6 draws a picture (4 in most levels), 12.1 MB of Vita3K copies, 1,632 vertices of pieces and 22 near textures of 64. No sector went without room, no texture was soft, no pool was refilled early and nothing was lost.
- **A picture's index list always fits** its buffer, even with every sector in view, some moved, and a full near atlas (`check_room`, mutant 23). Were it ever refused, the picture would have no terrain, so the renderers count it as a lost packet, and the CPU draws the next ones.
- **Vertices over 12,000 in a picture** (1x / 2x / 4x): Ice Cavern 14,346 (2x) and **17,107** (4x), Lofty Castle 12,972 / 15,208 / 15,361, Sunny Flight 13,826 (2x) and 14,593 (4x), Gnasty's Loot 13,510 / 13,526 / 13,429, Dream Weavers 13,340 (2x) and 12,966 (4x), Crystal Flight 13,548 (4x).
- **Memory in the worst level** (Sunny Flight): 1,431 KB of vertices and indices, 1,168 KB of pools, 2 MB of atlases and 1 MB for the near atlas: 5.5 MB of video memory.

**A list is one part on the GPU** (#404). The ground is the first draw, and everything after it is tested against its depth. Two things could come in between on the Vita, and what followed was then drawn over the hills:
- **A picture shown in the middle of the list.** The render thread looks for a picture that is due after every few commands, and when it has nothing to run. Showing one ends the GPU's scene, and the depth goes with it. Now it waits from the ground's split to the last draw of that vertex buffer, and the render thread looks again right after that draw (`ground_over`), which shows a picture that is a vblank late. Without that look the list's own picture was filed first, and as only the newest picture that is due is shown, the one kept back could be dropped. That can still happen to a picture kept back in an idle moment at its own vblank: it isn't late yet and waits for the next boundary (#411). Nothing can starve: a new picture only comes with the end of a list, and any command that isn't part of a list ends the wait too.
- **A VRAM upload.** It is sent before the first textured draw that needs it, which can be the one after the ground. It ends no scene, so the draws after it keep their test (`deferred_issue`), and the CPU's replay of the picture does the same.
- The `gpu N: terrain_gpu=1:` line counts the lists that were cut, those that went on without the ground's depth (that number has to be 0) and the vblanks at which a picture was kept back (`docs/vita-testing.md`). The PC has no render thread, but there too a list that goes out in more than one part loses its test. `terrain_gpu` is 0 there; #411.

**Pictures**, mode 0 against 1 at a held 2x, on the PC, only pairs of the same vblank. Pixels over 32 of 2,088,960, and those left when a pixel may lie 2 pixels off:

| Shot | Over 32 | Left | Cause |
|---|---|---|---|
| Artisans 6800, 7940, 8320 | 12,556, 3,620, 4,408 | 475, 13, 31 | inner points not moved |
| Stone Hill 8340 | 6,222 | 92 | the same |
| Stone Hill 6440 | 15,384 | 2,658 | the same, and a stray line along a cut face that only mode 0 has |
| Dark Hollow 8820 | 16,140 | 9,672 | a wall at the camera: perspective where mode 0 is affine |
| Dark Hollow 8820, 8823, consecutive vblanks | 332, 720 | 3, 3 | no wall at the camera there |
| Twilight Harbor 7620 | 9,038 | 8,611 | a wall at the camera, warped in mode 0 |
| Twilight Harbor 8740 to 9060 | 7,112 to 14,774 | 6,175 to 13,339 | the floor at the camera: **mode 0 tears it and shows holes, mode 1 doesn't** |
| Twilight Harbor 8260 | 7,758 | 4,532 | a floor at the camera: perspective where mode 0 is affine |
| Metalhead 7300 | 8,635 | 7,186 | boards at the camera, bent in mode 0 and straight in mode 1 |
| Metalhead 8420 | 4,119 | 1,997 | inner points not moved |
| Metalhead 8900 | 1,432 | 198 | a stray line on a wall's top that only mode 0 has |
| Metalhead 9060 on, Artisans 8700 | 13,196, 55,235 | 10,361, 43,182 | the pause screen's 512x240 backdrop, which takes one texel a pixel |

- **No hole or crack in mode 1 that mode 0 doesn't have,** in ticks or in-between frames. `crack.py` looked for lines one or two pixels wide in one mode only, and the lines it found were looked at:
  - Twilight Harbor 8420: a line of a texture's border texels at the edge of a cut face. Mode 0 shows the same texels in a third of the columns. It is there without the edge triangles too.
  - Twilight Harbor 9380: Spyro's golden crest, seen edge-on, one pixel wide over 83 rows instead of 15. Not terrain. By elimination it is a corner's place within its pixel (the lookup has no terrain points in mode 1); not traced further.
- **Faces through the camera.** Checked against an exact picture: the same faces, uncut, clipped in a script of its own with a depth per pixel. In Metalhead, on the route (in-between frames, 8699) and with Spyro placed inside a tree, mode 1 has the exact picture's outlines. Mode 0 clamps the corners behind the camera: a tree trunk gets a stray beam and a gap with ground in it, and one placed view is half covered by a dark wedge.
- Vita3K shows the same classes on Stone Hill, Metalhead and Twilight Harbor, its torn floor in mode 0 included.

**The W clamp stays on.** gxm can raise a vertex's `w` to a small positive value before it divides by it. That is on by default (`sceGxmSetWClampEnable`); vitaGL turns it off only when built with `DISABLE_W_CLAMPING=1`, and the installed library isn't.
- **Why on:** the clip depth here is `key * w`, so the hardware's near plane, `z + w >= 0`, is `w >= 0`. A face through the camera is cut at exactly `w = 0`, and the clamp is what keeps its new corners from being divided by zero. Nothing the GPU draws needs it off.
- **Tested both ways in Vita3K:** a diagnostic build switched it off before every terrain draw. All 68 window grabs of Twilight Harbor and Dark Hollow, with walls and floors at the camera, are the same byte for byte.
- **That test can't settle it.** Vita3K's `sceGxmSetWClampEnable` and `sceGxmSetWClampValue` are empty (its public source, read 2026-12-24), so it never saw the difference.
- **Only hardware can say** whether the SGX clips these faces before it clamps, and whether the cut corners land right. What to look for: a wall or floor at the camera that flickers, is torn or stretches over the picture. The step's report leaves a second VPK with the clamp off.
- **If it goes wrong with the clamp on,** take a small constant off the clip depth, so that faces are cut just before `w = 0` and the setting no longer matters. Not built: it moves every depth a little, and nothing shows that it is needed.

**Where the terrain's vertices move.** A diagnostic build listed the animations of all 35 levels once each had loaded (`SectorAnimate`'s `ANIM_LOW_POLY` and `ANIM_HIGH_POLY`), and counted the vertices that differ between an animation's frames. 15 levels have some:

| Level | Sectors, HP / LP | Vertices, HP / LP |
|---|---|---|
| Artisans | 11 / 11 | 323 / 193 |
| Toasty | 4 / 0 | 48 / 0 |
| Peace Keepers | 1 / 1 | 26 / 22 |
| Doctor Shemp | 3 / 0 | 54 / 0 |
| Magic Crafters | 8 / 0 | 75 / 0 |
| Alpine Ridge | 18 / 16 | 124 / 101 |
| High Caves | 10 / 6 | 185 / 114 |
| Blowhard | 7 / 0 | 174 / 0 |
| Metalhead | 7 / 0 | 174 / 0 |
| Dream Weavers | 3 / 3 | 24 / 20 |
| Jacques | 12 / 11 | 217 / 106 |
| Gnasty's World | 29 / 0 | 1,163 / 0 |
| Twilight Harbor | 3 / 3 | 82 / 30 |
| Gnasty Gnorc | 24 / 0 | 337 / 0 |
| Gnasty's Loot | 12 / 12 | 126 / 126 |

- The other 20 have none. Terrace Village, Tree Tops and Wild Flight, among others, animate only colours.
- Most wait for the game (flags 2 when the level starts): doors, gates and platforms. Magic Crafters, Alpine Ridge and Blowhard have 4, 8 and 2 that run from the start.
- **One in pictures:** the wooden doors in Metalhead's outer wall, with Spyro placed in sight of them. Without the animation they are shut; with it they stand open in mode 0 and mode 1 alike, with the ground and wall behind them. The two shots are a vblank apart.

### 5f. Step 6 as built (#360)

**Steps 3 to 5 had already given most of the longer distance.** The terrain's limit and fade are numbers in the shader, and its bytes no longer count against the mobys. What was missing: `lod.c` had one distance for everything, so the mobys' bytes also held back terrain that writes none. Now that terrain has its own.

**What holds the distance**, 4x asked for, macOS host, 60 Hz logic. Mean over the same draws of 30 levels (the flights' visits are too short to count):

| | Mode 0 | Mode 1, step 5 | Mode 1 now: terrain | Mobys |
|---|---|---|---|---|
| Budget of 48 KB a draw | 1.14x | 2.53x | **3.50x** | 2.53x |
| Buffer only | 3.57x | 3.68x | 3.70x | 3.68x |
| 30 Hz logic | 1.89x | 1.89x | 1.90x | 1.89x |
| Route S (Stone Hill), 48 KB | 2.77x | 3.53x | **4.00x** | 3.53x |
| Route H (Dark Hollow), 48 KB | 2.24x | 2.38x | **3.61x** | 2.38x |

- At 48 KB, 25 of the 30 levels end their visit with terrain at 4x. Beast Makers, Misty Bog and Jacques are fog levels and stay at 1x (D320). Dark Hollow and Haunted Towers stay at 1x at their start because the rest of the picture alone is over the budget.
- These are distances, not times. On the Vita `dd_budget=auto` sets the budget from the game thread's time.

**The rules** (`src/game/lod.c`, `limit_terrain`), in a draw whose terrain the GPU has:

| What | Rule |
|---|---|
| **Time** (the 60 Hz budget) | The mobys give way first. Only when they are at 1x and the draw is still over does the terrain come back. The Vita's automatic budget may then go down to 2 KB instead of 48, or a late frame that writes little would never count as late; only after 4 late frames in a row, so one hitch changes nothing |
| **The GPU** | The packet's vertex count. From 7/8 of `LOD_GPU_VERTS` on no distance grows, the mobys' neither, whatever bytes the CPU saves. Over it both come back |
| **30 Hz logic** | At most 2x, as before. That cap is for draws whose *time* nothing measures, and each sector still costs the game thread a visit and a claim, so it stays until a hardware run says otherwise |
| **The near list** | As before: no growth past 2x from 104 sectors, back from 117, the hard end at 127 |
| **Fog levels, a level that loads, a demo's hidden draws, a new level** | 1x, as before. A new gamestate in the same level (a pause, a dialogue) keeps the terrain's distance |
| **Steps** | Up 1/32 of 1x a draw, down 1/16. Never by halves |

- **`LOD_GPU_VERTS` is 20,000, and the Vita has room for it** (2026-12-29, section 6). It is section 6's drop line, in one place (`src/game/lod.h`). On the host's routes no level reached it; on the Vita's walk in Ice Cavern a picture had up to 23,683 and the distance came back, as it should. The 300 vblanks with the most (19,657 on average) took the GPU 4.70 ms a picture, at most 6.78 ms between two pictures, with no late vblank.
- **`LOD_GPU_OWN` 0** (same place) ties the terrain back to the mobys' distance.
- **One distance per sector.** The faces the CPU still draws of it (water and glass in 6 levels, a sector the packet has no room for) use the terrain's distance too, so they end where the land around them ends. They cost 11.7 KB a draw at most (Crystal Flight); the other five levels stay under 5.2 KB.
- **When the GPU stops** (a lost packet, a load, `subpixel=0`), the CPU's terrain is at the mobys' distance in that same draw, and the GPU's starts from there again.
- **The fill rule** (D330, D334) uses the terrain's distance, in the game's frame and the presenter's. The presenter gets both distances with the state it already copies.

**Buffer safety.** `tests/lod/test_lod_gpu.c` draws every level from 30 random cameras with a packet that claims nothing, so the CPU has all terrain at 4x, behind 67,860 bytes of mobys (their most). The world wrote up to 169,988 bytes there. In 31 of 960 views the existing hard stop ended it, and at least the 31,604 bytes that everything after the world can need were left every time.

**Limits at the longest distance** (35 levels, routes S and H): at most **17,140 vertices** and **6 draws** a picture, 12.1 MB of Vita3K copies, nothing lost, no sector sent back. No buffer grew, so the worst level still takes 5.5 MB. Levels over 12,000 vertices, the most at any distance:

| Level | 1x | 2x | 4x | Most |
|---|---|---|---|---|
| Ice Cavern | 9,677 | 14,950 | 17,107 | **17,140** |
| Lofty Castle | 13,778 | 15,384 | 15,361 | 15,463 |
| Gnasty's Loot | 13,662 | 13,663 | 13,429 | 15,117 (1.5x) |
| Stone Hill | 9,896 | 11,673 | 14,300 | 14,300 |
| Dream Weavers | 7,506 | 13,408 | 12,720 | 13,555 |
| Sunny Flight | 9,982 | 12,390 | 11,597 | 12,615 |

The count isn't highest at the longest distance: a sector in the band where it fades gives both its models.

**No pop.** Two runs of the same ticks, one a step further than the other, over the whole way from 1x to 4x (102 ticks, 960x544). Most pixels over 32 in any tick:

| | 1/32 further | 1/16 | Half the extra distance at once |
|---|---|---|---|
| Ice Cavern | 452 (0.09%) | 823 (0.16%) | 19,181 (3.67%) |
| Stone Hill | 206 | 285 | 966 |
| Lofty Castle | 74 | 172 | 551 |

**Pictures, mode 0 against mode 1 at a held 4x.** Most differences are the classes of 5c to 5e (straighter texture lines, outlines, one-pixel edges). The Artisans view inside terrain also differs in visibility.

| Where | What | Most pixels over 32 that differ by more than a 2-pixel shift |
|---|---|---|
| #354's examples 1 to 3 (PC, 1920x1088) | The wall at the camera in example 3 covers the sea in mode 1 at 2x and 4x | 1,109; 4,763 on a horizon line that only mode 0 loses |
| The six levels with semi-transparent faces (host, 960x544) | Water and glass end with the land | 131 to 5,206: textures on near ground and walls |
| Gnasty's World, Alpine Ridge (many moving vertices; PC) | Whole | 241; 30,636 where the camera is inside a rock (below) |
| Artisans, Toasty, Stone Hill, Dark Hollow (Vita3K, 2x and 4x) | The same to the eye | |

- **Camera inside terrain (#374).** Neither difference below comes from draw distance. We ran the US disc in PCSX-Redux with the software GPU and set the camera at `CameraUpdateMatrices` using poses from the host replay. The original framing is narrower and the player is elsewhere. Compare terrain landmarks in `runtime/autopilot/runs/vita/issue-374-1/` with the archived PC shots in `runtime/autopilot/runs/vita/issue-360-1/`.
  - **Artisans, example 3, vblank 7440.** The original game shows sea and sky to the right of the arch, as mode 0 does. Mode 1 fills that gap with a wall at both 2x and 4x. Compare `pcsx-art/shot-9200.png` and `shot-9600.png` with `ex4/ex3b-{0a,1}/shots/shot-7440.png`. The camera position was (69151, 89365, 5905), rotation (0, 160, 1024), occlusion group 3.
    - **Why the wall fills the right side.** At both distances, the near triangle with indices 3184, 3185 and 3186 crosses the eye. Along row 112 its depth falls from 1.75 at x = 320 to 0.51 at x = 480. The GPU clips at zero, so it can draw this whole strip. The software replay clips at one and leaves some sea visible. See `runtime/autopilot/runs/vita/issue-374-2/rays.txt` and `ray.py`.
    - **Host clipping experiment.** Skipping near-atlas samples with interpolated depth below two exposed more sea without moving triangle edges. At each distance we held each of 22 camera placements for eight vblanks and sampled the right half every eight pixels. The number of samples differing from mode 0 by more than 32 in any colour channel fell from 22,839 to 10,144. Fifteen placements improved and seven tied. All 172 control shots on Metalhead and Alpine Ridge matched the unmodified host. See `stablescores` and `fragwalk.sh` in the same folder.
    - **Offscreen shader check.** We replayed the near terrain with its vertex attributes and camera uniforms in Apple’s software OpenGL renderer. At the reported pose the original shader covered 114,340 pixels of the 512 × 240 target. The experimental shader covered 66,764 and left pixel (400, 112) uncovered. Both draw distances gave the same result. This checks coverage only. See `gl/batch.sh` and `gl/score.txt`. The output and cost on the Vita still need testing.
  - **Alpine Ridge, vblank 8260.** The original game also stretches the texture across the rock at lower right. Mode 0 reproduces that smear more closely. Mode 1 keeps the rock in view and shows more texture detail, consistent with the perspective correction in §5e. Compare `pcsx-alpine/shot-11480.png` and `shot-12480.png` with `mv/lvl22-{0a,1}/shots/shot-8260.png`. The replay camera at 8260 was at (99524, 116856, 24971), rotation (0, 529, 3672), occlusion group −1. We checked adjacent poses too because the PC saved the replay one vblank earlier than the archived shot.
- **Moving textures in an in-between frame don't lag.** Lofty Castle's water and Jacques' lava, 6 vblanks in a row at 30 Hz logic: mode 1's picture is nearest to mode 0's of the same vblank every time.

**What the mobys do.** Their rule is unchanged: they appear at their own, shorter distance, now sometimes on land that is already drawn in full. A moby past its distance isn't gone: it keeps its simple model without textures, as on the PS1. Tick-matched pictures of 33 levels' starts, land at 4x, mobys at 1x against 4x (two flights' visits were too short):

- In 19 of 70 pictures there is no difference at all. The most is 0.51% of the picture (Dream Weavers: a far wizard's skirt is plain blue instead of white), then 0.20% (Blowhard: a tree and a chest without texture, a cloud puff missing) and 0.13% (Stone Hill).
- No enemy, chest or gem was missing in the pictures looked at (Artisans, Stone Hill, Dream Weavers, Blowhard). A small effect can be. The land doesn't look empty; what shows is a plain figure before a sharp wall.
- With the land at 1x too, that wall is plain as well: the longer land changes up to 4% of the picture (Stone Hill).

### Hardware runs to queue
Each needs the owner's yes. The step's report leaves the script, the VPK and its SHA-1.

| Ready after | A/B, one VPK | Measures | Question |
|---|---|---|---|
| **#367** | `tools/vita/drawpath`, a program of its own | Right or wrong per path; time a frame for 1 and 6 indexed draws against 114 ranges | Does the SGX draw indexed triangles right, as 5b expects? |
| **Step 1** | `terrain_gpu` 0, 2, 3 on Artisans and Toasty | GPU ms per picture, render thread ms, late vblanks; window captures | Does the depth test cost anything on the SGX, and is the order right there too? |
| **Step 3** (the main one) | `terrain_gpu` 0 and 1, same routes, distance 1× and maximum | The same, plus game thread, terrain, walk and `expand` ms; free video memory | Is it faster, and by how much? |
| **Step 4** | 0 and 1 in Metalhead, Tree Tops, Artisans and Toasty; Artisans also at 30 Hz logic with every in-between frame | The same, plus the presenter's thread | Does moving terrain stay whole on the SGX (the pools' fence), and what does the presenter's core gain? |
| **Step 5** | 0 and 1, routes with walls at the camera | The same; captures of clipped faces | Does the SGX clip as Vita3K does? |
| **Step 6**, after step 5's | Ice Cavern at a held 1x, 2x and 4x; Artisans and Toasty with the limiter on: 0, 1, and 1 tied to the mobys' distance | GPU ms against vertices; late vblanks, game thread, both distances | How many vertices may `LOD_GPU_VERTS` allow, and does the longer distance keep the frame rate? |

Step 5's run replaces those of steps 3 and 4: it compares 0 and 1 with all of them in, on Metalhead, Artisans and Toasty (D335).

Step 1's run is worth queuing first: if the depth test is dear on the SGX, steps 3 to 6 change. Steps 2 and 3 can go on meanwhile, at the risk of that rework.

## 6. Go or no-go

### What the host, Vita3K and PCSX-Redux can settle

| After | Continue if | Drop if |
|---|---|---|
| Step 1, pictures: **passed** (5a) | Mode 2 is identical to mode 0, and mode 3 differs only in terrain ties | Differences remain that need a key image or a second pass |
| Step 3, pictures: **passed** (5c) | Every difference is wobble removed, or a bug with a known fix | Order or crack errors remain that only the CPU walk can avoid |
| Step 3, CPU work: **passed except for Artisans' records**. Bytes net of the notes: 47 to 54% and 62 to 67%. Records: 36% (route, 2x) to 50% (start, 4x) and 52 to 58% (5c) | At least 45% of the terrain's primitive bytes and wobble-fix records gone in Artisans and Toasty at maximum distance (section 3 predicts 52% and 58% of the bytes) | Under 25% |
| Step 3, GPU work: **vertices missed in 4 of 35 levels** (at most 15,049, 5c), draws and pixels **passed** | At most 12,000 terrain vertices and 6 added draws a picture; pixels shaded (`gpu_fill=1`'s model) within 5% of today | Over 20,000 vertices, or a draw per sector is needed |
| Step 3, Vita3K's copies (5b): **passed**, 10.6 MB (Icy Flight) | Under 21 MB a picture in every level | They can't be kept under 64 MB: then Vita3K can't judge it |
| Step 3, memory: **passed**, 1.8 MB with the atlas | At most 6 MB of video memory in the worst level | Over 10 MB |
| Step 6, longest distance (5f): **vertices over the first line in 6 of 35 levels** (at most 17,140), under the drop line everywhere; 6 draws, 5.5 MB, 12.1 MB of copies | The same limits as step 3's | The same |
| Any step | Game state identical on and off | The game must read or write differently |

Passing these means "worth a hardware run". It doesn't mean faster.

**Verdict (D337, 2026-12-24):** nothing in the first table reached its drop line, so the switch stays in with default 0. The second table decides whether it is turned on; #359's run answers it, and #360's run sets `LOD_GPU_VERTS`.

### What only hardware can settle

| After | Turn it on if | Drop if |
|---|---|---|
| Step 1: **passed** (D332) | GPU time rises at most 1.0 ms a picture (6.9 mean today): it fell by 0.27 | It rises more than 2.0 ms |
| Step 3, CPU | Game thread plus walk fall by at least 2.0 ms a vblank in Artisans and Toasty at maximum distance | They fall by less than 1.0 ms and the picture isn't clearly better |
| Step 3, GPU | Worst window at most 11 ms a picture | Over 13 ms |
| Step 3, frame rate | No more late vblanks than with 0 | More, on either route |

The thresholds are my judgement. 11 ms leaves about 5 ms of a 16.7 ms frame. Between two columns, the pictures decide.

### Measured on the Vita (2026-12-29, #404)

One Vita, the US disc, real time, the same walk with the camera turned; windows of 300 vblanks in play. Logs: `logs/hw-rel2-t1` to `t7`, read by the autopilot's `release-2/read.py`. "Both" is `terrain_gpu=1` with `handover=4`; neither was measured alone in this table.

| | Both off (2 runs) | Both on (2 runs) | On, no setting at all | On, `draw_distance=400` | On, `draw_distance=400` |
|---|---|---|---|---|---|
| Level | Toasty | Toasty | Toasty | Toasty | Ice Cavern |
| Distance budget | `dd_budget=0` | `dd_budget=0` | `auto` | `auto` | `auto` |
| Game thread and walk, ms a vblank | 22.50, 21.28 | 10.04, 10.09 | 9.52 | 10.09 | 8.86 |
| The same without the wait counted twice | 20.90, 19.98 | 9.86, 9.93 | 9.34 | 9.92 | 8.85 |
| GPU, ms a picture, the dearest window | 8.34, 8.36 | 5.92, 5.96 | 5.84 | 6.09 | 4.96 |
| Late vblanks | 154, 124 | 42, 43 | 40 | 42 | 46 |
| Lists that went on without the ground's depth | - | 0, 0 | 0 | 0 | 0 |
| Most vertices of the GPU's land | - | 8,426 | 8,851 | 8,412 | 23,683 |
| Least free video memory, KB | 14,087 | 9,240 | 9,240 | 9,240 | 8,838 |

- **Every line of the table above is met:** 10.5 ms less where 2.0 was asked, the dearest window under 11 ms, fewer late vblanks. With both on, the late ones are all in windows with a respawn or Game Over.
- **The first row counts one wait twice.** While the game thread waits for the walk, `wait_done()` (`parse.c`) charges the time to the game's `ot`, and the walk's busy time covers the same moments. That was up to 4.2 ms a vblank with both off, 0.3 with both on. The gain of 10.5 ms is from the second row.
- **A known cost of `terrain_gpu=1`, left for after the release (#412): each copy of the picture by the CPU** (a respawn, Game Over, a level change, the pause). `replay()` draws the ground again in software (`gpu_soft_terrain`) for the game's `StoreImage`. In Toasty a respawn or Game Over took 162 to 204 ms with both on against 36 to 48, and the sound had 5 to 13 silent grains of 11.6 ms; the respawns with both off had none. The change to Toasty took 246 ms against 86, a pause in Artisans 219 against 71. `handover=4` alone doesn't cost this (`hw-rel-c1`: 71 for the same pause).
- **Single pixels of a wrong colour** lie on edges between pieces of the GPU's ground, one to five in most of the Toasty pictures, on the real Vita only (#413).
- **How far the pictures reach:** eight pictures of this session show the GPU's ground (`hw-rel2-e3`), in about five views, all in Toasty. The other 37 are the logos, the title and the intro.
- **All four settings in one place:** Artisans, `dd_budget=0`, the means of the seven windows from vblank 6,900 to 8,700 (`logs/hw-rel-b1`, `c1`, `d1` and `d2`, `e1` and `e2`, 2026-12-28). Game thread and walk, without the wait, took 20.82 ms a vblank with both off, 16.78 with `handover=4` alone, 14.47 with `terrain_gpu=1` alone and 10.20 with both; the GPU 7.12, 7.12, 5.18 and 5.17 ms a picture. These runs had virtual vblanks, so they can't say how many are late. An older build three days before (`logs/hw-vh382a1` to `a6`, `terrain_gpu=0`) gave 20.32 with `handover=0`, 16.93 with 3 and 16.37 with 4.
- **Not measured:** the PAL disc, and the video memory in Sunny Flight, which has the largest mesh.

## 7. Risks

- **Cracks** where a CPU-drawn near face meets a GPU-drawn far one. **Step 3 found the cause, and it isn't the arithmetic:** with the borrow in the shader both put a vertex at the same place. The wobble fix finds a CPU vertex's exact place by its whole pixel, and gives none when two vertices share that pixel. Without the GPU's faces the neighbour stayed on the whole pixel too, so there was no gap. Next to a GPU face the gap is up to half a game pixel. The seam notes (5c) close it; step 5 removes most of the seam.
- **Folded quads.** The PS1 culls a quad only when both halves face away; the GPU culls each half. In `tests/terrain` 346 of 158,210 HP faces and 481 of 191,765 LP faces lose a half this way. None showed as a hole in step 3's pictures.
- **Vita3K** gets some shader divisions and branches wrong (notes in `gpu_gl.c`). Keep the shaders free of both.
- **Vertex load.** The GPU gets whole sectors, including faces it then collapses: up to 10,542 vertices a picture, against 2,831 triangles in all today (Artisans).
- **Room for the slot:** solved in step 1. Two bytes no GPU renderer read hold it.
- **Indexed draws in Vita3K:** right only while a picture's copies stay under 64 MB, and sure to be under 21 MB (5b). Count them in every step; a level that goes over needs fewer attributes or draws, not another path.
- **Draw count.** Step 1's two passes add 20 to 24 draws a picture, and the draw count drove GPU time on the SGX before (D74). Only a hardware run can tell.

## 8. If it works

`docs/moby-gpu.md` (D338) is the plan for everything else. It replaces this section's first version, which expected mobys, shadows and glows on the GPU.

- **The level sky** goes to the GPU next (#377), once the hardware numbers of section 6 are in.
- **Mobys, Spyro, shadows and glows** stay on the CPU and hand their exact corners to the walk (#375, #376). That is what closes #329, #347, #348 and #351.
- Terrain itself needs no wobble-fix lookups on this path, about half of all records today.

## 9. Sources

- **OpenPete** (MIT, © its authors), read at f5ec9f6f: `core/include/openpete_terrain_cache.h`, `core/include/no_lod.h`, `core/include/openpete_native_render.h`, `core/renderer/native_render.c`, `core/renderer/native_terrain_cache.c`, `core/renderer/no_lod.c`, `games/common/renderer/terrain.c`, and the shaders `terrain.vert`, `terrain_key.vert`, `terrain_key_cache.frag`, `psx_key_contest.glsl` and `psx_moby_snap.glsl` in `core/rhi/shaders/`. The large files were read in part. No code is copied here; a step that adapts some follows D306.
- **Run folder** (not in git): `runtime/autopilot/runs/vita/issue-340-1/`.
