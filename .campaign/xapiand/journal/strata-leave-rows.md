# strata-leave-rows: journal

State: waiting on jobs 261207-021530-83c3e2 261207-021602-1a0101 261207-020828-ddb27e and 13 mutants (Evidence)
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
| A2 | tests 261207-021530-83c3e2; fails-without (killed mutants): skip-learners 261207-021532-ecd2b1, retire-past-bound 261207-021534-779562, delete-past-bound 261207-021536-a3ebf6, split-ignores-cursor 261207-021539-9a6600, last-incarnation 261207-021541-90edb2, retired-gets-row 261207-021543-c9432c, ack-any-incarnation 261207-021545-e7d900, remove-with-rows 261207-021548-6f2a04, removal-over-dropped 261207-021550-026c03, create-long-path 261207-021552-9ac4c7, bounded-scan-overlay 261207-021555-896a6e, leave-incarnation-zero 261207-021558-8784ae (all pending) |
| A3 | tests 261207-021530-83c3e2; fails-without page-inclusive 261207-021600-f0e21a (pending) |
| A4 | T2b |
| A5 | suite 261207-021602-1a0101 at the branch head (pending); the landed head's is the lead's |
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
