# merges-settle-at-stop: journal

State: waiting on jobs 261225-025425-efc1b8 261225-025427-be861f 261225-025430-3478eb 261225-025433-8c59f0 261225-025435-cb17ff (ready for review at 2190d29ebf6f544e921d778b1b477a13bc026da2; blocked on lead: the open's sync contract)
Quest: .campaign/xapiand/quests/merges-settle-at-stop.md (the lead's; never edit it)

Keep this current and commit it with the work, so a fresh contributor can continue. `campaign
status` reads State and the first step under Next. State is one of: working, waiting on jobs <ids>,
ready for review, fixing <findings>, blocked on <who>: <what>.

## Doing

- Round 1 code at strata:2190d29e (quest/xapiand/merges-settle-at-stop, pushed). Mutants pushed:
  mutant/merges-settle-at-stop/shutdown-settles (strata:cffb6594), close-removes-output
  (strata:710a28e8), open-reclaims (strata:39aefb94), each one commit on 2190d29e. Local TSan run of
  merges_settle_test in .scratch/xapiand/merges-settle-at-stop/build-tsan: eight cases ok, no report.
  Round 1 evidence queued (Evidence).

## Next

1. When the jobs end, paste `campaign brief`'s table; on the lead's ruling (Blocked on), update the
   listed tests and docs and queue `campaign verify merges-settle-at-stop` (held until then: index
   and defer_io fail by design at 2190d29e).

## Blocked on

Lead (contract D60c / manifest-log D6.6): the open's reclaim (A2) changes "an open never syncs" and
"the open runs no retention". The open now syncs (one ordering point, `sync_inherited`) when it finds
a file the head does not name that an earlier generation may name (D4); a directory the head names
whole still issues no sync and reads no log. Six existing assertions outside my file set encode the
old contract and fail at strata:2190d29e (local runs; the suite job is held until the ruling):

- test/index_test.cc:723 and :725 (sync-at-first-commit's states 2 and 3: the open, not reclaim(),
  now pays the D4 sync), :812-827 (the reclaim() power-cut sweep and F4's fence: the open removes
  the dropped segment, so the cut and the fault move to the open), :2361 (the EIO armed on a pinned
  log is consumed by the open's retention), :2536 (the queued file is removed by the open, not left
  for the merge's drain).
- test/defer_io_test.cc:402-422 (the media fault on the pinned log is consumed by the open's round).
- Docs stating the old rule: docs/mechanisms/index-on-the-log.md:67, docs/design/sync-at-first-commit.md
  D1 ("the open's retention round owed"), docs/mechanisms/group-close.md row 19.

Options:
1. (Recommended) Accept: an open with something to remove pays one ordering point (F_BARRIERFSYNC,
   no device flush, on macOS; fsync on Linux), only when the directory holds a file the head does
   not name (after a crash, or a stop with reclaim queued; a sweep close leaves none, close_ready()
   requires an empty queue). Extend the file set to test/index_test.cc, test/defer_io_test.cc and the
   three docs; I move each assertion's cut, fault and sync count from the first reclaim() to the open.
2. Keep D60c strictly: the open removes only files no generation ever named, which needs the log
   reader (files/, not in the set) to report every segment id its replay saw, and still misses a
   file only an older log names. Bigger, and leaves a dropped file to the first commit.
3. Move the sync to the close of a handle that never committed: the same cost, paid at the stop.

## Evidence

| Criterion | Evidence |
|---|---|
| A1 | 261225-025425-efc1b8 (all cases); fails-without 261225-025427-be861f (mutant shutdown-settles, shutdown_publishes), 261225-025430-3478eb (mutant close-removes-output, close_removes_output) |
| A2 | 261225-025425-efc1b8 (open_reclaims, named_files_survive); fails-without 261225-025433-8c59f0 (mutant open-reclaims, open_reclaims) |
| A3 | 261225-025425-efc1b8 (shutdown_cancels_running, shutdown_threaded) |
| A4 | 261225-025425-efc1b8 (shutdown_crash, open_crash); TSan 261225-025435-cb17ff (merges_settle, background_merge, catalog_teardown) |
| A5 | docs/mechanisms/merges-settle-at-stop.md (strata:2190d29e) |

Local, not evidence (strata:2190d29e, i9 macOS, quiet light): merges_settle_test's eight cases ok
(shutdown_crash 15 cut points; open_crash 7 commit cuts, 192 cut opens); each mutant fails its case
with FAIL lines; background_merge, catalog_teardown, catalog_sweep, catalog, catalog_host,
catalog_stress, reclaim, reclaim_bg_crash, reclaim_backlog, lifecycle, retention, warm,
manifest_log, group_refound (23 tests), group_close_mode, group_catalog, group_repair,
group_file_set pass; index and defer_io fail as listed under Blocked on. Probe of the crash test's
power: with both D4 guards removed (retain's sync_inherited and order_reclaim's inherited branch),
open_crash fails 8 times ("the head names seg-4.sx missing", commit cut 5, open cut 6); restored.

## Result

<When the round's jobs pass.>

## Rulings I made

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
