#!/bin/sh
# retired-segments-linger: the probe build. Xapiand at REF (default 03bea35cf, the binary the states came from) with
# probe-debounce.patch (XAPIAND_PROBE_DEBOUNCE_MS sets every autocommit timing), Release, -G Ninja, into
# OUT/xapiand-SP-debounce-<ref9>. The FetchContent base is seeded by APFS clones of DEPS's *-src trees (a build
# slot's .deps at the same pins), so nothing outside OUT is written. Usage: probe_build.sh OUT DEPS [REF]
set -eu
here=$(cd "$(dirname "$0")" && pwd)
OUT=$1; DEPS=$2; REF=${3:-03bea35cf}
repo=$(git -C "$here" rev-parse --show-toplevel)
src=$OUT/src-$REF
rm -rf "$src.new"; mkdir -p "$src.new" "$OUT/deps"
git -C "$repo" archive "$REF" | tar -x -C "$src.new"
patch -s -d "$src.new" -p1 < "$here/probe-debounce.patch"
mkdir -p "$src"; rsync -rc --delete "$src.new/" "$src/"; rm -rf "$src.new"
for d in "$DEPS"/*-src; do
	[ -e "$OUT/deps/$(basename "$d")" ] || cp -cR "$d" "$OUT/deps/"
done
cmake -G Ninja -S "$src" -B "$OUT/build" -DCMAKE_BUILD_TYPE=Release -DFETCHCONTENT_BASE_DIR="$OUT/deps" >/dev/null
ninja -C "$OUT/build" "-j${PB_J:-4}" xapiand
c=$(git -C "$repo" rev-parse --short=9 "$REF")
cp "$OUT/build/bin/xapiand" "$OUT/xapiand-SP-debounce-$c"
file "$OUT/xapiand-SP-debounce-$c"
"$OUT/xapiand-SP-debounce-$c" --version | head -1
