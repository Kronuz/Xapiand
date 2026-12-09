# strata-leave-rows: journal

State: waiting on jobs 13 mutants (Evidence), 261208-203831-d12f31 (A5 suite)
Quest: .campaign/xapiand/quests/strata-leave-rows.md (the lead's; never edit it)

Keep this current and commit it with the work, so a fresh contributor can continue. `campaign
status` reads State and the first step under Next. State is one of: working, waiting on jobs <ids>,
ready for review, fixing <findings>, blocked on <who>: <what>.

## Doing

T2a merged with strata main 3d4700ae (strata:df796711; journal pin 804b671): root.hh's
create_namespace keeps the bound and the path limit and takes main's attributes last;
replace_attributes beside delete_namespace; main's attribute tests in root_group_test.cc pass the
bound and no_members. Cost table from the strict job's medians (strata:6b129f24). Round at
strata:6b129f24: A2, A3 tests and mutants, A5 suite.

## Next

1. When the round's jobs pass, the lead reviews T2a; A4 waits on the file set (Blocked on).
2. T2b (Q2's group side) once the lead adds group.hh, bundle.hh, test/group and
   docs/mechanisms/replication-group.md to the set.

## Blocked on

- Lead: A4 (T2b). A4 is a job criterion, but its code (the applied-membership tracker in
  group.hh, bundle v2 in bundle.hh, A4's test in test/group) is outside this quest's file set.
  strata-close-mode (7c6f95e2) and strata-refound-build (3d4700ae) have landed, so the quest's
  ruling ("the lead adds those files to the set then") applies. Options: (a) add
  include/strata/group/group.hh, include/strata/group/bundle.hh, test/group/** and
  docs/mechanisms/replication-group.md to the set and resume T2b here (one strata pin, as the
  quest intends); (b) land T2a with A4 moved to a follow-up quest (two pins: Xapiand's T4 rf-3
  half waits on the second). Recommendation: (a).

Xapiand migrates its callers at its pin bump: create_namespace takes a command_bound (before
settings_version; attributes stay last), delete_namespace takes the drop memberships, the bound
and a cursor (membership_root.cc:560, 572).

## Evidence

At the merged head strata:6b129f24 (round 2; round 1 at strata:1b78b0e2 all passed, ids in git
history of this file).

| Criterion | Evidence |
|---|---|
| A1 | D191 (Xapiand PLAN.md, Xapiand:c4b3ff040): docs/design/leave-rows.md accepted |
| A2 | tests 261208-203716-a1ce3d (passed); fails-without: skip-learners 261208-203730-7cb0eb, retire-past-bound 261208-203735-5fecf2, delete-past-bound 261208-203739-d8280d, split-ignores-cursor 261208-203743-7e7726, last-incarnation 261208-203748-25ef5b, retired-gets-row 261208-203752-1a8168, ack-any-incarnation 261208-203756-1b2e70, remove-with-rows 261208-203801-5517fd, removal-over-dropped 261208-203806-0429b1, create-long-path 261208-203811-29f850, bounded-scan-overlay 261208-203815-27aad1, leave-incarnation-zero 261208-203820-4e5118 (all pending) |
| A3 | tests 261208-203716-a1ce3d (passed); fails-without page-inclusive 261208-203824-c496a8 (pending) |
| A4 | blocked: T2b's files are outside the set (Blocked on) |
| A5 | suite 261208-203831-d12f31 (pending); [ci] the push of strata:6b129f24 |
| A6 | docs/mechanisms/leave-rows.md at strata:6b129f24, costs from strict job 261207-020828-ddb27e |

CI at strata:1b78b0e2 (run 47798441160): only linux-x86_64-gcc failed, one test,
group_catalog_attach ("five groups opened while the first wrote: 5, 0 writes"). Not this branch:
the branch changes no group code or test (its diff is placement, test/placement and docs). The
test races its writer thread against five pins and needs at least one write committed before
they open, so a fast open or a slow first commit on a loaded runner fails it. Probe at strata
main 3d4700ae, 261208-203837-c9addf: 0 failures in 4 x 300 parallel runs on the Mac, so it is
not reproduced here; the attribution rests on the diff (no group code) and the race's shape, not
on a failing run at main. The test is test/group/group_catalog_test.cc, outside this
set: the lead's (hunt).

## Result

The placement side of strata:leave-rows (D191), in docs/mechanisms/leave-rows.md. Measured
(strict job 261207-020828-ddb27e, development Mac, faultfs, medians): a row is a 17-byte key and a
20-byte value at a 16-byte path, 13.0 bytes on disk committed; an ack is a 23-byte command
(prepare 0.40 us, apply 0.74 us); a delete applies 1.01 us per row (21,000 rows, 21.2 ms), a
retire 1.23 us per erase (49,932 in a 1 MiB command); the range read costs 0.17 us per row.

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
- Merge (strata:df796711): create_namespace's parameters are (path, shards, rf, bound,
  settings_version, placed, attributes): the bound is required, so it comes before main's
  defaulted ones.
- Session: run as a subagent of the lead, not a titled session of its own.
