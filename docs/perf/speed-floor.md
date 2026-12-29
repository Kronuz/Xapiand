# speed-floor: Xapiand on strata against the final Xapian-only release

> Status: CURRENT (2026-12-29) dry run 2 of quest `speed-floor` on macOS at master, judged by D235 (latency at most
> 1.0x X) and D243 (peak physical footprint, RSS reported). Not the gate: that run is at the release candidate, on
> macOS and a local Linux VM, `exclusive` where a range straddles. Dry run 1 (2026-12-08, below) is superseded: older
> code, D198's 0.8 latency margin and sampled RSS as the memory axis.

## Standing at master (dry run 2, 2026-12-29)

### What ran

- **S**: Xapiand:b0df74f65, origin/master Xapiand:1aeb91c06 merged into the quest branch (Xapiand:8f491e031) plus the
  driver change; `src/` equals master's. Release, AppleClang, `-G Ninja`, x86_64 (`file`), sha256 fd64630077e3,
  prints `1.0.0-alpha.10` (job 261229-125845-a503ce). **X**: v1.0.0-alpha.11, Xapiand:cfc2a5b80, dry run 1's
  binary (job 261208-130549-06e894), sha256 dc1447f74b0b.
- **Harness**: unchanged from dry run 1 (closing harness at Xapiand:ec4e6d937 by `--ref CH`, `harness/closing_floor.py`,
  `--processors 4 --shards 1`, 4 senders of 1,000 documents, X `--solo`, latency at concurrency 1, 1 warm pass and 3
  timed runs per query, as search and as count). Corpus slices: C-wiki 50,000 articles, C-logs 200,000 lines.
- **Peak memory (D243)**: the driver's sampler (Xapiand:b0df74f65) reads the server's
  `ri_lifetime_max_phys_footprint` (`proc_pid_rusage`, `RUSAGE_INFO_V4`) when every document is searchable, so the
  peak covers start, load and commit; on Linux the server runs in its own `systemd-run --user --scope` and the
  harness reads its cgroup's `memory.peak` (not exercised here). Peak RSS beside it: the process group sampled every
  250 ms on macOS, VmHWM on Linux. Each arm's run is asserted a row: every document searchable, the platform's memory
  source, non-zero readings, one server process.
- **Queries**: the D8-agreed sets, refreshed by the smoke (job 261229-125856-a5ea5d): C-wiki 146 of 160 (the same 14
  phrase queries X over-matches), C-logs 230 of 230.
- **Rounds**: one `strict` job per corpus, S first: C-logs 261229-143741-feff4a, C-wiki 261229-143742-15a766. Host:
  Intel Core i9-9980HK (8 cores, 16 threads), 32 GiB, macOS 15.8.1, APFS, shared with other agents' light jobs (load
  averages 3.9-4.0 at the rounds' starts, falling from 14-19). One round per corpus: a ratio near 1.0 is not
  resolved by this run.

### Result

| Criterion | C-wiki 50,000 | C-logs 200,000 | Standing |
|---|---|---|---|
| A1 documents/s to searchable, S/X at least 1.25 | 12,071 vs 2,604: **4.64x faster** | 35,111 vs 8,290: **4.24x faster** | meets |
| A2 p50, geometric mean of the classes, at most 1.0 | 0.739 (1.35x faster) | 0.286 (3.5x faster) | meets |
| A2 p99, geometric mean of the classes, at most 1.0 | 0.396 (2.5x faster) | 0.492 (2.0x faster) | meets |
| A2 classes over 1.0 | phrase/count p50 1.36, phrase/search p50 1.34 | none | **C-wiki phrase p50 misses** |
| A3 peak physical footprint, at most 1.0 | 161.9 vs 129.4 MiB: **1.25 (25% more)** | 147.8 vs 144.0 MiB: 1.03 (2.6% more) | **misses** (C-logs unresolved) |
| A3 index bytes, at most 1.0 | 219.9 vs 375.9 MB: 0.585 (41% smaller) | 221.9 vs 292.3 MB: 0.759 (24% smaller) | meets |
| Peak RSS (reported) | 433.7 vs 370.3 MiB: 1.17 | 398.0 vs 354.2 MiB: 1.12 | - |

