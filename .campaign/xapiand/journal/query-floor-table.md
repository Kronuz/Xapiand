# query-floor-table: journal

State: ready for review (measurement only: no code; A3's rounds queue next)
Quest: .campaign/xapiand/quests/query-floor-table.md (the lead's; never edit it)

Keep this current and commit it with the work, so a fresh contributor can continue. `campaign
status` reads State and the first step under Next. State is one of: working, waiting on jobs <ids>,
ready for review, fixing <findings>, blocked on <who>: <what>.

## Doing

One entry (a `-` bullet) per step, newest last; the live part of this journal (State, Next, Evidence,
open findings) stays under about 150 lines: `campaign journal <id> --trim` moves old entries out.

- r1: A3's final table on master. Arms: before = the landing's first parent Xapiand:1361d2b00 (built here,
  `$Q/bin/xapiand-S-1361d2b00`), after = the landing Xapiand:5507a4064 (`$Q/bin/xapiand-S-908ef1c2a`, built by job
  261224-125430-5418a6 at Xapiand:908ef1c2a, whose src/, CMakeLists.txt and cmake/ equal 5507a4064's), X =
  `$Q/bin/xapiand-X` (alpha.11, cfc2a5b80, sha256 dc1447f7...). Before and after differ in src only by the resolver's
  node walk (src/index_resolver_lru.*). `$Q` = /Users/kronuz/code/Kronuz/Xapiand/.scratch/xapiand/query-floor-wiki,
  `$T` = this worktree's .scratch/xapiand/query-floor-table (outputs).

## Next

1. Queue: the before build (light), identity before->after on C-wiki and C-logs (light), five strict rounds per
   corpus (C-wiki: before, after, aa; C-logs: before+after, then aa), one exclusive final per corpus (before, after).
2. Read with `harness/latency/abread.py` and `$Q/r5read.py wiki|logs`; finals with closing_floor.py report at SF;
   write docs "Final table on master" and the owner's choice below.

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
