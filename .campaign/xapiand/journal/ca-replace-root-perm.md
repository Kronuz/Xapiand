# ca-replace-root-perm: journal

State: ready for review at 554970206 (CI 52779569509 green; local 261230-095121-2e1153 passed)
Quest: .campaign/xapiand/quests/ca-replace-root-perm.md (the lead's; never edit it)

Keep this current and commit it with the work, so a fresh contributor can continue. `campaign
status` reads State and the first step under Next. State is one of: working, waiting on jobs <ids>,
ready for review, fixing <findings>, blocked on <who>: <what>.

## Doing

One entry (a `-` bullet) per step, newest last; the live part of this journal (State, Next, Evidence,
open findings) stays under about 150 lines: `campaign journal <id> --trim` moves old entries out.

- pins() wrote ca-one.<pid>.pem to state.parents[2].parent (above the case root, which as_node_user chowns to nobody); now state.parents[2] (the case root).

## Next

1. When the job passes and CI is green: State ready for review at the head commit.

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
| A1 | 261230-095121-2e1153 (the three cases at 8f2e0a87e, own .deps); CI run 52779569509 green at 554970206 |
| A2 | manual: the lead read FreeBSD master run 52748894858: tests 311, 316 and 317 fail on "PermissionError: [Errno 13] Permission denied: '/home/runner/work/Xapiand/Xapiand/build/tests/cluster/ca-one.<pid>.pem'", the path 8f2e0a87e moves into the case's directory |

## Result

<When the round's jobs pass: what changed, its measured effect with numbers and the jobs behind them,
and what it leaves open. Results and how it works go in the docs of the repository it changed
(docs/perf/, docs/mechanisms/, a library's own); name them here. `campaign map` shows this.>

## Rulings I made

<Decisions inside the quest's scope, so the reviewer can check them.>
