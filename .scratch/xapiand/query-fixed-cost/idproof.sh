#!/bin/sh
# query-fixed-cost A2: proves idcross.py. Loads CORPUS for S with speed-floor's driver, then three checks:
#   1. S against a copy of S (two files, one build): passes, and its self-test catches a flipped header and body byte;
#   2. S against SP (another build whose responses do not change: the probe compiled in, its stamps off): passes;
#   3. S against a one-byte mutant of S (mutant.py: `aggregations` -> `aggregationz`): fails.
# Exit 0 only when all three hold. Usage: idproof.sh DATA OUT CORPUS QUERIES RUNS S SP
set -eu
here=$(cd "$(dirname "$0")" && pwd)
D=$1; OUT=$2; corpus=$3; QS=$4; RUNS=$5; S=$6; SP=$7
case $corpus in wiki) limit=50000 ;; logs) limit=200000 ;; esac
rm -rf "$OUT"; mkdir -p "$OUT"
python3 "$JOB_REF_SF/harness/closing_floor.py" run --harness "$JOB_REF_CH/harness" --data "$D" --s "$S" \
	--x "$S" --out "$OUT/S" --corpus $corpus --limit $limit --arms S --queries "$QS" --port 18997 --rounds 91 --runs 0
work=$OUT/S/work/$corpus-S
cp "$S" "$OUT/S-copy"
python3 "$here/mutant.py" "$S" "$OUT/S-mutant" aggregations 11 z
shasum -a 256 "$S" "$OUT/S-copy" "$SP" "$OUT/S-mutant"
id() { python3 "$here/idcross.py" "$JOB_REF_CH/harness" "$JOB_REF_SF" $corpus "$QS" "$RUNS" "$work" "$OUT/$1.json" "$2" "$3" $4; }
set +e
rc=0
echo "== 1. S against S-copy (A/A, self-test)"
id aa "$S" "$OUT/S-copy" --self-test; e=$?
[ $e -eq 0 ] && echo "ok: the A/A passes, its self-test catches both flips" || { echo "FAIL: the A/A, exit $e"; rc=1; }
echo "== 2. S against SP (two builds, the same responses)"
id sp "$S" "$SP" ""; e=$?
[ $e -eq 0 ] && echo "ok: S and SP answer alike" || { echo "FAIL: S against SP, exit $e"; rc=1; }
echo "== 3. S against S-mutant (one byte)"
id mutant "$S" "$OUT/S-mutant" ""; e=$?
# exit 1 with the mutated byte named in the report: the comparison failed, not the server's start
[ $e -eq 1 ] && grep -q aggregationz "$OUT/mutant.json" && echo "ok: the mutant fails the check on its byte (exit 1)" ||
	{ echo "FAIL: the one-byte mutant, exit $e (1 expected, naming aggregationz)"; rc=1; }
rm -rf "$OUT/S/work" "$OUT/S-copy" "$OUT/S-mutant"
exit $rc