The smoke's light runs (job 261229-125856-a5ea5d, shared host, not a result) agree on direction: footprint C-wiki S
180.2 vs X 137.7 MiB (1.31), C-logs 175.0 vs 101.1 (1.73); X's own C-logs reading moved from 101.1 to 144.0 MiB
between the two jobs, so C-logs' 1.03 is inside X's spread and needs the gate's rounds.

Against dry run 1 (2026-12-08): S indexes 1.29x (C-wiki) and 1.55x (C-logs) faster than it did; every C-logs range
and term-with-range class that missed now meets (counts 0.31-0.82); C-wiki's `and` now meets (p50 0.88-0.90).
S's index bytes grew 15% on C-wiki (219.9 against 191.4 MB; still 41% smaller than X).

### What misses, and the measured suspect

1. **A3 peak footprint, C-wiki: 25% more than X (32.5 MiB).** Suspect, measured: the indexing-throughput change S7
   (landed 2026-12-24) replaced the per-request checkpoint with the group log's pressure checkpoint at
   `LOG_BYTES / 2` = 8 MiB placed (src/database/shard_group.cc `propose_entry`, `ShardGroup::pressed`), for 1.087x
   (C-wiki) and 1.228x (C-logs) documents/s at an 11.4% and 33.5% higher transient peak, about 30 MiB per written
   shard: the write buffer and the group log's entries held until the cut (docs/perf/indexing-restructure.md, "What
   the peak holds, and its bound", jobs 261223-063815-1fc3d0, 261223-074624-eb3a74, 261223-091833-aef7cf). That
   trade was taken with the peak level with X (1.009 and 1.064); memory-floor's 8 MiB pending bound had put C-wiki
   at 0.906 of X the day before (docs/perf/memory-floor.md, "Fix 2 at 8 MiB").
   The rest came after S7 landed. A/B of S at master against S at indexing-throughput's landing (Xapiand:e5864abe0,
   build 261229-152551-8e845b), C-wiki load only, 3 rounds rotated, one light job (261229-152617-0517e3,
   `harness/bench/footprint_ab.sh`): peak footprint master 167.7, 176.1, 175.2 MiB (median 175.2) against e5864abe0's
   152.4, 148.2, 144.2 (148.2), so master holds **18% more (27 MiB), the ranges disjoint**; it also indexes 1.15x
   faster (8,283 against 7,183 docs/s, shared host) and leaves 14% more index bytes (218.4 against 191.0 MB, dry run
   2's 219.9 against dry run 1's 191.4). Between the two, the indexing path changed in quest indexing-allocations
   (S2-S5: the prepared document in its generation's region, field names and values in the document's resource, the
   strata b0d2321f / prospect 0113374 pins) and in log-full-turn (every replica owes a checkpoint past half its
   log's bound): the next bisect is between those, not run here. So of C-wiki's 32.5 MiB over X, about 27 MiB is
   post-S7 and the rest S7's bound (e5864abe0 at 148.2 MiB is 1.15x the 129.4 X read in dry run 2's round).
