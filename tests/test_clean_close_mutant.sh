#!/usr/bin/env bash
#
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

# test_clean_close_mutant.sh: clean-close's A2 mutant. strata's close treats every group as clean (its checkpoint
# loop never runs), built from a patched copy of the pinned strata (FETCHCONTENT_SOURCE_DIR_STRATA; .deps is not
# touched), then test_pool's A2 case. Run as a --fails-without job: the mutant must fail it. BUILD_ONLY=1 builds and
# exits (a job's --build step); the copy is made once per strata pin, so a second run rebuilds nothing.
set -eu
cd "$(dirname "$0")/.."
cmake -G Ninja -S . -B build -DFETCHCONTENT_BASE_DIR="$PWD/.deps" -DBUILD_TESTS=ON > cmake.log 2>&1 || { tail -20 cmake.log; exit 126; }
src=$PWD/build-mutant-src/strata
if ! grep -q "MUTANT: every group is clean" "$src/include/strata/group/group.hh" 2>/dev/null \
	|| [ "$(git -C "$src" rev-parse HEAD)" != "$(git -C .deps/strata-src rev-parse HEAD)" ]; then
rm -rf -- "$src" && mkdir -p "$(dirname "$src")" && cp -R .deps/strata-src "$src"
python3 - "$src/include/strata/group/group.hh" <<'PY' || exit 126
import sys
p = sys.argv[1]; s = open(p).read()
old = "\t\t\t\tfor (;;) {\n\t\t\t\t\tauto published = co_await checkpoint_held();\n"
assert s.count(old) == 1, "the close's checkpoint loop moved"
open(p, "w").write(s.replace(old, "\t\t\t\tfor (;;) {\n\t\t\t\t\tbreak;  // MUTANT: every group is clean at its close\n\t\t\t\t\tauto published = co_await checkpoint_held();\n"))
PY
fi
cmake -G Ninja -S . -B build-mutant -DFETCHCONTENT_BASE_DIR="$PWD/.deps" -DFETCHCONTENT_SOURCE_DIR_STRATA="$src" -DBUILD_TESTS=ON > cmake-mutant.log 2>&1 \
	&& ninja -C build-mutant -j4 xapiand_test_pool > build-mutant.log 2>&1 || { tail -20 build-mutant.log; exit 126; }
[ -n "${BUILD_ONLY:-}" ] && exit 0
exec build-mutant/bin/xapiand_test_pool "${1:-test_a_dirty_close_keeps_its_state_through_a_kill}"
