# Retired segments that linger: an uncommitted merge at the stop

A C-wiki 50k load with one Xapiand binary ends in one of two states, and which one is a race between a background
merge and the harness's stop. The files beside the head are not merged-away inputs: they are a merge's output that
no commit ever named, and the head still names the merge's eleven sources. The per-request worker CPU follows the
head's segment count, not the leftover file.

Host: Intel i9-9980HK, macOS 15.8.1. S is Xapiand:03bea35cf (strata 153f0d02, prospect 4e676ab), the binary
engine-stage-split's runs used; the load is speed-floor's driver (Xapiand:37f4fec4) on its harness
(Xapiand:ec4e6d9375da), C-wiki 50k, one shard, as every speed job loads.

## What the manifest says

`manifest_dump` reads a strata index directory's newest manifest log with strata's own reader (`files::read_log`
at the pin) and lists every file and segment id no generation names. On the 224 MB copy
(engine-stage-split's `work/S/work/wiki-S`):

| | 224 MB state | 182 MB state |
|---|---|---|
| head (generation) | seg-1..9, 11, 12 (12) | seg-3, 10, 11, 12 (13) |
| on disk, named by no generation | seg-10.sx (41 MB), seg-13.sx (39 MB) | none |
| segment ids never committed | 10 | none |

Every generation of the 224 MB log replays without seg-10: the merge of seg-1, 2, 4..9 took id 10 at seg-9's
flush, wrote its 41 MB file, and never reached a commit; seg-11 and seg-12 committed after it without it. seg-13
is the same merge again, written at 23:19 by a later query run on that directory (engine-stage-split's stamp
passes ran in place on its load): a reopen schedules it, a read-only run never commits it, and the stop leaves it.
In the 182 MB state the same merge committed (generation 13: seg-3 beside its output seg-10). The same leftover is
in query-fixed-cost's load (`work-qfc`, seg-10), indexing-throughput's sx r1, r2, r4 (seg-18) and memory-floor-wiki's
head loads (seg-18, seg-26).

## Cause

The load ends with a merge that finished, or is about to, and nothing commits it before the stop:

1. The harness never waits for S's merges. `System.settle_merges` (harness/systems.py:490 at Xapiand:ec4e6d9375da)
   polls `segments()`, which returns None for Xapiand (systems.py:486), so it returns at once; then `os.sync()` and
   SIGTERM, a second or two after the last commit.
2. Only the debounced autocommit commits a merge's output on its own: `autocommit` runs `commit` then
   `settle_merges` (src/database/shard.cc:2290-2291), and `ShardEndpoint::settle_merges` commits the output only
   once the merge has finished (src/database/shard.cc:922). The stop drops the autocommits still waiting
   (src/manager.cc:1596-1601, "closing an index commits what it has pending").
3. The close does not: the catalog's shutdown close commits only `uncommitted()` (strata
   include/strata/core/catalog_transitions.hh:505-517 at 153f0d02), which counts applied writes
   (`applied_since_commit_ != 0`, index.hh:1141), never a finished merge or its published, unsynced output (the
   sweep's close calls `commit_merge_output` first, catalog_transitions.hh:519; the shutdown's does not). Then
   `basic_index::close()` calls `end_merges()` (index_open.hh:94), which drops every job (index_merge.hh:410-417):
   a running merge is cancelled and `run_merge` removes its partial file (index_merge.hh:228-232), but a finished
   one's output is reset without reclaiming its file (`job_drop`, index.hh:2605-2612), unlike `abandon_merges()`
   (index_merge.hh:420-431), which queues it for removal.
4. Open does not reclaim it either: it keeps the leftover in its ledger and owes retention until the first commit,
   `reclaim()` or drain (index_open.hh:395); a read-only run does none, so the file survives every query run (the
   W14 probe: seg-10 is on disk before and after each).

Why it varies: which side of the stop the merge's end falls on. A merge that finished before the SIGTERM leaves its
file and the eleven-segment head (224 MB); one that finished early enough for an autocommit's `settle_merges` is
committed (182 MB, four segments); one still running at the stop is cancelled and leaves the eleven-segment head
with no file (about 184 MB, not seen in these loads). The reproducer delays only the stop and moves every load from
the first state to the second.

Reproducer: `docs/perf/retired-segments-linger/reproduce.sh` loads as the speed jobs do (closing_floor.py, the same
binary) and checks each load with `loadstate.sh`; `stopdelay.py` passes the harness's SIGTERM on to the server
DELAY seconds late.

| stop delay | loads in the 224 MB state (job) |
|---|---|
| 0 s (the speed jobs' stop) | RATE0 |
| 10 s | RATE10 |

## W14

W14_SECTION

## Fix

FIX_SECTION

## The guard

`docs/perf/retired-segments-linger/loadstate.sh DIR` checks every strata index directory under DIR (one holding a
`manifest-<g>`) against its newest log, decoded by `manifest_dump.cc` with strata's own reader: exit 0 when every
`seg-*` and `manifest-*` file is one the head names and no segment id the log allocated above a live one went
uncommitted; exit 1 listing each leftover file and each such id; 3 when a log does not read. The id check catches
the third state (a merge cancelled at the stop leaves no file, only its sources in the head and a gap in the ids).
It compiles the reader once per strata checkout against a FetchContent base (`LOADSTATE_DEPS`, default the
repository's `.deps`) into `LOADSTATE_CACHE` (default `~/.scratch/loadstate`). A speed job runs it on its load's
work directory after the load and fails, or reloads, on exit 1.

Over the data directories on this host it flags the engine-stage-split and query-fixed-cost loads, and in older
loads of the meta index (`.xapiand/indexes/strata`: seg-2.sx left, id 5 never committed) the same mechanism at a
smaller scale; master's speed-floor, memory-floor and indexing-throughput loads that settled read clean.
