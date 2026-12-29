#!/bin/sh
# `probe.sh build` builds founding_probe at this checkout (head) and at $JOB_REF_MASTER; `probe.sh run`
# founds a cluster with each and prints the CA's and node 1's fields. It passes when they differ in one
# field: the leaf's notBefore backdate, 5 min -> 60 min (consensus af5b530, joiners' too).
set -eu
here=$(pwd)
probe="$here/.scratch/consensus-founding-adopt"
out="$here/build-probe-out"
mode=${1:-}
case $mode in build | run) ;; *) echo "usage: probe.sh build|run" >&2; exit 2 ;; esac
[ "$mode" = build ] && rm -rf "$out"
mkdir -p "$out"
for side in master head; do
	case $side in
	master) src="$JOB_REF_MASTER" ;;
	head) src="$here" ;;
	esac
	bin="$here/build-probe-$side/bin/founding_probe"
	if [ "$mode" = build ]; then
		cmake -G Ninja -S "$src" -B "$here/build-probe-$side" -DFETCHCONTENT_BASE_DIR="$src/.deps" -DCMAKE_BUILD_TYPE=RelWithDebInfo \
			-DLTO=OFF -DCMAKE_PROJECT_xapiand_INCLUDE="$probe/probe.cmake" >"$out/$side.configure.log" 2>&1 || { tail -40 "$out/$side.configure.log"; exit 1; }
		cmake --build "$here/build-probe-$side" -j4 --target founding_probe >"$out/$side.build.log" 2>&1 || { tail -60 "$out/$side.build.log"; exit 1; }
		continue
	fi
	"$bin" "$out/$side.state" >"$out/$side.txt"
	echo "== $side: $(git -C "$src" rev-parse HEAD)"
	grep -E '^(		)?FetchContent_Declare\((consensus|journal|completion|faultlab) ' "$src/CMakeLists.txt" | sed 's/^[[:space:]]*FetchContent_Declare(\([a-z]*\) .*GIT_TAG \([0-9a-f]*\).*/\1 \2/'
	cat "$out/$side.txt"
done
[ "$mode" = build ] && exit 0
echo "== diff master head"
diff "$out/master.txt" "$out/head.txt" || true
grep -v '^node notBefore:' "$out/master.txt" >"$out/master.rest"
grep -v '^node notBefore:' "$out/head.txt" >"$out/head.rest"
diff "$out/master.rest" "$out/head.rest" >/dev/null || { echo "NOT EQUAL: master and head differ beyond the leaf's notBefore"; exit 1; }
grep -qx 'node notBefore: start -5 min' "$out/master.txt" || { echo "NOT EQUAL: master's leaf backdate is not 5 min"; exit 1; }
grep -qx 'node notBefore: start -60 min' "$out/head.txt" || { echo "NOT EQUAL: head's leaf backdate is not 60 min"; exit 1; }
echo "EQUAL but the leaf's notBefore backdate: 300 s -> 3600 s (consensus af5b530)"
