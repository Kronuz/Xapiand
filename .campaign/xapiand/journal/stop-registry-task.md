# stop-registry-task: journal

State: ready for review (converge ruling 2026-12-24, design check APPROVE at 22ad6cdda; evidence reruns at this head)
Quest: .campaign/xapiand/quests/stop-registry-task.md (the lead's; never edit it)

Keep this current and commit it with the work, so a fresh contributor can continue. `campaign
status` reads State and the first step under Next. State is one of: working, waiting on jobs <ids>,
ready for review, fixing <findings>, blocked on <who>: <what>.

## Doing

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
- Lead, 2026-12-24 (design check F3): if A2's rerun hits the read-back again, classify it with the new print and file it in hunt.md (row 'stop_quorum_frozen: two acknowledged'); the quest does not loop on it unless node3's log ties it to the frozen life. A 404 at both nodes is a lost acknowledged write: it goes to the owner as a durability defect.

1. Read the three probes (82f936 head, bd2512 pre-merge, ab6936 master): the count of read-back failures at each
   and the new print's answers. Then answer question 3 above: stop for the lead on (a) or a loss, or fix the test's
   bound on (b).

## Blocked on

None. (Round 1's widening was granted; src/engine/sync.* would let `must_not_block()` move to its one home: see
Rulings.)

## Evidence

| Criterion | Evidence |
|---|---|
| A1 | 261224-071321-1ef543: stop_quorum (all cases) fails as required at the mutant 5c141ee47 (branch mutant/stop-registry-task-a1, off 10b1c28a7: `Node::quiesce` without the map's quiesce, --fails-without); the -vvv repro naming the task is the journal's A1 section (probe build at 27a13b91b, logs under ~/.scratch/xapiand/stop-registry-task) |
| A2 | at 78bf2f21a: 261224-100151-db8e20 FAILED (read-back, Doing above); at 4554c51d5: 261224-054228-bca8ab; fails without: 261224-054231-019840 (S1 abort mutant), 261224-054234-11cfd6 (S1 hang mutant); round 0 at 6cf876ff2: 261223-210015-b44931, mutant 2d0f4c64d: 261223-210020-b44608 |
| A3 | build-test at 28a1dfeef (code 9ab34e4c4): 261224-062701-11f773, 284 of 284, reused at the head 5db0b97c2 (rerun: the tool reuses it, no code since; 366fb1 before it hit the known restore_deadline flake and still shows failed: waive it) |
| A4 | <CI after push> |

Earlier rounds' job tables and reads: stop-registry-task-history.md ("Evidence of fix round 1").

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
