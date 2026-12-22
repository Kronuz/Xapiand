# root-leave3-tsan: journal

State: ready for review (evidence complete but CI at 4bd2e796e; the lead lands with the review waived)
Quest: .campaign/xapiand/quests/root-leave3-tsan.md (the lead's; never edit it)

Keep this current and commit it with the work, so a fresh contributor can continue. `campaign
status` reads State and the first step under Next. State is one of: working, waiting on jobs <ids>,
ready for review, fixing <findings>, blocked on <who>: <what>.

## Doing

One entry (a `-` bullet) per step, newest last; the live part of this journal (State, Next, Evidence,
open findings) stays under about 150 lines: `campaign journal <id> --trim` moves old entries out.

- 2026-12-22: CI run 50968200902's log: the refusal's reason is "unavailable: the root is closed", the fallback of RootRecords::run (src/cluster/membership_root.cc:1297-1313, used by leave at :1481-1491): group_ absent or closed at the deciding node, or the leave's task threw (an exception that is not cs::rejected) or returned nullopt. After it every node named leader 2, node 1's replica voter, not leader, departure(1) active everywhere: nothing committed and leadership had moved from node 1.
- Probe 261222-055642-220b2a (TSan, 30 rounds beside 4 `yes` hogs, master's code): 0 of 30 failed; 4 hogs on 16 cores starve nothing.
- Probe 261222-062924-e6d2de at probe/root-leave3-tsan-why (2534ab579, a local ref, never lands: fprintf at RootRecords::run's fallback naming the exception, the test printing each node's leader view before the leave; patch in ~/.scratch/xapiand/root-leave3-tsan/probe.patch): 4 concurrent copies x 15 rounds beside 24 hogs. 0 of 60 failed: CPU load alone does not reproduce it on this host.
- Probe 261222-064921-31470c (same ref, each process SIGSTOPped 0.3-0.9 s every 0.3-0.9 s): 39 of 40 failed, mostly the root never forming at :789; too harsh to tell anything.
- Probe 261222-071026-ca8124 (same ref, x4 concurrent x 10 rounds, each process paused 0.3-0.6 s every 2-4 s, as a descheduled TSan runner is): 7 of 40 failed, every one at the leave CHECK (:820 there, :814 at master), the leave refused "unavailable: no root leader answers" (6, src/cluster/departure.cc:134-137: node 1 names no leader or itself while its root copy names none) or "unavailable: the root did not commit it" (1, src/cluster/membership_root.cc:838-840). Its "before leave" lines show the cause: when the root reached three voters no leader was settled (every replica leader 0, or node 1 copy leader 2 while membership leader 0). The CI string "unavailable: the root is closed" (membership_root.cc:1297-1300 or an exception at :1304) is the same class, the leave at a deciding node in a leadership change; the instrumented fallback never fired in these 100 runs, so its exact branch stays unseen.
- Cause (A1): tests/cluster/test_cluster_node.cc:787-814 at master: the settled wait counts voters, not a leader every node names, and the one-shot leave takes the transient `unavailable` answer as final. No product bug: an `unavailable:` refusal decides nothing (departure.cc:36), and departure_voters already treats it as a leadership move.
- Fix 778e0f7a4: root_leave_of waits (root_election + leader_change) for a voter that leads, names itself and is named by every member, leaves that node, and asks again after an `unavailable` answer once a leader is named (at most 10 asks). Merged master 56d192be3.

## Next

1. Read A2 261222-113614-2a06cb (20 rounds at head, 4 hogs + pauses), A2 fails-without 261222-113617-218e45 (same at master), A1 261222-113619-1e1b91 (master, x4 x10 with pauses), build-test 261222-113621-e8f1a5; paste `campaign brief`'s table.

## Blocked on

Nothing. Note for the lead: probe 261222-071026-ca8124 exit 0 means it reproduced (7 of 40 refused), not "no refusal"; its command exits 0 only when a round failed.

## Evidence

Jobs prove criteria by their tags (`--for A1`); paste `campaign brief`'s generated table here.
Write the rows of [artifact], [decision] and [manual] criteria (a `path`, a decision id, who
checked what). A row cites only what proves its criterion: every job it names passed at the code,
or is a fails-without result that still holds; a proof job still running stays in its row, where
`land` waits for it. Name the other jobs you examined, failures included, below the table (`campaign brief`
lists failed jobs no journal names), and answer each message by its id (msg-N).

| Criterion | Evidence |
|---|---|
| A1 | lead (manual, 2026-12-22): the A1 stress probe (TSan, 4 processes x 10 rounds, paused 0.3-0.6 s every 2-4 s; it exits 0 only when it reproduces) at master f6c91e7cf reproduced the refusal 7 of 40 ("unavailable: ..."; job id ending 1e1b91); rerun at head b5348ef64: 0 of 40, every round ok (id ending 9b6c67). Cause in Doing: tests/cluster/test_cluster_node.cc:787-814 asks the leave before every node names one leader and takes an unavailable answer as final (src/cluster/departure.cc:134-137, membership_root.cc:838-840) |
| A2 | 261222-113614-2a06cb (0 of 20 failed); fails without: 261222-113617-218e45 (1 of 20 failed, 7 FAIL lines, at master) |
| A3 | CI green at 4bd2e796e19b |

## Result

<When the round's jobs pass: what changed, its measured effect with numbers and the jobs behind them,
and what it leaves open. Results and how it works go in the docs of the repository it changed
(docs/perf/, docs/mechanisms/, a library's own); name them here. `campaign map` shows this.>

## Rulings I made

- The test, not the product: an `unavailable:` refusal is transient and decides nothing; departure_voters already follows such a leadership move. The leaver is the leader every node names (keeps "the leader's too"), not a fixed node 1.
- A2's stress adds SIGSTOP pauses (0.3-0.6 s every 2-4 s) beside the 4 busy processes: 4 hogs on this 16-core host never reproduced it (0 of 30, 0 of 60 with 24 hogs), pauses do (7 of 40), as a descheduled CI runner does.
- The probe ref probe/root-leave3-tsan-why (2534ab579) is local only; delete it when the quest lands.
