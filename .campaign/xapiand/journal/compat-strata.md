# compat-strata: journal

State: ready for re-check confirm (F3)
Quest: .campaign/xapiand/quests/compat-strata.md (the lead's; never edit it)

Keep this current and commit it with the work, so a fresh contributor can continue. `campaign
status` reads State and the first step under Next. State is one of: working, waiting on jobs <ids>,
ready for review, fixing <findings>, blocked on <who>: <what>.

## Doing

- Inventory (strata main 0bb64589; reader = where the version is judged today):

| Format / record | Version field today | Reader today | Unknown today |
|---|---|---|---|
| segment `STRSEG01` | u32 at 8, CRC-32C of 0-11 at 12; `pre_freeze` 0x8000000D (format.hh:72-75) | `format::read_version` (format.hh:270) | unsupported_segment (D1 already) |
| segment structure bits | footer u64 word | `classify_structures` (format.hh:414) | unsupported_segment (D1 already) |
| files family / manifest-log snapshot | LEB128 files version in the snapshot; reads 0x80000008 (pre_term) and 0x80000009 | `decode_snapshot` (manifest_log.hh:786) | unsupported_index |
| manifest-log edit | none: decodes under its snapshot's version (W1's declared stream version) | `decode_edit(.., v)` | n/a |
| manifest-log record kind | `log_kind` 1/2, closed within a files version | decode_snapshot/edit | corrupt_index |
| `STRLOG01` block (journal framing) | magic digits 6-7, no family split | journal `framing::parse_header` compares 8 bytes whole | torn tail or damage (wrong: must be unsupported) |
| retired `STRMAN01` manifest | magic | `read_log` | unsupported_index |
| index attributes | tag low bit = required | `get_attributes` | unsupported_index (required) / dropped (cache) |
| group command (core/command.hh, not in file set) | kind + version v1 | `decode` command.hh:207 | unsupported_index (D1 already) |
| group bundle `STGBND\0\2` | magic bytes 6-7 (u16 2) | `group::decode` (bundle.hh:121) | corrupt_bundle |
| install pin `STGINS\0\1` | magic bytes 6-7 (u16 1) | `decode_pin` (install.hh:302); `staged()` turns corrupt into none | corrupt_pin |
| re-found marker `STRF` | u32 version 1 at 4 | `decode_marker` (refound_marker.hh:111) | corrupt_refound_marker |
| placement records D G L N S V | format byte 1 | `decode_*` (records.hh) | corrupt_record |
| placement namespace record P | format byte 1, or 2 with attributes | `decode_namespace` | corrupt_record |
| root command | `command_format` 1; write kind 1/2; key family D G L N P S V | `decode_command` (records.hh:534) | corrupt_record -> `invalid` no-op (F8) |
| root app state (bundle state) | 1 byte `record_format` | `root::decode` (root.hh:73) | corrupt_bundle |

- Built (strata:ed3a9318, in-set only): `version_window` + `strata::unsupported` in files.hh, every format above through it, STRLOG block check, root fence (F8), test/compat (compat_test: t1, t2-records, t2-segment, t2-log, writers; compat_root_fence_test seeds 1-3; mutants.py), docs/mechanisms/compatibility.md, PLAN.md window line, peer-transport D6 note.
- Local (quiet light, with the out-of-set patch applied): compat_* 8/8, placement_root_records, fuzz_placement_root_replay, group_refound*, group_install*, group_install_bundle_*, manifest_log, core_boundary, placement_root_group all pass. Mutants killed locally: unsupported-as-noop (fence test: node 3 not fenced, applied 3 vs 2), newer-log-read (writers: commit on the next files version read and rolled over), block-version-unchecked (t2-log: STRLOG02 mid-log read as damage).

## Next

1. Jobs at strata:898efbf2 run (ids under Evidence); CI 49822238682 (pushed). When they pass: `campaign accept compat-strata durability --confirm F3=261216-063659-d35e93 F2=261216-063659-d35e93` (A1 suite job runs compat_group_state_refound and _stage), then the lead's re-check.

## Fix round 1 (durability review, .campaign/xapiand/reviews/compat-strata-durability.md)

