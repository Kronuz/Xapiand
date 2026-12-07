# strata-leave-rows: journal

State: ready for design check
Quest: .campaign/xapiand/quests/strata-leave-rows.md (the lead's; never edit it)

Keep this current and commit it with the work, so a fresh contributor can continue. `campaign
status` reads State and the first step under Next. State is one of: working, waiting on jobs <ids>,
ready for review, fixing <findings>, blocked on <who>: <what>.

## Doing

T1 done: strata docs/design/leave-rows.md at strata:c70070ad (pushed). Waiting for the lead's
design check (lens `design`) and rulings on Q1-Q5 before T2.

## Next

1. After the check: T2 steps 1-4 of the note's "First buildable steps" (records.hh codec, the
   commands, delete's split with the model, the range read); step 5 (Q2 in group.hh/bundle.hh)
   once Q1 places it.

## Blocked on

Lead: the design check, and Q1-Q5 in docs/design/leave-rows.md ("Open questions"):
- Q1 where Q2's code goes (group.hh, bundle.hh, test/group are outside the file set); rec: add
  them to this quest after strata-refound-build and strata-close-mode land.
- Q2 contract signatures: ack_leave(node, group, incarnation), delete_namespace with
  memberships, max_bytes and a cursor, retire_leaves(node, max_bytes), note_removal; rec: accept.
- Q3 `removed` rows' writer now (note_removal) or at step 5; rec: now.
- Q4 a path's bound (a row above command_bytes makes a namespace undeletable); rec: max_path 4096.
- Q5 docs/mechanisms/placement-root.md into the file set; rec: yes.

## Evidence

| Criterion | Evidence |
|---|---|
| A1 | docs/design/leave-rows.md at strata:c70070ad; awaiting the lead's check |
| A2-A6 | <no evidence yet: T2> |

## Result

Design only: strata docs/design/leave-rows.md (D1-D8, two lifecycle tables, crash points, costs,
files, checks, Q1-Q5). No code.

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
- Session: run as a subagent of the lead, not a titled session of its own.
