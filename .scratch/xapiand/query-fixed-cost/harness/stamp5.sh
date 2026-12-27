#!/bin/sh
# query-fixed-cost r5 (architecture review Xapiand:6b77e9b8d, section 3): the before/after arms on one clean load.
#   stamp5.sh load DATA OUT CORPUS QUERIES BINARY
#     Loads CORPUS with BINARY through retired-segments-linger's stopdelay.py, the server's stop QFC_STOPDELAY (60) s
#     after the harness's so the load's merges commit (engine-stage-split's load_clean), at most 3 loads. The gate is
#     loadstate.sh, unchanged, exit 0 on the whole data directory; none clean ends the job (exit 3) with no run.
#     The load goes to OUT/load, its generation and head per strata directory to OUT/head.txt. Run in --build.
#   stamp5.sh run [--classes LIST] OUT CORPUS QUERIES RUNS NAME=BINARY...
#     Checks OUT/load again (exit 0, the same head), then runs the arms in four passes (as named, reversed, shifted by
#     one, that reversed), every arm on an APFS clone of OUT/load. After each arm's stop its clone must pass
#     loadstate.sh (the whole directory) with the corpus index's generation and head as loaded: an arm that merged or
#     left a file ends the job (exit 4).
#     delta4.py reads the passes into OUT/delta.md, headed by the load's verdict and each binary's sha256.
set -eu
here=/Users/kronuz/code/Kronuz/Xapiand-wt/xapiand/query-fixed-cost/.scratch/xapiand/query-fixed-cost
mine=$(cd "$(dirname "$0")" && pwd)
rsl=$(pwd)/docs/perf/retired-segments-linger
export LOADSTATE_DEPS="${LOADSTATE_DEPS:-$(pwd)/.deps}"

# heads DIR: the corpus index's generation, docs and head (loadstate.sh's lines, sizes dropped). The corpus index
# only: the node's root records commit at every start (7 -> 9 docs on a clone), alike on every arm's fresh clone
heads() {
	sh "$rsl/loadstate.sh" "$1" 2>&1 | sed "s|^$1/||" | awk -v d="data/$corpus/strata:" '$1 == d { p = 1; print; next } /^  head names:/ && p { print; p = 0 }' |
		sed -E 's/: manifest-[0-9]+ [0-9]+ bytes, (generation [0-9]+) \([0-9]+ edits\), next_segment [0-9]+, ([0-9]+ docs)/: \1, \2/'
}

# check DIR WHAT: loadstate.sh exit 0 on DIR and its corpus index's head equal to the load's; else exit 4
check() {
	rc=0
	sh "$rsl/loadstate.sh" "$1" > "$OUT/check.txt" 2>&1 || rc=$?
	heads "$1" > "$OUT/check-head.txt"
	if [ $rc -ne 0 ] || ! cmp -s "$OUT/head.txt" "$OUT/check-head.txt"; then
		echo "stamp5: $2: loadstate exit $rc, or its head moved from the load's:"
		cat "$OUT/check.txt"
		diff "$OUT/head.txt" "$OUT/check-head.txt" || true
		exit 4
	fi
	echo "stamp5: $2: loadstate exit 0, the load's generation and head ($(du -sk "$1" | awk '{printf "%.1f MB", $1 / 1024}'))"
}

