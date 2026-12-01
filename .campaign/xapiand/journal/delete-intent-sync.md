# delete-intent-sync: journal

State: working
Quest: .campaign/xapiand/quests/delete-intent-sync.md (the lead's; never edit it)

Keep this current and commit it with the work, so a fresh contributor can continue. `campaign
status` reads State and the first step under Next. State is one of: working, waiting on jobs <ids>,
ready for review, fixing <findings>, blocked on <who>: <what>.

## Doing

T1 code written (uncommitted until it builds): `write_intent` through `PosixIO` + `posix_io_options()`
(create tmp, `order_files_and_directory({file})`, `replace`, `order_files_and_directory({})`), a
`crc32c <hex>` seal line, `decode` refusing a torn intent; tests in tests/test_index_delete.cc
(`test_the_intent_syncs_under_the_flush_mode`, `test_a_torn_intent_is_refused`,
`test_a_start_resumes_no_delete_from_a_torn_intent`); mutants `raw-fsync`, `skip-check` in
tests/test_index_delete_mutants.sh. Local build in ./build (deps cloned into ./.deps, untracked).

## Next

1. Build, run the three new cases and the existing ones locally; commit.
2. Jobs: A1 (sync case + raw-fsync mutant), A2 (torn cases + skip-check mutant + node restart test), A3 check.
3. Push, ready for review.

## Blocked on

Nothing.

## Evidence

Jobs prove criteria by their tags (`--for A1`); paste `campaign brief`'s generated table here.
Write the rows of [artifact], [decision] and [manual] criteria (a `path`, a decision id, who
checked what), name every job you examined, failures included (`campaign brief` lists failed
jobs no journal names), and answer each message by its id (msg-N).

| Criterion | Evidence |
|---|---|
| <A1> | <from `campaign brief`> |

## Result

<When ready for review: what changed, its measured effect with numbers and the jobs behind them,
and what it leaves open. Results and how it works go in the docs of the repository it changed
(docs/perf/, docs/mechanisms/, a library's own); name them here. `campaign map` shows this.>

## Rulings I made

- R1 The rename gets its own ordering point: after `replace`, `order_files_and_directory({})` (macOS plain:
  directory fsync + F_BARRIERFSYNC; full: F_FULLFSYNC; Linux: directory fsync). A plain `sync_directory`
  on macOS is fsync only, which would not order the intent's name before the first shard's move.
- R2 A torn intent is left in place (as the old "without its index" case was), warned at each start; a
  later delete of the same path replaces it. Not removed: it may be the only trace of a delete begun
  under the plain mode on storage without barriers.
- R3 `write_intent` moves into `index_delete::` (public), beside `intents()`, so the unit test writes a
  real intent through the seam `index_delete::intent_io` (called on each IO the intent builds).
- R4 The mechanism note docs/mechanisms/index-delete.md is outside the quest's file set; the lead's
  prompt assigns it, so it is edited here.
