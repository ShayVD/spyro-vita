# drawpath: which vitaGL draw calls draw the right triangles

A small Vita program (#367) that draws the same known triangles through `glDrawArrays`, `glMultiDrawArrays` and
`glDrawElements`, and counts the wrong ones. No game data. What it found is in `docs/terrain-gpu.md` 5b; the case
lines are explained at the top of `main.c`, and `cases.txt` has the set used.

Build (a project of its own; the port's build doesn't include it):

    cmake -S tools/vita/drawpath -B build/drawpath -G Ninja \
      -DCMAKE_TOOLCHAIN_FILE=/usr/local/vitasdk/share/vita.toolchain.cmake
    cmake --build build/drawpath

Vita3K on macOS (about a minute). It reads zeros back from the GPU, so every case is `NONE` in the log and `check.py`
judges the window grabs. Set `show-compile-shaders: false` in the config `V3K_CONFIG` names, or its overlay covers
cells.

    c=(); while IFS= read -r l; do case $l in case=*) c+=("$l") ;; esac; done < tools/vita/drawpath/cases.txt
    CAPTURE=1 HW_GAME=tools/vita/drawpath/hw.game third_party/encore/targets/vita/tools/v3k_run.sh OUT 240 "${c[@]}"
    /usr/bin/python3 tools/vita/drawpath/check.py OUT     # needs numpy

A real Vita (only with the owner's yes) reads its pictures back itself: `hw_run.sh` in place of `v3k_run.sh`, without
`CAPTURE=1`, and the log says `PASS` or `FAIL` a case, with the time a frame.
