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

# rows.sh -- the cluster gate's measured rows R5, R8 and R10 (docs/gates/cluster-rows.md).
#
#   rows.sh build                         this tree's xapiand at build/bin/xapiand (Ninja, RelWithDebInfo, -j4)
#   rows.sh failover [--kills 100] [...]  R5: write unavailability after a group leader's kill -9 (rows_failover.py)
#   rows.sh compare --target ... [...]    R8: ingest, search and aggregation against several clusters (rows_compare.py)
#   rows.sh groups [--groups 10000] [...] R10: a group's memory, descriptors, idle CPU and first write (rows_groups.py)
#   rows.sh reference host|linux          the final Xapian release's xapiand (REFERENCE_TAG) from its release assets
#
# The faultlab pin is run.sh's (one pin). The Python runs in its own process group with every node it starts; the
# group is killed on exit and on a signal, so no node outlives the run.
set -u

HERE="$(cd "$(dirname "$0")" && pwd)"
REPO="$(cd "$HERE/../.." && pwd)"
REFERENCE_TAG=${REFERENCE_TAG:-v1.0.0-alpha.11}
REFERENCE_URL=https://github.com/Kronuz/Xapiand/releases/download/$REFERENCE_TAG
REFERENCE_DIR=${REFERENCE_DIR:-$HOME/.scratch/xapiand/rows/$REFERENCE_TAG}

# reference host|linux: prints the path of the release's binary for that platform, fetching it once.
reference() {
	local version=${REFERENCE_TAG#v} out
	case "${1:-}" in
		host)
			out=$REFERENCE_DIR/host/xapiand
			[ -x "$out" ] && { echo "$out"; return 0; }
			local prefix bottle dir
			prefix=$(brew --prefix 2>/dev/null) || { echo "rows: the host reference needs Homebrew" >&2; return 2; }
			case "$(uname -m)" in arm64) bottle=arm64_sequoia ;; *) bottle=sequoia ;; esac
			dir=$REFERENCE_DIR/host.part
			rm -rf "$dir" && mkdir -p "$dir"
			curl -fsSL -o "$dir/bottle.tar.gz" "$REFERENCE_URL/xapiand-$version.$bottle.bottle.tar.gz" \
				&& tar -xzf "$dir/bottle.tar.gz" -C "$dir" || { echo "rows: cannot fetch the $bottle bottle" >&2; return 2; }
			local bin=$dir/xapiand/$version/bin/xapiand lib
			for lib in $(otool -L "$bin" | awk '/@@HOMEBREW_PREFIX@@/ {print $1}'); do
				[ -e "${lib/@@HOMEBREW_PREFIX@@/$prefix}" ] || { echo "rows: missing ${lib/@@HOMEBREW_PREFIX@@/$prefix} (brew install it)" >&2; return 2; }
				install_name_tool -change "$lib" "${lib/@@HOMEBREW_PREFIX@@/$prefix}" "$bin" 2>/dev/null
			done
			codesign -f -s - "$bin" 2>/dev/null
			"$bin" --version >/dev/null || { echo "rows: the relinked bottle does not run" >&2; return 2; }
			mkdir -p "$(dirname "$out")" && mv "$bin" "$out" && rm -rf "$dir" && echo "$out"
			;;
		linux)
			local arch=${REFERENCE_ARCH:-amd64}
			out=$REFERENCE_DIR/linux-$arch/xapiand
			[ -x "$out" ] && { echo "$out"; return 0; }
			local dir=$REFERENCE_DIR/linux-$arch.part
			rm -rf "$dir" && mkdir -p "$dir"
			curl -fsSL -o "$dir/xapiand.deb" "$REFERENCE_URL/xapiand_${version//-/.}_$arch.deb" \
				&& (cd "$dir" && tar -xf xapiand.deb && tar -xzf data.tar.gz ./usr/bin/xapiand && tar -xOzf control.tar.gz ./control >control) \
				|| { echo "rows: cannot fetch the $arch package" >&2; return 2; }
			head -c4 "$dir/usr/bin/xapiand" | grep -q ELF || { echo "rows: no ELF binary in the package" >&2; return 2; }
			mkdir -p "$(dirname "$out")" && mv "$dir/usr/bin/xapiand" "$out" && mv "$dir/control" "$out.control" && rm -rf "$dir"
			echo "$out"  # $out.control lists the packages a guest needs (Depends)
			;;
		*) echo "rows.sh reference host|linux" >&2; return 2 ;;
	esac
}

case "${1:-}" in
	reference) reference "${2:-}"; exit $? ;;
	build)
		log=${JOB_OUT:-$REPO/build}
		mkdir -p "$log"
		cmake -G Ninja -S "$REPO" -B "$REPO/build" -DFETCHCONTENT_BASE_DIR="$REPO/.deps" -DCMAKE_BUILD_TYPE=RelWithDebInfo -DLTO=OFF >"$log/configure.log" 2>&1 \
			|| { tail -30 "$log/configure.log"; exit 2; }
		cmake --build "$REPO/build" -j4 --target xapiand || exit 2
		exit 0
		;;
	failover) script=$HERE/rows_failover.py ;;
	compare) script=$HERE/rows_compare.py ;;
	groups) script=$HERE/rows_groups.py ;;
	*) sed -n '22,32p' "$0" | sed 's/^# \{0,1\}//'; exit 2 ;;
esac
shift

. "$REPO/harness/env.sh"
FAULTLAB_REV=$(sed -n 's/^FAULTLAB_REV=//p' "$HERE/run.sh")
FAULTLAB="$HERE/.faultlab"
if [ "$(git -C "$FAULTLAB" rev-parse HEAD 2>/dev/null)" != "$FAULTLAB_REV" ]; then
	rm -rf "$FAULTLAB"
	{ git clone -q "${FAULTLAB_REPO:-https://github.com/Kronuz/faultlab.git}" "$FAULTLAB" && git -C "$FAULTLAB" checkout -q "$FAULTLAB_REV"; } \
		|| { echo "rows.sh: cannot fetch faultlab $FAULTLAB_REV" >&2; exit 2; }
fi
export FAULTLAB_PYTHON="$FAULTLAB/python"

set -m  # the Python gets its own process group, which every node joins
"$PY" -E -s "$script" "$@" &
child=$!
set +m
reap() {
	kill -TERM -- "-$child" 2>/dev/null
	for _ in 1 2 3 4 5 6 7 8 9 10; do kill -0 -- "-$child" 2>/dev/null || return 0; sleep 0.5; done
	kill -CONT -- "-$child" 2>/dev/null
	kill -KILL -- "-$child" 2>/dev/null
	return 0
}
trap reap EXIT
trap 'exit 130' INT
trap 'exit 143' TERM HUP
wait "$child"
exit $?
