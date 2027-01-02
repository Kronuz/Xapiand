#!/usr/bin/env bash
# Copyright © 2026 Germán Méndez Bravo (Kronuz)
#
# Permission is hereby granted, free of charge, to any person obtaining a copy
# of this software and associated documentation files (the "Software"), to deal
# in the Software without restriction, including without limitation the rights
# to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
# copies of the Software, and to permit persons to whom the Software is
# furnished to do so, subject to the following conditions:
#
# The above copyright notice and this permission notice shall be included in
# all copies or substantial portions of the Software.
#
# THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
# IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
# FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
# AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
# LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
# OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN
# THE SOFTWARE.

# test_deposed_turn_stress.sh RUNS COPIES -- CMD [ARG ...]
#
# Runs CMD RUNS times, COPIES at once, each in its own directory under $JOB_OUT (else ./stress.deposed_turn); with
# STALL=1 (the default) each process is paused 0.3-0.6 s every 2-4 s (a loaded host's descheduling). A run fails on a
# nonzero exit or any ThreadSanitizer report; its FAIL and ThreadSanitizer lines are printed, and its directory is kept
# (a passing run's is emptied but for its log). Exits 1 if any failed.
set -u
runs=${1:?runs} copies=${2:?copies}
shift 2
[ "${1:-}" = "--" ] && shift
[ $# -gt 0 ] || { echo "test_deposed_turn_stress.sh RUNS COPIES -- CMD [ARG ...]" >&2; exit 2; }
cmd=("$@")
[ -x "${cmd[0]}" ] && cmd[0]=$(cd "$(dirname "${cmd[0]}")" && pwd)/$(basename "${cmd[0]}")
export TSAN_OPTIONS=${TSAN_OPTIONS:-halt_on_error=1:second_deadlock_stack=1:die_after_fork=0}
work=${JOB_OUT:-$PWD/stress.deposed_turn}/runs
mkdir -p "$work"

stall() {
	while kill -0 "$1" 2>/dev/null; do
		sleep $((RANDOM % 3 + 2))
		kill -STOP "$1" 2>/dev/null
		sleep 0.$((RANDOM % 4 + 3))
		kill -CONT "$1" 2>/dev/null
	done
}

failed=0 done_runs=0
while [ $done_runs -lt "$runs" ]; do
	P=() S=() K=()
	for k in $(seq 1 "$copies"); do
		n=$((done_runs + k))
		[ $n -le "$runs" ] || break
		mkdir -p "$work/$n"
		(cd "$work/$n" && exec "${cmd[@]}" >out 2>&1) &
		P+=($!) K+=($n)
		if [ "${STALL:-1}" = 1 ]; then
			stall $! &
			S+=($!)
		fi
	done
	for i in "${!P[@]}"; do
		n=${K[$i]}
		wait "${P[$i]}"
		code=$?
		if [ $code -eq 0 ] && ! grep -q "WARNING: ThreadSanitizer" "$work/$n/out"; then
			echo "run $n ok"
			find "$work/$n" -mindepth 1 -maxdepth 1 ! -name out -exec rm -rf {} +   # a passing run keeps only its log
		else
			failed=$((failed + 1))
			echo "run $n FAILED (exit $code)"
			grep -E "FAIL|SUMMARY: ThreadSanitizer" "$work/$n/out" | head -20
			grep -A30 "WARNING: ThreadSanitizer" "$work/$n/out" | head -60
		fi
	done
	for s in "${S[@]}"; do
		kill "$s" 2>/dev/null
		wait "$s" 2>/dev/null
	done
	done_runs=$((done_runs + ${#P[@]}))
done
echo "$(basename "${cmd[0]}"): $failed of $runs failed"
[ $failed -eq 0 ]
