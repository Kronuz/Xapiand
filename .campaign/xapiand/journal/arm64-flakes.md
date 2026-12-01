# arm64-flakes: journal

State: blocked on lead: t10's stop overrun is a src cause (see Blocked on)
Quest: .campaign/xapiand/quests/arm64-flakes.md (the lead's; never edit it)

## Doing

msg (lead, t10 A2 3269e2 failed 1 of 6, exit 75 after 66.1 s): root-caused; the cause is in src (Blocked on).
- Probe job 261201-064221-aa8d90 (25 s PUT in flight, 8 busy loops, node log with ms on a slow stop; cancelled
  after 3 runs, log kept at .scratch/arm64-flakes/probe-aa8d90.log): stops of 55.6 s (exit 0), 28.7 s (0) and
  66.3 s (75). In each the PUT answered 24.1 s after SIGTERM and Stops 1-2 took 0.1 s; Stop 3 (the indexes)
  took 24.2 s in the 55.6 s stop and ran to join's 35 s deadline in the 66.3 s one, which abandoned slots
  "(closing, 0 pins, in a transition)": 80 printed, about 70 indexes x 5 shards in all.
- Mechanism: every slot's shutdown close is posted to its catalog's one executor group
  (strata catalog.hh `post` -> `group_`), and the pool makes that executor with per_group = 1
  (src/database/pool.cc:732), so each catalog partition closes its shards one at a time. Partitions =
  min(work threads, 8, soft_open / 16): 8 here, 4 on CI's runner. Stop 3 = slots / partitions x one close's
  latency (a commit with fsync, ASan), which load stretches: 70 one-doc indexes stop in 2.1 s idle, 5-12 s
  beside 8-16 busy loops, 24 s+ under the job's load.
- Forced, all exit 0 (ruled out): a request in flight is counted and waited for (25 s body: 27.7-31.6 s;
  38 s: 41.0 s), one past the ~40 s immediate path is cut by Stop 1 (44 s body: 41.1 s), a Lua write admitted
  at 40 s (46.9 s). Stops 1-2 are not where the time goes.

## Next

1. Read the jobs: A1 fails at base, A2 passes at head, A3 mutants fail. Fill the Evidence rows' results.
2. If loop_yield's A1 passes here (x86_64 measures 0.14-0.17), say so: its cause rests on CI's 0.2007 and 0.202.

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

t10's stop overruns D16's 35 s in Stop 3 under load (src, not my file set). Files: src/database/pool.cc:732
(`work_pool_executor(*work_pool_, 1)`) and strata's catalog.hh (`post` to one `group_` per catalog). Options:
1. Shutdown closes run wider: a per_group above 1 for the catalog's group, or shutdown closes on groups of their
   own, so Stop 3 is bounded by slots x latency / workers, not / partitions. Recommended; measure at the t10 load.
2. Skip the commit in the close of a shard with nothing pending (many t10 shards hold no write).
3. Leave it and accept exit 75 under load: rejected by the lead.
Next once unblocked: rerun A2 (t10 x6 with the 25 s PUT) at a head with the fix.

## Evidence

| Criterion | Evidence |
|---|---|
| A1 | test_node 261201-042846-6621ce (done: failed 1 of 6, CI's :628 and :630), loop_yield: CI run 46605156092 (0.2007) and job 142118258427 (0.202) failed it; here 261201-042904-b47df8 passes at base, 0.109-0.143 in 16 of 16 (amended A1), t10 261201-050411-a2759e (done: failed 2 of 2, the 20 s wait) |
| A2 | test_node 261201-042849-612a9f (done: 0 of 18), loop_yield 261201-042908-674498 (done: 0 of 48, allocations 0.114), t10 261201-050414-3269e2 FAILED 1 of 6 (exit 75 after 66.1 s): Stop 3's serial closes, a src cause; blocked |
| A3 | test_node 261201-042853-1d8bbc (done: 3 of 3 failed), loop_yield 261201-042912-b536ae (done: failed, allocations 0.301), t10 261201-050417-7db826 (done: failed, the 20 s bound) |
| A4 | docs/perf/arm64-flakes.md |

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
