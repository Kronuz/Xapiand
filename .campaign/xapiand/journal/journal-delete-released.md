# journal-delete-released: journal

State: working
Quest: .campaign/xapiand/quests/journal-delete-released.md (the lead's; never edit it)

Code: journal worktree /Users/kronuz/code/Kronuz/journal-wt/xapiand/journal-delete-released,
branch quest/xapiand/journal-delete-released.

## Doing

Building and running test/host_delete_test.cc locally (quiet light) on the implementation.

## Next

1. Local run of every host_delete case; fix what fails.
2. Mutants on refs/scratch/journal-delete-released/{released-floor-at-base,released-skipped};
   `--fails-without --for A4,A1` jobs on reopen_empty.
3. Evidence jobs (A1 reopen_empty, A2 crash + crash_finish, A3 refused), `campaign verify`, push
   for CI (asan-ubsan, tsan).

## Blocked on

Nothing.

## Evidence

| Criterion | Evidence |
|---|---|
| A1 | <no evidence yet> |
| A2 | <no evidence yet> |
| A3 | <no evidence yet> |
| A4 | <no evidence yet> |
| A5 | docs/mechanisms/host-delete.md: "Lifecycle" (states, refusals, floor F, crash table per disk step), steps, threads, tests |

## Result

<pending>

## Rulings I made

- R1 Lifecycle table written into host-delete.md first (journal:4b1c48e) and built on without a
  design-lens stop: the lead's prompt ordered "write it first, then build"; the reviewer's
  durability lens checks it.
- R2 A held group is refused with EWOULDBLOCK whether open or closed (before: an open held group
  got logic_error because it was not closed). Staged or in-flight records give logic_error, as
  close_group does. The quest's A3 maps "staged or in flight" to logic_error and "held" to
  EWOULDBLOCK; an open group is now deletable, so its hold is what refuses it.
- R3 The floor is `F = max(entry.base, entry.bound, TurnDriver::sequence(group))` for both kinds:
  for a closed group it is its base (the log forgot it at the close, sequence 0), for a released
  one its last durable record. One code path; the log forgets the group after the first commit
  for both (a no-op for a closed one).
- R4 Any open entry no Store holds, not in doubt and not lost, counts as released, whatever its
  status (a created-never-written entry, status none, is deleted too); an id with no entry, a
  deleted, lost or in-doubt one is refused with logic_error.
- R5 A deleted entry publishes an empty range `[high, high)` to its views, so a view of a
  released group taken before the delete lists nothing from the first commit on (the doc's
  existing claim, now true while artifacts are still on disk).
- R6 CMakeLists.txt is outside the file set, so the released cases run inside the existing CTest
  entries (reopen_empty, crash, crash_finish, refused, loop_thread) rather than as new ones.
