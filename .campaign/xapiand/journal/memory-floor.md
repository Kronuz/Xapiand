# memory-floor: journal

State: working
Quest: .campaign/xapiand/quests/memory-floor.md (the lead's; never edit it)

Keep this current and commit it with the work, so a fresh contributor can continue. `campaign
status` reads State and the first step under Next. State is one of: working, waiting on jobs <ids>,
ready for review, fixing <findings>, blocked on <who>: <what>.

## Doing

A1 only: attribute the load's footprint peak. Tooling in the home's `.scratch/xapiand/memory-floor/`
(`capture.py` wraps each arm: 20 Hz phys_footprint, and on the harness's stop a memgraph with
`--fullStackHistory` under `MallocStackLogging=1`; `run.sh` drives speed-floor's `closing_floor.py`
at Xapiand:37f4fec42, then `malloc_history -highWaterMark`). Jobs: -g builds of X (261208-152512-a1d465)
and S (261208-152516-51c24f); smoke 261208-152649-b2860a (S, C-logs, msl, speed-floor's Release binary).

## Next

1. Strict rows per corpus with the -g binaries: plain (true footprint peak) and msl (high-water mark by site).
2. Write docs/perf/memory-floor.md: top sites at file:line with bytes, mechanism, fix, files to widen.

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
