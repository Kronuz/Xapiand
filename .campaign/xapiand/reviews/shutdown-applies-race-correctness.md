# shutdown-applies-race review: correctness

Commit: 7b7c8241281d
Verdict: CHANGES
Date: 2026-12-25

## Evidence I relied on

None yet. At review time every evidence job was still queued (261225-043530-648430, -043533-b88c4d,
-043535-aba2b1, -043538-fed101, -043548-f790d1, -043551-09720a) and the suite (261225-043557-591404) was
running, so no criterion has a result at this commit. Their commands and the mutant are sound: the mutant
(4a39a6d5dc13) only empties the closers' walk (pool.cc:1984), which is exactly the early close and its catch-up;
the A1 test is in ctest (CMakeLists.txt:1923); both A1 tests run under TSan with asserts on. A job still running
is not a finding. A re-review reads their results.

## What I checked myself

Code reading at 7b7c8241281d against strata 153f0d02 (group.hh:457-514 `close`, catalog_pin.hh:219-315,
catalog_observe.hh:9). No probe jobs: the one open question (F1) needs a test seam the branch does not have, and
it is stated as a gap with its fix's test.

1. Q1, the order. At a leader and at a follower, `close_for_shutdown` (shard.cc:779-785) takes the turn and runs
   `group::close`. That close checkpoints until one covers `committed`, closes the row, releases the pins and
   leaves. Its contract (group.hh:449-452) is "on return the chore is idle and the group touches neither the index
   nor the directory again". A remote leader's frames then find a closed row. The close's teardown also runs when
   a checkpoint throws (the power-cut arms): `Off` (shard.cc:756-764) and strata's `failed` path both reach
   `close_row` and `leave`. For every index the closer reaches, the catalog's close chore cannot meet an apply.
   Acknowledged writes: a placement this close does not checkpoint stays in the log and replays at the next open,
   with nothing new lost. An ack=none placement that is uncommitted at a leader of several copies was never more
   durable than its log at master either.
2. Q2, use after the early close. `group_closed_` is written only under the closer's pin and turn, or by
   `close_payload` with no pin, and read under the turn (`take_turn`, pool.cc:406) or with no pin
   (`commit_blocking`, shard.cc:834). The pin and the turn order it, so the plain bool is sound. I checked the
   paths that reach a closed group:
   - Out-of-turn reads (`caught_up`, shard.cc:1576 and 2074) get `consensus::closed`, which becomes
     not_available (shard_group.cc:1114-1130). They do not hang.
   - A LogFull proposer's `checkpoint_in_turn` (shard_group.cc:1087) gets the turn refused, and its write
     answers an error. Nothing is acknowledged.
   - A RESTORE's slices hold the turn (shard.cc:1646, 1778) and are refused. Their `schedule_autocommit` is
     harmless after Stop 2.
   - `commit_blocking` returning on a closed group loses nothing acknowledged. A merge's unsynced output is
     redone work, not a write.
   A refused turn can make a client see an error for a placed write: over-reporting, never a loss. Each new
   ShardEndpoint is `emplace`d per open (pool.cc:894-897), so `group_closed_` never survives a reopen.
3. Q3, deadlock. The closer's turn wait is bounded: `sync_wait` runs on a `BlockingScheduler`, which is a Host
   with timers (host.h:246-285), so `take_turn`'s DB_TIMEOUT deadline applies. Then `busy` makes the closer move
   on. `close_blocking`'s caller rule (group.hh:510-512: not the loop, not the chore, not a lease holder) holds.
   The closer is a thread of its own, and a turn holder holds no write lease: the group's chore applies. No loop or
   chore awaits a turn or a pin. The lifecycle table's rows match the code: InlineEngine users hold the turn, and
   `group_chores_off` runs under the turn. I found no cycle with the open lock, the chore bit or a loop.
4. Q4, the skipped barrier. `caught_up` is `read_applied` at the commit index. `close`'s loop applies and
   checkpoints through `committed` without a leadership round, so it covers everything the barrier would have
   applied locally. What it does not cover (an uncommitted suffix, a checkpoint refused Busy) stays in the log.
   The ruling is sound.
5. Q5, proof. The A1 C++ test forces the window: B2's apply runs while the close chore holds the chore bit
   (`delayed_writes`, `XAPIAND_CLOSE_COMMIT_HOLD_MS`). The skip-early-close mutant removes exactly the mechanism.
   The quorum arms cannot exercise the race (all applied before the shutdown), as the journal says. They are A2's
   read-back arms only.

