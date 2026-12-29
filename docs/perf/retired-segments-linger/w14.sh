#!/bin/sh
# retired-segments-linger: what a load's state costs per request. Each ARM is NAME=SRC, a load's work directory
# (reproduce.sh keeps one per delay), or NAME=SRC:strip, the same with every file loadstate.sh lists as a leftover
# removed. Each pass runs esprun.py (engine-stage-split's runner: per-class blocks, server CPU per request by thread)
# once per arm on a fresh APFS clone, the order reversed on odd passes (PASSES, default 2). SAMPLE_S > 0 also takes a
# macOS `sample` of the server for that many seconds, SAMPLE_AT seconds after it listens (a probe; 0 for measurements).
# loadstate.sh runs on each clone before and after. Needs JOB_REF_SF, JOB_REF_CH, LOADSTATE_DEPS, and harness/latency
# in the checkout. Usage: w14.sh S OUT RUNS ARM...
set -eu
here=$(cd "$(dirname "$0")" && pwd)
lat=$(pwd)/harness/latency
S=$1; OUT=$2; RUNS=$3; shift 3
PORT=${PORT:-18962}
QS=${QS:-/Users/kronuz/code/Kronuz/Xapiand/.scratch/xapiand/speed-floor/data/queries/wiki.kept.jsonl}
rm -rf "$OUT"; mkdir -p "$OUT"
client=$OUT/latstamp
${CC:-cc} -std=c11 -O2 -Wall -Wextra -Werror -o "$client" "$here/latstamp.c"
names=
for spec in "$@"; do
	name=${spec%%=*}; src=${spec#*=}; strip=
	case $src in *:strip) src=${src%:strip}; strip=1 ;; esac
	cp -cR "$src" "$OUT/$name"
	"$here/loadstate.sh" "$OUT/$name" > "$OUT/$name.state" 2>&1 || true
	if [ -n "$strip" ]; then
		# loadstate prints each index directory's line before its leftovers
		awk '/: manifest-[0-9]+ / {dir=$1; sub(/:$/, "", dir)} /leftover:/ {print dir "/" $2}' "$OUT/$name.state" | while read -r f; do rm -f "$f"; done
		"$here/loadstate.sh" "$OUT/$name" > "$OUT/$name.state" 2>&1 || true
	fi
	echo "== arm $name ($spec): $(du -sk "$OUT/$name" | cut -f1) KiB"; grep -E 'wiki/strata|leftover|loadstate:' "$OUT/$name.state" | sed "s|$OUT/||"
	names="$names $name"
done
rev=
for n in $names; do rev="$n $rev"; done
p=0
while [ "$p" -lt "${PASSES:-2}" ]; do
	order=$names; [ $((p % 2)) -eq 1 ] && order=$rev
	for arm in $order; do
		run=$OUT/run-$arm-$p
		rm -rf "$run"; cp -cR "$OUT/$arm" "$run"
		python3 "$here/esprun.py" "$JOB_REF_CH/harness" "$JOB_REF_SF" "$lat" "$client" "$S" "$run" "$PORT" wiki "$QS" "$RUNS" \
			"$OUT/$arm-$p.json" &
		er=$!
		if [ "${SAMPLE_S:-0}" -gt 0 ]; then
			pid=
			for _ in $(seq 1 600); do
				pid=$(lsof -ti "tcp:$PORT" -sTCP:LISTEN 2>/dev/null | head -1) && [ -n "$pid" ] && break
				sleep 0.1
			done
			if [ -n "$pid" ]; then
				sleep "${SAMPLE_AT:-1}"
				sample "$pid" "$SAMPLE_S" -mayDie -file "$OUT/$arm-$p.sample.txt" > /dev/null 2>&1 || echo "sample of $pid failed"
			fi
		fi
		wait $er
		"$here/loadstate.sh" "$run" > "$run.after" 2>&1 || true
		echo "== $arm pass $p, after: $(grep -E 'leftover|loadstate:' "$run.after" | tr '\n' ' ')"
		tail -3 "$run/node.log" > "$OUT/$arm-$p.log" 2>/dev/null || true
		rm -rf "$run"
	done
	p=$((p + 1))
done
for n in $names; do rm -rf "${OUT:?}/$n"; done
# shellcheck disable=SC2086 # one argument per arm
python3 "$here/w14read.py" "$OUT" $names | tee "$OUT/table.md"
