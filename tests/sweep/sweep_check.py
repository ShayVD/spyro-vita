#!/usr/bin/env python3
"""One row of the transition sweep's settings matrix (tests/sweep, D285).

    sweep_check.py SPYRO REPO OUT ROW [extra spyro args...]
    sweep_check.py --report OUT/out.txt ROW     # check a finished run again

Owner rows use --sweep-fast with GPU terrain. Set SPYRO_SWEEP_FULL=1 for all pixels.
Runs the sweep from a new game with the row's settings, its output in
OUT/out.txt, and checks:
  - spyro exits 0 (a signal or any other code is a crash; 3 is a step that
    didn't go through, 4 a stray store into PS1 kernel RAM: their lines say
    which);
  - "sweep: done" with every step ok;
  - the D283 load rule: every draw made while a level loads in a level's
    gamestate is at 1x. The --lod-stats lines ("; loading N draws, M beyond
    1x", one per 60 vblanks, as tests/lod counts them) are put down to the
    sweep step running then. Rows with a longer draw distance must have such
    draws at all.
Prints one table line per kind of step, and exits 0, 1 (failed) or 77
(skipped: the sweep runs only with SPYRO_SWEEP=1, so a plain ctest stays
quick).
"""
import os
import re
import shutil
import subprocess
import sys

OWNER = ["--tick60", "--interp", "--widescreen", "--draw-distance", "4", "--native-draw",
         "--vcache", "--free-camera", "--cam-invert-x", "--cam-invert-y", "--cam-speed", "150",
         "--no-cam-recentre"]
# and the Vita's defaults since #404: the near ground from the GPU's own buffers
# and the models' corners handed over (terrain_gpu=1, handover=4). One that is
# set already stays: SPYRO_TERRAIN_GPU=0 VC_HANDOVER=0 is the row as it was
OWNER_ENV = {"SPYRO_TERRAIN_GPU": "1", "VC_HANDOVER": "4"}
ROWS = {
    "us_1x": ("disc/files", "tools/oracle/pads/newgame_host.txt", []),
    # Manual regression for #364, without the owner's camera and renderer options.
    "us_wide_4x": ("disc/files", "tools/oracle/pads/newgame_host.txt",
                   ["--tick60", "--interp", "--widescreen", "--draw-distance", "4"]),
    "us_owner": ("disc/files", "tools/oracle/pads/newgame_host.txt", OWNER),
    "pal_1x": ("disc/files-pal", "tools/oracle/pads/newgame_pal60_host_en.txt", ["--region-dev"]),
    "pal_owner": ("disc/files-pal", "tools/oracle/pads/newgame_pal60_host_en.txt",
                  ["--region-dev"] + OWNER),
    "mutant": ("disc/files", "tools/oracle/pads/newgame_host.txt", OWNER + ["--lod-no-load-rule"]),
}


