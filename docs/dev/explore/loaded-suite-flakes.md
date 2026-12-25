# Cluster tests that fail only inside a loaded suite

Question (hunt rows "cluster tests fail only inside a loaded suite", the date tests' first PUT, the token DELETE,
root_close_in_flight): what do these failures share, and what single change in the tests, or in one mechanism,
removes most of them?

## Answer

They share one host condition and split into five causes. In every failing suite, a node's work took many times
longer than the same work alone. A fresh node's first write (a 5-shard index's create and open) takes 0.12 s alone
(three runs, see "Evidence"). In the failing suites, that open outlived the request's 8 s budget. A cluster of one
took 5.3 s from founding to admitting itself, which takes 1.1 s alone. Each test then fails where it treats a symptom
of that slowness as a wrong answer. The most frequent symptom is the open-deadline 503 (H1, a try-again carrying
`Retry-After: 1`, src/server/search_views.cc:4245-4246). It accounts for 8 of the 24 failures in the table and appears in
9 suites since 12-16 (`The index '...' did not open by the request's deadline`, src/database/pool.cc:2191-2201).

A suite runs four tests at once (ctest's parallel level in these jobs). Most of them are cluster cases of three or
four nodes. Two or three suites from different quests often ran together: 35c253, 960063 and d52969 began within
70 s of each other at 10:27. The earlier probes ran beside busy loops only and passed 10 of 10. The reproduction
below therefore loads the host with the flake set itself, four at a time.

### Classes

| Test | Failure (job) | Class | Where |
|---|---|---|---|
| test_query_dsl_date_http | first PUT 503 `dates/.__4 did not open by the request's deadline` (b6e5a9, 35c253) | H1 | tests/test_query_dsl_date_http.py:85-86, one send, `assert status < 300` |
| test_serialize_validation_date_http | same 503 on the first PUT (0f27b1, 35c253) | H1 | tests/test_serialize_validation_date_http.py:83-84 |
| cluster_process_single | loopback `DELETE /:cluster/tokens/1` 503 `:cluster/tokens/.__4 did not open` (a63dd7, 2c68eb) | H1 | tests/cluster/test_cluster_process.py:703-713; the DELETE founds the index (hunt row "A document DELETE creates its index") |
| test_index_delete_http | `a new index at the path` 503 `live/.__1 did not open` (079d39, a63dd7) | H1 | tests/test_index_delete_http.py:150, one send (its `until_placed` retry covers other setup calls) |
| cluster_parity_delete_down | `FileNotFoundError: node3/x5` inside `holders()` (7a2bf1, 887dc7) | harness race | tests/cluster/test_cluster_parity.py:124-126: `exists()` and then `iterdir()` while node3 drops the directory the check waits for (:348) |
| cluster_parity_delete_leader_down | `l5: 5 shard(s) x 1 placed` after the create's retry landed (8e1951) | H2 | test_cluster_parity.py:113-120, a 15 s wall bound; the check hides `placed_as`'s reason |
| cluster_parity_delete_leader_down, _writers, _removed, _twice | DELETE 503 `The root did not answer the delete` in 0.4-5.5 s, before the 8 s budget (c17166; 0d1457, 0bfcc8, fbc84a; 0f27b1; 0aa6e6) | product (H1 inside the server) | the root write's non-answer is not asked again: hunt row "cluster tests fail only inside a loaded suite", root cause N1 (src/cluster/shard_map.cc:415 `serve`, membership_root.cc:710-714) |
| cluster_process_schema_deadline, _restore_deadline | 503 after 2.3-2.7 s, `The root's record of 'd0' is not available`: refused at the record read, not at the save (5dd886; 8e1951, 366fb1) | H3 | test_cluster_process.py:2836-2863: the cache probe (`cached()`) passes, then the record is dropped (`whole drops {'lead': 2}`) before the measured PUT |
| cluster_process_admission | `the hot copy exits 4.48 s after it began admitting, within 3 s` (d52969) | H2 | test_cluster_process.py:1497-1509: the test's clock and polling, for a 2.5 s refusal timer |
| cluster_root_close_in_flight | node3: `The cluster's root close did not end by the stop's deadline` and `unfinished writes abandoned`, at the teardown (6d6dae, 960063) | H3 (teardown order), suspect | tests/cluster/test_root_close.py:143-146 stops node2 and then node3, after node1 left; every node's deadline lines fail the case (test_cluster_process.py:3797-3800). Not proven here: the hunt-root-close job is on it |
| cluster_process_cold_lagging | `node3 stops` (4bc9c6) | H2 (product bound) | docs/dev/flakes.md "A stop that outlives the test's 30 s" |

Of the three hypotheses:

1. H1: a retryable 503 checked as a failure accounts for 8 failures in the tests and 6 more inside the server, where
   a root write's non-answer is not asked again.
2. H2: a fixed wall-clock bound accounts for 3 failures.
3. H3: a state the test set up that changes before the request accounts for 5 failures. This is a race with a
   state change in flight, not a node that is not ready yet. A request before the node's root is ready did not
   appear: every H1 failure came after `GET /` answered 200, from the open itself.

## Experiments

Each job runs the flake set at `ctest -j4` in rounds for 24 minutes. The set is the date tests, cluster_process
single, admission and schema_deadline, cluster_parity delete_down and delete_leader_down, and
cluster_root_close_in_flight. Beside the rounds run four busy loops, a stall probe and a fresh-node open probe. The
stall probe prints, every 5 s, the worst lateness of a 50 ms sleep, the worst 4 KiB write with `F_BARRIERFSYNC`
and the load. The open probe times a fresh node's first PUT, again and again. Everything runs in the job's process
group, at `light`, `--cpus 4`. The scripts are under `~/.scratch/xapiand/loaded-suite-flakes/` (`run_e.sh`,
`load_probe.py`, `open_probe.py`).

1. E1, master (65772c6ae): job 261225-160227-1bafed. Pending.
2. E2, the trial (explore/xapiand/loaded-suite-flakes:a320af04b): job 261225-160228-c65573. Pending. The trial
   changes four places:
   - The date tests' `call` sends a 503 carrying `Retry-After` again for up to 30 s.
   - cluster_process_single sends its token DELETE again on a 503, up to 10 times.
   - `holders()` reads a directory dropped mid-listing as gone.
   The other cases are unchanged and serve as the control.

Alone, the open probe took 0.12-0.13 s for the first PUT and 1.6-2.2 s to `GET /` 200, three runs under `quiet
light` on an idle host (load 3) with master's binary (ef886ae22).

## Recommended fix

Pending E1 and E2. The tests side is one shared helper: `t.landed`, already in the harness
(test_cluster_process.py:3028), or a `call` that sends a 503 carrying `Retry-After` again. It goes on every call
that sets up state or reads a final answer, and a single send stays only in checks that assert the 503 itself.
The product side is N1 (the root write's non-answer), a quest of its own.
