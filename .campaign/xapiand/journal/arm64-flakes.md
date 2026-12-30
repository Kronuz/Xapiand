# arm64-flakes: journal

State: waiting on jobs 261221-213955-f34b87 261221-213956-1e36a6 261221-213958-fc7255 261221-214000-227f67 261221-214001-e7dcf3 261221-214003-6003d1 (lead, 2026-12-21: A3 met by the A3-tagged reruns; these tag A1; master merged at Xapiand:457148be4)
Quest: .campaign/xapiand/quests/arm64-flakes.md (the lead's; never edit it)

## Doing

Round 2 (msg-2, option 1): the catalogs get groups of their own width. pool.cc's `PoolExecutor` keeps the index
background and the replica list on per_group 1 and gives the catalogs `lanes()`, a work_pool_executor with per_group
= the pool's threads (the pool's merge cap, threads - reserve, bounds them all). Stop 3 is then slots x latency /
workers. strata needs no change (its catalog_stress_test runs per_group 2-3, C21). pool.h is untouched (executor_ is
already a `strata::executor`).
- Expected gain is host-dependent: partitions = min(threads, 8, soft_open / 16), so at <= 8 threads (CI's 4-core
  runner) partitions already equal the workers and merge-class work holds at most threads - 1: no change there. At
  16 threads (this host) lanes go from 8 to 15.
- Job scripts: .scratch/arm64-flakes/job-lanes-bound.sh (probe: 30 ms per close_payload, most closes at once must
  exceed the partitions; MUTANT=1 per_group 1), job-lanes-t10.sh (t10 x RUNS with the 25 s PUT, stop phases, flood
  answers; AB=1 interleaves a per_group-1 build).