2. **A2, C-wiki phrase p50: 36% (count) and 34% (search) slower than X**, 0.389 vs 0.286 ms and 0.457 vs 0.340 ms;
   phrase p99 meets (0.92, 0.87). One round, and X read faster here than in every earlier round (dry run 1: 0.350
   and 0.409 ms; query-floor-wiki's final: 0.352 and 0.403), while S's own phrase A/A moves up to 76-99% in a round
   (docs/perf/query-floor-wiki.md, "Before against after"): the gate's `exclusive` rounds decide it. Suspect,
   measured: S's per-request fixed cost, not the engine (prospect's phrase work costs no more than X's match);
   on phrase S pays libmalloc's medium-zone `madvise` that X never pays, on freeing the request body's 64 KiB
   rapidjson pool chunk and the search response's MsgPack body (query-floor-wiki.md, "p8", job ending b009c9;
   change 5, the DOM in the decode's frame, read no win and was reverted).

### Open for the gate run

1. The closing harness is still not on master (`systems.py`, `harness/closing/` are on `quest/xapiand/closing-benchmark`);
   the driver checks it out at Xapiand:ec4e6d937. Its sort body and the phrase disagreement stand as in dry run 1.
2. The Linux memory path (`systemd-run --user --scope`, cgroup `memory.peak`, VmHWM) is written but not yet run: the
   gate's first Linux smoke asserts it (`memory_source` must read `cgroup`).
3. Five rounds per corpus, `exclusive` for C-wiki phrase and C-logs footprint, whose ratios sit near the margin or
   inside X's own spread.

### Every class

#### C-wiki, round 1

| Metric | S median (range) | X median (range) | S/X median (range) | Margin | Verdict |
|---|---|---|---|---|---|
| disk_bytes | 2.199e+08 (-) | 3.759e+08 (-) | 0.585 (-) | <= 1.0 | meets |
| docs_per_sec | 1.207e+04 (-) | 2604 (-) | 4.636 (-) | >= 1.25 | meets |
| p50:and/count | 0.3211 (-) | 0.3668 (-) | 0.875 (-) | <= 1.0 | meets |
| p50:and/search | 0.4931 (-) | 0.551 (-) | 0.895 (-) | <= 1.0 | meets |
| p50:or/count | 0.4272 (-) | 0.8029 (-) | 0.532 (-) | <= 1.0 | meets |
| p50:or/search | 0.7971 (-) | 1.629 (-) | 0.489 (-) | <= 1.0 | meets |
| p50:phrase/count | 0.3894 (-) | 0.2859 (-) | 1.362 (-) | <= 1.0 | **misses** |
| p50:phrase/search | 0.4573 (-) | 0.3402 (-) | 1.344 (-) | <= 1.0 | **misses** |
| p50:term/count | 0.2492 (-) | 0.5607 (-) | 0.444 (-) | <= 1.0 | meets |
| p50:term/search | 0.4902 (-) | 0.9111 (-) | 0.538 (-) | <= 1.0 | meets |
| p99:and/count | 0.5642 (-) | 1.303 (-) | 0.433 (-) | <= 1.0 | meets |
| p99:and/search | 1.218 (-) | 1.96 (-) | 0.621 (-) | <= 1.0 | meets |
| p99:or/count | 0.671 (-) | 3.856 (-) | 0.174 (-) | <= 1.0 | meets |
| p99:or/search | 1.243 (-) | 11.78 (-) | 0.106 (-) | <= 1.0 | meets |
| p99:phrase/count | 0.5691 (-) | 0.6156 (-) | 0.924 (-) | <= 1.0 | meets |
| p99:phrase/search | 0.7196 (-) | 0.825 (-) | 0.872 (-) | <= 1.0 | meets |
| p99:term/count | 0.4379 (-) | 1.015 (-) | 0.431 (-) | <= 1.0 | meets |
| p99:term/search | 0.7499 (-) | 2.113 (-) | 0.355 (-) | <= 1.0 | meets |
| peak_memory | 1.698e+08 (-) | 1.356e+08 (-) | 1.252 (-) | <= 1.0 | **misses** |
| peak_rss | 4.548e+08 (-) | 3.883e+08 (-) | 1.171 (-) | - | reported |
| p50:mix (geomean of classes) | - | - | 0.739 (-) | <= 1.0 | meets |
| p99:mix (geomean of classes) | - | - | 0.396 (-) | <= 1.0 | meets |

#### C-logs, round 1

| Metric | S median (range) | X median (range) | S/X median (range) | Margin | Verdict |
|---|---|---|---|---|---|
| disk_bytes | 2.219e+08 (-) | 2.923e+08 (-) | 0.759 (-) | <= 1.0 | meets |
| docs_per_sec | 3.511e+04 (-) | 8290 (-) | 4.235 (-) | >= 1.25 | meets |
| p50:agg_histogram/search | 70.44 (-) | 138.1 (-) | 0.510 (-) | <= 1.0 | meets |
| p50:agg_stats/search | 65.29 (-) | 80.94 (-) | 0.807 (-) | <= 1.0 | meets |
| p50:agg_terms/search | 76.92 (-) | 103.3 (-) | 0.744 (-) | <= 1.0 | meets |
| p50:range_size/count | 6.654 (-) | 10.37 (-) | 0.642 (-) | <= 1.0 | meets |
| p50:range_size/search | 11.75 (-) | 18.3 (-) | 0.642 (-) | <= 1.0 | meets |
| p50:range_time/count | 6.265 (-) | 9.161 (-) | 0.684 (-) | <= 1.0 | meets |
| p50:range_time/search | 10.84 (-) | 16.2 (-) | 0.669 (-) | <= 1.0 | meets |
| p50:sort_size/count | 0.5432 (-) | 52.54 (-) | 0.010 (-) | <= 1.0 | meets |
| p50:sort_size/search | 20.8 (-) | 83.69 (-) | 0.248 (-) | <= 1.0 | meets |
| p50:sort_time/count | 0.4645 (-) | 67.07 (-) | 0.007 (-) | <= 1.0 | meets |
| p50:sort_time/search | 44.82 (-) | 96.46 (-) | 0.465 (-) | <= 1.0 | meets |
| p50:term_range/count | 0.4973 (-) | 1.607 (-) | 0.309 (-) | <= 1.0 | meets |
| p50:term_range/search | 1.203 (-) | 2.066 (-) | 0.582 (-) | <= 1.0 | meets |
| p99:agg_histogram/search | 83.95 (-) | 151.8 (-) | 0.553 (-) | <= 1.0 | meets |
| p99:agg_stats/search | 72.91 (-) | 112.8 (-) | 0.646 (-) | <= 1.0 | meets |
| p99:agg_terms/search | 95.55 (-) | 122.8 (-) | 0.778 (-) | <= 1.0 | meets |
| p99:range_size/count | 18.75 (-) | 23.01 (-) | 0.815 (-) | <= 1.0 | meets |
| p99:range_size/search | 37.76 (-) | 59.77 (-) | 0.632 (-) | <= 1.0 | meets |
| p99:range_time/count | 17.04 (-) | 30.5 (-) | 0.559 (-) | <= 1.0 | meets |
| p99:range_time/search | 28.97 (-) | 68.75 (-) | 0.421 (-) | <= 1.0 | meets |
| p99:sort_size/count | 18.36 (-) | 77.89 (-) | 0.236 (-) | <= 1.0 | meets |
| p99:sort_size/search | 58.19 (-) | 129.6 (-) | 0.449 (-) | <= 1.0 | meets |
| p99:sort_time/count | 21.62 (-) | 101.6 (-) | 0.213 (-) | <= 1.0 | meets |
| p99:sort_time/search | 75.64 (-) | 160.4 (-) | 0.471 (-) | <= 1.0 | meets |
| p99:term_range/count | 19.89 (-) | 32.94 (-) | 0.604 (-) | <= 1.0 | meets |
| p99:term_range/search | 29.67 (-) | 64.56 (-) | 0.460 (-) | <= 1.0 | meets |
| peak_memory | 1.55e+08 (-) | 1.51e+08 (-) | 1.026 (-) | <= 1.0 | **misses** |
| peak_rss | 4.173e+08 (-) | 3.714e+08 (-) | 1.124 (-) | - | reported |
| p50:mix (geomean of classes) | - | - | 0.286 (-) | <= 1.0 | meets |
| p99:mix (geomean of classes) | - | - | 0.492 (-) | <= 1.0 | meets |

Reproduce: `closing_floor.py run --harness H --data D --s S --x X --out O --corpus wiki|logs --limit N --rounds K
--runs 3 --queries D/queries/CORPUS.kept.jsonl`, then `report --out O` (the job commands: `campaign job show ID`).

## Dry run 1 (2026-12-08, superseded)

### What ran

- **S**, Xapiand on strata: Xapiand:8ee236019, whose `src/` equals master Xapiand:a5bbdf111 (prints
  `1.0.0-alpha.10`: master's version string is not bumped). **X**, the final Xapian-only release
  v1.0.0-alpha.11, Xapiand:cfc2a5b80. Both Release, AppleClang, `-G Ninja`, x86_64
  (`file`: Mach-O 64-bit executable x86_64); X built in a fresh job checkout (job 261208-130549-06e894),
  S in the quest's slot (job 261208-130551-f9771e).
- **Harness**: the closing harness's `loadtest.py` closing mode and D8 check at Xapiand:ec4e6d937
  (branch `quest/xapiand/closing-benchmark`, checked out by `--ref`), driven by `harness/closing_floor.py`.
  Each arm: `--processors 4 --shards 1`, 4 bulk senders of 1,000 documents, a fresh data directory, X with
  `--solo` (S is single-node). Per run: load to searchable (T1/T2), allocated bytes after the load (T3),
  then T4's latency pass at concurrency 1 (one warm pass, 3 timed runs of every query as a top-10 search and
  as an exact count; aggregations as search only).
- **Corpus slice**: C-wiki's first 50,000 articles (55 MB; term, and, or, phrase queries) and C-logs' first
  200,000 lines (27 MB; range, sort, term-with-range and aggregation queries), from
  `closing/fetch_corpus.sh --limit` (job 261208-130552-edc7fa).
- **Queries**: the queries whose exact counts agree on S and X (D8, smoke job 261208-140512-f4f34e):
  C-logs 230 of 230; C-wiki 146 of 160, see "Correctness" below.
- **Host**: Intel Core i9-9980HK (8 cores, 16 threads), 32 GiB, macOS 15.8.1, APFS; shared with other
  agents' light jobs (load averages 3 to 9 at the rounds' starts).