| Finding | Commit | Fix | Test |
|---|---|---|---|
| F1 | strata:acb80a42 | index_open.hh fallback open: `catch (const unsupported&) { throw; }` ahead of the generic catch | compat_test t2-log case "an open to an older generation past a log of the next files version" (refused, no log above the newer one, tree byte-identical); mutant `fallback-newer-as-damage` restores the swallow, killed locally (3 FAIL lines) |
| N3 | strata:f7c94667 | `version_window::ordered()` (min_read <= write <= max_read), `static_assert` at all nine constexpr windows; files window notes that min_read becomes the release number at the freeze | compile-time |
| N2 | strata:205ea0c7 | compatibility.md: key shapes within a known family are closed; a new shape needs a new command format | doc |
| F2 | strata:b2ecabaf, d29b7015 | group.hh `decode_whole` (bundle then `App::decode`): validate (unsupported fences the learner, validation_failed), activate (fence_local + activation_failed naming it), recovery's restored image (decoded right after `driver.recover` returns), re-found base (before `create_from_capture`); `adopt(b, state)` takes the decoded state | `compat_group_state_test install|recovery` (repair_world replicas of a versioned blob app; newer leader writes state v2, older build reads 1): learner fences naming `unsupported blob state: version 2`, 0 installs, dir byte-identical; rollback restart's open refuses naming it, dir byte-identical, not marked damaged. Mutants `late-state-decode` (install) and `late-state-decode-recovery`: killed locally (FAIL lines: install staged + activated, dir changed; recovery set cut back) |
| N1 | strata:898efbf2 | lead's ruling (D203): `stage_image` catches `unsupported` from the stage and records it (`group::stage_refusal()`, names the version); the stage is swept and validation_failed answered as before; no fence | `compat_group_state_test stage` (a forged newer log block served as the pin and chunk: refusal names version 2, learner not fenced, no install, nothing staged kept); mutant `stage-refusal-unnamed` |
| F3 | strata:898efbf2 | none in code (the site already uses decode_whole) | `compat_group_state_test refound` (`compat_group_state_refound`): older build's restart on a newer re-found's marker refused naming the state, marker kept, journal byte-identical but for the turn log (target unfounded), index and set byte-identical, newer build then serves the target; mutant `refound-base-decode-only` (group.hh:314 judged by `decode`) |
| N4 | strata:898efbf2 | compatibility.md: one sentence, an older build's `refound_finish` leaves the old group before the target's open refuses; safe (the marker is the commit point) | doc |

