#!/bin/sh
# query-fixed-cost A1 r2: stamp.sh with the arms named. Loads CORPUS for the sides the arms need (S, X), then runs
# stamprun.py over ARMS (comma-separated, of s, sp, sp0, x, xp) in four passes: as named, reversed, shifted by one,
# and that reversed. sp0 is SP with its stamps off (the probe's code compiled in, XAPIAND_QFC_STAMPS unset): sp0
# against s is the build, sp against sp0 the stamps. QFC_CLASSES (env) picks the classes; median.py reads the passes.
# Usage: stamp2.sh DATA OUT CORPUS QUERIES RUNS ARMS S SP X XP
set -eu
here=$(cd "$(dirname "$0")" && pwd)
lat=$(pwd)/harness/latency
D=$1; OUT=$2; corpus=$3; QS=$4; RUNS=$5; ARMS=$6; S=$7; SP=$8; X=$9; XP=${10}
case $corpus in wiki) limit=50000 ;; logs) limit=200000 ;; esac
mkdir -p "$OUT"
client="$OUT/latstamp"
${CC:-cc} -std=c11 -O2 -Wall -Wextra -Werror -o "$client" "$here/latstamp.c"
file "$S" "$SP" "$X" "$XP"
sides=
case ",$ARMS," in *,s,*|*,sp,*|*,sp0,*) sides="$sides S" ;; esac
case ",$ARMS," in *,x,*|*,xp,*) sides="$sides X" ;; esac
for arm in $sides; do
	python3 "$JOB_REF_SF/harness/closing_floor.py" run --harness "$JOB_REF_CH/harness" --data "$D" --s "$S" \
		--x "$X" --out "$OUT/$arm" --corpus $corpus --limit $limit --arms $arm --queries "$QS" --port 18997 \
		--rounds 91 --runs 0
done
printf '#!/bin/sh\nexec %s --solo "$@"\n' "$X" > "$OUT/x.sh"
printf '#!/bin/sh\nexec %s --solo "$@"\n' "$XP" > "$OUT/xp.sh"
chmod +x "$OUT/x.sh" "$OUT/xp.sh"
a=$(echo "$ARMS" | tr , ' ')
rev=$(for x in $a; do echo "$x"; done | tail -r | tr '\n' ' ')
first=${a%% *}
shifted="${a#* } $first"
rshift=$(for x in $shifted; do echo "$x"; done | tail -r | tr '\n' ' ')
for pass in "a:$a" "b:$rev" "c:$shifted" "d:$rshift"; do
	p=${pass%%:*}
	for arm in ${pass#*:}; do
		case $arm in
		s) run=$S; data=$OUT/S/work/$corpus-S; st= ;;
		sp) run=$SP; data=$OUT/S/work/$corpus-S; st=$OUT/$arm-$p.stamps ;;
		sp0) run=$SP; data=$OUT/S/work/$corpus-S; st= ;;
		x) run=$OUT/x.sh; data=$OUT/X/work/$corpus-X; st= ;;
		xp) run=$OUT/xp.sh; data=$OUT/X/work/$corpus-X; st=$OUT/$arm-$p.stamps ;;
		*) echo "unknown arm $arm"; exit 2 ;;
		esac
		python3 "$here/stamprun.py" "$JOB_REF_CH/harness" "$JOB_REF_SF" "$lat" "$client" "$run" "$data" 18997 \
			$corpus "$QS" "$RUNS" "$OUT/$arm-$p.json" $st
	done
done
rm -rf "$OUT/S/work" "$OUT/X/work"
python3 "$here/median.py" "$OUT" > "$OUT/median.md" || echo "median.py failed (the passes are in $OUT)"
cat "$OUT/median.md"
