# delete-intent-sync review: correctness (carrying the durability questions)

Commit: Xapiand:0022390dfa786d42132c1c926902949b5aa3066e (code head; 552c97e58 is journal-only)
Verdict: CHANGES
Date: 2026-12-01

APPROVE: lands as is, at this commit's code, with no blocking finding. CHANGES: lands once each
blocking finding's fix and its test pass the suite at the fixed commit; with only nits, an APPROVE.
REJECT: the approach is wrong; the quest is re-planned.

The code is right. One test gap blocks: the A1 test counts sync calls per file but never checks
that the bytes are ordered before the rename. A mutant that moves the bytes' ordering call after
the rename passes it.

## Evidence I relied on

- 261201-135717-459847 and 261201-140848-07fcee (A1 sync case, passed). Plain mode records one
  F_BARRIERFSYNC (85) on the file and one on the directory. Full mode records one F_FULLFSYNC (51)
  on each. The other mode's call is never recorded.
- 261201-135720-f01aba and 261201-140853-b227ac (raw-fsync mutant, failed as required).
- 261201-140859-b4095e (A2, passed): a 59-byte intent gives 118 refusals and 118 warnings. The
  start test passes, and the node kill-at-each-step restart still resumes a whole intent.
- 261201-140905-ab5bfa (skip-check mutant, failed as required). It reads truncated and flipped
  intents, and the warning count falls to 58 of 118. This mutant keeps only the length,
  trailing-newline and empty-line checks, so it is the "checks only the length" mutant (Q5), and
  the A2 tests kill it.
- 261201-135722-4c767a and 261201-135725-646ebd were cancelled. The two runs above replaced them.

## What I checked myself

- Probe job 261201-141500-501782 runs
  `.scratch/xapiand/review-delete-intent-sync-correctness/ordering_mutants.sh` in the branch
  worktree. It applies two ordering mutants of `write_intent` and runs
  `test_the_intent_syncs_under_the_flush_mode` against each:
  - `sync-after-rename` moves `io.replace(tmp, name)` before `io.order_files_and_directory(files)`,
    so the name can become durable before the bytes. It **survived**: 10 of 10 checks pass, with
    the same counts as the correct code.
  - `no-name-order` drops the second ordering point. It was killed: the directory flush count is 0
    (test_index_delete.cc:630). That holds on macOS only, by reading the test: in the Linux and
    FreeBSD branch (test_index_delete.cc:635-636), the first `order_files_and_directory` already
    fsyncs the directory, so this mutant would survive there.
- Code reading:
  - completion `posix.h` `order_files_and_directory`, `sync_directory` and `remove`.
  - `posix_sync.h` `files_sync_devices`.
  - `index_delete.cc` `write_intent`, `decode`, `intents`, `remove_intent` and `finish_holding`.
  - `pool.cc` `finish_drops` and `finish_index_deletes`.
  - docs/mechanisms/index-delete.md, and audit finding 1 (xapiand-prospect.md:148,160).

Answers to the lead's questions:

1. **Ordering.** The code orders the steps correctly:
   - The first call fsyncs the tmp file and the directory, then issues the mode's device call
     (barrier or full flush) through the file (index_delete.cc:428).
   - Then the rename (index_delete.cc:430).
   - Then a second call fsyncs the directory and issues the mode's call on it, before
     `finish_holding`'s first drop (index_delete.cc:431).

   The directory syncs use the same `PosixIO` and flush mode. These directory syncs follow the
   mode: the creation sync (index_delete.cc:415), `remove_intent` and the ordering points. Under
   full mode the creation sync and `remove_intent` get F_FULLFSYNC; under plain mode on macOS they
   get fsync. No raw `::fsync`, `::rename` or `::unlink` is left in index_delete.cc. The only raw
   filesystem call left is `fs::remove` of a never-renamed `.tmp` at start, which needs no sync.

   What the tests do not show is the order of these calls (F1).
2. **Torn intents.**
   - The seal covers every byte before it. `decode` takes the last 16 bytes as the seal and
     compares them, as a string, with `seal(body)` over everything before them. Uppercase hex,
     trailing garbage and zero-extension are all refused.
   - A truncated prefix passes only if a line inside the intent is itself a valid seal of the
     lines before it. That needs an index path holding a newline followed by a matching CRC (N2).
   - A refused intent stays on disk and is warned at every start.
   - The intent is removed last (index_delete.cc:394), and a cancel removes it only before any
     drop. A crash while files are being removed cannot leave a half-deleted index without its
     intent, except when the intent itself is torn (Q3, N1).
