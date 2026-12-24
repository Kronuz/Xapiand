# stop-registry-task: journal

State: waiting on jobs 261224-151531-d85711 261224-151535-b1b1bf 261224-151541-972c13 261224-151600-8c3935 261224-151608-99ad11 261224-151627-ab018d 261224-151636-d0fa2c 261224-151656-296e9c 261224-151705-2e3998 261224-151724-17a8d9 261224-151746-40ce6b 261224-151807-68fdc9 261224-151830-999013 261224-151843-9d331a (fix round 4, code 86878762c, head 4ccc76e21)
Quest: .campaign/xapiand/quests/stop-registry-task.md (the lead's; never edit it)

Keep this current and commit it with the work, so a fresh contributor can continue. `campaign
status` reads State and the first step under Next. State is one of: working, waiting on jobs <ids>,
ready for review, fixing <findings>, blocked on <who>: <what>.

## Doing

Fix round 4: the correctness re-check of round 3 (reviews/stop-registry-task-correctness.md, last section, CHANGES):
L1, L2, N1. Round 3 (owner V5's third round on the shard map's life) is in stop-registry-task-history.md.

1. L1: `destroyed` gains the parts no part ran, over rpc_pair.h's `Pair` (a real `rpc::Client` at node 1 and
   `rpc::Service` at node 2; the Root fixture stays test_shard_map's): `ask` (node 2 holds the map's ask until the
   map is gone, then refuses it: the reply's off-loop lambda and its post, site 4), `found_answer` (this node's
   found held at a fake ReplicaCalls past the end, then failed from the test's thread: site 7's post, which `found`
   never reached after the end: site-found-heard passed `found` alone), `served` (a served call posted
   behind a held home loop, past the end: site 5's post) and `served_op` (a leading map's served call whose root op is
   held on the group loop past the end: site 5's root answer). An ended map answers no served call: the caller's
   call ends `timed_out` at its deadline (both served parts check it; a live call is answered first).
2. L2: closed by the reviewer's probe 261224-133325-f30770 (lead, msg after it ended; review at Xapiand:7658bf989):
   each of the five earlier parts aborts at its own site's mutant. L1 widened to its four uncovered mutants
   (ask_reply_post 446, serve_post 475, serve_answer 485, found_heard_post 978) plus site-ask-home: one
   `--fails-without` job each, `destroyed PART` alone (one part per process: timer, root_op, found, found_answer,
   place, lookup, ask, served, served_op). Mutants use the probe's lines and sed, as branches off the code commit
   (`.scratch/xapiand/stop-registry-task/mutants.sh`, no checkout).
3. N1 (lead: yes): `Life::m` is a `std::mutex`; stop.md's rule 2 says an end inside a handler hangs there.
4. Local (quiet light): plain build `destroyed` all parts, quiesce, quiesce_leading and test_route's five deadline
   cases (they call `stop()` from a post) pass; `served` at its mutant segfaults (139), `served_op` at its mutant
   fails its check (the call is answered); ASan `destroyed` passes; alone under ASan `ask` aborts heap-use-after-free
   at site-ask and at site-ask-home, `found_answer` at site-found-heard (in found_at's `heard` post), `found` at
   site-found-timer; `found` passes at site-found-heard (hence `found_answer`).
5. Mutant branches off 86878762c: site-{ask,ask-home,served,served-op,found-heard}, a1, s1-abort, s1-hang, s1-cause,
   life.

## Lifecycle: the shard map's life

The table (states x events) and its four rules are docs/mechanisms/stop.md, "The shard map's life", current at
86878762c (N1's plain mutex: an end inside a handler hangs there; an ended map answers no served call).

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

1. Read round 4's jobs (Evidence); on all green, State "ready for review" for the correctness re-check of L1, L2.
2. Round 3's build-test b6e5a9 failed only test_query_dsl_date_http (its first PUT answered 503, single node; the
   test sends no retry, flake-hunt R8's "a 503 can precede the create"): outside the file set, not a shard map path.
   If 9d331a repeats it, the lead's (a master job).
3. Not this quest's: test_indexing_restructure_crash's TSan abort in CI run 51623766157 (a hunt row); seed-rejoin's
   rare failure (under probe).

## Blocked on

None. (Round 1's widening was granted; src/engine/sync.* would let `must_not_block()` move to its one home: see
Rulings.)

## Evidence

Round 4, at 4ccc76e21 (mutants off 86878762c):

| Criterion | Evidence |
|---|---|
| A1 | 261224-151531-d85711 (stop_quorum 4x4 at the head, with A2's units); fails without: 261224-151724-17a8d9 (stop_quorum, all cases, A1 mutant c4c2f93db); the -vvv repro naming the task is the A1 section |
| A2 | at the head: 261224-151531-d85711 (destroyed all parts, quiesce, quiesce_leading, stop_quorum 4x4), 261224-151535-b1b1bf (ASan + UBSan) and 261224-151541-972c13 (TSan): destroyed, quiesce, quiesce_leading, route's five deadline cases (N1). Fails without, each part alone under ASan (L1): 261224-151600-8c3935 (`ask`, site-ask 5364f8350), 261224-151608-99ad11 (`ask`, site-ask-home f5e5e4fae), 261224-151627-ab018d (`served`, site-served 712a060a7), 261224-151636-d0fa2c (`served_op`, site-served-op 05b4b800d), 261224-151656-296e9c (`found_answer`, site-found-heard de51233c8); 261224-151705-2e3998 (destroyed, life mutant 4e5d329f6), 261224-151746-40ce6b (S1 abort 796c7f07d), 261224-151807-68fdc9 (S1 hang 6f3229dc8), 261224-151830-999013 (S1 cause b97be3e22). L2: the reviewer's 261224-133325-f30770 |
| A3 | `campaign verify`: build-test 261224-151843-9d331a at 4ccc76e21 |
| A4 | CI at the pushed head |

Earlier rounds' job tables and reads: stop-registry-task-history.md (rounds 1 and 3).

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
  Lines at 053322356; each site's test is `destroyed PART`, failing at mutant/stop-registry-task-site-NAME.
  1. lookup_until's post (338): hold. Part `lookup` (site-lookup).
  2. leader's root-op answer (385): hold. Part `root_op` (site-root-op).
  3. again's backoff timer (420, the CI site): hold. Part `timer` (site-timer).
  4. ask's reply (436, client loop): copies `home_` and the guard, names no member; its post (446): hold. Part `ask`
     (site-ask-home: the lambda reads `home_`; site-ask: the post's hold unchecked).
  5. serve's handler (468, transport loop): copies `home_`; its post (475) and root answer (485): hold. Parts
     `served` (site-served) and `served_op` (site-served-op; a value check: the ended map answers the call).
  6. place's post (793): hold. Part `place` (site-place). Its nested callbacks, found_all's `finish`, found_here's
     and lookup_until's inner run only inside a held handler or the owner's quiesce(), never on their own.
  7. found_at's `heard` (975, any thread): copies `home_`; its post (978): hold, part `found_answer`
     (site-found-heard); its retry timer (992): hold, part `found` (site-found-timer).
- `stop()` stays as `end()`: tests/cluster/test_route.cc calls it five times (from a post, never a handler). It is
  in the file set now, but N3 (drop them and `stop()`) is the lead's; not done this round.
- Round 4's mutants: local branches mutant/stop-registry-task-{site-*,a1,s1-abort,s1-hang,s1-cause,life} off
  86878762c, made by `.scratch/xapiand/stop-registry-task/mutants.sh` (the earlier five's diffs applied unchanged).
- L1's transport is rpc_pair.h's `Pair` inside test_shard_map.cc, not test_route's `Cluster`: `served_op` needs the
  Root fixture (a leading RootRecords), which test_route has not; `Pair` is the two-host fixture test_route builds on.
- N1: plain `std::mutex`. No hold is taken inside another: RootRecords::run, the client's replies, `heard` and the
  timers all post, and `asio::post` never runs inline; the earlier "a root op answered synchronously" does not occur
  (every `answer()` path goes through `run`).
- Rounds 1-2 rulings (S1 class, R1 class, R2, manager.cc): stop-registry-task-history.md, "Rulings of rounds 1-2".
- The probe stays scratch (never committed).
- Round 0's ruling (the fix in the shard map, not reconcile; its sites): stop-registry-task-history.md.
- A2's bound: STOP_OWN_WORK = 2 s (one root ask) + 5 s (SHUTDOWN_GRACE), against D16's 35 s.
- The test lives at tests/test_stop_quorum.py (the file set) and reuses
  tests/cluster/test_cluster_process.py's harness; registered as ctest `stop_quorum`.
