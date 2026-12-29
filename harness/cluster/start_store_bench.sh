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

# start_store_bench.sh -- the start store's cost per index (docs/design/shard-group-host/start-store.md).
#
#   start_store_bench.sh build          compiles the bench against the pinned journal and completion
#   start_store_bench.sh tree N         makes the walk's tree of N indexes in ~/.scratch/xapiand/start-store-tree-N
#   start_store_bench.sh walk N         the start as built, over that tree (it stays: a job makes it once)
#   start_store_bench.sh clean N        removes that tree
#   start_store_bench.sh list N         the replica list over N indexes, in .scratch/xapiand/start-store
#
# The headers come from STORE_BENCH_DEPS (a CMake build's _deps), else build/_deps, else a clone of
# the pins CMakeLists.txt names, into .scratch/xapiand/start-store/deps.
set -euo pipefail

top=$(git -C "$(dirname "$0")" rev-parse --show-toplevel)
scratch="$top/.scratch/xapiand/start-store"
bin="$scratch/start_store_bench"
mkdir -p "$scratch"
[ -f "$scratch/.purpose" ] || echo "cluster contributor: start store bench (step 5 design), until 2026-12-21" > "$scratch/.purpose"

deps() {
	local d="${STORE_BENCH_DEPS:-$top/build/_deps}"
	if [ -d "$d/journal-src/include" ]; then
		echo "$d"
		return
	fi
	d="$scratch/deps"
	for lib in journal completion allocators crc32c task wheel; do
		if [ ! -d "$d/$lib-src" ]; then
			local tag
			tag=$(grep -E "FetchContent_Declare\\($lib[ )]" "$top/CMakeLists.txt" | sed -E 's/.*GIT_TAG ([0-9a-f]+).*/\1/' | head -1)
			git clone -q "https://github.com/Kronuz/$lib.git" "$d/$lib-src"
			git -C "$d/$lib-src" checkout -q "$tag"
		fi
	done
	echo "$d"
}

case "${1:-}" in
build)
	d=$(deps)
	echo "deps $d: journal $(git -C "$d/journal-src" rev-parse --short HEAD), completion $(git -C "$d/completion-src" rev-parse --short HEAD)"
	"${CXX:-c++}" -std=c++20 -O2 -DNDEBUG \
		-I"$d/journal-src/include" -I"$d/completion-src/include" -I"$d/allocators-src/include" -I"$d/crc32c-src/include" -I"$d/task-src" -I"$d/wheel-src" \
		"$top/harness/cluster/start_store_bench.cc" -o "$bin"
	;;
tree|walk)
	[ -x "$bin" ] || "$0" build
	tree="$HOME/.scratch/xapiand/start-store-tree-${2:?N}"
	mkdir -p "$HOME/.scratch/xapiand"
	[ "$1" = tree ] && echo "cluster contributor: the walk's tree of $2 indexes (start store bench), until 2026-12-21" > "$tree.purpose"
	"$bin" "$1" "$tree" "$2"
	;;
clean)
	rm -rf "$HOME/.scratch/xapiand/start-store-tree-${2:?N}" "$HOME/.scratch/xapiand/start-store-tree-$2.purpose"
	;;
list)
	[ -x "$bin" ] || "$0" build
	"$bin" list "$scratch/run-list-$$" "${2:?N}"
	;;
*)
	echo "usage: $0 build | tree N | walk N | clean N | list N" >&2
	exit 2
	;;
esac
