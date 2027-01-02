#!/usr/bin/env python3
"""Replay a spyro-vita bug report on the linux32 host and check it reaches the
report's state (issues #339, #342; src/platform/vita/bugrep_vita.c writes
reports).

  tools/bugrep_replay.py REPORT_DIR --bin SPYRO [--disc disc/files] [--out DIR]
                         [--runner "tools/tc"] [--force]
  tools/bugrep_replay.py --compare A.bin B.bin

A report holds the session since boot in order (format 2: session.txt, the
host's --schedule: the pad, the late VSyncs of a real-time run, settings
changed in the menu, save states saved and loaded, cheats; format 1: pad.txt
and steps.txt), the memory cards at boot, the game's settings at boot as the
host's options (report.txt host_args=; terrain_gpu= and handover= go to it as
SPYRO_TERRAIN_GPU and VC_HANDOVER) and the hash of each chunk a save state of
the moment would have. The state itself (state1.bin) holds the disc's data, so
only a report made with bug_report_state=1 in config.txt has it (#405), and
those made before that. The host plays the session from boot with those
settings and the cards, asks for a save state where the Vita asked
(vblank_request), so it is written at the next loop top as the Vita's was; its
chunks are hashed here.

SPYRO must be a native-memory host build (-DSPYRO_NATIVE_MEM=ON,
docs/host-build.md: build/linux32-native), whose states are format 2 as the
Vita's. A state holds addresses (D51), and the Vita's and the host's differ, so
no build loads the other's state. The check instead:
  - chunks without addresses (scratchpad, kernel RAM, VRAM, SPU, XA, the
    card's result, the vblank, the 60 Hz rules, PAL's) must hash the same, and
    the vblank, the level and the kind of screen must be the report's;
  - with state1.bin, every other chunk must be identical but for words that
    are an address in both builds: the same offset into the game's memory
    block (BLCK) or the data labels (LABL), or a code or other image address
    in each. Without it these can't be compared, and the tool names them.
With terrain_gpu=1 the tool names and allows what older drawings left in
memory that is free (unused).
A difference in the pictures alone gets its own verdict, NOT REPLAYED EXACTLY:
with terrain_gpu=1 a few pixels differ from one machine to the next.
Exit 0 when the replay reached the same state, 1 when it didn't (NOT REPLAYED
EXACTLY too), 2 when it couldn't run (a bad report, a report the host can't
replay).

What the host can't follow, named with the vblank where the replay stops
matching: a state loaded that was saved before the session (load-other), a
setting the host can't change during a run (tick60 and the build's own:
cd_native, the mixer, pal50, the native draw lists; the vertex cache's mode
2, the wobble fix, turned on or off), a log that outgrew its
cap or the recorder turned off for a while (from_boot=0), and in real time
anything else the clock decides (a CD read's completion with cd_async=1,
dd_budget=auto's draw distance at 60 Hz). A format 1 report (#339) can't
follow a state load, a setting change or a switch between the digital and
the analog pad either. --force replays such a report anyway, without the
lines the host can't follow (its state will then differ)."""
import argparse
import collections
import os
import re
import shlex
import shutil
import struct
import subprocess
import sys

HDR = struct.Struct("<8sII64s6I3iI")  # src/game/savestate.c's Header
# chunks that hold no address of the build (savestate.c k_chunks)
NO_ADDRESSES = {"SCRP", "KRAM", "VRAM", "SPU ", "XA  ", "MCRD", "PLAT", "T60 ", "REGN"}
STACK = slice(0x10000, 0x20000)  # of BLCK: the original's stack, hashed apart as STAK (STACK_LO, STACK_HI)
# VRAM's four parts (savestate_vram_hash), and the screens that keep a copy of
# the game's picture over the level's textures while they are open: the pause,
# the inventory and a flight's results (gamestates/draw.c func_8001A40C, flight.c)
VRAM_PARTS = ("picture0", "picture1", "copy", "textures")
VRAM_NAMES = ("the picture at y 0", "the picture at y 240", "the pause's copy of a picture (x 512-767, y 0-223)",
              "the textures")
PAL_VRAM_NAMES = (VRAM_NAMES[0], "the picture at y 256", "the pause's copy of a picture (x 512-767, y 0-255)",
                  VRAM_NAMES[3])
PICTURE_SCREENS = {2, 3, 7}
# LABL's first label and its size (psx_arena.h PSX_LABELS_PSX), and in it: the
# game's pointers to the next free byte for primitives and to the end of that
# room (PortPolySpace), g_Buffers, and the terrain's three 0-ended lists of
# sectors and polygons (env_hand.c LIST_HIGH, LIST_4X4, LIST_LOW)
LABELS, LABELS_BYTES = 0x8006BBE0, 61016
PRIM_NEXT, PRIM_END, BUFFERS = 0x800757B0, 0x80075780, 0x800785D8
SCREEN_DRAWS = 0x800758B8  # how often the pause was drawn
LISTS = [(0x8006FCF4 + a, 0x8006FCF4 + a + 0x200) for a in (0x1C00, 0x1E00, 0x2000)]
# moby_hand.c TBL_FACE_SAVE through the end of g_SonyImage (tools/layout/psx.map)
FACE_START = 0x8006FCF4 + 0x2A00 - LABELS
FACE_END = 0x8006FCF4 + 0x31A0 - LABELS
# where the PAL and the Japanese disc's saves are under --save (region.c save_dir)
SAVE_DIRS = {"SCES-01438": "pal", "SCPS-10083": "jp"}
# the settings the host's --schedule changes during a run (schedule.c k_set)
HOST_SETTINGS = {"analog", "free_camera", "invert_x", "invert_y", "speed", "no_recentre",
                 "widescreen", "ws_logic", "ws_exact", "interp", "interp_mobys", "interp_anim",
                 "lod_scale", "lod_budget", "lod_free", "skip_logos"}


def read_state(path):
    d = open(path, "rb").read()
    h = HDR.unpack_from(d, 0)
    hdr = dict(magic=h[0], format=h[1], header_size=h[2], build=h[3].rstrip(b"\0").decode(),
               layout=h[4:10], vblank=h[10], gamestate=h[11], level=h[12], nchunks=h[13])
    if hdr["magic"] != b"SPYVSTAT":
        raise ValueError(f"{path}: not a save state")
    o = hdr["header_size"]
    chunks = collections.OrderedDict()
    for _ in range(hdr["nchunks"]):
        tag, n = struct.unpack_from("<4sI", d, o)
        o += 8
        chunks[tag.decode()] = d[o:o + n]
        o += n
    return hdr, chunks


