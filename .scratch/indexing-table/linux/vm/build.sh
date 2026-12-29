#!/bin/sh
# build.sh ARM (-j2: the 6 GiB VM OOMs cc1plus at -j4): Release (-G Ninja, g++-13, the CMake defaults incl. LTO) of
# ~/itab/ARM into ~/itab/build-ARM, its dependencies in its own FETCHCONTENT_BASE_DIR (~/itab/deps-ARM, never copied).
set -eu
M=$HOME/itab a=$1
cmake -G Ninja -S "$M/$a" -B "$M/build-$a" -DCMAKE_BUILD_TYPE=Release -DFETCHCONTENT_BASE_DIR="$M/deps-$a" > "$M/build-$a.cmake.log" 2>&1 || { tail -40 "$M/build-$a.cmake.log"; exit 1; }
ninja -C "$M/build-$a" -j2 xapiand > "$M/build-$a.log" 2>&1 || { grep -m5 -A5 'error' "$M/build-$a.log"; tail -20 "$M/build-$a.log"; exit 1; }
"$M/build-$a/bin/xapiand" --version | head -1
