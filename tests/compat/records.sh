#!/usr/bin/env bash
# records.sh [MUTANT]: builds tests/compat/records.cc as xapiand_test_compat_records in build/ and runs it (T1 and
# T2's record fixtures and refusals, N5's status). Until CMakeLists.txt adds tests/compat, the test is staged as
# tests/test_compat_records.cc, which the tests/test_*.cc glob registers. With MUTANT, first applies one change to
# what the test freezes; the test must then print FAIL lines. Exits 1 when the mutant does not apply or the build
# fails, so a job never reads a missing run as a kill.
set -u
mutant=${1:-none}

mutate() {   # mutate FILE OLD NEW: replaces the one OLD text in FILE, or fails
	python3 - "$1" "$2" "$3" <<'PY' || { echo "MUTATION NOT APPLIED: $mutant"; exit 1; }
import sys
path, old, new = sys.argv[1:]
text = open(path).read()
if text.count(old) != 1:
    sys.exit(1)
open(path, "w").write(text.replace(old, new))
PY
}

case $mutant in
	none) ;;
	any-header)     # a header byte other than 0x11 reads as version 1
		mutate src/database/data.cc \
			'	if (*p != DATABASE_DATA_HEADER_MAGIC) {' \
			'	if (false) {' ;;
	not-501)        # the unsupported error answers as a server error
		mutate src/server/http_utils.h \
			'				status(HTTP_STATUS_NOT_IMPLEMENTED);' \
			'				status(HTTP_STATUS_INTERNAL_SERVER_ERROR);' ;;
	*) echo "unknown mutant $mutant"; exit 1 ;;
esac

[ -e tests/test_compat_records.cc ] || cp tests/compat/records.cc tests/test_compat_records.cc
cmake -G Ninja -S . -B build -DFETCHCONTENT_BASE_DIR="$PWD/.deps" -DCMAKE_BUILD_TYPE=RelWithDebInfo -DBUILD_TESTS=ON -DASSERTS=ON -DLTO=OFF >cmake.log 2>&1 || { tail -30 cmake.log; exit 1; }
cmake --build build -j4 --target xapiand_test_compat_records >build.log 2>&1 || { grep -E "error:" build.log | head -20; tail -10 build.log; exit 1; }
bin=$(find build -name xapiand_test_compat_records -type f -perm -u+x | head -1)
[ -n "$bin" ] || { echo "no xapiand_test_compat_records in build"; exit 1; }
"$bin"
