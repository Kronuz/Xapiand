#!/bin/sh
# delete-race-whole A2: tests/test_index_delete_http.py 20 times while the full ctest suite runs beside it as load.
# Usage: race20.sh BUILD_DIR. Exits 1 when any of the 20 runs fails; the suite's own result is logged, not judged.
build=${1:-build}
ctest --test-dir "$build" -j4 -E '^test_index_delete_http$' --no-tests=error > suite-beside.log 2>&1 &
suite=$!
failed=0
i=1
while [ $i -le 20 ]; do
	if python3 tests/test_index_delete_http.py "$build/bin/xapiand" > "race-run-$i.log" 2>&1; then
		echo "race run $i: ok"
	else
		failed=$((failed + 1))
		echo "race run $i: FAILED"
		grep -E '^FAIL ' "race-run-$i.log"
	fi
	i=$((i + 1))
done
wait $suite
echo "suite beside: exit $? ($(grep -E 'tests passed|tests failed' suite-beside.log))"
echo "race runs failed: $failed of 20"
[ $failed -eq 0 ]