mode=$1; shift
case $mode in
load)
	D=$1; OUT=$2; corpus=$3; QS=$4; bin=$5
	case $corpus in wiki) limit=50000 ;; logs) limit=200000 ;; esac
	rm -rf "$OUT"; mkdir -p "$OUT"
	shasum -a 256 "$bin" "$rsl/stopdelay.py" "$rsl/loadstate.sh"
	: > "$OUT/load.txt"
	for try in 1 2 3; do
		rm -rf "$OUT/S" "$OUT/load"
		STOPDELAY_BIN=$bin STOPDELAY_S=${QFC_STOPDELAY:-60} python3 "$JOB_REF_SF/harness/closing_floor.py" run \
			--harness "$JOB_REF_CH/harness" --data "$D" --s "$rsl/stopdelay.py" --x "$bin" --out "$OUT/S" \
			--corpus "$corpus" --limit $limit --arms S --queries "$QS" --port "${QFC_PORT:-18997}" --rounds 91 --runs 0
		mv "$OUT/S/work/$corpus-S" "$OUT/load"
		rc=0
		sh "$rsl/loadstate.sh" -v "$OUT/load" > "$OUT/load-$try.txt" 2>&1 || rc=$?
		size=$(du -sk "$OUT/load" | awk '{printf "%.1f MB", $1 / 1024}')
		{ echo "load $try: $size, loadstate exit $rc (stop held ${QFC_STOPDELAY:-60} s)"; sed 's/^/  /' "$OUT/load-$try.txt"; } >> "$OUT/load.txt"
		if [ $rc -eq 0 ]; then
			heads "$OUT/load" > "$OUT/head.txt"
			[ -s "$OUT/head.txt" ] || { echo "stamp5: no data/$corpus/strata in the load"; exit 2; }
			echo "clean load (loadstate exit 0) at try $try of 3, $size, stop held ${QFC_STOPDELAY:-60} s, loaded by $(shasum -a 256 "$bin" | cut -c1-16)" > "$OUT/verdict.txt"
			rm -rf "$OUT/S"
			cat "$OUT/load.txt" "$OUT/head.txt" "$OUT/verdict.txt"
			exit 0
		fi
		[ $rc -eq 1 ] || break
	done
	cat "$OUT/load.txt"
	echo "stamp5: no clean load in 3 tries (last loadstate exit $rc): no run"
	rm -rf "$OUT/S" "$OUT/load"
	exit 3
	;;
run)
	if [ "${1:-}" = --classes ]; then QFC_CLASSES=$2; export QFC_CLASSES; shift 2; fi
	OUT=$1; corpus=$2; QS=$3; RUNS=$4; shift 4
	[ -f "$OUT/head.txt" ] || { echo "stamp5: no clean load in $OUT (run stamp5.sh load in --build)"; exit 3; }
	check "$OUT/load" "the load before the passes"
	lat=$(pwd)/harness/latency
	client="$OUT/latstamp"
	${CC:-cc} -std=c11 -O2 -Wall -Wextra -Werror -o "$client" "$here/latstamp.c"
	names=; : > "$OUT/binaries.txt"
	for arm in "$@"; do
		name=${arm%%=*}; bin=${arm#*=}
		file "$bin"
		echo "$name $(shasum -a 256 "$bin")" >> "$OUT/binaries.txt"
		echo "$bin" > "$OUT/$name.bin"
		names="$names $name"
	done
	cat "$OUT/binaries.txt"
	a=${names# }
	rev=$(for x in $a; do echo "$x"; done | tail -r | tr '\n' ' ')
	first=${a%% *}
	shifted="${a#* } $first"
	rshift=$(for x in $shifted; do echo "$x"; done | tail -r | tr '\n' ' ')
	for pass in "a:$a" "b:$rev" "c:$shifted" "d:$rshift"; do
		p=${pass%%:*}
		for name in ${pass#*:}; do
			run=$(cat "$OUT/$name.bin")
			st=
			case $name in p*) st=$OUT/$name-$p.stamps ;; esac
			rm -rf "$OUT/clone"; cp -cR "$OUT/load" "$OUT/clone"
			python3 "$here/stamprun.py" "$JOB_REF_CH/harness" "$JOB_REF_SF" "$lat" "$client" "$run" "$OUT/clone" "${QFC_PORT:-18997}" \
				"$corpus" "$QS" "$RUNS" "$OUT/$name-$p.json" $st
			check "$OUT/clone" "pass $p arm $name's clone after its stop"
		done
	done
	rm -rf "$OUT/clone"
	{
		echo "Load: $(cat "$OUT/verdict.txt"); every arm's clone passed loadstate.sh after its stop with the load's head."
		echo
		echo "Binaries (sha256):"; echo; sed 's/^/    /' "$OUT/binaries.txt"; echo
		python3 "$mine/delta4.py" "$OUT"
	} > "$OUT/delta.md" || echo "delta4.py failed (the passes are in $OUT)"
	cat "$OUT/delta.md"
	;;
*) echo "usage: stamp5.sh load|run ..."; exit 2 ;;
esac
