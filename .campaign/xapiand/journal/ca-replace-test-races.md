# ca-replace-test-races: journal

State: waiting on jobs 261230-174452-649b26 261230-174458-2bddd1 261230-174505-980c99 261230-174511-0447df 261230-174529-eeab04 261230-174535-0c472e (evidence round at c4c69e515)
Quest: .campaign/xapiand/quests/ca-replace-test-races.md (the lead's; never edit it)

Keep this current and commit it with the work, so a fresh contributor can continue. `campaign
status` reads State and the first step under Next. State is one of: working, waiting on jobs <ids>,
ready for review, fixing <findings>, blocked on <who>: <what>.

## Doing

- A1 from the CI logs (below); fix at Xapiand:c4c69e515; evidence round submitted (ids under Evidence).

## Next

1. When the jobs end: fill Evidence, State "ready for review" if all pass; push for CI (A4).

## Blocked on

stall-control under TSan (CI 52776138367 attempt 1) reads as a product behavior, not a test race (A3):
the lead decides. Evidence: stream 2 (64 MiB, node2 -> node1's /stall/ shard, started ~15:45:31.06)
answered 503 `shard rpc: not_leader` after 19.4 s, sent once (test_ca_replace.py:1343 at master);
node1's log shows `this node (1) up -> suspect -> down` at 15:45:45.53 and `down -> up` at :45.88,
mid-stream, and its cache dropped one `lead` record; the load (759 calls) met no refusal. So node1's
own liveness lapsed while it led the stream's shard under TSan, the group's leadership moved, and the
stream was refused. Only the last 40 log lines survive, so what held node1's keepalive is not named.
Options: (1) a product quest: find what holds a shard leader's keepalive during a 64 MiB stream under
TSan (x7-loop-stalls, log-full-turn's turn bound), with a TSan repro; (2) the case resends a stream
refused not_leader after a leadership move it can see (a narrowing of "sent once": the lead's call).
Recommendation: (1). Probe 261230-174610-db3ba2 (pending) runs stall-control 20x under local ASan load,
beside rotate-stall and slow-stream, to say whether it reproduces outside TSan.

## A1: each failing case's cause (file:line at master 591c7c8b2)

| Case, run | Cause | Kind |
|---|---|---|
| partition-K5, CI 52618775161 a1 (ASan) | PairCheck.run (test_ca_replace.py:242-249) reads `--local` at node1..node4 one after another and judges the pass as one instant. A pass took ~4 s (5 samples over the case's ~20 s): node1's bundle [A] was read before the replacement applied there, node4's issuer B after it renewed under B (resigning logged at node1 0.1 s after the replace). | test race |
| live, CI 52832640448 at 46c0cf1db (ASan) | the same rule, same pair: "node4's issuer B outside node1's bundle [A]", 11 samples over ~49 s (~4.5 s a pass under the load); node1 logged resigning 2.8 s after the replace. | test race |
| cold-resigning, CI 52618775161 a2, 52748894896 (master), 52761171144, 52832640448 (ASan) | test_cold released every hold before the restart (:1117-1118), so the record settled (11.4, 13.1, 13.0 s after the start) before `settled()` (:1148-1160) read a round; the check `judged > 0` (:1154-1157) failed with 0 rounds, no bundle wrong. | test race |
| down-during, FreeBSD 52840144070 a1 | `node4 joins` failed (Process.ready 30 s, test_cluster_process.py:461) and Cluster.up (:116-119) went on: every later check waited out its bound (root growth 120 s, node4 under B 2 x 60 s CLI timeouts), into ctest's 400 s, which kills the case before run_case prints node logs, so node4's join is not attributable from this run. The next join failure ends the case at once with its logs (Unmet). | unattributed: a join over 30 s on FreeBSD under -j4 beside rotate-stall; harness defect fixed |
| stall-control, TSan 52776138367 a1 | node1's liveness lapsed mid-stream (Blocked on). | product (A3) |

## Evidence

Jobs prove criteria by their tags (`--for A1`); paste `campaign brief`'s generated table here.

| Criterion | Evidence |
|---|---|
| A1 | `.campaign/xapiand/journal/ca-replace-test-races.md`: "## A1: each failing case's cause (file:line at master 591c7c8b2)" |
| A2 | 20x each under ASan+UBSan Debug -O1, ctest -j4 (all pending, after build 261230-174438-17602e): 261230-174452-649b26 (live, live-file, partition-K3/K5, cold-resigning), 261230-174458-2bddd1 (cold-trusting, crash-K1..K4), 261230-174505-980c99 (crash-K5/K6, crash-save, blip), 261230-174511-0447df (down-during, down-before, late-save, quorum-loss-trusting, partition-through-settle); check_pair_rule at the fix 261230-174535-0c472e, fails-without at the mutant bbfa6d905 (branch mutant/ca-replace-test-races/pair-rule, each pass judged as one instant) 261230-174529-eeab04 |
| A3 | `.campaign/xapiand/hunt.md`: "A node marks itself suspect and down while it streams a 64 MiB body to another node under TSan" |
| A4 | CI at the landed commit |

## Result

Pending the jobs. Fix at Xapiand:c4c69e515 (tests/cluster/test_ca_replace.py):

1. pair_faults/PairCheck: the pair rule judged at the instant between two passes, over the nodes
   (name, pid) whose answers both passes agree on; check_pair_rule (scripted passes) runs at every
   case's start. Class: every case using PairCheck (live, live-file, blip, crash-K1..K6, crash-save,
   late-save, partition-K3/K5, quorum-loss-trusting, cold-trusting/resigning) shares the one rule.
2. test_cold: the holds at the step stay through the cold start until a round reads every node's
   bundle with the record held, then are released. Class: cold-trusting and cold-resigning.
3. Cluster.up: a failed join or root growth raises Unmet; main's run() ends the case there.

## Rulings I made

1. The pair rule's soundness rests on bundles and issuers moving one way within a process's life;
   a restart is a new pid, so its answer is never held from before. A transient violation shorter
   than two passes goes unjudged (it did before too, by luck); links' `unverified` counters are the
   instantaneous witness and stay checked.
2. Keeping the cold holds delays the settle commit by one judged round (seconds); the cold start's
   own steps (start, link, renew) are unchanged, and the settle path after release is the one CI took.
3. No timeout changed.

## Rulings (lead)

- 2026-12-30, Blocked on (stall-control): option 1. The case stays as it is ("sent once" is the contract); node1
  marking itself suspect and down mid-stream under TSan is a product finding, on hunt.md as its own row, and its
  quest is the lead's to plan. A3 is met by writing it here; this quest does not wait for it.

