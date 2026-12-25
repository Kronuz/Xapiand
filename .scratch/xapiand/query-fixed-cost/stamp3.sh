#!/bin/sh
# query-fixed-cost A2 (N8): the before/after arms of a change round. Loads CORPUS once with the first arm's binary,
# then runs stamprun.py over ARMS in four passes (as named, reversed, shifted by one, that reversed), every arm on a
# clone of the one load. An arm is NAME=BINARY, its stamps recorded when NAME starts with `p` (a probe build). Then
# delta.py reads the passes. QFC_CLASSES (env) picks the classes.
# Usage: stamp3.sh DATA OUT CORPUS QUERIES RUNS NAME=BINARY...
set -eu
here=$(cd "$(dirname "$0")" && pwd)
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
python3 "$JOB_REF_SF/harness/closing_floor.py" run --harness "$JOB_REF_CH/harness" --data "$D" --s "$first" \
	--x "$first" --out "$OUT/S" --corpus $corpus --limit $limit --arms S --queries "$QS" --port 18997 --rounds 91 --runs 0
data=$OUT/S/work/$corpus-S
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
python3 "$here/delta.py" "$OUT" > "$OUT/delta.md" || echo "delta.py failed (the passes are in $OUT)"
cat "$OUT/delta.md"
