# strata-leave-rows: strata: pending-leave rows and a drop's membership at its index

Risk: high. The lead writes this quest; contributors read it and never edit it. Its machine state
(status, branch, checks, reviews) is in `state.json`: `campaign status strata-leave-rows`.

## Outcome

strata's placement root holds pending-leave rows, so a node that was down through an index's delete
learns at its next start which groups it must leave, and acknowledges each. One root command deletes a
namespace and writes a leave row for every member of the membership it is given (learners included);
`ack_leave(node, group)` erases one row; `retire` erases a node's rows, bounded per command; a bounded
range read pages a node's rows. A group's drop learns the membership in force at the index where it
applies (Q2), so the rows name exactly the members that held the data. Xapiand's cluster (D7, D8; the
scan's leaves half, T4's rf-3 half, T9) builds on it with one strata pin. The split and the row's shape
are in Xapiand's docs/design/shard-group-host/reconcile.md ("The split", "Lifecycle: a pending leave row").

## Acceptance criteria

- A1 [decision] The design (docs/design/leave-rows.md): the row's key and value bytes, each command's
  preconditions and effects, the range read's paging, how a drop obtains the membership at its index,
  and a lifecycle table per row state with every crash point. Checked by the lead before code (T1): D191.
- A2 The commands do what the lifecycle says: tests read the root's rows as values after delete with a
  given membership (one row per member, learners included), an ack, a retire larger than one command's
  bound, a duplicate ack and an ack of an absent row, and after a restart at each step. A mutant that
  skips learners and one that erases past the bound each fail a test.
- A3 The range read pages exactly: every row once across pages of size 1, 2 and the bound, with rows
  added and acked between pages, and nothing of another node.
- A4 The drop's membership is the one in force at its index: a test changes membership around a drop
  (an add and a remove committed just before and just after it) and reads the membership the drop
  reports; a mutant that reports the current membership fails it.
- A5 The suite passes at the landed head (`campaign verify --for A5`), and [ci] strata's CI is green on
  every platform, sanitizers included.
- A6 [artifact] docs/mechanisms/leave-rows.md: how the rows work, their lifecycle and their cost per
  row and per command.

## Contracts

Provides `strata:leave-rows`: the root record kind (tag `V` + node, 8 B big-endian, + group, 8 B
big-endian; value: format, kind `dropped` or `removed`, member incarnation, path), the commands
`delete_namespace` with a membership, `ack_leave(node, group)` and `retire(node)`, the range read of a
node's rows, and the drop's membership at its index. Formats stay open until release.

## Decisions

- Lead (2026-12-07), on cluster's round 45 (Q2 at Xapiand cluster.md, Q3 ruled 2026-12-06): Q2 and the
  leave rows are one strata quest, one pin. Design first (T1), checked by the lead, then the build.
- Lead: the file set is the placement root. strata-refound-build and strata-close-mode hold
  include/strata/group/group.hh; if Q2 needs a membership accessor there, T1's design names it and the
  lead rules where it goes.

- Lead (2026-12-07), design check of strata:c70070ad (D191): accepted, D1-D8, with no `max_path`
  constant: the longest path is what `command_bytes` leaves after a row's fixed bytes, and namespace
  creation refuses a longer one. T2a builds the placement side and `note_removal` now; T2b (Q2's group
  side: group.hh, bundle.hh, test/group) starts when strata-close-mode lands, past strata-refound-build's
  overlap, and the lead adds those files to the set then. Costs in A6 are measured.

## May land early

None.

## Tasks

- T1 The design and its lifecycle table, A1 (design, strong, high). Stops for the lead's check.
- T2a The rows, the commands, the range read, `note_removal`, the path limit at creation, A2, A3, A6
  (implementation, strong, high; after T1).
- T2b Q2: the membership at the applied index through the bundle, A4 (implementation, strong, high;
  after strata-close-mode lands).

- Lead (2026-12-08): files widened to include/strata/group/group.hh, bundle.hh, test/group/** and docs/mechanisms/replication-group.md, so A4 (T2b) is built here and one strata pin carries both; strata-close-mode and strata-refound-build have landed.