def hash32(p, h=0x811C9DC5):
    """savestate.c hash32."""
    n = len(p) & ~3
    for (w,) in struct.iter_unpack("<I", p[:n]):
        h = ((h ^ w) * 0x01000193) & 0xFFFFFFFF
        h ^= h >> 15
    for b in p[n:]:
        h = ((h ^ b) * 0x01000193) & 0xFFFFFFFF
    return h


def regions(hdr, chunks):
    """The build's address ranges: name -> (start, end), from the header's
    layout words (format 2: block, labels, text end, bss end, two functions)."""
    L = hdr["layout"]
    blk = chunks.get("BLCK", b"")
    lab = chunks.get("LABL", b"")
    text_lo = min(L[4], L[5]) & ~0xFFFFFF
    return {
        "block": (L[0], L[0] + len(blk)),
        "labels": (L[1], L[1] + len(lab)),
        "code": (text_lo, L[2]),
        "image": (L[2], L[3]),
    }


def explain(a, b, ra, rb):
    """The kind of address a (build A) and b (build B) both are, or None."""
    for k in ("block", "labels"):
        (a0, a1), (b0, b1) = ra[k], rb[k]
        if a0 <= a < a1 and b0 <= b < b1 and a - a0 == b - b0:
            return k
    # an address kept relative to the block's base (src/game/psx_mem.h's
    # packed addresses): the data labels at the same offset
    ta, tb = (a + ra["block"][0]) & 0xFFFFFFFF, (b + rb["block"][0]) & 0xFFFFFFFF
    (a0, a1), (b0, b1) = ra["labels"], rb["labels"]
    if a0 <= ta < a1 and b0 <= tb < b1 and ta - a0 == tb - b0:
        return "block-relative labels"
    # packed addresses (src/game/psx_mem.h, the native build): the low bits of
    # the host address, which decode relative to the block's base; the bits
    # above them (an OT tag's length) the same in both
    for name, mask, shift in (("24-bit", 0xFFFFFF, 0), ("21-bit", 0x1FFFFF, 0), ("halved", 0x1FFFFF, 1)):
        if (a & ~mask) == (b & ~mask):
            oa = (((a & mask) << shift) - ra["block"][0]) & ((mask << shift) | shift)
            ob = (((b & mask) << shift) - rb["block"][0]) & ((mask << shift) | shift)
            if oa == ob and oa < ra["block"][1] - ra["block"][0]:
                return name + " packed"
    for k in ("code", "image"):  # not checked further: another compiler's layout
        (a0, a1), (b0, b1) = ra[k], rb[k]
        if a0 <= a < a1 and b0 <= b < b1:
            return k
    return None


def same_saved_face(pos, a, b, ca, cb, ra, rb):
    """Recognize a packed moby face address in LABL (#349). RestoreFaces
    decodes the top 24 bits, then copies the low byte's count of words.
    Lit colours reuse the start of this table, so validate each surviving
    record against the restored model in both blocks independently."""
    n = a & 0xFF
    end = pos + 4 + 4 * n
    if not (FACE_START <= pos and end <= FACE_END and 1 <= n <= 127 and n == (b & 0xFF)):
        return False
    if len(ca["LABL"]) != LABELS_BYTES or len(cb["LABL"]) != LABELS_BYTES:
        return False
    offset = ((a >> 8) - ra["block"][0]) & 0xFFFFFF
    if offset % 4 or offset != (((b >> 8) - rb["block"][0]) & 0xFFFFFF):
        return False
    saved = ca["LABL"][pos + 4:end]
    return (saved == cb["LABL"][pos + 4:end]
            and all(c.get("BLCK", b"")[offset:offset + 4 * n] == saved for c in (ca, cb)))


def vram_part(x, y, pal=False):
    """Which of VRAM_PARTS a pixel is in."""
    if x < 512:
        if pal:
            return 0 if y < 256 else 1
        return 0 if y < 240 else 1 if y < 480 else 3
    return 2 if x < 768 and y < (256 if pal else 224) else 3


def vram_parts(d, pal=False):
    """The four hashes of savestate_vram_hash."""
    h = [0x811C9DC5] * 4
    for y in range(512):
        for x, n in ((0, 512), (512, 256), (768, 256)):
            k = vram_part(x, y, pal)
            h[k] = hash32(d[(y * 1024 + x) * 2:(y * 1024 + x + n) * 2], h[k])
    return h


def vram_pixels(xa, xb, pal=False):
    """How many pixels of each part differ, and how many of the pictures' by
    one step of red, green and blue at most."""
    names = PAL_VRAM_NAMES if pal else VRAM_NAMES
    n = {}
    for y in range(512):
        if xa[y * 2048:y * 2048 + 2048] == xb[y * 2048:y * 2048 + 2048]:
            continue
        for x, (a, b) in enumerate(zip(struct.unpack_from("<1024H", xa, y * 2048),
                                       struct.unpack_from("<1024H", xb, y * 2048))):
            if a != b:
                k = n.setdefault(vram_part(x, y, pal), [0, 0])
                k[0] += 1
                k[1] += a >> 15 == b >> 15 and max(abs((a >> s & 31) - (b >> s & 31)) for s in (0, 5, 10)) == 1
    return ", ".join(f"{t} pixels of {names[k]}" + (f" ({one} by one step of colour)" if k < 2 else "")
                     for k, (t, one) in sorted(n.items()))


def label(chunks, at):
    return struct.unpack_from("<I", chunks["LABL"], at - LABELS)[0]


def opening_screen(hdr, chunks):
    """The first draw also leaves a copy of the picture in the game's buffers."""
    return (hdr["gamestate"] in PICTURE_SCREENS and len(chunks.get("LABL", b"")) == LABELS_BYTES
            and label(chunks, SCREEN_DRAWS) == 1)


