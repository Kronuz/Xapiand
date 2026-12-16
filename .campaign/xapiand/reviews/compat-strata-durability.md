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

## Re-check

Commit: strata:d29b7015
Verdict: CHANGES
Date: 2026-12-16

### Evidence I relied on

The contributor's round at strata:d29b7015 (journal, Evidence): A1 261216-053838-7a6c44
(compat_t1, compat_t2-*, compat_group_state_install and _recovery); the mutants
fallback-newer-as-damage 261216-053852-610d05 (F1), block-version-unchecked 261216-053855-6fe45a,
late-state-decode 261216-053858-1f1e59 (F2 install) and late-state-decode-recovery
261216-053901-fbf3f9 (F2 recovery); the suite 261216-053903-7b942c. All at strata:d29b7015: A1
passed 6/6, the suite passed (exit 0), and each mutant fails its test (below). CI 49809964825 was
still queued when I wrote this.

### What I checked myself

Read: acb80a42, f7c94667, 205ea0c7, b2ecabaf, d29b7015 and `test/compat/group_state_test.cc`;
group.hh's open (`:290-400`), validate and activate (`:647-686`), `decode_whole` (`:695`),
`recover` and `adopt`; consensus `Driver::recover` (driver.h:391) and DRIVER.md "Recover gate";
`refound.hh` (`refound`, `refound_finish`, `leave_old`).

Probe: `state_reopen_probe.cc`, run by `run_state_probe.sh CASE:SEED ...` in
`.scratch/xapiand/review-compat-strata-durability/` (it builds compat_group_state_test in the slot
and compiles the probe with its flags; `--mutate refound-site` compiles it against a mutated copy
of group.hh, the checkout untouched). The versioned blob application of group_state_test: a newer
build writes state version 2, the older reads 1 only.

