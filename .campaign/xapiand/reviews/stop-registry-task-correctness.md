# stop-registry-task review: correctness

Commit: 277bf2db7
Verdict: APPROVE
Date: 2026-12-24

## Evidence I relied on

- A2: 261223-210015-b44931 (test_stop_quorum, 5 rounds beside 4 busy loops at 6cf876ff2; stops 1.48 to 1.98 s
  against 7 s). 277bf2db7 differs from it only by the master merge, outside the test's inputs; CI is green on the
  branch head 77439a497 (run 51496507022), which differs from 277bf2db7 only in the journal.
- Fails-without: 261223-210020-b44608 at the mutant 2d0f4c64d (the two `Node::quiesce` lines removed, nothing
  else: `git diff 277bf2db7 2d0f4c64d`): `FAIL: node3's stop ends in its own work: 27.62 s, under 7 s`, a FAIL
  line, not a timeout or a crash.
- A3: 261223-210024-057a48 (build-test at 6cf876ff2).
- A1: the journal's -vvv probe log (`index_delete::reconcile`, manager.cc:1275). afd0ca run 16 has the same shape
  (first drain to its 5 s limit, Stop 2 to the 35 s deadline), and reconcile is the only detached task a start posts
  before Ready (src/manager.cc:1273-1275).

## What I checked myself

