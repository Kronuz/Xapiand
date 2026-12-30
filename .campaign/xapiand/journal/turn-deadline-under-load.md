# turn-deadline-under-load: journal

State: working: A1, which writes differ
Quest: .campaign/xapiand/quests/turn-deadline-under-load.md (the lead's; never edit it)

Keep this current and commit it with the work, so a fresh contributor can continue. `campaign
status` reads State and the first step under Next. State is one of: working, waiting on jobs <ids>,
ready for review, fixing <findings>, blocked on <who>: <what>.

## Doing

One entry (a `-` bullet) per step, newest last; the live part of this journal (State, Next, Evidence,
open findings) stays under about 150 lines: `campaign journal <id> --trim` moves old entries out.

- A1: rows-logs of run 52748894864 (t7_asan.log) carry no per-write detail: model 2460 docs, dump 3110 (650 more =
  13 restores of 50), 29 restore 503s, 11 search 503s, 1 put and 1 replace 503 ("its turn did not come in time");
  one restore 503 says "the commit it joined did not end in time". Code: RESTORE ?commit sets DB_DISABLE_AUTOCOMMIT
  (search_views.cc:2337), applies its items, then DocIndexer::commit (handler.cc:4141) -> Shard::commit, whose busy
  propagates: the whole restore answers 503 with its items applied (journaled). Shard::finish_write already rules
  the opposite for single writes (busy commit: the write stands, autocommit commits it).
- harness d958a86ba: per-write answers (writes.ndjson) and `differ` (each differing id's last write, answer, applied).
- probe 261230-092357-b02ba3: ASan build + t7_asan as CI runs it, locally.

## Next

1. Read probe 261230-092357-b02ba3's `differ`; then A2.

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
