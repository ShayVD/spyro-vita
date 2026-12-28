#!/bin/sh
# The PC app's config.txt and grid_corner / sky_cut (#401): no line, a line with 1 and a line
# with 0 each do what they should, and none of them ends in "unknown or bad line".
#
#   tests/vcache/pc_rules_check.sh APP [DISC]
#
# APP is the program (build/pc-macos/Spyro.app/Contents/MacOS/Spyro, build/pc/spyro), DISC the
# disc's folder (disc/image). Not a ctest: it needs the disc and a display. Each case starts the
# app for 30 vblanks with a user folder of its own (ENC_PC_ROOT), never the player's, and reads
# its log. Exit 0 when every case is right.
set -u
[ $# -ge 1 ] || { sed -n '2,11p' "$0"; exit 2; }
app=$1 disc=${2:-disc/image} bad=0 n=0
[ -x "$app" ] || { echo "pc_rules_check: no program at $app"; exit 2; }
top=$(mktemp -d "${TMPDIR:-/tmp}/pc-rules-XXXXXX") && [ -d "$top" ] || exit 2
echo "pc_rules_check: logs in $top"

ran() { # NAME CONFIG [VAR=VALUE...] [--key value...]
  name=$1 n=$((n + 1)) root=$top/$n
  mkdir "$root" || exit 2
  printf '%b' "$2" > "$root/config.txt"
  shift 2
  vars=
  while [ $# -gt 0 ]; do
    case $1 in VC_*=*) vars="$vars $1"; shift ;; *) break ;; esac
  done
  # shellcheck disable=SC2086
  env -u VC_GRID_CORNER -u VC_SKY_CUT ENC_PC_ROOT="$root" SDL_AUDIO_DRIVER=dummy SDL_MAC_BACKGROUND_APP=1 $vars "$app" --disc "$disc" --virtual 1 --frames 30 \
    "$@" > "$root/out.txt" 2>&1
  code=$?
  log=$root/spyro.log
}
want() { # GRID SKY: what the log's line says
  got=$(sed -n 's/.*wobble fix: grid_corner=\([01]\).*sky_cut=\([01]\).*/\1 \2/p' "$log" 2> /dev/null)
  if [ "$code" != 0 ] || [ "$got" != "$1 $2" ] || grep -q "unknown or bad line" "$log"; then
    echo "FAILED  $name: exit $code, grid_corner and sky_cut '$got', not '$1 $2' ($log)"
    grep "unknown or bad line" "$log" 2> /dev/null
    bad=1
  else
    echo "ok      $name: grid_corner=$1 sky_cut=$2"
  fi
}
ran "no line" ''; want 1 1
ran "both 1" 'grid_corner=1\nsky_cut=1\n'; want 1 1
ran "both 0" 'grid_corner=0\nsky_cut=0\n'; want 0 0
ran "grid_corner=0 alone" 'grid_corner=0\n'; want 0 1
ran "sky_cut=0 alone" 'sky_cut=0\n'; want 1 0
ran "0 in config.txt, 1 on the command line" 'grid_corner=0\nsky_cut=0\n' --grid_corner 1 --sky_cut 1; want 1 1
ran "0 on the command line" '' --grid_corner 0 --sky_cut 0; want 0 0
ran "0 in the environment" '' VC_GRID_CORNER=0 VC_SKY_CUT=0; want 0 0
# the check itself: a key nobody knows must be seen
ran "an unknown key" 'grid_cornr=0\n'
if grep -q "unknown or bad line grid_cornr=0" "$log"; then echo "ok      $name: reported"; else
  echo "FAILED  $name: not reported ($log)"; bad=1; fi
[ $bad = 0 ] && echo "pc_rules_check: passed" || echo "pc_rules_check: FAILED"
exit $bad
