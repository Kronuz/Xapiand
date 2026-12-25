#!/bin/sh
# engine-stage-split: Release builds for the engine-stage probe, into $SCR/bin, in the job's checkout (-G Ninja).
#   s    the job's commit (master), plain                          -> bin/xapiand-S-<commit9>
#   sp   the probe commit PROBE (master + stamps), its http_lib and prospect patched
#                                                                   -> bin/xapiand-SP-<probe9>
#   xp   v1.0.0-alpha.11 (XREF) + x-probe.patch + x-engine.patch    -> bin/xapiand-XP-<xref9>
# Derived from query-fixed-cost's qfc_build.sh; sp and xp build from copies with disconnected FetchContent bases,
# so the checkout and the shared bases are never written. Usage: esp_build.sh WHAT...
set -eu
SCR=/Users/kronuz/code/Kronuz/Xapiand-wt/xapiand/engine-stage-split/.scratch/xapiand/engine-stage-split
here=$(cd "$(dirname "$0")" && pwd)
PROBE=${ESP_PROBE:-d9e287304}
XREF=cfc2a5b80
XDEPS=/Users/kronuz/code/Kronuz/Xapiand/.scratch/xapiand/speed-floor/deps-X
mkdir -p "$SCR/bin"
J="-j${ESP_J:-4}"

copy_tree() {
	rm -rf "$2.new"; mkdir -p "$2.new" "$2"
	git archive "$1" | tar -x -C "$2.new"
	rsync -rc --delete --exclude /.deps --exclude /.http --exclude /.prospect --exclude /build-qfc "$2.new/" "$2/"
	rm -rf "$2.new"
}
clone_srcs() {
	mkdir -p "$2"
	for d in "$1"/*-src; do
		[ -e "$2/$(basename "$d")" ] || cp -cR "$d" "$2/"
	done
}
# patched_dep SRC PATCH DST: DST holds SRC with PATCH applied; unchanged files keep their mtime
patched_dep() {
	rm -rf "$3.new"; cp -R "$1" "$3.new"
	patch -s -d "$3.new" -p1 < "$2"
	mkdir -p "$3"; rsync -rc --delete "$3.new/" "$3/"; rm -rf "$3.new"
}

for what in "$@"; do
	case $what in
	s)
		cmake -G Ninja -S . -B build-qfc -DCMAKE_BUILD_TYPE=Release -DFETCHCONTENT_BASE_DIR="$PWD/.deps" >/dev/null
		ninja -C build-qfc $J xapiand
		c=$(git rev-parse --short=9 HEAD)
		out="$SCR/bin/xapiand-S-$c"; cp build-qfc/bin/xapiand "$out"
		;;
	sp)
		[ -d .deps/http_lib-src ] && [ -d .deps/prospect-src ] || { echo "sp needs .deps (build s first)"; exit 2; }
		copy_tree "$PROBE" esp-sp-build
		clone_srcs .deps esp-sp-build/.deps
		patched_dep .deps/http_lib-src "$here/probe/http_lib-S.patch" esp-sp-build/.http
		patched_dep .deps/prospect-src "$here/probe/prospect.patch" esp-sp-build/.prospect
		cmake -G Ninja -S esp-sp-build -B esp-sp-build/build-qfc -DCMAKE_BUILD_TYPE=Release \
			-DFETCHCONTENT_BASE_DIR="$PWD/esp-sp-build/.deps" -DFETCHCONTENT_FULLY_DISCONNECTED=ON \
			-DFETCHCONTENT_SOURCE_DIR_HTTP_LIB="$PWD/esp-sp-build/.http" \
			-DFETCHCONTENT_SOURCE_DIR_PROSPECT="$PWD/esp-sp-build/.prospect" >/dev/null
		ninja -C esp-sp-build/build-qfc $J xapiand
		c=$(git rev-parse --short=9 "$PROBE")
		out="$SCR/bin/xapiand-SP-$c"; cp esp-sp-build/build-qfc/bin/xapiand "$out"
		;;
	xp)
		B=esp-xp-build
		rm -rf $B/src-tree.new; mkdir -p $B/src-tree.new
		git archive "$XREF" | tar -x -C $B/src-tree.new
		cp "$here/probe/qfc_probe.h" $B/src-tree.new/src/qfc_probe.h
		rm -rf $B/http.new; cp -R "$XDEPS/http_lib-src" $B/http.new
		mkdir -p $B/patch; ln -sfn "$PWD/$B/src-tree.new/src" $B/patch/src; ln -sfn "$PWD/$B/http.new" $B/patch/http_lib
		patch -s -d $B/patch -p1 < "$here/probe/x-probe.patch"
		patch -s -d $B/patch -p1 < "$here/probe/x-engine.patch"
		rm -rf $B/patch
		mkdir -p $B/src-tree $B/http
		rsync -rc --delete $B/src-tree.new/ $B/src-tree/; rm -rf $B/src-tree.new
		rsync -rc --delete $B/http.new/ $B/http/; rm -rf $B/http.new
		clone_srcs "$XDEPS" $B/deps
		cmake -G Ninja -S $B/src-tree -B $B/build -DCMAKE_BUILD_TYPE=Release \
			-DFETCHCONTENT_BASE_DIR="$PWD/$B/deps" -DFETCHCONTENT_FULLY_DISCONNECTED=ON \
			-DFETCHCONTENT_SOURCE_DIR_HTTP_LIB="$PWD/$B/http" >/dev/null
		ninja -C $B/build $J xapiand
		c=$(git rev-parse --short=9 "$XREF")
		out="$SCR/bin/xapiand-XP-$c"; cp $B/build/bin/xapiand "$out"
		;;
	*) echo "unknown build $what"; exit 2 ;;
	esac
	file "$out"
	"$out" --version | head -1
done
