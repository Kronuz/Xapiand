# speed-floor: Xapiand on strata is measurably faster than the final Xapian-only release

Risk: low. The lead writes this quest; contributors read it and never edit it. Its machine state
(status, branch, checks, reviews) is in `state.json`: `campaign status speed-floor`.

## Outcome

The release candidate (Xapiand on strata, S) beats the final Xapian-only release (X, v1.0.0-alpha.11, Xapiand:cfc2a5b80) on Xapiand's own workload by a clear margin, measured once under `quiet exclusive` with the closing harness's S and X arms (equal cores, memory and disk, result caches off): owner, 2026-12-08, D198. Elasticsearch, Quickwit and publication stay in `closing-benchmark`, after the release.

## Acceptance criteria

- A1 Indexing: S's documents per second to searchable is at least 1.25x X's (D198), on the closing harness's indexing workload, five rounds, median with spread: a job tagged `--for A1` at the release candidate.
- A2 Queries: S's p50 and p99 latency on the harness's query mix are each at most 1.0x X's (D235; D198's 0.8x is the after-release target): a job tagged `--for A2`.
- A3 Memory and disk: S's peak memory and index bytes are no worse than X's, peak memory read the same way for both arms: macOS `ri_lifetime_max_phys_footprint` (proc_pid_rusage), Linux cgroup `memory.peak`; peak RSS reported beside it (D243): a job tagged `--for A3`.
- A4 Platforms: A1-A3 on macOS (APFS) and a local Linux VM; a miss on either is a miss.
- A6 The gate run times only settled loads: the closing harness it runs with (`--harness`, closing-benchmark's
  branch) carries A16's fix (settle_merges waits for S's merges; loadstate.sh refuses a lingering state,
  docs/perf/retired-segments-linger/), and the run's log shows loadstate passing after every load.
- A5 [artifact] `docs/perf/speed-floor.md`: the table, the commits of S and X, the hosts, and losses stated as losses.

## Contracts

None.

## Decisions

D198 (owner): the release must not just match X but improve on it by a reasonable amount. The 1.25x indexing and 0.8x latency margins are the lead's reading of "reasonable", the owner may change them. D235 (owner, 2026-12-27): for the release the latency margin is 1.0x; 1.25x indexing stands. A miss is performance work before the release, never a waived row.

## May land early

Harness fixes and a dry run on current master.

## Tasks

One contributor: performance, strong tier, high effort. A dry run on master may start before cluster lands; the gate run is at the release candidate. (files; assignment, tier, effort;
after T0)`. Each merges into the quest branch on its own tests.>

- Lead (2026-12-08, dry run): A3's memory is the physical footprint on macOS (`phys_footprint`, as `footprint` reports it) and cgroup `memory.peak` on Linux, both arms measured the same way; RSS counts freed pages macOS still holds. Dry run (Xapiand:37f4fec42): indexing 2.75-3.79x and index bytes 0.51-0.75 meet; queries cross the margin on C-logs ranges and counts and C-wiki `and` and phrase; memory misses (footprint at load 149.5 MB vs 79.9 MB). The misses are fixed in quests `query-floor` and `memory-floor`; this quest stays the measurement.

- Lead (2026-12-08): the owner expects indexing to beat Quickwit too ("we created the whole thing from the ground up in a performant language"). November had S 12.2x behind Q on docs/s; with today's 2.75-3.79x over X that extrapolates to 3-4x behind. strata beats Tantivy at the engine, so the gap is expected outside it. One profile of Xapiand's bulk indexing path, no code changes: time per document split between Xapiand's layer (HTTP, JSON, schema, field mapping, bulk batching) and strata, and the harness's batching and "searchable" semantics compared between the S and Q arms, in `docs/perf/indexing-profile.md`. What to fix is the owner's call.
