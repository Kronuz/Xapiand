# strata-leave-rows: journal

State: ready for review
Quest: .campaign/xapiand/quests/strata-leave-rows.md (the lead's; never edit it)

Keep this current and commit it with the work, so a fresh contributor can continue. `campaign
status` reads State and the first step under Next. State is one of: working, waiting on jobs <ids>,
ready for review, fixing <findings>, blocked on <who>: <what>.

## Doing

T2a (A2, A3, A6) built at strata:5429984e, docs at strata:1b78b0e2: records.hh's V rows,
root.hh's delete_namespace (memberships, split with cursor), ack_leave, retire_leaves,
note_removal, remove_node's refusal, create_namespace's path limit, the bounded view scan and
the range read `leaves`; tests in test/placement/leave_rows_test.cc, 13 mutants in
root_mutants.py, the cost bench leave_rows_bench.cc. Evidence jobs submitted (see Evidence).

## Next

1. When the strict bench job 261207-020828-ddb27e runs, replace the smoke times in
   docs/mechanisms/leave-rows.md ("Cost") with its medians (docs-only commit).
2. T2b (Q2's group side) when strata-close-mode lands and the lead adds group.hh, bundle.hh and
   test/group to the set.

## Blocked on

Nothing. Xapiand migrates its callers at its pin bump: create_namespace takes a command_bound,
delete_namespace takes the drop memberships, the bound and a cursor (membership_root.cc:560, 572).

## Evidence

| Criterion | Evidence |
|---|---|
| A1 | D191 (Xapiand PLAN.md, Xapiand:c4b3ff040): docs/design/leave-rows.md accepted |
| A2 | pending: see below |
| A3 | pending: see below |
| A4 | T2b |
| A5 | the lead's, at the landed head |
| A6 | docs/mechanisms/leave-rows.md at strata:1b78b0e2; times from job 261207-020828-ddb27e pending |

## Result

The placement side of strata:leave-rows (D191). Measured (smoke, development Mac, faultfs): a row
is a 17-byte key and a 20-byte value at a 16-byte path, 12.9 bytes on disk committed; an ack is a
23-byte command (prepare 0.30 us, apply 0.59 us); a 1 MiB command holds about 24,900 delete rows
or 49,900 retire erases; the range read costs 0.21 us per row. The strict job's medians replace
these.

## Rulings I made

- D2: rows for every role (witnesses too: they hold the group's journal); a node with two
  incarnations gets one row at the higher; members whose node record is absent or retired get
  none (keeps I1: every row's node has a non-retired record).
- D3: one bound, the root's command_bytes, passed as max_bytes; a delete that does not fit writes
  rows first in leading commands with a caller cursor, the record's erase last.
- D4: acks match the incarnation, not the strata version (an erased key re-put restarts at 1).
- D5: remove_node refuses while the node has rows.
- D7: Q2 by tracking the applied membership in the group and carrying it in the bundle (v2), not
  a Driver accessor (compaction answers the base membership for older indexes).
- D191 path limit: `max_leave_path(command_bytes)` = bound less 64 (the widest fixed bytes of a
  one-row command), checked by create_namespace, which now takes a `command_bound`.
- A delete's `at_drop` may give a group an empty membership (explicit "no member to tell"); the
  existing test callers pass empties (root_world.hh `no_members`).
- retire_leaves requires the node's record absent or retired (an active one is `invalid`).
- The range read's byte bound stops after the row that reaches it (at least one row a page).
- The view's scan reads n + (overlay keys in range) index records, so pending erases never hide
  the next live rows (mutant bounded-scan-overlay).
- Session: run as a subagent of the lead, not a titled session of its own.
