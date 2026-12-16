# compat-strata review: durability

Commit: strata:bfcfabe7
Verdict: CHANGES
Date: 2026-12-15

APPROVE: lands as is, at this commit's code, with no blocking finding. CHANGES: lands once each
blocking finding's fix and its test pass the suite at the fixed commit; with only nits, an APPROVE.
REJECT: the approach is wrong; the quest is re-planned.

## Evidence I relied on

All at strata:bfcfabe7: build 261215-212435-d068e6; the A1, A2 and A3 tests 261215-212437-3c43d5,
261215-212442-cbf17d and 261215-212447-77503e; the mutants unsupported-as-noop
261215-212440-65b530, newer-log-read 261215-212445-661350 and block-version-unchecked
261215-212449-1a060f, each with its FAIL line; the full-suite gate 261215-222557-584f22; CI
49726191318. Together they establish:

1. Every reader in the journal's inventory refuses through `version_window::check` and `refuse`
   (files.hh): the segment, the files version, the STRLOG block, the bundle, the pin, the marker,
   the placement records, the namespace record, the root command (format, write kind, key family)
   and the root state. The T2 cases decode each one, and the file-backed ones (a plain open of the
   index, a staged pin, a marker) leave the tree byte-identical.
2. F8 on three voters: every replica fences naming the unsupported command, applies nothing past
   it, keeps its records, is not marked damaged, and fences again after a restart. The no-op
   mutant fails it.
3. W1 on a plain open: a newer log takes no append or rollover; an older one rolls over. W2: a
   format-3 namespace record is not rewritten. The newer-log-read mutant fails the W1 test.

## What I checked myself

Read: the diff 0bb64589..bfcfabe7; every `catch` in `include/strata/core` and
`include/strata/group/group.hh` that a newer-version error can reach; the group's open, recovery,
install (validate, stage, activate) and apply paths; the placement view's typed readers (W2); the
format-freeze quest.

Probe (scripts in `.scratch/xapiand/review-compat-strata-durability/`; `run_probe.sh PROBE.cc`
builds `compat_test` in the slot and compiles the probe with its flags):

- 261215-225250-ac7bba, `to_newer_probe.cc`: **FAIL**. The committed index fixture
  (`manifest-1`, generations 1 to 5), plus `manifest-6` holding one snapshot at files version
  `max_read + 1`, as a newer build's rollover leaves it. A plain open refuses it as unsupported
  with the tree unchanged. `open(io, {retained_predecessors = 2}, to = 5)` opens, reports
  `fallback{to 5, newest 6}`, and adds `manifest-7`, written at this build's files version.

Answers to the lead's questions:

1. Every inventory reader goes through the window. A newer version escapes the refusal in two
   places: the fallback open (F1) and the group's application state (F2). The second is not
   misread; it is refused only after the replica's bytes have changed. I found no reader that
   decodes a newer version or misreads an older one.
2. Byte-identity holds for the plain open, recovery's log read, a staged pin, a marker and the
   learner's stage check (`check_stage` reads the staged log with `readable()`; a refusal sweeps
   only staging names). It fails for `open(.., to)` (F1, probed) and for a bundle whose
   application state is unsupported, on install activation and on recovery (F2).
3. F8 is deterministic. Apply decodes only the command bytes, through `decode_command` and
   `valid_record`, and `valid_record` catches only `corrupt_record`. `damage()` claims none of the
   `unsupported` family, so every replica on the old build throws the same error at the same entry
   and fences. A mixed group fences its old replicas and never applies the entry as a no-op.
4. W1: plain open, yes; `open(.., to)` rolls a newer stream back to an older version (F1). W2: every
   placement operation reads the current record through a typed `view` reader that decodes it, so a
   newer record throws before anything is prepared. W3: static asserts and encoders use `write`.
5. One mechanism: yes. Numbering: the windows are today's pre-freeze constants, as the design's
   implementation table asks. The files window carries a pre-release `min_read` (N3).

## Findings

