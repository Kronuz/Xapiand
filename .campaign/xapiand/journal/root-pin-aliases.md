# root-pin-aliases: journal

State: waiting on jobs 261223-235131-8dd12e 261223-235141-bb3b54 261223-235143-7913af
Quest: .campaign/xapiand/quests/root-pin-aliases.md (the lead's; never edit it)

Keep this current and commit it with the work, so a fresh contributor can continue. `campaign
status` reads State and the first step under Next. State is one of: working, waiting on jobs <ids>,
ready for review, fixing <findings>, blocked on <who>: <what>.

## Doing

One entry (a `-` bullet) per step, newest last; the live part of this journal (State, Next, Evidence,
open findings) stays under about 150 lines: `campaign journal <id> --trim` moves old entries out.

- 2026-12-23: A1-A3 tests and note on strata quest/xapiand/root-pin-aliases over strata:10c63236:
  test/placement/root_records_test.cc gains the alias command fixture (every prefix refused),
  alias_corpus() (the two seeds decode to their commands and back), refusals (alias key or record
  cut short, empty, max_alias kept, past max_alias put and erase, all 248 unknown family bytes
  unsupported for put and erase), and aliases_replayed() (A2: 7 node+alias commands live, replayed
  from empty, snapshot after 3 then replayed, snapshot at the end; same digest, alias values and
  versions checked). docs/mechanisms/placement-root.md: alias writes row, who writes, refusals.
  Committed strata:956915bb; local run: root records ok, corpus 18 inputs replayed.

## Next

1. Jobs and CI at strata:956915bb: `campaign wait --quest root-pin-aliases`; update Evidence.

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
| A1 | job 261223-235141-bb3b54 (placement_root_records + fuzz_placement_root_replay at strata:956915bb), pending |
| A2 | job 261223-235143-7913af (placement_root_records, its "aliases replayed: 7 commands" line), pending |
| A3 | [artifact] `docs/mechanisms/placement-root.md` (strata:956915bb): Keys table `A` row, "Aliases" bullet, Records rule, Commands "alias writes" row and paragraph |
| A4 | build-test 261223-235131-8dd12e, pending |
| A5 | [ci] CI run 51521310111 on quest/xapiand/root-pin-aliases at strata:956915bb (pushed), queued |

Note: job 7913af's second command runs the binary from the checkout root, where the relative
`__FILE__` corpus path misses, so its log carries a "corpus seed ... opens" FAIL on stderr; the
grep it gates on and the ctest run before it (from build/, the corpus found) are the proof.

## Result

<When the round's jobs pass: what changed, its measured effect with numbers and the jobs behind them,
and what it leaves open. Results and how it works go in the docs of the repository it changed
(docs/perf/, docs/mechanisms/, a library's own); name them here. `campaign map` shows this.>

## Rulings I made

- A2 lives in root_records_test.cc (in the file set), not root_group_test.cc (outside it): the
  root's snapshot is its index's commit plus `root::encode(state)`, so the test commits, closes and
  opens the index and decodes the state, exactly the two halves a bundle carries; group-level
  install is strata::group's, already tested for the root by root_group_test's replay oracle.
- The corpus check reads the seeds beside the test's source (`__FILE__`), since root.cmake (which
  could pass the path) is outside the file set.
- root_fuzz.cc (outside the file set) keeps no decode_alias slot: alias records are fuzzed through
  the command decoder, whose put check (valid_record) runs decode_alias on every `A` key.
