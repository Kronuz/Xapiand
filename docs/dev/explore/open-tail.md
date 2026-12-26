# Where a fresh index's first open spends its tail under load

Question (hunt row "A fresh index's first open under suite load", docs/dev/explore/loaded-suite-flakes.md item 6):
where does a fresh node's first 5-shard PUT spend its time under the suite's load, and what single change cuts
most of the tail?

## Answer

No single stage grows 30x. The first PUT is one serial chain of about 40 durable steps, run on the request's task
one after another. Each step costs 1-3 ms alone and 20-200 ms under the suite's load, so the whole chain grows by
the same factor (p99 224 ms alone, 3.6 s loaded, 16x; p90 115 ms and 1.48 s, 13x). The chain has six phases, and
the largest share of the tail is not the user's index at all. It is the node-local settings index
`.xapiand/indexes`, which has the default five shards (src/index_resolver_lru.cc:646-651). A fresh node's first
PUT creates it one shard at a time, then saves six settings documents into it: one for the index and one per
shard (src/index_resolver_lru.cc:215-268). Each save pins its five shards in turn. Those two phases take 62% of
the slowest tenth of the loaded runs.

Pending: the H1 and H2 experiments (jobs below).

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

Each phase's p99 grows 14-42x, which is the per-step factor. Inside a shard's open, the per-stage p99 (the slowest
key's) under load is: the group open (src/database/shard.cc:645) 189 ms against 11 ms alone, the found's replica
entry with its sync about 60-100 ms a step, and the election and catch-up only 41 ms. The lone voter elects at
once, and the elections are not where the time goes. The slowest run (4.0 s) shows the pattern: `.xapiand/indexes`
shard 3's found and open took 322 ms, then shards 1, 2, 4 and 5 took 201, 372, 632 and 449 ms, one after another
(2.08 s in all). The dates record took 143 ms and the five founds 255 ms. The six settings saves took 955 ms, at
20-80 ms per pin and write. The five dates opens took 139 ms, and the write took 440 ms.

Three per-shard loops run in turn:

1. The local founds of a create are chained (src/cluster/shard_map.cc:947-966, `found_here` calls the next one from
   the previous one's answer).
2. The settings index's shards are created by the first writes that pin them, one pin at a time.
3. The dates shards open one pin at a time, from the handler's per-shard loops (for example
   src/database/handler.cc:2537-2549, the commit).

Jobs, at explore/xapiand/open-tail:fe93d3d15:

1. T3, H1: 261225-193901-b02d34.
2. T4, H2: 261225-193902-144e66.