- **Rounds**: five per corpus, one `strict` job each, S first in odd rounds and X first in even ones:
  C-logs 261208-140514-853da0, -140517-8ad9e7, -140520-7c9acd, -140523-dde687, -140526-e9d382; C-wiki
  261208-140529-9cfbc6, -140533-00593d, -140535-14e236, -140538-35ef41, -140541-2fde53. No `exclusive` run:
  the clear misses below decide the dry run whatever the tighter interval says.

Reproduce: `closing_floor.py prepare`, then `run ... --rounds K --runs 3 --queries <kept set>` per round and
`report --out DIR` (the job commands are in `campaign job show ID`).

### Result against D198's margins

S/X is the median of the five per-round ratios, its range beside it. A margin is met when every round meets it.

| Axis (D198 margin) | C-wiki 50,000 | C-logs 200,000 | Verdict |
|---|---|---|---|
| Documents a second to searchable (S/X at least 1.25) | 9,341 vs 2,376: 3.79x (3.56-4.24) | 22,590 vs 8,201: 2.75x (2.70-3.02) | meets |
| Index bytes (S/X at most 1.0) | 191 vs 375 MB: 0.51 (0.51-0.51) | 218 vs 292 MB: 0.75 (0.74-0.79) | meets |
| Peak RSS during the load (S/X at most 1.0) | 519 vs 362 MB: 1.37 (1.32-1.66) | 444 vs 356 MB: 1.26 (1.16-1.29) | **misses: S uses 26-37% more** |
| Query p50, geometric mean of the classes (at most 0.8) | 0.76 (0.71-0.83) | 0.80 (0.77-0.83) | straddles |
| Query p99, geometric mean of the classes (at most 0.8) | 0.68 (0.59-0.74) | 0.82 (0.76-0.85) | logs straddles |
| Query classes that miss in every round | and/count p50 0.93, and/search p50 1.06, phrase/search p99 1.05 | range_time/count p50 1.44, p99 1.11; range_size/count p50 1.15, p99 1.47; term_range/count p50 1.59, p99 1.20; term_range/search p50 1.63 | **misses** |