- Local check (quiet light, Release at Xapiand:25e7b7779): tests/test_clean_close_stop.py exits 0 in 26.2 s, Stop 3
  0.163 s, Stop 4 0.116 s. Its in-flight PUT answers 503 at master too (clean-close's 261221-125007-95bb51).

## Next

1. Read the round-2 jobs at Xapiand:1c4fdbd2e (Evidence, "round 2"); fill the Evidence rows and the perf note's numbers
   (Stop 3 before/after from 1ac31d and 44781d, closes at once from 7b3a3a and 48a570).
2. A1 rows: the tool wants each A1 as a mutant at the head; the A3 reruns (cec848, d2c8eb, d1cedd) are those same
   reproductions with each fix reverted at the head. Lead: rule whether they count for A1 or A1 reruns too.

## Findings so far

- Run 46612099832 is not a t10 failure: its suite failed on `test_serialize_validation_date_http` (mkdtemp under a
  missing `~/.scratch`), so the 7c rows never ran. The only t10_lua_asan failure is run 46615868914 (rc 1 in 181 s;
  passing runs take 178-216 s, so no 180 s timeout fired).
- test_node (run 46598926354): both `waiting() == N - 1` and `done == 0` failed while `loads == 1` held: the load
  ran to its end with the turn held, so the read did not need the turn (the marker was already refreshed).
- test_loop_yield (run 46605156092): 76.0 / 378.7 ms = 0.2007 against 0.2; "1 children at most": a 4-core runner
  gives the work pool 4 threads, so children = min(5, 3 / 2) = 1, where this 16-core host runs 5.
- This host is x86_64 (i9-9980HK, 16 threads), not arm64. LeakSanitizer is unsupported on macOS: local t10 runs
  use detect_leaks=0. `.scratch/arm64-flakes/ncpu/libncpu.dylib` (DYLD_INSERT_LIBRARIES, NCPU=4) makes
  hardware_concurrency 4, as on CI's runner.
- loop_yield measured here: CPU ratio 0.15-0.17 at 16 cores, 0.14-0.15 at NCPU=4; idle loop CPU 0.3 ms/s (not
  wakeups). The loop's chores-mode CPU is per-object platform cost (recv, parse, frees with madvise). Allocations on
  the loop: 0.113 (16) and 0.116 (4) every run, to the hundred; serial-writes mutant (seams.serial) 0.382-0.383;
  CPU ratio of that mutant 0.55-0.67. Fixed at Xapiand:b5c9021c1: bound `chores < on_loop / 5` on allocations.
- test_node: an autocommit armed by earlier cases (queue 1, running 1 at the marker in 5 of 5 runs) refreshes the
  marker before HoldTurn; forced (autocommit armed after the marker, hold 700 ms later): dirty=0 in 3 of 3, CI's
  signature in 2 of 3. Fixed at Xapiand:7001d656f: `apply_unrefreshed` waits for zero armed and running
  autocommits, each hold checks `dirty()`; the class (every case holding a turn over an unrefreshed write) uses it.
- t10: unloaded runs pass (101-114 s). Beside 8 busy loops 1 of 10 failed "did not stop within 20 s of SIGTERM"
  (no node log kept); the other stops 2.5-6.1 s, rc 0. D16: the stop waits ~45 s for requests in flight, then 35 s,
  exit 75 when it abandons. Forced: a 25 s slow-body PUT at SIGTERM, stop 32.5 s rc 0, PUT answered 204. Teardown
  with 10/70/200 indexes: 1.3/2.1/3.1 s. An in-flight swallower: once 62.5 s rc 75 (abandoned), once 30.3 s rc 0.
  Fixed at Xapiand:ca292c1ac: wait D16's 45 + 35 s, require rc 0; gate7c_rows.sh prints a failed row's log tail.

## Blocked on

Nothing. (Round 1's block on Stop 3's serial closes: answered by msg-1, clean-close, landed Xapiand:6b02c9d01, and msg-2,
option 1, this round.)

## Messages

- msg-1 (lead, clean-close fixes the stop's cost): done; clean-close landed and master is merged at Xapiand:d18fcb0f5.
  The t10 harness fix stays as is (45 + 35 s, exit 0). A2's t10 job reruns at this round's head.
- msg-2 (lead, option 1): taken; the change, its bound test and its mutant are this round (Doing).

## Evidence

Round 2, rerun at Xapiand:aa11eec4f by the lead (2026-12-21: the allowlist row moved the code past 1c4fdbd2e; the mutants run as --fails-without; ASan builds 261221-202736-76863f, 261221-202739-6b423e):

| Criterion | Evidence |
|---|---|
| A1 | the reverted-fix reproductions at the head (msg-3): test_node 261221-202749-a67dc4, loop_yield 261221-202752-d2672c, lanes per_group 1 261221-202755-f992f0, t10 20 s bound 261221-202759-91b154; tagged for A1 and A3 (the land gate reads job tags): mutants 261221-211131-be3a05, 261221-211133-2a0e18, 261221-211134-e72729, 261221-211136-7e7322; head runs 261221-211138-370ff9, 261221-211140-d4a5c6; tagged A1 only (a repeated --for kept the last): mutants 261221-213955-f34b87, 261221-213956-1e36a6, 261221-213958-fc7255, 261221-214000-227f67; head runs 261221-214001-e7dcf3, 261221-214003-6003d1 |
| A2 | test_node x18 261221-202711-2699b4; loop_yield x48 261221-202715-900401; lanes bound x3 261221-202721-9cd72f; t10_lua_asan x6 261221-202737-80962e |
| A3 | test_node 261221-202749-a67dc4; loop_yield 261221-202752-d2672c; lanes (per_group 1) 261221-202755-f992f0; t10 20 s bound 261221-202759-91b154 |
| A4 | docs/perf/arm64-flakes.md |
| probe | Stop 3 before/after, t10_lua_asan per_group 1 vs head interleaved: x3 261221-184204-927a6e (head 1 of 3 failed on 15 flood opens past their deadline under load ~100), x6 261221-194621-76cc75 (0 of 6 each; Stop 3 0.16-0.34 s on both, exits 26.3-28.6 s): the lanes cause no failure |

Round 1 (superseded at the merged head): A1 6621ce, b47df8, a2759e; A2 612a9f, 674498, 3269e2 (failed); A3 1d8bbc,
b536ae, 7db826.

## Result

docs/perf/arm64-flakes.md (causes, evidence, fixes). Commits: Xapiand:b5c9021c1 (loop_yield), Xapiand:7001d656f
(test_node), Xapiand:ca292c1ac (t10 harness). Informational, src (not mine): in DocIndexer::take the written
StrataDocuments are destroyed on the loop, not in a chore; it is part of the loop's chores-mode cost.

## Rulings I made

- loop_yield's bound counts the loop thread's allocations, not CPU: CPU is host cost; allocations are the code's.
  The 1/5 bound sits between 0.116 (healthy, 4 cores) and 0.38 (every write on the loop).
- t10's stop bound is D16's own (45 s for requests in flight + the 35 s write bound) plus exit 0, not a clock guess.
- gate7c_rows.sh prints a failed gating row's last 40 lines: CI keeps no row log.
- The jobs' probes (armed autocommit, busy loops, slow-body PUT) are patched in by the job scripts, not committed.
- The catalogs' lanes are per_group = the pool's threads, not ceil(threads / partitions): the pool's merge cap
  (threads - reserve) bounds the total, and a partition with more slots than its share uses idle workers.
- The lanes live in pool.cc (`PoolExecutor`, executor_ is already a `strata::executor`), so pool.h stays outside the
  set; make_host downcasts executor_, which only the constructor sets.
- Closes that block on a group's close (close_payload) can now hold every merge-class worker. Today CI's 4 partitions
  over 3 merge-class workers already do, and the waits they make run on the loop or serve inline (WorkGroup::wait).

