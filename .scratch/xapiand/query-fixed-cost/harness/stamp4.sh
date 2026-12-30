#!/bin/sh
# query-fixed-cost r4: stamp3.sh's before/after arms on a checked load. Loads CORPUS with the first arm's binary and
# checks it with retired-segments-linger's loadstate.sh, unchanged. On leftovers (exit 1: a merge in flight at the
# stop, or files no head names) it loads again from scratch, up to --loads N times (default 5). Every attempt's size
# and verdict go to load.txt, and the measured load's verdict heads delta.md. With no clean load it ends (exit 3)
# before any pass, unless --dirty-ok: then it runs on the last load, its size and leftovers named in delta.md (rows
# stated, not gating). Any other loadstate exit ends it at once. --classes LIST sets stamprun.py's classes
# (QFC_CLASSES). Then stamprun.py runs ARMS in four passes (as named, reversed, shifted by one, that reversed),
# every arm on a clone of the load, and delta4.py reads the passes.
# Usage: stamp4.sh [--loads N] [--dirty-ok] [--classes LIST] DATA OUT CORPUS QUERIES RUNS NAME=BINARY...
set -eu
tries=5; dirty_ok=
while :; do
	case ${1:-} in
	--loads) tries=$2; shift 2 ;;
	--dirty-ok) dirty_ok=1; shift ;;
	--classes) QFC_CLASSES=$2; export QFC_CLASSES; shift 2 ;;
	*) break ;;
	esac
done
here=/Users/kronuz/code/Kronuz/Xapiand-wt/xapiand/query-fixed-cost/.scratch/xapiand/query-fixed-cost
mine=$(cd "$(dirname "$0")" && pwd)
lat=$(pwd)/harness/latency
D=$1; OUT=$2; corpus=$3; QS=$4; RUNS=$5
shift 5
case $corpus in wiki) limit=50000 ;; logs) limit=200000 ;; esac
rm -rf "$OUT"; mkdir -p "$OUT"
client="$OUT/latstamp"
${CC:-cc} -std=c11 -O2 -Wall -Wextra -Werror -o "$client" "$here/latstamp.c"
names=
for arm in "$@"; do
	name=${arm%%=*}; bin=${arm#*=}
	file "$bin"
	shasum -a 256 "$bin"
	echo "$bin" > "$OUT/$name.bin"
	names="$names $name"
done
first=${1#*=}
: > "$OUT/load.txt"
i=1; data=
while [ $i -le "$tries" ]; do
	rm -rf "$OUT/S"
	python3 "$JOB_REF_SF/harness/closing_floor.py" run --harness "$JOB_REF_CH/harness" --data "$D" --s "$first" \
		--x "$first" --out "$OUT/S" --corpus $corpus --limit $limit --arms S --queries "$QS" --port 18997 --rounds 91 --runs 0
	try=$OUT/S/work/$corpus-S
	du -sk "$try" | awk -v i=$i '{printf "load %d: size %.1f MB\n", i, $1 / 1024}' >> "$OUT/load.txt"
	ls_rc=0
	LOADSTATE_DEPS=${LOADSTATE_DEPS:-$(pwd)/.deps} sh "$(pwd)/docs/perf/retired-segments-linger/loadstate.sh" "$try" > "$OUT/load-$i.txt" 2>&1 || ls_rc=$?
	sed 's/^/  /' "$OUT/load-$i.txt" >> "$OUT/load.txt"
	echo "load $i: loadstate exit $ls_rc" >> "$OUT/load.txt"
	if [ $ls_rc -eq 0 ]; then data=$try; break; fi
	[ $ls_rc -eq 1 ] || break
	[ $i -lt "$tries" ] || break
	i=$((i + 1))
done
cat "$OUT/load.txt"
size=$(du -sk "$try" | awk '{printf "%.1f MB", $1 / 1024}')
if [ -n "$data" ]; then
	verdict="clean load (loadstate exit 0) at attempt $i of $tries, $size"
elif [ $ls_rc -eq 1 ] && [ -n "$dirty_ok" ]; then
	data=$try
	verdict="DIRTY load (loadstate exit 1) at attempt $i of $tries, $size; rows stated, not gating. Leftovers: $(grep -E 'leftover:|never committed:' "$OUT/load-$i.txt" | sed 's/^ *//' | tr '\n' ';')"
else
	echo "stamp4: no clean load in $i of $tries attempts, or a loadstate failure (last exit $ls_rc): no run"; rm -rf "$OUT/S/work"; exit 3
fi
echo "stamp4: $verdict" | tee "$OUT/verdict.txt"
a=${names# }
rev=$(for x in $a; do echo "$x"; done | tail -r | tr '\n' ' ')
head=${a%% *}
shifted="${a#* } $head"
rshift=$(for x in $shifted; do echo "$x"; done | tail -r | tr '\n' ' ')
for pass in "a:$a" "b:$rev" "c:$shifted" "d:$rshift"; do
	p=${pass%%:*}
	for name in ${pass#*:}; do
		run=$(cat "$OUT/$name.bin")
		st=
		case $name in p*) st=$OUT/$name-$p.stamps ;; esac
		rm -rf "$OUT/clone"; cp -cR "$data" "$OUT/clone"
		python3 "$here/stamprun.py" "$JOB_REF_CH/harness" "$JOB_REF_SF" "$lat" "$client" "$run" "$OUT/clone" 18997 \
			$corpus "$QS" "$RUNS" "$OUT/$name-$p.json" $st
	done
done
rm -rf "$OUT/S/work" "$OUT/clone"
{ echo "Load: $verdict"; echo; python3 "$mine/delta4.py" "$OUT"; } > "$OUT/delta.md" || echo "delta4.py failed (the passes are in $OUT)"
cat "$OUT/delta.md"
