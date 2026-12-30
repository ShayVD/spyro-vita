#!/bin/sh
# The fog rule (#334, src/game/lod.c fog_scan): a new game, the tour to Misty
# Bog (42, a fog level), at 16:9 and --draw-distance 2 with
# --lod-guards-only (every other draw at 2x), and every draw there at 1x. The
# lod lines count them ("fog level (P% pulled) N draws, M beyond 1x"): at
# least one such draw, none beyond, and only Misty Bog's (the Artisans draws
# before it stay at 2x: "draws at x2.00").
# usage: fog_check.sh SPYRO REPO OUT [extra spyro args...]
set -u
spyro=$1 repo=$2 out=$3
shift 3
rm -rf "$out" && mkdir -p "$out/save" || exit 1
cd "$repo" || exit 1
"$spyro" --disc disc/files --frames 9900 --pad tools/oracle/pads/newgame_host.txt --tour 42 \
  --tour-stay 300 --save "$out/save" --shot-dir "$out" --widescreen --draw-distance 2 \
  --lod-guards-only --lod-stats 60 "$@" > "$out/out.txt" 2>&1
rc=$?
if [ $rc -ne 0 ]; then
  tail -5 "$out/out.txt"
  echo "fog_check: spyro exited $rc"
  exit 1
fi
grep -q 'leaving level 10 for 42' "$out/out.txt" || { echo "fog_check: the tour never left for Misty Bog"; exit 1; }
sed -n 's/.*; fog level ([0-9]*% pulled) \([0-9]*\) draws, \([0-9]*\) beyond 1x.*/\1 \2/p' "$out/out.txt" |
  awk '{ n += $1; far += $2 }
       END {
         if (n == 0) { print "fog_check: no draws in a fog level (Misty Bog not found as one?)"; exit 1 }
         if (far) { printf "fog_check: fog rule broken: %d of %d draws in a fog level beyond 1x\n", far, n; exit 1 }
         printf "fog_check: %d draws in a fog level, all at 1x\n", n
       }' || exit 1
# Artisans, before the warp, is no fog level: its lines take no fog count
# and draw at 2x
if ! grep 'lod ' "$out/out.txt" | grep -v 'fog level' | grep -q 'draws at x2.00'; then
  echo "fog_check: no line outside the fog level drew at 2x"
  exit 1
fi
