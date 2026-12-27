#!/bin/sh
# query-fixed-cost r5b (F1 fixed; the after arms at the fixed code): the architecture review's evidence round (Xapiand:6b77e9b8d, section 3), submitted once.
# Each measurement job builds its binaries and makes its clean load in --build (light), no --after, no --env; the
# exclusive window holds only the passes. Every load is master's binary through stopdelay.py, held 60 s.
#   C-wiki (gates A2): stage deltas (pb, pb2 A/A, pa) and wall (sb, sb2 A/A, sa).  C-logs: the same, stated beside.
#   TSan at the head (A4), built in its own --build.  The suite: `campaign verify query-fixed-cost`, separately.
set -eu
H=/Users/kronuz/.scratch/xapiand/query-fixed-cost
S=/Users/kronuz/code/Kronuz/Xapiand-wt/xapiand/query-fixed-cost/.scratch/xapiand/query-fixed-cost
B=$S/bin; R=$S/r5
X=/Users/kronuz/code/Kronuz/Xapiand
D=$X/.scratch/xapiand/speed-floor/data
LOGS=floor,range_time/count,range_time/search,range_size/count,range_size/search,term_range/count,term_range/search,sort_time/search,sort_size/search,agg_histogram/search,agg_terms/search,agg_stats/search
LOADER=$B/xapiand-S-3f22590d2
ref() { echo --ref CH=$X@ec4e6d9375da4b4bf19fc82881acfae0e6c0b2e0 --ref SF=$X@37f4fec423a39cef41be2dc006d75efef7b932e4; }
WALL="sb=$B/xapiand-S-3f22590d2 sb2=$B/xapiand-S-3f22590d2 sa=$B/xapiand-S-b28ed336e"
PROBE="pb=$B/xapiand-SP-2070cacf8 pb2=$B/xapiand-SP-2070cacf8 pa=$B/xapiand-SP-67eb3b1a0"
TSO=halt_on_error=1:second_deadlock_stack=1:die_after_fork=0
cd /Users/kronuz/code/Kronuz/Xapiand-wt/xapiand/query-fixed-cost
# job FOR PORT NAME CORPUS BUILDS CLASSES ARMS WHAT
job() {
	for_=$1; port=$2; name=$3; corpus=$4; builds=$5; classes=$6; arms=$7; what=$8
	set --
	[ -n "$for_" ] && set -- --for "$for_"
	cls=; [ -n "$classes" ] && cls="--classes $classes"
	# shellcheck disable=SC2046,SC2086 # ref, cls and the arms are one word per argument
	campaign job submit --quest query-fixed-cost "$@" --level exclusive --minutes 10 $(ref) \
		--build "sh $H/qfc_build4.sh at=3f22590d2 $builds && QFC_PORT=$port sh $H/stamp5.sh load $D $R/$name $corpus $D/queries/$corpus.kept.jsonl $LOADER" \
		--what "r5 $what" \
		-- env QFC_PORT=$port sh $H/stamp5.sh run $cls $R/$name $corpus $D/queries/$corpus.kept.jsonl 10 $arms
}
{
job A2 18991 stamps-wiki wiki "sp=2070cacf8 sp=67eb3b1a0" "" "$PROBE" \
	"stage deltas, C-wiki (gating): probe before-r4 2070cacf8, again (A/A), after-r5 67eb3b1a0 (a27610137 + the correctness round); held clean load"
job A2 18992 wall-wiki wiki "at=b28ed336e" "" "$WALL" \
	"wall, C-wiki (gating): master 3f22590d2, again (A/A), fixed head b28ed336e; held clean load"
job "" 18993 stamps-logs logs "sp=2070cacf8 sp=67eb3b1a0" "$LOGS" "$PROBE" \
	"stage deltas, C-logs (stated): probe before-r4, again (A/A), after-r5 (with F1 fix); held clean load"
job "" 18994 wall-logs logs "at=b28ed336e" "$LOGS" "$WALL" \
	"wall, C-logs (stated): master 3f22590d2, again (A/A), fixed head b28ed336e; held clean load"
campaign job submit --quest query-fixed-cost --for A4 --level light --cpus 4 --minutes 30 \
	--build 'cmake -G Ninja -S . -B build-tsan -DCMAKE_BUILD_TYPE=RelWithDebInfo -DBUILD_TESTS=ON -DTSAN=ON -DLTO=OFF -DFETCHCONTENT_BASE_DIR="$PWD/.deps" >/dev/null && ninja -C build-tsan -j4 xapiand_test_query_fixed_cost xapiand_test_index_delete' \
	--what "r5 TSan at the head: test_query_fixed_cost and test_index_delete (the shared read Schema, the request caches, the delete seam), built in its own --build" \
	-- sh -c "mkdir -p qfc-tsan-run && cd qfc-tsan-run && TSAN_OPTIONS=$TSO ../build-tsan/bin/xapiand_test_query_fixed_cost && TSAN_OPTIONS=$TSO ../build-tsan/bin/xapiand_test_index_delete"
} 2>&1