## Findings

| ID | Blocking | Kind | Introduced | Finding | Evidence | Fix | Class | Regression |
|---|---|---|---|---|---|---|---|---|
| F1 | yes | gap | this branch | The closers walk one `catalog.snapshot()` (pool.cc:1984), but the catalog accepts pins and opens until `catalog.shutdown()` sets `shutting_` (strata catalog_pin.hh:219), which each closer starts only after its whole walk (pool.cc:2005-2012). An index whose slot is created after the snapshot is never closed early. Its group opens and applies, and its `run_close(shutdown)` meets the applies in the chore scope, which is the race A1 says never happens. Paths open during the walk: a wake that passed the waker check before `finish()` (pool.cc:1818-1835, the check under the lock and then `lookup` and `wake_index`'s `pin_request` at pool.cc:1845 after it, with no `finished_` check); `end_drop`'s `pin_request` (pool.cc:1900); a `pinned()` past its `finished_` load (pool.cc:2156). The wake case is the follower case: an idle-closed follower index woken by its leader's frame. The walk lasts a turn wait plus a close per key, so with many indexes it is long. The lifecycle table has no row for "an open that begins after the closer's snapshot". | file:line above; not reachable by any current test (no seam opens a key during the walk) | Close it in one place, for example: an open whose pool's shutdown began closes its group at once, or opens none, inside `open_blocking` (shard.cc:~615). Or refuse non-resident opens once `finished_` (wake_index, end_drop) and drain `replica_work_` before the closers' snapshot. Add the row to the lifecycle table. Test: a key first opened after `begin_shutdown` started its closers, with a seam holding the walk or the open, under the apply delay and close hold, passes with the fix and aborts (owner check) without it. | every grouped index's group closes before its shutdown close chore | "" |
| F2 | no | gap | this branch | The follower case (tests/test_shutdown_applies_follower.py) is not in ctest or CI, like test_clean_close_stop.py and test_stop_quorum.py. A1's follower evidence is its two jobs, at the fix and at the mutant, and the in-suite C++ test kills the same mutant, so the fix has a fails-without test in the suite. A later regression specific to the follower (frames carried through Stop 3) has no gate. Acceptable for landing. Wiring it into whatever runs the cluster process tests is the lead's call. | 261225-043535-aba2b1, 261225-043551-09720a (queued) | Optional: a CI or ctest label for multi-node process tests. | follower shutdown proof | "" |
| F3 | no | nit | this branch | The `busy` fallback (pool.cc:1991-1994) leaves that key on the old order, so the race returns for it once its holder lets go. The doc states this. Retrying the turn until it comes would cost nothing extra: the catalog's shutdown waits on that pin anyway. | pool.cc:1991-1994; pool-shutdown.md "Who runs it" | Loop `take_turn` until it is granted or the group is closed. | every grouped index's group closes before its shutdown close chore | "" |
| F4 | no | nit | this branch | The closer thread's lambda catches only `engine::Error` and `std::exception` (pool.cc:1990-2003). Any other throw escapes a `std::thread` and terminates the process mid-shutdown. | pool.cc:1990-2003 | Add a `catch (...)` that records the key in `failed`. | closer error paths | "" |
| F5 | no | nit | this branch | A key whose early close threw is pushed to `failed` (pool.cc:1998-2003), and the catalog's `uncommitted` report can add it again (pool.cc:2010), so `join` can warn twice for one key. | pool.cc:1998-2010 | Dedupe on report. | shutdown report | "" |

## Not run

- The evidence jobs: all queued or running at review time. A re-review needs 261225-043530-648430,
  -043533-b88c4d, -043535-aba2b1, -043538-fed101 passing; the fails-without jobs -043548-f790d1 and -043551-09720a
  failing; the suite 261225-043557-591404 green; and CI.
- No probe for F1: it needs a seam, which is the fix's test.
- Not checked: the sweep and bound closes, and a resident pin finding a `closing` slot (catalog_pin.hh:268). Both
  stay on the old order, and the 2026-12-25 Decision puts them in a hunt row.
- Not measured: shutdown wall time with many indexes. Each partition now closes groups serially, at most 8 at
  once (pool.cc:1972), where the transition pool used to run them in parallel.
- Session title: I ran as a subagent, so no session title of my own applies.
