# cluster-flakes review: correctness

Commit: 7261f9853
Verdict: CHANGES
Date: 2026-12-24

APPROVE: lands as is, at this commit's code, with no blocking finding. CHANGES: lands once each
blocking finding's fix and its test pass the suite at the fixed commit; with only nits, an APPROVE.
REJECT: the approach is wrong; the quest is re-planned. APPROVE pending J1 J2: an APPROVE once the
named jobs pass (a fails-without job by failing); the tool settles it, CHANGES naming a job that does
not pass, and reads it pending until then. A job still running is never a gap, nor a CHANGES. A
re-check after an APPROVE covers the diff since that APPROVE's commit; a new class outside the diff is
a new quest or a hunt row, not a CHANGES.

## Evidence I relied on

- 261223-193516-6c260d (process_three soak at 8168a082f, run 4 failed, the down at 2,620 ms): its log
  (`~/.scratch/campaign/jobs/261223-193516-6c260d/a1/log`, lines 120 and 150-231) is the case the
  `standing_lapse` term was added for. I read the node logs myself; they do not show a stall (F1).
- Every other job named for this round (f1c0e5/6200df, 580637/56304e, a7d283/6fb874, the 20-run
  soaks 262893/9da2ed/99c784/8325f4, A3's 1b6fe8, build-test 858c15) was queued or running when I
  wrote this; I relied on none of their results. The soaks run at fa901fe68: from there to
  7261f9853 only the journal and harness_stall.py's license header change, so they count here.

## What I checked myself

- Probe 261224-023650-4c324a (failed, exit 1, as the defect predicts):
  `.scratch/xapiand/review-cluster-flakes-correctness/lapse_vacuous.py`. It loads the head's
  test_cluster_process.py and evaluates its down check, `took <= DOWN_WITHIN + late + lapse`, on (a) 6c260d
  run 4's node2 lines and (b) one follower that loses its leader before the kill and never gets it back.
  Its output: (a) the lapse is 1,710 ms from node2 alone, starting 546 ms before the kill while node2
  still led. Its `up -> suspect` and `suspect -> down` lines are 9 us apart. (b) With no slack, a down
  1,500, 4,000 or 9,000 ms after the kill passes every time: the lapse equals `took`.
- Q1, the derivations. `DOWN_WITHIN` is 3 x 500 ms + a 250 ms sweep (membership_liveness.h:49-50,
  membership_node.h:114). `DOWN_LATE_WAKES` x `SLACK.worst` is sound as a measure of the host's CPU
  slack. `standing_lapse` is not derived from the mechanism the failure hit (F1). The stop bound,
  `STOP_WITHIN` = 35 s, matches `default_shutdown_write_bound` (manager.cc:400-402) and the deadline
  measured from the request (manager.cc:1511). `EXIT_TAIL` (2 s) is `Logging::finish(10)`'s wait.
- Q2, the stop-registry-task defect. Every way a stop can abandon work ends in
  `_Exit(EX_TEMPFAIL)` (manager.cc:1657-1662). The drain's "did not end" (manager.cc:1477) is followed
  on the same condition by `abandoned_ = true` (manager.cc:1609). `Process.stop` returns the exit code,
  75 there, and every checked stop is `check(x.stop() == 0, ...)`. So a checked stop still fails when
  the node logs "did not end" or "unfinished writes abandoned", either at 75 or killed (None) when the
  exit takes longer. That answers the lead's question 2. One path that reaches the deadline exits 0 and
  now passes (F2).
- Q3 (A2), every changed assert:
  - The down check in `three` keeps its claim, but its bound now grows with any node's lapse (F1).
  - `removed` now reads every running node's log. Only a leading node's sweep reports transitions
    (membership_node.cc:887), so a line from any node is still a leader's. Its meaning is kept.
  - The stop checks are unchanged (`== 0`).
  - No assert was removed.
- Q4, the stall probes, read against the code (their jobs are still queued):
  - Who logs a down: at the base, node1 is stopped for 17 s and cannot log the down in the 15 s wait,
    leader or not, which is the named reason. At the head the leader's line passes, because of the change.
  - Stop: at the base the 30 s wait ends inside the 31 s stall, failing "node4 stops on SIGTERM", the
    named reason. At the head 35 + 2 s plus slack covers 31 s plus a short stop, which is the derived bound.
  - Down: at the base the leader stopped 2.5 s from the kill breaks 1,750 ms, the named reason. At the
    head it passes only because of `standing_lapse`: the followers log suspect while the leader is
    stopped. It passes on the term F1 disputes, and it models a single-node stall that 6c260d does not
    show.

## Findings

| ID | Blocking | Kind | Introduced | Finding | Evidence | Fix | Class | Regression |
|---|---|---|---|---|---|---|---|---|
| F1 | yes | defect | this branch | Adding `standing_lapse` to the down bound is not derived from the mechanism and can absorb defects. It adds every alive node's standing lapse, back-dated by SUSPECT_AFTER, clipped to the wait, one to one, so a single node cut off from its leader for the whole wait makes the check vacuous (lapse = took, up to the 10 s window). The 6c260d case it was added for is a leader change, not a stall. node2 led from its `down -> up` at 230006.407. At 230012.405828/.405837, 450 ms after the kill, it logged `up -> suspect -> down` in one judge pass. `Membership::judge` (membership_node.cc:506-525) does that on the first judge after a node stops leading, against a stale answer time; a 1 s silence would log the two lines 500 ms apart. node1 then led: its suspect line at 230014.07 means its table started about 230013.07. The 2,620 ms is therefore the election (the test's own comment at test_cluster_process.py:893-894: "a killed leader waits for an election"). Nobody established why node2 stopped leading with 2 of 3 root voters alive. That may be a product defect, and the lapse term absorbs it, along with any stall of the leader's loop and any unrelated node's flap. | probe 261224-023650-4c324a; 6c260d log lines 191-231; test_cluster_process.py:917-923 at 7261f9853 | Root-cause node2's step-down in 6c260d run 4. If it is a defect, split it, as duplicate-clock was. Then derive the leader-change case from the election: when the node that logs the down is not the one `root_leader()` named before the kill, count DOWN_WITHIN + slack from the new leader taking office (a logged line, or the configured election timeout). Remove `standing_lapse`. Test: the lapse_vacuous.py case (b) shape, a 4 s down with no leader change, must fail at the fix, and a stall probe that forces a leader change after the kill must pass. The `three kill:* leader 2.5` probe, which shows a stall that nothing attributes, then fails at the head unless an election follows it. | a deadline follows only the mechanism the wait hit | |
| F2 | yes | gap | this branch | The longer stop wait (35 + 2 s plus slack) admits a stop that reached D16's deadline and still exits 0. Index chores still running at the deadline log "Index chores were still running at the shutdown deadline" and the stop goes on (manager.cc:1588-1590). The drains past the deadline return at once. If nothing is left and the pool joins within its 1 ms slice (manager.cc:1617-1645), the node exits 0 after its 35 s bound, and `check(x.stop() == 0)` passes. At the base the 30 s wait killed it and the check failed. This is stop-registry-task's class (a task that does not end on stop), and the wider wait absorbs it. Every stop in a `finally` (for example test_cluster_process.py:1796, and test_cert_renewal.py) never fails on any exit, at the base and the head alike. | manager.cc:1588-1590, 1617-1645; test_cluster_process.py:407-425 | A checked stop also fails when the node's log after its SIGTERM has a deadline line: "did not end", "abandoned", "at the shutdown deadline", "by the stop's deadline". Better, `run_case` scans every node log for them, which covers the unchecked stops too. Test: a harness self-test, a stub node that logs each line and exits 0 within the bound, fails the check. | no deadline absorbs a stop that did not end | |
| N1 | no | nit | this branch | The base stall probes' loops have no `\|\| exit 1`, and `--fails-without` accepts any FAIL line, so a base job can count on an unrelated FAIL in its last run. | jobs 6200df, 56304e, 6fb874 (cmd) | Grep the named FAIL line: "the root leader logs node", "node1 logs node", "node4 stops on SIGTERM". | | |
| N2 | no | nit | main | The 15 s wait in `removed` and the 10 s window in `three` are still fixed constants, while the docs say every wait follows the rule. The comment at test_cluster_process.py:1738-1739 says 15 s "covers DOWN_WITHIN and an election past it" without deriving it. | test_cluster_process.py:1738-1746, 916 | Derive it from the election timeout + DOWN_WITHIN + slack, or say why it is a cap. | | |
| N3 | no | nit | this branch | No probe exercises `EXIT_TAIL` on its own: the 31 s stall separates 30 s from 35 s, not 35 s from 37 s. | docs/dev/cluster-tests.md "Stall probes" | A 36 s `term:` stall, if EXIT_TAIL stays. | | |
| N4 | no | nit | this branch | The FreeBSD `sockstat` branch of `sockets()` has not been run: the FreeBSD rows run only on master pushes. | test_cluster_process.py:523-530 | It is proven by the FreeBSD row after landing. A4 covers it. | | |

## Not run

- The contributor's round jobs were all queued or running: f1c0e5/6200df (down), 580637/56304e (who
  logs a down), a7d283/6fb874 (stop), the soaks 262893/9da2ed/99c784/8325f4, A3 repro 1b6fe8 and
  build-test 858c15. I have not read whether each base probe printed its named FAIL line; N1 is what
  to check there.
- I ran no product run that drives a node into "did not end" or the chores deadline at the head. Q2's
  answer and F2 rest on manager.cc file:line reading. 1b6fe8, if it reproduces, would show exit 75
  failing "node3 stops" at the head.
- I did not root-cause node2's step-down in 6c260d run 4 (F1's fix starts there).
- No build: no probe needed one.
