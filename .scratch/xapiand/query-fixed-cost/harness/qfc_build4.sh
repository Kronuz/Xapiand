#!/bin/sh
# query-fixed-cost r4: Release builds of named refs, each in its own build dir in the job's checkout (-G Ninja), so a
# job that builds its own binaries (`campaign job submit --build`) rebuilds only what changed since the last job did.
#   at=REF  REF's tree, at the checkout's pins          -> qfc-at-<ref9>/  -> $SCR/bin/xapiand-S-<ref9>
#   sp=REF  the probe commit REF, http_lib patched       -> qfc-sp-<ref9>/  -> $SCR/bin/xapiand-SP-<ref9>
# Each binary's sha256 is printed. Same steps as the worktree's qfc_build.sh at= and sp=, one dir per ref.
# Usage: qfc_build4.sh WHAT...
set -eu
SCR=/Users/kronuz/code/Kronuz/Xapiand-wt/xapiand/query-fixed-cost/.scratch/xapiand/query-fixed-cost
mkdir -p "$SCR/bin"
J="-j${QFC_J:-4}"

# copy_tree REF DIR: DIR holds REF's tree; files whose bytes did not change keep their mtime (incremental builds)
copy_tree() {
	rm -rf "$2.new"; mkdir -p "$2.new" "$2"
	git archive "$1" | tar -x -C "$2.new"
	rsync -rc --delete --exclude /.deps --exclude /.http --exclude /build-qfc "$2.new/" "$2/"
	rm -rf "$2.new"
}

# clone_srcs FROM TO: TO gets a clone of every <dep>-src of FROM it does not have at FROM's commit
clone_srcs() {
	mkdir -p "$2"
	for d in "$1"/*-src; do
		t=$2/$(basename "$d")
		if [ -e "$t" ] && [ "$(git -C "$d" rev-parse HEAD 2>/dev/null)" != "$(git -C "$t" rev-parse HEAD 2>/dev/null)" ]; then
			rm -rf "$t"
		fi
		[ -e "$t" ] || cp -cR "$d" "$2/"
	done
}

# sync_deps REF: the checkout's .deps at its own pins, which REF's must equal (the builds read .deps' sources)
sync_deps() {
	if [ -z "${deps_synced:-}" ]; then
		cmake -G Ninja -S . -B build-qfc -DCMAKE_BUILD_TYPE=Release -DFETCHCONTENT_BASE_DIR="$PWD/.deps" >/dev/null
		deps_synced=1
	fi
	if [ "$(git show "$1:CMakeLists.txt" | grep FetchContent_Declare)" != "$(grep FetchContent_Declare CMakeLists.txt)" ]; then
		echo "$1 pins other dependencies than the checkout: build it from a checkout at its own pins"; exit 2
	fi
}

for what in "$@"; do
	ref=${what#*=}
	c=$(git rev-parse --short=9 "$ref")
	sync_deps "$ref"
	case $what in
	at=*)
		dir=qfc-at-$c
		copy_tree "$ref" "$dir"
		clone_srcs .deps "$dir/.deps"
		cmake -G Ninja -S "$dir" -B "$dir/build-qfc" -DCMAKE_BUILD_TYPE=Release \
			-DFETCHCONTENT_BASE_DIR="$PWD/$dir/.deps" -DFETCHCONTENT_FULLY_DISCONNECTED=ON >/dev/null
		out="$SCR/bin/xapiand-S-$c"
		;;
	sp=*)
		dir=qfc-sp-$c
		copy_tree "$ref" "$dir"
		clone_srcs .deps "$dir/.deps"
		rm -rf "$dir/.http.new"; cp -R .deps/http_lib-src "$dir/.http.new"
		patch -s -d "$dir/.http.new" -p1 < "$SCR/probe/http_lib-S.patch"
		mkdir -p "$dir/.http"; rsync -rc --delete "$dir/.http.new/" "$dir/.http/"; rm -rf "$dir/.http.new"
		cmake -G Ninja -S "$dir" -B "$dir/build-qfc" -DCMAKE_BUILD_TYPE=Release \
			-DFETCHCONTENT_BASE_DIR="$PWD/$dir/.deps" -DFETCHCONTENT_FULLY_DISCONNECTED=ON \
			-DFETCHCONTENT_SOURCE_DIR_HTTP_LIB="$PWD/$dir/.http" >/dev/null
		out="$SCR/bin/xapiand-SP-$c"
		;;
	*) echo "unknown build $what"; exit 2 ;;
	esac
	ninja -C "$dir/build-qfc" $J xapiand
	# cp to a new name, then mv: a binary a process still maps is never rewritten in place
	cp "$dir/build-qfc/bin/xapiand" "$out.new"; mv -f "$out.new" "$out"
	file "$out"
	shasum -a 256 "$out"
	"$out" --version | head -1
done
