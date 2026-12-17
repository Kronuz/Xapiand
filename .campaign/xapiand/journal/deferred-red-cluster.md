# deferred-red-cluster: journal

State: ready for review (lead, 2026-12-16): 98dd6f passed at 7c24507b1; the lead's tests/utils_node.h (1fd88b7be) gates again at the head. A2's ALLOW change waits for the owner (gate change); naming is done.
Quest: .campaign/xapiand/quests/deferred-red-cluster.md (the lead's; never edit it)

Keep this current and commit it with the work, so a fresh contributor can continue. `campaign
status` reads State and the first step under Next. State is one of: working, waiting on jobs <ids>,
ready for review, fixing <findings>, blocked on <who>: <what>.

## Doing

- Round 1 at 7c24507b1: helper and joincap (3def65328). Gate build-test 261216-143758-98dd6f
  (--for A1, normal user: no regression). Pushed; CI 49922855959; arm64 dispatch 49922854314
  (its census row stays red until the A2 names and ALLOW land: it proves the arm64 ctest of the
  cluster scripts through the helper). Helper's root branch exercised with root simulated
  (geteuid/getpwnam/setgroups patched): exit 0, 1, SystemExit(77), exception -> 0, 1, 77, 1, the
  parent never runs the case (~/.scratch/xapiand/deferred-red-cluster/fork_check.py). The local
  quiet-light run of the cluster cases waited in the queue behind 5 light holds and was stopped
  unrun: the gate's ctest runs every cluster case.

## Next

1. Read gate 261216-143758-98dd6f, CI 49922855959 and arm64 49922854314.
2. On the lead's widening: the ReservedPort fix (tests/utils_node.h) and the A2 thread names.

## Root causes, FreeBSD run 49899764934 attempt 2 (48 failures)

Per-test output split from /Users/kronuz/.scratch/xapiand/lead/freebsd2.log
(script: ~/.scratch/xapiand/deferred-red-cluster/split.py).

1. Root refusal, 37 tests: every cluster_process_* and cluster_parity_* case (python scripts).
   Each case's segment prints "Can't run as root without the --uid switch" (main.cc:519), except
   founder_emptied (Timeout before logs) and root_close_in_flight, whose output shows the same
   start failure ("node1 founds and answers GET /" FAIL, "no node's state directory").
   Also `xapiand token` calls would be refused as root: the control socket answers the node's uid
   only (src/cluster/control.cc:156-158, owner = the server's geteuid, server.cc:788).
2. NOT root, 10 C++ tests: test_coverage_database, test_loop_yield, test_more_like_this, test_lua,
   test_stopword_search, test_node, test_endpoint_uuid, test_index_delete_node, cluster_parity_parts
   (and test_node's process cases). Their nodes run in the test process (XapiandManager::run) and
   never call demote() (main.cc:1148 is its only caller). Cause: tests/utils_node.h:41-58
   ReservedPort keeps the port bound (SO_REUSEADDR+SO_REUSEPORT) on FreeBSD because
   SO_REUSEPORT_LB is defined there; cluster's B31 claim (src/manager.cc:1306-1327) binds the HTTP
   port with SO_REUSEADDR only, which FreeBSD refuses beside a wildcard bind without SO_REUSEPORT
   (Linux allows two SO_REUSEADDR binds while neither listens; macOS releases the reservation).
   Evidence: test_node's log "The HTTP port 0.0.0.0:61717 cannot be bound: Address already in use",
   then "node setup failed ... status 69"; the others "node did not become ready" / child exit 2
   (test_index_delete_node.cc:1203). test_restore_stream (free_port(), no reservation) passed.
   FreeBSD was green at e2ac25970 (run 49514095297) with the same ReservedPort: B31 is cluster's.
3. NOT root, cluster_server_joincap: tests/cluster/test_cluster_node.cc:1612
   `CHECK(!std::getenv("CI"))` asserts CI has 127/8 local; FreeBSD's lo0 holds 127.0.0.1 only.

## A2: census offenders (arm64 run 49899765073, artifact arm64-rows-logs)

t1_census.log: `{"Xapiand:W": 4, "reactor": 4, "Xapiand:JC": 3, "Xapiand:MAIN": 3, "Xapiand:JL": 2,
"iou-wrk": 2, "Xapiand:JB": 1, "Xapiand:LOG": 1}` FAIL ['offender iou-wrk', 'offender Xapiand:JB',
'3 Xapiand:MAIN threads, want 1']. thread_stacks.txt names each:

- Xapiand:MAIN (LWP 37207): `cluster::Node::start()::{lambda()#6}`, src/cluster/node.cc:317
  `writer_.thread = std::thread(...)`, unnamed, inherits the creator's name.
- Xapiand:MAIN (LWP 37214): `cluster::ControlSocket::start()::{lambda()#1}`,
  src/cluster/control.cc:212, unnamed.
- Xapiand:JB (LWP 37206): src/cluster/groups.cc:134-136, the bulk loop, named "JB", not in ALLOW.
- iou-wrk-37205 x2: kernel io_uring workers of the JL loop's ring (37205 is Xapiand:JL); the
  kernel names them, the process cannot.

Census passed before cluster (runs 49514095051, 48222429187).

## Blocked on

Lead, file set (both outside the set; nothing else of round 1 waits on them):

1. tests/utils_node.h (the C++ FreeBSD failures, cause 2). Proposed: hold the reservation on Linux
   only, `#if defined(__linux__)` at both sites (lines 50 and 56), comment "Where a second
   SO_REUSEADDR bind of an unlistened port succeeds (Linux) the node's claim binds beside the
   reservation; elsewhere the port is released at once." Linux unchanged; FreeBSD behaves as macOS.
2. A2, census: src/cluster/node.cc:317 and src/cluster/control.cc:212 need set_thread_name; no
   existing allowed prefix fits them (they are not JL loops, JC chores, W workers or reactors).
   Options: (a) name them "CW" (cluster writer) and "CS" (control socket) and the lead widens
   ALLOW to `Xapiand:CW,Xapiand:CS,Xapiand:JB,iou-wrk`; (b) fold the writer into a JC chore and
   the control socket onto the node's loop (removes two threads, a design change in src/cluster);
   (c) only widen ALLOW. Recommend (a): JB and iou-wrk need ALLOW anyway (a named loop, kernel
   threads), and named threads keep the census meaningful.

## Evidence

| Criterion | Evidence |
|---|---|
| A1 | build-test 261216-162956-5a087b (passed at the head; e897b9 and 6fe7f8 failed on master flakes, hunt Xapiand:31c491812 and row 15; 98dd6f passed at 7c24507b1); spawn sites under Result; the root branch runs on FreeBSD after landing (A3) |
| A2 | `ci:49899765073` (arm64 run, artifact (t1_census.log, thread_stacks.txt): offenders named above by file:line; fix blocked on the file set |
| A3 | after landing |

## Result

Round 1 (3def65328): tests/spawn_user.py `as_node_user(work, run)`; every cluster script's entry runs
through it: test_cluster_process.py:3317 (main), test_cluster_parity.py:575 (main),
stall_probe.py:90 (main). Spawn sites it covers, all inside those entries:
test_cluster_process.py:217 (Process, the node), :262 (Process.call, `xapiand token`/CLI),
:455 (`--help`), :1698 (CLUSTER_TEST_SERVER legacy_layout); test_cluster_parity.py and
stall_probe.py start nodes only through test_cluster_process.Process. Doc: docs/dev/testing.md
"Unit tests (ctest)". joincap's CI check is Linux-only (test_cluster_node.cc:1612).

## Rulings I made

- R1: the helper drops the whole case to nobody (fork, setgroups/setgid/setuid) instead of adding
  `--uid` per spawn as test_index_delete_http.py does: the cases also call `xapiand token` over a
  control socket that answers the node's uid only, and copy/write files into node directories
  (5 copytree, 2 write_text, 1 mkdir), which root would leave root-owned. One drop covers the
  class; `--uid` per spawn would need a chown after each copy and a uid switch per CLI call. The
  parent stays root so it can remove the work directory from a root-owned build dir.
- R2: no C++ root helper: no C++ test execs the server (grep execv/posix_spawn/system: only gdb,
  sample, rm and the test's own binary); in-process nodes never demote.
- R3: joincap's `CHECK(!getenv("CI"))` holds on Linux only; the 127/8 case still runs on Linux CI.
- R4: the three tests/*.py with their own root code (test_index_delete_http.py:37-44,
  test_query_dsl_date_http.py:32-36, test_serialize_validation_date_http.py:44-48) are outside the
  set and pass as root (FreeBSD run 49899764934); they keep `--uid`, which also covers demote().
  Moving them to spawn_user is the lead's call (file set).
