#!/bin/sh
# retired-segments-linger: the load-state guard. Checks every strata index directory (one holding a manifest-<g>)
# under DIR (a node's data directory, or any directory above one) against its newest manifest log, decoded by strata's own reader:
#   exit 0  clean: every seg-* and manifest-* file is one the head names
#   exit 1  leftovers, listed: a file the head does not name (a merge output no commit named, a scratch file, an
#           older log), or a segment id the log allocated that no commit named (a merge that never committed: its
#           sources are still the head, whether or not its output file is left)
#   exit 2  usage or no strata directory under DIR;  3  a log that does not read
# The reader (manifest_dump.cc) is compiled once per strata checkout against a FetchContent base: LOADSTATE_DEPS
# (a directory of <name>-src trees; default the repository's .deps), cached in LOADSTATE_CACHE
# (default ~/.scratch/loadstate). Usage: loadstate.sh [-v] DIR
set -eu
here=$(cd "$(dirname "$0")" && pwd)
v=
[ "${1:-}" = -v ] && { v=-v; shift; }
[ $# -eq 1 ] && [ -d "$1" ] || { echo "usage: loadstate.sh [-v] DIR" >&2; exit 2; }
deps=${LOADSTATE_DEPS:-$here/../../../.deps}
[ -f "$deps/strata-src/include/strata/core/manifest_log.hh" ] || { echo "loadstate: no strata-src in $deps (set LOADSTATE_DEPS)" >&2; exit 2; }
cache=${LOADSTATE_CACHE:-$HOME/.scratch/loadstate}
key=$(cat "$here/manifest_dump.cc" "$deps/strata-src/include/strata/core/manifest_log.hh" "$deps/strata-src/include/strata/core/files.hh" \
	"$deps/journal-src/include/journal/framing.h" | shasum | cut -c1-12)
tool=$cache/manifest_dump-$key
if [ ! -x "$tool" ]; then
	mkdir -p "$cache"
	inc=
	for d in "$deps"/*-src; do
		inc="$inc -I$d"
		[ -d "$d/include" ] && inc="$inc -I$d/include"
	done
	# shellcheck disable=SC2086 # one -I per word
	${CXX:-c++} -std=c++20 -O1 $inc -o "$tool.new" "$here/manifest_dump.cc"
	mv "$tool.new" "$tool"
fi
rc=0
n=0
for d in $(find "$1" -type f -name 'manifest-[0-9]*' -exec dirname {} \; | sort -u); do
	n=$((n + 1))
	s=0
	"$tool" $v "$d" || s=$?
	[ $s -gt $rc ] && rc=$s
done
[ $n -gt 0 ] || { echo "loadstate: no strata index directory under $1" >&2; exit 2; }
case $rc in
0) echo "loadstate: clean ($n strata index directories)" ;;
1) echo "loadstate: LEFTOVERS: an uncommitted merge or files no head names (above)" ;;
*) echo "loadstate: a manifest log does not read" ;;
esac
exit $rc
