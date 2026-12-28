#!/usr/bin/env bash
# A release's tag must be the program's own version (issue #406): v1.3.0 is
# SPYRO_APP_VER "01.30" in cmake/version.cmake, which the VPK, the PS4 fpkg and
# the macOS app are built with. A tag without the bump would publish the last
# version again under a new name.
#   tools/ci/check_tag.sh TAG [cmake/version.cmake]
# Exit 0 when they agree, 1 when not.
set -euo pipefail
tag=${1:-}
file=${2:-$(cd "$(dirname "$0")/../.." && pwd)/cmake/version.cmake}
[ -n "$tag" ] || { echo "check_tag: no tag: push a v* tag or give one" >&2; exit 1; }
ver=$(sed -n 's/^set(SPYRO_APP_VER "\([0-9][0-9]\.[0-9][0-9]\)")$/\1/p' "$file")
[ -n "$ver" ] || { echo "check_tag: no SPYRO_APP_VER \"NN.NN\" in $file" >&2; exit 1; }
want=$(printf '%s\n' "$ver" | sed 's/^0\{0,1\}\([0-9]*\)\.\([0-9]\)\([0-9]\)$/v\1.\2.\3/')
if [ "$tag" != "$want" ]; then
  echo "check_tag: the tag is $tag, but SPYRO_APP_VER is \"$ver\" ($want): change $file first, or the tag" >&2
  exit 1
fi
echo "check_tag: $tag is SPYRO_APP_VER \"$ver\""
