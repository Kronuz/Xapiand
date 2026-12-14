#!/bin/sh
# The indexing restructure's identity test over the speed-floor corpora (tests/test_indexing_restructure.cc).
#   test_indexing_restructure.sh build            configure and build the tests (Release) in $BUILD (default build)
#   test_indexing_restructure.sh check            compare both corpora and the edges with the golden files, then
#                                                 check the record by value (test_indexing_restructure_version.cc)
#   test_indexing_restructure.sh record OUT       write the golden files into OUT, twice, and require equal bytes
#   test_indexing_restructure.sh bench N          time the prepare N rounds per corpus (CPU-s per 1,000 documents)
# XAPIAND_IR_CORPORA names the corpora directory (sample-200000/logs.ndjson, sample-50000/wiki.ndjson).
set -eu
B=${BUILD:-build}
cmd=${1:?usage: $0 build|check|record OUT|bench N}
if [ "$cmd" = build ]; then
	cmake -B "$B" -G Ninja -DCMAKE_BUILD_TYPE=Release -DBUILD_TESTS=ON >/dev/null
	exec cmake --build "$B" --target xapiand_test_indexing_restructure xapiand_test_indexing_restructure_version
fi
T=$(find "$B" -name xapiand_test_indexing_restructure -type f -perm -u+x | head -1)
[ -n "$T" ] || { echo "FAIL: no test binary under $B (run build first)"; exit 1; }
C=${XAPIAND_IR_CORPORA:?XAPIAND_IR_CORPORA must name the corpora directory}
export XAPIAND_IR_LOGS="$C/sample-200000/logs.ndjson" XAPIAND_IR_WIKI="$C/sample-50000/wiki.ndjson" XAPIAND_IR_REQUIRE=1
case "$cmd" in
	check)
		"$T"
		V=$(find "$B" -name xapiand_test_indexing_restructure_version -type f -perm -u+x | head -1)
		[ -n "$V" ] || { echo "FAIL: no record test binary under $B (run build first)"; exit 1; }
		exec "$V"
		;;
	record)
		out=${2:?record needs OUT}
		mkdir -p "$out/a" "$out/b"
		XAPIAND_IR_RECORD=1 XAPIAND_IR_OUT="$out/a" "$T"
		XAPIAND_IR_RECORD=1 XAPIAND_IR_OUT="$out/b" "$T"
		diff -r "$out/a" "$out/b" && echo "record: two runs agree"
		;;
	bench) XAPIAND_IR_BENCH=${2:?bench needs N} exec "$T" ;;
	*) echo "unknown command $cmd"; exit 2 ;;
esac
