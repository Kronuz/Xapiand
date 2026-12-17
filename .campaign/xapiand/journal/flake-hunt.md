# flake-hunt: journal

State: working
Quest: .campaign/xapiand/quests/flake-hunt.md (the lead's; never edit it)

Keep this current and commit it with the work, so a fresh contributor can continue. `campaign
status` reads State and the first step under Next. State is one of: working, waiting on jobs <ids>,
ready for review, fixing <findings>, blocked on <who>: <what>.

## Doing

- Session 1 (2026-12-17): read the failing logs of every row; test-side fixes drafted in
  tests/cluster/test_cluster_process.py and test_cluster_parity.py; reproducing under load next.
  Local build: `build/` (RelWithDebInfo, ASSERTS, -G Ninja) with deps in `build-deps/` (both ignored).
  Repro: `python3 tests/cluster/test_cluster_process.py build/bin/xapiand CASE ROUNDS HOGS` (new
  ROUNDS/HOGS mode), under `quiet light`.

## Next

1. Reproduce three, cold_lagging, multishard, schema_record, parity delete under load; name causes in
   docs/dev/flakes.md; submit A2/A3 jobs per fixed case.

## Blocked on

Nothing yet.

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
