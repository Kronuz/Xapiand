# strata-pin-leave-rows review: pool (correctness, concurrency; the transition-pool fix)

Commit: b42eb1fe1
Verdict: APPROVE
Date: 2026-12-22

Scope: `git diff 606989dc3..b42eb1fe1 -- src tests` (src/database/pool.{cc,h}, tests/test_pool.cc). The quest
branch head fb0d22285 has no src/tests change past b42eb1fe1; the evidence job's commit ef27e2f42 has none either.

## Evidence I relied on

- 261222-161559-3a76bb: `test_closes_past_the_workers_end` passes at the fix (ef27e2f42, same src/tests as b42eb1fe1).
- 261222-161602-21660c: the same case fails at the mutant Xapiand:ccba9de3c (transitions back on the work pool;
  the diff to b42eb1fe1 is exactly pool.{cc,h}), at test_pool.cc:3541, the child's exit check. That pins the class.

## What I checked myself

- Probe 261222-175254-c2f077 (`.scratch/xapiand/review-strata-pin-leave-rows-pool/width1.sh`): mutant with
  `transitions.threads = 1` (pool.cc:886). The new case passes 5 of 5, and the whole xapiand_test_pool binary
  passes (99 cases, "OK: 3012 checks passed"). A one-thread transition pool deadlocks nothing the suite reaches.

Q1, the class. Closed, not moved. The transition lane (`catalog_table.hh:13`, one group per catalog on `lanes_`,
per_group = width) runs only catalog chores: opens, closes, sweeps, demotions, commit chores. What they block on:
1. The group's loop and its chore, both on cluster::Groups' threads (`group.hh:909` `blocking()`, `shard_group.cc:924`).
2. Segment builds, merges and `replica_work_`, all on the work pool (`pool.cc:742` background_, `pool.cc:919`).
3. Root RPCs bounded by a deadline (`found`, `shard_map.cc:645`).
None of them is a lane item. The catalog posts and never waits on its executor (`catalog.hh:382`; the only waits,
`catalog_table.hh:28-30` and `wait_chores`, are at teardown). A transition waiting on an open or a close of the same
slot queues in the slot; it holds no thread. `commit_blocking` with a group only schedules (`shard.cc:547-553`); without
one, its `sync_wait(do_commit)` waits on the work pool. So no cycle needs a transition thread. The width-1 probe
confirms it: no width is needed for deadlock freedom once the lanes are apart. "As wide as the work pool" is a
throughput choice (parallel closes and opens blocked on fsyncs and journal turns), not a bound (N1).

Q2, ordering and lifetime. The old shared pool ordered nothing between a shard's transition and its builds: they were
different WorkGroups (the lane group and the index's background groups), and WorkPool orders only within a group. The
per-catalog per_group stays the same (work_threads). Each transition is a lane worker, not a work-pool worker, so its
`WorkGroup::wait` on a work-pool group blocks (`work_pool.hh:1390-1410`) instead of serving it inline. That is safe
because transitions no longer hold work-pool slots, and `check_may_block` only refuses reactor threads. Shutdown: the
destructor body ends every catalog's shutdown and clears `catalogs_` (each lane group's dtor cancels and waits,
`work_pool_executor.hh` `~work_group`). The members then go in reverse order (pool.h:469-471): `executor_`, then
`transition_pool_` (joined), then `work_pool_`. So the transition threads are joined before the work pool they use is
destroyed, and no lane item outlives the catalogs.

Q3, cost. There is one DatabasePool per process (manager.cc:531, work_threads 0, so hardware concurrency). The fix adds
that many threads once per process. They are parked on a futex while idle, with no per-index or per-catalog cost. With
millions of indexes per host, the per-open-index cost is unchanged.

Q4, the test. 2 workers with reserve 1 leave one merge/flush slot, and 3 closes seal a write each. The test pins the
class: the shared-lane mutant fails it. A width-1 mutant passes it, as the probe shows, and should, since width is not
load-bearing.

## Findings

| ID | Blocking | Kind | Introduced | Finding | Evidence | Fix | Class | Regression |
|---|---|---|---|---|---|---|---|---|
| N1 | no | nit | this branch | The comment at pool.cc:884 says "as wide as the work pool, as the transitions were on it". That reads as a needed bound. The width is a throughput choice: one thread is deadlock-free. On the old pool the transitions were capped at threads - reserve, not at threads. | probe 261222-175254-c2f077; work_pool.hh:1140 | Say why the width exists (concurrent closes and opens waiting on I/O), or keep it as it is | limits load-bearing | "" |
| N2 | no | gap | main | `PoolExecutor` does not override `open_for` (pool.cc:742, also on master:739). strata's seal and ingest builds, `open_for(work_kind::flush)` (index_merge.hh:117), fall to `executor::open_for` and then `open()` (executor.hh:72). They run merge-class, one at a time per index (background_ per_group 1), not flush-class as the journal says. Correctness is unaffected, since neither class takes the reserve. Build priority and the new pin's parallel ingest are affected. | pool.cc:742, executor.hh:72, index_merge.hh:117 | Hunt candidate: forward `open_for` to `background_.open_for`, with a measurement | build work class | "" |

## Not run

- An exhaustive search for the reverse edge: a work-pool item that blocks a worker on a transition, for example a sync
  pin inside an IndexChores item. The uses I read await chores and pins as coroutines (search_views.cc:2248). This
  edge predates the branch, and the fix makes it less likely, not more.
- Linux CI at b42eb1fe1/338db47a2: the 4-core runners where the hang appeared. It was still running. Its
  test_coverage_database, cluster_process_placement and restore_twice rows are attributed to this class by reading
  only.
- TSan: no race suspected. The change is pool wiring with no new shared state.