def vram_differs(a, b, opening, pal=False):
    """Flag differences confined to pictures, including the opening copy."""
    d = [i for i in range(4) if a[i] != b[i]]
    names = PAL_VRAM_NAMES if pal else VRAM_NAMES
    text = "only in " + " and ".join(names[i] for i in d)
    return 3 not in d and (2 not in d or opening), text


def unused(hdr, chunks):
    """[(chunk, start, end)]: the memory that is free by the game's own books,
    where only older drawings' leftovers are: the primitives' room past what
    the last draw wrote, and the terrain's lists past their end's 0. Every
    draw writes both again from their starts before it reads them."""
    blk = chunks.get("BLCK", b"")
    if len(chunks.get("LABL", b"")) != LABELS_BYTES:
        return []
    word = lambda at: label(chunks, at)
    lower, hud = (word(BUFFERS + 4 * i) - hdr["layout"][0] for i in (4, 6))  # m_LowerPolyBuffer, m_HudOTStart
    lo, hi = (word(at) - hdr["layout"][0] for at in (PRIM_NEXT, PRIM_END))
    if hdr["gamestate"] in PICTURE_SCREENS:  # they keep the textures under their picture there
        hi = min(hi, hud - (0x20200 if chunks.get("REGN") else 0x1C200))
    found = [("BLCK", lo, hi)] if 0 <= lower <= lo < hi <= hud <= len(blk) else []
    for start, end in LISTS:
        while start < end and word(start):
            start += 4
        found.append(("LABL", start - LABELS, end - LABELS))
    return found


def compare(path_a, path_b, out=sys.stdout, show=12, leftovers=""):
    """0 for matching states after address relocation and allowed unused
    memory differences, 2 for picture-only differences, 1 for other differences."""
    ha, ca = read_state(path_a)
    hb, cb = read_state(path_b)
    ok, pictures = True, False
    print(f"A {path_a}: build {ha['build']!r}, vblank {ha['vblank']}, gamestate {ha['gamestate']}, "
          f"level {ha['level']}", file=out)
    print(f"B {path_b}: build {hb['build']!r}, vblank {hb['vblank']}, gamestate {hb['gamestate']}, "
          f"level {hb['level']}", file=out)
    for k in ("format", "vblank", "gamestate", "level"):
        if ha[k] != hb[k]:
            print(f"header {k}: {ha[k]} / {hb[k]}: differs", file=out)
            ok = False
    if list(ca) != list(cb):
        print(f"chunks: {list(ca)} / {list(cb)}: differ", file=out)
        return 1
    ra, rb, but = regions(ha, ca), regions(hb, cb), []
    fa, fb = unused(ha, ca), unused(hb, cb)
    free = [(t, max(s, u), min(e, f)) for (t, s, e), (_, u, f) in zip(fa, fb)] if len(fa) == len(fb) else []
    # Only PAL writes a nonempty REGN chunk, even in 60 Hz mode.
    pal = bool(ca.get("REGN") and cb.get("REGN"))
    opening = opening_screen(ha, ca) and opening_screen(hb, cb)
    for tag in ca:
        xa, xb, rest = ca[tag], cb[tag], ""
        if len(xa) != len(xb):
            print(f"chunk {tag}: length {len(xa)} / {len(xb)}", file=out)
            ok = False
            continue
        if xa == xb:
            print(f"chunk {tag}: {len(xa)} bytes, identical (hash {hash32(xa):08x})", file=out)
            continue
        kinds = collections.Counter()
        bad = []
        n4 = len(xa) & ~3
        wa = struct.unpack_from(f"<{n4 // 4}I", xa)
        wb = struct.unpack_from(f"<{n4 // 4}I", xb)
        for i, (a, b) in enumerate(zip(wa, wb)):
            if a == b:
                continue
            k = explain(a, b, ra, rb) if tag not in NO_ADDRESSES else None
            if not k and tag == "LABL" and same_saved_face(i * 4, a, b, ca, cb, ra, rb):
                k = "moby face-save (same block offset and restored words)"
            if k:
                kinds[k] += 1
            else:
                bad.append((i * 4, a, b))
        if xa[n4:] != xb[n4:]:
            bad.append((n4, -1, -1))
        desc = ", ".join(f"{n} {k}" for k, n in kinds.most_common())
        for t, start, end in free:
            left = [w for w in bad if t == tag and start <= w[0] < end]
            if left:
                print(f"chunk {tag}: {len(left)} words differ in {start:#x}-{end:#x} ({left[0][0]:#x} to "
                      f"{left[-1][0] + 3:#x}), which is free: what earlier drawings left there"
                      + (f". {leftovers}" if leftovers else ""), file=out)
                if leftovers:
                    but.append(f"{len(left)} words of free memory in {tag}")
                    bad, rest = [w for w in bad if w not in left], "the rest "
        if tag == "BLCK" and opening:  # the picture as the pause read it, before it made its copy
            at = label(ca, BUFFERS + 16) - ha["layout"][0]
            end_picture = at + (0x10000 if pal else 0xE000)
            left = [w for w in bad if at <= w[0] < end_picture]
            if left:
                print(f"chunk {tag}: {len(left)} words differ in the picture the pause read back "
                      f"({at:#x}-{end_picture:#x}): " + ", ".join(f"{o:#x} {a:#010x} / {b:#010x}" for o, a, b in left[:show]),
                      file=out)
                bad, rest, pictures = [w for w in bad if w not in left], "the rest ", True
        text = ""
        if tag == "VRAM" and len(xa) == 1 << 20:
            only, text = vram_differs(vram_parts(xa, pal), vram_parts(xb, pal), opening, pal)
            text += ". " + vram_pixels(xa, xb, pal)
            if only:
                pictures = True
                print(f"chunk VRAM: {len(xa)} bytes, {len(bad)} words differ, {text}", file=out)
                continue
        if bad:
            ok = False
            print(f"chunk {tag}: {len(xa)} bytes, {len(bad)} words differ that are not addresses"
                  + (f" ({desc} addresses)" if desc else "")
                  + (f": {text}" if text else ""), file=out)
            for o, a, b in bad[:show]:
                print(f"  {tag}+{o:#x}: {a:#010x} / {b:#010x}", file=out)
        else:
            print(f"chunk {tag}: {len(xa)} bytes, {rest}the same but for addresses ({desc or 'none'})", file=out)
    print("SAME: the two states differ only in " + ", ".join(["addresses"] + but) + (" (see above)" if but else "")
          if ok and not pictures else "DIFFERENT: only the pictures, see above" if ok else "DIFFERENT: see above", file=out)
    return 2 if ok and pictures else 0 if ok else 1