3. **Upgrade.** An old, unsealed intent is refused, with one warning per start, so the loss is not
   silent. `finish_drops` still finishes any shard caught mid-move. The shards not yet dropped and
   the settings document stay, so a half-deleted index serves. The note (index-delete.md:137)
   states the refusal but not this consequence or the remedy (N1).
4. **Reuse.** Yes. It uses completion's `PosixIO` with `engine::strata::posix_io_options()`, the
   same options as shards, the pool and the journal host. No second flush mechanism is added.
5. **Values.**
   - A2: the tests check the values: path, keys, file and an exact warning count. A length-only
     mutant fails them (ab5bfa).
   - A1: the test checks counts per site, not their order relative to the rename (F1).

## Findings

| ID | Blocking | Kind | Finding | Evidence | Fix |
|---|---|---|---|---|---|
| F1 | yes | gap | The A1 test records how many sync calls reach the file and the directory, but not when they happen relative to the rename. Moving the bytes' ordering call after `replace` (the name durable before the bytes, the torn-intent window this quest closes) passes it on every platform. On Linux and FreeBSD, dropping the second ordering point (index_delete.cc:431) also passes, because the first call already fsyncs the directory. | Probe 261201-141500-501782, mutant `sync-after-rename` SURVIVED (10/10); tests/test_index_delete.cc:611-641; src/database/index_delete.cc:428-431 | In the recording seam, note whether the intent's final name exists when each call is recorded. Assert that the file's flush-mode call (fsync off macOS) comes while only `<name>.tmp` exists, and that a directory call comes after the name exists. Add `sync-after-rename` to tests/test_index_delete_mutants.sh as a `--fails-without` job. |
| N1 | no | gap | The note says a pre-seal intent "is refused the same way; no delete is in flight across the upgrade of a running node". It does not say what is left: an index with some shards dropped and its settings kept, serving, with a warning that blames "a crash". Its premise is also unproven: a node stopped or crashed mid-delete, then upgraded, has a delete in flight. A torn intent under plain mode on storage without a real barrier leaves the same state. | docs/mechanisms/index-delete.md:133-138; src/database/index_delete.cc:459 | Owner's call. 1. Keep it as is (formats are open until release, D30), and state the consequence and the remedy (delete the path again; every step takes not-found as done) in the note and the warning. 2. Keep it and name the intent's file and the remedy in the warning only. |
| N2 | no | nit | An index path holding a newline and a crafted `crc32c <hex>` line makes a truncated prefix verify. The newline split is pre-existing; the journal names it. | src/database/index_delete.cc:284-317 | Refuse a newline in an index path at the API, or length-prefix the lines. |
| N3 | no | nit | A torn intent whose path cannot be recovered is never replaced, so it warns at every start forever (R2 keeps it on purpose). | src/database/index_delete.cc:458-461 | Name the file and the manual remedy in the warning. |
| N4 | no | nit | `sync_directory` is duplicated in pool.cc:803 and index_delete.cc (pre-existing; both use the same mechanism). | src/database/pool.cc:801-806; src/database/index_delete.cc:258-263 | One shared helper, outside this quest's scope. |
| N5 | no | gap | The diff edits docs/mechanisms/index-delete.md, which is outside the quest's file set (journal "Blocked on"). | `campaign status delete-intent-sync` | The lead widens the file set. |

## Not run

- The FreeBSD and Linux branches of the A1 test (CI's; my no-name-order conclusion there comes
  from reading the test).
- Any real power-cut or crash model. That is the durability lens's job, not run here.
- The full suite (A3) and CI (A4); CI was still running at 552c97e58.
- Whether `delete_document(..., commit=false)` for the settings is durable before the intent's
  removal (pre-existing, outside this diff).
- The re-issue-DELETE remedy for a half-deleted index left by a refused intent.
- A Debug or sanitizer build.
- This reviewer runs as a subagent, not a session of its own, so the session title rule does not
  apply.
