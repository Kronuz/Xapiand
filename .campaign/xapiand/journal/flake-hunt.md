# flake-hunt: journal

State: waiting on jobs 261217-104810-374aa8 261217-104818-f97d02 261217-104823-85ad3c 261217-104827-cf4342 261217-104830-1e7eb9 261217-104836-722eb5
Quest: .campaign/xapiand/quests/flake-hunt.md (the lead's; never edit it)

Keep this current and commit it with the work, so a fresh contributor can continue. `campaign
status` reads State and the first step under Next. State is one of: working, waiting on jobs <ids>,
ready for review, fixing <findings>, blocked on <who>: <what>.

## Doing

- Probes (scratch copy with PROBE prints, ~/.scratch/xapiand/flake-hunt/probe): three 16 rounds, schema_record
  16, cold_lagging 4, at load 9 to 57: no failure recurred; down stamps 1088-1539 ms, first window 0 asks.
  Single runs of the fixed parity delete, multishard, schema_record, three, leader_restart: all OK.
- Session 1 (2026-12-17): read the failing logs of every row; test-side fixes drafted in
  tests/cluster/test_cluster_process.py and test_cluster_parity.py; reproducing under load next.
  Local build: `build/` (RelWithDebInfo, ASSERTS, -G Ninja) with deps in `build-deps/` (both ignored).
  Repro: `python3 tests/cluster/test_cluster_process.py build/bin/xapiand CASE ROUNDS HOGS` (new
  ROUNDS/HOGS mode), under `quiet light`.

## Next

1. Round 4: read the round's jobs (name_recovery x20 beside 4 busy, free_ports and its mutant, parity blob, the
   gate, the full suite) and CI run 50130333857 at the pushed head Xapiand:3761a325c (in progress at 10:48);
   fold failures. The gate ran beside this round's 20-round jobs: a failure only under that load gets a rerun alone.

## Blocked on

0. For the lead: CI at Xapiand:64b3fda94 failed two sanitizer rows outside this round's cause: test_node under TSan
   (C++ unit test, not in the file set; run 50025430730 job 154209448101) and cluster_process_leave under ASan
   ("node leave on node1 exits 1: refused: unavailable: no root leader answers", job 154209448169). master's CI
   passed both at 50788814b; the push of Xapiand:019d017ec runs CI again; a recurrence comes back as a hunt row.

1. Product, routed by the lead to clean-close (msg-1): a root replica's close waits on a learner's install
   flight (src/cluster/membership_root.cc:1408) past the 35 s stop budget (src/manager.cc:401).
