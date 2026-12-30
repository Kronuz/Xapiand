#!/bin/sh
# delete-race-whole A2: tests/test_index_delete_http.py 20 times, four at a time (PAR), while the full ctest suite runs beside
# them as load; the suite is stopped once the 20 runs end (its verdict is the gate's job, not this one's).
# Usage: race20.sh BUILD_DIR. Exits 1 when any of the 20 runs fails.
build=${1:-build}
set -m   # the suite runs in its own process group, so its stop reaches its tests
ctest --test-dir "$build" -j4 -E '^test_index_delete_http$' --no-tests=error > suite-beside.log 2>&1 &
suite=$!
set +m
run() {
	if python3 tests/test_index_delete_http.py "$build/bin/xapiand" > "race-run-$1.log" 2>&1; then
		echo "race run $1: ok"
	else
		echo "race run $1: FAILED"
		grep -E '^FAIL ' "race-run-$1.log"
	fi
}
runs=${RUNS:-20}
par=${PAR:-4}
i=1
while [ $i -le $runs ]; do
	pids=
	j=0
	while [ $j -lt $par ] && [ $((i + j)) -le $runs ]; do
		run $((i + j)) &
		pids="$pids $!"
		j=$((j + 1))
	done
	wait $pids
	i=$((i + par))
done
echo "suite beside, at the end of the runs: $(grep -cE 'Test +#' suite-beside.log) tests finished"
kill -TERM -$suite 2>/dev/null
wait $suite 2>/dev/null
failed=$(grep -l '^FAIL ' race-run-*.log 2>/dev/null | wc -l | tr -d ' ')
ran=$(grep -l '^failures: ' race-run-*.log 2>/dev/null | wc -l | tr -d ' ')
echo "race runs: $ran of $runs completed, $failed failed"
[ "$failed" -eq 0 ] && [ "$ran" -eq "$runs" ]
