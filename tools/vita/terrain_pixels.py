#!/usr/bin/env python3
"""Read the hardware HD samples from #413 at the original camera positions."""
import argparse
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "third_party/encore/targets/vita/tools"))
from shots_cmp import read_png

LINE = [(598, 458), (824, 370), (923, 334), (879, 350), (890, 346)]
ROUTES = {
    "toasty": {
        **{v: LINE for v in (11700, 12000, 12300, 12600)},
        13200: [(608, 518)],
        13500: [(304, 192), (330, 191)],
        13700: [(282, 213), (400, 157), (524, 205)],
    },
    "stone": {8400: [(446, 377), (492, 364)], 9000: [(225, 537)]},
}


def samples(path, points):
    w, h, channels, rows = read_png(path)
    if (w, h) != (960, 544) or channels < 3:
        raise ValueError(f"{path} requires a 960x544 RGB or RGBA capture")

    def rgb(x, y):
        start = x * channels
        return tuple(rows[y][start:start + 3])

    if all(row == rows[0] for row in rows):
        raise ValueError(f"{path} has identical rows, check GPU readback")

    for x, y in points:
        color = rgb(x, y)
        neighbours = [(x - 1, y), (x + 1, y), (x, y - 1), (x, y + 1)]
        distance = min(max(abs(a - b) for a, b in zip(color, rgb(i, j))) for i, j in neighbours)
        yield x, y, color, distance, "MARK" if color == (255, 0, 255) else "-"


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("route", choices=ROUTES)
    parser.add_argument("runs", type=Path, nargs="+")
    args = parser.parse_args()
    print("frame x y RGB nearest_delta marker run")
    for frame, points in ROUTES[args.route].items():
        for run in args.runs:
            for sample in samples(run / f"shot-{frame}-hd.png", points):
                print(frame, *sample, run)


if __name__ == "__main__":
    main()
