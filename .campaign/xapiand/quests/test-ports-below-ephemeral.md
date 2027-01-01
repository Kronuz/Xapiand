# test-ports-below-ephemeral: Test harnesses pick ports no port-0 bind takes, on every platform

Risk: low. The lead writes this quest; contributors read it and never edit it. Its machine state
(status, branch, checks, reviews) is in `state.json`: `campaign status test-ports-below-ephemeral`.

## Outcome

Every test harness that picks a port for a node to bind later (C++ in-process clusters, the Python
process harness, and the other sites below) takes it from one window rule that no kernel port-0 bind
or outgoing connect draws from, on Linux, macOS and FreeBSD, reserved across harness processes
through /tmp/xapiand-test-ports.lock. The "cluster port: bind: Address already in use" aborts stop
(cluster_server_crossed and cluster_server_placement, branch CI 53131340664; the Python cases in
docs/dev/flakes.md).

Start from Xapiand:86a51cdea (the C++ picker, reverted off token-join-multicast by the lead) and the
re-check of it: ~/.scratch/xapiand/lead/f6-port-recheck-correctness.md and -security.md (F1 the
blocker, F2-F4 and S4-S5 non-blocking). Its probe jobs: 270101-080346-923cc6 (the fix),
270101-080348-79d68f (mutant), 270101-080405-728bbc / 270101-080407-ffc1d5 (port-0 binder probe at
master and at the fix; script ~/.scratch/xapiand/token-join-multicast/port_hog.py).

## Acceptance criteria

- A1 One window rule, in one pure function per language (C++ and Python) with the same result: below
  the ephemeral range's first port starting at 20000 when that leaves at least 1000 ports, else above
  its last, else 1024 up to its first; a case checks the function's values for the Linux (32768-60999),
  macOS (49152-65535) and FreeBSD (10000-65535) defaults, so its fails-without runs off FreeBSD: that
  case, passing, and failing at a mutant (re-check F1).
- A2 No harness site hands out a port from a port-0 bind-and-close any more: the sites in the
  re-check's F2 (tests/utils_node.h ReservedPort, test_restore_stream.cc, test_indexing_restructure_turn.cc,
  test_index_delete_node.cc, test_reactor_requests.cc, test_clean_close_exit.py, test_clean_close_stop.py,
  test_indexing_restructure_live.py) use the rule or hold their port-0 bind; the journal lists each
  site and what it does now: the suite, passing.
- A3 The collision is gone under load: crossed x20 and placement x5 beside the port-0 binder probe,
  0 collisions, against the same probe at master showing them: both jobs.
- A4 [ci] CI green at the landed commit, and FreeBSD and arm64 green on the master push after landing.

## Contracts

None: test harness only.

## Decisions

- Lead, 2027-01-01: the port picker leaves token-join-multicast (a release quest, whose failures here
  predate it) for this quest, per D247: a test-harness flake is not a release criterion. F3 (an
  exhausted window spins until the ctest timeout) should end in a loud failure; F4 (the 18762/18763
  exclusion) goes if the window starts above it.

## May land early

None.

## Tasks

One contributor (implementation; economical tier, medium effort).