Losses, stated as losses: S is slower than X on exact counts over ranges (C-logs `range_time/count` 44%
slower at p50, `term_range` 59-63% slower at p50 as a count and as a search) and no faster on C-wiki's `and`
and `phrase` queries (p50 within 7% of X either way); S's peak RSS is 26-37% higher. S wins clearly on
indexing (2.75-3.79x faster), index size (25-49% smaller), sorts (C-logs `sort_*` 1.5-3.1x faster at p50)
and C-wiki's `term` and `or` classes (1.4-1.8x faster at p50). D198 fails on macOS today on two axes:
memory, and the query classes above.

Every class, both corpora (`closing_floor.py report`):


#### wiki: rounds 1,2,3,4,5

| Metric | S median (range) | X median (range) | S/X median (range) | D198 | Verdict |
|---|---|---|---|---|---|
| disk_bytes | 1.914e+08 (1.91e+08-1.92e+08) | 3.753e+08 (3.75e+08-3.76e+08) | 0.510 (0.508-0.512) | <= 1.0 | meets |
| docs_per_sec | 9341 (9.01e+03-9.49e+03) | 2376 (2.24e+03-2.62e+03) | 3.793 (3.56-4.24) | >= 1.25 | meets |
| p50:and/count | 0.3409 (0.336-0.386) | 0.3657 (0.349-0.371) | 0.928 (0.904-1.06) | <= 0.8 | **misses** |
| p50:and/search | 0.5629 (0.527-0.604) | 0.5602 (0.523-0.611) | 1.063 (0.862-1.09) | <= 0.8 | **misses** |
| p50:or/count | 0.4403 (0.425-0.476) | 0.7847 (0.721-0.825) | 0.560 (0.534-0.658) | <= 0.8 | meets |
| p50:or/search | 0.9651 (0.917-1.07) | 1.493 (1.32-1.55) | 0.696 (0.613-0.753) | <= 0.8 | meets |
| p50:phrase/count | 0.3715 (0.286-0.378) | 0.3501 (0.318-0.372) | 1.017 (0.773-1.17) | <= 0.8 | **misses** (range straddles) |
| p50:phrase/search | 0.4148 (0.317-0.431) | 0.4085 (0.358-0.421) | 1.015 (0.771-1.19) | <= 0.8 | **misses** (range straddles) |
| p50:term/count | 0.3091 (0.276-0.321) | 0.5609 (0.537-0.62) | 0.543 (0.495-0.597) | <= 0.8 | meets |
| p50:term/search | 0.615 (0.584-0.701) | 0.9019 (0.869-1.04) | 0.675 (0.583-0.807) | <= 0.8 | meets (range straddles) |
| p99:and/count | 1.131 (0.991-1.17) | 1.513 (1.26-1.62) | 0.748 (0.61-0.899) | <= 0.8 | meets (range straddles) |
| p99:and/search | 1.718 (1.47-1.81) | 2.157 (1.94-2.35) | 0.767 (0.627-0.886) | <= 0.8 | meets (range straddles) |
| p99:or/count | 0.8952 (0.783-0.946) | 3.755 (3.19-3.89) | 0.238 (0.214-0.294) | <= 0.8 | meets |
| p99:or/search | 10.59 (9.4-11.4) | 11.5 (9.33-12.1) | 0.965 (0.777-1.14) | <= 0.8 | **misses** (range straddles) |
| p99:phrase/count | 0.5695 (0.532-0.625) | 0.6256 (0.551-0.969) | 0.895 (0.645-1.03) | <= 0.8 | **misses** (range straddles) |
| p99:phrase/search | 0.7797 (0.722-0.94) | 0.8471 (0.69-0.953) | 1.047 (0.818-1.11) | <= 0.8 | **misses** |
| p99:term/count | 0.4663 (0.422-0.646) | 0.8522 (0.841-0.956) | 0.547 (0.478-0.744) | <= 0.8 | meets |
| p99:term/search | 1.46 (1.25-1.58) | 2.118 (2.02-2.48) | 0.666 (0.534-0.76) | <= 0.8 | meets |
| peak_rss | 5.185e+08 (4.93e+08-5.42e+08) | 3.623e+08 (3.1e+08-3.97e+08) | 1.365 (1.32-1.66) | <= 1.0 | **misses** |
| p50:mix (geomean of classes) | - | - | 0.763 (0.711-0.831) | <= 0.8 | meets (range straddles) |
| p99:mix (geomean of classes) | - | - | 0.675 (0.594-0.737) | <= 0.8 | meets |

