# Cluster tests that fail only inside a loaded suite

Question (hunt rows "cluster tests fail only inside a loaded suite", the date tests' first PUT, the token DELETE,
root_close_in_flight): what do these failures share, and what single change in the tests, or in one mechanism,
removes most of them?

## Answer

The failures share one symptom: under concurrent cluster tests, a node's first open of an index has a long tail,
and the tests split into five causes by how they react to it. A fresh node's first write (a 5-shard index's create
and open) takes 0.12 s alone, in three runs. Under E1 and E2's load, the median was 0.25-0.49 s, the slowest run took
11.4 s, and one run answered the open-deadline 503 at 8.00 s. In those same windows, the stall probe saw no 50 ms
sleep more than 20 ms late and no barrier sync slower than 182 ms. So the time goes inside the open, not to the
host's scheduler or disk. In the failing suites, that open outlived the request's 8 s budget, and a cluster of one
took 5.3 s from founding to admitting itself (1.1 s alone).

The most frequent cause is H1: the tests check the open-deadline 503 as a failure. That 503 is a try-again carrying
`Retry-After: 1` (src/server/search_views.cc:4245-4246). It accounts for 8 of the 24 failures in the table and
appears in 9 suites since 12-16 (`The index '...' did not open by the request's deadline`,
src/database/pool.cc:2191-2201). One shared change, a single resend of that 503, removes those 8. Six more are the
same try-again inside the server, where a root write's non-answer is not asked again (N1). root-write-not-leader
(Xapiand:5bb1d531a) closed it (docs/dev/explore/root-write-retry.md).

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
| cluster_parity_delete_leader_down, _writers, _removed, _twice | DELETE 503 `The root did not answer the delete` in 0.4-5.5 s, before the 8 s budget (c17166; 0d1457, 0bfcc8, fbc84a; 0f27b1; 0aa6e6) | product (H1 inside the server) | the root write's non-answer is not asked again: hunt row "cluster tests fail only inside a loaded suite", root cause N1, closed by root-write-not-leader (Xapiand:5bb1d531a; docs/dev/explore/root-write-retry.md) |
| cluster_process_schema_deadline, _restore_deadline | 503 after 2.3-2.7 s, `The root's record of 'd0' is not available`: refused at the record read, not at the save (5dd886; 8e1951, 366fb1) | H3 | test_cluster_process.py:2836-2863: the cache probe (`cached()`) passes, then the record is dropped (`whole drops {'lead': 2}`) before the measured PUT |
| cluster_process_admission | `the hot copy exits 4.48 s after it began admitting, within 3 s` (d52969) | H2 | test_cluster_process.py:1497-1509: the test's clock and polling, for a 2.5 s refusal timer |
| cluster_root_close_in_flight | node3: `The cluster's root close did not end by the stop's deadline` and `unfinished writes abandoned`, at the teardown (6d6dae, 960063) | H3 (teardown order), suspect | tests/cluster/test_root_close.py:143-146 stops node2 and then node3, after node1 left; every node's deadline lines fail the case (test_cluster_process.py:3797-3800). Reproduced 3 of 66 rounds in E1 and E2; the teardown order is not proven, and the hunt-root-close job is on it |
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
cluster_root_close_in_flight. Beside the rounds run four busy loops, a stall probe and an open probe. The stall
probe prints, every 5 s, the worst lateness of a 50 ms sleep, the worst 4 KiB write with `F_BARRIERFSYNC` and the
load. The open probe starts a fresh node and times its first PUT, again and again. Everything runs in the job's
process group, at `light`, `--cpus 4`. The scripts are under `~/.scratch/xapiand/loaded-suite-flakes/`
(`run_e.sh`, `load_probe.py`, `open_probe.py`).

The jobs:

1. E1, master (65772c6ae): job 261225-160227-1bafed, 36 rounds.
2. E2, the trial (explore/xapiand/loaded-suite-flakes:a320af04b): job 261225-160228-c65573, 30 rounds. The trial
   changes four places:
   - The date tests' `call` sends a 503 carrying `Retry-After` again for up to 30 s.
   - cluster_process_single sends its token DELETE again on a 503.
   - `holders()` reads a directory dropped mid-listing as gone.
   The server code is master's.

