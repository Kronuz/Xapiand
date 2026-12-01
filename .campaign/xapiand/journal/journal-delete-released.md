# journal-delete-released: journal

State: ready for review: fix round 1 (jobs pending: 261201-044025-caf981 261201-044028-f3401d 261201-044031-7858c1 261201-044034-ea3325 261201-044038-8d1de3 261201-044042-1af7fa 261201-044046-56fb3b 261201-044049-fd5ba6 261201-044052-87f9d0 261201-044055-20f15e 261201-044059-5d1236; CI on journal:cf2bebb)
Quest: .campaign/xapiand/quests/journal-delete-released.md (the lead's; never edit it)

Code: journal worktree /Users/kronuz/code/Kronuz/journal-wt/xapiand/journal-delete-released,
branch quest/xapiand/journal-delete-released.

## Doing

Fix round 1 done at journal:cf2bebb (pushed; main merged at journal:06df57e). Design first:
lifecycle rows at journal:ecb118a. Local run: every case 0 failures; the D1, D2, N1 and N2
mutants each fail their case locally.

## Next

1. Read the round-1 jobs (Evidence); the lead runs the review.

## Blocked on

Nothing.

## Evidence

| Criterion | Evidence |
|---|---|
| A1 | caf981 (reopen_empty; stays_deleted closed + released); suite 5d1236; fails-without 20f15e (r1-not-forgotten, journal:4150279) |
| A2 | f3401d (crash, crash_finish: closed + released x3); suite 5d1236 |
| A3 | 7858c1 (refused: EWOULDBLOCK held/staged/in flight, EIO in doubt and failed driver; loop_thread); suite 5d1236 |
| A4 | caf981 (reopen_empty passes at the head); fails-without fd5ba6 (r1-floor-at-base, journal:9daecf6), 87f9d0 (r1-released-skipped, journal:3c796af) |
| A5 | docs/mechanisms/host-delete.md: "Lifecycle" (with the failed-driver and in-doubt rows), steps (step-2 failure leaves the group in doubt), tests |

Review findings, fix round 1 (review: reviews/journal-delete-released-durability.md at journal:fc791ab):
- D1=ea3325 (fails-without at r1-no-doubt, journal:7042ca6, on `refused`); passing test 7858c1.
  Class: a failed table commit that leaves memory behind the namespace. Transitions: close
  (close_into_table, already in doubt), delete of a closed group and of a released group (both
  now in doubt; `failed_commit(false/true)` checks each), park (close_into_table, in doubt).
- D2=8d1de3 (fails-without at r1-failed-driver, journal:b662fea, on `refused`); passing test
  7858c1 (`failed_turn`, with the no-delete control in the same test: the reopened host keeps
  the group). Class: a floor or decision read from a failed driver's sequence(). Transitions:
  delete (now EIO); close_group takes its floor from its caller's checkpoint, which the failed
  driver could not acknowledge; park runs no turn on a failed driver (log idle only).
- N1=1af7fa (fails-without at r1-staged-logic, journal:0a4a1dd, on `refused`).
- N2=56fb3b (fails-without at r1-floor-at-base on `stays_deleted`, its released kind); passing caf981.
Round-0 jobs (fc791ab): ea7719, 6a6645, 15b47c, 8277b9, 089ad6, db32e1, 5df9bb, superseded by the above.

## Result

`Host::delete_group` (include/journal/host.h) deletes a closed or a released group through one
path: the deleted entry's floor is `max(base, bound, TurnDriver::sequence)`, the log forgets the
group after the first commit, artifacts then go, and a deleted entry publishes an empty range.
Refusals: held (open or closed) EWOULDBLOCK; staged/in flight, in doubt, lost, deleted, unknown
logic_error. How it works and the crash table: docs/mechanisms/host-delete.md ("Lifecycle").
Tests: test/host_delete_test.cc, released variants inside the existing CTest cases. CHANGELOG.md
2026-12-01. No performance effect claimed: the delete adds no disk step (same two commits).
Leaves open: whatever the durability review finds.

## Rulings I made

- R1 Lifecycle table written into host-delete.md first (journal:4b1c48e) and built on without a
  design-lens stop: the lead's prompt ordered "write it first, then build"; the reviewer's
  durability lens checks it.
- R2 A held group is refused with EWOULDBLOCK whether open or closed (before: an open held group
  got logic_error because it was not closed). Staged or in flight: EWOULDBLOCK too, by the lead's
  N1 ruling (A3 as updated at Xapiand:94ba4a5c2).
- R3 The floor is `F = max(entry.base, entry.bound, TurnDriver::sequence(group))` for both kinds:
  for a closed group it is its base (the log forgot it at the close, sequence 0), for a released
  one its last durable record. One code path; the log forgets the group after the first commit
  for both (a no-op for a closed one).
- R4 Any open entry no Store holds, not lost, counts as released, whatever its status (a
  created-never-written entry, status none, is deleted too); an id with no entry, a deleted or a
  lost one is refused with logic_error.
- R7 A group in doubt (a failed close, or a failed first delete commit) is refused with EIO, not
  logic_error: it is transient until the host reopens, as hold() says for it, and D1 makes the
  delete produce it. The failed-driver EIO (D2) applies to closed groups too: one rule, "the host
  reopens first".
- R5 A deleted entry publishes an empty range `[high, high)` to its views, so a view of a
  released group taken before the delete lists nothing from the first commit on (the doc's
  existing claim, now true while artifacts are still on disk).
- R6 CMakeLists.txt is outside the file set, so the released cases run inside the existing CTest
  entries (reopen_empty, crash, crash_finish, refused, loop_thread) rather than as new ones.
