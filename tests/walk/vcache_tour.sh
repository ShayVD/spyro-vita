#!/bin/sh
# #394. From the repo root, tools/tc sh tests/walk/vcache_tour.sh NEW_DIRECTORY
# Needs the Linux32 arena build and extracted disc. Keep each run's files
# so a nonzero result can be investigated. --verify rechecks existing runs.
set -eu
run=1
if [ "${1:-}" = --verify ]; then
  run=0
  shift
fi
root=${1:?supply an output directory}
if [ "$run" = 1 ]; then
  mkdir "$root"
fi
for grid in 1 0; do
  for mode in walk nd; do
    d="$root/$mode$grid"
    echo "checking $d"
    if [ "$run" = 1 ]; then
      mkdir -p "$d/save"
      case "$mode" in
        walk) set -- --native-draw --interp --walk-check ;;
        nd) set -- --native-draw-check ;;
      esac
      rc=0
      VC_GRID_CORNER=$grid VC_HANDOVER=0 timeout 1350 qemu-i386 build/linux32/src/platform/linux32/spyro \
        --disc disc/files --vcache --widescreen --save "$d/save" --shot-dir "$d" \
        --log "$d/spyro.log" --trace "$d/trace.txt" "$@" --draw-distance 2 \
        --pad tools/oracle/pads/newgame_host.txt --tour 43,44 --tour-stay 420 \
        --frames 8500 > "$d/out.txt" 2>&1 || rc=$?
      echo "$rc" > "$d/exit"
    fi
    log="$d/spyro.log"
    test "$(cat "$d/exit")" = 0
    grep -q "wobble fix: grid_corner=$grid " "$log"
    awk '$2 == 0 && $3 == 43 {a=1} $2 == 0 && $3 == 44 {b=1} END {exit !(a && b)}' "$d/trace.txt"
    if [ "$grid" = 1 ]; then
      grep -Eq 'vcache grid corners: .* [1-9][0-9]* drawn at their own' "$log"
    fi
    case "$mode" in
      walk) grep -Eq 'walk check: [1-9][0-9]* packets through both walks \([1-9][0-9]* markers, .*, 0 differ;' "$log" ;;
      nd)
        grep -Eq 'native draw check: func_800258F0 [1-9][0-9]* calls, 0 differ,' "$log"
        if grep -E 'native draw check: .* [1-9][0-9]* not compared' "$log"; then
          exit 1
        fi ;;
    esac
    if grep -E '(native draw|walk) check: .* [1-9][0-9]* differ' "$log"; then
      exit 1
    fi
    if [ "$grid" = 0 ]; then
      cmp "$d/trace.txt" "$root/${mode}1/trace.txt"
      diff -r "$d/save" "$root/${mode}1/save"
    fi
  done
done
