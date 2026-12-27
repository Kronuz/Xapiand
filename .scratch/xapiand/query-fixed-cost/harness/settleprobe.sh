#!/bin/sh
# query-fixed-cost r4 probe (H1): does reopening a dirty C-wiki load, idle SECS, then a graceful stop, end clean?
# One load with BINARY, loadstate; then for each SECS, settle.py on the same dir and loadstate again.
# A SECS of rN reads wiki once first (opens it), then idles N s.
# Usage: settleprobe.sh DATA OUT BINARY SECS...
set -eu
mine=$(cd "$(dirname "$0")" && pwd)
D=$1; OUT=$2; BIN=$3; shift 3
rm -rf "$OUT"; mkdir -p "$OUT"
shasum -a 256 "$BIN"
python3 "$JOB_REF_SF/harness/closing_floor.py" run --harness "$JOB_REF_CH/harness" --data "$D" --s "$BIN" \
	--x "$BIN" --out "$OUT/S" --corpus wiki --limit 50000 --arms S --queries "$D/queries/wiki.kept.jsonl" --port 18997 --rounds 91 --runs 0
data=$OUT/S/work/wiki-S
check() {
	du -sk "$data" | awk -v t="$1" '{printf "%s: size %.1f MB\n", t, $1 / 1024}'
	rc=0; LOADSTATE_DEPS=$(pwd)/.deps sh "$(pwd)/docs/perf/retired-segments-linger/loadstate.sh" "$data" 2>&1 | grep -E "wiki/strata|head names|leftover|never|LEFTOVERS|clean" || true
	LOADSTATE_DEPS=$(pwd)/.deps sh "$(pwd)/docs/perf/retired-segments-linger/loadstate.sh" "$data" >/dev/null 2>&1 || rc=$?
	echo "$1: loadstate exit $rc"
}
check "after the load"
for s in "$@"; do
	idx=-; case $s in r*) idx=wiki; s=${s#r} ;; esac
	python3 "$mine/settle.py" "$JOB_REF_CH/harness" "$JOB_REF_SF" "$(pwd)/harness/latency" "$BIN" "$data" 18997 "$s" "$idx"
	check "after a reopen (read: $idx) idle $s s"
done
rm -rf "$OUT/S/work"
