# doc-views-prospect: journal

State: working
Quest: .campaign/xapiand/quests/doc-views-prospect.md (the lead's; never edit it)

Keep this current and commit it with the work, so a fresh contributor can continue. `campaign
status` reads State and the first step under Next. State is one of: working, waiting on jobs <ids>,
ready for review, fixing <findings>, blocked on <who>: <what>.

## Doing

One entry (a `-` bullet) per step, newest last; the live part of this journal (State, Next, Evidence,
open findings) stays under about 150 lines: `campaign journal <id> --trim` moves old entries out.

- Round 1 (prospect:7b0b2fc): library done (reader.hh views + hooks' thread scratch + inverted codec,
  values.hh views + codec, merge.hh flat positions, positions_reader::append, inverter.hh keep_values
  span), strata pinned at 159c2ff6, test/owned_document.hh (owning builder, `view(storage)`, `kept()`),
  index_test migrated and passing (Debug). Now: migrating the other ~35 builders (test/, fuzz/, bench/,
  tools/), then A1/A2/A3 tests and mutants.

## Next

1. Migrate the remaining document builders; build all targets in build/ (Debug).
2. A1 test (poisoned documents, both flush paths, ASan), A2 counted apply, A3 counted merge + base digest.
3. Mutants on mutant/doc-views-prospect/<name>; docs/mechanisms/document-views.md; queue evidence.

## Blocked on

- Lead (msg-1445): widen the file set with include/prospect/inverter.hh (keep_values takes a span;
  its stale key comment) and tools/** (four document builders, built by default; A4 needs them).
  Edited on the branch meanwhile.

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