- 261216-055739-94002b, at strata:d29b7015, cases recovery, voters, refound, refound-killed, seeds
  1-3: all 12 runs pass.
  - recovery: a lone voter's older-build restart is refused twice naming `unsupported blob state:
    version 2`, the index and file set byte-identical each time, not marked damaged. The journal
    gains only the new process's own turn log (`l...-turns-N`, 16 KiB), as a control boot that
    opens no group does too. The newer build then reopens, leads, is not damaged, applied 15 (it had
    11), reads k0..k9 at version 1, writes three more and checkpoints.
  - voters: one follower of three refused the same way, the other two writing on. Its journal
    gains the turn log and its host-table record changes (`groups-...`, 77 to 217 bytes). Back on
    the newer build it rejoins and applies what the leader applied (11).
  - refound: the newer build re-founds (marker written, old group left), then the older build's
    restart (refound_finish, then the target's open) is refused naming the state with the index,
    set and journal byte-identical but for the turn log, and the marker kept. The newer build
    then serves the target at the marker's base and reads every key.
  - refound-killed: the marker written and the old group closed but not left, as a kill leaves
    it. The older build's `refound_finish` leaves the old group (its artifacts and table entry go)
    before the target's open refuses; the newer build then serves the target. See N4.
- 261216-055740-12be53, `--mutate refound-site` (`group.hh:314` judges the marker's bundle with
  `decode` alone, state `state_type{}`), refound seed 1: fails 4 checks, as it must. The older
  build's open succeeds ("refuses naming the newer state: no error") with an empty application
  state, founds the target (`+g...9-artifact-*`, `+groups-826-*`) and removes the marker (`-rf`).
  No suite test fails on that mutation (F3).

Answers to the lead's questions:

1. F1 is closed: `index_open.hh:374` rethrows `unsupported` ahead of the generic catch, and t2-log's
   case is the probe I ran in round 1. F2 is closed at every site in the code: install (validate
   refuses before `stage_image`; the test checks the learner's directory), recovery
   (`group.hh:339`, before `recover`/`adopt`; the test checks index and set), and re-found
   (`group.hh:314`, before `create_from_capture`; my probe checks index, set and journal). The
   re-found site has no test (F3).
2. R11. Between recover's return and the decode nothing runs: `group.hh:339` follows the
   `co_await driver.recover` with no suspension, so no staged close, table record, journal append
   or rename. Inside recover the one write is the journal's reopen of a closed entry (DRIVER.md,
   Recover gate), and after the refusal the open's teardown closes the row (`close_row(teardown)`,
   `:379`); neither touches strata's index or file set, and `hold_` keeps every delivered range
   unapplied. The half-recovered state is safe to reopen: the probe's lone voter (twice refused)
   and follower reopen on a build that reads version 2, not damaged, with every write and its
   value.
3. Yes. Each mutant commit differs from strata:d29b7015 by exactly the mutation it names, and each
   fails its test with FAIL lines: fallback-newer-as-damage 261216-053852-610d05, compat_t2-log,
   3 (refused as unsupported, no log above the newer one, directory byte-identical);
   block-version-unchecked 261216-053855-6fe45a, compat_t2-log, 2 (STRLOG02 mid-log refused as
   unsupported); late-state-decode 261216-053858-1f1e59, compat_group_state_install, 2 (no install
   activated, directory byte-identical); late-state-decode-recovery 261216-053901-fbf3f9,
   compat_group_state_recovery, 1 (index and set byte-identical).

### Findings

| ID | Blocking | Kind | Finding | Evidence | Fix | Class | Regression |
|---|---|---|---|---|---|---|---|
| F1 | no | defect | Closed: the fallback open rethrows `unsupported`; refused with the tree byte-identical. | `include/strata/core/index_open.hh:374`; t2-log case; mutant 261216-053852-610d05 | none | unsupported is never damage or skipped | "" |
| F2 | no | defect | Closed in code at validate, activate, recovery and the re-found base, all through `decode_whole`; install and recovery tested, re-found probed. | `include/strata/group/group.hh:314`, `:339`, `:656`, `:674`; 261216-053838-7a6c44; 261216-055739-94002b | none | refuse before any byte changes | "" |
| F3 | yes | gap | The re-found base, one of F2's four sites, has no test (R12). The F2 mutants mutate `decode_whole` itself, so a change at `group.hh:314` alone (the base judged by `decode`) passes the suite, and then an older build restarting on a newer re-found's marker opens with an empty application state, founds the target and deletes the marker: the state is lost, not refused. | probe 261216-055740-12be53 (`--mutate refound-site`); `include/strata/group/group.hh:314` | Add the probe's `refound` case to compat_group_state_test (`compat_group_state_refound`): refused naming the state, index, set and journal byte-identical but for the turn log, marker kept, and the newer build then serves the target. A mutant that judges `:314` with `decode` alone fails it. | refuse before any byte changes | "" |
| N4 | no | gap | In a re-found killed after its marker, the older build's `refound_finish` leaves the old group before the target's open judges the state, so the journal changes before the refusal. Safe: the marker is the re-found's commit point and holds the bundle, and the newer build serves the target from it (probe refound-killed). Worth one line in compatibility.md, beside F2's paragraph. | `include/strata/group/refound.hh:109-116`; probe 261216-055739-94002b | Document it, or judge the marker's state in `refound_finish` (it has no App today). Owner's call. | refuse before any byte changes | "" |
| N5 | no | gap | `activate`'s `unsupported` branch is reached by no test: validate judges the same bytes first with the same pure `App::decode`, so an install with an unreadable state fences there. | `include/strata/group/group.hh:671-679`; compat_group_state_install | None needed while validate and activate share `decode_whole`. | refuse before any byte changes | "" |
| N1 | no | gap | Carried from round 1: the learner's refusal of an unreadable bundle state is now named (R13 fences it); a newer staged log in `stage_image` still becomes an unnamed `validation_failed`. | `include/strata/group/group.hh:2011` (`stage_image`) | Owner's call, as in round 1. | named refusal | "" |

### Not run

- CI 49809964825 (queued at writing): its result is the lead's to read before accepting.
- Locally (quiet light, ~/.scratch/xapiand/recheck-compat-strata, not evidence) I built
  compat_test, compat_group_state_test and the probe once, and ran the four mutants against the
  same tree: the same FAIL lines as the jobs.
- No crash model: the round changes no write ordering. The recovery refusal under a power cut was
  not probed; the refusal writes nothing to the index or set.
- Install on a newer build after the learner's refusal (a fenced learner rejoining) was not probed.
- This reviewer ran as a subagent, not a titled session.
