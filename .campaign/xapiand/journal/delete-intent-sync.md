# delete-intent-sync: journal

State: waiting on jobs 261201-140859-b4095e 261201-140905-ab5bfa, CI at 552c97e58
Quest: .campaign/xapiand/quests/delete-intent-sync.md (the lead's; never edit it)

Keep this current and commit it with the work, so a fresh contributor can continue. `campaign
status` reads State and the first step under Next. State is one of: working, waiting on jobs <ids>,
ready for review, fixing <findings>, blocked on <who>: <what>.

## Doing

T1 done at Xapiand:0022390df (pushed): `write_intent` through `PosixIO` + `posix_io_options()` (create tmp,
`order_files_and_directory({file})`, `replace`, `order_files_and_directory({})`), a `crc32c <hex>` seal line,
`decode` refusing a torn intent; tests in tests/test_index_delete.cc (`test_the_intent_syncs_under_the_flush_mode`,
`test_a_torn_intent_is_refused`, `test_a_start_resumes_no_delete_from_a_torn_intent`); mutants `raw-fsync`,
`skip-check` in tests/test_index_delete_mutants.sh. Locally (macOS, quiet light): all 13 cases pass, 308 checks;
plain mode records one F_BARRIERFSYNC on the file and one on the directory, full mode one F_FULLFSYNC on each;
59-byte intent: 118 tears refused, 118 warnings; both mutants fail their case.

## Next

1. Jobs land: copy `campaign brief`'s table below; CI green (A3 is CI's build-test, A4).
2. Ready for review once the lead widens the file set (Blocked on).

## Blocked on

Lead: the quest's file set lacks docs/mechanisms/index-delete.md, which the assignment told me to update (the
torn-intent paragraph); `campaign status` flags it for landing. Recommendation: add it to the file set.

## Evidence

Jobs prove criteria by their tags (`--for A1`); paste `campaign brief`'s generated table here.
Write the rows of [artifact], [decision] and [manual] criteria (a `path`, a decision id, who
checked what), name every job you examined, failures included (`campaign brief` lists failed
jobs no journal names), and answer each message by its id (msg-N).

| Criterion | Evidence |
|---|---|
| A1 | 261201-135717-459847, 261201-140848-07fcee; fails without: 261201-135720-f01aba, 261201-140853-b227ac |
| A2 | 261201-140859-b4095e (torn + start + node restart), fails without: 261201-140905-ab5bfa (skip-check); pending |
| A3 | ci:Build + unit + smoke at 552c97e58 (pending) |
| A4 | CI at 552c97e58 (running) |

Jobs at 0022390df (261201-135722-4c767a, 261201-135725-646ebd) were superseded by the --inputs resubmissions at
the head; the slot was checked clean after the stopped mutant job.

msg-1 (slot jobs and --after): every job here has its own `--build`, none `--after` a separate build; nothing
to recheck.

## Result

The delete intent is written through completion's PosixIO under the flush mode and sealed with a CRC-32C line;
a start refuses a torn intent (one warning, no gate, no delete). How it works: docs/mechanisms/index-delete.md
("The delete intent"). Open: an index path holding a newline still splits into keys (pre-existing, sealed
faithfully either way).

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