def padded(tag):
    """A chunk's tag as the state has it (report.txt's keys keep the blanks)."""
    return (tag + "    ")[:4]


def host_env(kv):
    """The settings that are no option of the host but its environment. A
    report from before #405 doesn't name them: 0, as they were."""
    return ["env", f"SPYRO_TERRAIN_GPU={int(kv.get('terrain_gpu', '0'))}",
            f"VC_HANDOVER={int(kv.get('handover', '0'))}"]


def waited(path):
    """The lists whose terrain the CPU drew because the GPU's buffers weren't
    ready (terrain_gpu=1), by a log's "terrain1:" lines; None without any."""
    if not os.path.exists(path):
        return None
    n = re.findall(r"terrain1: .*, waited (\d+),", open(path, errors="replace").read())
    return sum(map(int, n)) if n else None


def judge(rep, kv, replay, host_state, out=sys.stdout):
    """0 when the host's replay (its folder, its save state) reached the
    report's state: the hashes, and the states themselves when the report has
    its own."""
    rep_state = os.path.join(rep, "state1.bin")
    full = os.path.exists(rep_state)
    hdr, chunks = read_state(host_state)
    want = {padded(k[5:]): v for k, v in kv.items() if k.startswith("hash.")}
    got = {}
    for tag, x in chunks.items():  # as savestate_hash
        if tag == "BLCK":
            got["STAK"] = f"{hash32(x[STACK]):08x}"
            x = x[:STACK.start] + x[STACK.stop:]
        got[tag] = f"{hash32(x):08x}"
    ok, pictures, unknown = True, False, []
    for tag, h in want.items():
        same = got.get(tag) == h
        if tag == "VRAM" and not same and full:
            print(f"hash {tag}: {h} / {got.get(tag)}: DIFFERS: compared below", file=out)
        elif tag == "VRAM" and not same and all("vram." + p in kv for p in VRAM_PARTS) and tag in chunks:
            # Older reports partitioned even PAL hashes at the US boundaries.
            pal = kv.get("vram.height") == "256"
            only, text = vram_differs([int(kv["vram." + p], 16) for p in VRAM_PARTS],
                                      vram_parts(chunks[tag], pal), opening_screen(hdr, chunks), pal)
            print(f"hash {tag}: {h} / {got[tag]}: DIFFERS, {text}", file=out)
            ok &= only
            pictures |= only
        elif tag in NO_ADDRESSES:
            print(f"hash {tag}: {h} / {got.get(tag)}: {'same' if same else 'DIFFERS'}", file=out)
            ok &= same
        elif same or full:
            print(f"hash {tag}: {h} / {got.get(tag)}: "
                  f"{'same' if same else 'holds addresses: compared below'}", file=out)
        elif tag != "ALL ":  # the others' hash
            print(f"hash {tag}: holds addresses: can't be compared without state1.bin", file=out)
            unknown.append(tag.strip())
    for tag, x in chunks.items():
        if tag in NO_ADDRESSES and tag not in want and x and not full:
            print(f"hash {tag}: not in the report", file=out)
            if tag == "REGN":  # reports before #405 have none: PAL's language and slots
                unknown.append(tag.strip())
            else:
                ok = False
    if full:
        why = ""
        if kv.get("terrain_gpu", "0") == "1":
            n = [waited(p) for p in (os.path.join(rep, "spyro.log"), os.path.join(replay, "host.txt"))]
            why = ("With terrain_gpu=1 the CPU draws a level's terrain until the GPU has its buffers, which "
                   "takes each machine its own time: by the logs {} lists in the report, {} in the replay"
                   .format(*("?" if x is None else x for x in n)))
        with open(os.path.join(replay, "compare.txt"), "w") as f:
            rc = compare(rep_state, host_state, out=f, leftovers=why)
        print(open(os.path.join(replay, "compare.txt")).read(), end="", file=out)
        ok &= rc != 1
        pictures |= rc == 2
    else:
        for k, v in (("vblank", kv["vblank_state"]), ("gamestate", kv.get("gamestate")), ("level", kv.get("level"))):
            if v is not None and int(v) != hdr[k]:
                print(f"{k}: {v} / {hdr[k]}: differs", file=out)
                ok = False
    if not ok:
        print("NOT REPLAYED: the host's state differs (see above)", file=out)
    elif pictures:
        print("NOT REPLAYED EXACTLY: the pictures differ (see above), all else that can be compared is the same"
              + (f"; not compared (the report has no state1.bin): {', '.join(unknown)}" if unknown else ""), file=out)
        ok = False
    elif full:
        print("REPLAYED: the host reached the report's state", file=out)
    else:
        print(f"REPLAYED: the host reached the report's state as far as its hashes tell; not compared "
              f"(the report has no state1.bin): {', '.join(unknown) or 'nothing'}", file=out)
    return 0 if ok else 1


