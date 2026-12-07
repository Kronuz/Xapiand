# strata-close-mode: journal

State: waiting on jobs 261207-013043-b7b976 261207-013046-aa84d4 261207-013049-0894a8
Quest: .campaign/xapiand/quests/strata-close-mode.md (the lead's; never edit it)

Keep this current and commit it with the work, so a fresh contributor can continue. `campaign
status` reads State and the first step under Next. State is one of: working, waiting on jobs <ids>,
ready for review, fixing <findings>, blocked on <who>: <what>.

## Doing

Round 1 code done at strata:faa121c9 (pins 06a61d67, plumbing 04e9d330, test + doc faa121c9; merged the
pin prefix a851295b and its Linux fix 86a6fd0a per the lead's message). Submitting A1/A2 test, the
A1 mutant and A3 verify.

## Next

1. Wait on the round's jobs; fold any failure.
2. Merge strata main once the pin prefix lands (strata-refound-build-pins).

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

- R1 The branch merges the re-found's pin prefix (strata:a851295b, not yet on main) instead of pinning
  journal/completion again: consensus ba2ab65 needs completion 9ca83cc, which needs the prefix's PosixIO
  and flush_device changes outside this file set. Merging main once the prefix lands is then a no-op.
  Until then `main..HEAD` shows the prefix's files too.
