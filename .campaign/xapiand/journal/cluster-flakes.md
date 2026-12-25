# cluster-flakes: journal

State: waiting on jobs 261224-185134-90b609 261224-185138-2207a7 261224-185141-b1e087 261224-185143-bcab56 261224-185145-dc2c50 261224-185148-1d1b26 261224-185201-a5459f 261224-185203-ac44bd 261224-185205-3d9e10 261224-185208-d74b26 261224-185210-6033cc 261224-185212-0f220c 261224-185215-d93968 261224-185219-8ce7ca 261224-185306-21f4b7 261224-185225-8baeb8 261224-185309-34c112
Quest: .campaign/xapiand/quests/cluster-flakes.md (the lead's; never edit it)

Keep this current and commit it with the work, so a fresh contributor can continue. `campaign
status` reads State and the first step under Next. State is one of: working, waiting on jobs <ids>,
ready for review, fixing <findings>, blocked on <who>: <what>.

## Doing

- Fix round 3 (A1 gap, job 261224-025622-e922cd run 3; A3 reruns after stop-registry-task landed).
  Cause of e922cd run 3: a harness bug, two parts. The root leader node3, SIGSTOPped 2.5 s at
  node2's kill, resumed and its first sweep logged `node 1/2/4/5 up -> down` at 034510.073 (node 2's
  at 2,511 ms; the live ones back up within 27 ms), then its CheckQuorum step-down at 10.324 (2,762
  ms), then led again. (1) LivenessTable::sweep (src/cluster/membership_liveness.cc) logs `up ->
  down` when one late sweep finds the silence past both thresholds; every down wait matched only
  `suspect -> down`, so the check saw none (inf). (2) Read right, 2,511 ms still exceeds the
  no-leader-change bound (1,750 ms + slack): the probe's SIGSTOP delays the leader's sweep by 2.5 s,
  which SLACK's own thread never sees. Fix (543aa793a): `down_line` reads both wordings at all four
  down waits (check_down, name_recovery, leave, removed); harness_stall.py records its stall
  (`SLACK.stall`), and the no-change bound adds the leader's stall once (`SLACK.stalled`). The
  leader-change path adds nothing: its step-down line's stamp already carries the stall. Not a
  product gap: the leader logged the down. Self-test `e922cd` replays it (fails at the base on the
  job's exact line "inf ms ... at most 5812 ms ... step-down line 2762 ms", checked locally).
- Fix round 2 (F1 F2 N1 N2): down across a leader change, stop deadline lines, self-tests (2f7671cea).

## F1 (round 2): 6c260d run 4's 2,620 ms down was a root leader change (CheckQuorum on a root
growing from 3 to 5 voters); the analysis is in docs/dev/cluster-tests.md "A down across a root
leader change".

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
   Seen again in 261223-193521-afd0ca run 16 (msg-1, below): the exit then takes the log flush past
   the bound, which the harness did not count (EXIT_TAIL now).
3. process_three (261223-135909-8835a3): "node1 restarts" fails, node1 exits 78 "refused:
   duplicate", then the down check is inf (node3's kill leaves one of three root voters, no
   quorum, no leader to log it). Product defect, outside the file set: DuplicateClock
   (src/cluster/membership_admission.cc) keeps the start of a hello refusal (window 0) and adopts
   the next named election into it, so a clock started under the leader's election E1 ends 2.5 s
   later inside the 2 s window of its re-election E2. node2 led from ~14:14:40.4, lost and regained
   the root at ~14:14:43.4-44.1 under load; node1's restart was refused at 44.63, 2.83 s after the
   first hello refusal at 41.80. Repro alone: duplicate_clock_repro.cc prints "DEFECT" (exit 1).
   Also hunt.md:708's 2545 ms down against the fixed bound: the down deadline now adds two wakes
   of the measured slack (DOWN_LATE_WAKES). 261223-193516-6c260d run 4: down at 2,620 ms with
   20 ms of harness slack: a root leader change (F1 above); the bound counts it from node 2's
   step-down line, 454 ms after the kill, + ELECTION_WITHIN 1.3 s + DOWN_WITHIN (3,504 ms).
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

1. Read the round-3 jobs (Evidence) when they end; the lead reviews.

## Blocked on

Lead rulings (product defects outside the file set, for a split):