def judge_self_test():
    """judge() on a made-up report with and without its state (#405)."""
    import io
    import tempfile

    def state(blk, lab, f1, chunks, gamestate):
        h = HDR.pack(b"SPYVSTAT", 2, HDR.size, b"test", blk, lab, f1 + 0x2FFF00, f1 + 0x4FFF00, f1,
                     f1 + 0x100, 100, gamestate, 10, len(chunks))
        return h + b"".join(struct.pack("<4sI", t.encode(), len(d)) + d for t, d in chunks)

    def chunks(blk, lab, vram=(1, 2, 3, 4), word=0x1234, regn=b""):
        return [("BLCK", struct.pack("<4I", blk + 0x8, lab + 4, word, 7)),
                ("LABL", struct.pack("<4I", blk + 8, 0, 0, 7)),
                ("VRAM", bytes(vram)), ("REGN", regn)]

    vita, host = (0x88005000, 0x8140ABE0, 0x81000100), (0x3FBED000, 0x082EEBE0, 0x08049000)
    CANT = "can't be compared without state1.bin"
    cases = [  # what, the report's chunks, its state in the folder, changes to report.txt, result, in the output
        ("no state, the same", {}, False, {}, 0, "not compared (the report has no state1.bin): BLCK, LABL"),
        ("no state, BLCK named", {}, False, {}, 0, "hash BLCK: holds addresses: " + CANT),
        ("no state, VRAM differs", {"vram": (1, 2, 3, 5)}, False, {}, 1, "DIFFERS"),
        ("no state, another level", {}, False, {"level": "11"}, 1, "level: 11 / 10: differs"),
        ("no state, another vblank", {}, False, {"vblank_state": "101"}, 1, "vblank: 101 / 100: differs"),
        ("no state, no level in the report", {}, False, {"level": None, "gamestate": None}, 0, "REPLAYED"),
        ("no state, no hash of VRAM", {}, False, {"hash.VRAM": None}, 1, "hash VRAM: not in the report"),
        ("no state, no hashes", {}, False, "nohash", 1, "NOT REPLAYED"),
        ("no state, PAL's hash", {"regn": b"\1\0\0\0"}, False, {}, 1, "hash REGN"),
        ("the state, the same", {}, True, {}, 0, "SAME"),
        ("the state, a data word differs", {"word": 0x1235}, True, {}, 1, "BLCK+0x8: 0x00001235 / 0x00001234"),
        ("no state, a data word differs: named, not seen", {"word": 0x1235}, False, {}, 0, CANT),
    ]
    fails = 0
    for what, change, full, edits, want, text in cases:
        with tempfile.TemporaryDirectory() as rep:
            a, b = chunks(*vita[:2], **change), chunks(*host[:2])
            kv = {"vblank_state": "100", "gamestate": "4", "level": "10"}
            kv.update({"hash." + t: f"{hash32(d):08x}" for t, d in a + [("ALL ", b"a")]})
            kv.update({"vram." + p: f"{h:08x}" for p, h in zip(VRAM_PARTS, vram_parts(a[2][1]))})
            if edits == "nohash":
                kv = {k: v for k, v in kv.items() if not k.startswith("hash.")}
            else:
                kv.update(edits)
                kv = {k: v for k, v in kv.items() if v is not None}
            gs = int(kv.get("gamestate", "4"))
            if full:
                open(os.path.join(rep, "state1.bin"), "wb").write(state(*vita, a, gs))
            open(os.path.join(rep, "host.bin"), "wb").write(state(*host, b, gs))
            out = io.StringIO()
            got = judge(rep, kv, rep, os.path.join(rep, "host.bin"), out=out)
            good = got == want and text in out.getvalue()
            print(f"self-test: {what}: {'ok' if good else 'WRONG'} ({got}, want {want})")
            if not good:
                print(out.getvalue())
                fails += 1
    for what, kv, want in (
            ("the GPU's terrain and the hand-over", {"terrain_gpu": "1", "handover": "4"},
             ["env", "SPYRO_TERRAIN_GPU=1", "VC_HANDOVER=4"]),
            ("a report that doesn't name them", {}, ["env", "SPYRO_TERRAIN_GPU=0", "VC_HANDOVER=0"])):
        got = host_env(kv)
        print(f"self-test: {what}: {'ok' if got == want else 'WRONG'} ({' '.join(got)})")
        fails += got != want
    return fails


