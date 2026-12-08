# speed-floor: journal

State: waiting on jobs 261208-130549-06e894 261208-130551-f9771e 261208-130600-1a134e 261208-130605-c7949f 261208-130607-a5a9f5 261208-130609-a46bd7 261208-130611-8730e1 261208-130612-4ca24e 261208-130614-092576
Quest: .campaign/xapiand/quests/speed-floor.md (the lead's; never edit it)

## Doing

Dry run on macOS (lead's step, not the gate): S = this branch's code (master f43317ee5 plus campaign
commits) against X = v1.0.0-alpha.11 (Xapiand:cfc2a5b80), through the closing harness pinned at
Xapiand:ec4e6d937 (`--ref CH`), driven by `harness/closing_floor.py`. Scratch:
`~/code/Kronuz/Xapiand/.scratch/xapiand/speed-floor/` (build-S, build-X, data, smoke, dry).

Jobs: X build 261208-130549-06e894 (fresh, keep); S build 261208-130551-f9771e (quest slot);
prepare 261208-130552-edc7fa (done: C-wiki 50,000 docs / 160 queries, C-logs 200,000 / 230);
smoke 261208-130600-1a134e (light, runs 2, D8 check); strict rounds: logs 1-2 c7949f, 3-4 a5a9f5,
5 a46bd7; wiki 1-2 8730e1, 3-4 4ca24e, 5 092576.

## Next

1. When the jobs end: `python3 harness/closing_floor.py report --out <scratch>/dry`, fill
   docs/perf/speed-floor.md (table, commits, host, slice, rounds, spread, losses).
2. For each axis that misses: `run --arms S --profile N [--keep]` job, read the `sample` output,
   name the suspect at file:line.
3. `exclusive` once only if a strict range straddles a margin.

## Blocked on

Nothing.

## Evidence

Dry run only; no criterion is proved by it (the gate run is at the release candidate, after cluster).

| Criterion | Evidence |
|---|---|
| A1 | <no evidence yet> |
| A2 | <no evidence yet> |
| A3 | <no evidence yet> |
| A4 | <no evidence yet> |
| A5 | <no evidence yet> |

## Result

Pending the dry-run jobs.

## Rulings I made

- The closing harness is not on master (it is on `quest/xapiand/closing-benchmark`, Xapiand:ec4e6d937,
  blocked until after the release). Rather than copy `systems.py`, `loadtest.py` and `harness/closing/`
  (outside this quest's file set), the jobs check it out pinned with `--ref CH=ec4e6d937` and the
  driver (`harness/closing_floor.py`, in the file set) calls its tools. If the gate run wants the
  harness on master, that is the closing-benchmark quest's landing, the lead's call.
- X runs with `--solo` through a wrapper (single node, no discovery or replication ports), since S
  is single-node and the host runs other Xapiand instances; the harness passes the same options
  otherwise (`--processors 4 --shards 1`, 4 bulk clients of 1,000 documents).
- D198's "p50 and p99 on the query mix": `loadtest.py` reports p50/p99 per query class and command
  (not over the whole mix), so the table gives every class and the geometric mean of the per-class
  S/X ratios as the mix figure; each class's verdict is shown, a class that misses is a miss.
- Peak RSS is `loadtest.py`'s: the process group's RSS sampled every 250 ms over the load to
  searchable (no cgroup on macOS). Index bytes: `du`-style allocated bytes after the load settles.
- Slice: C-wiki first 50,000 articles (T1, text queries T4a), C-logs first 200,000 lines (T2, range,
  sort and aggregation queries T4b); 5 rounds, odd rounds S first.