2. Product, outside the file set: the token DELETE route answers a refused revoke (the node no longer leads,
   src/cluster/joins.cc:227, or the root's commit failed, src/cluster/membership_root.cc:671) as 404 `no token
   N` (src/cluster/server.cc:448). Recommend 503 naming the cause (the commit did not apply), so a caller
   resends instead of reading the token as gone. The test resends either way (R6); not proven which refusal the
   failing round saw: the next A3 run of three prints every answer.
5. For the lead: register the case `free_ports` with ctest: add `free_ports` to the `foreach(c ...)` list in
   tests/cluster/CMakeLists.txt:105 (outside the file set). Until then it runs as its own A2 job.
6. For the lead: CI at Xapiand:7a913d750 (run 50080723785, Linux TSan) failed restore_twice (all 3 stops: the
   holder's cache missed once it logged itself down, 0 asks; flakes.md "Open") and parity blob (a 503 at the first
   PUT, now resent: R10). restore_twice is open: each stop now lists the holder's whole cache drops, so the next
   failure names the cause or rules `ShardMap::changed` out; a product cause goes to you (shard_map.cc is outside the set).
3. Same port picker outside the file set: tests/test_index_delete_http.py, tests/test_index_delete_gate_bench.py
   (one-delete's).
4. test_loop_yield :855 is diagnosed only (indexing-restructure's file): docs/dev/flakes.md.

## Messages

- msg-5 (gate 8f1959: name_recovery's port taken by another harness process; loop_yield and index_delete_http):
  (1) fixed: `free_port` reserves each port it hands out across processes, a byte of /tmp/xapiand-test-ports.lock
  locked with `fcntl.lockf` for the process's life (R9); case `free_ports` shows two processes at once share none
  and a third reserves the first's only after it ends; the mutant (`reserve` always yes) fails it (96 shared,
  locally). (2), (3) recorded in flakes.md "Routed elsewhere", not fixed here. The gate runs alone this round.
- msg-2 (delete_down, placement): delete_down's "x5: solo deletes it too" is solo's 504 through `deleted_answer`,
  covered by round 2's fix (flakes.md, parity delete section). placement's "implicit ... shards []" is a cause, not
  "seen once": `PUT /implicit/doc` met pass_gates' 503 (root record unanswered while node1 flapped) and the test
  read a 503 as the create's answer; placement's three PUTs and routing's create now go through `landed` and want
  2xx (flakes.md "A write refused at its record read"). Round 2's full suites passed both cases.
- msg-3, msg-4 (restore_deadline, restore_twice): one cause. The 503 is pass_gates' record read
  (src/server/search_views.cc:2969), refused before the schema save: the holder's cached record was emptied by a
  root change heard after the warm (a late keepalive naming the path, 1.5 s was the test's guess; or a leader
  moved), and with no root leader the read misses. The mechanism is right (a write with no root answer waits for
  it); the test's window was wrong. `leaderless_save` now warms until a PUT asks the root nothing and checks the same
  once the others stop, at most STOPS (3) stops, each listed (R8). schema_deadline shares it. 20-round jobs below.

- msg-1 (lead: three's A3 job failed round 17 at the revoke; B1 routed to clean-close; date test in the set):
  the revoke check prints its list and every answer and resends a refused revoke (R6, flakes.md "A revoke
  refused while the root is busy"); tests/test_query_dsl_date_http.py takes `free_port`; three's A3 rerun queued.

## Evidence

| Criterion | Evidence |
|---|---|
| A1 | docs/dev/flakes.md (one section per row, evidence named); round 4 gate 261217-104836-722eb5 at Xapiand:3761a325c (pending); round 3's 261217-065318-8f1959 failed 3 of 236 under heavy load (msg-5); round 2's 261217-015525-47398e passed |
| A2 | round 4 at Xapiand:3761a325c: free_ports 261217-104818-f97d02, its mutant (mutant/flake-hunt/no-port-reservation, Xapiand:1749221d2, --fails-without) 261217-104823-85ad3c; departure_voters x20 261217-065323-6c550a (lead's fix, passed); test causes, each bound named in docs/dev/flakes.md; case jobs below; date DSL test with `free_port` 261217-015443-caa1b6 (pending) |
| A3 | Round 4 at Xapiand:3761a325c, 20 rounds beside 4 busy: name_recovery 261217-104810-374aa8, parity blob 261217-104827-cf4342; full suite 261217-104830-1e7eb9 (all pending). Round 3 at Xapiand:f362eb435, passed: restore_deadline 261217-065251-668197, restore_twice 261217-065257-7f6e85, placement 261217-065304-2a9b1a, full suite 261217-065311-c84fbf. Older: Round 3 at Xapiand:019d017ec, 20 rounds beside 4 busy processes: restore_deadline 261217-063028-5c77bf, restore_twice 261217-063030-588c3c, placement 261217-063032-3e03d8; full suite 261217-063034-560fc5 (all pending). Round 2, all passed except d04711 (restore_deadline, msg-3), at Xapiand:64b3fda94: three 261217-015414-0d8996, multishard 261217-015419-861806, schema_record 261217-015423-24f5f4, cold_lagging 261217-015427-334d8f, paused 261217-015431-b92cd3, parity delete 261217-015439-105c0f, leader_restart (2 busy) 261217-015435-de9e5e; full suite x3 261217-015447-d04711 (failed: restore_deadline), 261217-015515-dc3b60, 261217-015520-2a263d (236/236). Round 1 at Xapiand:3d4421f0a: three 261217-011447-05e87b FAILED round 17 at the revoke (msg-1, fixed in round 2) |
| A4 | [artifact] docs/dev/flakes.md; hunt rows marked by the lead |

No product cause found in the fixed rows, so no fails-without mutant: every fixed cause is the test's (A2's second
clause). Port collisions (leader_restart, paused) are Linux CI's: macOS jobs cannot show the failure, only that
the picker works under load.

## Result

<pending>

## Rulings I made

- R1 free_port() picks a random port below the kernel's ephemeral range (Linux
  ip_local_port_range, macOS/FreeBSD net.inet.ip.portrange.first), bound once to check it is free
  and never handed out twice in one process; ports 18762/18763 are skipped (Detent's VMs).
- R2 Every node logs `--log microseconds` (Process argv): stamps taken at the call, read by three's down check.
- R3 The case DELETE at node2 in parity `delete` goes through the same 504-retry as solo's: same 8 s budget.
- R4 schema_record's row 2 takes up to 3 windows; one window with no ask passes (a cache that never answers
  asks in every window).
- R6 three's revoke is resent every 0.5 s for up to 15 s while refused (`revoke_at_leader`): a revoke is
  idempotent at the root (src/cluster/tokens.cc:188).
- R7 tests/test_query_dsl_date_http.py imports `free_port` from tests/cluster/test_cluster_process.py, as
  test_cluster_parity.py and stall_probe.py do: one picker.
- R8 leaderless_save's precondition is measured, not slept: the holder's cache answers a PUT with no schema with
  no root ask, checked after the stop too; STOPS = 3 stops bound the retry. A first write's 503 is sent again
  (`landed`, 30 s) wherever a test reads its create (placement, routing): a 503 can precede the create.
- R9 The port reservation is one file of byte-range locks (`fcntl.lockf`, offset = port) at a fixed
  /tmp/xapiand-test-ports.lock, not $TMPDIR (per-user or per-job on macOS and in CI's FreeBSD rows; the ports are
  the host's): no file per port left behind, released by the kernel when the process ends however it ends. Created
  0666, opened without O_CREAT when it exists (Linux protected_regular). free_ports uses a lock file of its own so
  other harness runs on the host cannot change its count.
- R10 parity blob's PUTs are sent again after each 503 for 30 s (`put_blob`), the class of R8's `landed` creates:
  a fresh index's group still electing answers 503 (R-P1); the check names the 503s it met.
- R5 Both scripts take ROUNDS HOGS (`rounds()`); A3 jobs run 20 rounds beside 4 busy processes.

## Lead, 2026-12-17 (round 3 addendum)

Gate 261217-063036-64b2e5 at 019d017ec failed only cluster_server_departure_voters (test_cluster_node.cc:756, `passed == 2`): during a root leader move node 1 refused leaves with "unavailable: the root is closed", which the test did not count as a leader move (only "did not commit"). Fixed at Xapiand:7a913d750 (the test counts both). Evidence requeued at the new head: restore_deadline 668197, restore_twice 7f6e85, placement 2a9b1a (20 rounds beside 4 busy processes each), full suite c84fbf, gate 8f1959, departure_voters x20 6c550a (A2).