def report(path, row, rc, env=None):
    text = open(path, errors="replace").read()
    fails = []
    if rc is not None and rc != 0:
        fails.append(f"spyro exited {rc}" + (" (a crash)" if rc not in (3, 4) else ""))
    steps = {}  # vblank it began -> "K kind a -> b"
    begins = []
    kinds = {}
    for m in re.finditer(r"\[\s*(\d+)\] .*sweep: step (\d+)/\d+ (\S+) (\d+) -> (\d+) begins", text):
        v, k, kind, a, b = m.groups()
        begins.append((int(v), f"{k} {kind} {a}->{b}"))
    for m in re.finditer(r"sweep: (ok|FAIL) step (\d+) (\S+) (\d+) -> (\d+)", text):
        res, k, kind, a, b = m.groups()
        kinds.setdefault(kind, [0, 0])[0 if res == "ok" else 1] += 1
    for line in re.findall(r".*sweep: (?:FAIL|STRAY).*", text):
        fails.append(line.split("host ", 1)[-1])
    done = re.search(r"sweep: done, (\d+) steps, (\d+) failed, (\d+) with stray", text)
    if not done:
        fails.append("no 'sweep: done' line (it never finished)")
    loading = far = 0
    far_in = {}
    for m in re.finditer(r"\[\s*(\d+)\] host lod (\d+): .*; loading (\d+) draws, (\d+) beyond 1x", text):
        v, n, f = int(m.group(2)), int(m.group(3)), int(m.group(4))
        loading += n
        far += f
        if f:
            step = "before the sweep"
            for bv, name in begins:
                if bv <= v:
                    step = name
            far_in[step] = far_in.get(step, 0) + f
    print(f"sweep {row}: " + ", ".join(f"{k} {ok} ok" + (f" {bad} failed" if bad else "")
                                       for k, (ok, bad) in sorted(kinds.items())))
    print(f"sweep {row}: {loading} draws while a level loaded, {far} beyond 1x")
    if far:
        fails.append("load rule broken in: " + "; ".join(f"step {s} ({n} draws)" for s, n in far_in.items()))
    elif "--draw-distance" in " ".join(ROWS.get(row, ("", "", []))[2]) and loading == 0:
        fails.append("no draws while a level loaded (the lod lines changed?)")
    if env:  # each setting did what its name says (#404)
        terrain = re.findall(r"terrain1: .*?a list: HP (\d+) LP (\d+) sectors", text)
        handed = re.findall(r"vcache handover: (\d+) draws handed over", text)
        print(f"sweep {row}: terrain_gpu={env['SPYRO_TERRAIN_GPU']}, handover={env['VC_HANDOVER']}: "
              f"{len(terrain)} reports of the GPU's terrain, {sum(map(int, handed))} draws handed over")
        if env["SPYRO_TERRAIN_GPU"] == "1" and not terrain:
            fails.append("the GPU's terrain was never on")
        if env["VC_HANDOVER"] != "0" and not sum(map(int, handed)):
            fails.append("no draw was handed over")
    for f in fails:
        print(f"sweep {row}: {f}")
    print(f"sweep {row}: {'FAILED' if fails else 'passed'}")
    return 1 if fails else 0


def main():
    if sys.argv[1] == "--report":
        return report(sys.argv[2], sys.argv[3], None)
    spyro, repo, out, row = sys.argv[1:5]
    extra = sys.argv[5:]
    if os.environ.get("SPYRO_SWEEP") != "1":
        print("sweep: skipped (set SPYRO_SWEEP=1 to run it; tests/sweep/CMakeLists.txt)")
        return 77
    disc, pad, flags = ROWS[row]
    # an empty save folder: a run before this one left its cards there, in
    # folders of their own (#369)
    shutil.rmtree(f"{out}/save", ignore_errors=True)
    os.makedirs(f"{out}/save", exist_ok=True)
    left = os.listdir(f"{out}/save")
    if left:
        print(f"sweep {row}: can't clear {out}/save: {', '.join(left)}")
        return 1
    if not os.access(spyro, os.X_OK):  # D136's lost execute bit (tools/tc)
        os.chmod(spyro, 0o755)
    # a blank card of its own (the pad is written for a new game), the
    # pictures in OUT; --frames only as a backstop: the sweep exits by itself
    cmd = [spyro, "--disc", disc, "--frames", "200000", "--pad", pad, "--sweep",
           "--save", f"{out}/save", "--shot-dir", out, "--lod-stats", "60"] + flags + extra
    owner = OWNER_ENV if "--native-draw" in flags else {}
    env = {**owner, **os.environ}
    # Only the standard owner tests request this. Extra arguments can
    # schedule arbitrary screenshots or other VRAM observations.
    fast = owner and not extra and env["SPYRO_TERRAIN_GPU"] == "1" and env.get("SPYRO_SWEEP_FULL") != "1"
    if fast:
        cmd[cmd.index("--sweep")] = "--sweep-fast"
    with open(f"{out}/cmd.txt", "w") as f:
        f.write(" ".join([f"{k}={env[k]}" for k in owner] + cmd) + "\n")
    with open(f"{out}/out.txt", "w") as f:
        rc = subprocess.call(cmd, cwd=repo, stdout=f, stderr=subprocess.STDOUT, env=env)
    if fast and rc == 3:
        # A failed step can take a picture at any time. Recreate it from
        # a blank card with every frame rendered. Keep the original failure.
        print(f"sweep {row}: replaying with full terrain in {out}/full")
        replay = subprocess.call([sys.executable, sys.argv[0], spyro, repo, f"{out}/full", row],
                                 env={**env, "SPYRO_SWEEP_FULL": "1"})
        if replay == 0:
            print(f"sweep {row}: failure did not reproduce with full terrain")
    if rc < 0:
        print(f"sweep {row}: spyro killed by signal {-rc}")
    return report(f"{out}/out.txt", row, rc, {k: env[k] for k in owner})


if __name__ == "__main__":
    sys.exit(main())
