# merges-settle-at-stop: journal

State: waiting on jobs 261225-031102-9e093d 261225-031105-9d877e 261225-031107-ae8407 261225-031110-1fc35a 261225-031112-86f456 261225-031125-fc0a03 261225-031127-666e7f (ready for review at b0d2321f3dc5347ebfedc64b4fe65547766ede58)
Quest: .campaign/xapiand/quests/merges-settle-at-stop.md (the lead's; never edit it)

Keep this current and commit it with the work, so a fresh contributor can continue. `campaign
status` reads State and the first step under Next. State is one of: working, waiting on jobs <ids>,
ready for review, fixing <findings>, blocked on <who>: <what>.

## Doing

- Round 2 (lead's ruling, quest Decisions 2026-12-25, option 1) at strata:b0d2321f: the old-rule
  assertions moved to the open (index_test, defer_io_test) and the three docs state the new rule.
  Round 1 jobs all passed at strata:2190d29e (suite job 025425 ok, three mutants failed as meant,
  TSan ok). Mutants rebuilt as single commits on b0d2321f and pushed:
  mutant/merges-settle-at-stop/shutdown-settles-r2 (strata:ed44f2e8), close-removes-output-r2
  (strata:8095144e), open-reclaims-r2 (strata:4aff7888).

## Next

1. When the round 2 jobs end, paste `campaign brief`'s table into Evidence; the correctness review
   is the lead's to launch.

## Blocked on

Nothing.

## What moved (round 2)

- index_test sync-at-first-commit A2: states 2-3 pay the D4 sync (2 faultfs syncs) in the open; the
  reclaims after it none. States 0-1 still zero.
- index_test D4 power-cut sweep: the cut runs across the open (which removes the segment), not
  reclaim(); every reopen reads, and a cut point that removes it is still reached.
- index_test F4: the sync fault is armed before the open; the open is fenced and removes nothing.
  The failed sync drops the unsynced head that dropped Qb, so the next open reads Qa and Qb and its
  head names every file: the gate is what kept seg-2.
- index_test pinned-log EIO/EMFILE: armed at the pinned log's 4th open (the open's size, replay and
  log handle come first), met by the open's round; the open succeeds, blocked == pinned, a later
  commit reclaims.
- index_test failed truncate/unlink: the open's removal fails first (stays queued), then the merge's
  drain fails it again (re-armed after the open), as before.
- defer_io_test retention_read_owed: the media fault covers two reads: the open's round (blocked,
  open whole) and the first commit's; the deferred check-in then retries as before.
- New: an open whose head names the whole directory issues no sync, leaves the listing unchanged and
  opens the head's log as often with two retained predecessors as with none. Local probe: with the
  open's guard removed (always retain), only this check fails (index_test.cc:763); restored.

## Evidence

| Criterion | Evidence |
|---|---|
| A1 | 261225-031105-9d877e (all cases); fails-without 261225-031107-ae8407 (mutant shutdown-settles-r2, shutdown_publishes), 261225-031110-1fc35a (mutant close-removes-output-r2, close_removes_output) |
| A2 | 261225-031105-9d877e (open_reclaims, named_files_survive); fails-without 261225-031112-86f456 (mutant open-reclaims-r2, open_reclaims) |
| A3 | 261225-031105-9d877e (shutdown_cancels_running, shutdown_threaded) |
| A4 | 261225-031105-9d877e (shutdown_crash, open_crash); TSan 261225-031125-fc0a03 (merges_settle, background_merge, catalog_teardown, defer_io), 261225-031127-666e7f (index_test) |
| suite | 261225-031102-9e093d (`campaign verify`, incl. index and defer_io with the moved assertions) |
| A5 | docs/mechanisms/merges-settle-at-stop.md (strata:b0d2321f) |

Round 1 at strata:2190d29e, all passed: 261225-025425-efc1b8, mutants 261225-025427-be861f,
261225-025430-3478eb, 261225-025433-8c59f0, TSan 261225-025435-cb17ff.

Local, not evidence (strata:b0d2321f, quiet light): index_test, defer_io_test, merges_settle_test
pass.

## Result

<When the round's jobs pass.>

## Rulings I made

- A failed D4 gate at the open fences the open (it throws index_fenced, removes nothing), as every
  `durable()` failure fences; the next open pays the gate again. A handle that opened fenced would
  only serve reads of a head whose durability the failed sync left unknown.

- Shutdown close: `check_in()` before the chore scope (as run_demote), then the uncommitted commit,
  then `commit_merge_output` (a no-op when that commit synced the output). catalog_transitions.hh:492, 519.
- A finished, unpublished merge at close(): its output is removed in `end_merges()`
  (index_merge.hh:415-426), the path close() and the destructor share, after the group's cancel
  settles every job, as a cancelled merge removes its own partial file (index_merge.hh:228-232). Not
  through abandon_merges()'s reclaim queue: no generation names that file, and the queue's
  `order_reclaim()` would add an ordering point to the stop for nothing. abandon_merges() is
  unchanged for a live index (install).
- Open: reuses `retain()` and `reclaim_files()` (index_open.hh:400-410), so D4 holds through the same
  gate (`sync_inherited`) as every round; a check skips both when every file on record is the head's
  (no predecessor log read, no sync). The whole queue is reclaimed (no `reclaim_slice` pacing), so a
  read-only process ends with none. A blocked round stays owed (`retain_owed_`).
- The tests live in the new test/merges_settle_test.cc (CMakeLists.txt: target merges_settle).
