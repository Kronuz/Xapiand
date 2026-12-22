# memory-floor-wiki: journal

State: working
Quest: .campaign/xapiand/quests/memory-floor-wiki.md (the lead's; never edit it)

Keep this current and commit it with the work, so a fresh contributor can continue. `campaign
status` reads State and the first step under Next. State is one of: working, waiting on jobs <ids>,
ready for review, fixing <findings>, blocked on <who>: <what>.

## Doing

One entry (a `-` bullet) per step, newest last; the live part of this journal (State, Next, Evidence,
open findings) stays under about 150 lines: `campaign journal <id> --trim` moves old entries out.

- 2026-12-21 Step 1, the residual at master 4ea4527c7 (indexing-restructure landed): harness copied from
  memory-floor's scratch to the home's `.scratch/xapiand/memory-floor-wiki/` (`sx.sh`, `run.sh`, `capture.py`,
  `lite.sh`, `sites.py`, ...). Jobs at abfd7c7ea (code = master): 261221-233258-a93591 C-wiki S vs X 5 rounds;
  261221-233307-dc6b30 C-logs S vs X 3 rounds; 261221-233306-7c837f C-wiki lite attribution (2 snapshots from 110 MiB).

## Next

1. Read the three jobs; rank the C-wiki spike's sites; fix the largest inside the file set (StrataDocument) or
   write Blocked on for sites outside it (handler.cc's `Admitted::prepared`, `Request::append`'s zones).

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
