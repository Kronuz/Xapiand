# leader-none-bound: journal

State: ready for review (lead, 2026-12-22): 721c86 test, e8d8c9 mutant (exit 8), 0b9bea 20 rounds beside 8 busy processes and 8dd8e6 build-test passed; TSan 96eb3e built no xapiand binary, so every process, parity and search case died at exec (its 63 node/server cases passed, 0 TSan reports); its rerun 261222-025459-e0d897 runs the cluster unit suites it builds
Quest: .campaign/xapiand/quests/leader-none-bound.md (the lead's; never edit it)

Keep this current and commit it with the work, so a fresh contributor can continue. `campaign
status` reads State and the first step under Next. State is one of: working, waiting on jobs <ids>,
ready for review, fixing <findings>, blocked on <who>: <what>.

## Doing

- Session 1 (2026-12-22): diagnosed the echo (below, "Diagnosis"); no code.
- Session 2 (2026-12-21, lead ruled option 1): fix at a9b173abd; targeted cluster_node_* and cluster_server_* (32) pass under `quiet light`; mutant commit 322899745 on mutant/leader-none-bound/echo (serve() names `leader_` again).

## Next

1. Jobs at c2071d5ff (fix a9b173abd): read each result; a failure gets one hypothesis, then a fix round.

## Blocked on

Nothing. For the lead to apply after root-close-deadline lands (docs/mechanisms/cluster-membership.md,
"Whom a node asks"; the doc is root-close-deadline's):

- Row "answer from X naming X" (:55), `leader L` and `contact C` cells:
  `leader X, heard: named in this node's answers; counts for standing` | `leader X, heard`
- Row "answer from X naming Y, another node" (:56), `leader L` and `contact C` cells:
  `leader Y, asked at once; not named in this node's answers until Y answers it as the leader` |
  `leader Y, asked at once; not named until Y answers`
- Paragraph "What a keepalive answers" (:73): "What a keepalive answers, as the leader's name, only on
  that leader's own evidence: `leading`, this node; else its replica's leader; else the leader it
  knows once that leader answered this node as the leader; else none. A leader learned by redirect is
  asked, never echoed before it answers, so two members never hand a stale leader back and forth; a
  node whose replica stops leading names none at once, not at its next tick."

## Diagnosis (session 1)

The mechanism. The wait at tests/cluster/test_node.cc:336 needs both members at "no leader" at once.
- Node 1 answers naming none only after its next tick drops its own lead (membership_node.cc:477;
  the answer's name is `leader_`, :131): up to one interval (500 ms) after `lead(0)`.
- A member asks the leader it knows at its tick (:491); node 1's answer naming none moves it to no
  leader, with the other member as contact, asked at once (:652-656, hurry :723).
- That other member answers with the leader *it* knows (:131), still 1 if it has not asked node 1
  yet or just re-adopted 1 itself; the asker adopts it and asks node 1 again at once (:647-650, the
  doc's row "answer from X naming Y", docs/mechanisms/cluster-membership.md:56). Two hurried asks a
  tick (:487) end some chains on the echoed 1.
- With the two members' ticks aligned (all three start together, the tick has no jitter, :497),
  each tick swaps their end states: one ends at 0, the other at 1, and the next tick mirrors it.
  Only timing jitter breaks the cycle, so its length has no bound from interval, deadline or dial.

Observed (probe, beside 8 busy loops, host load 54): 3 of 190 rounds cycled past node 1's tick,
1986, 982 and 986 ms against 482-501 ms in the other 187 (alone: 5 of 5 at 484-496 ms); the
long one's timeline (ms from `lead(0)`):

```
483 n1 leader=0     483 n2 asked 1, answered as leader (raced node 1's tick)
484 n3 leader=0     490 n3 leader=1   490 n3 leader=0
984 n2 0, n3 1, n2 1, n3 0, 985 n2 0, n3 1        (end: n2 0, n3 1)
1484 n2 1, n3 0, n2 0, n3 1, 1485 n2 1, n3 0      (end: n2 1, n3 0)
1984 n2 leader=0                                  (jitter: both 0)
```

Four swapped ticks past node 1's tick exceed the 2.5 s bound: the failure of job
261221-193349-71413d (test_node.cc:336 after 3.08 s, the wait's whole 2.5 s).

## The fix and the bound (A1)

- src/cluster/membership_node.cc serve() (the answer's name): `leading ? self : replica's leader ?
  it : leader_heard_ ? leader_ : 0`. `leader_heard_` (membership_node.h) is set in answered() when
  the answer from X names X, and cleared by set_leader() on every change of leader_ (redirect, miss,
  step-down, replica adoption).
- Why it ends the cycle: after node 1 answers none, only a member that has not yet asked node 1 since
  still holds it as heard; each member asks node 1 by its next tick (membership_node.cc tick, :491),
  and a member holding node 1 only by the other's redirect is no longer named, so nothing re-seeds
  the redirect. A member left at node 1 by a redirect asks it again at its own next tick.
- The bound (test_node.cc test_leader_none, `bounds::leader_change` = 3 intervals + a dial, 2.5 s,
  tests/cluster/hosts.h:316): node 1 names none at once (it no longer names itself once its replica
  stops naming it, no tick needed); each member's next tick (1 interval); a member left at node 1 by
  a redirect, its next tick (1 interval); that keepalive and its hurried ask answered within their
  deadline (1 interval each at most, ms in practice). 3 intervals worst case before the deadlines,
  inside 2.5 s with a dial's margin, so the bound stays; no widening.

## Evidence

| Criterion | Evidence |
|---|---|
| A1 | mechanism and bound above (file:line); 261222-011922-721c86 (cluster_node_leader_none at the fix, `--for A1,A2`); TSan, cluster tests, own slot and build: 261222-011953-96eb3e; build-test (`campaign verify`): 261222-011957-8dd8e6 |
| A2 | 261222-011933-0b9bea (leader_none 20 rounds beside 8 busy loops); mutant 261222-011928-e8d8c9 (`--fails-without`, 322899745 on mutant/leader-none-bound/echo: serve() names `leader_` again) |
| A3 | pending: CI at the pushed head |

Iteration (not evidence): the new phase of test_leader_none at master's membership code failed 5 of
5 probes (`CHECK(a && a->leader == 0)`, test_node.cc:347: node 2 named 3, learned by redirect).

Jobs examined: 261221-193349-71413d (root-close-deadline's suite; failed only
cluster_node_leader_none :336).

## Result

src/cluster/membership_node.{cc,h} (the answer's leader on its own evidence), tests/cluster/test_node.cc
(test_leader_none's redirect phase).

## Rulings I made

- Did not widen `bounds::leader_change`: the derived wait (above) is inside it once the echo is gone.
- The deterministic test is a phase of test_leader_none, not a new case: a new case needs a row in
  tests/cluster/CMakeLists.txt, outside the file set. Aligned ticks cannot be forced without a tick
  seam in Membership, so the phase reproduces the echo at its source: node 2 holding a leader learned
  by redirect that cannot answer (node 3's membership stopped, its transport up), probed 5 times.
- Kept master's order, the replica's leader before the heard one (the comment at serve() said the
  replica's is fresher): the order matters only where both exist and differ, which the echo never
  needs. Lead: say if the Decision's "heard, else its replica's" order was meant literally.
- A node that stops leading now names none at once rather than itself until its next tick: its own
  leader_ was set by its tick, never heard.
