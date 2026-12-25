#!/bin/sh
# retired-segments-linger: what a leftover file costs per request. From one load's data directory SRC it makes two
# arms that differ only in the files no head names: `dirty` keeps those named in DIRTY_KEEP (default seg-10.sx, the
# load's own leftover) and drops the rest, `clean` drops them all. Each pass runs esprun.py (engine-stage-split's
# runner: per-class blocks, server CPU per request by thread) once per arm on a fresh APFS clone, passes rotated
# (PASSES, default ab: dirty,clean then clean,dirty). SAMPLE_S > 0 also takes a macOS `sample` of the server for that
# many seconds, SAMPLE_AT seconds after it listens (a probe; 0 for measurements). loadstate.sh runs on each clone
# before and after. Needs JOB_REF_SF, JOB_REF_CH, LOADSTATE_DEPS, and harness/latency in the checkout.
# Usage: w14.sh S SRC OUT RUNS [PORT]
set -eu
here=$(cd "$(dirname "$0")" && pwd)
lat=$(pwd)/harness/latency
S=$1; SRC=$2; OUT=$3; RUNS=$4; PORT=${5:-18962}
QS=${QS:-/Users/kronuz/code/Kronuz/Xapiand/.scratch/xapiand/speed-floor/data/queries/wiki.kept.jsonl}
KEEPS=${DIRTY_KEEP:-seg-10.sx}
rm -rf "$OUT"; mkdir -p "$OUT"
client=$OUT/latstamp
${CC:-cc} -std=c11 -O2 -Wall -Wextra -Werror -o "$client" "$here/latstamp.c"
# The arms, from the leftovers loadstate lists in SRC.
"$here/loadstate.sh" "$SRC" > "$OUT/src.state" 2>&1 || true
cat "$OUT/src.state"
cp -cR "$SRC" "$OUT/dirty"
cp -cR "$SRC" "$OUT/clean"
# loadstate prints each directory's line before its leftovers: pair them.
awk '/: manifest-[0-9]+ / {dir=$1; sub(/:$/, "", dir)} /leftover:/ {print dir "/" $2}' "$OUT/src.state" | while read -r f; do
	rel=${f#"$SRC"/}
	rm -f "$OUT/clean/$rel"
	case " $(echo "$KEEPS" | tr , ' ') " in *" $(basename "$rel") "*) ;; *) rm -f "$OUT/dirty/$rel" ;; esac
done
for pass in a:dirty,clean b:clean,dirty; do
	p=${pass%%:*}
	case ${PASSES:-ab} in *$p*) ;; *) continue ;; esac
	for arm in $(echo "${pass#*:}" | tr , ' '); do
		run=$OUT/run-$arm-$p
		rm -rf "$run"; cp -cR "$OUT/$arm" "$run"
		"$here/loadstate.sh" "$run" > "$run.before" 2>&1 || true
		python3 "$here/esprun.py" "$JOB_REF_CH/harness" "$JOB_REF_SF" "$lat" "$client" "$S" "$run" "$PORT" wiki "$QS" "$RUNS" \
			"$OUT/$arm-$p.json" &
		er=$!
		if [ "${SAMPLE_S:-0}" -gt 0 ]; then
			pid=
			for _ in $(seq 1 600); do
				pid=$(lsof -ti "tcp:$PORT" -sTCP:LISTEN 2>/dev/null | head -1) && [ -n "$pid" ] && break
				sleep 0.2
			done
			if [ -n "$pid" ]; then
				sleep "${SAMPLE_AT:-4}"
				sample "$pid" "$SAMPLE_S" -mayDie -file "$OUT/$arm-$p.sample.txt" > /dev/null 2>&1 || true
				python3 "$here/threadcpu.py" "$pid" > "$OUT/$arm-$p.threads.txt" 2>&1 || true
			fi
		fi
		wait $er
		"$here/loadstate.sh" "$run" > "$run.after" 2>&1 || true
		echo "== $arm-$p: before"; grep -E 'head names|leftover' "$run.before" || true
		echo "== $arm-$p: after"; grep -E 'head names|leftover' "$run.after" || true
		tail -5 "$run/node.log" > "$OUT/$arm-$p.log" 2>/dev/null || true
		rm -rf "$run"
	done
done
rm -rf "$OUT/dirty" "$OUT/clean"
python3 "$here/w14read.py" "$OUT" | tee "$OUT/table.md"
