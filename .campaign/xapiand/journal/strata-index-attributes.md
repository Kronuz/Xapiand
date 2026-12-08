# strata-index-attributes: journal

State: ready for review
Quest: .campaign/xapiand/quests/strata-index-attributes.md (the lead's; never edit it)

Keep this current and commit it with the work, so a fresh contributor can continue. `campaign
status` reads State and the first step under Next. State is one of: working, waiting on jobs <ids>,
ready for review, fixing <findings>, blocked on <who>: <what>.

## Doing

Round 1 code committed at strata:ec3e5584 (records.hh, root.hh, both tests, docs note). Iteration
build/test job 261208-043806-9fa792 (Release; records test, group test `0`, fuzz corpus replay,
repair targets built) running.

## Next

1. When the iteration job passes: State "ready for review", submit A1, A2 (ASan), A3, A3 mutant
   (`--fails-without`), `campaign verify`; record ids; push.

## Blocked on

Nothing.

## Evidence

| Criterion | Evidence |
|---|---|
| A1 | <pending> |
| A2 | <pending> |
| A3 | <pending> |
| A4 | `docs/mechanisms/root-records.md` (strata) |

## Result

<pending>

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
- R5 `create_namespace` takes no attributes: the quest names only the replace. A creator that
  needs them sets them at version 1 with replace_attributes; adding them to create is a
  follow-up for the cluster quest to ask for if a window with empty attributes matters.
- R6 The A3 mutant is applied by the job command itself (test/placement/root_mutants.py is outside
  this quest's file set): `if (!cur || cur->version != read_version)` becomes `if (!cur)`.
