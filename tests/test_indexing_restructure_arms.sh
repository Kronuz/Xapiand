#!/bin/sh
# Builds the identity test at each named commit, for test_indexing_restructure_bench.sh's arms, with this
# checkout's harness (tests/test_indexing_restructure.cc and its .inc files), so every arm prints the same lines.
#   test_indexing_restructure_arms.sh OUT NAME=COMMIT[:FILE:SED] ...
# The arms build in order in one build directory ($BUILD, default build), incrementally, into OUT/NAME. A SED
# expression, when given, patches FILE first: a fix the commit lacks. The checkout ends where it started.
set -eu
OUT=${1:?usage: $0 OUT NAME=COMMIT[:FILE:SED] ...}
shift
B=${BUILD:-build}
start=$(git rev-parse HEAD)
mkdir -p "$B"
harness=$(mktemp -d "$B/ir-arms.XXXXXX")
cp tests/test_indexing_restructure.cc tests/test_indexing_restructure_*.inc "$harness"/
for arm in "$@"; do
	name=${arm%%=*}
	spec=${arm#*=}
	commit=${spec%%:*}
	git checkout -q --detach "$commit"
	cp "$harness"/* tests/
	if [ "$spec" != "$commit" ]; then
		rest=${spec#*:}
		file=${rest%%:*}
		sed -i.orig "${rest#*:}" "$file"
		rm -f "$file.orig"
		if git diff --quiet -- "$file"; then
			echo "FAIL: arm $name: the patch changed nothing in $file"
			exit 1
		fi
		git diff -- "$file"
	fi
	cmake -B "$B" -G Ninja -DCMAKE_BUILD_TYPE=Release -DBUILD_TESTS=ON >/dev/null
	cmake --build "$B" --target xapiand_test_indexing_restructure
	mkdir -p "$OUT/$name"
	cp "$(find "$B" -name xapiand_test_indexing_restructure -type f -perm -u+x | head -1)" "$OUT/$name/"
	echo "arm $name: $(git rev-parse --short HEAD) built into $OUT/$name"
	git checkout -q -- .
	# the harness files the commit does not track would block the next checkout
	for f in "$harness"/*; do
		t=tests/${f##*/}
		git ls-files --error-unmatch "$t" >/dev/null 2>&1 || rm -f "$t"
	done
done
git checkout -q --detach "$start"
rm -rf "$harness"
