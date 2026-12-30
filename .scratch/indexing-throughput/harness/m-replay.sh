#!/bin/sh
# m-replay.sh: S7's mutant build. A copy of the slot's strata in which, at a recovered open (strata's durable head
# above 0), every entry above that head skips its strata write: the replay past the checkpoint. Its own build dir.
set -eu
cmake -G Ninja -S . -B build-tests -DCMAKE_BUILD_TYPE=Release -DBUILD_TESTS=ON -DLTO=OFF -DFETCHCONTENT_BASE_DIR=$PWD/.deps
rm -rf .mut-strata && cp -R .deps/strata-src .mut-strata
F=.mut-strata/include/strata/group/group.hh
sed -i.orig 's/if (auto t = app_->transaction(state_, view)) {/if (auto t = app_->transaction(state_, view); t \&\& !(head_.index != 0 \&\& e.index > head_.index)) {/' "$F"
grep -q 'head_.index != 0 && e.index > head_.index' "$F"
cmake -G Ninja -S . -B build-mut -DCMAKE_BUILD_TYPE=Release -DBUILD_TESTS=ON -DLTO=OFF -DFETCHCONTENT_BASE_DIR=$PWD/.deps -DFETCHCONTENT_SOURCE_DIR_STRATA=$PWD/.mut-strata
cmake --build build-mut -j4 --target xapiand_test_indexing_restructure_crash
