#!/bin/sh
# engine-stage-split: the stage probe's passes (query-fixed-cost's stamp.sh, with more arms). Loads CORPUS for S and X
# with speed-floor's driver, then runs esprun.py over the arms in four rotated passes:
#   s, sa  S plain (sa is s again: the A/A)      spo  SP, the probe off (XAPIAND_QFC_STAMPS unset)
#   spe    SP, only M_ENG and M_SRCH (64-65)             sq   SP, query-fixed-cost's points only (1-79)
#   sp     SP, every point                        x, xp  X plain, X with stamps (every point)
# S's arms share S's data, X's share X's. PASSES picks passes of a-d (a strict job lasts 10 minutes: two per job).
# PASSES "load" only loads CORPUS into WORK (a light job), "loadS" S's only (a comparison binary's: its corpus index
# guarded, the meta index's state printed); S's load is a clean one (esp_guard.sh's load_clean), and every S arm runs
# only on a load loadstate.sh passes. The passes read WORK and write OUT.
# Usage: esp_stamp.sh DATA WORK OUT CORPUS QUERIES RUNS S SP X XP PASSES
set -eu
here=$(cd "$(dirname "$0")" && pwd)
lat=$(pwd)/harness/latency
D=$1; WORK=$2; OUT=$3; corpus=$4; QS=$5; RUNS=$6; S=$7; SP=$8; X=$9; XP=${10}; PASSES=${11}
case $corpus in wiki) limit=50000 ;; logs) limit=200000 ;; esac
file "$S" "$SP" "$X" "$XP"
. "$here/esp_guard.sh"
if [ "$PASSES" = load ] || [ "$PASSES" = loadS ]; then
	rm -rf "$WORK"; mkdir -p "$WORK"
	arms="S X"; [ "$PASSES" = loadS ] && arms=S
	if [ "$PASSES" = loadS ]; then load_clean "$S" "$WORK/S" "data/$corpus"; else load_clean "$S" "$WORK/S"; fi
	if [ "$arms" != S ]; then
		python3 "$JOB_REF_SF/harness/closing_floor.py" run --harness "$JOB_REF_CH/harness" --data "$D" --s "$S" \
			--x "$X" --out "$WORK/X" --corpus $corpus --limit $limit --arms X --queries "$QS" --port 18997 \
			--rounds 91 --runs 0
	fi
	du -sh "$WORK"/*/work/*
	exit 0
fi
rm -rf "$OUT"; mkdir -p "$OUT"
client="$OUT/latstamp"
${CC:-cc} -std=c11 -O2 -Wall -Wextra -Werror -o "$client" "$here/latstamp.c"
printf '#!/bin/sh\nexec %s --solo "$@"\n' "$X" > "$OUT/x.sh"
printf '#!/bin/sh\nexec %s --solo "$@"\n' "$XP" > "$OUT/xp.sh"
chmod +x "$OUT/x.sh" "$OUT/xp.sh"
for pass in a:s,spo,sq,x,sa,spe,sp,xp b:xp,sp,spe,sa,x,sq,spo,s c:sa,spe,sp,xp,s,spo,sq,x d:x,sq,spo,s,xp,sp,spe,sa; do
	p=${pass%%:*}
	case $PASSES in *$p*) ;; *) continue ;; esac
	for arm in $(echo "${pass#*:}" | tr , ' '); do
		st=; pts=
		case $arm in
		s|sa) run=$S; data=$WORK/S/work/$corpus-S ;;
		spo) run=$SP; data=$WORK/S/work/$corpus-S ;;
		spe) run=$SP; data=$WORK/S/work/$corpus-S; st=$OUT/$arm-$p.stamps; pts=64-65 ;;
		sq) run=$SP; data=$WORK/S/work/$corpus-S; st=$OUT/$arm-$p.stamps; pts=1-79 ;;
		sp) run=$SP; data=$WORK/S/work/$corpus-S; st=$OUT/$arm-$p.stamps ;;
		x) run=$OUT/x.sh; data=$WORK/X/work/$corpus-X ;;
		xp) run=$OUT/xp.sh; data=$WORK/X/work/$corpus-X; st=$OUT/$arm-$p.stamps ;;
		esac
		case $arm in s*) guard "$data" ;; esac
		python3 "$here/esprun.py" "$JOB_REF_CH/harness" "$JOB_REF_SF" "$lat" "$client" "$run" "$data" 18997 \
			$corpus "$QS" "$RUNS" "$OUT/$arm-$p.json" $st $pts
	done
done
"$rsl/loadstate.sh" "$WORK/S/work/$corpus-S" > "$OUT/loadstate-after.txt" 2>&1 || true
cat "$OUT/loadstate-after.txt"
python3 "$here/espread.py" "$RUNS" "$OUT" > "$OUT/table.md" && cat "$OUT/table.md" || echo "espread failed (the passes are in $OUT)"
