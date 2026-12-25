#!/bin/sh
# query-fixed-cost A2: one change's identity across builds. Loads CORPUS with BEFORE (speed-floor's driver), then
# idcross.py compares BEFORE against AFTER on clones of the load, its self-test on (one flipped header byte and one
# body byte must be caught). Exit 0 only when every response is equal and the self-test catches both flips.
# Usage: idpair.sh DATA OUT CORPUS QUERIES RUNS BEFORE AFTER
set -eu
here=$(cd "$(dirname "$0")" && pwd)
D=$1; OUT=$2; corpus=$3; QS=$4; RUNS=$5; BEFORE=$6; AFTER=$7
case $corpus in wiki) limit=50000 ;; logs) limit=200000 ;; esac
rm -rf "$OUT"; mkdir -p "$OUT"
shasum -a 256 "$BEFORE" "$AFTER"
python3 "$JOB_REF_SF/harness/closing_floor.py" run --harness "$JOB_REF_CH/harness" --data "$D" --s "$BEFORE" \
	--x "$BEFORE" --out "$OUT/S" --corpus $corpus --limit $limit --arms S --queries "$QS" --port 18997 --rounds 91 --runs 0
set +e
python3 "$here/idcross.py" "$JOB_REF_CH/harness" "$JOB_REF_SF" $corpus "$QS" "$RUNS" "$OUT/S/work/$corpus-S" \
	"$OUT/id.json" "$BEFORE" "$AFTER" --self-test
rc=$?
rm -rf "$OUT/S/work"
exit $rc
