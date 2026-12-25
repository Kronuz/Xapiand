#!/bin/sh
# retired-segments-linger: the reproducer. Loads C-wiki (LIMIT documents) with speed-floor's driver, as the speed jobs
# do, N times per stop delay, round-robin over DELAYS (seconds between the harness's SIGTERM and the server's, through
# stopdelay.py; 0 is the speed jobs' own stop), and runs loadstate.sh on every load. Prints one line per load and the
# hit rate (loads that leave files no head names) per delay. Needs JOB_REF_SF and JOB_REF_CH (the driver and its
# harness) and LOADSTATE_DEPS. Each load's directory is removed after its check, but the first per delay (KEEP=1: all).
# Usage: reproduce.sh DATA S X OUT N DELAYS [PORT]
set -eu
here=$(cd "$(dirname "$0")" && pwd)
D=$1; S=$2; X=$3; OUT=$4; N=$5; DELAYS=$6; PORT=${7:-18961}
QS=$D/queries/wiki.kept.jsonl
LIMIT=${LIMIT:-50000}
rm -rf "$OUT"; mkdir -p "$OUT"
file "$S"
i=1
while [ "$i" -le "$N" ]; do
	for delay in $(echo "$DELAYS" | tr , ' '); do
		w=$OUT/d$delay-$i
		STOPDELAY_BIN=$S STOPDELAY_S=$delay python3 "$JOB_REF_SF/harness/closing_floor.py" run --harness "$JOB_REF_CH/harness" \
			--data "$D" --s "$here/stopdelay.py" --x "$X" --out "$w" --corpus wiki --limit "$LIMIT" --arms S --queries "$QS" \
			--port "$PORT" --rounds 91 --runs 0 > "$w.driver.log" 2>&1 || { echo "load $w failed"; tail -20 "$w.driver.log"; exit 1; }
		dir=$w/work/wiki-S
		rc=0
		"$here/loadstate.sh" "$dir" > "$w.state" 2>&1 || rc=$?
		left=$(grep -c 'leftover:' "$w.state" || true)
		head=$(awk '/wiki\/strata: manifest-/ {on=1; next} on && /head names:/ {sub(/^ *head names: */, ""); print; exit}' "$w.state")
		echo "load delay=${delay}s #$i: $(du -sk "$dir" | cut -f1) KiB, loadstate exit $rc, head [$head], $left leftover: $(grep 'leftover:' "$w.state" | sed 's/.*leftover: //' | tr '\n' ' ')" | tee -a "$OUT/loads.txt"
		[ $rc -le 1 ] || { cat "$w.state"; exit 1; }
		[ "${KEEP:-0}" = 1 ] || [ "$i" -eq 1 ] || rm -rf "$w"
	done
	i=$((i + 1))
done
for delay in $(echo "$DELAYS" | tr , ' '); do
	hits=$(grep -c "^load delay=${delay}s .*loadstate exit 1" "$OUT/loads.txt" || true)
	echo "delay ${delay}s: $hits of $N loads leave leftovers"
done | tee "$OUT/rate.txt"
