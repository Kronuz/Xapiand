# stop-registry-task: journal

State: waiting on jobs 261223-210015-b44931 261223-210020-b44608 261223-210024-057a48
Quest: .campaign/xapiand/quests/stop-registry-task.md (the lead's; never edit it)

Keep this current and commit it with the work, so a fresh contributor can continue. `campaign
status` reads State and the first step under Next. State is one of: working, waiting on jobs <ids>,
ready for review, fixing <findings>, blocked on <who>: <what>.

## Doing

- Round 1 code done: an open node's quiesce quiesces its shard map, so a root lookup in flight
  answers unknown within its current ask (2 s) instead of asking again to its caller's bound.
  Local (iteration, not evidence): test_stop_quorum 3 of 3 beside 4 busy loops on the fix (stops
  1.52, 1.54, 1.55 s) against 27.04 s at the base; cluster_shard_map quiesce, read, view_close
  pass.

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

1. Read 261223-210015-b44931 (A2), 261223-210020-b44608 (A1, A2 at the mutant) and
   261223-210024-057a48 (A3); CI on the pushed branch (A4).

## Blocked on

Lead: the fix's owner is outside the file set. Files it needs: src/cluster/shard_map.h,
src/cluster/shard_map.cc, src/cluster/node.cc, tests/cluster/test_shard_map.cc,
tests/cluster/CMakeLists.txt (registers tests/test_stop_quorum.py and the `quiesce` case). Built
there anyway; please widen. None is a query-floor-wiki or cert-ca-replace file as far as I know.

## Evidence

| Criterion | Evidence |
|---|---|
| A1 | [manual] the A1 section (probe build at 27a13b91b, logs under ~/.scratch/xapiand/stop-registry-task); the repro as a job: stop_quorum at the mutant 2d0f4c64d (Node::quiesce without the map's quiesce, --fails-without): 261223-210020-b44608 |
| A2 | stop_quorum 5 rounds beside 4 busy loops at 6cf876ff2: 261223-210015-b44931; at the mutant 2d0f4c64d (--fails-without): 261223-210020-b44608 |
| A3 | build-test at 6cf876ff2: 261223-210024-057a48 |
| A4 | <CI after push> |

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

## Rulings I made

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
