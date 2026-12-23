#!/usr/bin/env python3
"""Judge the window grabs of a drawpath run (#367; README.md): check.py RUN_DIR

Reads RUN_DIR/drawpath.log and RUN_DIR/win-N.png (N = case * 10 + repeat) and prints, for each case, how many
cells don't show the colour main.c gave them. A grab passes through the display's colour space, so its colours are
matched to the expected ones by a fit per channel over the same grab's cells; the fit's leftover is printed for the
reference case. Needs numpy (/usr/bin/python3 has it here). Exit 0 when every case is right, 1 when some are wrong, 2 when a grab is missing.
"""
import functools
import re
import struct
import subprocess
import sys
import tempfile
from pathlib import Path

import numpy as np

W, H, CELL, COLS, ROWS, EDGE, SPLIT = 960, 544, 6, 156, 87, 12, 32768 // 3


def colours(frame):
    t = np.arange(COLS * ROWS, dtype=np.uint64)
    h = ((t * 2654435761) ^ (frame * 40503 & 0xFFFFFFFF)) & 0xFFFFFFFF
    return np.stack([64 + (h >> 24) % 192, 64 + (h >> 13 & 255) % 192, 64 + (h >> 5 & 255) % 192], 1).astype(float)


@functools.lru_cache(4)
def read(path):
    """The grab as rows of RGB, through sips (the grabs are macOS's own) and a BMP."""
    with tempfile.TemporaryDirectory() as d:
        bmp = Path(d) / "a.bmp"
        subprocess.run(["sips", "-s", "format", "bmp", str(path), "--out", str(bmp)], check=True, capture_output=True)
        b = bmp.read_bytes()
    at, w, h, bits = *struct.unpack("<I", b[10:14]), *struct.unpack("<ii", b[18:26]), *struct.unpack("<H", b[28:30])
    n = bits // 8
    row = (w * n + 3) & ~3
    im = np.frombuffer(b, np.uint8, row * abs(h), at).reshape(abs(h), row)[:, : w * n].reshape(abs(h), w, n)
    return (im[::-1] if h > 0 else im)[:, :, 2::-1].astype(float)


def cells(path, flip):
    im = read(path)
    k = im.shape[1] / W
    top = im.shape[0] - H * k  # a title bar, if the grab has one
    t = np.arange(COLS * ROWS)
    x, y = EDGE + t % COLS * CELL + 1.5, EDGE + t // COLS * CELL + 1.5
    if flip:
        y = H - y
    return im[(top + y * k).astype(int), (x * k).astype(int)]


def judge(path, c, frame, lut):
    n = c["verts"] // 3
    want = colours(0 if c["buf"] == "static" else frame)
    drawn = np.zeros(COLS * ROWS, bool)
    drawn[{0: slice(0, n), 1: slice(0, SPLIT), 2: slice(SPLIT + 1, n)}[c["part"]]] = True
    best = None
    for flip in (0, 1):
        got = cells(path, flip)
        exp = np.where(drawn[:, None], lut(want), lut(np.zeros_like(want)))
        bad = np.abs(got - exp).max(1) > 10
        res = (int(bad.sum()), int((bad & (got.max(1) < 24)).sum()), int(drawn.sum()), flip)
        best = min(best, res) if best else res
    return best


def main():
    run = Path(sys.argv[1])
    row = re.compile(r"^\w+ +(\d+) (\S+) +(\S+) +(\S+) verts=(\d+) draws=(\d+) attrs=(\d+) part=(\d) finish=(\d) "
                     r"rebase=(\d) frames=(\d+) copy=(\d+) KB")
    cs = []
    for line in (run / "drawpath.log").read_text().splitlines():
        if m := row.match(line):
            g = m.groups()
            cs.append(dict(id=int(g[0]), name=g[1], path=g[2], buf=g[3], verts=int(g[4]), draws=int(g[5]),
                           attrs=int(g[6]), part=int(g[7]), finish=int(g[8]), rebase=int(g[9]), frames=int(g[10]),
                           copy=int(g[11])))
    # the display's colour space, from the first case (glDrawArrays, the reference): a cubic a channel
    ref, coef, fit = cs[0], None, 0
    for flip in (0, 1):
        got = cells(run / f"win-{ref['id'] * 10}.png", flip)[: ref["verts"] // 3]
        if got.max(1).min() < 24:  # the empty side of the picture: upside down
            continue
        want = colours(0 if ref["buf"] == "static" else ref["frames"] - 1)[: ref["verts"] // 3]
        a = np.stack([np.ones(len(want))] + [want[:, i] ** p / 255 ** (p - 1) for i in range(3) for p in (1, 2, 3)], 1)
        sol, *_ = np.linalg.lstsq(a, got, rcond=None)
        err = np.abs(a @ sol - got).max()
        if coef is None or err < fit:
            coef, fit = sol, err
    if coef is None:
        sys.exit(f"{ref['name']}: cells are empty, no reference")
    print(f"colour fit from {ref['name']}: worst cell {fit:.1f} of 255 off")

    def lut(w):
        a = np.stack([np.ones(len(w))] + [w[:, i] ** p / 255 ** (p - 1) for i in range(3) for p in (1, 2, 3)], 1)
        return np.where(w.max(1, keepdims=True) == 0, 0, a @ coef)

    failed = missing = 0
    for c in cs:
        res = []
        for r in range(2):
            f = run / f"win-{c['id'] * 10 + r}.png"
            if f.exists():
                res.append(judge(f, c, c["frames"] * (r + 1) - 1, lut))
        if len(res) < 2:
            missing += 1
        w = max(res) if res else (-1, -1, 0, 0)
        ok = res and w[0] == 0
        failed += not ok
        print(f"{'PASS' if ok else 'FAIL' if res else 'MISS'} {c['id']:02d} {c['name']:<16} {c['path']:<8} "
              f"{c['buf']} verts={c['verts']} draws={c['draws']} attrs={c['attrs']} part={c['part']} "
              f"finish={c['finish']} rebase={c['rebase']} copy={c['copy'] / 1024:.1f} MB: "
              f"wrong {w[0]} of {w[2]} ({w[1]} empty), {len(res)} grabs")
    print(f"{len(cs) - failed} of {len(cs)} cases right")
    return 2 if missing else 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
