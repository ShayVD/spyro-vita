#!/bin/sh
# The wobble fix (vcache.c) against a base's, every picture of a few walks (#378). Run
# it before a change of vcache.c is merged:
#
#   tools/vcache_check.sh develop [LEVEL-SCALE...]
#
# It builds the working tree and the base (a git ref, or a spyro built as below) for
# this host with VC_CHECK=1, and the working tree again with VC_CHECK=2: the reference,
# whose table has room for every key and every projection (vcache.c). Then it plays each
# walk with the three. Exit 0 passed, 1 a picture is worse than the base's, 2 a build or
# a run failed.
#
# Three measures, each of a picture of 960x544, the first two against the reference's:
#  - pixels: the polygons painted in their order; the pixels whose texture lies 4
#    pixels or more from where the reference has it. Worse: over 100 more than the
#    base's. What a player can see.
#  - polygons: those with a corner (or, without perspective, an edge's middle) 4 pixels
#    or more off, and 4 farther than the base's, whatever hides them: half their boxes
#    on the screen. Worse: over 100 pixels of them. A corner at another point's place
#    is a fault behind a wall too: one step to the side shows it. A draft of #378's fix
#    had such ones (level 51, 750 pixels off) that no pixel showed.
#  - edges: two polygons that share an edge (the same two pixel keys) and draw one of
#    its ends 1 pixel or more apart, where the base's meet. Worse: one such edge that is
#    whole in the reference. The two above judge every polygon alone, so they pass a
#    picture where one moved to its right place and its neighbour didn't: #378's rule had
#    57 of them in level 51 at 4x, #383's a torn glow in 43. Hidden edges count as well.
#    An edge whose ends meet but whose texture slides along it (another perspective) by a
#    pixel is counted apart and fails nothing. So are the shared ones: two different points
#    can lie on one pixel, and of two polygons with the same two keys only those with the same
#    depths at both ends have an edge in common (#386: none of #383's 354 newly torn ones was).
# 4 pixels are about two of the game's own (512x240): less is the wobble the fix leaves
# anyway and hard to see. 100 pixels are a 10x10 spot, 1/5000 of the picture: a few far
# polygons' worth, too small to find in a moving picture.
#
# The reference stops (abort, "the reference has no room") where it would drop a
# projection or put one in the overflow itself: then it is none. Not seen here: colours,
# holes a transparent texel makes, polygons the wobble fix isn't asked for.
#
# Every run names grid_corner (#386) and sky_cut (#381) itself, both 1, as players get them since
# #401: a base whose default was still 0 is compared alike. BASE_ENV, NEW_ENV and STRICT_ENV can
# say something else.
#
# A second reference beside it (#386): STRICT_ENV="VC_GRID_CORNER=0" plays each walk a fourth
# time, the reference's build with those settings, for a change that finds a point the reference
# has at another place (a corner the grid moved lies on a model's pixel: with 0 the reference
# takes the model's point). Then a picture fails when it is worse against both (by pixels, by
# polygons, or by an edge that is shared), and LEVEL-SCALE-judge.txt lists each polygon that moved
# 4 pixels or more farther from one of them, for something that knows the right place.
#
# The walks: a level's number and the draw distance (4 also runs the 60 Hz logic with
# the whole level drawn). Default 51-4 (the table full, keys with no entry), 62-2 and
# 52-2 (the overflow, the log full): the three where #378's first version bent corners
# that its unit tests passed. All 35 levels: tools/vcache_check.sh develop all.
# A 4x walk has few in-between pictures: with 30 Hz logic the game draws at most 2x
# whatever --draw-distance asks (lod.c scale_top), so 2x is where the presenter's own
# table is fullest.
#
# Every call makes a new folder (its path is printed first and last) and this script
# removes nothing, there or elsewhere: clear old ones by hand (three builds take 400 MB,
# a walk under 1 MB). In it, LEVEL-SCALE.txt lists the pictures that differ, and those
# as wrong as the base's.
#
# Environment: OUT (build/vcache-check: where the new folder is made), DISC
# (disc/files), NEW_BIN and STRICT_BIN (instead of building the working tree), HOST_ARGS (cmake's for
# this host; on a Mac set here, docs/host-build.md has the others'), BASE_ENV and
# NEW_ENV (VC_CHECK_MUTANT=44: does it still catch one? 48: by the edges alone), STRICT_ENV (above). A base older than this check
# has no VC_CHECK: give it as a spyro with it put in.
set -u
cd "$(dirname "$0")/.." || exit 2
[ $# -ge 1 ] || { sed -n '2,10p' "$0"; exit 2; }
root=$PWD
base=$1
shift
[ $# -gt 0 ] || set -- 51-4 62-2 52-2
if [ "$1" = all ]; then
  set --
  for scale in 4 2; do
    for level in 10 11 12 13 14 15 20 21 22 23 24 25 30 31 32 33 34 35 40 41 42 43 44 45 50 51 52 53 54 55 60 61 62 63 64; do
      set -- "$@" "$level-$scale"
    done
  done
fi
mkdir -p "${OUT:-build/vcache-check}" || exit 2
out=$(mktemp -d "${OUT:-$root/build/vcache-check}/run-XXXXXX") && [ -d "$out" ] ||
  { echo "vcache_check: no new folder"; exit 2; }
out=$(cd "$out" && pwd) || exit 2
echo "vcache_check: in $out"
if [ -z "${HOST_ARGS:-}" ] && [ "$(uname)" = Darwin ]; then
  HOST_ARGS="-DSPYRO_HOST=macos -DCMAKE_TOOLCHAIN_FILE=cmake/macos.toolchain.cmake -DPython3_EXECUTABLE=/usr/bin/python3"
fi

parts="src cmake CMakeLists.txt tests patches tools docs assets licenses"
build() { # NAME SOURCE VC_CHECK
  grep -q "VC_CHECK_OUT" "$2/src/platform/common/vcache.c" ||
    { echo "vcache_check: the $1's vcache.c is older than this check (see the top of $0)"; exit 2; }
  # shellcheck disable=SC2086
  { cmake -S "$2" -B "$out/$1" -G Ninja ${HOST_ARGS:-} "-DCMAKE_C_FLAGS=-DVC_CHECK=$3" &&
    cmake --build "$out/$1" --target spyro -j4; } > "$out/$1.log" 2>&1 ||
    { echo "vcache_check: the $1's build failed ($out/$1.log)"; exit 2; }
}
if [ -f "$base" ] && [ -x "$base" ]; then
  base_bin=$(cd "$(dirname "$base")" && pwd)/$(basename "$base")
else
  mkdir "$out/base-src" || exit 2
  # shellcheck disable=SC2086
  git archive "$base" $parts | tar x -C "$out/base-src" || exit 2
  ln -s "$root/disc" "$root/third_party" "$out/base-src/" || exit 2
  build base "$out/base-src" 1
  base_bin=$out/base/src/platform/linux32/spyro
fi
if [ -n "${NEW_BIN:-}" ] && [ -n "${STRICT_BIN:-}" ]; then
  new_bin=$(cd "$(dirname "$NEW_BIN")" && pwd)/$(basename "$NEW_BIN")
  strict_bin=$(cd "$(dirname "$STRICT_BIN")" && pwd)/$(basename "$STRICT_BIN")
else
  mkdir "$out/new-src" || exit 2
  # shellcheck disable=SC2086
  tar c $parts | tar x -C "$out/new-src" || exit 2
  ln -s "$root/disc" "$root/third_party" "$out/new-src/" || exit 2
  build new "$out/new-src" 1
  build strict "$out/new-src" 2
  new_bin=$out/new/src/platform/linux32/spyro strict_bin=$out/strict/src/platform/linux32/spyro
fi
cc -O2 -o "$out/vcache_check" tools/vcache_check.c -lm || exit 2

run() { # DIR NAME BINARY VAR=VALUE...
  dir=$1 name=$2 bin=$3
  shift 3
  # shellcheck disable=SC2086
  env VC_GRID_CORNER=1 VC_SKY_CUT=1 "$@" VC_CHECK_OUT="$dir/$name" "$bin" --disc "${DISC:-disc/files}" --pad tools/oracle/pads/newgame_host.txt \
    --save "$dir/$name-save" --shot-dir "$dir" --log "$dir/$name.log" --native-draw --vcache --widescreen --interp \
    --draw-distance "$scale" $more --tour "$level" --tour-stay 60 --pad-after "$dir/pad.txt" --frames 9800 \
    > "$dir/$name.txt" 2>&1
  echo $? > "$dir/$name.exit"
  # a run that stopped before it drew: its pipes are held open until both comparers
  # have opened theirs (else one waits for a writer for ever), then end
  ( exec 8<> "$dir/$name.0" 9<> "$dir/$name.1"
    until grep -q opened "$dir/sum.0" && grep -q opened "$dir/sum.1"; do sleep 1; done ) 2> /dev/null
}
fail=0
for t in "$@"; do
  level=${t%-*} scale=${t#*-} dir=$out/$t
  more=
  [ "$scale" = 4 ] && more="--tick60 --lod-budget 1000000"
  mkdir "$dir" || exit 2
  sed "s/LEVEL/$level/" tools/oracle/pads/walk_level.txt > "$dir/pad.txt"
  mkfifo "$dir/base.0" "$dir/base.1" "$dir/new.0" "$dir/new.1" "$dir/strict.0" "$dir/strict.1" || exit 2
  # shellcheck disable=SC2086
  run "$dir" base "$base_bin" VC_CHECK_RUN=1 ${BASE_ENV:-} &
  # shellcheck disable=SC2086
  run "$dir" new "$new_bin" VC_CHECK_RUN=1 ${NEW_ENV:-} &
  run "$dir" strict "$strict_bin" VC_CHECK_RUN=1 &
  runs="base new strict"
  if [ -n "${STRICT_ENV:-}" ]; then
    mkfifo "$dir/second.0" "$dir/second.1" || exit 2
    # shellcheck disable=SC2086
    run "$dir" second "$strict_bin" VC_CHECK_RUN=1 $STRICT_ENV &
    runs="$runs second"
  fi
  for k in 0 1; do
    { set --
      [ -n "${STRICT_ENV:-}" ] && set -- "$dir/second.$k" "$dir/judge.$k"
      "$out/vcache_check" "$dir/base.$k" "$dir/new.$k" "$dir/strict.$k" "$level" "$dir/list.$k" "$@" > "$dir/sum.$k"
      echo $? > "$dir/exit.$k"; } &
  done
  wait
  { sed 's/^/logic /' "$dir/list.0"; sed 's/^/in-between /' "$dir/list.1"; } > "$out/$t.txt"
  [ -z "${STRICT_ENV:-}" ] ||
    { sed 's/^/logic /' "$dir/judge.0"; sed 's/^/in-between /' "$dir/judge.1"; } > "$out/$t-judge.txt"
  for k in 0 1; do
    e=$(cat "$dir/exit.$k")
    echo "$t $([ $k = 0 ] && echo logic || echo in-between): $(tail -1 "$dir/sum.$k")"
    if [ "$e" = 1 ]; then
      [ $fail = 0 ] && fail=1
    elif [ "$e" != 0 ]; then
      fail=2
    fi
  done
  # (with a second reference, worse against one alone fails nothing)
  grep "$([ -n "${STRICT_ENV:-}" ] && echo FAILS || echo WORSE)" "$out/$t.txt" | head -5
  for r in $runs; do
    if [ "$(cat "$dir/$r.exit")" != 0 ]; then
      echo "$t: the $r run failed ($dir/$r.txt) $(grep -a "vcache_check:" "$dir/$r.txt" | head -1)"
      fail=2
    fi
  done
done
[ $fail = 0 ] && echo "vcache_check: passed ($out)" || echo "vcache_check: FAILED ($out)"
exit $fail
