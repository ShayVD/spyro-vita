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
host's options (report.txt host_args=), a save state of the moment
(state1.bin) and each of its chunks' hashes. The host plays the session from
boot with those options and the cards, asks for a save state where the Vita
asked (vblank_request), so it is written at the next loop top as the Vita's
was, and hashes every chunk there (--state-hash).

SPYRO must be a native-memory host build (-DSPYRO_NATIVE_MEM=ON,
docs/host-build.md: build/linux32-native), whose states are format 2 as the
Vita's. A state holds addresses (D51), and the Vita's and the host's differ, so
no build loads the other's state. The check instead:
  - chunks without addresses (scratchpad, kernel RAM, VRAM, SPU, XA, the
    card's result, the vblank, the 60 Hz rules, PAL's) must hash the same;
  - every other chunk must be identical but for words that are an address in
    both builds: the same offset into the game's memory block (BLCK) or the
    data labels (LABL), or a code or other image address in each.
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
    fails = session_self_test()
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
    os.makedirs(os.path.join(out, "save"))
    for c in ("card0", "card1"):
        if os.path.exists(os.path.join(rep, c)):
            shutil.copy(os.path.join(rep, c), os.path.join(out, "save", c))
    cmd = shlex.split(args.runner) + [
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
    host_state = os.path.join(out, "save", "state1.bin")
    if not os.path.exists(host_state):
        print(f"bugrep_replay: the host wrote no state (see {out}/host.txt)")
        return 1
    # the chunks' hashes at the state's loop top
    want = {k[5:]: v for k, v in kv.items() if k.startswith("hash.")}
    got = None
    for line in open(os.path.join(out, "hash.tsv")):
        f = line.rstrip("\n").split("\t")
        if int(f[0]) == vstate:
            got = dict(x.split("=", 1) for x in f[1:])  # the last line at that vblank: after the save
    ok = True
    if got is None:
        print(f"bugrep_replay: the host had no loop top at vblank {vstate}")
        ok = False
    else:
        for tag, h in want.items():
            tag4 = (tag + "    ")[:4]
            same = got.get(tag4) == h
            if tag4 in NO_ADDRESSES:
                print(f"hash {tag4}: {h} / {got.get(tag4)}: {'same' if same else 'DIFFERS'}")
                ok &= same
            else:
                print(f"hash {tag4}: {h} / {got.get(tag4)}: "
                      f"{'same' if same else 'holds addresses: compared below'}")
    with open(os.path.join(out, "compare.txt"), "w") as f:
        rc = compare(os.path.join(rep, "state1.bin"), host_state, out=f)
    print(open(os.path.join(out, "compare.txt")).read(), end="")
    ok &= rc == 0
    print("REPLAYED: the host reached the report's state" if ok
          else "NOT REPLAYED: the host's state differs (see above)")
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
