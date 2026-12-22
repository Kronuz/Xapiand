# root-leave3-tsan: journal

State: working
Quest: .campaign/xapiand/quests/root-leave3-tsan.md (the lead's; never edit it)

Keep this current and commit it with the work, so a fresh contributor can continue. `campaign
status` reads State and the first step under Next. State is one of: working, waiting on jobs <ids>,
ready for review, fixing <findings>, blocked on <who>: <what>.

## Doing

One entry (a `-` bullet) per step, newest last; the live part of this journal (State, Next, Evidence,
open findings) stays under about 150 lines: `campaign journal <id> --trim` moves old entries out.

- 2026-12-22: CI run 50968200902's log: the refusal's reason is "unavailable: the root is closed", the fallback of RootRecords::run (src/cluster/membership_root.cc:1297-1313, used by leave at :1481-1491): group_ absent or closed at the deciding node, or the leave's task threw (an exception that is not cs::rejected) or returned nullopt. After it every node named leader 2, node 1's replica voter, not leader, departure(1) active everywhere: nothing committed and leadership had moved from node 1.
- Probe 261222-055642-220b2a (TSan, 30 rounds beside 4 `yes` hogs, master's code): 0 of 30 failed; 4 hogs on 16 cores starve nothing.
- Probe 261222-062924-e6d2de at probe/root-leave3-tsan-why (2534ab579, a local ref, never lands: fprintf at RootRecords::run's fallback naming the exception, the test printing each node's leader view before the leave; patch in ~/.scratch/xapiand/root-leave3-tsan/probe.patch): 4 concurrent copies x 15 rounds beside 24 hogs.

## Next

1. Read probe 261222-062924-e6d2de; then decide test-side (follow the leadership move, as departure_voters does) or product-side.

## Blocked on

Nothing.

## Evidence

Jobs prove criteria by their tags (`--for A1`); paste `campaign brief`'s generated table here.
Write the rows of [artifact], [decision] and [manual] criteria (a `path`, a decision id, who
checked what). A row cites only what proves its criterion: every job it names passed at the code,
or is a fails-without result that still holds; a proof job still running stays in its row, where
`land` waits for it. Name the other jobs you examined, failures included, below the table (`campaign brief`
lists failed jobs no journal names), and answer each message by its id (msg-N).

| Criterion | Evidence |
|---|---|
| <A1> | <from `campaign brief`> |

## Result

<When the round's jobs pass: what changed, its measured effect with numbers and the jobs behind them,
and what it leaves open. Results and how it works go in the docs of the repository it changed
(docs/perf/, docs/mechanisms/, a library's own); name them here. `campaign map` shows this.>

## Rulings I made

<Decisions inside the quest's scope, so the reviewer can check them.>
