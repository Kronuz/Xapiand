# cluster-flakes: journal history

Doing entries trimmed from the journal, oldest first.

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

