#!/bin/sh
# Founds a cluster with three builds and prints the CA's and node 1's fields:
#   master: $JOB_REF_MASTER as it is;
#   pin:    master's code with this checkout's pins (the pins' own effect);
#   head:   this checkout (consensus's founding API).
# Passes when head equals pin, and master differs from head in one field: the leaf's notBefore
# backdate, 5 min -> 60 min (consensus af5b530, joiners' too).
set -eu
here=$(pwd)
probe="$here/.scratch/consensus-founding-adopt"
out="$here/build-probe-out"
rm -rf "$out" "$here/build-probe-pin-src"
mkdir -p "$out" "$here/build-probe-pin-src"
git -C "$JOB_REF_MASTER" archive HEAD | tar -x -C "$here/build-probe-pin-src"
# Master's code with head's pins: head's CMakeLists.txt, which differs from master's in its pins alone.
diff "$JOB_REF_MASTER/CMakeLists.txt" "$here/CMakeLists.txt" || true
cp "$here/CMakeLists.txt" "$here/build-probe-pin-src/CMakeLists.txt"
for side in master pin head; do
	case $side in
	master) src="$JOB_REF_MASTER" deps="$JOB_REF_MASTER/.deps" commit=$(git -C "$JOB_REF_MASTER" rev-parse HEAD) ;;
	pin) src="$here/build-probe-pin-src" deps="$here/.deps" commit="$commit+pin" ;;
	head) src="$here" deps="$here/.deps" commit=$(git -C "$here" rev-parse HEAD) ;;
	esac
	cmake -G Ninja -S "$src" -B "$here/build-probe-$side" -DFETCHCONTENT_BASE_DIR="$deps" -DCMAKE_BUILD_TYPE=RelWithDebInfo \
		-DLTO=OFF -DCMAKE_PROJECT_xapiand_INCLUDE="$probe/probe.cmake" >"$out/$side.configure.log" 2>&1 || { tail -40 "$out/$side.configure.log"; exit 1; }
	cmake --build "$here/build-probe-$side" -j4 --target founding_probe >"$out/$side.build.log" 2>&1 || { tail -60 "$out/$side.build.log"; exit 1; }
	"$here/build-probe-$side/bin/founding_probe" "$out/$side.state" >"$out/$side.txt"
	echo "== $side: $commit, $(grep '^FetchContent_Declare(consensus ' "$src/CMakeLists.txt" | sed 's/.*GIT_TAG \([0-9a-f]*\).*/consensus \1/')"
	cat "$out/$side.txt"
done
echo "== diff pin head (master's founding code against consensus's, at one pin)"
diff "$out/pin.txt" "$out/head.txt" && echo "EQUAL" || { echo "NOT EQUAL"; exit 1; }
echo "== diff master pin (the pin's own effect)"
diff "$out/master.txt" "$out/pin.txt" || true
echo "== diff master head"
diff "$out/master.txt" "$out/head.txt" >"$out/master-head.diff" || true
cat "$out/master-head.diff"
grep -v '^node notBefore:' "$out/master.txt" >"$out/master.rest"
grep -v '^node notBefore:' "$out/head.txt" >"$out/head.rest"
diff "$out/master.rest" "$out/head.rest" >/dev/null || { echo "NOT EQUAL: master and head differ beyond the leaf's notBefore"; exit 1; }
grep -qx 'node notBefore: start -5 min' "$out/master.txt" || { echo "NOT EQUAL: master's leaf backdate is not 5 min"; exit 1; }
grep -qx 'node notBefore: start -60 min' "$out/head.txt" || { echo "NOT EQUAL: head's leaf backdate is not 60 min"; exit 1; }
echo "EQUAL but the leaf's notBefore backdate: 300 s -> 3600 s (consensus af5b530)"
