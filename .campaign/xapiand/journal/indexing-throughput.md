# indexing-throughput: journal

State: blocked on lead: T2 needs src/database/shard.cc and src/database/pool.h in the file set (msg to lead); T1 done; probe jobs 261222-223718-0103b1 261222-223719-4ac0e0 measure T2's gain
Quest: .campaign/xapiand/quests/indexing-throughput.md (the lead's; never edit it)

Keep this current and commit it with the work, so a fresh contributor can continue. `campaign
status` reads State and the first step under Next. State is one of: working, waiting on jobs <ids>,
ready for review, fixing <findings>, blocked on <who>: <what>.

## Doing

One entry (a `-` bullet) per step, newest last; the live part of this journal (State, Next, Evidence,
open findings) stays under about 150 lines: `campaign journal <id> --trim` moves old entries out.

- T1 (performance, measurement only) at Xapiand:dcebf9f8f (master + campaign start). Scripts in the home's
  .scratch/xapiand/indexing-throughput/ (sx.sh/run.sh/capture.py/sx_summary.py from memory-floor-wiki, capture
  extended with the server's user+system CPU at the stop; prof.sh and counts.sh over closing_profile.py from
  indexing-restructure, stage list gains `run_build` and `run_merge`; lanes.sh with lanes.patch, a probe of
  PoolExecutor: per-kind item counts, wait and run time, max running, env switches for open_for forwarding and the
  work pool's thread count). Jobs: 414319 build + smoke (light); b35464 S/X C-logs 5 rounds and 9f2fc2 C-wiki
  (exclusive); 4e8cb4 profile (strict); 29353f allocation counts (light); 0ef2a2 / 1be2b8 lane probe C-logs /
  C-wiki (strict, slot xapiand-indexing-throughput-probe).
- open_for from code (strata be39b21bc, workpool 406d2f37c): build_group_ is its own group (index_merge.hh:117);
  work_pool_executor's per_group (1 in pool.cc:742) caps it at one build per index either way; the class only orders
  picks when the background slots (threads - reserve 1) are full. The work pool has hardware_concurrency workers
  (manager.cc:531 passes 0), not --processors.

- T1 rows filled (17372c, a132a6 passed at dcebf9f8f): the serial stage is the index's write turn, not a thread
  (busiest thread JL at 25% running). `Shard::restore_slice` (shard.cc:1355) holds `take_turn` through the slice's
  prepare on one worker and through each proposal's quorum and apply; parts sum to about 93% of C-logs' wall:
  finalise_write's log encoding 16.8%, its zstd 11.0%, per-write leadership() hops 20.4% blocked + 4.6% busy, JL 9.0%,
  log F_FULLFSYNC 4.6%, JC02 apply 13.9%, commit F_FULLFSYNC 7.8%. Allocations: 292.6/doc C-logs, 484.9 C-wiki.
  Re-ranked: one leadership check per turn first, the stored record finished outside the turn second.
- T2 plan, one leadership check per turn:
  - Mechanism: `ensure_ready()` returns at once when the endpoint's current turn already ran it (a turn-scoped flag set
    by `restore_slice` after its own `ensure_ready()`, cleared when the slice's turn ends). Today
    `do_replace_term` and `write_document` each await `leadership()` per write: two schedule_on round trips to the
    group's loop. Only RESTORE's slice sets the flag; single writes keep their check.
  - Identical: documents, ids, terms, index bytes, log entries (no byte is computed differently; only a read of the
    leader term is skipped). Leadership lost mid-slice is still refused at the proposal (propose/propose_entry at a
    non-leader), as a loss between today's last check and the proposal is; to keep a re-election in a new term from
    proposing writes prepared before its ready point, the slice compares `leadership().term` with `ready_term_` once
    before proposing and fails the slice not_leader on a change (one hop per slice, not two per write).
  - Expected (T1 shares): up to 1.33x C-logs docs/s (12,730 to about 16,900, 2x is 16,170), up to 1.19x C-wiki.
    Probe jobs 0103b1 (C-logs) and 4ac0e0 (C-wiki) measure it with an env switch (one_ready.patch), 3 rounds each.
  - Proof: identity by the existing identity checks (tests/test_indexing_restructure*) plus a value test that counts
    `leadership()` calls in one RESTORE slice of N writes (1 with the fix, 2N+1 without: `--fails-without` on it);
    a test that a term change mid-slice fails the slice not_leader; exclusive A/B with A/A beside it, 5 rounds, both
    corpora, at named commits (master merge and the fix).

## Next

1. When the lead answers (file set): build T2 per the plan above, tests first; then the exclusive A/B + A/A.
2. When 0103b1 and 4ac0e0 end: put their docs/s in the T1 section's step 1 and in this plan.

## Blocked on

- T2 needs src/database/shard.cc and src/database/pool.h (ShardEndpoint's flag) in the file set; asked the lead.
  Options: (a) add both (recommended: the step lives there); (b) run step 2 or A3 first, within the set (A3 cannot
  move C-logs' docs/s: its allocations are off the turn).

## Evidence

Jobs prove criteria by their tags (`--for A1`); paste `campaign brief`'s generated table here.
Write the rows of [artifact], [decision] and [manual] criteria (a `path`, a decision id, who
checked what). A row cites only what proves its criterion: every job it names passed at the code,
or is a fails-without result that still holds; a proof job still running stays in its row, where
`land` waits for it. Name the other jobs you examined, failures included, below the table (`campaign brief`
lists failed jobs no journal names), and answer each message by its id (msg-N).

| Criterion | Evidence |
|---|---|
| <A1> | <from `campaign brief`> |

## Result

T1 (docs/perf/indexing-restructure.md, "indexing-throughput T1"): S/X docs/s 1.575 on C-logs and 2.832 on C-wiki
(exclusive, 5 rounds, b35464 and 9f2fc2), CPU per document 0.588 and 0.430 of X's; C-logs short of 2x by 27% while
using under 2 of 16 threads. open_for: forwarding changes neither concurrency (at most 2 background items, one build,
never at the slot cap) nor docs/s at 16, 8 or 4 workers (0ef2a2, 1be2b8). Ranked steps: the serial stage capping
C-logs first; allocation churn, one encode, builds and merges, open_for after it. Other jobs examined: 414319 (build
and smoke, passed); 4e8cb4 and 29353f failed in the harness (`closing_floor` not on the profiler's path), requeued as
17372c and a132a6.

<When the round's jobs pass: what changed, its measured effect with numbers and the jobs behind them,
and what it leaves open. Results and how it works go in the docs of the repository it changed
(docs/perf/, docs/mechanisms/, a library's own); name them here. `campaign map` shows this.>

## Rulings I made

<Decisions inside the quest's scope, so the reviewer can check them.>
