# strata-index-attributes: journal

State: ready for review
Quest: .campaign/xapiand/quests/strata-index-attributes.md (the lead's; never edit it)

Keep this current and commit it with the work, so a fresh contributor can continue. `campaign
status` reads State and the first step under Next. State is one of: working, waiting on jobs <ids>,
ready for review, fixing <findings>, blocked on <who>: <what>.

## Doing

Fix round at strata:85c64fba (review F1, F3, F4, F5), pushed. The evidence chain is queued behind
an exclusive A5 series; nothing else to build.

## Next

1. Lead: when the chain passes, the correctness reviewer confirms F1, F3, F4 and F5.

## Blocked on

Nothing.

## Evidence

| Criterion | Evidence |
|---|---|
| A1 | 261208-050834-fd7eb4 (at strata:85c64fba; builds everything first: root_records_test, corpus replay with the format-2 seed); gate build-test 261208-050901-2e6b81 |
| A2 | 261208-044219-a89263 (at strata:ec3e5584; records.hh and root_records_test.cc unchanged since: root_records_test under ASan+UBSan, every truncation of a 51-byte record with attributes refused, every byte xor 1..255 refused or decoding to its own bytes) |
| A3 | 261208-050834-fd7eb4 (root_group_test `0`: the one-version race with refusals naming the stamp, aba, the repair interleaving, the ceiling, create with and without attributes); mutants after it: version condition dropped 261208-050851-c62082, incarnation condition dropped 261208-050853-3f9dfe (both `--fails-without`); gate 261208-050901-2e6b81 |
| A4 | `docs/mechanisms/root-records.md` (strata:85c64fba) |

Examined: 261208-044232-d9b526 (mutant at ec3e5584: killed, exit 1, but its line changed at
85c64fba, so it is superseded by c62082), 261208-044447-346e21 and 261208-044456-62e1eb (at
e39d4223, cancelled: superseded), 261208-045345-61d239 (iteration at 85c64fba, cancelled for the
chain behind the exclusive hold), 261208-050836-797aaa and 261208-050838-88d0e5 (mutants
submitted with a malformed --after, skipped, resubmitted as c62082 and 3f9dfe), 261208-044215-2835ef (A1 at ec3e5584, passed), 261208-044223-82c13f (A3 at ec3e5584,
passed), 261208-044243-b98b5b (gate at ec3e5584, cancelled: superseded by e39d4223),
261208-043806-9fa792 (iteration: build, records, group `0`, corpus replay; passed:
"51 truncations refused, 13005 flips: 3840 refused, 9165 decoded to their own bytes").

## Result

strata:ec3e5584: `namespace_record::attributes` (format 2 when present, never empty; format 1
otherwise, so old records read with empty attributes), `replace_attributes` (compare-and-set on
the version the caller read, refused naming the current version), `replace_namespace` keeping the
attributes; strata:e39d4223: `create_namespace` takes optional attributes (R5, lead ruling);
strata:85c64fba: replaces conditioned on a `namespace_stamp` (group, version), every command
capped at prepare, the format-2 corpus seed. How it works: strata `docs/mechanisms/root-records.md`. Open: nothing.

## Rulings I made

- R1 Encoding: a namespace record with attributes is format 2, attributes never empty; without
  them it stays format 1 (the pre-change bytes). One encoding per record (root_fuzz.cc's round
  trip holds), every strict prefix of a format-2 record refused, old records read with empty
  attributes. Rejected: an optional trailing field in format 1 (truncating the whole field would
  decode as a valid other record) and always-format-2 (old records would re-encode to other bytes).
- R2 No size cap: `reader::bytes()` bounds the length by the bytes left; the record is bounded by
  strata's stored-record cap (`format::max_stored_record`, 64 MiB). The codec needs none.
- R3 `replace_attributes(view, path, read_version, attributes)`: refused at prepare
  (`version_conflict`, current version, 0 when absent) unless the view's record is at
  `read_version`; the put expects that version. `leader_chose = false`: the condition is the
  caller's, so an apply-time conflict is answered to the caller, not re-prepared.
- R4 `replace_namespace` keeps the current record's attributes whatever it is given (signature
  now takes the record by value): repair never overwrites the application's bytes; the
  conditional replace is the one way to change them. Tested in root_group_test's attributes case.
- R5 (lead ruling, 2026-12-08, replaces mine): `create_namespace(..., placed, attributes = {})`
  writes them in the creating commit; last argument so no existing caller changes. A create
  without them stores format 1 byte for byte; with them, format 2 at version 1. Tested in
  root_group_test's attributes case.
- R6 The A3 mutant is applied by the job command itself (test/placement/root_mutants.py is outside
  this quest's file set): `if (!cur || cur->version != read_version)` becomes `if (!cur)`.

## Review findings (correctness, Xapiand:946d6935f)

- F1 (blocking, fixed at strata:85c64fba): `replace_attributes(view, path, namespace_stamp read,
  attributes, namespace_stamp* current)`. The stamp is {first shard's group id, version}; group ids
  are never reused and repair never changes a shard's group. Refused at prepare on either mismatch,
  naming the current version in the verdict and the current stamp through `current`.
  `versioned<namespace_record>::stamp()` returns it with every read. Class: every (path, version)
  condition across a delete and a create. `replace_attributes` is the only caller-conditioned
  namespace write; `replace_namespace`, `delete_namespace` and `record_shard` are leader-chosen
  from the same view and re-prepared on conflict, so no caller version crosses an incarnation.
  Tests: root_group_test "aba" (version restarts, group differs, replace at the old stamp refused
  naming the new stamp, new attributes kept, replace at the new stamp applies). Mutants: F1
  (`|| now.group != read.group` dropped) and the version condition (`now.version != read.version
  ||` dropped), both `--fails-without`.
- F2 (nit, left as ruled by the lead): a prepare-time refusal names a version from the leader's
  view, pending commands included, so it can name a version not yet readable. The doc's loop says
  retry at the named stamp or read again.
- F3 (fixed): root_group_test forces the interleaving. A repair is prepared, a replace applies,
  then the stale repair goes through the writer: it conflicts, is prepared again (2 calls, 2
  placements) and the record holds rf 3 and the replace's attributes.
- F4 (fixed): `test/placement/root_corpus/namespace-attributes`, a format-2 seed. This is outside
  the quest's file set; the lead directed it.
- F5 (fixed): `detail::proposal` refuses every root command past `strata::command::max_bytes` with
  `invalid` at prepare. Out-parameters (`placed`, `assigned`) now hear nothing from a refused
  command (same class: an out-parameter set before a refusal). Test: 64 MiB attributes refused by
  both replace and create, `placed` left empty.