- duplicate-clock: a hello's refusal names no election, so DuplicateClock can carry its start
  into a re-election's window and refuse a supervisor's restart (process_three,
  cert_renewal_process_crash). Options: (a) the refusing hello names its election (wire change);
  (b) an unnamed start is provisional: the first answer naming an election restarts the clock
  (a hot copy then exits 2.5 s after its first keepalive answer, inside leader_changes' 3 s).
  Recommend (b): no wire change; test_membership's test_retry gains the re-election case
  (the repro's sequence) and loses `since == t0` after a named answer.
- Product notes from e922cd run 3 (not blocking this quest): (1) src/cluster/membership_node.cc:517
  says a standing passes suspect "as the leader's table does", but LivenessTable::sweep logs
  `up -> down` in one late sweep: the comment or the table is wrong (the harness reads both). (2) A
  root leader resuming from a 2.5 s stall judged every live member down (node3 034510.073, nodes
  1/4/5 back up 7-27 ms later): its first sweep runs before it reads the keepalives queued while it
  was stopped. departure.cc reads `down` from that table (departure.cc:81, 91), so a stalled leader
  can briefly see live voters down. Recommend a hunt entry: sweep after draining the socket, or
  skip a sweep whose own wake was later than down_after.
- A3, cold-start SIGTERM (hunt.md:709): a node stopped right after its admission beside a root
  that loses its quorum (node3 stopping, node2 down) meets an index registry task that does not
  end; Stop 2's drain waits the whole 35 s bound and the node exits 75 abandoning it (afd0ca run
  16; 063759-4bc9c6). The cause is in Xapiand's stop (src/manager.cc drain_control at Stop 2,
  the registry task's owner unknown), not the logger and not this file set. Recommend a split
  quest: name the task (-vvv repro), then end it on stop or exclude it from the drain. Repro
  probe: cold_alone.sh (job below); beside the suite it is 1 of 20 (afd0ca).

## Evidence

| Criterion | Evidence |
|---|---|
| A1 | round 3 at b7165f90b (code 543aa793a). 20 runs each beside the suite (`--cpus 8`): removed 261224-185201-a5459f, three 261224-185203-ac44bd, cold_lagging 261224-185205-3d9e10, leader_restart 261224-185208-d74b26. Stall probes, head (3 runs) / base 8028ce396 (`--fails-without`, `--ref PROBE=543aa793a`): down (three, leader stalled 2.5 s at the kill) 261224-185134-90b609 / 261224-185138-2207a7 ("the root leader logs node"); who logs a down (removed, node1 stalled 17 s) 261224-185141-b1e087 / 261224-185143-bcab56 ("node1 logs node"); stop (removed, node4 stalled 31 s) 261224-185145-dc2c50 / 261224-185148-1d1b26 ("node4 stops on SIGTERM"). build-test 261224-185309-34c112. Round 2's e922cd failed run 3: cause and fix under Doing |
| A2 | [manual] the diff: DOWN_WITHIN + DOWN_LATE_WAKES x SLACK (+ the leader's injected stall when it logs the down itself); across a leader change from the old leader's step-down line + ELECTION_WITHIN + 2 more wakes; STOP_WITHIN (D16) + EXIT_TAIL + SLACK; stop deadline lines fail every case; removed reads every running node; down waits read `up -> down` and `suspect -> down` (down_line); no assertion removed. Self-tests: harness_selftest.py all 261224-185210-6033cc (must pass); e922cd at head 261224-185219-8ce7ca (must pass); e922cd at mutant f6c370810 (round-2 test_cluster_process.py, round-3 self-test; `--fails-without` on "the root leader logs node 2 down inf ms") 261224-185306-21f4b7; F1 vacuity 261224-185212-0f220c (`--fails-without`, "the root leader logs node 3 down 4000 ms"); F2 stub 261224-185215-d93968 (`--fails-without`, "stub.log: a stop met its deadline") |
| A3 | split to stop-registry-task (landed, Xapiand:e8d39cac4). Reruns at b7165f90b: the repro alone 261224-185225-8baeb8 (cold_alone.sh, 40 runs; 1b6fe8's rerun); beside the suite 261224-185205-3d9e10 (cold_lagging soak, 20 runs; afd0ca's rerun, tagged A1 and A3). With F2, a node meeting the registry hang fails here on its deadline line |
| A4 | CI after push (branch pushed at b7165f90b's successor); build-test 261224-185309-34c112 |

Local checks (round 3): harness_selftest.py all and e922cd pass at 543aa793a; e922cd through the
round-2 test file fails on the job's exact line ("inf ms ... at most 5812 ms ... step-down line 2762 ms").

Class sweeps (round 2):
- F1, "a deadline follows only the mechanism the wait hit": the down check in `three` (fixed); the
  who-logs wait in `removed` (a cap, its time is `three`'s); the stop bound (D16 + EXIT_TAIL,
  derived; F2 below). No other wait added a lapse term.
- F2, "no deadline absorbs a stop that did not end": every case through this file's run_case
  (test_cluster_process, test_cert_renewal, test_root_close), checked stops and `finally` stops
  alike, by the stub test per line. Outside the file set: test_cluster_parity.py has its own
  run_case copy (test_cluster_parity.py:614) that does not scan; for the lead (one line:
  call `t.deadline_lines` there, or reuse `t.run_case`).

Superseded: round 2's jobs at c520d8181 (e922cd failed run 3; 5ba6d7, be2dfe/f5f2e8, 598577/0e7870, soaks
15f292/318a3b/8883e8/73bbde, self-tests 8f73fb/11dd8d/8dc99f, build-test 9bfaa3); 261224-185217-a8f26f
(cancelled by the tool: a fails-without at a branch commit; replaced by the mutant 21f4b7).
Superseded: round 1's jobs at 7261f9853 (f1c0e5/6200df, 580637/56304e, a7d283/6fb874, the soaks
262893/9da2ed/99c784/8325f4, build-test 858c15); 1b6fe8 (A3 repro) still counts.

Class sweep (round 3), "a down is any `node N (up|suspect) -> down` line": check_down/first_down,
test_name_recovery's member wait, test_leave's keep wait, test_removed's wait: all on down_line.
Outside the file set: tests/cluster/test_cert_renewal.py:444 matches `suspect -> down` only (one
line: `t.logs_down(id4, one.text())`), for the lead.

## Messages

- msg-1 (afd0ca run 16, node3 not exiting 35 s after SIGTERM): not a logger hang. Logger
  bb4876d8 (the CMakeLists.txt:549 pin; the slot's .deps/logger-src is at it). node3 was SIGTERMed
  5 ms after "Ready to Rock!" (01:25:46.31), its cluster quiesce took to Stop 1 at 51.32, Stop 2's
  drain waited the whole D16 bound for "1 tasks of the index registry did not end", and at
  01:26:21.32 (35.0 s) it logged "Exiting with unfinished writes abandoned" and entered
  manager.cc:1661 `Logging::finish()`: finish(10) sets a 10-pass countdown (logger.cc:1180 `end`)
  and waits on the worker's future for 2 x 10 x 100 ms (logger.cc:1514); the LOG thread's wait at
  logger.cc:1288 is that countdown's 100 ms pass (deferred lines in the wheel keep it to the
  countdown, at most 1 s). The harness gave up at 35.0 s + 0.0 s slack, the same instant; the
  sample (21.53) caught main in finish, and its last sample in `Logging::join` (logger.cc:1523):
  the wait had ended. The 5 s exit cap (kExitCap, logger.cc:1152) is the static Finisher's at
  exit(); this path `_Exit`s after finish (2 s bound) and `Logging::join()` (60 s default,
  logger.h:440), so it does not apply here, and need not: finish bounds it. Cause of the 35 s:
  Xapiand's stop (a registry task that does not end in a stop right after a cold start, the node
  exits 75), outside the file set: under Blocked on. The harness now waits the flush (EXIT_TAIL)
  so such a run reports exit 75 instead of a misleading "hung" sample.
