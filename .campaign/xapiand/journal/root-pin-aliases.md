# root-pin-aliases: journal

State: waiting on CI: strata run 51528596183 at 153f0d02, attempt 5: macos-arm64 was never acquired by a hosted runner in 4 attempts (GitHub arm64 capacity notice); every other platform green; correctness accepted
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

- 2026-12-24, fix round 1 (correctness review F1, F2) at strata:153f0d02:
  - F1 (class: a test's cost is bounded; sites: every boundary check at max_alias, root_records_test.cc
    fixtures() and rules(); max_path's has only the identity): the boundary keys of 2^32-1 and 2^32 bytes
    are views over a private anonymous mapping (MAP_NORESERVE where defined) whose first page alone is
    written; known_family, alias_of (the decoder's erase check) and valid_record (its put check) run on
    them, values checked (the alias's size and offset). The fixture's range check uses a 64 KiB 0xff alias.
    Local: test peak RSS 9.3 MB (`/usr/bin/time -l`); the reviewer's alloc_cap (1 GiB per allocation)
    prints `root records: ok`, exit 0, 9.8 MB.
  - F2 (class: test fixtures independent of cwd; sites: root.cmake's add_test of the records test, the
    only test reading the corpus by path besides the fuzz replay, which already passes it): the corpus is
    the test's one required argument (no __FILE__ fallback; none given prints a FAIL usage line, exit 2);
    root.cmake passes `${placement_root_dir}/root_corpus`. Local: from the checkout root with the path,
    ok; ctest, passed. The A2 job's command now keeps the test's exit status.

## Next

1. Jobs and CI at strata:153f0d02: `campaign wait --quest root-pin-aliases`; then the lead re-reviews.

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
| A1 | job 261224-004022-a83acf (placement_root_records + fuzz_placement_root_replay at strata:153f0d02) |
| A2 | job 261224-004025-8d044d (ctest from build/, then the test from the checkout root with the corpus path; exits on the test's status, then greps "aliases replayed: 7 commands") |
| A3 | `docs/mechanisms/placement-root.md` at strata:153f0d02: Keys table A row, "Aliases" bullet, Records rule, Commands "alias writes" row and paragraph, the boundary check's method |
| A4 | build-test 261224-004019-9f6631 |
| A5 | [ci] CI on quest/xapiand/root-pin-aliases at strata:153f0d02 (pushed) |

F1 probe (not a criterion): 261224-004037-7bdb4c runs the reviewer's alloc_cap (every allocation capped
at 1 GiB) at strata:153f0d02 and prints its peak RSS (.scratch/xapiand/root-pin-aliases/alloc_cap.sh).
Round 0 jobs 8dd12e, bb3b54, 7913af at strata:956915bb were cancelled by the lead (F1's memory).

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
- test/placement/root.cmake is outside the file set; the lead's fix-round assignment names its line 6
  (F2), so it changes there alone.
- F1: a 4 GiB address-space reservation of which one page is touched is not an allocation; the full
  decoder is not run at the boundary because `write::key` copies the key (4 GiB). The decoder's wiring
  to alias_of and valid_record is checked on short keys (the empty-alias put and erase refusals).
- root_fuzz.cc (outside the file set) keeps no decode_alias slot: alias records are fuzzed through
  the command decoder, whose put check (valid_record) runs decode_alias on every `A` key.
