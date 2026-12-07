# delete-intent-sync: The delete intent follows the flush mode and refuses a torn file

Risk: high (durability). The lead writes this quest; contributors read it and never edit it. Its
machine state (status, branch, checks, reviews) is in `state.json`: `campaign status delete-intent-sync`.

## Outcome

An index delete's intent file is written, synced and renamed under the same flush mode as every
other durable write. Today `write_intent` syncs with a raw `::fsync` (src/database/index_delete.cc:296),
which on macOS leaves the data in the drive's cache, and its reader has no checksum or terminator,
so a power cut can leave a renamed intent that is empty or torn, and the restart acts on it. After
this quest the intent goes through completion's sync (the flush mode, as strata's files do), and
the reader refuses an intent that is not whole: a torn intent is treated as no intent, with a
warning, and the delete is not resumed from it. Found by the D187 platform audit (Xapiand
`.scratch/xapiand/platform-audit/xapiand-prospect.md`, asymmetry 1).

## Acceptance criteria

- A1 The intent's sync follows the flush mode: a test with a fault-injecting or recording IO shows
  the full-flush call on the intent file and its directory under `--full-flush-ordering`, and a
  mutant restoring the raw `::fsync` fails it.
- A2 A torn intent is refused: tests truncate a written intent at every byte offset and flip a
  byte; the restart never resumes a delete from a damaged intent and logs one warning; a whole
  intent still resumes (the existing restart tests, unchanged). A mutant that skips the check fails.
- A3 The suite passes: the build-test check.
- A4 [ci] CI is green on every platform it runs.

## Contracts

The intent file's bytes change (a terminator or CRC). Formats stay open until release (D30); an
intent written before this change is refused as torn (no delete is in flight across the upgrade
of a running node), and the quest states that in the mechanism note.

## Decisions

- Lead (2026-12-01): a correctness and durability fix (D187), high risk, one durability review.

## May land early

None.

## Tasks

- T1 The sync path, the check, the tests (files above; implementation, strong, high).
