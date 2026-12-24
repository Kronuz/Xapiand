# stop-registry-task: journal history

Doing entries trimmed from the journal, oldest first.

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


## Evidence of fix round 1 (moved from the journal at the merged head 78bf2f21a)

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

