#!/bin/sh
# engine-stage-split: sampled profiles per class (esp_prof.py) on SP with the probe off and on X, over esp_stamp.sh's
# loaded data, then the per-thread CPU split of S (master) against query-floor-wiki's S (QFW, its own load in WQFW)
# in two rotated esprun.py passes; both S loads must pass loadstate.sh (esp_guard.sh: QFW's on its corpus index,
# since S-83c4af6df leaves its meta index's merge uncommitted). Usage: esp_prof.sh WORK WQFW OUT CORPUS QUERIES SP X S QFW
set -eu
here=$(cd "$(dirname "$0")" && pwd)
lat=$(pwd)/harness/latency
WORK=$1; WQFW=$2; OUT=$3; corpus=$4; QS=$5; SP=$6; X=$7; S=$8; QFW=$9
. "$here/esp_guard.sh"
guard "$WORK/S/work/$corpus-S"
"$rsl/loadstate.sh" "$WQFW/S/work/$corpus-S" || true
guard "$WQFW/S/work/$corpus-S/data/$corpus"
rm -rf "$OUT"; mkdir -p "$OUT"
client="$OUT/latstamp"
${CC:-cc} -std=c11 -O2 -Wall -Wextra -Werror -o "$client" "$here/latstamp.c"
printf '#!/bin/sh\nexec %s --solo "$@"\n' "$X" > "$OUT/x.sh"; chmod +x "$OUT/x.sh"
python3 "$here/esp_prof.py" "$JOB_REF_CH/harness" "$JOB_REF_SF" "$lat" "$client" "$SP" "$WORK/S/work/$corpus-S" 18997 \
	$corpus "$QS" "$OUT/prof-spo" 6
python3 "$here/esp_prof.py" "$JOB_REF_CH/harness" "$JOB_REF_SF" "$lat" "$client" "$OUT/x.sh" "$WORK/X/work/$corpus-X" 18997 \
	$corpus "$QS" "$OUT/prof-x" 6
for pass in a:s,qfw b:qfw,s; do
	p=${pass%%:*}
	for arm in $(echo "${pass#*:}" | tr , ' '); do
		case $arm in
		s) run=$S; data=$WORK/S/work/$corpus-S ;;
		qfw) run=$QFW; data=$WQFW/S/work/$corpus-S ;;
		esac
		python3 "$here/esprun.py" "$JOB_REF_CH/harness" "$JOB_REF_SF" "$lat" "$client" "$run" "$data" 18997 \
			$corpus "$QS" 10 "$OUT/$arm-$p.json"
	done
done
ls -la "$OUT"
