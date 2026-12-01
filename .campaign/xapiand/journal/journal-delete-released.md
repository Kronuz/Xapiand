# journal-delete-released: journal

State: waiting on jobs 261201-040633-ea7719 261201-040635-6a6645 261201-040638-15b47c 261201-040642-8277b9 261201-040646-089ad6 261201-040650-db32e1 261201-040653-5df9bb; CI on journal:fc791ab
Quest: .campaign/xapiand/quests/journal-delete-released.md (the lead's; never edit it)

Code: journal worktree /Users/kronuz/code/Kronuz/journal-wt/xapiand/journal-delete-released,
branch quest/xapiand/journal-delete-released.

## Doing

Round 1 done at journal:fc791ab (pushed). Local run (quiet light, RelWithDebInfo): every
host_delete case passes, 0 failures (reopen_empty 74 checks, crash 1552, crash_finish 9888,
each case under 2 s).

## Next

1. Read the jobs: A1 ea7719, A2 6a6645, A3 15b47c; A4 fails-without 8277b9 (released-floor-at-base,
   journal:c267d74), 089ad6 (released-skipped, journal:bf3848a); A1 fails-without db32e1
   (released-not-forgotten, journal:93f232b); suite 5df9bb. Mutants live at
   refs/scratch/journal-delete-released/<name> in the journal repo, each one commit on fc791ab.
2. CI's linux-asan-ubsan and linux-tsan on the pushed branch.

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
