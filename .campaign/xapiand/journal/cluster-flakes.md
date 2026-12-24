# cluster-flakes: journal

State: waiting on jobs 261223-193505-9c015e 261223-193516-6c260d 261223-193521-afd0ca 261223-193525-e8ef60 261223-193530-c60fb4 261223-193536-5d1cea 261223-193541-3277e4 261223-193554-a7509b
Quest: .campaign/xapiand/quests/cluster-flakes.md (the lead's; never edit it)

Keep this current and commit it with the work, so a fresh contributor can continue. `campaign
status` reads State and the first step under Next. State is one of: working, waiting on jobs <ids>,
ready for review, fixing <findings>, blocked on <who>: <what>.

## Doing

- Round 1 code done (tests/cluster/test_cluster_process.py, docs/dev/cluster-tests.md). A1 soak
  harness: ~/.scratch/xapiand/cluster-flakes/soak.sh (its text is in docs/dev/cluster-tests.md);
  repro of the duplicate-clock defect: ~/.scratch/xapiand/cluster-flakes/duplicate_clock_repro.cc.

## Causes, one per test (from the logs named)

1. process_removed, "node1 logs node N down": only the root leader's liveness table logs a down,
   and under load the leadership moves off node1. CI 51389627734 attempt 1 (ASan): node1's own
   standing flaps at 17:57:24 and :45, node 4 (process node2) leads and logs "node 2 suspect ->
   down" at 17:57:47.33; node1 never does. Fix: any running node's line counts (same assertion:
   the leader logs it down within 15 s). Separately, FreeBSD master runs 51358162851 and
   51298894841 fail removed, single and tokens deterministically: `sockets()` runs lsof, which the
   FreeBSD row does not install ("[Errno 13] Permission denied: 'lsof'" under `su -m nobody`).
   Fix: sockstat on FreeBSD (unverified locally: FreeBSD rows run on master pushes only).
2. process_cold_lagging, "node3 stops: node1 runs alone" (hunt.md:709; job 261223-063759-4bc9c6):
   node3's Stop 2 drain waited for "1 tasks of the index registry did not end", then exited
   "with unfinished writes abandoned". The drain's limit is the stop's one bound, 35 s from the
   signal (D16: max(DB_TIMEOUT 30 s, SHUTDOWN_GRACE 5 s) + SHUTDOWN_RESERVE 5 s); the harness
   waited 30 s, so it killed a node inside its own contract. Fix: `Process.stop` waits
   STOP_WITHIN (35 s) plus the measured slack. Not reproduced alone: 16 of 16 rounds beside 6 busy
   loops (two copies, ~/.scratch/xapiand/cluster-flakes/cold), node stops at most 5.8 s there.
   Open product question, for the lead (below): which registry task holds a stop to its bound.
3. process_three (261223-135909-8835a3): "node1 restarts" fails, node1 exits 78 "refused:
   duplicate", then the down check is inf (node3's kill leaves one of three root voters, no
   quorum, no leader to log it). Product defect, outside the file set: DuplicateClock
   (src/cluster/membership_admission.cc) keeps the start of a hello refusal (window 0) and adopts
   the next named election into it, so a clock started under the leader's election E1 ends 2.5 s
   later inside the 2 s window of its re-election E2. node2 led from ~14:14:40.4, lost and regained
   the root at ~14:14:43.4-44.1 under load; node1's restart was refused at 44.63, 2.83 s after the
   first hello refusal at 41.80. Repro alone: duplicate_clock_repro.cc prints "DEFECT" (exit 1).
   Also hunt.md:708's 2545 ms down against the fixed bound: the down deadline now adds two wakes
   of the measured slack (DOWN_LATE_WAKES).
4. process_leader_restart, "node6 joins" (CI 49977371659 attempt 1 at 21572ef35): node6's HTTP
   port was its own cluster port, 45695 ("cannot be bound: Address already in use", exit 69):
   free_port then bound port 0, and the kernel handed one port twice. Fixed in the base by
   21c2e309a (ports below the ephemeral range, locked across processes). No harness change.
