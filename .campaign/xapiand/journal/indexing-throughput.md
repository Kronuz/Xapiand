# indexing-throughput: journal

State: waiting on jobs 261222-220949-17372c 261222-220953-a132a6 (T1 section written in docs/perf/indexing-restructure.md; these fill its two pending rows and confirm the ranking)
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

## Next

1. When 17372c and a132a6 end: fill "Pending rows" in the T1 section (stage split, per-thread running share: which thread caps C-logs; master's allocation sites), recheck the ranking, State "T1 done: ranked steps in docs/perf/indexing-restructure.md".

## Blocked on

Nothing.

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