- 6c260d's exit-78 lines are the expected token refusals (revoked, malformed, expired, used); its
  one failure is run 4's down bound. The exit-78 failure of process_three is 261223-135909-8835a3
  ("refused: duplicate", the DuplicateClock defect): a different defect, not the stop.

## Result

<pending>

## Rulings I made

- Slack is measured by the harness itself (a 50 ms sleeper thread's lateness), not by the node:
  the nodes share the host and the niceness; the bound adds it per late wake the mechanism has.
- The down bound allows two late wakes (the one that hears the last keepalive and the sweep).
- `Process.stop` lost its `seconds` parameter: no caller passed one; one bound for every stop.
- Round 2: a down across a root leader change counts from the old leader's own step-down line
  (its first `this node (N) up -> suspect` before the down), else CHECK_QUORUM past the kill when
  another node logged it, + ELECTION_WITHIN (election_max + 2 rpc_timeout + one membership tick:
  1.3 s) + DOWN_WITHIN, with 2 more late wakes. Keyed on the leader's line, not "a different node
  logged it", so a leader that steps down and wins again is covered; no follower's standing counts.
- Round 2: the deadline lines are matched as manager.cc logs them (1477, 1529, 1574, 1589, 1610,
  1638, 1660), not the bare words "did not end"/"abandoned": cluster/server.cc:564's "a schema
  write in flight did not end" is a request's error, not a stop's deadline.
- Round 2: the self-tests are not a ctest case (tests/cluster/CMakeLists.txt:118's case list is
  outside the file set); they run as jobs. The lead may register `harness_selftest.py` there.
- Round 2, N2: `three`'s 10 s and `removed`'s 15 s are caps past the leader-change bound (3.55 s
  and slack), named as caps (DOWN_WAIT and the removed comment): neither is the claim's bound.
- The stop's bound adds the exit's log flush (EXIT_TAIL, Logging::finish(10)'s 2 s): D16 bounds the
  stop's work, and the exit flushes after it.
- Stall probes run the head's harness_stall.py at the base by `--ref PROBE=<head>`: one probe, two
  test files.
- Round 3: a stall probe's SIGSTOP is a lateness of one node's timers that SLACK's thread cannot
  see, so the probe records it and the no-leader-change down bound adds the stalled leader's stall
  once (not per wake: one SIGSTOP delays its pending sweep once). The leader-change path adds
  nothing: its step-down line's stamp already carries the stall. Outside a probe it is 0.
- Round 3: the e922cd mutant is a commit off the head (f6c370810: round 2's test_cluster_process.py,
  round 3's self-test), not a branch commit: the tool cancels a fails-without at a branch commit.
