#!/bin/sh
# query-fixed-cost A1: Release builds for the stage probe, into $SCR/bin, in the job's checkout (-G Ninja).
#   s   master at the job's commit                    -> bin/xapiand-S-<commit9>
#   sp  the probe branch's commit PROBE (S + stamps), its http_lib patched (probe/http_lib-S.patch)
#                                                      -> bin/xapiand-SP-<probe9>
#   xp  v1.0.0-alpha.11 (XREF) + probe/x-probe.patch (X + stamps), deps from speed-floor's FetchContent base
#                                                      -> bin/xapiand-XP-<xref9>
# sp and xp build from copies (.qfc-*-src) with their own disconnected FetchContent bases whose sources are clones
# (cp -c) of .deps' and speed-floor's: the checkout and the shared bases are never written.
#   at=REF   REF's tree (a change round's chain: the base, then each change), one incremental build dir
#                                                      -> bin/xapiand-S-<ref9>
#   sp=REF   as sp, at the probe commit REF               -> bin/xapiand-SP-<ref9>
# Usage: qfc_build.sh WHAT...
set -eu
SCR=/Users/kronuz/code/Kronuz/Xapiand-wt/xapiand/query-fixed-cost/.scratch/xapiand/query-fixed-cost
PROBE=${QFC_PROBE:-992171d02}
XREF=cfc2a5b80
XDEPS=/Users/kronuz/code/Kronuz/Xapiand/.scratch/xapiand/speed-floor/deps-X
mkdir -p "$SCR/bin"
J="-j${QFC_J:-4}"

# copy_tree REF DIR: DIR holds REF's tree; files whose bytes did not change keep their mtime (incremental builds)
copy_tree() {
	rm -rf "$2.new"; mkdir -p "$2.new" "$2"
	git archive "$1" | tar -x -C "$2.new"
	rsync -rc --delete --exclude /.deps --exclude /.http --exclude /build-qfc --exclude /build-X "$2.new/" "$2/"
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
	case $what in
	at=*)
		ref=${what#at=}
		sync_deps "$ref"
		copy_tree "$ref" qfc-at-build
		clone_srcs .deps qfc-at-build/.deps
		cmake -G Ninja -S qfc-at-build -B qfc-at-build/build-qfc -DCMAKE_BUILD_TYPE=Release \
			-DFETCHCONTENT_BASE_DIR="$PWD/qfc-at-build/.deps" -DFETCHCONTENT_FULLY_DISCONNECTED=ON >/dev/null
		ninja -C qfc-at-build/build-qfc $J xapiand
		c=$(git rev-parse --short=9 "$ref")
		cp qfc-at-build/build-qfc/bin/xapiand "$SCR/bin/xapiand-S-$c"
		out="$SCR/bin/xapiand-S-$c"
		;;
	sp=*)
		QFC_PROBE=${what#sp=} sh "$0" sp
		continue
		;;
	s)
		cmake -G Ninja -S . -B build-qfc -DCMAKE_BUILD_TYPE=Release -DFETCHCONTENT_BASE_DIR="$PWD/.deps" >/dev/null
		ninja -C build-qfc $J xapiand
		c=$(git rev-parse --short=9 HEAD)
		cp build-qfc/bin/xapiand "$SCR/bin/xapiand-S-$c"
		out="$SCR/bin/xapiand-S-$c"
		;;
	sp)
		sync_deps "$PROBE"
		# qfc-sp-build mirrors the checkout's layout (tree, .deps, build-qfc), so ccache (base_dir) hits what is unchanged
		copy_tree "$PROBE" qfc-sp-build
		clone_srcs .deps qfc-sp-build/.deps
		rm -rf qfc-sp-build/.http.new; cp -R .deps/http_lib-src qfc-sp-build/.http.new
		patch -s -d qfc-sp-build/.http.new -p1 < "$SCR/probe/http_lib-S.patch"
		mkdir -p qfc-sp-build/.http; rsync -rc --delete qfc-sp-build/.http.new/ qfc-sp-build/.http/; rm -rf qfc-sp-build/.http.new
		cmake -G Ninja -S qfc-sp-build -B qfc-sp-build/build-qfc -DCMAKE_BUILD_TYPE=Release \
			-DFETCHCONTENT_BASE_DIR="$PWD/qfc-sp-build/.deps" -DFETCHCONTENT_FULLY_DISCONNECTED=ON \
			-DFETCHCONTENT_SOURCE_DIR_HTTP_LIB="$PWD/qfc-sp-build/.http" >/dev/null
		ninja -C qfc-sp-build/build-qfc $J xapiand
		c=$(git rev-parse --short=9 "$PROBE")
		cp qfc-sp-build/build-qfc/bin/xapiand "$SCR/bin/xapiand-SP-$c"
		out="$SCR/bin/xapiand-SP-$c"
		;;
	xp)
		rm -rf qfc-xp-build/src-tree.new; mkdir -p qfc-xp-build/src-tree.new
		git archive "$XREF" | tar -x -C qfc-xp-build/src-tree.new
		cp "$SCR/probe/qfc_probe.h" qfc-xp-build/src-tree.new/src/qfc_probe.h
		rm -rf qfc-xp-build/http.new; cp -R "$XDEPS/http_lib-src" qfc-xp-build/http.new
		# x-probe.patch names src/... (the release's tree) and http_lib/... (its http_lib)
		mkdir -p qfc-xp-build/patch; ln -sfn "$PWD/qfc-xp-build/src-tree.new/src" qfc-xp-build/patch/src; ln -sfn "$PWD/qfc-xp-build/http.new" qfc-xp-build/patch/http_lib
		patch -s -d qfc-xp-build/patch -p1 < "$SCR/probe/x-probe.patch"
		rm -rf qfc-xp-build/patch
		mkdir -p qfc-xp-build/src-tree qfc-xp-build/http
		rsync -rc --delete qfc-xp-build/src-tree.new/ qfc-xp-build/src-tree/; rm -rf qfc-xp-build/src-tree.new
		rsync -rc --delete qfc-xp-build/http.new/ qfc-xp-build/http/; rm -rf qfc-xp-build/http.new
		clone_srcs "$XDEPS" qfc-xp-build/deps
		cmake -G Ninja -S qfc-xp-build/src-tree -B qfc-xp-build/build -DCMAKE_BUILD_TYPE=Release \
			-DFETCHCONTENT_BASE_DIR="$PWD/qfc-xp-build/deps" -DFETCHCONTENT_FULLY_DISCONNECTED=ON \
			-DFETCHCONTENT_SOURCE_DIR_HTTP_LIB="$PWD/qfc-xp-build/http" >/dev/null
		ninja -C qfc-xp-build/build $J xapiand
		c=$(git rev-parse --short=9 "$XREF")
		cp qfc-xp-build/build/bin/xapiand "$SCR/bin/xapiand-XP-$c"
		out="$SCR/bin/xapiand-XP-$c"
		;;
	*) echo "unknown build $what"; exit 2 ;;
	esac
	file "$out"
	"$out" --version | head -1
done