| | E1 master | E2 trial |
|---|---|---|
| date tests (2), single, admission, schema_deadline, delete_down, delete_leader_down | 36 of 36 each | 30 of 30 each |
| cluster_root_close_in_flight | 34 of 36 (node3's teardown deadline lines, 16:31:44 and 16:33:02) | 29 of 30 (same lines, 16:56:46) |
| load (1 min), median and max | 12.4, 18.2 | 13.1, 19.7 |
| worst sleep lateness, worst barrier sync | 20 ms, 118 ms | 16 ms, 182 ms |
| open probe: first PUT p50, p90, p99, max | 0.25, 1.50, 2.50, 2.82 s (308 runs) | 0.49, 2.17, 8.00, 11.36 s (239 runs) |
| open probe: first PUT over 2 s; 503s | 19; 0 | 31; 1 (8.00 s, `dates/.__4 did not open`) |

The load did not reproduce the H1, H2 and harness-race failures. E1 at master passed every one of those cases in
36 rounds, so E2 cannot show a fail-before and pass-after for them. E2 shows only two things:

1. The trial breaks nothing: those cases pass 30 of 30.
2. The open probe reached the 503 the trial retries. It ran the same server code at E2's slightly heavier load,
   where its p99 rose from 2.5 s to 8.0 s. The 503 came at exactly the 8 s budget, and the next PUT to that node
   landed 204 in 1.58 s (one occurrence). The open goes on after the 503, so one resend recovers it.

Two other open-probe runs took 10.7 and 11.4 s and answered 204 past the budget. In every slow run, the second PUT
took 0.08 s. Neither run is explained here.

The load did reproduce cluster_root_close_in_flight at 3 of 66 rounds, with the suite's failure lines. node3's stop
at teardown left its root close, and the trial does not touch that path. The runner kept only the FAIL lines, so
the teardown-order suspicion stays unproven. The case's rate under this load gives the hunt-root-close job its
baseline.

## Recommended fix

Per class:

1. H1, the tests: one shared helper, aligned with the cert-ca-replace ruling for its stall tests. It resends once
   on a 503 carrying `Retry-After`, after sleeping that long, counts the resends in the check's message, and fails
   on a second 503. The helper goes in tests/cluster/test_cluster_process.py next to `landed`, which the date tests
   already import from (they take `free_port` from it). It applies at:
   - tests/test_query_dsl_date_http.py:85 and :102
   - tests/test_serialize_validation_date_http.py:83
   - test_index_delete_http.py:150
   - cluster_process_single's token loop (test_cluster_process.py:703-713), where a resend's 404 or 405 is the
     answer.

   Checks that assert a 503 itself keep a single send. The trial's 30 s loop is the looser form: replace it with the
   single resend. The open probe supports one resend: the PUT after the 503 landed in 1.6 s.
2. Harness race: `holders()` (test_cluster_parity.py:124-126) reads a `FileNotFoundError` from `iterdir()` as gone,
   as in the trial. The class is a listing of a directory a node is dropping. Its other sites in the harness are
   already safe: `shard_markers` globs, which answers nothing for a directory that is gone, and `read_marker`,
   which `group_holders` uses, catches `OSError`.
3. H2, the wall-clock bounds:
   - admission (test_cluster_process.py:1509): measure the copy's own log stamps, from its `admitting` line to its
     refusal, with `--log microseconds` and `stamp_of`, against the 2.5 s refusal timer plus `SLACK.worst` over
     the span. This is the fix `three`'s down check got (docs/dev/flakes.md).
   - delete_leader_down's placement wait (test_cluster_parity.py:120): print `placed_as`'s reason in the check, so
     the next failure says whether it is time (raise the wait to the founders' bound) or shape.
4. H3:
   - schema_deadline and restore_deadline: read `cache_drops(holder)` before and after the measured call. A drop in
     between makes that stop an unheld one, so the case takes another of its `STOPS`, not a failure.
   - root_close_in_flight: keep each node's log on failure. Then decide between stopping the remaining nodes
     together and excluding the last node standing's deadline lines. That case belongs to the hunt-root-close job.
5. Product, N1: a root write's non-answer is not asked again. root-write-not-leader (Xapiand:5bb1d531a) closed it:
   a root write refused before it was proposed answers `unplaced` and is asked again, and every DELETE 503 in the
   table came from a commit without it (docs/dev/explore/root-write-retry.md). The one outcome left, a tombstone
   proposed and not read back (unknown), is read back before the delete answers (delete-unknown-reread).
6. The open's tail (p99 2.5-8.0 s and a max of 11.4 s under this load, against 0.12 s alone, with the host's
   scheduler and disk prompt) is a mechanism question for a quest of its own. That quest should time the open's
   stages (record, founding, election, first commit) under this load. Shortening the tail removes H1's cause, but
   the resend stays correct either way.
