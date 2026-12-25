#!/bin/sh
# engine-stage-split: the hunt row's 2x server CPU, binary against data. Loads CORPUS with Q (query-fixed-cost's S,
# Xapiand:639b81c20) into WQ, then runs esprun.py in two rotated passes over four arms, each on an APFS clone of its
# data (a run never sees another's writes). S's load must pass loadstate.sh (esp_guard.sh); Q's is loaded as the
# speed jobs load (the stop not delayed) and its loadstate verdict recorded in OUT/data.txt:
#   s   S (master) on S's load (WORK)      q   Q on S's load
#   qq  Q on Q's load (WQ)                 qs  S on Q's load
# Usage: esp_cpu.sh DATA WORK WQ OUT CORPUS QUERIES RUNS S Q X
set -eu
here=$(cd "$(dirname "$0")" && pwd)
lat=$(pwd)/harness/latency
D=$1; WORK=$2; WQ=$3; OUT=$4; corpus=$5; QS=$6; RUNS=$7; S=$8; Q=$9; X=${10}
case $corpus in wiki) limit=50000 ;; logs) limit=200000 ;; esac
. "$here/esp_guard.sh"
guard "$WORK/S/work/$corpus-S"
rm -rf "$WQ" "$OUT"; mkdir -p "$WQ" "$OUT"
python3 "$JOB_REF_SF/harness/closing_floor.py" run --harness "$JOB_REF_CH/harness" --data "$D" --s "$Q" \
	--x "$X" --out "$WQ/S" --corpus $corpus --limit $limit --arms S --queries "$QS" --port 18997 --rounds 91 --runs 0
for d in "$WORK/S/work/$corpus-S" "$WQ/S/work/$corpus-S"; do
	echo "$d: $(du -sk "$d" | cut -f1) KiB, $(find "$d" -type f | wc -l | tr -d ' ') files"
	"$rsl/loadstate.sh" "$d" 2>&1 || true
	find "$d/data" -type f -exec ls -l {} + | awk '{print $5, $NF}' | sed "s|$d/||" | sort -k2
done > "$OUT/data.txt"
client="$OUT/latstamp"
${CC:-cc} -std=c11 -O2 -Wall -Wextra -Werror -o "$client" "$here/latstamp.c"
for pass in a:s,q,qq,qs b:qs,qq,q,s; do
	p=${pass%%:*}
	for arm in $(echo "${pass#*:}" | tr , ' '); do
		case $arm in
		s) run=$S; src=$WORK/S/work/$corpus-S ;;
		q) run=$Q; src=$WORK/S/work/$corpus-S ;;
		qq) run=$Q; src=$WQ/S/work/$corpus-S ;;
		qs) run=$S; src=$WQ/S/work/$corpus-S ;;
		esac
		rm -rf "$OUT/data"; cp -cR "$src" "$OUT/data"
		python3 "$here/esprun.py" "$JOB_REF_CH/harness" "$JOB_REF_SF" "$lat" "$client" "$run" "$OUT/data" 18997 \
			$corpus "$QS" "$RUNS" "$OUT/$arm-$p.json"
		tail -3 "$OUT/data/node.log" > "$OUT/$arm-$p.log" 2>/dev/null || true
	done
done
rm -rf "$OUT/data"
python3 "$here/espread.py" "$RUNS" "$OUT" > "$OUT/table.md"
cat "$OUT/data.txt" | head -60
cat "$OUT/table.md"
