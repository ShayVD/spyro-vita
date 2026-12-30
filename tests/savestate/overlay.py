"""Load a Stone Hill state before level entry and from Artisans (#408)."""
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile


def run(root, name, *args):
    folder = root / name
    folder.mkdir()
    if name != "ref":
        shutil.copyfile(root / "ref/state1.bin", folder / "state1.bin")
    trace = folder / "trace.tsv"
    subprocess.run([sys.argv[1], "--disc", "disc/files", "--frames", "10300",
                    "--tick60", "--pad", "tools/oracle/pads/newgame_host.txt",
                    "--save", folder, "--shot-dir", folder, "--trace", trace, *args],
                   check=True, timeout=180)
    return trace.read_bytes().splitlines()[1:]


with tempfile.TemporaryDirectory() as tmp:
    root = Path(tmp)
    ref = run(root, "ref", "--tour", "11", "--state", "9700:save:1")
    if len(ref) != 10300 or ref[9700].split()[:3] != [b"9701", b"0", b"11"]:
        sys.exit(f"Expected Stone Hill at save, saw {ref[9700:9701]}")
    for name, when, level in [("fresh", 120, b"0"), ("artisans", 6600, b"10")]:
        rows = run(root, name, "--state", f"{when}:load:1")
        # Save at the next loop top (9701). The first resumed row is 9702.
        before = rows[:-599]
        if not before or before[-1].split()[2] != level or int(before[-1].split()[0]) >= 9701:
            sys.exit(f"{name}: wrong starting point {before[-1:]}")
        if rows[-599:] != ref[9701:]:
            sys.exit(f"{name}: resumed trace differs from saving process")