def places_self_test():
    """judge() on states that differ in memory the game's books call free, and
    in the pictures (#405): what is let through, and what beside it isn't."""
    import io
    import tempfile
    LOWER, NEXT, END, HUD = 0x1000, 0x11000, 0x2E000, 0x2E600  # in the block; the pause keeps its textures from 0x12400

    def state(blk, lab, f1, at, gamestate, draws, pal):  # at: (chunk, offset) of the words to change
        B, L, V = bytearray(0x33000 if pal else 0x2F000), bytearray(LABELS_BYTES), bytearray(1 << 20)
        for lb, v in ((PRIM_NEXT, NEXT), (PRIM_END, END), (BUFFERS + 16, LOWER), (BUFFERS + 24, HUD + (0x4000 if pal else 0))):
            struct.pack_into("<I", L, lb - LABELS, blk + v)
        struct.pack_into("<I", L, SCREEN_DRAWS - LABELS, draws)
        struct.pack_into("<2I", L, LISTS[2][0] - LABELS, 5, 6)  # two entries, the end's 0
        for tag, o in at:
            struct.pack_into("<H", {"BLCK": B, "LABL": L, "VRAM": V}[tag], o, 0x21)
        d = ((b"BLCK", B), (b"LABL", L), (b"VRAM", V))
        if pal:
            d += ((b"REGN", bytes(4)),)
        h = HDR.pack(b"SPYVSTAT", 2, HDR.size, b"test", blk, lab, f1 + 0x2FFF00, f1 + 0x4FFF00, f1,
                     f1 + 0x100, 100, gamestate, 10, len(d))
        return h + b"".join(struct.pack("<4sI", t, len(x)) + bytes(x) for t, x in d)

    px = lambda x, y: ("VRAM", (y * 1024 + x) * 2)
    low = LISTS[2][0] - LABELS
    ONLY = "NOT REPLAYED EXACTLY"
    cases = [  # what, the words changed, the game state, its draws, terrain_gpu, the state's too, the result, in the output
        ("free: the first word after the last draw's", [("BLCK", NEXT)], 0, 0, 1, 1, 0, "3 lists in the report, 1 in the replay"),
        ("free: the last word", [("BLCK", END - 4)], 0, 0, 1, 1, 0, "1 words of free memory in BLCK"),
        ("the word before the free ones", [("BLCK", NEXT - 4)], 0, 0, 1, 1, 1, "BLCK+0x10ffc: 0x00000021"),
        ("the word after the free ones", [("BLCK", END)], 0, 0, 1, 1, 1, "BLCK+0x2e000: 0x00000021"),
        ("a free word and the one before it", [("BLCK", NEXT), ("BLCK", NEXT - 4)], 0, 0, 1, 1, 1, "NOT REPLAYED:"),
        ("a free word with terrain_gpu=0", [("BLCK", NEXT)], 0, 0, 0, 1, 1, "which is free"),
        ("the pause: the last free word", [("BLCK", 0x123FC)], 2, 9, 1, 1, 0, "1 words of free memory in BLCK"),
        ("the pause: its textures after that", [("BLCK", 0x12400)], 2, 9, 1, 1, 1, "BLCK+0x12400: 0x00000021"),
        ("a list: the first word past its end's 0", [("LABL", low + 12)], 0, 0, 1, 1, 0, "1 words of free memory in LABL"),
        ("a list: the last entry", [("LABL", low + 4)], 0, 0, 1, 1, 1, "LABL+"),
        ("a list: the last word", [("LABL", low + 0x1FC)], 0, 0, 1, 1, 0, "1 words of free memory in LABL"),
        ("the word after the lists", [("LABL", low + 0x200)], 0, 0, 1, 1, 1, "LABL+"),
        ("the inventory: the picture before it", [px(9, 240), px(9, 479)], 3, 1, 0, 1, 1, ONLY),
        ("the same without the state", [px(9, 479)], 3, 1, 0, 0, 1, ONLY),
        ("the inventory: the newer picture", [px(9, 239)], 3, 1, 0, 1, 1, "1 pixels of the picture at y 0 (1 by one step"),
        ("the same without the state", [px(9, 239)], 3, 1, 0, 0, 1, ONLY),
        ("the inventory, drawn twice", [px(9, 479)], 3, 2, 0, 1, 1, ONLY),
        ("play: a picture", [px(9, 240)], 0, 1, 0, 1, 1, ONLY),
        ("the same without the state", [px(9, 240)], 0, 1, 0, 0, 1, ONLY),
        ("the inventory: its copy", [px(767, 223)], 3, 1, 0, 1, 1, ONLY),
        ("play: a texture there", [px(767, 223)], 0, 1, 0, 1, 1, "NOT REPLAYED:"),
        ("the same without the state", [px(767, 223)], 0, 1, 0, 0, 1, "NOT REPLAYED:"),
        ("the inventory: the picture before it and a texture", [px(9, 479), px(768, 0)], 3, 1, 0, 1, 1, "NOT REPLAYED:"),
        ("the same without the state", [px(9, 479), px(768, 0)], 3, 1, 0, 0, 1, "NOT REPLAYED:"),
        ("a texture under the pictures", [px(9, 480)], 3, 1, 0, 1, 1, "NOT REPLAYED:"),
        ("the inventory: the picture it read", [("BLCK", LOWER + 0xDFFC)], 3, 1, 0, 1, 1, "words differ in the picture the pause read"),
        ("play: the same word", [("BLCK", LOWER + 0xDFFC)], 0, 1, 0, 1, 1, "NOT REPLAYED:"),
        ("the inventory: the word after that picture", [("BLCK", LOWER + 0xE000)], 3, 1, 0, 1, 1, "NOT REPLAYED:"),
    ]
    fails = 0
    pal_cases = [
        ("PAL first picture", [px(511, 255)], 3, 1, 0, 1, 1, "1 pixels of the picture at y 0"),
        ("PAL second picture", [px(511, 511)], 3, 1, 0, 1, 1, "1 pixels of the picture at y 256"),
        ("PAL picture without state", [px(511, 511)], 3, 1, 0, 0, 1, ONLY),
        ("PAL copy without state", [px(767, 255)], 3, 1, 0, 0, 1, ONLY),
        ("PAL texture after copy", [px(767, 256)], 3, 1, 0, 0, 1, "NOT REPLAYED:"),
        ("PAL copy area during play", [px(767, 255)], 0, 1, 0, 1, 1, "NOT REPLAYED:"),
        ("PAL last picture word", [("BLCK", LOWER + 0xFFFC)], 3, 1, 0, 1, 1, ONLY),
        ("PAL saved texture", [("BLCK", 0x12400)], 2, 9, 1, 1, 1, "BLCK+0x12400:"),
    ]
    for index, (what, at, gs, draws, gpu, full, want, text) in enumerate(cases + pal_cases):
        pal = index >= len(cases)
        with tempfile.TemporaryDirectory() as rep:
            a, b = (os.path.join(rep, n) for n in ("state1.bin", "host.bin"))
            open(a, "wb").write(state(0x88005000, 0x8140ABE0, 0x81000100, at, gs, draws, pal))
            open(b, "wb").write(state(0x3FBED000, 0x082EEBE0, 0x08049000, [], gs, draws, pal))
            kv = {"vblank_state": "100", "terrain_gpu": str(gpu), "gamestate": str(gs)}
            if not full:
                if pal:
                    kv["vram.height"] = "256"
                d = read_state(a)[1]["VRAM"]
                kv["hash.VRAM"] = f"{hash32(d):08x}"
                kv.update({"vram." + p: f"{h:08x}" for p, h in zip(VRAM_PARTS, vram_parts(d, pal))})
                os.remove(a)
            for name, n in (("spyro.log", (0, 3)), ("host.txt", (1,))):
                open(os.path.join(rep, name), "w").writelines(
                    f"[1] terrain1: mesh 1; lists 9, waited {k}, packets 9, lost 0\n" for k in n)
            out = io.StringIO()
            got = judge(rep, kv, rep, b, out=out)
            good = got == want and text in out.getvalue()
            print(f"self-test: {what}: {'ok' if good else 'WRONG'} ({got}, want {want})")
            if not good:
                print(out.getvalue())
                fails += 1
    return fails


def face_self_test():
    """A surviving face record and similar-looking words that must still differ."""
    def record(base, pos, count, offset, data):
        lab = bytearray(LABELS_BYTES)
        header = (((base + offset) & 0xFFFFFF) << 8) | count
        struct.pack_into("<3I", lab, pos, header, 1, 0x270)
        return header, {"LABL": lab, "BLCK": data}, {"block": (base, base + len(data))}

    block = struct.pack("<6I", 0, 1, 0x270, 1, 0x270, 0)
    fails = 0
    for what, pos, count, offset, other, data, want in (
            ("relocated", FACE_START, 2, 4, 4, block, True),
            ("last complete record", FACE_END - 12, 2, 4, 4, block, True),
            ("before table", FACE_START - 4, 2, 4, 4, block, False),
            ("past table", FACE_END - 8, 2, 4, 4, block, False),
            ("other offset with same words", FACE_START, 2, 4, 12, block, False),
            ("unaligned", FACE_START, 2, 5, 5, block, False),
            ("short block", FACE_START, 2, 4, 4, block[:8], False),
            ("other model data", FACE_START, 2, 4, 4, bytes(len(block)), False),
            ("zero count", FACE_START, 0, 4, 4, block, False),
            ("past block", FACE_START, 2, 20, 20, block, False),
            ("different count", FACE_START, 1, 4, 4, block, False)):
        a, ca, ra = record(0x88005000, pos, 2 if count else 0, offset, block)
        b, cb, rb = record(0x3FBED000, pos, count, other, data)
        got = same_saved_face(pos, a, b, ca, cb, ra, rb)
        print(f"self-test: moby face {what}: {'ok' if got == want else 'WRONG'}")
        fails += got != want
    return fails