Local at strata:205ea0c7 (quiet light, not evidence): full build, then ctest -R "compat|manifest_log|retention|format14|group_install|group_refound|root|placement|index_open|fallback" 52/52 pass. No jobs queued, not pushed (lead's order: evidence once, after F2).

Class of F1 (unsupported is never damage or skipped). Sites with a catch a newer version reaches in core: the fallback open (fixed). The reviewer read every `catch` in include/strata/core and found no other; the group's swallows (validate, activate, stage_image) are N1 and F2's, in group.hh.

Class of F2 (refuse before any byte changes): validate, activate/adopt, recovery restore, re-found base: all in group.hh, all in the F2 plan.

Class of F2 (refuse before any byte changes; invariant: no site acts on a bundle whose state is unjudged). Sites: validate, activate, recovery restore, re-found base: all through decode_whole. Tests per site: install (validate; activate unreachable once validate fences), recovery. Re-found base: same helper, no separate test (R12).

Local at strata:d29b7015 (quiet light, not evidence): full build, ctest -R "compat|group|placement|refound|install|repair|index_open|fallback" 90/90; both F2 mutants killed; seeds 2-4 of both cases pass.

## Messages

- msg-1 (lead, unblocked): merged strata main (8f3090df) into the branch at strata:03a84a7a, clean (close-join-now touched close paths only); F2 implemented per the plan below.

## Blocked on

- **F2 (lead resumes after strata-close-join-now lands; group.hh is its file).** Plan:
  1. One helper in group.hh: `std::pair<bundle, state_type> decode_whole(std::string_view bytes)` = `decode(bytes)` then `app_->decode(b.state)`; every site that decodes a bundle uses it, so the application state is judged before anything is staged, activated or recovered.
  2. Sites: `validate` (:626) and `activate` (:639) decode through it and let `strata::unsupported` out of their `catch (...)` as a named refusal (fence the learner, `group_fenced` naming the error; N1's naming comes with it for this family); recovery's restore lambda (:328); the re-found marker's base (:313) before `create_from_capture`; `adopt` (:1582) takes the decoded state from its caller instead of calling `app_->decode` at :1605 after `resume` and `files_.recover`.
  3. Test in test/compat/ (in set): `compat_group_test` on test/group/world.hh with an application whose `decode` throws `strata::unsupported` on a state starting with a marker byte. Cases: (a) install: a learner given a bundle with the marked state refuses naming it, its directory byte-identical; (b) recovery: a replica whose journal image holds the marked state refuses at open naming it, byte-identical; (c) re-found base with the marked state refuses before the found. Each with a mutant restoring the late decode (`--fails-without`).
- Earlier: the lead ruled the file set (five out-of-set edits applied and committed as strata:2199a3b3; local: build plus ctest -R "compat_|placement_root|fuzz_placement_root_replay|group_refound|group_install|manifest_log" 44/44 pass). The lead ruled the file set (five out-of-set edits applied and committed as strata:2199a3b3; local: build plus ctest -R "compat_|placement_root|fuzz_placement_root_replay|group_refound|group_install|manifest_log" 44/44 pass).

## Evidence

Head strata:898efbf2, pushed; CI run 49822238682. Gate per D215 (RelWithDebInfo -O2 -g, --no-tests=error). Plain jobs in the quest slot; mutants at local commits refs/mutants/compat-strata/* (never pushed) in slot compat-mutant, `--fails-without`. The four earlier A1 mutants (053852, 053855, 053858, 053901) ran at strata:d29b7015 and are not rerun.

| Criterion | Evidence |
|---|---|
| A1 | plain 261216-063659-d35e93 (compat_t1, compat_t2-*, compat_group_state_install/recovery/refound/stage); mutants fallback-newer-as-damage 261216-053852-610d05, block-version-unchecked 261216-053855-6fe45a, late-state-decode 261216-053858-1f1e59, late-state-decode-recovery 261216-053901-fbf3f9 (d29b7015); F3 refound-base-decode-only 261216-063702-40a12f; N1 stage-refusal-unnamed 261216-063705-76f57d |
| A2 | plain 261216-063856-6d70be (rerun, group.hh changed); mutant unsupported-as-noop 261216-053846-ff0616 |
| A3 | plain 261216-063856-e08f9b (rerun); mutant newer-log-read 261216-053849-c062b7 |
| A4 | gate build-test 261216-063711-ef986f (full suite) |

F3 confirming job: 261216-063659-d35e93 (compat_group_state_refound); its mutant 261216-063702-40a12f.

## Result

<pending>

## Rulings I made

- R11 (F2) Recovery's restored image is decoded whole right after `driver.recover` returns, not inside its callback. Inside, a failing decode failed the open before consensus recovered the group, so the teardown no longer closed the row in the open's mode: group_close_mode_modes (landed by strata-close-join-now) failed 3 checks at b2ecabaf and passed at the late-decode mutant (local). After recover, still before adopt changes a byte; every strata recovery failure keeps one teardown.
- R12 (F2) The re-found base goes through decode_whole before `create_from_capture`; no dedicated test (the helper is the one the install and recovery tests kill mutants on).
- R13 (F2) validate's unsupported refusal fences in Core too (`fence`, application_failed) before validation_failed: a learner that cannot read the leader's state can never progress; a bundle version this build cannot read takes the same path (formerly silently retried, N1's class).
- R15 (N1) The refusal is recorded, not fenced (lead's D203 ruling): `stage_refusal()` holds the last unsupported's text; consensus is answered validation_failed as for any stage failure. The test forges the newer log in the fetch answer (block 0's magic digit and header CRC, the pin's CRC for it).
- R14 Mutant commits are made by .scratch/compat-strata/make_mutants.py from test/compat/mutants.py (refs/mutants/compat-strata/*, local, never pushed).

- R9 (N3) The window check is `min_read <= write <= max_read`, not only `min_read <= max_read`: D2 puts `write` at most `max_read`, and D1 never writes below release 1's version. The runtime `segments` window in `check_readable` takes this binary's own readable_by and gets no assert.
- R10 (F1) The F1 case lives in `compat_test t2-log` beside the plain-open newer-log case; no new ctest name.

- R1 `tests/compat/**` in the file set is strata's `test/compat/**` (strata has no `tests/`).
- R2 One mechanism: `version_window` and `strata::unsupported` live in core `files.hh` (no new header outside the set); format.hh includes it. Bundle, pin and marker throw the base `unsupported`; existing named types (`unsupported_index`, `unsupported_segment`) and the new `unsupported_record` derive from it.
- R3 Bundle and pin versions are bytes 6-7 read big-endian (`\0\2` = 2), so no byte changes; the marker's is its existing LE u32 at 4.
- R4 Closed within a version (a new value means a new version, so unknown = corrupt): manifest-log record kinds, placement roles, node states, leave kinds, the expectation flag. Additive (unknown = unsupported): record and command formats, write kinds, key families (D G L N P S V).
- R5 STRLOG envelope frozen = each 512-byte block's 58-byte fixed header with count 0xffff plus its CRC-32C at 58-61; a block of another version whose header verifies under its own magic is refused before journal's scan (strata-side, no journal change).
- R6 A version below min_read is unsupported too (bundle version 1 with window 2..2), per D1's "outside min_read..max_read".
- R7 W1 at HEAD: every window has max_read == write, so index_open.hh's `lr.version != files::version` equals `append_at`; I left it (out of set) and documented that the release raising max_read moves it to `append_at`. W2 at HEAD: a newer record cannot be decoded, so a writer never rewrites it lower; tested via a format-3 namespace record and `replace_attributes`.
- R8 F8 test limits: one build cannot hold a decoder that reads format 2, so "a restart with a decoder that knows format 2 applies it" is shown as: the entry stays unapplied and fences again after a restart (fence_local keeps it); T4 at release 2 runs the mixed pair. A mixed group cannot diverge because the old replica fences, never applies.
