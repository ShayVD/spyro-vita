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
(vblank_request), so it is written at the next loop top as the Vita's was, and
hashes every chunk there (--state-hash).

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
Exit 0 when the replay reached the same state, 1 when it didn't, 2 when it
couldn't run (a bad report, a report the host can't replay).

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
import shlex
import shutil
import struct
import subprocess
import sys

HDR = struct.Struct("<8sII64s6I3iI")  # src/game/savestate.c's Header
# chunks that hold no address of the build (savestate.c k_chunks)
NO_ADDRESSES = {"SCRP", "KRAM", "VRAM", "SPU ", "XA  ", "MCRD", "PLAT", "T60 ", "REGN"}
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


def compare(path_a, path_b, out=sys.stdout, show=12):
    """0 when the two states (two builds) are the same but for addresses."""
    ha, ca = read_state(path_a)
    hb, cb = read_state(path_b)
    ok = True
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
    ra, rb = regions(ha, ca), regions(hb, cb)
    for tag in ca:
        xa, xb = ca[tag], cb[tag]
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
            if k:
                kinds[k] += 1
            else:
                bad.append((i * 4, a, b))
        if xa[n4:] != xb[n4:]:
            bad.append((n4, -1, -1))
        desc = ", ".join(f"{n} {k}" for k, n in kinds.most_common())
        if bad:
            ok = False
            print(f"chunk {tag}: {len(xa)} bytes, {len(bad)} words differ that are not addresses"
                  + (f" ({desc} addresses)" if desc else ""), file=out)
            for o, a, b in bad[:show]:
                print(f"  {tag}+{o:#x}: {a:#010x} / {b:#010x}", file=out)
        else:
            print(f"chunk {tag}: {len(xa)} bytes, the same but for addresses ({desc})", file=out)
    print("SAME: the two states differ only in addresses" if ok else "DIFFERENT: see above", file=out)
    return 0 if ok else 1


def padded(tag):
    """A chunk's tag as the state has it (report.txt's keys keep the blanks)."""
    return (tag + "    ")[:4]


def host_env(kv):
    """The settings that are no option of the host but its environment. A
    report from before #405 doesn't name them: 0, as they were."""
    return ["env", f"SPYRO_TERRAIN_GPU={int(kv.get('terrain_gpu', '0'))}",
            f"VC_HANDOVER={int(kv.get('handover', '0'))}"]


def judge(rep, kv, replay, host_state, out=sys.stdout):
    """0 when the host's replay (its folder, its save state) reached the
    report's state: the hashes, and the states themselves when the report has
    its own."""
    vstate = int(kv["vblank_state"])
    rep_state = os.path.join(rep, "state1.bin")
    full = os.path.exists(rep_state)
    hdr, chunks = read_state(host_state)
    # the chunks' hashes at the state's loop top
    want = {padded(k[5:]): v for k, v in kv.items() if k.startswith("hash.")}
    got = None
    for line in open(os.path.join(replay, "hash.tsv")):
        f = line.rstrip("\n").split("\t")
        if int(f[0]) == vstate:
            got = dict(x.split("=", 1) for x in f[1:])  # the last line at that vblank: after the save
    ok, unknown = True, []
    if got is None:
        print(f"bugrep_replay: the host had no loop top at vblank {vstate}", file=out)
        ok, got = False, {}
        want = {}
    else:
        got = {padded(k): v for k, v in got.items()}
        for tag, x in chunks.items():  # what --state-hash leaves out (REGN)
            got.setdefault(tag, f"{hash32(x):08x}")
    for tag, h in want.items():
        same = got.get(tag) == h
        if tag in NO_ADDRESSES:
            print(f"hash {tag}: {h} / {got.get(tag)}: {'same' if same else 'DIFFERS'}", file=out)
            ok &= same
        elif same or full:
            print(f"hash {tag}: {h} / {got.get(tag)}: "
                  f"{'same' if same else 'holds addresses: compared below'}", file=out)
        elif tag != "ALL ":  # the others' hash
            print(f"hash {tag}: holds addresses: can't be compared without state1.bin", file=out)
            unknown.append(tag.strip())
    for tag, x in chunks.items():
        if tag in NO_ADDRESSES and tag not in want and got and x and not full:
            print(f"hash {tag}: not in the report", file=out)
            if tag == "REGN":  # reports before #405 have none: PAL's language and slots
                unknown.append(tag.strip())
            else:
                ok = False
    if full:
        with open(os.path.join(replay, "compare.txt"), "w") as f:
            rc = compare(rep_state, host_state, out=f)
        print(open(os.path.join(replay, "compare.txt")).read(), end="", file=out)
        ok &= rc == 0
    else:
        for k, v in (("vblank", vstate), ("gamestate", kv.get("gamestate")), ("level", kv.get("level"))):
            if v is not None and int(v) != hdr[k]:
                print(f"{k}: {v} / {hdr[k]}: differs", file=out)
                ok = False
    if not ok:
        print("NOT REPLAYED: the host's state differs (see above)", file=out)
    elif full:
        print("REPLAYED: the host reached the report's state", file=out)
    else:
        print("REPLAYED: the host reached the report's state as far as its hashes tell; not compared "
              f"(the report has no state1.bin): {', '.join(unknown) or 'nothing'}", file=out)
    return 0 if ok else 1


def judge_self_test():
    """judge() on a made-up report with and without its state (#405)."""
    import io
    import tempfile

    def state(blk, lab, f1, chunks, vblank=100, level=10):
        h = HDR.pack(b"SPYVSTAT", 2, HDR.size, b"test", blk, lab, f1 + 0x2FFF00, f1 + 0x4FFF00, f1,
                     f1 + 0x100, vblank, 4, level, len(chunks))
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
        ("no state, another vblank", {}, False, {"vblank_state": "101"}, 1, "no loop top at vblank 101"),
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
            if edits == "nohash":
                kv = {k: v for k, v in kv.items() if not k.startswith("hash.")}
            else:
                kv.update(edits)
                kv = {k: v for k, v in kv.items() if v is not None}
            if full:
                open(os.path.join(rep, "state1.bin"), "wb").write(state(*vita, a))
            open(os.path.join(rep, "host.bin"), "wb").write(state(*host, b))
            with open(os.path.join(rep, "hash.tsv"), "w") as f:  # REGN left out, as the host does
                for v in (99, 100):
                    f.write(f"{v}\t" + "\t".join(f"{t}={hash32(d):08x}" for t, d in b[:3]) + "\tALL =0\n")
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
    fails = session_self_test() + judge_self_test()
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
        return compare(*args.compare)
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
        "--state-hash", os.path.join(out, "hash.tsv"), "--shot-dir", out]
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