5. cert_renewal_process_crash (not mine to edit; 261223-154251-374604): the same DuplicateClock
   defect as 3. node3 killed at R+0.8 s and restarted; node1 refused its hellos 15:57:13.81-14.51
   (window 0), node1 stalled and was elected again at ~15:57:16.9-17.1, and node3 exited 78
   "duplicate" at 17.30, 3.5 s after the first refusal. Fix is the product's, not the test's.
6. departure_voters (not mine to edit): not reproduced: 12 of 12 runs, 3 at a time beside 8 busy
   loops (~/.scratch/xapiand/cluster-flakes/dv), one leadership move in one run, every round 2 of 5.
   The failing runs (630cbf, 9a4e44) kept no per-round values; the probe at base 261223-185006-ea74f1
   runs it beside the suite. Unproven suspect (hunt.md:762): leaves asked before every node names one
   leader (root-leave3-tsan's class). Fix I would make once seen: print passed and named per failing
   round with the round's leader term, then fix the guard or the test's leader pick by that.

## Next

1. Read probe 261223-185006-ea74f1 (departure_voters and the four beside the suite) when it runs.
2. Commit, State ready for review, queue A1: four fix jobs (`--for A1`), base jobs
   (`--for A1 --fails-without`) for removed, three, cold_lagging; leader_restart at base as a
   probe (its cause is fixed there).

## Blocked on

Lead rulings (product defects outside the file set, for a split):

- duplicate-clock: a hello's refusal names no election, so DuplicateClock can carry its start
  into a re-election's window and refuse a supervisor's restart (process_three,
  cert_renewal_process_crash). Options: (a) the refusing hello names its election (wire change);
  (b) an unnamed start is provisional: the first answer naming an election restarts the clock
  (a hot copy then exits 2.5 s after its first keepalive answer, inside leader_changes' 3 s).
  Recommend (b): no wire change; test_membership's test_retry gains the re-election case
  (the repro's sequence) and loses `since == t0` after a named answer.
- cold_lagging's registry task: which index registry task does not end during a stop beside a
  root that loses its quorum (node3 stopping, node2 down). Within D16's bound, so not a test
  failure now; a split quest with a -vvv repro beside the suite if the lead wants it shorter.

## Evidence

| Criterion | Evidence |
|---|---|
| A1 | fix at 8168a082f, 20 runs each beside the suite: removed 261223-193505-9c015e, three 261223-193516-6c260d, cold_lagging 261223-193521-afd0ca, leader_restart 261223-193525-e8ef60; base aee26a01a (--fails-without): removed 261223-193530-c60fb4, three 261223-193536-5d1cea, cold_lagging 261223-193541-3277e4; build-test 261223-193554-a7509b |
| A2 | [manual] the diff: DOWN_WITHIN + DOWN_LATE_WAKES x SLACK, STOP_WITHIN (D16) + SLACK; removed's check reads every running node; no assertion removed |
| A3 | [manual] not reproduced alone (16/16); cause is the harness's 30 s against the node's 35 s bound; the residual registry-task question is under Blocked on |
| A4 | CI after push |

Examined: 261223-161318-d2b1a3, 261223-161317-630cbf (no per-test output: run logs not kept),
261223-135909-8835a3, 261223-154251-374604, 261223-063759-4bc9c6, 261216-221419-630c9b; CI
49977371659, 51389627734, 51358162851, 51298894841. Probe at base 261223-185006-ea74f1 (five
tests, 6 rounds beside the suite) and 261223-193543-67e808 (leader_restart at base, 20 runs: its
cause is fixed there, so no fails-without job for it) queued. three's fix job may still fail on
the duplicate-clock defect (Blocked on): that failure is the product's, not a deadline's.

## Result

<pending>

## Rulings I made

- Slack is measured by the harness itself (a 50 ms sleeper thread's lateness), not by the node:
  the nodes share the host and the niceness; the bound adds it per late wake the mechanism has.
- The down bound allows two late wakes (the one that hears the last keepalive and the sweep).
- `Process.stop` lost its `seconds` parameter: no caller passed one; one bound for every stop.
