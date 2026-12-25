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
DELAY seconds late. The plain binary's rate depends on the host's load, so the forcing reproducer is a probe build:
`probe_build.sh` builds 03bea35cf with `probe-debounce.patch`, where `XAPIAND_PROBE_DEBOUNCE_MS` sets every
autocommit timing; at 60 s no autocommit runs before the stop, which a 10 s delay puts after the merge's end.

| binary, stop delay | loads in the 224 MB state | job |
|---|---|---|
| S, 0 s (the speed jobs' stop) | 10 of 10 | probe 261224-233847-f64ab6 |
| S, 0 s | 5 of 10 (the other 5 merged: head seg-1 or 3, 10, 11, 12) | 261224-234912-08b3cb |
| S, 10 s | 0 of 10, both runs (186.3-187.3 MB, the merge committed) | 261224-233847-f64ab6, 261224-234912-08b3cb |
| probe, debounce 60 s, 10 s | 10 of 10 (head seg-1..9, 11, 12; seg-10.sx left; 228.9-230.0 MB) | 261225-005042-596f92 |

The 224 MB loads are 228.7-229.9 MB with seg-10.sx (40.7-41.0 MB) left and the eleven-segment head; the plain
binary's two delay-0 runs give 10 and 5 of 10, engine-stage-split's r1 one clean of one: the race's odds move with
what else the host runs.

## W14

W14 is not per-request work, and not the leftover file's. It is one merge: the reopen schedules the same merge
of the head's eleven segments again (seg-13, 39 MB, is on disk after every run on the 224 MB state), a worker of
the engine's pool runs it once, and a read-only run never commits it, so the stop leaves seg-13 beside seg-10 and
the next run does it again. Block accounting spreads that one merge's CPU over the requests that overlap it.

Probe 261224-234245-604efb (w14.sh, RUNS=100, one pass; its loads are gone, the A2 job below reruns the arms):
three arms of one binary, `dirty` (a delay-0 load as it
was left), `stripped` (the same with seg-10.sx removed: eleven segments, no leftover) and `merged` (a delay-10 load:
four segments). Client wall p50 us / server CPU ms per request, then the worker's CPU per request:

| class | dirty | stripped | merged | worker (dirty / stripped / merged) |
|---|---|---|---|---|
| floor | 141 / 0.275 | 137 / 0.266 | 130 / 0.131 | 0.146 / 0.140 / none |
| and/count | 257 / 0.428 | 232 / 0.390 | 136 / 0.135 | 0.184 / 0.166 / none |
| and/search | 523 / 0.484 | 503 / 0.500 | 405 / 0.411 | none |
| phrase/count | 230 / 0.210 | 253 / 0.220 | 150 / 0.139 | none |
| phrase/search | 331 / 0.287 | 312 / 0.302 | 208 / 0.242 | none |

1. The worker runs only in the first 1.2 s of the timed blocks (floor and and/count) and does 0.71-0.78 s of CPU in
   all: one task, not a per-request one. With engine-stage-split's RUNS=10 the whole pass (1,620 requests) fits
   inside that merge, so every class carried a share (0.13-0.48 ms per request).
2. `stripped` costs what `dirty` costs: removing the leftover file changes nothing. The cost is the eleven-segment
   head, which both share.
3. After the merge ends the requests still pay for eleven segments: reactor CPU 0.210 against 0.139 ms on
   phrase/count, wall 230 against 150 us. The finished merge is published only by a refresh or a commit, and a
   read-only run does neither.

The measurement (strict job 261225-015826-e85d1d, w14.sh at engine-stage-split's RUNS=10, two passes): `dirty` is
a load the probe reproducer forced (261225-005811-b09629's first), `stripped` the same without seg-10.sx, `merged`
the plain binary's first delay-10 s load (261225-005808-f3838e); every arm is queried by S itself. Server CPU ms per
request (each pass), and the workers' sum:

| class | dirty | stripped | merged | worker (dirty / stripped / merged) |
|---|---|---|---|---|
| floor | 0.268 (0.265, 0.271) | 0.227 (0.227, 0.228) | 0.120 (0.128, 0.111) | 0.142 / 0.120 / none |
| and/count | 0.427 (0.380, 0.475) | 0.423 (0.390, 0.457) | 0.144 (0.152, 0.135) | 0.221 / 0.218 / none |
| and/search | 0.884 (0.860, 0.908) | 0.921 (0.823, 1.019) | 0.470 (0.428, 0.513) | 0.463 / 0.482 / none |
| phrase/count | 0.485 (0.466, 0.503) | 0.476 (0.420, 0.533) | 0.137 (0.140, 0.135) | 0.252 / 0.249 / none |
| phrase/search | 0.574 (0.572, 0.577) | 0.576 (0.563, 0.590) | 0.266 (0.252, 0.279) | 0.289 / 0.290 / none |

At RUNS=10 the 1,620 timed requests take about half a second, all inside the merge: one worker per pass (W14 and
W15, or W12 and W14) does about the pass's wall in CPU, and the reactor pays the eleven segments too. That is
engine-stage-split's 0.13-0.48 ms per request: one merge's share, bounded by the wall it overlaps, not work each
request does. `stripped` costs what `dirty` costs (the file adds nothing); on the merged load of the same binary the
worker is gone. A first run (261225-005813-049c09) drew its `dirty` arm from the plain run's first delay-0 load,
which the race made a merged one: its three merged arms read alike (0.114-0.454 ms, no worker), an A/A.

The worker's stack (261224-234741-07a12f, macOS `sample` from the listen for 4 s, `dirty` arm, again in
261225-015827-f6a2d6 on the forced load; 1,167 of its
2,719 samples busy, the rest idle in the pool's wait):

```text
WorkPool::turn -> strata::work_pool_executor::item::invoke
  -> basic_index<...>::schedule(...)::lambda            (strata index_merge.hh:168, the merge job posted)
     -> run_merge                                        (index_merge.hh:173)
        -> strata::detail::merge_layout<prospect::inverted_plugin, keys, stored, values>   (index_merge.hh:215)
           -> prospect::inverted_plugin::merge -> positions_reader::read ...
```

The same in the `stripped` arm. Which call schedules the merge after a reopen with no write (auto_merge is on,
src/engine/strata/shard.cc:173; `maybe_merge` runs from flush, commit and seal) is not traced here; it does not
change the cause.

## Fix

A quest of its own, `merges-settle-at-stop` (risk: high, it changes what a close and an open delete):

1. strata (`include/strata/core/catalog_transitions.hh`, `index_open.hh`, `index_merge.hh`, `index_storage.hh`,
   their tests): the shutdown close settles merges as the sweep's close does: `check_in()` to publish the finished
   ones and `commit_merge_output` (a revision-free commit, C25) before `close()`; `close()` ends a finished,
   unpublished job as `abandon_merges()` does (its output queued and removed), so no close leaves a file no head
   names; a merge still running is cancelled (its file removed, as now): the stop does not wait for merges.
2. strata, open: a file no kept generation names is removed after the open without waiting for a commit, a
   `reclaim()` or a drain (index_open.hh:395 keeps `retain_owed_` until one; a read-only process never pays it).
   This is how directories already in this state heal: yes, open must reclaim them, since every data directory
   loaded before the fix holds one (seg-10 here, seg-18 and seg-26 in older loads), and reads alone never free it.
   The durable-head rule (D4: a file the open's head dropped leaves only once that head is durable) still holds:
   the files in question are named by no generation at all.
3. Xapiand: no change of its own is needed once (1) holds; the comment at src/manager.cc:1596 becomes true. Its pin
   bump to the fixed strata, and `tests/` coverage of a stop right after a load (the reproducer as a test).
4. The harness (speed-floor's driver and the closing harness): `Xapiand.segments()` reports the head's segment
   count (loadstate's reader, or an info field), so `settle_merges` waits for S's merges before the stop, as C7
   asks; until then every speed job runs `loadstate.sh` after its load and refuses exit 1.

Criteria for it:

- A test that fails without (1): an index with a finished, unpublished merge, closed by the catalog's shutdown,
  reopens with the merge's output in its head and no file the head does not name.
- A test that fails without (2): a directory holding a segment file no generation names, opened, read and closed,
  holds no such file.
- A test that a merge running at the shutdown is cancelled: no file left, its sources still the head.
- reproduce.sh at stop delay 0, with the fixed binary: 0 of 10 loads leave a leftover or an uncommitted merge
  (with (4): every load's head is the merged one).
- The W14 probe on a delay-0 load with the fixed binary: no worker CPU in the timed blocks.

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
