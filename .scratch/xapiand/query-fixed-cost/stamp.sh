#!/bin/sh
# query-fixed-cost A1: the stage probe. Loads CORPUS for S and X with speed-floor's driver (as harness/latency/stage.sh),
# then runs stamprun.py over four arms in rotated passes: s (S, plain), sp (S with stamps), x (X, plain), xp (X with
# stamps). S's arms share S's data, X's share X's. Usage: stamp.sh DATA OUT CORPUS QUERIES RUNS S SP X XP
set -eu
here=$(cd "$(dirname "$0")" && pwd)
lat=$(pwd)/harness/latency
D=$1; OUT=$2; corpus=$3; QS=$4; RUNS=$5; S=$6; SP=$7; X=$8; XP=$9
case $corpus in wiki) limit=50000 ;; logs) limit=200000 ;; esac
mkdir -p "$OUT"
client="$OUT/latstamp"
${CC:-cc} -std=c11 -O2 -Wall -Wextra -Werror -o "$client" "$here/latstamp.c"
file "$S" "$SP" "$X" "$XP"
for arm in S X; do
	python3 "$JOB_REF_SF/harness/closing_floor.py" run --harness "$JOB_REF_CH/harness" --data "$D" --s "$S" \
		--x "$X" --out "$OUT/$arm" --corpus $corpus --limit $limit --arms $arm --queries "$QS" --port 18997 \
		--rounds 91 --runs 0
done
printf '#!/bin/sh\nexec %s --solo "$@"\n' "$X" > "$OUT/x.sh"
printf '#!/bin/sh\nexec %s --solo "$@"\n' "$XP" > "$OUT/xp.sh"
chmod +x "$OUT/x.sh" "$OUT/xp.sh"
for pass in a:s,sp,x,xp b:xp,x,sp,s c:sp,s,xp,x d:x,xp,s,sp; do
	p=${pass%%:*}
	for arm in $(echo "${pass#*:}" | tr , ' '); do
		case $arm in
		s) run=$S; data=$OUT/S/work/$corpus-S; st= ;;
		sp) run=$SP; data=$OUT/S/work/$corpus-S; st=$OUT/$arm-$p.stamps ;;
		x) run=$OUT/x.sh; data=$OUT/X/work/$corpus-X; st= ;;
		xp) run=$OUT/xp.sh; data=$OUT/X/work/$corpus-X; st=$OUT/$arm-$p.stamps ;;
		esac
		python3 "$here/stamprun.py" "$JOB_REF_CH/harness" "$JOB_REF_SF" "$lat" "$client" "$run" "$data" 18997 \
			$corpus "$QS" "$RUNS" "$OUT/$arm-$p.json" $st
	done
done
rm -rf "$OUT/S/work" "$OUT/X/work"
python3 "$here/stampread.py" "$OUT" --gaps > "$OUT/table.md" || echo "stampread failed (the passes are in $OUT)"
cat "$OUT/table.md"
