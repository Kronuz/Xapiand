# compat-strata: journal

State: working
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

## Next

1. Shared mechanism in files.hh: `strata::unsupported` base, `format_window{family,min_read,max_read,write}`, one check and the W1/W2 rules; every unsupported_* derives from it.
2. Apply per format: bundle, pin, marker, placement records + commands (unsupported_record), root transaction/overlay fence, STRLOG block version, manifest-log window.
3. test/compat: N-1 fixtures, current+1 refusal with directory tree hash, F8 group fence test, W1-W3 test; mutants.
4. docs/mechanisms/compatibility.md, PLAN.md window line, peer-transport.md D6 note.

## Blocked on

Lead: the file set. (1) It names `tests/compat/**`; strata's tree is `test/`, so I use `test/compat/**` (ruling R1). (2) Registering test/compat needs one glob line in strata `CMakeLists.txt` (as test/placement/*.cmake), which recovery-tooling and track-d (both blocked) also hold. (3) Behavior the design changes breaks tests outside the set that assert the old answer: `test/placement/root_records_test.cc` (format-byte flip expects corrupt_record), `test/placement/root_fuzz.cc` (catches only corrupt_record). (4) W1 wiring for the manifest log: `include/strata/core/index_open.hh:365` (rollover rule) and `include/strata/core/index_commit.hh:322` (edit encoded at the log's version). Recommend: add CMakeLists.txt (one line), those two tests and those two headers to compat-strata's file set. Until then I commit only in-set files.

## Evidence

| Criterion | Evidence |
|---|---|
| A1 | <no evidence yet> |
| A2 | <no evidence yet> |
| A3 | <no evidence yet> |
| A4 | <no evidence yet> |

## Result

<pending>

## Rulings I made

- R1 `tests/compat/**` in the file set is strata's `test/compat/**` (strata has no `tests/`).