#### logs: rounds 1,2,3,4,5

| Metric | S median (range) | X median (range) | S/X median (range) | D198 | Verdict |
|---|---|---|---|---|---|
| disk_bytes | 2.177e+08 (2.18e+08-2.18e+08) | 2.921e+08 (2.76e+08-2.93e+08) | 0.745 (0.743-0.788) | <= 1.0 | meets |
| docs_per_sec | 2.259e+04 (2.24e+04-2.28e+04) | 8201 (7.47e+03-8.3e+03) | 2.754 (2.7-3.02) | >= 1.25 | meets |
| p50:agg_histogram/search | 111 (105-120) | 125.5 (119-152) | 0.878 (0.786-0.988) | <= 0.8 | **misses** (range straddles) |
| p50:agg_stats/search | 60.63 (60.2-64.8) | 80.05 (76.4-94.9) | 0.752 (0.643-0.807) | <= 0.8 | meets (range straddles) |
| p50:agg_terms/search | 74.97 (73.7-82) | 96.39 (92.3-111) | 0.773 (0.69-0.812) | <= 0.8 | meets (range straddles) |
| p50:range_size/count | 11.73 (11.5-12.5) | 10.4 (9.85-12.7) | 1.154 (0.985-1.18) | <= 0.8 | **misses** |
| p50:range_size/search | 14.26 (13.5-15.3) | 19.1 (17-22) | 0.746 (0.669-0.797) | <= 0.8 | meets |
| p50:range_time/count | 12.72 (10.5-14) | 8.955 (8.13-9.1) | 1.442 (1.17-1.53) | <= 0.8 | **misses** |
| p50:range_time/search | 14.92 (13.4-15.4) | 17.05 (15.8-18.1) | 0.875 (0.745-0.904) | <= 0.8 | **misses** (range straddles) |
| p50:sort_size/count | 21.41 (20-25.6) | 51.23 (46.6-63.1) | 0.414 (0.399-0.484) | <= 0.8 | meets |
| p50:sort_size/search | 27.23 (23.5-33.4) | 82.12 (80.4-85.4) | 0.319 (0.292-0.409) | <= 0.8 | meets |
| p50:sort_time/count | 39.12 (36-41.2) | 59.84 (58.5-61.1) | 0.654 (0.613-0.677) | <= 0.8 | meets |
| p50:sort_time/search | 39.25 (38.9-43) | 90.59 (77.2-102) | 0.450 (0.382-0.508) | <= 0.8 | meets |
| p50:term_range/count | 2.665 (2.53-3.36) | 1.649 (1.62-1.94) | 1.585 (1.37-2.07) | <= 0.8 | **misses** |
| p50:term_range/search | 3.207 (2.92-3.89) | 2.026 (1.8-2.2) | 1.628 (1.39-2.16) | <= 0.8 | **misses** |
| p99:agg_histogram/search | 133.1 (129-138) | 155.7 (145-244) | 0.838 (0.528-0.957) | <= 0.8 | **misses** (range straddles) |
| p99:agg_stats/search | 77.2 (71.8-88.6) | 96.79 (96-116) | 0.762 (0.748-0.863) | <= 0.8 | meets (range straddles) |
| p99:agg_terms/search | 92.43 (87.2-98.4) | 117.1 (113-131) | 0.757 (0.731-0.84) | <= 0.8 | meets (range straddles) |
| p99:range_size/count | 37.43 (36.5-46.9) | 27.25 (23.5-29.9) | 1.473 (1.35-1.73) | <= 0.8 | **misses** |
| p99:range_size/search | 44.62 (43.5-54.5) | 60.96 (51.5-63.2) | 0.713 (0.706-0.945) | <= 0.8 | meets (range straddles) |
| p99:range_time/count | 34.56 (33-39.3) | 30.21 (29-37.6) | 1.112 (0.958-1.19) | <= 0.8 | **misses** |
| p99:range_time/search | 45.82 (42.1-56.5) | 66.72 (66.6-78.2) | 0.654 (0.632-0.722) | <= 0.8 | meets |
| p99:sort_size/count | 59.82 (58.2-66.4) | 78.93 (72.4-96.7) | 0.737 (0.606-0.842) | <= 0.8 | meets (range straddles) |
| p99:sort_size/search | 61.92 (60.2-68.1) | 113.7 (112-135) | 0.543 (0.487-0.595) | <= 0.8 | meets |
| p99:sort_time/count | 73.39 (69.4-81.9) | 90.18 (87.3-101) | 0.778 (0.723-0.938) | <= 0.8 | meets (range straddles) |
| p99:sort_time/search | 74.85 (73.6-82.2) | 123.7 (121-176) | 0.607 (0.428-0.664) | <= 0.8 | meets |
| p99:term_range/count | 33.84 (32.1-39.2) | 29.68 (27.3-33.5) | 1.198 (1.06-1.24) | <= 0.8 | **misses** |
| p99:term_range/search | 41.62 (40.7-49.5) | 57.5 (55.8-64.9) | 0.721 (0.642-0.875) | <= 0.8 | meets (range straddles) |
| peak_rss | 4.443e+08 (4.39e+08-4.5e+08) | 3.562e+08 (3.45e+08-3.81e+08) | 1.255 (1.16-1.29) | <= 1.0 | **misses** |
| p50:mix (geomean of classes) | - | - | 0.798 (0.77-0.83) | <= 0.8 | meets (range straddles) |
| p99:mix (geomean of classes) | - | - | 0.820 (0.755-0.85) | <= 0.8 | **misses** (range straddles) |