Scripts in `.scratch/xapiand/review-stop-registry-task-correctness/` (`run.sh MODE...` runs `early_stop.py`, a
variant of test_stop_quorum's cluster: 12 tombstones naming node3, node2 down, node3 restarted beside node1):

- 261224-024407-06abc5 at 277bf2db7, FAILED (exit 1):
  - `ready` (SIGTERM within 1 ms of node3's "Ready to Rock": msg-1's case): `FAIL: node3's ready stop exits 0
    (-6)`. The stop itself took 0.11 s and no registry task outlived the drain (the quiesce works: gone2 to gone11
    answered unknown at once), but node3 aborted in the drain (S1). Then `FAIL: node3 starts again`.
  - `admitted` (SIGTERM at "admitted node 3", before Ready): the same abort, `FAIL: ... exits 0 (-6)`.
  - `acked` (20 writes acknowledged by node3 itself after its restart, then the test's frozen-node1 stop): 3 of 3
    passed; every acknowledged write read back at node1 and node3.
- 261224-024409-55be09 at the mutant 2d0f4c64d (the base's behavior: no map quiesce), failed as expected:
  `ready` reproduced msg-1's stall in round 4 (`exits 0 (75)`, `36.11 s`, a registry task outlived the drain),
  and `admitted` aborted (-6) in round 1, as at the head: S1 is there without this branch's change.
- 261224-034722-97e8c6 at the quest's base 12d5de49a (`ready`, `admitted`): the attribution run for S1, queued.

Question 1 (read: shard_map.cc:291-410, node.cc:586-611, manager.cc:1514-1590, server.cc:757-859): on the
remote path, a lookup begun before the quiesce ends within its ask (2 s, shard_map.cc:381) and `again` answers
unknown (361), the redirect skipped (396); one begun after answers unknown in `Server::read`/`tombstones`
(server.cc:843-856) or in `lookup_from` (shard_map.cc:323); one on a backoff timer answers unknown when it fires
(at most 1 s); reconcile's own retry sleep is cut by `stopping()` (index_delete.cc:843-846). The leading-replica
path is the exception (R1).

Question 2: no root lookup runs after a write's acknowledgment on these paths; a create or attributes write whose
lookup is cut answers unknown and is not acknowledged, and `again` takes a write only where `again_after` says the
root did not take it. The `acked` runs (3 of 3) are the evidence.

Question 3: not covered. The lookup half is (the 0.11 s stop above), but a SIGTERM at Ready or at admission
aborts the node (S1): reconcile's first leave read its record before the quiesce and is in `drop_holding`'s
`in_chore` when the drain resumes it.

Question 4: the 7 s is `ASK_BOUND + SHUTDOWN_GRACE`, named after `ask_bound` (shard_map.cc:261) and
`SHUTDOWN_GRACE` (manager.cc:389), copied as literals; the mutant dies on a FAIL line.

## Findings

| ID | Blocking | Kind | Introduced | Finding | Evidence | Fix | Class | Regression |
|---|---|---|---|---|---|---|---|---|
| S1 | yes | defect | main, inside this quest's outcome (msg-1) | A stop right after a start aborts the node in Stop's drain (ASSERTS builds; a blocking wait on the drain thread otherwise). `drain_control` resumes the registry's tasks on the join thread through `run_control` (manager.cc:1471-1492), which runs the control io without marking the thread `reactor::inside_run()` (only `_rx->reactor.run()` does, manager.cc:837). A task that ends an `in_chore` there (index_delete.cc:384-388; here `drop_holding`'s write_intent, 614) destroys its `IndexChores`, whose destructor reaps the group on a worker only `if (group_ && reactor::inside_run())` (pool.cc:279) and otherwise destroys it inline: `~WorkGroup` waits, `check_may_block` (engine/sync.cc:48-63) sees a task on a scheduler thread and aborts. The branch does not cause it (its flag only turns unanswered lookups into unknown, and the drop runs after a present answer), but its outcome ("ends every index registry task inside the drain") and msg-1 ("if not, add the case") are this case. 97e8c6 at the base settles whether master aborts the same way. | 261224-024407-06abc5 log lines ~400-430 (stack: WorkGroup::wait < ~WorkGroup < ~IndexChores < in_chore<drop_holding> < asio_scheduler::post < run_control < join) | Run the drain's tasks as on the loop (mark the join thread inside_run for `run_control`, or reap whenever a task scheduler's thread destroys it); test: test_stop_quorum gains the SIGTERM-at-Ready case (`early_stop.py ready`), failing at 277bf2db7 (06abc5 is that run) | a registry task ended by the stop's drain runs as on the control loop | "" |
| R1 | no | gap | main | A lookup at a node that leads the root goes to `answer()` (shard_map.cc:327-341), whose root op completes through `RootRecords::run`; its continuation runs only `if (*alive)` (membership_root.cc:1415), and the root's close sets `*alive_ = false` (membership_root.cc:1504) before the group's close fails its pending reads. A lookup in that path at `Node::quiesce`'s root close is never answered: its task never ends and Stop 2 drains to 35 s, the quest's symptom at a stopping root leader whose read waits on a lost quorum. docs/mechanisms/stop.md's "A lookup in flight ends within its current ask's bound" overstates it. Not shown by a run. | file:line above | `run` answers its fallback once the root closed instead of dropping it; test: a leading map's read pending at the root's close answers unknown. Hunt candidate. | a root lookup in flight at an open node's quiesce ends within one ask | "" |
| R2 | no | nit | this branch | The `quiesce` unit case covers only the no-leader backoff; its "begun after" check passes without the `lookup_from` check, and the redirect skip has no test. The process test covers the change as a whole. | tests/cluster/test_shard_map.cc:407-430 | a case with a known leader whose ask is in flight | same as R1 | "" |
| R3 | no | nit | this branch | stop.md says local index work a detached task waits on is ended by Stop 3, but Stop 2's drain runs to the deadline before Stop 3. | docs/mechanisms/stop.md, "Root lookups at the stop", last paragraph | say what bounds that wait | doc accuracy | "" |

## Not run

- After S1's abort node3 did not start again within 30 s (`FAIL: node3 starts again`, 06abc5): the restart after
  an abort mid-`drop_holding` (an intent written, its drop not done) is unprobed; rerun `early_stop.py ready` on
  S1's fix and, if it still fails there, probe a kill -9 at the same point.
- R1 as a run (a stopping root leader with a read pending on a lost quorum).
- The registry's other detached tasks (manager.cc:185-292 replica steps and moves; pool.cc:1755 wakes) stopped
  mid-step; a SIGTERM before `Node` runs (`Node::quiesce` returns at `!running_`, node.cc:587).
- TSan on `quiesced_` (a plain bool, home loop only by reading).

## Re-check 1 (Commit 553d60b36)

Commit: 553d60b36 (code 9ab34e4c4; `git diff 277bf2db7 9ab34e4c4 -- src docs tests` read whole)
Verdict: APPROVE

### Evidence I relied on

- A2 261224-054228-bca8ab at 4554c51d5 (code 9ab34e4c4): shard map `quiesce`, `quiesce_leading`; stop_quorum
  `frozen`, `ready`, `admitted`, 4 rounds beside 4 busy loops, stops 1.06-2.44 s against 7 s.
- Fails-without: 261224-054231-019840 at the reap mutant 6cf9393b8 (`FAIL: node3's admitted stop exits 0 (-6)`,
  S1's abort); 261224-054234-11cfd6 at the registry mutant 0cfb3a2f6 (`FAIL test_shard_map.cc:458: REQUIRE(ready)`,
  R1's hang).
- TSan 261224-054245-072bef (quiesce, quiesce_leading, every stop_quorum case; no report). A3 261224-062701-11f773,
  284 of 284. 553d60b36 differs from 4554c51d5 only in the journal.

### What I checked myself

My probe's `admitted` mark is now "cluster: admitted node " (early_stop.py:70), the test's; rerun as
261224-064931-4fd769 at 553d60b36 (`run.sh ready admitted acked`), passed, exit 0: `ready` 6 of 6 (stops 1.06-1.15 s), `admitted` 6 of 6 (2.29-2.36 s), `acked` 3 of 3 (1.16-1.29 s, 20 of 20 writes acknowledged by node3, every one read back); in each, no "did not end" and node3 starts again. This is the case that aborted at 277bf2db7 (06abc5).

1. `must_not_block()` (pool.cc:178-185) against `check_may_block` (engine/sync.cc:48-63), thread by thread. A loop:
   both true. The join thread in `run_control` (manager.cc:1483-1493, `HostBinding` at 1485: to the AsioHost, a task
   current): both true, the S1 case. A task `engine::sync_wait` drives (`HostScope` to a `BlockingScheduler`): both
   false. A worker running a chore (no task current): both false. `destroy_roots` at Stop 2's end (manager.cc:1609,
   frames destroyed, no task current): both false. The one divergence is `BlockingAllowed::active()`
   (sync.cc:50), which `must_not_block` does not read (N1).
2. `inflight_`. Lock order: none; `inflight_`, `lookups_` and `quiesced_` are the home loop's only: registration is
   in `lookup_until`'s handler on `home_` (shard_map.cc:311-331), `quiesce()` runs inside `Node::quiesce`'s
   `at_home` (node.cc:589-593), and every completion reaches the wrapper on `home_` (the ask's reply is posted,
   shard_map.cc:416; `RootRecords::run` posts its answer, membership_root.cc:1413; the backoff timer is `home_`'s).
   Twice: no; `quiesce()` takes the map whole (`std::exchange`) before it answers, and a later completion finds no
   entry (shard_map.cc:323-326). Lost: no; the handler reads `quiesced_` before it registers, in the same
   home-loop handler, so a lookup posted before the quiesce and run after answers unknown unregistered. Outlives its
   caller: no more than before; an entry left at `stop()` (`*alive_` false) is destroyed unrun with the map, as
   the closures held it before. The wakeup: `quiesce()` calls each caller on the home loop; an `await_asio` caller
   on the control loop is posted there (task_asio.hh:322: inline only when that scheduler runs here), so the drain
   (the join thread) resumes it; a `blocking()` caller's promise is set.
3. "Unknown" for each caller, and its end: reconcile's `leave` throws on an unknown read or ack
   (index_delete.cc:646, 674, `unanswered`), reconcile logs it, the next leaves answer unknown at once and its
   attempt loop ends on `stopping()` (index_delete.cc:844-845); `index_delete::run` throws before any step
   (730) or reports the outcome unknown (751); `met`'s detached leave (810) is `leave`; `found_replica` answers
   unknown (pool.cc:1338); a resolve throws 503 (manager.cc:1810); a placement answers unknown
   (shard_map.cc:786, 802, 810). None of them retries on unknown. A write answered unknown at the quiesce may still
   be applied by the root, as after a timeout; every caller treats unknown as "maybe" (the delete's own message
   says so), none acknowledges it.
4. stop.md's lifecycle table is the lookup caller's (states held/answered against begin, answer, retry, quiesce),
   and it matches the code above. It is no table of the registry's tasks: stop.md:16-18 lists them in prose and
   omits `index_delete::met`'s detached leave (index_delete.cc:810), and says how only reconcile's lookups end (N2).

### Findings

| ID | Blocking | Kind | Introduced | Finding | Evidence | Fix | Class | Regression |
|---|---|---|---|---|---|---|---|---|
| S1 | no | defect | main | Closed. The reap runs on a worker on every thread `check_may_block` would abort on, the join thread in `run_control` included; the `ready` and `admitted` cases fail without it (019840) and pass with it (bca8ab, 072bef). | pool.cc:178-185, 293; 019840, bca8ab | - | a registry task ended by the stop's drain runs as on the control loop | 019840 (mutant 6cf9393b8) |
| R1 | no | gap | main | Closed. A leading map's lookup whose root op the close drops is answered unknown at the quiesce; `quiesce_leading` fails without the registry (11cfd6) and passes with it. | shard_map.cc:311-341; 11cfd6, bca8ab | - | a root lookup in flight at an open node's quiesce ends within one ask | 11cfd6 (mutant 0cfb3a2f6) |
| R3 | no | nit | this branch | Open, narrowed. stop.md now says Stop 2's drain waits up to the deadline (right), then "what is left then is cancelled by Stop 3": at the deadline the control's unfinished tasks are left running and the process exits 75 (manager.cc:1606-1611; stop.md's own lines 18-19); `DatabasePool::finish` cancels no turn wait (pool.cc, `finish()`: `finished_`, `stop_wakes`). | docs/mechanisms/stop.md, "Root lookups at the stop", the paragraph after the table | say "is left running and the process exits 75" | doc accuracy | "" |
| N1 | no | nit | this branch | `must_not_block()` restates `check_may_block` without its `BlockingAllowed::active()` exemption (sync.cc:50). Inside a `BlockingAllowed` scope with a loop or a non-blocking task current (a groups chore thread, groups.cc:87, whose `task::blocking_scheduler` is no `engine::BlockingScheduler`) it reaps where an inline join is allowed (harmless: `~WorkPool` runs what is queued) and `place_replica`'s assert is stricter than the rule. I found no caller there (`place_replica` runs in chore lambdas on workers, pool.cc:1327, 1399). The journal's follow-up (`engine::may_block()` in sync.h, used by both) settles it; there it should say whether `BlockingAllowed` counts. | pool.cc:178-185, 1221; sync.cc:48-63 | the follow-up, one rule in sync.h | the rule has one home | "" |
| N2 | no | nit | this branch | stop.md's list of the registry's tasks (lines 16-18) omits `index_delete::met`'s detached leave (index_delete.cc:810), and states how only reconcile's root waits end; the others' (replica steps, wakes, schema moves, the leave) are covered by the same lookup rule and the "other waits" paragraph, but unnamed. | docs/mechanisms/stop.md:16-18 | add the leave; one line per task kind on what ends it | doc accuracy | "" |

Not run: R2 (the not-leader redirect after the quiesce, no unit case; the journal defers it to R1's hunt); the
registry's other detached tasks stopped mid-step (replica steps, wakes, schema moves) as runs; TSan again (no race
left open by the reading above; 072bef covers the new map).

## Re-check: fix round 3, the shard map's life (Commit 917988323)

Commit: 917988323 (code 9bca35de6; `git diff c07956382..9bca35de6 -- . ':!.campaign'` read whole, with
src/cluster/shard_map.cc at 9bca35de6, node.cc's unbind, membership_root.cc's `run`, the journal's lifecycle table
and class sweep)
Verdict: CHANGES

### Evidence I relied on

None of round 3's jobs has passed yet: at review time 261224-132728-5afbc3 (ASan + UBSan `destroyed`),
261224-132733-55b312 (life mutant 3fced5ab2), 261224-132737-99c2b4 (stop_quorum 4x4) and 261224-132744-b6e5a9
(build-test) are queued, and CI at 917988323 is running. The answers below are from the code; L2 waits on my probe.

### The six questions

1. Destroyed from inside a handler: `Life` is shared, and every handler holds the copy it captured (`hold(*life)`,
   shard_map.cc:337, 384, 419, 445, 474, 484, 792, 977, 991); `end()` locks the member `life_` only inside the
   destructor's body (shard_map.cc:121-132), released before the members go. No locked mutex is destroyed: the
   running handler's capture keeps `Life` alive past its own unlock. A destruction inside a handler is allowed by the
   recursion and then is a use-after-free on return (found_here's lambda calls `found_here` after `answered`,
   shard_map.cc:961-964). Node cannot do it: the map is destroyed only at node.cc:651, on the thread that blocked on
   posts to every loop at node.cc:642-647, so never on home. The header states the contract (shard_map.h, `~ShardMap`).
2. Lock order: `Life::m` is taken by handlers on the home loop and by `end()` on the destroying thread. That thread
   (manager.cc:1653 → Server::unbind → Node::unbind) holds no lock; the root answers by a post to home, never inline
   and never under a root lock (membership_root.cc:1480, 1488); `asio::post` never runs inline. No cycle.
3. Members before the check: none. The off-loop callbacks (ask's reply, shard_map.cc:436-443; serve's call,
   468-473; found's `heard`, 975-976) copy `home` and `life` and name no member before the hop; every on-loop
   handler holds on its first line. The uncaptured nested callbacks (place's steps 803, 838, 845; found_all's
   `finish`; found_here's; lookup_until's inner 348) run only inside a held handler or the owner's `quiesce()`.
4. Unbind's ordering: unchanged against the quiesce answer, which stays at node.cc:593. The map's end moves from a
   post before the two drain rounds to `shard_map_.reset()` after them (node.cc:642-651). In that window a
   quiesced map's handlers ask nothing (shard_map.cc:375, 413, the redirect gated at 450); everything they name
   (root_, client_, membership_, hints_) is reset after the map (node.cc:652-659); `end()` waits for a running handler.
   A closed node's lookups in flight keep trying through the two rounds (an ask on the stopped transport fails, a
   timer fires after the reset and returns at its hold), as they already did through the request drain before.
5. Sub-cases: they cover the backoff's timer, the root's op answer, a found's retry, a place's post and a lookup's
   post. They do not cover the ask's reply or serve (L1). That each sub-case fails alone at its own site is a
   journal sentence; 55b312 runs the five in one process. Probe f30770 shows each one fails at its own site's mutant (L2, closed).
6. Cost: 42 ns per uncontended hold and 12 ns per `shared_ptr` copy on this host (rmutex.cc, below). A view hit
   (`shards`, `record`, `stamped`) takes no hold. A miss takes two (the lookup's post, then the root's answer or the
   ask's reply), and a served call takes two. Each sits beside an asio post and a root op or an RPC (microseconds to
   milliseconds), so none is on a per-request hot path.

### Findings

| ID | Blocking | Kind | Introduced | Finding | Evidence | Fix | Class | Regression |
|---|---|---|---|---|---|---|---|---|
| L1 | yes | gap | this branch | Three handler paths in the class sweep have no fails-without test (probe f30770: their mutants pass `destroyed`): site 4, the ask's reply (the off-loop lambda that read `this->home_` before the hop: the product hole the journal names, now a copy) and its post; and site 5, serve's handler, its post and its root answer (unchecked before this round); and site 7's `heard` post (shard_map.cc:978; the journal credits it to "a found's retry", whose pending handler at the reset is the retry timer). Life mutant 3fced5ab2 (`~ShardMap` without `end()`) does not revert site 4's copy, and no `destroyed` sub-case runs either path. | journal "Rulings I made" 4-5; shard_map.cc:436-446, 468-485; test_shard_map.cc `test_destroyed`; probe 261224-133325-f30770 mutants `ask_reply_post`, `serve_post`, `serve_answer` and `found_heard_post`: all four pass `destroyed` | sub-cases with a real `rpc::Client`/`Service` (test_route's fixture, the file set widened): an ask whose reply arrives after the map's reset, a served call posted, a served call whose root op answers after it, and a found's answer posted after it; each one fails at a mutant of its site (the reply lambda reading `home_`; the hold check removed) | no handler runs `this` after the map ends | 3fced5ab2 does not cover it; per-site mutants needed |
| L2 | no | gap | this branch | Closed by probe 261224-133325-f30770 (exit 0, ASan + UBSan at 917988323): with one site's hold check disabled at a time, each of the five sub-cases aborts with heap-use-after-free in its own sub-case (lookup's post at :338, root's op at :385, backoff's timer at :420, found's retry timer at :992, place's post at :793), and the unmutated run passes. The same run shows found's `heard` post (:978) uncovered: its mutant passes `destroyed` (folded into L1). | f30770's log, /Users/kronuz/.scratch/campaign/jobs/261224-133325-f30770/a1/log | - | as L1 | f30770 |
| N1 | no | design | this branch | No path re-enters a hold: the root posts its answers, `heard` and the replies post, and `asio::post` never runs inline. The recursion only turns a forbidden destruction inside a handler from a hang into a silent use-after-free (Q1). A plain `std::mutex` costs less per hold and makes that mistake hang where it happens. Keeping the recursive one is fine; owner's or contributor's call. | membership_root.cc:1480, 1488; shard_map.cc:961-964, 975-980 | optional: `std::mutex`, the comment in shard_map.h updated | - | "" |
| N2 | no | cost | this branch | 42 ns per hold, two per lookup miss or served call, none on a view hit; no per-request hot path (Q6). | rmutex.cc on this host, 3 reps 41.9-43.1 ns | - | - | "" |
| N3 | no | nit | this branch | `stop()` stays only for test_route.cc's five calls; the journal's follow-up (drop them, the destructor the one end) is the lead's. | journal, Rulings | the follow-up | one end of the map | "" |

Not run: L1's ask and serve paths (they need test_route's fixture; this re-check builds no new test). Probe
261224-133325-f30770 (`.scratch/xapiand/review-stop-registry-task-correctness/life_mutants.sh`) ran after the first
write of this section and closed L2.
TSan of the new hold was not run: the only shared state is `Life` under its mutex, read on home only. The recursive
mutex cost was measured with `rmutex.cc` in the same directory (`quiet light`, `c++ -O2`), not in the product.
