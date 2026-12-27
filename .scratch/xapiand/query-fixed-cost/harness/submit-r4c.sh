#!/bin/sh
# query-fixed-cost r4c: the converge ruling's measurement jobs (lead, 2026-12-26). Submit only after the design
# re-check approves. Each job builds its own binaries (--build), no --after, no --env.
#   C-logs (gating, A2): wall and stage deltas, each with its A/A, on a load loadstate.sh passes (up to 5 loads).
#   C-wiki (stated, not gating): the same on the dirty load (one load, --dirty-ok), its size and leftovers in delta.md.
set -eu
H=/Users/kronuz/.scratch/xapiand/query-fixed-cost
S=/Users/kronuz/code/Kronuz/Xapiand-wt/xapiand/query-fixed-cost/.scratch/xapiand/query-fixed-cost
B=$S/bin; R=$S/r4
X=/Users/kronuz/code/Kronuz/Xapiand
D=$X/.scratch/xapiand/speed-floor/data
LOGS=floor,range_time/count,range_time/search,range_size/count,range_size/search,term_range/count,term_range/search,sort_time/search,sort_size/search,agg_histogram/search,agg_terms/search,agg_stats/search
ref() { echo --ref CH=$X@ec4e6d9375da4b4bf19fc82881acfae0e6c0b2e0 --ref SF=$X@37f4fec423a39cef41be2dc006d75efef7b932e4; }
WALL="sb=$B/xapiand-S-3f22590d2 sb2=$B/xapiand-S-3f22590d2 sa=$B/xapiand-S-e0a942c58"
PROBE="pb=$B/xapiand-SP-2070cacf8 pb2=$B/xapiand-SP-2070cacf8 pa=$B/xapiand-SP-a27610137"
cd /Users/kronuz/code/Kronuz/Xapiand-wt/xapiand/query-fixed-cost
# shellcheck disable=SC2046,SC2086 # ref and the arms are one word per argument
{
campaign job submit --quest query-fixed-cost --for A2 --level exclusive --minutes 10 $(ref) \
	--build "sh $H/qfc_build4.sh at=3f22590d2 at=e0a942c58" \
	--what "r4c wall, C-logs (clean load): master 3f22590d2, again (A/A), head e0a942c58" \
	-- sh $H/stamp4.sh --classes $LOGS $D $R/wall4-logs logs $D/queries/logs.kept.jsonl 10 $WALL
campaign job submit --quest query-fixed-cost --for A2 --level exclusive --minutes 10 $(ref) \
	--build "sh $H/qfc_build4.sh sp=2070cacf8 sp=a27610137" \
	--what "r4c stage deltas, C-logs (clean load): probe before-r4, again (A/A), after-r4" \
	-- sh $H/stamp4.sh --classes $LOGS $D $R/stamps4-logs logs $D/queries/logs.kept.jsonl 10 $PROBE
campaign job submit --quest query-fixed-cost --level exclusive --minutes 10 $(ref) \
	--build "sh $H/qfc_build4.sh at=3f22590d2 at=e0a942c58" \
	--what "r4c wall, C-wiki (dirty load, stated): master 3f22590d2, again (A/A), head e0a942c58" \
	-- sh $H/stamp4.sh --loads 1 --dirty-ok $D $R/wall4d-wiki wiki $D/queries/wiki.kept.jsonl 10 $WALL
campaign job submit --quest query-fixed-cost --level exclusive --minutes 10 $(ref) \
	--build "sh $H/qfc_build4.sh sp=2070cacf8 sp=a27610137" \
	--what "r4c stage deltas, C-wiki (dirty load, stated): probe before-r4, again (A/A), after-r4" \
	-- sh $H/stamp4.sh --loads 1 --dirty-ok $D $R/stamps4d-wiki wiki $D/queries/wiki.kept.jsonl 10 $PROBE
} 2>&1 | grep -E "^[0-9]{6}-[0-9]{6}-[0-9a-f]{6}$|refus|error"
