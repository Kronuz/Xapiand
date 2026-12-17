# flake-hunt: journal

State: ready for review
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

1. Read the A2/A3 jobs (ids under Evidence); fold failures; then State "ready for review".

## Blocked on

1. Product, outside the file set (lead routes; recommend clean-close, whose A-criterion is a stop within the
   35 s bound): a root replica's close waits for a learner's install flight's answer
   (`RootRecords::close`, src/cluster/membership_root.cc:1408), up to the flight's 60 s timeout
   (docs/mechanisms/cluster-membership.md:103), past the stop's 35 s budget (src/manager.cc:401). Evidence:
   three's gate 261216-203900-70a250, node1 `root install under way to node 4` at 21:00:28, SIGTERM :30,
   `Stop 1` :58 (28 s). Options: (a) the close's wait ends at the stop's deadline (recommended: one
   budget); (b) a flight to a node that is stopping or down is abandoned at once. Test side not changed:
   Process.stop keeps 30 s.
2. Same port-picker class outside the file set: `bind(("127.0.0.1", 0))` in tests/test_query_dsl_date_http.py,
   tests/test_index_delete_http.py, tests/test_index_delete_gate_bench.py (the latter two one-delete's). Fix:
   the same below-ephemeral picker (tests/cluster/test_cluster_process.py `free_port`).
3. test_loop_yield :855 is diagnosed only (indexing-restructure's file): docs/dev/flakes.md last-but-one section.

## Evidence

| Criterion | Evidence |
|---|---|
| A1 | <no evidence yet> |
| A2 | <no evidence yet> |
| A3 | <no evidence yet> |
| A4 | <no evidence yet> |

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
- R5 Both scripts take ROUNDS HOGS (`rounds()`); A3 jobs run 20 rounds beside 4 busy processes.
