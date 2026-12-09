#!/usr/bin/env bash
# Runs one unit test case N times in each of P lanes at once (each lane in its own directory), so a race with the
# host's load shows; prints every FAIL line and exits 1 when any run failed: a run fails on any non-zero exit (a
# FAIL line, a crash), named with its exit. From the checkout's root, after a build
# of the target in build-ninja (BUILD_DIR).
#
#   harness/cluster/loaded.sh TARGET CASE N P
set -u
target=${1:?target}; case=${2:?case}; n=${3:?runs per lane}; p=${4:?lanes}
bin=$PWD/${BUILD_DIR:-build-ninja}/bin/xapiand_$target
out=$PWD/.scratch/loaded
rm -rf "$out"
lane() {
	mkdir -p "$out/lane$1" && cd "$out/lane$1" || exit 1
	for ((i = 0; i < n; ++i)); do
		"$bin" "$case" >"run$i.log" 2>&1
		e=$?
		echo "$e" >"run$i.exit"
		[ "$e" -eq 0 ] || { echo "lane$1 run$i failed: exit $e"; grep -h "FAIL\|Assertion" "run$i.log"; }
	done
}
for ((k = 0; k < p; ++k)); do lane "$k" & done
wait
failed=$(cat "$out"/lane*/run*.exit | grep -vc '^0$')
echo "loaded: $target $case, $((n * p)) runs in $p lanes, $failed failed"
rm -rf "$out"
[ "$failed" -eq 0 ]
