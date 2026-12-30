# Where a fresh index's first open spends its tail under load

Question (hunt row "A fresh index's first open under suite load", docs/dev/explore/loaded-suite-flakes.md item 6):
where does a fresh node's first 5-shard PUT spend its time under the suite's load, and what single change cuts
most of the tail?

## Answer

No single stage grows 30x. The first PUT is one serial chain of about 40 steps, run on the request's task one after
another. Each step's median barely moves under load, but its p99 grows from 6-10 ms to 60-190 ms, and 40 of them in
a row turn that into seconds: the PUT's p90 grows 13x (115 ms to 1.48 s) and its p99 16x (224 ms to 3.6 s). The
costliest step is the group open (src/database/shard.cc:637 at master, `group_->group.open_blocking()`): p99 11 ms
alone and 143-189 ms loaded, ten times per PUT.

The cause of the per-step stall is CPU contention, not the disk. Ten busy loops alone, with no suite and no other
node's syncs, reproduce the tail (p99 9.3 s) while barrier syncs stay within 107 ms. The open's steps hop between
the request's task, the work pool, the group's loop and the journal. The likely reading, not timed hop by hop
here, is that each hop waits for a core at nice 19 beside the busy loops.

The largest share of the chain is not the user's index. It is the node-local settings index `.xapiand/indexes`,
which has the default five shards (src/index_resolver_lru.cc:646-651). A fresh node's first PUT creates it one
shard at a time, then saves six settings documents into it: one for the index and one per shard
(src/index_resolver_lru.cc:215-268). Each save pins all five shards in turn. Those two phases take 62% of the
slowest tenth of the loaded runs.

The single change this note recommends is a one-shard `.xapiand/indexes`. Under the same load it cut the first
PUT's median by 36-38% and its p90 by up to 30%. It did not cut the extreme tail in 66-96 runs. What cuts the tail
is a shorter chain: a create's per-shard founds and opens fanned out instead of chained (below). That change is
not measured here.

## Method

The branch explore/xapiand/open-tail adds `src/open_trace.h`. With `XAPIAND_OPEN_TRACE` set, each mark prints a
steady-clock stamp, the thread and the stage to stderr. The marks cover:

- The resolve's record and founding (src/manager.cc, src/cluster/shard_map.cc).
- Each pin and shard open (src/database/pool.cc, src/database/shard.cc): the found's marker, pending entry and
  syncs, the engine, the group open, the row, and the election and catch-up.
- The write's ready point and proposal.

The probe (`~/.scratch/xapiand/open-tail/ot_probe.py`) is the loaded-suite note's open probe with the trace on. It
starts a fresh node, PUTs `/dates/1?commit` as soon as the node answers, then `/dates/2?commit`, and keeps the
marks inside the first PUT. Its clock is CLOCK_MONOTONIC_RAW, which is libc++'s steady_clock on macOS. `run_ot.sh`
runs the probe alone or beside E1's load: four busy loops, the stall probe and the flake set at `ctest -j4` in
rounds. `ot_stages.py` makes the per-stage table, and `ot_phases.py` makes the phase table.

Jobs, at explore/xapiand/open-tail:b188ab0de:

1. T1, alone: 261225-190128-b6ebf6. 155 runs, host load mean 3.2 (other campaign jobs), worst sleep lateness
   10 ms, worst barrier sync 56 ms.
2. T2, beside E1's load: 261225-190134-7ed48a. 264 runs over 31 suite rounds, load mean 9.2 and max 13.3, worst
   sleep lateness 24 ms, worst barrier sync 248 ms. Every first PUT answered 204.

## Results

The phases follow one another on the request's task, so their times add up to the PUT's:

| phase (ms) | T1 alone p50 / p99 / max | T2 loaded p50 / p90 / p99 / max | of T2's p90+ runs |
|---|---|---|---|
| 1. settings index created (5 shards, in turn) | 30 / 116 / 145 | 56 / 633 / 1667 / 2081 | 32% |
| 2. dates record at the root | 1.5 / 8.7 / 9.1 | 2.2 / 8.5 / 120 / 143 | 2% |
| 3. dates founding (5 local founds, in turn) | 6.2 / 14 / 56 | 8.4 / 88 / 576 / 1150 | 11% |
| 4. settings documents saved (6 updates) | 22 / 68 / 126 | 28 / 348 / 1555 / 1837 | 30% |
| 5. dates shards opened (5, in turn) | 22 / 35 / 36 | 27 / 204 / 821 / 940 | 18% |
| 6. document written | 10 / 27 / 30 | 14 / 82 / 440 / 779 | 7% |
| first PUT total | 95 / 224 / 230 | 186 / 1480 / 3596 / 4015 | 100% |

Each phase's p99 grows 14-42x. Per step (every shard of both indexes, T1 against T2):

