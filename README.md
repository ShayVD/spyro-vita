# Spyro Vita

A native PlayStation Vita port of *Spyro the Dragon* (1998, PlayStation): the USA release,
SCUS-94228, and the European (PAL) release, SCES-01438.

This is not an emulator. The game's own code, from the
[TheMobyCollective/spyro-1](https://github.com/TheMobyCollective/spyro-1) decompilation, is compiled
for the Vita's ARM CPU. The port's own code stands in for Sony's PlayStation libraries (written
against [PsyCross](https://github.com/OpenDriver2/PsyCross)'s headers, parts of it ported from
PsyCross's code), and the PS1's graphics are drawn by the Vita's GPU (vitaGL). By default the game's
logic runs at 60 Hz in play, for 60 pictures a second of its own; the original's ~30 Hz, tick for
tick as on a PS1, is one option away (the options menu's 60 FPS row). The picture fills the Vita's
960×544 screen in 16:9.

There is also a **PS4 build** (a fake PKG for jailbroken PS4s, at 1080p and 60 fps): see
[On a PS4](#on-a-ps4).

**You need your own copy of the game.** The VPK contains no files from the disc: no levels, models,
textures, sounds or music. (The decompiled program it is built from includes the original
program's own menu texts and small tables.) You dump your own *Spyro the Dragon* disc (USA or
Europe) and copy the disc image to your Vita.

*Spyro the Dragon* and its characters are trademarks and copyrights of their respective owners.
None of the game is included here. This project is not affiliated with, endorsed by or connected
to Sony Interactive Entertainment, Insomniac Games, Activision or Universal.

## What you need

- A PS Vita or PS TV that runs homebrew (HENkaku / Ensō), with
  [VitaShell](https://github.com/TheOfficialFloW/VitaShell).
- Your own copy of **Spyro the Dragon**, either:
  - **the disc**, USA (SCUS-94228) or Europe (PAL, SCES-01438, in English, French, German,
    Spanish and Italian; see [The European disc](#the-european-pal-disc)), and a computer with
    a CD/DVD drive to dump it (step 1); or
  - **the digital copy** from the PlayStation Store (the PS1 Classic), installed on the Vita
    from your account. Nothing to dump: you copy one file on the Vita itself
    (see [The digital copy](#or-the-digital-copy-from-the-playstation-store)).

  There's nothing to set: the port reads which release it is from the game itself (the
  executable `SYSTEM.CNF` names, and that file's SHA-1). The Japanese release (SCPS-10083) is a
  different build: the port recognises it and says it isn't supported yet. Demo discs won't run
  (the game checks which one you have).
- `ur0:data/libshacccg.suprx` on the Vita (Sony's shader compiler module; see step 3).

## 1. Dump your disc to bin/cue

The game's music is stored as XA audio, which only a raw dump keeps. You want a `.bin` with
2352-byte sectors and its `.cue` (MODE2/2352). A plain `.iso` is not enough.

- **Windows:** [ImgBurn](https://www.imgburn.com/): *Create image file from disc*. For a PS1 disc
  it writes a `.bin` and a `.cue`. Redump's tools (MPF with DiscImageCreator or Redumper) give the
  same thing, verified.
- **Linux / macOS:** [cdrdao](https://cdrdao.sourceforge.net/):

  ```bash
  cdrdao read-cd --read-raw --datafile spyro.bin --driver generic-mmc-raw spyro.toc
  ```

  ```bash
  toc2cue spyro.toc spyro.cue
  ```

**Already have a dump of your own disc in another format?** A `.chd` converts back with
`chdman extractcd -i spyro.chd -o spyro.cue` (from MAME's tools). An `.ecm` unpacks with `unecm`.
A CloneCD `.img` (2352-byte sectors) works as it is, and so do images with 2448-byte sectors
(subchannel data) or a pregap.

**These don't work** (the game says so on screen and tells you what to do):

| Format | Why |
|---|---|
| `.iso` (2048-byte sectors) | it has lost the XA music; dump the disc as `.bin` + `.cue` instead |
| `.chd` | compressed; convert it with `chdman` (above) |
| `.ecm` | compressed; unpack it with `unecm` |
| PSP `EBOOT.PBP` | a PS1 Classic of Spyro is played from it in place (the PlayStation Store's copy, or one made with PSX2PSP from a good dump, which holds the same disc); any other PBP is refused and says so |

## 2. Install

1. Copy `spyro-vita.vpk` to the Vita (in VitaShell, SELECT starts the FTP server; USB works too)
   and press ✕ on it in VitaShell to install. A bubble called **Spyro Vita** appears.
2. Make the folder `ux0:data/spyro/` and copy your **`.bin` and `.cue`** into it (or your `.img`,
   or a `.bin` alone). Nothing else is needed: no extracting, no renaming. For example:
   `ux0:data/spyro/Spyro the Dragon (USA).bin` and `ux0:data/spyro/Spyro the Dragon (USA).cue`,
   or `Spyro the Dragon (Europe).bin` and `.cue`.

The game reads the image directly (decisions D60). If the folder holds more than one image, it
takes the first `.cue` by name, then the first `.bin` or `.img`, and `spyro.log` says which. To
switch between your USA and European discs, keep only one image in the folder.

### Or: extract the files first

The older way still works, and wins if both are there: when `ux0:data/spyro/manifest.json` exists,
the game reads the extracted files instead of an image. From this repository (or the
`tools/extract_disc.py` file alone), with Python 3.6 or newer:

```bash
python3 -I tools/extract_disc.py "Spyro the Dragon (USA).cue" spyro-files
```

It takes the `.cue` or the `.bin`, writes every file into `spyro-files/` (about 590 MB; the music
streams as 2336-byte XA sectors) with a `manifest.json`, and checks every file against the SHA-1 of
a good dump of its release:

| Release | Executable | Its SHA-1 | Music |
|---|---|---|---|
| USA, SCUS-94228 | `SCUS_942.28` | `84e3728ab94720d0873e2514adf4aade4935e0c5` | `PETEXA0.STR` … `PETEXA5.STR` |
| Europe, SCES-01438 | `SCES_014.38` | `fdd04c044cd1892ae28c43e9e619dd41a848058a` | `MUSIC1.STR` … `MUSIC6.STR` |

`WAD.WAD` must match too. Copy the **contents** of `spyro-files/` to `ux0:data/spyro/`
(`manifest.json` included, the `.STR` files as they are).

### Or: the digital copy from the PlayStation Store

If you bought *Spyro the Dragon* on the PlayStation Store (the PS1 Classic; it still works from
your download list), install it on the Vita as usual: it lands in `ux0:pspemu/PSP/GAME/NPUI94228/`
(the Americas), `NPEE00076/` (Europe) or `NPJI00062/` (Japan) as a PSP-style `EBOOT.PBP`. With
VitaShell, **copy that `EBOOT.PBP` into `ux0:data/spyro/`** (about 340 MB; leave the folder
without a disc image, which would be taken first) and start Spyro Vita: it plays the game from
that file. Nothing is converted: the PSP format keeps the disc's sectors, music included, and the
port reads them in place, decoding each block as the game asks for it (the file's header is
encrypted; the port recovers its key from the file itself, so no licence file is needed). The
executable and `WAD.WAD` are checked against the same SHA-1s as a dump's (decisions D157, D158):

| Store copy | What it holds | What the port does |
|---|---|---|
| Americas, `NPUI94228` | the USA disc, SCUS-94228, byte for byte | plays it |
| Europe, `NPEE00076` | the USA disc as well (Sony's European release is the NTSC game) | plays it as the USA release; the PAL version, SCES-01438, exists only on disc |
| Japan, `NPJI00062` | the Japanese disc, SCPS-10083 | recognises it and says it isn't supported yet, as for the disc |

Loading from a copy is slower than from a disc image (every block is decompressed on the Vita's
CPU: about 2.7 MB/s against 11), and the one-time check of the level data at the first start
takes about a minute. A disc image in the folder is unaffected by any of this: it loads and plays
as before.

**Why the copy has to be copied, and the VPK that doesn't need it.** `spyro-vita.vpk` is a *safe*
homebrew app, like every release before it: it can read `ux0:data/` and its own folders, and not
`ux0:pspemu`, where the Store installs the game. So it never looks there.

A release also carries **`spyro-vita-unsafe.vpk`**: the same game built as an *unsafe* app
(`-DSPYRO_UNSAFE=ON`, see [docs/vita-testing.md](docs/vita-testing.md)). It needs **Enable Unsafe
Homebrew** switched on in HENkaku's settings, and can then read the whole memory card, so it finds
the copy where the Store put it, with nothing to copy: `ux0:pspemu/PSP/GAME/` first, then
Adrenaline's memory sticks (`uma0:`, `imc0:`, `xmc0:`, `ur0:`, `grw0:`). Install one VPK or the
other: they are the same app (`SPYV00001`), so one replaces the other, and settings and saves stay.
If you play from a disc image, or don't mind copying the `EBOOT.PBP`, take the safe one. With more
than one copy installed the unsafe build takes a release it runs before one it only recognises,
then the first folder by name; `spyro.log` lists them all, and
`disc=ux0:pspemu/PSP/GAME/NPUI94228` in `config.txt` names one.

On a PC, `pbp_extract EBOOT.PBP spyro-files` (`tools/pbp_extract.c`, built with the host build)
writes the game's files as `extract_disc.py` would, if you want them.

## 3. Get `libshacccg.suprx`

The port draws with the Vita's GPU through vitaGL, which compiles its shaders on the device with
Sony's shader compiler, `libshacccg.suprx`. It's part of Sony's PlayStation Mobile runtime, so it
can't be included here. You extract it from your own Vita once, and every vitaGL homebrew uses
the same file:

- **ShaRKBR33D** (by Rinnegatamante, on VitaDB): install its VPK and run it. It fetches the
  PlayStation Mobile runtime package from Sony, decrypts the module on your own console and
  writes `ur0:data/libshacccg.suprx`.
- **ShaRKF00D**, the older tool, does the same from the *PSM Dev* app if you have it installed.

The port also looks in `ur0:data/external/libshacccg.suprx`. Without the module it still runs, but
draws on the CPU, which is too slow on a Vita: a screen says so at the start (**NO SHADER
COMPILER**), and `spyro.log` says `gpu: no shader compiler (libshacccg.suprx) could be loaded ...`.

**If you see that screen with the module installed:** on some set-ups `spyro-vita.vpk`, a safe
app, can't read `ur0:data` (seen on a PS TV; issue #152). Copy the file to
`ux0:data/spyro/libshacccg.suprx` as well, with VitaShell: the port loads it from there when the
other two places fail.

## 4. Play

Start **Spyro Vita**. The first start takes longer: the shaders compile (about 10 seconds), and the
game checks once that your image is a good dump of its release (it hashes the level data, with a
progress panel; it remembers the image in `ux0:data/spyro/save/disc-verified.txt`, or in
`save/pal/` for the European disc, so later starts skip this). The executable is checked on every
start, which takes no time.

If the game can't start, a panel says why and what to do, and ✕ quits: no disc image and no
digital copy found (it names the folder), an `.iso`, `.chd`, `.pbp` or `.ecm`, the wrong disc
(another region or release: it shows the disc's serial, or the executable's SHA-1), a bad dump,
an image that is cut short or can't be read, or a digital copy that can't be read (a damaged
download).

### Controls

| Vita | PS1 | In the game |
|---|---|---|
| Left stick (or d-pad) | Left stick / d-pad | Move (the stick is analog: any direction, any speed) |
| ✕ | ✕ | Jump; ✕ again to glide |
| □ | □ | Charge |
| ○ | ○ | Flame |
| △ | △ | Look around |
| L / R | L1 / R1 | Sidestep |
| Right stick | (free camera) | Turn and tilt the camera; let go and the game's camera takes over (with *Camera recentre* off, it stays where you turned it) |
| START | START | Pause |
| SELECT | SELECT | Inventory |
| SELECT + START, or tap the middle of the screen | | **Options menu** |

The PS1's L2/R2 (turn the camera 90°) are the right stick pushed left/right when the free camera
is off, or the rear touch pad's halves with *Rear touch L2/R2* on. A PS TV's DualShock has real
L2/R2.

### Options menu

Hold SELECT and press START (or tap the middle of the front screen). The game stops while the menu
is open. Up/down picks a row, left/right or ✕ changes it, ○ closes it. Settings are saved to
`ux0:data/spyro/config.txt`.

| Section | Rows | Default |
|---|---|---|
| PICTURE | Widescreen 16:9 | on |
| | 60 FPS (off / interpolated / 60 Hz). 60 Hz runs the game's logic itself at 60 Hz in play, so the game is 60 pictures a second of its own; menus, cutscenes and the attract demos stay at the game's 30 Hz with a blended picture in between. Interpolated keeps the game at 30 Hz and adds that blended picture everywhere. Off is the original 30 fps. 60 Hz starts or stops only when the game starts, so choosing it or leaving it asks whether to restart now or undo; ○ leaves it for the next start, and a 60 HZ LOGIC row says ON/OFF AT RESTART meanwhile | 60 Hz |
| | Wobble fix (on: perspective-correct textures and sub-pixel vertices; off: the PS1's warping textures and jittering vertices) | on |
| | Resolution (native / PS1) | native (960×544) |
| | Draw distance (normal / max (adaptive): further where the picture leaves room. With 60 FPS set to 60 Hz, in play it draws up to 4× the original distance, only as far as the frame keeps 60 fps; on the title, in cutscenes and with interpolated or off, up to 2×) | normal |
| CONTROLS | Analog stick | on |
| | Free camera (right stick) | on |
| | Invert camera X / Invert camera Y | on / on |
| | Camera speed | 100% |
| | Camera recentre (off: the camera keeps its heading instead of swinging back behind Spyro; flight levels always recentre) | on |
| | Rear touch L2/R2 | off |
| | Touch to open menu | on |
| GAME | Bug reports, save bug report ([below](#sending-a-bug-report)) | on |
| | Skip intro logos | off |
| | 99 lives, levels open, credits, warp to level | the game's own cheats, applied once |
| SAVE | State slot, save state, load state | slot 1 |

Every option, and the extra ones `config.txt` takes, is described in
[docs/vita-testing.md](docs/vita-testing.md#3-optional-ux0dataspyroconfigtxt).

### Saving

- **The game's own saves** (save fairies) go to a memory card file,
  `ux0:data/spyro/save/card0`, created the first time the game saves.
- **The European disc keeps everything in `ux0:data/spyro/save/pal/`**: its own memory card,
  state slots and disc check. The two releases never share a save: a European save can't be loaded
  by the USA game or the other way round, as on a PS1.
- **Quick save:** the menu's SAVE section keeps three state slots. *Save state* saves the whole game
  at that moment and *Load state* puts it back exactly. States are
  `ux0:data/spyro/save/state1.bin` … `state3.bin` (3.8 MB each). They are separate from the memory
  card, and a state only loads in the build that made it: after installing a new VPK, old states
  show `OTHER BUILD`. Nothing is saved automatically when you close the app.
- **Before updating**, load any quicksave you want to keep and save at a fairy. Back up
  `ux0:data/spyro/save/`, including its subfolders. After updating, use the same disc region
  and load the memory card save from the title screen. This carries over game progress.
  The exact moment in the quicksave stays tied to the original build.
- If you already see `OTHER BUILD`, keep the slot intact. With a backup and the exact VPK
  that created the state, you may be able to load it there and make a fairy save. A rebuild
  of the same version can have a different memory layout.
- The log of the last run is `ux0:data/spyro/spyro.log`. Please include it with any bug report.

### Bringing over a save from another player

Spyro Vita can take the game's save from a memory card file made elsewhere:

| Where the save comes from | The file |
|---|---|
| The PS1 Classic on this Vita (or a PSP) | `SCEVMC0.VMP` or `SCEVMC1.VMP`, in that game's folder under `ux0:pspemu/PSP/SAVEDATA/` |
| A DexDrive | a `.gme` file |
| Connectix VGS | a `.mem` file |
| An emulator or a card dumped with a PC tool | a raw 128 KB `.mcr` or `.mcd` file |

With VitaShell, **copy the file into `ux0:data/spyro/`** (beside the `save` folder) and start
Spyro Vita. The first time the game opens its memory card, the port finds the Spyro save on that
card and copies it into `ux0:data/spyro/save/card0` (the European disc's into `save/pal/card0`).
The log then has a line starting with `memory card: imported`. Your file is only read, never
changed, and other games' saves on the card are left out.

- **It only fills an empty slot.** If Spyro Vita already has a save, nothing is imported and the
  log says `a save is already there`. To replace it, move `ux0:data/spyro/save/card0/BASCUS-94228SPYRO`
  (the European save is `save/pal/card0/BESCES-01438SPYRO`) somewhere safe first.
- **The save must come from the same release as your disc.** A PS1 Classic's save works with the USA
  disc or the Store copy, and not with the European disc: the Store's copy is the USA game in Europe
  too. The log then says there is no Spyro save on the card.
- **A damaged card is refused.** A `.vmp` is signed: one that was edited after signing, or a card
  whose header, directory or save checksums don't add up, is not imported, and the log says why.
- **The unsafe VPK** (`spyro-vita-unsafe.vpk`) can also read the PS1 Classic's cards where the
  Vita keeps them, in `ux0:pspemu/PSP/SAVEDATA/`, so there is nothing to copy. The safe VPK can't
  open that folder: copy the file as above.

### Sending a bug report

When something goes wrong, press **L1 + R1 + SELECT** together right after it happens (or choose
*Save bug report* at the top of the menu's GAME section). The game pauses for a moment and shows
`BUG REPORT SAVED`. The report is a folder in `ux0:data/spyro/reports/`, named by date, time and
frame. It holds:

- `session.txt`: the whole session since the game started, in order: your controller input,
  settings you changed in the menu, save states you saved and loaded, cheats, and the moments the
  game ran late;
- your controller input on its own, with the last 60 seconds also on their own;
- `report.txt`: the settings the game ran with, and checksums of the game's memory at that moment,
  which show a developer whether the replay came out the same;
- the saves on your memory cards as they were when the game started;
- the log and your `config.txt`.

It holds no copy of the game's memory and no levels, pictures, sounds or code from your disc. The
one thing in it that came from the disc is in your own saves: as on a PS1, the game writes its title
and its small memory card icon into each of them. If you'd rather not share your saves, delete the
`card0` and `card1` folders and say so in the issue; the replay may then not match.

To send the report, copy the folder off the Vita (VitaShell's FTP or USB), zip it and attach it to a
[GitHub issue](https://github.com/ShayVD/spyro-vita/issues) with a line saying what went wrong. A
developer can replay it on a PC with the same build and see what you saw
(`tools/bugrep_replay.py`). A `state1.bin` is only in the folder if you set `bug_report_state=1` in
`config.txt`, a setting for developers: that file is a copy of the game's memory with parts of your
disc in it, so never share it.

The replay follows save states saved and loaded in the same session, menu changes, switching
between the analog and digital pad, and the menu's cheats. Two things cut it short, and the tool
says at which frame: loading a save state made before this session (if you can, start the game
again and play up to the problem without loading one), and a setting the PC can't change
mid-game, such as turning the wobble fix on or off or switching 60 FPS to or from 60 Hz.

The recorder only keeps your button presses and the session's events, a few kilobytes a minute, and costs nothing you can
measure. *Bug reports* in the GAME section turns it off.

### The European (PAL) disc

- **Language:** chosen on the title screen, as on a PS1: left/right picks English, French,
  German, Spanish or Italian, and the game's saves remember it. It can't be changed in game (the original
  can't either). The options menu stays in English.
- **Speed:** the European disc runs at the USA release's speed and 60 Hz, with the same 60 FPS
  row, and not at the 50 Hz of a PAL PlayStation. Its text, voices, cutscenes and its taller
  256-line picture are the European release's. Its animations, cutscenes and title flyby still play
  at the speed they have on a PAL PlayStation.

## On a PS4

The same port as a fake PKG (fpkg) for a jailbroken PS4: the game's code compiled for the PS4's
CPU, drawn by its GPU at 1080p in 16:9, 60 pictures a second, with the DualShock 4. Like the VPK it
contains no game data: you give it your own disc image.

**What you need**

- A PS4 that runs [GoldHEN](https://github.com/GoldHEN/GoldHEN), with its FTP server (or a USB
  stick) to copy files. Tested on a PS4 Slim on firmware 13.04.
- `spyro-ps4-*.pkg`. No [release](https://github.com/ShayVD/spyro-vita/releases) has one yet:
  build it yourself, see [docs/ps4-build.md](docs/ps4-build.md).
- Your own *Spyro the Dragon* disc dumped to `.bin` + `.cue`, as in
  [step 1](#1-dump-your-disc-to-bincue). The same formats work and are refused as on the Vita.

Nothing else: the renderer's shaders come pre-compiled in the pkg and run on the Piglet library
every PS4's firmware has. (Building the pkg yourself without them? Then the game needs the Piglet
pair `libScePigletv2VSH.sprx` and `libSceShaccVSH.sprx` in `/data/self/system/common/lib/`;
[sm64-ps4-osirizx](https://github.com/mindfreakdev/sm64-ps4-osirizx) explains where they come from.
Without either, it draws with its software renderer.)

**Install and play**

1. Copy the pkg to the PS4 (for example to `/data/pkg/` over FTP, port 2121) and install it with
   GoldHEN's **Package Installer** (Settings → Debug Settings → Game → Package Installer on some
   set-ups).
2. Copy your `.cue` and `.bin` into `/data/spyro/` (create the folder). The digital copy's
   `EBOOT.PBP` (not yet tested on a PS4) or the files `tools/extract_disc.py` writes work there
   too.
3. Start **Spyro PS4** from the home screen.

Saves (the memory card and save states) go to `/data/spyro/save/`, settings to
`/data/spyro/config.txt`, and a log to `/data/spyro/spyro.log`. A missing or unusable disc image is
reported on screen.

**Controls:** as on a PS1. OPTIONS is START and a click of the touch pad is SELECT. The left stick
moves Spyro (analog), the right stick turns the free camera, L2/R2 turn it 90° as on the PS1.
**Options menu:** tap the touch pad, or hold its click and press OPTIONS. It has the Vita's rows
(widescreen, 60 FPS, wobble fix, resolution, draw distance, controls, cheats, save states) except
the rear-touch and bug report rows.

**PS5:** a jailbroken PS5 runs PS4 fpkgs through etaHEN. The PS5 has not been tested yet.

**Licence:** the fpkg links OpenOrbis's GPL-3.0 start-up code, so it is offered under GPL-3.0 as a
whole; its source is this repository at the release's commit. See
[THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md#the-ps4-fpkg-gpl-30-as-a-whole) (also in the pkg,
in `licenses/`). Building it: [docs/ps4-build.md](docs/ps4-build.md).

## Known issues

- **60 FPS's 60 Hz, the default, isn't the PS1's game tick for tick.** Every enemy and object
  runs at 60 Hz with the original's speeds, but the steps in between are new (`docs/tick60.md`).
  For the original's timing exactly, choose interpolated (still 60 pictures a second) or off.
  On hardware 60 fps holds in play in every level measured; the demo that plays when you wait on
  the title screen runs below it.
- **Draw distance MAX (ADAPTIVE) reaches its full distance only where the scene leaves room.**
  With 60 Hz in play, MAX draws up to 4× the original distance, but each picture keeps under a
  work budget (on the Vita sized from the measured frame time), so it goes only as far as the frame
  keeps 60 fps: the heavier the scene, the less far it draws. On the title, in cutscenes and with 60 FPS
  interpolated or off, nothing measures the frame, so MAX goes up to 2× and can drop frames in big
  open levels. Objects past the original distance use their low-detail models. Scenes that drop
  frames at 60 Hz on NORMAL still drop them. `dd_budget=0` in `config.txt` turns the budget off (up
  to 2× everywhere, but more dropped frames). `draw_distance=150` in `config.txt` still works (the
  menu then shows 150%).
- **WOBBLE FIX ON, the default, costs some speed.** If a busy place drops frames, turn it off: the
  picture then has the PS1's wobble. (Up to v1.2.2 these were two rows, PERSPECTIVE TEXTURES and
  SUB-PIXEL VERTICES, both off by default. They are one row now, on by default, also after an
  update. If you had only one of the two on, delete the lines `persp=` and `subpixel=` from
  `config.txt`: until then the row doesn't hold.)
- **The first start after an install or update takes about ten seconds longer** while the GPU's
  shader programs compile. They are kept, so later starts skip it. The first time you turn WOBBLE
  FIX off, the menu pauses for a moment while its programs compile.
- **Opening the game's pause or inventory screen hitches for a moment.** The game copies the frame
  for the menu's background, and the GPU renderer has to rebuild that copy on the CPU.
- Not yet tested on every Vita model and firmware. Report what you find with `spyro.log`.

## Building from source

The VPK builds without any game data. You need [VitaSDK](https://vitasdk.org) (with its `vitaGL`
and `SDL2` packages: `vdpm install vitaGL sdl2`), CMake 3.20+, Ninja and Python 3 with PyYAML.

```bash
git clone --recursive https://github.com/ShayVD/spyro-vita
```

```bash
cmake -S spyro-vita -B spyro-vita/build/vita -G Ninja -DSPYRO_HOST=vita -DCMAKE_TOOLCHAIN_FILE=$VITASDK/share/vita.toolchain.cmake
```

```bash
cmake --build spyro-vita/build/vita
```

The result is `build/vita/spyro-vita.vpk`. Its bubble icon and LiveArea come from `assets/livearea/`. To use other images, run `tools/vita/livearea_local.sh LOGO TITLE` (macOS), which writes them into the gitignored `disc/livearea/`, then configure again (decisions D59). GitHub Actions builds the same VPK for every pull request and push to `main`
(`.github/workflows/build.yml`).

The other builds are for development:

- **Matching build** (`tools/build_matching.sh`, Docker): rebuilds the original `SCUS_942.28`
  byte for byte from the decomp and checks its SHA-1. It needs the PsyQ SDK headers from your own
  PsyQ SDK (`docs/SETUP.md`). Its `psx.map` gives the game's memory layout. Without it, the port
  uses the reduced copy in `tools/layout/psx.map` (`tools/reduce_map.py`).
- **Host debug build:** 32-bit Linux in Docker, headless, with pad scripts and screenshots:
  [docs/host-build.md](docs/host-build.md).
- **Vita build and testing in Vita3K:** [docs/vita-testing.md](docs/vita-testing.md).
- **PS4 fpkg** (OpenOrbis, 64-bit): [docs/ps4-build.md](docs/ps4-build.md). CI builds it without
  the pre-compiled shaders as a check; the release fpkg is built with `tools/ps4/release.sh`.

How it works: [docs/porting-plan.md](docs/porting-plan.md), decisions with their reasons in
[docs/decisions.md](docs/decisions.md) (D1–D102), [docs/decisions-2.md](docs/decisions-2.md) (D103–D161) [docs/decisions-3.md](docs/decisions-3.md) (D162–D285) and [docs/decisions-4.md](docs/decisions-4.md) (D286 on), and every translated function in
[docs/translation-log.md](docs/translation-log.md).

## Licence and credits

The code written for this port is under the [MIT licence](LICENSE). The libraries it builds on
keep their own licences, listed with their full texts in
[THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md) (also inside the VPK, in `licenses/`):

- [TheMobyCollective/spyro-1](https://github.com/TheMobyCollective/spyro-1): the decompilation of
  Spyro the Dragon this port is built on (CC0).
- [PsyCross](https://github.com/OpenDriver2/PsyCross) by the REDRIVER2 / OpenDriver2 project: the
  PsyQ library reimplementation (MIT).
- [OpenPete](https://github.com/tyscorp/openpete) by tyscorp: the memory card formats, and the
  methods behind the fog levels at a longer draw distance and three details of the 60 fps pictures
  (MIT).
- [vitaGL](https://github.com/Rinnegatamante/vitaGL), vitaShaRK and math-neon (Rinnegatamante,
  Lachlan Tychsen-Smith): OpenGL on the Vita's GPU (LGPL-3.0, MIT).
- [SDL2](https://www.libsdl.org) (zlib), and the [VitaSDK](https://vitasdk.org) toolchain,
  headers and libraries.
- Contributors: mistial-dev (the PlayStation Store copy, the Peace Keepers crash, the 60 Hz
  transitions) and aaerays-boop (the free camera report).

The LiveArea icon and gate are the *Spyro the Dragon* logo (a trademark of Activision Publishing, Inc.). The background is concept art by Simon Kopp for *Spyro Reignited Trilogy* (Airborn Studios). Neither is our work, and neither is under the MIT licence: see [`assets/livearea/README.md`](assets/livearea/README.md).
