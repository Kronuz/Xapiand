# compat-strata: journal

State: ready for review (strata:bfcfabe7; evidence jobs queued, ids in Evidence)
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

1. Wait on the Evidence jobs (`campaign wait <ids>`); on a red one, read its log and fix by the mutant's name. Then the durability review.

## Blocked on

None. The lead ruled the file set (five out-of-set edits applied and committed as strata:2199a3b3; local: build plus ctest -R "compat_|placement_root|fuzz_placement_root_replay|group_refound|group_install|manifest_log" 44/44 pass).

## Evidence

Pushed at strata:bfcfabe7 (core_includes fix: format.hh includes strata/core/files.hh; local core_includes + compat 11/11); CI run 49726191318. Round-1 jobs were cancelled by the lead. Jobs (quest slot compat-build; plain tests rebuild their targets first, so a mutant's leftover binary never runs):

| Criterion | Evidence |
|---|---|
| A1 | plain 261215-212447-77503e (compat_t1, compat_t2-*); mutant block-version-unchecked 261215-212449-1a060f (--fails-without); gate build-test 261215-212452-cc8c2f |
| A2 | plain 261215-212437-3c43d5 (compat_root_fence_*); mutant unsupported-as-noop 261215-212440-65b530 (--fails-without) |
| A3 | plain 261215-212442-cbf17d (compat_writers); mutant newer-log-read 261215-212445-661350 (--fails-without) |
| A4 | gate build-test 261215-212452-cc8c2f (full suite); build 261215-212435-d068e6 |

Local before queuing: 44/44 of ctest -R "compat_|placement_root|fuzz_placement_root_replay|group_refound|group_install|manifest_log". Mutants killed locally earlier (round 1).

## Result

<pending>

## Rulings I made

- R1 `tests/compat/**` in the file set is strata's `test/compat/**` (strata has no `tests/`).
- R2 One mechanism: `version_window` and `strata::unsupported` live in core `files.hh` (no new header outside the set); format.hh includes it. Bundle, pin and marker throw the base `unsupported`; existing named types (`unsupported_index`, `unsupported_segment`) and the new `unsupported_record` derive from it.
- R3 Bundle and pin versions are bytes 6-7 read big-endian (`\0\2` = 2), so no byte changes; the marker's is its existing LE u32 at 4.
- R4 Closed within a version (a new value means a new version, so unknown = corrupt): manifest-log record kinds, placement roles, node states, leave kinds, the expectation flag. Additive (unknown = unsupported): record and command formats, write kinds, key families (D G L N P S V).
- R5 STRLOG envelope frozen = each 512-byte block's 58-byte fixed header with count 0xffff plus its CRC-32C at 58-61; a block of another version whose header verifies under its own magic is refused before journal's scan (strata-side, no journal change).
- R6 A version below min_read is unsupported too (bundle version 1 with window 2..2), per D1's "outside min_read..max_read".
- R7 W1 at HEAD: every window has max_read == write, so index_open.hh's `lr.version != files::version` equals `append_at`; I left it (out of set) and documented that the release raising max_read moves it to `append_at`. W2 at HEAD: a newer record cannot be decoded, so a writer never rewrites it lower; tested via a format-3 namespace record and `replace_attributes`.
- R8 F8 test limits: one build cannot hold a decoder that reads format 2, so "a restart with a decoder that knows format 2 applies it" is shown as: the entry stays unapplied and fences again after a restart (fence_local keeps it); T4 at release 2 runs the mixed pair. A mixed group cannot diverge because the old replica fences, never applies.
