# stop-registry-task: journal

State: waiting on jobs 261224-071321-1ef543
Quest: .campaign/xapiand/quests/stop-registry-task.md (the lead's; never edit it)

Keep this current and commit it with the work, so a fresh contributor can continue. `campaign
status` reads State and the first step under Next. State is one of: working, waiting on jobs <ids>,
ready for review, fixing <findings>, blocked on <who>: <what>.

## Doing

- Evidence round (lead's msg after the re-check 1 APPROVE): stop.md nits R3, N2 (10b1c28a7, docs only); A1's fails-without
  re-run at a mutant of the current code (5c141ee47); A3 rerun at the head.
- Fix round 1 (review stop-registry-task-correctness, CHANGES at 277bf2db7): S1, R2, R3.
- S1's cause (review's 06abc5, node3's stack): the stop's drains resume the control's tasks on the join thread
  (`run_control`, manager.cc:1482), a task scheduler's thread that is not `reactor::inside_run()`. reconcile's
  `drop_holding` ends an `in_chore` there; `~IndexChores` reaped its group on a worker only `inside_run()`
  (pool.cc), so `~WorkGroup` waited inline and `check_may_block` aborted (-6) under ASSERTS, a blocking wait on
  the drain thread otherwise.
- Fix (pool.cc only): `must_not_block()`, the rule `engine::check_may_block` enforces asked without reporting (a
  reactor loop, or a task on a scheduler `sync_wait` does not drive); `~IndexChores` reaps on a worker whenever it
  holds. No manager.cc change.
- S1's second cause, after the abort was gone (the review's probe de99d5 at 75a396317 FAILED: ready 35.91 s exit 75,
  admitted 36.24 s; my repro: test_stop_quorum ready 8 rounds beside 6 busy loops, failed in round 1 and round 3;
  logs ~/.scratch/xapiand/stop-registry-task/r1/): a probe build (run_detached call sites, leave/drop steps) shows
  the task left is reconcile (manager.cc:1275), in its first leave's `server.read` (index_delete.cc:645), begun
  0.02 ms before the SIGTERM and never answered. node3 leads the root then (node1 and node3 are its voters), so the
  read is `ShardMap::answer` on its own root, `RootRecords::run` (membership_root.cc:1410-1418), whose answer runs
  only `if (*alive)`; `RootRecords::close` sets `*alive_ = false` (membership_root.cc:1505). The read is never
  answered and Stop 2 drains to the deadline: the review's R1, now shown by a run. Round 1's quiesce covered only
  the remote path. The base run 97e8c6 (12d5de49a) shows both: ready round 3 hangs 36.02 s (exit 75), admitted
  aborts (-6). Pre-existing, and the quest's outcome.
- Fix (shard_map.* only): the map holds each lookup's caller in `inflight_` from its start (`lookup_until`, on the
  home loop) to its one answer; `quiesce()` answers every one left unknown before the root closes, a late answer
  finds no entry. `lookup_from` is now one home-loop try. Lifecycle table in stop.md ("Root lookups at the stop").
- TSan 261224-040451-e70eff FAIL "node3's restart logs 'admitted node 3'": not a timing gap. node3's cluster id is
  2 in that run (join order): its own line was "admitted node 2", and the 3 was node2's. The mark is now "cluster:
  admitted node " (a node logs only its own admission, server.cc:272), and the 60 s wait is named START_BOUND.
  The review's early_stop.py has the same id assumption in `admitted` mode.
- Local (iteration) at 9ab34e4c4: test_stop_quorum ready 10 of 10 beside 6 busy loops (stops 1.05-1.19 s), where
  75a396317 failed 3 repros out of 3 within 3 rounds; cluster_shard_map quiesce, quiesce_leading, read, view_close,
  view_lead_loss, attributes pass.
- Local (iteration, not evidence) at d5da81eef: `ready` passes (stop 2.20 s), `admitted` passes (3.49 s); in both
  node2 and node3 start again within 30 s and every acknowledged write reads back: the review's unprobed second
  failure (no restart after the abort) does not occur once the abort is gone.

