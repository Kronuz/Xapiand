# strata-close-mode: journal

State: working
Quest: .campaign/xapiand/quests/strata-close-mode.md (the lead's; never edit it)

Keep this current and commit it with the work, so a fresh contributor can continue. `campaign
status` reads State and the first step under Next. State is one of: working, waiting on jobs <ids>,
ready for review, fixing <findings>, blocked on <who>: <what>.

## Doing

T1 round 1. Branch: merged the re-found's pin prefix (origin/quest/xapiand/strata-refound-build-pins
at strata:a851295b) and pinned consensus ba2ab65 and task 477a7d3 (strata:06a61d67). Building the group
tests at the pin; then group.hh/witness.hh take a `Close` mode on close, close_blocking and open's
teardown, and test/group/group_close_mode_test.cc reads what the store received.

## Next

1. Build at the pin (group tests), fix any consensus API drift inside the file set.
2. close(mode)/close_blocking(mode)/open(teardown)/witness close(mode) and open(teardown).
3. group_close_mode_test: modes (A1), created (A2), failed-open teardown, witness; mutant for A1.
4. docs/mechanisms/group-close.md (A5).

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
