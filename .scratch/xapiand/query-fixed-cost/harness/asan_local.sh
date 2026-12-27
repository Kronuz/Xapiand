#!/bin/sh
# query-fixed-cost F1: a local ASan + UBSan + LSan build of test_query_fixed_cost (Homebrew LLVM: Apple clang has no
# LSan), its own .deps clone, -G Ninja -j4. Usage: asan_local.sh build | run LABEL
set -eu
W=/Users/kronuz/code/Kronuz/Xapiand-wt/xapiand/query-fixed-cost
B=$W/build-asan-llvm
L=/usr/local/opt/llvm/bin
case $1 in
build)
	if [ ! -f "$B/.configured" ]; then
		mkdir -p "$B/.deps"
		for d in "$W"/.deps/*-src; do [ -e "$B/.deps/$(basename "$d")" ] || cp -cR "$d" "$B/.deps/"; done
		# uuid and zlib from a dir of their own: the SDK's whole usr/include ahead of libc++'s breaks LLVM's headers
		cmake -G Ninja -S "$W" -B "$B" -DCMAKE_BUILD_TYPE=RelWithDebInfo -DASAN=ON -DUBSAN=ON -DLTO=OFF -DBUILD_TESTS=ON \
			-DCMAKE_C_COMPILER=$L/clang -DCMAKE_CXX_COMPILER=$L/clang++ \
			-DFETCHCONTENT_BASE_DIR="$B/.deps" -DFETCHCONTENT_FULLY_DISCONNECTED=ON \
			-DUUID_INCLUDE_DIR="$(dirname "$0")/sdkinc" -DZLIB_INCLUDE_DIR="$(dirname "$0")/sdkinc" >/dev/null
		touch "$B/.configured"
	fi
	ninja -C "$B" -j4 xapiand_test_query_fixed_cost 2>&1 | grep -E "^FAILED|error:|^ninja" | head -20; [ -x "$B/bin/xapiand_test_query_fixed_cost" ] && ninja -C "$B" -n xapiand_test_query_fixed_cost | grep -q "no work to do"
	;;
run)
	mkdir -p "$B/run-$2" && cd "$B/run-$2"
	ASAN_OPTIONS=detect_leaks=1:halt_on_error=1:abort_on_error=1 UBSAN_OPTIONS=halt_on_error=1:print_stacktrace=1 \
		"$B/bin/xapiand_test_query_fixed_cost" > "$B/run-$2.log" 2>&1; rc=$?
	echo "exit $rc"; grep -E "LeakSanitizer|SUMMARY|test cases|ERROR" "$B/run-$2.log" | head -20
	exit $rc
	;;
esac
