# Where a fresh index's first open spends its tail under load

Question (hunt row "A fresh index's first open under suite load", docs/dev/explore/loaded-suite-flakes.md item 6):
where does a fresh node's first 5-shard PUT spend its time under the suite's load, and what single change cuts
most of the tail?

## Answer

Pending: the trace jobs below.

## Method

The branch explore/xapiand/open-tail adds `src/open_trace.h`: with `XAPIAND_OPEN_TRACE` set, each mark prints a
steady-clock stamp, the thread and the stage to stderr. The marks cover the resolve's record and founding
(src/manager.cc, src/cluster/shard_map.cc), the settings follow, each pin and shard open (src/database/pool.cc,
src/database/shard.cc: engine, group open, row, election and catch-up), the write's ready point and the commit.

The probe (`~/.scratch/xapiand/open-tail/ot_probe.py`) is the loaded-suite note's open probe with the trace on: it
starts a fresh node, PUTs `/dates/1?commit` as soon as the node answers, then `/dates/2?commit`, and keeps the
marks inside the first PUT. `run_ot.sh` runs it alone, or beside E1's load (four busy loops, the stall probe and
the flake set at `ctest -j4` in rounds); `ot_stages.py` makes the table.

Jobs, at explore/xapiand/open-tail:b188ab0de:

1. T1, alone: 261225-190128-b6ebf6.
2. T2, beside E1's load: 261225-190134-7ed48a.