| ID | Blocking | Kind | Finding | Evidence | Fix | Class | Regression |
|---|---|---|---|---|---|---|---|
| F1 | yes | defect | `recover(to)` reads the newest log only to learn `newest`, and `catch (const std::exception&)` takes its `unsupported_index` as damage. So `open(.., to)` past a newer-version log treats that log as lost and writes a new log at this build's files version above it. The newer stream is rolled back to an older version (W1 forbids it), the bytes change (D1, D2: "a rollback past the window refuses ... with the bytes unchanged"), and the newer generations are discarded as if damaged. The catch predates the quest; the quest's claim (A1, A3) is what it breaks. | `include/strata/core/index_open.hh:370-376`; probe 261215-225250-ac7bba | Rethrow `strata::unsupported` ahead of the generic catch. Add the probe as a `compat_test` case (refused as unsupported, tree byte-identical); it fails without the fix. If the owner wants `open(.., to)` to override the window, that is an exception to D1 for PLAN's Decisions, not this quest's call. | unsupported is never damage or skipped | "" |
| F2 | yes | defect | The group decodes the bundle's application state last. On install activation and on recovery, `adopt` first activates a complete stage (`ix.install`, the set's staged files replace its own, then a sweep) and recovers the set to the bundle's lengths. Only then does `app_->decode(b.state)` refuse an unsupported state, such as the root's new `unsupported_record` for root state format 2. The refusal comes after the replica's strata index and file set changed. A rollback restart on a newer build's checkpoint is the case D1 names. Every application gets this order: compat-xapiand's shard state will too. | `include/strata/group/group.hh:1585` (resume and activate), `:1600` (`files_.recover`) before `:1605` (`app_->decode`); `include/strata/group/install.hh:670-690` | Decode `b.state` wherever a bundle is decoded, before anything is staged, activated or recovered: `validate` (`group.hh:626`), recovery's restore (`:328`), the re-found marker's base (`:313`), and the top of `adopt`. Test with an application whose `decode` refuses a marked state: install and recovery each refuse naming it, with the replica's directory byte-identical; each fails without the fix. | refuse before any byte changes | "" |
| N1 | no | gap | The learner drops the refusal's name. `validate` and `activate` swallow every decode error (`catch (...) {}`), and `stage_image` does too, including `check_stage`'s `unsupported_index`. So a newer bundle or a newer staged log becomes `validation_failed` with no name, the leader retries the full install, and activation reports "not a bundle at its boundary". Nothing changes on disk, but D1 asks for a named error. | `include/strata/group/group.hh:625-627`, `:639-641`, `:1955-1965` | Report `unsupported` by name (a fence or a logged reason) instead of a silent `validation_failed`. Owner's call whether a learner should fence or keep refusing. | named refusal | "" |
| N2 | no | nit | Key shape within a known family is closed but undocumented. `valid_record` returns false for a key of a known family in an unknown shape (say `S` plus a suffix), and that answers `corrupt`, then `invalid`. A later release adding a key shape inside an existing family without a new command format would no-op on old replicas and diverge. The test "a known family's malformed key is corrupt" fixes the rule, but compatibility.md's list of closed enumerations does not name it. | `include/strata/placement/records.hh:467-489`, `:577`; `docs/mechanisms/compatibility.md` "Manifest-log record kinds ... closed" | Add key shapes within a family to the closed list: a new shape is a new command format. | closed enumerations named | "" |
| N3 | no | nit | `files::window.min_read` is `0x8000'0008` (pre-term), not what release 1 writes. If format-freeze renumbers `files::pre_freeze` to a release number and leaves this literal, `reads()` becomes empty (`min_read > max_read`), and only the static assert's equality to `pre_term_version` guards it. | `include/strata/core/files.hh:76`, `include/strata/core/manifest_log.hh:396` | A `static_assert(min_read <= max_read && write <= max_read)` per window (or in a `consteval` constructor), and a note for format-freeze A3 that the files window collapses to the release number. | window numbering | "" |

## Not run

- No sanitizer or platform matrix: CI 49726191318 covers it.
- F2 has no probe run. It rests on the call order at the lines cited, and a probe would need a
  group-level harness (`test/group/world.hh` with an application whose `decode` refuses). The test
  F2's fix adds is that probe.
- I did not rerun the T1, T2, F8 or W tests or the mutants: the jobs above passed at this commit.
- I did not audit the Xapiand-side readers (shard command, cluster record, replica list): those
  belong to compat-xapiand.
- I did not run a crash model: the quest changes no write ordering. Its refusals sit before the
  open's first write, except at F1 and F2.
- This reviewer ran as a subagent, not a titled session.
