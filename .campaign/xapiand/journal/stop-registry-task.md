# stop-registry-task: journal

State: waiting on jobs 261224-132657-9280d5 261224-132702-0a9728 261224-132707-ced72d 261224-132713-7a46d6 261224-132728-5afbc3 261224-132733-55b312 261224-132737-99c2b4 261224-132744-b6e5a9 (fix round 3, code 9bca35de6, head ec4d0e054)
Quest: .campaign/xapiand/quests/stop-registry-task.md (the lead's; never edit it)

Keep this current and commit it with the work, so a fresh contributor can continue. `campaign
status` reads State and the first step under Next. State is one of: working, waiting on jobs <ids>,
ready for review, fixing <findings>, blocked on <who>: <what>.

## Doing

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

## Lifecycle: the shard map's life (docs/mechanisms/stop.md, "The shard map's life")

`alive`: cleared only by `end()` (`~ShardMap`, `stop()`), any thread, under `Life::m`; read only under `Life::m` by
handlers on the home loop. Construction: `alive` true, nothing pending. Node: built in `Node::start`, quiesced at an
open node's `quiesce` (home loop), destroyed in `unbind` on the join thread after the transport drained.

| State | lookup posted | backoff / found-retry timer | ask reply, found answer (off loop) | root op answers | place / served call posted | quiesce | end |
|---|---|---|---|---|---|---|---|
| live | held, first try | next try | hop home; next try or answer | answer or ask again | runs | callers answered unknown | ended |
| quiesced | unknown at once | asks nothing; answer finds no entry | hop; no redirect; dropped | dropped | place's lookups unknown; served call answered | - | ended |
| ended | returns at hold | returns at hold | names no member; returns at hold | returns at hold | returns at hold | - | no change |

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

1. Read round 3's jobs (Evidence); on all green, State "ready for review" for the lead's review of round 3.
2. Not this quest's: test_indexing_restructure_crash's TSan abort in CI run 51623766157 (a hunt row); seed-rejoin's
   rare failure (under probe).

## Blocked on

None. (Round 1's widening was granted; src/engine/sync.* would let `must_not_block()` move to its one home: see
Rulings.)

## Evidence

| Criterion | Evidence |
|---|---|
| A1 | fails without: 261224-132657-9280d5 (stop_quorum, all cases, at the mutant 74cd97b5d: `Node::quiesce` without the map's quiesce, off ec4d0e054); the -vvv repro naming the task is the journal's A1 section |
| A2 | at ec4d0e054: 261224-132737-99c2b4 (quiesce, quiesce_leading, destroyed, stop_quorum 4x4), 261224-132728-5afbc3 (destroyed, quiesce, quiesce_leading under ASan + UBSan); fails without: 261224-132733-55b312 (destroyed under ASan at the life mutant 3fced5ab2: `~ShardMap` without `end()`), 261224-132702-0a9728 (S1 abort mutant 45fcebde2), 261224-132707-ced72d (S1 hang mutant 1bfef5895), 261224-132713-7a46d6 (S1 cause mutant 41c2fefb6) |
| A3 | `campaign verify`: build-test 261224-132744-b6e5a9 at ec4d0e054 |
| A4 | CI at the pushed head |

Earlier rounds' job tables and reads: stop-registry-task-history.md ("Evidence of fix round 1").

## Result

<pending>

## Messages

- msg-1 (SIGTERM 5 ms after Ready, afd0ca run 16): round 1's quiesce did not cover it whole. The lookups end (the
  review's 06abc5: the stop took 0.11 s, no registry task outlived the drain), but the drain then aborted the node
  (S1). Fix round 1 adds the case: tests/test_stop_quorum.py `ready` (SIGTERM within 1 ms of "Ready to Rock") and
  `admitted` (at "admitted node 3", before reconcile settles), each failing at 277bf2db7 and passing at the fix.

## Rulings I made

- Round 3's class sweep, "no handler runs `this` after the map ends": every callback of src/cluster/shard_map.cc
  that names `this`. `alive` is set false only by `end()` (`~ShardMap` or `stop()`, any thread, under `Life::m`) and
  read only under `Life::m` by handlers on the home loop; `quiesced_`/`inflight_` are the home loop's.
  1. lookup_until's post (311): hold. Test `destroyed` "a lookup's post".
  2. leader's root-op answer (357): hold. Test "its own root's op".
  3. again's backoff timer (391, the CI site): hold. Test "a backoff's timer".
  4. ask's reply (408, client loop): copies `home_` and the guard, names no member; its post (416): hold. No unit
     case: it needs a real `rpc::Client` (test_route's fixture, outside the file set).
  5. serve's handler (439, transport loop): copies `home_`; its post (444) and root answer (450), which had no check
     at all: hold. No unit case, as 4.
  6. place's post (754): hold. Test "a place's post". Its nested callbacks (765, 800, 807), found_all's `finish`
     (872), found_here's (923) and lookup_until's inner (322) run only inside a held handler or the owner's
     quiesce(), never on their own.
  7. found_at's `heard` (937, any thread): copies `home_`; its post (938) and retry timer (951): hold. Test "a
     found's retry".
- `stop()` stays as `end()`: tests/cluster/test_route.cc (outside the file set) calls it five times. Follow-up for the
  lead: drop those calls and `stop()`, the destructor being the one end.
- Round 3's mutants are refs mutant/stop-registry-task-{a1,s1-abort,s1-hang,s1-cause,life} off ec4d0e054, the lead's
  e337a7eff, 7dc9b1b85, 96263fdb6, 429a3e2c8 diffs applied unchanged; `-a1` moved from my old 5c141ee47 (local ref).
- Recursive mutex: a held handler's body may run another handler inline (a root op answered synchronously). The
  lock spans one handler's body, a caller's inline resume included; home-loop code never blocks, so `~ShardMap` on
  another thread waits at most one slice. `~ShardMap` from inside a handler of the map is a caller error.
- Rounds 1-2 rulings (S1 class, R1 class, R2, manager.cc): stop-registry-task-history.md, "Rulings of rounds 1-2".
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
