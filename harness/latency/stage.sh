#!/bin/sh
# Loads CORPUS for S and X with speed-floor's driver, then stage.py on each arm's data in the order S X X S (passes a
# and b). With PY (a script taking reqstage.py's arguments), the driver's own client runs beside each latclient pass,
# in the order C py | py C. Usage: stage.sh DATA OUT CORPUS QUERIES RUNS S_BIN X_BIN [PY]
set -eu
here=$(cd "$(dirname "$0")" && pwd)
D=$1; OUT=$2; corpus=$3; QS=$4; RUNS=$5; SB=$6; XB=$7; PY=${8:-}
case $corpus in wiki) limit=50000 ;; logs) limit=200000 ;; esac
client=$(sh "$here/build.sh")
file "$SB" "$XB"
for arm in S X; do
	python3 "$JOB_REF_SF/harness/closing_floor.py" run --harness "$JOB_REF_CH/harness" --data "$D" --s "$SB" \
		--x "$XB" --out "$OUT/$arm" --corpus $corpus --limit $limit --arms $arm --queries "$QS" --port 18997 \
		--rounds 91 --runs 0
done
for step in S:a X:a X:b S:b; do
	arm=${step%%:*}; pass=${step#*:}
	run=$SB; [ "$arm" = X ] && run=$OUT/X/x-solo.sh
	data=$OUT/$arm/work/$corpus-$arm
	c() { python3 "$here/stage.py" "$JOB_REF_CH/harness" "$JOB_REF_SF" "$client" "$run" "$data" 18997 $corpus "$QS" \
		"$RUNS" "$OUT/$arm/stage-$pass.json"; }
	py() { [ -z "$PY" ] || python3 "$PY" "$JOB_REF_CH/harness" "$JOB_REF_SF" "$run" "$data" 18997 $corpus "$QS" \
		"$RUNS" "$OUT/$arm/reqstage-$pass.json"; }
	if [ $pass = a ]; then c; py; else py; c; fi
done
rm -rf "$OUT/S/work" "$OUT/X/work"