| step (ms) | alone p50 / p99 | loaded p50 / p90 / p99 |
|---|---|---|
| group open (src/database/shard.cc:637) | 2.2 / 9.6 | 3.1 / 29.5 / 143 |
| found's replica entry and sync (src/database/pool.cc:1370) | 0.5 / 6.3 | 0.7 / 2.6 / 59.5 |
| found's lock to marker written (src/database/pool.cc:1299-1366) | 0.3 / 0.6 | 0.4 / 1.0 / 57.2 |
| engine create, settings index | 0.9 / 6.8 | 1.2 / 8.6 / 81.7 |
| pin to the open's start, dates | 1.6 / 8.1 | 2.2 / 24.3 / 150 |
| write's proposal | 1.2 / 7.9 | 1.7 / 4.9 / 74.4 |

The median barely moves, so the tail is not a slower disk or a slower step. It is a 10% chance per step of a
30-190 ms stall, about 40 steps in a row. The election and catch-up stay small (p99 41 ms loaded): a lone voter
elects at once (consensus core.h, `lone_voter()`), and the elections are not where the time goes. The slowest run (4.0 s) shows the pattern: `.xapiand/indexes`
shard 3's found and open took 322 ms, then shards 1, 2, 4 and 5 took 201, 372, 632 and 449 ms, one after another
(2.08 s in all). The dates record took 143 ms and the five founds 255 ms. The six settings saves took 955 ms, at
20-80 ms per pin and write. The five dates opens took 139 ms, and the write took 440 ms.

Three per-shard loops run in turn:

1. The local founds of a create are chained (src/cluster/shard_map.cc:947-966, `found_here` calls the next one from
   the previous one's answer).
2. The settings index's shards are created by the first writes that pin them, one pin at a time.
3. The dates shards open one pin at a time, from the handler's per-shard loops (for example
   src/database/handler.cc:2537-2549, the commit).

## Experiments

Both jobs ran at explore/xapiand/open-tail:fe93d3d15, which adds `XAPIAND_OPEN_SETTINGS_ONE_SHARD`. That switch
gives `.xapiand/indexes` one shard (src/index_resolver_lru.cc:648 on the branch). The probe sets it on odd runs, so
each job is an A/B under one load.

H1: the settings index's five shards are the largest share of the chain, and one shard removes most of it. T3,
job 261225-193901-b02d34, ran beside E1's load for 20 min: 24 suite rounds, load mean 11.2 and max 21.0 (heavier
than T2: other campaign jobs ran too), worst sleep lateness 36 ms, worst sync 132 ms. Base run 2 answered the
open-deadline 503 at 8.06 s, the hunt row's symptom.

| first PUT (ms) | base, 96 runs | one shard, 96 runs |
|---|---|---|
| p50 | 916 | 586 (-36%) |
| p90 | 3585 | 2494 (-30%) |
| p99 (the max at this count) | 5721, plus the 503 at 8061 | 10032 |
| phase 1, settings index created, p90 | 1472 | 458 |

H1 holds for the bulk and fails for the extreme tail. Phase 1 drops by two thirds, the median by a third, and the
p90 by 30%. The slowest one-shard run still took 10 s: its dates opens and its write's commit turn took 4.1 s
between them (one 1.9 s gap between two commit marks). Fewer steps leave fewer stalls, but one long stall
anywhere in the chain still makes the tail.

H2: the per-step stall is the other nodes' syncs on the shared disk, so a CPU-only load does not make the tail. T4,
job 261225-193902-144e66, ran beside 10 busy loops and nothing else for 10 min: no suite and no other xapiand. Load
mean was 14.0 and max 17.5, worst sleep lateness 20 ms, worst sync 107 ms.

| first PUT (ms) | base, 67 runs | one shard, 66 runs |
|---|---|---|
| p50 | 193 | 120 (-38%) |
| p90 | 1244 | 1346 (+8%) |
| p99 (the max) | 9251 | 6097 |

H2 is refuted. Busy loops alone make the same tail, with the same stall-per-step shape (group opens of 175-240 ms,
commit turns of 300-420 ms) and syncs within 107 ms. The stall is the CPU: each hop of the open between threads
waits for a core. That also explains the loaded-suite note's earlier probes, which passed beside four busy loops:
four loops on 16 cores leave cores free, and ten do not.

## Recommended change

1. Give `.xapiand/indexes` one shard (src/index_resolver_lru.cc:646-651). It is node-local, holds one small
   document per index and shard, and is never searched at scale. One shard removes four founds and opens and five
   of the six settings saves from every fresh node's first PUT. Measured: the median falls 36-38% under load, and
   the p90 falls up to 30%. The cost is a format change for existing data directories, whose five-shard registry
   would have to be read or migrated. Formats stay open until the first release.
2. For the tail itself, fan out the chain's per-shard steps: the create's local founds
   (src/cluster/shard_map.cc:947-966, each started from the previous one's answer), and the handler's per-shard
   pins (src/database/handler.cc:2537-2549 and its siblings). Five shards' stalls then overlap instead of adding
   up. That is a quest of its own and is not measured here.
3. The 503 resend (loaded-suite-flakes H1) stays necessary. Neither change bounds the chain under a saturated
   CPU.

The instrumentation (`src/open_trace.h` and its marks) and the switch stay on the branch only. The scripts are in
`~/.scratch/xapiand/open-tail/`: `ot_probe.py`, `run_ot.sh`, `ot_stages.py` and `ot_phases.py`.
