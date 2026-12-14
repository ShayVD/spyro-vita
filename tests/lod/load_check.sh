#!/bin/sh
# The load rule (D283, src/game/lod.c level_loading): route B at
# --draw-distance 4, and every draw made while a level loads in a level's
# gamestate (the balloon ride to Magic Crafters) at 1x. The lod lines count
# them ("loading N draws, M beyond 1x"): at least one such draw, none beyond.
# usage: load_check.sh SPYRO REPO OUT [extra spyro args...]
set -u
spyro=$1 repo=$2 out=$3
shift 3
rm -rf "$out" && mkdir -p "$out/save" || exit 1
cd "$repo" || exit 1
# a blank card of its own (route B's pad is written for a new game), and the
# tour's pictures in OUT, not the repo
"$spyro" --disc disc/files --frames 11100 --pad tools/oracle/pads/newgame_host.txt --tour levels,21 \
  --tour-stay 300 --pad-after tools/oracle/pads/route_vortex_balloon.txt --save "$out/save" \
  --shot-dir "$out" --draw-distance 4 --lod-stats 60 "$@" > "$out/out.txt" 2>&1
rc=$?
if [ $rc -ne 0 ]; then
  tail -5 "$out/out.txt"
  echo "load_check: spyro exited $rc"
  exit 1
fi
sed -n 's/.*; loading \([0-9]*\) draws, \([0-9]*\) beyond 1x.*/\1 \2/p' "$out/out.txt" |
  awk '{ n += $1; far += $2 }
       END {
         if (n == 0) { print "load_check: no draws while a level loaded (route B changed?)"; exit 1 }
         if (far) { printf "load_check: load rule broken: %d of %d draws while a level loaded beyond 1x\n", far, n; exit 1 }
         printf "load_check: %d draws while a level loaded, all at 1x\n", n
       }'