### Correctness (D8)

- C-logs: all 230 queries count the same on S and X. Top-10 order is not comparable there: the corpus has no
  id field, so each system generates its own ids.
- C-wiki: 14 of 40 phrase queries count more on X than on S (35% of the class, over D8's 5% stop). Where
  checked against the sample with `grep -c " PHRASE "`, S is the literal phrase and X over-matches:
  "interest only" S 1, X 12, grep 1; "bmw engines" S 0, X 2, grep 0; "binghamton new york" S 5, X 7, grep 5.
  The timed rounds use the 146 queries that agree. 4 of the 146 differ in top-10 order (ranking ties).
- X answers HTTP 500 ("STR is not iterable") to the closing harness's sort body `{"field": "desc"}`; it
  takes only `{"field": {"_order": "desc"}}` (src/query_dsl.cc at Xapiand:cfc2a5b80). The driver sends that
  form to both; the closing harness's `systems.py` needs the same change before its own run.

### Where the time and memory went (dry run 1's suspects)

Profiles are macOS `sample` of S's server (light jobs, proportions only): `--profile` in `closing_floor.py`.

**Exact counts over ranges** (C-logs `range_*/count`, `term_range`; job 261208-140950-c97d4a, 30 runs of
the 120 range and term-with-range queries, 30 s). Of 8,126 samples in `prospect::exhaustive_search::scan`:

1. 4,205 (52%) in `MultipleValueRange::accept`, which decodes the document's whole serialized value list
   (`StringList`) per candidate and compares strings (src/multivalue/range.h:66 calls `insideRange`, src/multivalue/range.cc:397-418), on top
   of the value column reads below it (`values_plugin::column::cursor::advance`, `packed_values::at`).
2. 2,260 (28%) scoring every match: a count installs a match spy, and the visit callback calls `m.score()`
   for each match before handing it to the spy (src/engine/strata/search.cc:714-715), so a count computes
   BM25 for every matching document (`conjunction_scorer::score`, `term_scorer::score`) that it never ranks.
   The top-10 searches over the same ranges meet the margin (`range_*/search` 0.75-0.87 at p50) while the
   counts miss: S loses on the count path.

**Sub-millisecond text queries** (C-wiki `and`, `phrase`; job 261208-140953-33b651, 200 runs of the 80
and/phrase queries). Of 6,967 busy samples, 2,254 (32%) are `madvise`: freeing medium (32 KiB+) malloc
blocks returns their pages per request. 1,401 of them free the request's MessagePack unpacker buffer
(`Request::~Request` -> `msgpack::unpacker::~unpacker`; the buffer is made per request at
src/server/search_views.h:166 through src/database/utils.cc:250); 468 free strings grown while decoding
stored fields (`strata::stored_plugin::reader::decode_stored_frame`); 158 free the response's serialized
body (`write_http_response`). X has the same per-request unpacker (its src/server/search_views.h:158), so
this is where S's time goes, not a difference from X; at 0.3-0.6 ms per query it is the largest single item.

**Peak RSS during the load** (C-logs; jobs 261208-140948-58613f, `vmmap --summary` every 2 s, and
261208-150658-65745b, `malloc_history -allBySize` with `MallocStackLogging=lite`). At S's highest sample
(454 MB RSS) its physical footprint is 37 MB, peak footprint 149.5 MB; X's highest (256 MB RSS) has a
footprint of 47 MB, peak 79.9 MB. So most of both arms' RSS is malloc pages freed but still resident
(macOS reclaims them lazily), and the real difference is S's transient peak: 149.5 MB against 79.9 MB, in
`MALLOC_MEDIUM` (32 KiB to 8 MiB blocks), with live allocations small whenever sampled (15.6 MB of mapped
segment files from `strata::counted_detail::file::map` from the work pool's `basic_index::schedule`,
thread stacks). The peak's allocation site is not attributed yet; the suspect is the segment builds and
merges `basic_index::schedule` runs on the work pool during the load. Next probe: the allocation events
(not only the live ones) around the peak.

### Open for the gate run (dry run 1)

1. The closing harness is not on master; this dry run checks it out at Xapiand:ec4e6d937. Its sort body
   and the phrase disagreement above are the closing-benchmark quest's to fold in.
2. macOS RSS counts freed-but-resident malloc pages for both arms; the Linux row (cgroup `memory.peak`)
   and macOS physical footprint would measure the same axis without that noise.
3. D198's "p50 and p99 on the query mix": `loadtest.py` reports per class; the table gives every class and
   the geometric mean of the per-class ratios. A class that misses in every round is reported a miss.
