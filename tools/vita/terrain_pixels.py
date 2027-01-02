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
    "stone": {
        8400: [(446, 377), (492, 364), (538, 351), (577, 340), (584, 338), (708, 303)],
        9000: [(225, 537)],
    },
}


def capture(path):
    w, h, channels, rows = read_png(path)
    if (w, h) != (960, 544) or channels < 3:
        raise ValueError(f"{path} requires a 960x544 RGB or RGBA capture")

    if all(row == rows[0] for row in rows):
        raise ValueError(f"{path} has identical rows, check GPU readback")

    # Compare RGB only, even when some captures include alpha.
    if channels == 3:
        return rows
    result = []
    for row in rows:
        rgb = bytearray(w * 3)
        for i in range(3):
            rgb[i::3] = row[i::channels]
        result.append(bytes(rgb))
    return result


def samples(image, points):
    def rgb(x, y):
        return tuple(image[y][3*x:3*x+3])

    for x, y in points:
        color = rgb(x, y)
        neighbours = [(x - 1, y), (x + 1, y), (x, y - 1), (x, y + 1)]
        distance = min(max(abs(a - b) for a, b in zip(color, rgb(i, j))) for i, j in neighbours)
        yield x, y, color, distance, "MARK" if color == (255, 0, 255) else "-"


def compare(reference, marked, clamped, points):
    """Count changes across the frame separately from the named coordinates."""
    magenta = bytes((255, 0, 255))
    markers = changed = unmatched = 0
    hits, moved, examples = [], [], []
    for y, rows in enumerate(zip(reference, marked, clamped)):
        if rows[0] == rows[1] == rows[2]:
            continue
        for offset in range(0, len(rows[0]), 3):
            x = offset // 3
            base, mark, clamp = (row[offset:offset+3] for row in rows)
            if mark == magenta and clamp != magenta and base != magenta:
                markers += 1
                if (x, y) in points:
                    hits.append((x, y))
                elif len(examples) < 5:
                    examples.append((x, y))
            elif mark != clamp:
                unmatched += 1
            if base != clamp:
                changed += 1
                if (x, y) in points:
                    moved.append((x, y))
    return dict(new_marks=markers, marked_targets=hits, other_examples=examples,
                clamp_changes=changed, changed_targets=moved, unexplained_probe_diffs=unmatched)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("route", choices=ROUTES)
    parser.add_argument("runs", type=Path, nargs="+")
    parser.add_argument("--compare", action="store_true",
                        help="compare whole frames in reference, mark and clamp order")
    args = parser.parse_args()
    if args.compare and len(args.runs) != 3:
        parser.error("--compare requires REFERENCE MARKED CLAMPED")
    print("frame x y RGB nearest_delta marker run")
    for frame, points in ROUTES[args.route].items():
        images = []
        for run in args.runs:
            image = capture(run / f"shot-{frame}-hd.png")
            if args.compare:
                images.append(image)
            for sample in samples(image, points):
                print(frame, *sample, run)
        if args.compare:
            print(frame, compare(*images, points))


if __name__ == "__main__":
    main()
