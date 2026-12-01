# delete-intent-sync: journal

State: ready for review; jobs pending at the head: 261201-145639-89587c 261201-145642-882e60 261201-145644-02b0b3 261201-145648-b3ebf1 261201-145650-bf3ac4 261201-145653-e913e3; CI at 4c1cd0eb6
Quest: .campaign/xapiand/quests/delete-intent-sync.md (the lead's; never edit it)

Keep this current and commit it with the work, so a fresh contributor can continue. `campaign
status` reads State and the first step under Next. State is one of: working, waiting on jobs <ids>,
ready for review, fixing <findings>, blocked on <who>: <what>.

## Doing

Fix round 1 (correctness review, .campaign/xapiand/reviews/delete-intent-sync-correctness.md) done at
Xapiand:4c1cd0eb6 (pushed; CI runs there; this journal commit stays local so the push does not cancel it):
- F1 (blocking): the recording seam notes, at each sync, whether the intent's name is in the directory. The test
  asserts the file's flush comes while only `.tmp` exists (before >= 1, after == 0) and a directory flush after the
  name (after >= 1), in the macOS branch (barrier / F_FULLFSYNC) and the Linux/FreeBSD branch (fsync). Class: the
  ordering points of `write_intent`, i.e. bytes-before-name (mutant `sync-after-rename`, now in
  tests/test_index_delete_mutants.sh) and name-before-first-drop (reviewer's `no-name-order`; on Linux/FreeBSD the
  first call's directory fsync comes before the name, so the after-the-name check now kills it there too). Locally
  on macOS both mutants are killed; the reviewer's probe exits 0.
- N1 (lead: take it): the torn-intent warning names the file, the index its first line holds, and the remedy
  "delete it again"; the A2 test checks all three. The note states that a delete in flight across the upgrade
  leaves its index half-deleted and serving until deleted again.
- N2-N4 left (lead files them as follow-ups). N5 closed: the file set includes the note.

## Next

1. Jobs at the head pass (listed in Evidence); CI green at 4c1cd0eb6.

## Blocked on

Nothing.

## Evidence

Jobs prove criteria by their tags (`--for A1`); paste `campaign brief`'s generated table here.
Write the rows of [artifact], [decision] and [manual] criteria (a `path`, a decision id, who
checked what), name every job you examined, failures included (`campaign brief` lists failed
jobs no journal names), and answer each message by its id (msg-N).

| Criterion | Evidence |
|---|---|
| A1 | 261201-145639-89587c (sync case, ordered); fails without: 261201-145642-882e60 (raw-fsync), 261201-145644-02b0b3 (sync-after-rename); F1 confirming probe 261201-145648-b3ebf1 (reviewer's ordering_mutants.sh, every mutant killed) |
| A2 | 261201-145650-bf3ac4 (torn + start + node restart); fails without: 261201-145653-e913e3 (skip-check) |
| A3 | `ci:Build + unit + smoke` at 4c1cd0eb6 |
| A4 | CI at 4c1cd0eb6 |

Round 0 jobs (ran the code before F1/N1): 261201-135717-459847, 261201-140848-07fcee, 261201-135720-f01aba,
261201-140853-b227ac, 261201-140859-b4095e, 261201-140905-ab5bfa passed; 261201-135722-4c767a, 261201-135725-646ebd
superseded. Reviewer's probe 261201-141500-501782 showed `sync-after-rename` surviving (F1).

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