def self_test():
    """compare() on made-up states of two builds (ctest bugrep_compare)."""
    import io
    import tempfile

    def state(blk, lab, f1, f2, etext, end, words, vram):
        chunks = [("BLCK", struct.pack("<16I", *words(blk, lab, f1))),
                  ("LABL", struct.pack("<4I", blk + 8, 0, 0, 7)),
                  ("VRAM", bytes(vram))]
        h = HDR.pack(b"SPYVSTAT", 2, HDR.size, b"test", blk, lab, etext, end, f1, f2, 100, 4, 10,
                     len(chunks))
        return h + b"".join(struct.pack("<4sI", t.encode(), len(d)) + d for t, d in chunks)

    def words(blk, lab, f1, bad=0):
        w = [0] * 16
        w[0], w[1], w[2], w[3] = blk + 0x20, lab + 4, f1 + 0x40, 0x1234
        w[4] = 0x5678 + bad
        return w

    vita = (0x88005000, 0x8140ABE0, 0x81000100, 0x81000200, 0x81300000, 0x81500000)
    host = (0x3FBED000, 0x082EEBE0, 0x08049000, 0x08049100, 0x08200000, 0x08400000)
    cases = [  # (what, host's words, host's VRAM, the result wanted)
        ("only addresses differ", lambda b, l, f: words(b, l, f), [1, 2, 3, 4], 0),
        ("a data word differs", lambda b, l, f: words(b, l, f, 1), [1, 2, 3, 4], 1),
        ("a pointer to another place", lambda b, l, f: [b + 0x24] + words(b, l, f)[1:], [1, 2, 3, 4], 1),
        ("a chunk without addresses differs", lambda b, l, f: words(b, l, f), [1, 2, 3, 5], 1),
    ]
    fails = session_self_test() + judge_self_test() + places_self_test() + face_self_test()
    with tempfile.TemporaryDirectory() as d:
        a = os.path.join(d, "a.bin")
        open(a, "wb").write(state(*vita, words, [1, 2, 3, 4]))
        for what, w, vram, want in cases:
            b = os.path.join(d, "b.bin")
            open(b, "wb").write(state(*host, w, vram))
            out = io.StringIO()
            got = compare(a, b, out=out)
            print(f"self-test: {what}: {'ok' if got == want else 'WRONG'} ({got}, want {want})")
            if got != want:
                print(out.getvalue())
                fails += 1
    return 1 if fails else 0


def scan_session(lines, kv):
    """What in a format 2 report the host can't follow, in the session's
    order: [(vblank, loads before it, why, line index or None)]."""
    stops = []
    if kv.get("from_boot") != "1":
        gap = int(kv.get("gap_vblank", "-1"))
        if gap >= 0:
            stops.append((gap, 0, "the recorder was off from here: the log has a hole", None))
        else:
            stops.append((int(kv.get("first_vblank", "0")), 0,
                          "the log outgrew its cap (bug_report_kb): it starts here, not at boot",
                          None))
    # the vertex cache: only its mode 2 (persp/subpixel) changes game memory,
    # the host's --vcache (host_args); mode 1 (tex_filter alone) marks the
    # walk's vertices, not the game's primitives, as mode 0 (#350)
    vc2 = kv.get("vcache") == "2"
    loads = 0
    for i, line in enumerate(lines):
        f = line.split("#", 1)[0].split()
        if len(f) < 2:
            continue
        v, what = int(f[0].split(":")[0]), f[1]
        if what == "load-other":
            stops.append((v, loads, f"state {f[2]} loaded, saved before this session "
                                    "(the host has no such state)", i))
        elif what == "set":
            name, _, value = f[2].partition("=")
            if name == "vcache":
                if (value == "2") != vc2:  # 0 and 1 are the same to the game (#350)
                    stops.append((v, loads, f"{f[2]}: the host can't change --vcache during a run", i))
                vc2 = value == "2"
            elif name not in HOST_SETTINGS:
                stops.append((v, loads, f"{f[2]}: the host can't change {name} during a run", i))
        if what in ("load", "load-other"):
            loads += 1
    return stops


def session_self_test():
    """scan_session on made-up sessions."""
    base = ["1 none", "100 cross", "300 late 2", "400 set widescreen=1", "500 save 2",
            "900 load 2", "510 up", "700 cheat warp:23"]
    cases = [
        ("a session the host follows", base, {"from_boot": "1"}, []),
        ("a state of another session", base + ["800 load-other 3", "805 none"],
         {"from_boot": "1"}, [(800, 1)]),
        ("a setting the host can't change", base + ["600 set tick60=0"], {"from_boot": "1"},
         [(600, 1)]),
        ("a hole in the log", base, {"from_boot": "0", "gap_vblank": "250"}, [(250, 0)]),
        ("tex_filter alone (vcache=1) from boot", base, {"from_boot": "1", "vcache": "1"}, []),
        ("vcache 0 to 1 and back", base + ["600 set vcache=1", "650 set vcache=0"],
         {"from_boot": "1", "vcache": "0"}, []),
        ("vcache 1 to 2 (the wobble fix turned on)", base + ["600 set vcache=2"],
         {"from_boot": "1", "vcache": "1"}, [(600, 1)]),
        ("vcache 2 to 1 (the wobble fix turned off)", base + ["600 set vcache=1"],
         {"from_boot": "1", "vcache": "2"}, [(600, 1)]),
        ("the GPU's terrain turned off", base + ["600 set terrain_gpu=0"],
         {"from_boot": "1", "terrain_gpu": "1"}, [(600, 1)]),
    ]
    fails = 0
    for what, lines, kv, want in cases:
        got = [(v, n) for v, n, _, _ in scan_session(lines, kv)]
        print(f"self-test: {what}: {'ok' if got == want else 'WRONG'} ({got}, want {want})")
        fails += got != want
    return fails


