# strata-applied-term: journal

State: waiting on jobs 261130-115408-20e841 261130-115423-bf62d3 261130-115427-44370c 261130-115431-c1a606 261130-115434-91a99b 261130-115438-bed3ed 261130-115442-99ada5 261130-115446-fe4d5c 261130-115450-4a33d4 261130-115454-1b81b1 261130-115459-aaa823 261130-115503-032340
Quest: .campaign/xapiand/quests/strata-applied-term.md (the lead's; never edit it)

Keep this current and commit it with the work, so a fresh contributor can continue. `campaign
status` reads State and the first step under Next. State is one of: working, waiting on jobs <ids>,
ready for review, fixing <findings>, blocked on <who>: <what>.

## Doing

Round 1 code done at strata:2ef1b921 (pushed). rocksdb-parity merged first (strata:f5645094, a
fast-forward: the branch had no commits). Targeted runs under quiet light passed locally:
manifest_log_test, index_test (whole and `applied-term`), defer_io_test's hash updated; all ten
mutants of test/index_applied_term_mutants.py killed locally.

## Next

1. Read the jobs below; on green, set State to ready for review (durability lens).
2. Lead: widen the file set (msg-416).

## Blocked on

Lead: the file set. `include/strata/files/**` does not exist; the change also touches
include/strata/core/files.hh (the pre_freeze bump the contract names), index_apply.hh,
index_commit.hh, test/fixtures/manifest_log/**, docs/mechanisms/manifest-log-codec.md and
test/defer_io_test.cc (its hash over the logs' bytes, 0x8000'0009). Asked in msg-416.

## Evidence

Jobs prove criteria by their tags (`--for A1`); paste `campaign brief`'s generated table here.
Write the rows of [artifact], [decision] and [manual] criteria (a `path`, a decision id, who
checked what), name every job you examined, failures included (`campaign brief` lists failed
jobs no journal names), and answer each message by its id (msg-N).

| Criterion | Evidence |
|---|---|
| A1 | value tests 261130-115423-bf62d3; mutants (`--fails-without`) reopen-drops-term 261130-115427-44370c, commit-drops-term 261130-115431-c1a606, term-from-head 261130-115434-91a99b, term-always-written 261130-115438-bed3ed, apply-keeps-term 261130-115442-99ada5, install-keeps-term 261130-115446-fe4d5c, lower-term-accepted 261130-115450-4a33d4, pre-term-refused 261130-115454-1b81b1, pre-term-unwidened 261130-115459-aaa823, pre-term-appended 261130-115503-032340 |
| A1b | 261130-115423-bf62d3 (`applied_term_cases`: an empty transaction at {4, 1} with term 6 records and commits (4, 6)); mutant apply-keeps-term 261130-115442-99ada5 |
| A2 | build-test 261130-115408-20e841; CI on the pushed branch |
| A3 | docs/mechanisms/applied-term.md; CHANGELOG.md (created: strata had none) |

## Result

`apply(t, at, term = 0)` and `applied_term()` in strata's core; the manifest log's applied_term
scalar (bit 5, after applied_count), files version 0x8000'0009, a 0x8000'0008 log read with term 0
and rolled over at its first commit. How it works: strata docs/mechanisms/applied-term.md. Matches
strata-journal-behind's `applied_term_known` stub (`apply(t, at, std::uint64_t)`, `applied_term()`),
so its contributor deletes the stub and the two-argument branch. No timing claim: one scalar per
term change in the edit, none otherwise.

## Rulings I made

- `apply(t, at, term = 0)`: one signature with a default, so the stub's `requires` holds and every
  standalone or turn-log caller keeps writing 0 unchanged.
- A term below the applied one at a new position throws `std::invalid_argument` before any change
  (a log's terms never decrease); a skipped replay keeps the pair.
- An old manifest (files version 0x8000'0008, `files::pre_term_version`) reads with term 0: the
  snapshot lacks the scalar, edit masks widen past applied_count; its open owes a rollover
  (`log_read::version`), so no new-version edit is appended to an old log.
- The previous fixtures stay as the old-version proof (test/fixtures/manifest_log/pre-term).
- CHANGELOG.md did not exist in strata; created with an Unreleased section.