## A1: the registry task that outlives the drain

The task is `index_delete::reconcile` (src/database/index_delete.cc), the start's leave of deleted
indexes, posted by `setup_node_task` (src/manager.cc:1275, `run_detached`). It waits in a root
lookup (`Server::tombstones` / `Server::read` -> `ShardMap::lookup`) with `cluster::unrequested`'s
30 s bound. `ShardMap::again` asks again (backoff up to 1 s) while no root leader answers, and
nothing ends it at the stop: `Server::quiesce` requests `stopping()` and makes new root reads
answer unknown, but a lookup already in flight runs to its own bound. A stop that comes while it
waits, beside a root that lost its quorum (the stopping node was one of the two voters left),
holds the drain to that bound.

Named with a probe build (base 27a13b91b + `~/.scratch/xapiand/stop-registry-task/probe.patch`:
`run_detached` logs each task's call site as it starts and ends), -vvv:
1. cold_lagging, 9 rounds beside 4-6 busy loops (`repro.sh`, `repro_fast.sh`): node3's only
   registry task in every life is `manager.cc:1275` (reconcile), ~120 ms long, ended before the
   stop each time. The failing job's (261223-063759-4bc9c6) node3 ran 2.7 s from launch to SIGTERM
   under the suite, inside that window: its "1 tasks of the index registry" is this task. Its
   stop there: the first drain ran to its limit (Stop 1 at +5 s), Stop 2 drained past +30 s, the
   harness's `sample` suspended the process, "did not end" at the deadline, exit 75.
2. Deterministic, the new tests/test_stop_quorum.py at base+probe (`quorum.log`; node3's log in
   `~/.scratch/xapiand/stop-registry-task/a1-node3-stop.log`): 12 deleted indexes' tombstones
   name node3, node2 down; node3 restarts, node1 frozen at its first leave, node3 SIGTERMed 3 s
   later, node1 resumed:
   ```
   203603.996989 probe: detached #27 began at ../src/manager.cc:1275 (detached 1)
   203604.192824 Left the deleted index 'gone0'
   203607.196193 Received SIGTERM scheduling shutdown...
   203612.200865 Stop 1: the HTTP service          (the first drain ran to its limit)
   203612.201564 Stop 2: the autocommits
   203633.218350 The leave of the deleted index 'gone1' did not finish: The root did not answer ...
   203633.218744 probe: detached #27 ended (../src/manager.cc:1275)   (its read's 30 s bound)
   203633.229417 Stop 3: the indexes
   ```
   The stop took 27.04 s (FAIL against the test's 7 s). A lookup begun later passes 35 s and
   exits 75, as in the failing job.

## Next

1. Read 261224-071321-1ef543 (A1 fails-without) when it ends; CI on the pushed head (A4: the lead watches). The
   stop.md nits R3, N2 are in (10b1c28a7).

## Blocked on

None. (Round 1's widening was granted; src/engine/sync.* would let `must_not_block()` move to its one home: see
Rulings.)

## Evidence

| Criterion | Evidence |
|---|---|
| A1 | 261224-071321-1ef543: stop_quorum (all cases) fails as required at the mutant 5c141ee47 (branch mutant/stop-registry-task-a1, off 10b1c28a7: `Node::quiesce` without the map's quiesce, --fails-without); the -vvv repro naming the task is the journal's A1 section (probe build at 27a13b91b, logs under ~/.scratch/xapiand/stop-registry-task); supersedes 261223-210020-b44608, whose code changed |
| A2 | at 4554c51d5: 261224-054228-bca8ab; fails without: 261224-054231-019840 (S1 abort mutant), 261224-054234-11cfd6 (S1 hang mutant); round 0 at 6cf876ff2: 261223-210015-b44931, mutant 2d0f4c64d: 261223-210020-b44608 |
| A3 | build-test at 28a1dfeef (code 9ab34e4c4): 261224-062701-11f773, 284 of 284, reused at the head 5db0b97c2 (rerun: the tool reuses it, no code since; 366fb1 before it hit the known restore_deadline flake and still shows failed: waive it) |
| A4 | <CI after push> |

Fix round 1, second head 4554c51d5 (code 9ab34e4c4: the reap and the lookup registry):

| Job | What | For |
|---|---|---|
| 261224-054228-bca8ab | shard map quiesce, quiesce_leading; stop_quorum frozen, ready, admitted, 4 rounds beside 4 busy loops | A2 |
| 261224-054231-019840 | admitted, ready (3 rounds each) at the S1 abort mutant 6cf9393b8 (mutant/stop-registry-task-s1: reap condition back to `inside_run()`), --fails-without | A2 |
| 261224-054234-11cfd6 | quiesce_leading, then ready 6 rounds beside 6 busy loops, at the S1 hang mutant 0cfb3a2f6 (mutant/stop-registry-task-r1: `quiesce()` answers nothing in flight), --fails-without | A2 |
| 261224-054243-b1a31e | the review's probe, run.sh ready admitted acked | probe |
| 261224-054245-072bef | TSan: quiesce, quiesce_leading, stop_quorum all cases | probe |
| 261224-054247-366fb1 | build-test (campaign verify) | A3 |

Read: A2 bca8ab passed (quiesce, quiesce_leading; 4 rounds: frozen 1.13-1.26 s, ready 1.06-1.14 s, admitted
2.30-2.44 s); S1-abort mutant 019840 passed as fails-without (`FAIL: node3's admitted stop exits 0 (-6)`); S1-hang
mutant 11cfd6 passed as fails-without (`FAIL ../tests/cluster/test_shard_map.cc:458: REQUIRE(ready)`); TSan 072bef
passed (quiesce, quiesce_leading, stop_quorum frozen 1.23 s, ready 1.23 s, admitted 1.36 s; no report); the
review's probe b1a31e: ready 6 of 6, acked 3 of 3, admitted 2 passed then `FAIL: node3 logs 'admitted node 3'
again` in round 3, early_stop.py's own mark (node3's cluster id was 2), not the product; build-test 366fb1 FAILED
one test, cluster_process_restore_deadline "the RESTORE reached the schema save, which waits for the root (503
after 2.7 s)": the known flake (hunt.md:721, 2026-12-17 at 64b3fda94 on master, same message); 8 of 8 passed
locally at the head (restore_deadline and restore_twice, 4 each). Requeued: build-test 261224-062701-11f773 passed, 284 of 284.

First head 75a396317 (the reap only), read: A2 261224-040433-046262 passed (3 rounds, stops 1.24-2.58 s);
fails-without 261224-040540-03f783 at db05b0cc2 passed (`FAIL: node3's admitted stop exits 0 (-6)`; ready passed
there, so ready alone is not a reliable fails-without for the abort); build-test 261224-040454-e48197 passed (283
of 283); probe 261224-040448-de99d5 FAILED (ready and admitted hang 36 s: the second cause, above; acked 3 of 3);
TSan 261224-040451-e70eff FAILED one check, the admission mark (above), no TSan report. Base attribution
261224-034722-97e8c6 at 12d5de49a FAILED: ready passed 2 rounds then hung 36.02 s (exit 75), admitted aborted
(-6): both causes are on master. 261224-040437-14a9ec cancelled by the tool (277bf2db7 with the head's test).

Superseded by the merge of master (277bf2db7): 261223-205449-2f78da, 261223-205508-fbc84a; and
261223-205456-c7c2b9 (cancelled by the tool: base commit with the head's test, so "its test
changed"; replaced by the mutant job).

The mutant 2d0f4c64d (branch mutant/stop-registry-task, parent 277bf2db7) drops the two lines of
`Node::quiesce` that quiesce the map: the product's behavior at the base, the tests and the
`quiesce()` API kept.

Examined: 261223-063759-4bc9c6 (the failing job: node3's `sample` shows every thread idle and the
main thread in `drain_control`: a suspended coroutine, not a blocked thread).

## Result

<pending>

## Messages

- msg-1 (SIGTERM 5 ms after Ready, afd0ca run 16): round 1's quiesce did not cover it whole. The lookups end (the
  review's 06abc5: the stop took 0.11 s, no registry task outlived the drain), but the drain then aborted the node
  (S1). Fix round 1 adds the case: tests/test_stop_quorum.py `ready` (SIGTERM within 1 ms of "Ready to Rock") and
  `admitted` (at "admitted node 3", before reconcile settles), each failing at 277bf2db7 and passing at the fix.

## Rulings I made

- S1's class: "a group whose last owner is destroyed on a thread that must not block (a loop's, or a task
  scheduler's that is no loop: the stop's drain, `shutdown_wait`'s poll) never joins it inline there". The rule is
  named once in pool.cc, `must_not_block()`, which asks `engine::check_may_block`'s condition without reporting.
  Sites of `inside_run()` used as "may not block", all checked:
  1. pool.cc `~IndexChores` reap: the hole; now `must_not_block()`. It covers every `IndexChores` a task frame
     owns (found, found_replica, join_replica, index_delete's in_chore, ...), not only reconcile's.
  2. pool.cc `place_replica`'s assert (founder lock across I/O): the same hole as an assert; now
     `assert(!must_not_block())`. Its callers run it inside chores, on workers, where it holds.
  3. engine/sync.cc `check_may_block`: the rule itself, already counting a task scheduler's thread.
  4. reactor.h `launch_session` (`.deps`): a frame-pool choice for sessions, not a blocking one; not this class.
  The one copy left: `must_not_block()` restates sync.cc's condition because src/engine/sync.* is outside the file
  set. Recommended follow-up (lead's): move it to `engine::may_block()` in sync.h, used by `check_may_block` and
  pool.cc, so the rule has one home. No other quest holds sync.*.
- No manager.cc change (held by delete-race-whole): marking `run_control`'s thread `inside_run()` would fix only
  that thread; the reap condition is where the choice is made, so any thread that runs tasks without a loop is
  covered.
- S1's fails-without runs at a mutant, not at 277bf2db7: the tool cancelled the 277bf2db7 run with the head's test
  (261224-040437-14a9ec, "its test changed"). The mutant reverts only the reap condition, so it isolates the fix.
- R1's class, "a root lookup in flight at an open node's quiesce is answered at the quiesce", its sites: (1) an ask
  of the root leader in flight, (2) a backoff timer, (3) its own root's op at the leader, (4) the not-leader
  redirect. One registry covers all four. Tests: (2) `quiesce` (now < 500 ms, was one backoff), (3)
  `quiesce_leading` (new: the root's group loop held), (1) and (4) the process cases (`frozen`: node1 frozen, an ask
  in flight; `ready`/`admitted`: the leading read).
- The lifecycle table went in with the code this round, not ahead of it for a design check: the lead asked for the
  fix in this round (msg after de99d5). The design lens can review it with the round.
- R2 not done: a redirect unit case needs a placement server that answers not_leader naming another node over a
  real `rpc::Client`/`HostTransport` (test_cert_renewal's fixture scale); not cheap. The process test covers the
  stop as a whole; R1's hunt can carry it.

- The probe stays scratch (never committed).
- The fix is in the shard map, not in reconcile: the class is "a root lookup in flight at an open
  node's quiesce asks again to its caller's bound". Its sites, all ShardMap::lookup_from/again
  (record, read, stamped, paths, tombstones, create, attributes, index_at, the blocking reads of
  register_indexes): one flag covers them; the not-leader redirect is skipped once quiesced too.
  Checked, not changed: `Server::ask` (a leave's nudge) answers not_connected at once after the
  quiesce (`serving()` is null) and an ask in flight ends at its 5 s; `found_at`'s retries are a
  create request's, bounded by its deadline and the HTTP stop's graces; local index work
  (wake_index, replica steps) has no root wait. A closed cluster of one is not quiesced: its own
  root serves its drain until unbind.
- A2's bound: STOP_OWN_WORK = 2 s (one root ask) + 5 s (SHUTDOWN_GRACE), against D16's 35 s.
- The test lives at tests/test_stop_quorum.py (the file set) and reuses
  tests/cluster/test_cluster_process.py's harness; registered as ctest `stop_quorum`.