def read_report(path):
    kv, notes, in_notes = {}, [], False
    for line in open(os.path.join(path, "report.txt")):
        line = line.rstrip("\n")
        if line.startswith("#") or not line:
            continue
        if line == "[notes]":
            in_notes = True
        elif in_notes:
            notes.append(line)
        elif "=" in line:
            k, v = line.split("=", 1)
            kv[k] = v
    return kv, notes


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    ap.add_argument("report", nargs="?")
    ap.add_argument("--bin", help="the native-memory linux32 host's spyro")
    ap.add_argument("--disc", default="disc/files")
    ap.add_argument("--out", help="the replay's folder (default REPORT/replay)")
    ap.add_argument("--runner", default="", help="a command the host runs under (tools/tc)")
    ap.add_argument("--force", action="store_true", help="replay what the host can't follow anyway")
    ap.add_argument("--timeout", type=int, default=3600, help="seconds the host may run (0: no limit)")
    ap.add_argument("--compare", nargs=2, metavar=("A", "B"), help="only compare two states")
    ap.add_argument("--self-test", action="store_true", help="the compare on made-up states")
    args = ap.parse_args()
    if args.self_test:
        return self_test()
    if args.compare:
        return 1 if compare(*args.compare) else 0
    if not args.report or not args.bin:
        ap.error("REPORT and --bin are needed")
    rep = args.report
    kv, notes = read_report(rep)
    out = args.out or os.path.join(rep, "replay")
    for n in notes:
        print(f"note: {n}")
    problems = []
    fmt = kv.get("format")
    if fmt not in ("1", "2"):
        print(f"bugrep_replay: report format {fmt}: this tool reads 1 and 2")
        return 2
    vreq, vstate = int(kv["vblank_request"]), int(kv["vblank_state"])
    session, drop = [], set()
    if fmt == "1":
        if kv.get("from_boot") != "1":
            problems.append("the pad log doesn't start at boot (a state was loaded, or it outgrew "
                            "its cap)")
        if kv.get("pad_types") == "3":
            problems.append("the pad switched between digital and analog (a format 1 report has "
                            "no record of when)")
    else:
        session = [l.rstrip("\n") for l in open(os.path.join(rep, kv.get("session", "session.txt")))]
        for v, loads, why, i in scan_session(session, kv):
            problems.append(f"the replay stops matching at vblank {v}"
                            + (f" (after {loads} state loads)" if loads else "") + f": {why}")
            if i is not None:
                drop.add(i)
        print(f"bugrep_replay: the session has {kv.get('changes', '?')} setting changes, "
              f"{kv.get('saves', '?')} states saved, {kv.get('loads', '?')} loaded, "
              f"{kv.get('cheats', '?')} cheats, {kv.get('late_vsyncs', '?')} late VSyncs")
    if kv.get("realtime") == "1":
        print("note: a real-time report: the replay follows its late VSyncs; what else the clock "
              "decided (cd_async, dd_budget=auto) it can't")
    for p in problems:
        print(f"bugrep_replay: {p}")
    if problems and not args.force:
        print("bugrep_replay: the host can't replay this report to its end (--force to try)")
        return 2
    shutil.rmtree(out, ignore_errors=True)
    # the PAL and the Japanese disc's cards and states have a folder of their own (D132)
    save = os.path.join(out, "save", SAVE_DIRS.get(kv.get("region"), ""))
    os.makedirs(save)
    for c in ("card0", "card1"):  # a card is a folder with a file for each save (libmcrd.c)
        if os.path.isdir(os.path.join(rep, c)):
            shutil.copytree(os.path.join(rep, c), os.path.join(save, c))
    # behind the runner, so that it reaches the host inside tools/tc's container
    cmd = shlex.split(args.runner) + host_env(kv) + [
        args.bin, "--disc", args.disc, "--save", os.path.join(out, "save"),
        "--shot-dir", out]
    if fmt == "1":  # the pad, then the late VSyncs as a schedule (no --hitch limit)
        cmd += ["--pad", os.path.join(rep, "pad.txt"), "--state", f"{vreq}:save:1",
                "--frames", str(vstate + 4), "--schedule", os.path.join(rep, "steps.txt")]
    else:  # the session, the report's state where the Vita asked for it, the end
        sched = os.path.join(out, "schedule.txt")
        with open(sched, "w") as f:
            for i, line in enumerate(session):
                f.write(("# (left out) " if i in drop else "") + line + "\n")
            # the end, and how many VSyncs the run may take in all (the
            # stretches loads replay again count twice) before it gives up
            limit = vstate + sum(int(l.split()[0]) for i, l in enumerate(session)
                                 if i not in drop and l.split()[1:2] == ["load"]) + 2000
            f.write(f"{vreq + 1} save 1  # the report's state\n{vstate + 4} end {limit}\n")
        cmd += ["--schedule", sched]
    cmd += shlex.split(kv.get("host_args", ""))
    print("bugrep_replay: " + " ".join(shlex.quote(c) for c in cmd))
    with open(os.path.join(out, "host.txt"), "w") as log:
        try:
            rc = subprocess.call(cmd, stdout=log, stderr=subprocess.STDOUT,
                                 timeout=args.timeout or None)
        except subprocess.TimeoutExpired:
            rc = "a timeout"
    steps = [l.strip() for l in open(os.path.join(out, "host.txt")) if "out of step:" in l]
    if steps:  # the run went another way: where it first did
        print(f"bugrep_replay: {len(steps)} schedule lines out of step; the first: {steps[0]}")
    if rc == 3:
        print("NOT REPLAYED: the host's run left the session's schedule"
              + (" (see above)" if steps else f" (see {out}/host.txt)"))
        return 1
    if rc != 0:
        print(f"bugrep_replay: the host exited {rc} (see {out}/host.txt)")
        return 2
    host_state = os.path.join(save, "state1.bin")
    if not os.path.exists(host_state):
        print(f"bugrep_replay: the host wrote no state (see {out}/host.txt)")
        return 1
    return judge(rep, kv, out, host_state)


if __name__ == "__main__":
    sys.exit(main())
