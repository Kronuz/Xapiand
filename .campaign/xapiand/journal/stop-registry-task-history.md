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

- A2 read-back failure at 78bf2f21a (261224-100151-db8e20), trimmed 2026-12-24; the probes 82f936, bd2512, ab6936
  and A2 at c07956382 (c2445b) all exited 0. Its analysis:

  - A2's rerun at the merged head, 261224-100151-db8e20 (code 78bf2f21a), FAILED in round 3, case frozen, at the
    read-back (tests/test_stop_quorum.py:146 at 78bf2f21a): `FAIL: every acknowledged write reads back at node3 after
    the restart (missing [0, 1])` (its log, ~/.scratch/campaign/jobs/261224-100151-db8e20/a1/log:8366). Every earlier
    step passed, the frozen stop in 1.15 s (log:8362).
    1. What node3 answered (lead's question 1): the job does not say. Its node directories were removed and the
       harness prints 40 lines per node. What it does show:
       - node3 serves the read itself from its own replica. It holds one of kept (rf 3), so `Node::route` serves a
         read at a holder in place (src/cluster/node.cc:701-703, `read && holds` answers nullopt), and
         `retrieve_document_view` opens it `DB_OPEN`, not linearizable (src/server/search_views.cc:2476-2480). So
         it is no routing answer and no relay to the leader.
       - Neither read got a 2xx with a wrong body, which `landed` returns at once. Each read failed its full 30 s
         bound: node2 is Ready at 10:10:42.549 (log:8441), node1's SIGTERM from the `finally` is at 10:11:44.116
         (log:8403). That is 61.6 s for d0 and d1 at 30 s each, then d2..d19 in about 1.5 s. node3's log has no line
         from 10:10:42.78 to 10:11:45.09 (log:8479-8480).
       - That leaves two readings. (a) node3's copy answers 404 for d0 and d1 while it holds d2..d19 (a hole, not a
         lag: a replica applies in log order). (b) node3 answers 503 for kept for about 60 s, and it cleared just
         before d2 was read.
       tests/test_stop_quorum.py now prints node3's last status and body for each missing read, node1's answer for
       the same document, and the lines of node1's and node3's logs that name kept (Xapiand:14359d120). A 404 at node3
       with a 200 at node1 is (a). A 404 at both nodes is a lost acknowledged write. A 503 is (b).
    2. Attribution (lead's question 2): three probes run the same loop, 16 frozen rounds of one case each beside 4
       busy loops, with the head's test (`--ref T=14359d120`), and count read-back failures:
       261224-101720-82f936 runs at the head 14359d120, 261224-101721-bd2512 at the pre-merge head 553d60b36, and
       261224-101723-ab6936 at master 212fb9cd0. On master the frozen stop check fails every round (the quest's bug).
       The loop does not stop there, so the read-back count holds at all three commits. The merges since 553d60b36
       bring no change on a PUT or a GET's path: shard.cc's hunks are RESTORE turns and counters, handler.cc's
       `DocIndexer::commit` is a bulk path, groups.* adds a test IO hook, membership_root.* is the root's pin index,
       and strata be39b21b..153f0d02 is placement-root aliases only. The prior is therefore a pre-existing flake
       that 4 pre-merge rounds were too few to show (1 failure in 12 frozen cases at the head). The probes decide it.
    3. Not yet ruled (lead's question 3). For (a) with a 200 at node1, the defect is a replica hole: a holder serves
       reads without acknowledged writes while it has later ones. For a 404 at both nodes, the defect is the loss of
       acknowledged writes. Both are durability defects outside this quest's file set, and I stop for the lead
       before fixing either. For (b), the test's bound is too short: `landed` gives each read 30 s
       (test_stop_quorum.py:143), and kept opening or not leading at node3 outlasts it. The fix there is the test's
       bound or a wait for the index's readiness.

## Rulings of rounds 1-2 (trimmed from the journal 2026-12-24)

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

## Fix round 3 (moved from the journal at round 4)

Fix round 3 (owner V5: third round on the shard map's lifetime; lifecycle table and class sweep below). CI run
51623766157 at 22ad6cdda, ASan + UBSan: `cluster_shard_map_quiesce` failed, `shard_map.cc:395` (`again`'s timer
handler) a member call on a destroyed `ShardMap` (invalid vptr), on the test's home loop thread.

1. Attribution: the test, made reachable by the quest. Without a quiesce a lookup's caller is answered by the
   chain's last act, so nothing of the map is pending once every caller is answered. The quiesce answers callers
   while a backoff's timer, an ask or the root's op is still pending. test_quiesce then destroyed `away` (never
   `stop()`ed: `*alive_` stays true) with its backoff timer armed, and the timer fired on root.io's thread before
   ~Root stopped the loop. The product followed the owner rule (`Node::unbind` posted `stop()` to the home loop
   before `shard_map_.reset()`), with one hole: an ask's reply and a found's answer start off the home loop and
   read `this->home_` before their hop, so a reply delivered after the reset reads freed memory.
2. Fix (the class: "no handler runs `this` after the map ends, whichever thread ends it"): `ShardMap::Life`, a
   recursive mutex and `alive`, replaces `shared_ptr<bool> alive_`. Every handler holds it from its first line and
   returns when `alive` is false; `~ShardMap` (and `stop()`) clears it under the mutex, from any thread. Off-loop
   callbacks copy `home_` and the guard and name no member before the hop. Node::unbind's posted `stop()` is gone:
   the destructor ends it.
3. Iteration (local, quiet light): `destroyed`, `quiesce`, `quiesce_leading`, `read`, `place` pass (RelWithDebInfo
   and ASan + UBSan); route's attributes_deadline and lookup_deadline (they call `stop()`) pass; stop_quorum 1 round
   passes (frozen 1.44 s, ready 1.14 s, admitted 3.20 s). At the mutant (`~ShardMap` without `end()`) under ASan each
   of the five `destroyed` sub-cases aborts alone with heap-use-after-free.

Round 3's evidence at ec4d0e054 (all ended: 9280d5, 0a9728, ced72d, 7a46d6, 5afbc3, 55b312, 99c2b4 passed as
expected; build-test b6e5a9 failed only test_query_dsl_date_http, a first PUT's 503):

| Criterion | Evidence |
|---|---|
| A1 | fails without: 261224-132657-9280d5 (stop_quorum, all cases, at the mutant 74cd97b5d: `Node::quiesce` without the map's quiesce, off ec4d0e054); the -vvv repro naming the task is the journal's A1 section |
| A2 | at ec4d0e054: 261224-132737-99c2b4 (quiesce, quiesce_leading, destroyed, stop_quorum 4x4), 261224-132728-5afbc3 (destroyed, quiesce, quiesce_leading under ASan + UBSan); fails without: 261224-132733-55b312 (destroyed under ASan at the life mutant 3fced5ab2: `~ShardMap` without `end()`), 261224-132702-0a9728 (S1 abort mutant 45fcebde2), 261224-132707-ced72d (S1 hang mutant 1bfef5895), 261224-132713-7a46d6 (S1 cause mutant 41c2fefb6) |
| A3 | `campaign verify`: build-test 261224-132744-b6e5a9 at ec4d0e054 |
| A4 | CI at the pushed head |

## Round 0's ruling (trimmed at round 4)

- The fix is in the shard map, not in reconcile: the class is "a root lookup in flight at an open
  node's quiesce asks again to its caller's bound". Its sites, all ShardMap::lookup_from/again
  (record, read, stamped, paths, tombstones, create, attributes, index_at, the blocking reads of
  register_indexes): one flag covers them; the not-leader redirect is skipped once quiesced too.
  Checked, not changed: `Server::ask` (a leave's nudge) answers not_connected at once after the
  quiesce (`serving()` is null) and an ask in flight ends at its 5 s; `found_at`'s retries are a
  create request's, bounded by its deadline and the HTTP stop's graces; local index work
  (wake_index, replica steps) has no root wait. A closed cluster of one is not quiesced: its own
  root serves its drain until unbind.
