# leader-none-bound: journal

State: blocked on lead: the cause is in product code (src/cluster/membership_node.cc), not the test's bound
Quest: .campaign/xapiand/quests/leader-none-bound.md (the lead's; never edit it)

Keep this current and commit it with the work, so a fresh contributor can continue. `campaign
status` reads State and the first step under Next. State is one of: working, waiting on jobs <ids>,
ready for review, fixing <findings>, blocked on <who>: <what>.

## Doing

- Session 1 (2026-12-22): read the wait's mechanism, built xapiand_cluster_test_node in the
  worktree (build/, RelWithDebInfo, ASSERTS), probed test_leader_none with a scratch timeline case
  (`.scratch/xapiand/leader-none-bound/probe.inc`, `run_probe.sh`; never committed) under
  `quiet light`, beside 8 busy loops on a host already at load 54. Found a product cause; no code
  changed, no job submitted.

## Next

1. The lead rules on the product fix (Blocked on); the test change follows it.

## Blocked on

Lead: the members' oscillation below is product behavior (src/cluster/membership_node.cc), outside
this quest's file set. No bound derived from the timers covers it, so a test-only change would be
a widened guess.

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

Options for the lead (product, src/cluster/membership_node.cc and the doc's table):
1. Recommended: a keepalive answers a leader only on that leader's own evidence: the leader this
   node heard answer as leader (`answered_at_`'s leader), else its replica's, else none; a leader
   learned by redirect is asked, not echoed until it answers. Breaks the echo at its source.
2. A redirect to the node that answered naming none earlier in the same tick is not followed:
   cheaper, but keeps the echo and covers only this cycle.
3. Jitter the tick: shortens the cycles, bounds nothing.
After (1), the test's wait is node 1's tick (`bounds::step_down`) then each member's exchange
(`bounds::leader_change`), derivable; the mutant with the old single 2.5 s wait then has a real
failing interleaving to show only if the fix's derivation exceeds it.

## Evidence

| Criterion | Evidence |
|---|---|
| A1 | Blocked: mechanism above (file:line); no fixed bound exists until the product fix |
| A2 | Blocked: no job submitted (a bound or event-driven wait in the test would hide the cycle) |
| A3 | <CI at 7875b094990b: cancelled, not failed: CI (a newer push supersedes it)> |

Jobs examined: 261221-193349-71413d (root-close-deadline's suite; failed only
cluster_node_leader_none :336).

## Result

None yet: no code changed.

## Rulings I made

- Did not widen `bounds::leader_change` or split the wait: the oscillation's length is set by tick
  alignment and jitter, not by a timer, so any fixed value is a guess.
