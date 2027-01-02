#!/usr/bin/env bash
# routing_golden.sh [MUTANT]: builds xapiand_test_routing_golden in build/ and runs it (F9's golden vectors). With
# MUTANT, first applies one change to the frozen routing; the test must then print FAIL lines. Exits 1 when the
# mutant does not apply or the build fails, so a job never reads a missing run as a kill.
set -u
mutant=${1:-none}

mutate() {   # mutate FILE OLD NEW: replaces the one OLD line in FILE, or fails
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
	no-prefix)      # the placement hash drops DOCUMENT_ID_TERM_PREFIX
		mutate src/database/utils.cc \
			'	term.assign(DOCUMENT_ID_TERM_PREFIX).append(key);' \
			'	term.assign(key);' ;;
	max-excluded)   # MAX_NUMERIC_ID is placed by hash, not by its bucket
		mutate src/database/handler.cc \
			'	return id && *id >= 1 && *id <= MAX_NUMERIC_ID ? *id : 0;' \
			'	return id && *id >= 1 && *id < MAX_NUMERIC_ID ? *id : 0;' ;;
	*) echo "unknown mutant $mutant"; exit 1 ;;
esac

cmake -G Ninja -S . -B build -DFETCHCONTENT_BASE_DIR="$PWD/.deps" -DCMAKE_BUILD_TYPE=RelWithDebInfo -DBUILD_TESTS=ON -DASSERTS=ON -DLTO=OFF >cmake.log 2>&1 || { tail -30 cmake.log; exit 1; }
cmake --build build -j4 --target xapiand_test_routing_golden >build.log 2>&1 || { grep -E "error:" build.log | head -20; tail -10 build.log; exit 1; }
bin=$(find build -name xapiand_test_routing_golden -type f -perm -u+x | head -1)
[ -n "$bin" ] || { echo "no xapiand_test_routing_golden in build"; exit 1; }
"$bin"
