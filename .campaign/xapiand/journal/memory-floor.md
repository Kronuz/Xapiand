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

Round 1 footprint rows (strict, speed-floor's Release binaries, 20 Hz `proc_pid_rusage` phys_footprint;
jobs 261208-153956-0e3494 C-logs, 261208-153958-55a5da C-wiki): peak footprint S 149.6 vs X 138.7 MB (C-logs),
S 184.6 vs X 133.1 MB (C-wiki). X's 79.9 MB in the dry run was a vmmap sample taken before X's own peak.
S's peak is a spike in the load's first 0.1-0.3 s (10 MB to 142-188 MB in 50-150 ms), then 30-55 MB;
X's peak comes during the load (C-logs at 17-20 s) or at its start (C-wiki, 136 MB at 4.2 s).
Rounds 2-3: 261208-161141-1b020f, -161143-6becd3, -161145-c57bb2, -161147-0eeb56. Full MallocStackLogging
was too slow to use (requests took 15 s; smoke 261208-152819-16f40c cancelled); attribution goes by
MallocStackLogging=lite snapshots at each new footprint high (smoke 261208-155035-36ee9d).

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
