#!/bin/sh
# Loads CORPUS for S and X with speed-floor's driver, then idcheck.py: latclient's request bytes and both servers'
# responses against the driver's own client. Usage: idcheck.sh DATA OUT CORPUS QUERIES RUNS S_BIN X_BIN
set -eu
here=$(cd "$(dirname "$0")" && pwd)
D=$1; OUT=$2; corpus=$3; QS=$4; RUNS=$5; SB=$6; XB=$7
case $corpus in wiki) limit=50000 ;; logs) limit=200000 ;; esac
client=$(sh "$here/build.sh")
file "$SB" "$XB"
for arm in S X; do
	python3 "$JOB_REF_SF/harness/closing_floor.py" run --harness "$JOB_REF_CH/harness" --data "$D" --s "$SB" \
		--x "$XB" --out "$OUT/$arm" --corpus $corpus --limit $limit --arms $arm --queries "$QS" --port 18997 \
		--rounds 91 --runs 0
done
rc=0
python3 "$here/idcheck.py" "$JOB_REF_CH/harness" "$JOB_REF_SF" "$client" $corpus "$QS" "$RUNS" "$OUT/idcheck.json" \
	"S=$SB:$OUT/S/work/$corpus-S" "X=$OUT/X/x-solo.sh:$OUT/X/work/$corpus-X" || rc=$?
rm -rf "$OUT/S/work" "$OUT/X/work"
exit $rc
