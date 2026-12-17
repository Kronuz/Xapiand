# clean-close: journal

State: waiting on jobs 261217-045900-cff88d 261217-045904-6b094b 261217-045908-4495c1 261217-045915-b2c315 261217-045923-f72c24 261217-045931-55cc62 261217-045936-d09782 261217-045941-f44ade 261217-045945-1ed643 261217-045948-0755bd 261217-045953-8b6474 261217-045957-1bd6e2
Quest: .campaign/xapiand/quests/clean-close.md (the lead's; never edit it)
History: clean-close.history.md (older Doing, Next, re-check, review rounds, Messages texts, diagnosis tables)

## Doing

2026-12-17, round 2 (lead's ruling: the exit class in one shape; design review D1-D3 at Xapiand:38192b479).
Code at Xapiand:24c0e926d (src/manager.cc, src/main.cc, tests/test_clean_close_exit.py, the note's (c)).
1. D1: run() has one exit: every path (normal, its SystemExit catch, its catch(...)) falls through to `join()` on
   the main thread, then throws the status atom_sig holds. Every atom_sig write goes through `store_sig`, which
   keeps the first status raised (negative): no later signal or status replaces it. Found while probing D1: a
   SIGTERM during the cluster's admission ("cluster: stopped while waiting for admission", L_CRIT) fails the start
   with 78, and the catch's `compare_exchange(0, -78)` lost it to the pending SIGTERM: exit 0 (3 of 3 at
   4581f347a; 78 at the fix, 3 of 3). The reviewer's trigger (a SIGTERM during register_indexes, then the taken
   port) has a window of a few ms on a fresh node: a SIGTERM at "holds the root records" lands after the setup
   failed (69 before and after, 3 of 3 each).
2. D2: `ManagerScope` (main.cc) joins and destroys the manager on the main thread when server(), dump or restore
   ends, on every path (dump and restore reset only their own copy: the static lived until exit). cleanup_manager
   no longer joins: a manager alive at exit writes "The manager is still alive at exit" to stderr and `_Exit`s
   with its status (EX_SOFTWARE without one). sig_handler's SystemExit catch is gone (signal_sig cannot throw; it
   was the last atom_sig write outside store_sig). Dump and restore keep their explicit join on success, so a
   failing join is still the command's failure.
3. D3: the exit test checks the exit code (69, 78, 78), each of Stop 2, 3, 4 logged exactly once, in order, before
   "Removing the pid file.", and no "still alive at exit" line; cases port, term (SIGTERM at "founded cluster"),
   name, and a dump of an absent index. The Stop 3 throw's removal has no fails-without: Stop 3's wait iterates
   only while an index is in use, and every status a test can raise (a taken port, a name, a stopped admission, a
   dump) comes before any index opens; the once-and-before checks catch the repeat it caused if one does.
4. Local (quiet light, RelWithDebInfo): the fix passes 4 of 4; the 4581f347a binary fails term (exits 0).
   Mutants: Xapiand:8bc01918c (refs/mutants/clean-close-d1: manager.cc as at 4581f347a) and Xapiand:6f5da6708
   (refs/mutants/clean-close-d2: no ManagerScope; the new cleanup_manager is the detector).
   Class: a stop ends with one join on the main thread before main returns, and the process exits with the first
   status raised. Sites: run()'s normal path (a status during the join: read after it; trigger not run), run()'s
   SystemExit and catch(...) (a pending signal: the term case), signal_sig (a signal over a status: store_sig; no
   external trigger holds a status stop's join open), shutdown_sig's status and insistence writes (store_sig),
   sig_exit (through signal_sig), sig_handler's catch (removed), server() (port, name, term cases), dump and
   restore (dump case), cleanup_manager (no join; says so), ~XapiandManager at static destruction (unreachable:
   the static is reset on every path).

## Next (for whoever resumes)

1. When the round-2 jobs end (Evidence, "At Xapiand:1c8c7324b"): fill the rows. The exit test must pass at the head
   and fail at both mutants (d1: term exits 0; d2: "still alive at exit" in port, term, name and dump).
2. CI at the pushed head (full SHA from `git rev-parse`; `GH_TOKEN=$(gh auth token --user Kronuz) gh run list -R
   Kronuz/Xapiand --commit SHA`), polled at 240 s or more: separate master's cluster load flakes (hunt.md
   2026-12-17 rows) from this quest's failures. The TSan unit tests are msg-10's and D2's check.
3. A void (timeout under host load) gets one `campaign job rerun`; a failure is investigated at master first.
4. The lead sends the design reviewer a re-check of main.cc and run()'s exit (the reviews never saw main.cc).

## Messages

All answered; full texts in the history file: msg-1, msg-2, msg-3, msg-4, msg-5 (design rounds), msg-474, msg-476
(Detent's rebase notes), msg-489, msg-490 (Detent's conditions, cited by msg-3 and msg-5), msg-6 (T1's files,
option 3), msg-7 (stop pairs: A3's timing evidence), msg-8 (exclusive t10 runs void by the speed limit), msg-9 (t10
at light: 6 of 6).

- msg-10 (TSan heap-use-after-free at exit): fixed at Xapiand:e013363a1 (history), completed in round 2 (Doing), with
  tests/test_clean_close_exit.py; plain and fails-without (at the mutant Xapiand:513e7787c) jobs in Evidence (A3).
  The TSan run itself is CI's (Unit tests under TSan) at the pushed head.
- msg-11 (root close waits up to 60 s for a learner's install flight): the lead made it root-close-deadline
  (Xapiand:0e0062dec); not this quest's files.

## Findings

- A3's pairs: writing and committing the 70 indexes takes a median 4.44 s (3.85-4.72) at the head against 2.14 s
  (2.02-2.80) at master's source of 2026-12-07, 2.1x slower in every pair; clean-close changes only the close path,
  so this is cluster's or the pins' until a cluster-only build says otherwise. Not attributed; for the lead.
- The stop after its last request (probe 261208-031003-a25017): 0.93 s the shutdown retry's tick wait, 0.12-0.14 s
  cluster's `Server::stop()`, 0.16-0.24 s the closes and Stop 4, then the log's finish (1.00-1.02 s after Stop 1 at
  both commits). Hunt rows, not this quest's.
- CI at Xapiand:edddd2b45 failed three cluster tests (history file); recheck at the merged head.
- Behavior for the lead (D1's rule applied): a SIGTERM during the cluster's admission now exits 78 (it exited 0):
  start_cluster logs "cluster: stopped while waiting for admission" as L_CRIT and throws EX_CONFIG. If a stop
  during admission is not a failure, start_cluster should not raise a status when the stop caused it (log it as
  the stop, exit 0); the term case then needs another trigger. Kept at 78: the log calls it critical.

## Blocked on

Nothing. msg-11 is the lead's root-close-deadline quest (Xapiand:0e0062dec); the history file keeps the options.

## Evidence

At Xapiand:1c8c7324b (round 2, pending; code Xapiand:24c0e926d): A1/A2 plain 261217-045900-cff88d (whole build); A2
fails-without 261217-045904-6b094b (strata's checkpoint loop skipped); the exit test (A3's stop: D1-D3, msg-10)
plain 261217-045908-4495c1, fails-without at Xapiand:8bc01918c (d1) 261217-045915-b2c315 and at Xapiand:6f5da6708
(d2) 261217-045923-f72c24; A3 t10_lua_asan x6 at light after the build 261217-045931-55cc62: 261217-045936-d09782,
261217-045941-f44ade, 261217-045945-1ed643, 261217-045948-0755bd, 261217-045953-8b6474, 261217-045957-1bd6e2.
The 4581f347a jobs (a02171, 270888, bb4304, f8a269, 3881bc, b5bbcc and the six t10 runs) are still queued at 05:02,
not cancelled (lead's rule): read them when they end; the t10 head build cc892e passed (exit 0).
Pushed at Xapiand:9ee5f2b95; the journal commits after it are not pushed (CI at 9ee5f2b95 keeps running).
CI at 4581f347a: Functional E2E and ThreadSanitizer passed; the rest still running at 04:50.

| Criterion | Evidence |
|---|---|
| A1 | pending at Xapiand:b272dcfaa: 261216-142353-15f384 (plain). Before the merge: 261207-174418-8040c9 (plain, the four cases, passes at Xapiand:36871b732); 261207-142529-df6732 (fails-without at the mutant Xapiand:65ee857e9: 10 checks fail, the journal changes at the close and stop() commits 0) |
| A2 | pending at Xapiand:b272dcfaa: 261216-142353-15f384 (plain), 261216-142844-47b763 (fails-without). Before the merge: 261207-174418-8040c9 (plain, passes); 261207-174442-5c2795 (fails-without, strata's close loop skipped: `test_a_dirty_close_keeps_its_state_through_a_kill` fails 11 of 49 checks) |
| A3 | pending at Xapiand:b272dcfaa (t10_lua_asan x6, light, with builds 261216-142438-5b2fdb and 261216-142440-cecd5e): 261216-142440-16df15, 261216-142441-1b0976, 261216-142442-a272ae, 261216-142443-3fb328, 261216-142444-2c2b69, 261216-142444-0cf16e. Before the merge: stop scenario, five strict Release pairs at Xapiand:25a342d42 against Xapiand:d44135cf6 (master's src), alternating order, all exit 0 at both: 261207-222401-2fd30a, 261207-222403-a5b645, 261207-222404-84e0ab, 261207-222406-e40b00, 261207-222408-f70cc4. Stop 3 0.213 s median (0.210-0.222) before against Stop 3 0.039 (0.037-0.042) + Stop 4 0.114 (0.111-0.116) s after; the PUT's answer to exit 1.896 (1.887-1.905) before against 2.010 (2.002-2.024) after; graceful stop 26.0-26.2 s at both, 24 s of it the PUT's body. t10 as arm64-flakes runs it (t10_lua_asan, light, its level there): passes 6 of 6 at the head, 261208-020111-6ea45a, 261208-020114-47d00d, 261208-020116-aeb648, 261208-020119-53fccd, 261208-020122-b109c6, 261208-020125-35f5f7 (exit 0 in 26.3-26.8 s; Stop 3 0.067-0.131 s + Stop 4 0.143-0.366 s), and once at d44135cf6, 261208-020128-8b2f6a (exit 0 in 27.5 s; Stop 3 1.387 s). Void, not failed: every strict or exclusive t10 run (CPU speed limit on this Intel host: 0fa653, 824946, fbdb3f, 05fa5a, dc404f, 7be54e, 6177a8, 187461) |
| A4 | docs/mechanisms/clean-close.md at Xapiand:818fc71c9 (third re-check APPROVE); (e) "Measured at the head" adds A3's numbers |

## Result

T1 done, built ahead on cluster (merged at Xapiand:7a88800e2, cluster Xapiand:3fa467bb2). Code: src/database/shard.cc,
src/database/pool.h, src/cluster/groups.{h,cc}, src/manager.cc (the pins landed with cluster). Tests: tests/test_pool.cc (A1,
A2), tests/test_clean_close_mutant.sh, tests/test_clean_close_stop.py, tests/test_clean_close_t10.sh. Note:
docs/mechanisms/clean-close.md. Measured (pairs at 25a342d42): the clean closes are 5.5× faster (Stop 3 median
0.213 -> 0.039 s); t10's Stop 3 1.387 s -> 0.067-0.131 s. The short scenario's wall time does not move (about 2 s
after the PUT): a 0.93 s tick wait and a log finish that ends 1 s after Stop 1, both master's, and the head's extra
0.11 s is cluster's `Server::stop()` (probe 261208-031003-a25017; the note's cost model).

## Rulings I made

- A1/A2's plain job builds the whole tree in the slot's existing `build` (`... && cmake --build build -j4`, no
  target) instead of a fresh `build-ninja`: the same rule (the job's own build, no --target), an incremental build
  under the 30 min --build cap; `job rerun` of 8040c9 would have carried its targeted build.
- A3 (lead, mid-task, no id: Release, not ASan; light build, then strict runs on the bench slot): the t10 script
  (Xapiand:7dd56690e) builds Release with LTO off (the stop's cost is closes and syncs, not code generation; LTO's link
  would eat the build job), BUILD_ONLY=1 for the light build, and BASE=<checkout> interleaves a run of the before
  commit ahead of each head run in one strict job (measurement.md's A/B in one row; `--ref base=d44135cf6`, the base
  built in the slot's ref checkout). Before and after share the bench slot and the strict hold, so one host state
  covers both. The ASan before jobs 261207-093557-96eb5e and 261207-113108-999624 timed out in their builds; neither
  measured anything.

- The probes stay in tests/test_pool.cc: they reproduce the diagnosis and become A1's test once the fix exists.
- (a) drops last_effective_: under the lazy election NoOp a clean group has an empty tail, and strata's
  checkpoint_held already returns at applied ≤ published_; a NoOp tail (non-lazy election) checkpoints as today.
- A stale chunked command is retired once the group leads, not left to the first write (millions of mostly idle
  groups); this needs a deferred-NoOp request in consensus (or a no-operation Command), listed in the note.
- F2's check runs in the RoleChanged sink after `caught_up`, not at the open: the election runs after Start, and
  the elected term is the one the retiring entry compares against.
- (c) is limited to Stop 3 after `finish()`; sweep evictions keep their per-close commit (the review's option).
- N4: RoleChanged is forwarded by strata rather than polled by Xapiand after open (the election races the open).
- (c)'s mode travels per call (`Driver::close(id, Close mode)`, strata's `close(mode)`), not as a host-wide "stage
  every close" switch: the journal already takes the mode per call, and a switch would be a second way.
- The chunked check uses consensus's landed `Driver::append_noop`; a `Current` rejection means a write placed the
  NoOp, which retires the commands the same way. The no-op Command fallback is dropped.
- Pins (CMakeLists.txt): cluster's strata a16bd14f (consensus 6f7d92d, journal cf2bebb) predates close(mode), so
  T1 moves them forward to strata 7c6f95e2's set: consensus f6bc278, journal a2f10bf, completion 9ca83cc, varint
  efed272, faultlab 0d1d33d (each of cluster's is an ancestor; task 477a7d3 already; compressors and workpool kept,
  Xapiand's are newer).
- commit_closes runs in `cluster::Groups::stop()` (the journal's form), not in pool.cc at the end of Stop 3: the
  Host and its loops are Groups' since cluster, and with several loops only the stopping thread owns every table.
  The manager calls `stop()` explicitly as "Stop 4" to log a failure; `~Groups` stops without rethrowing.
- A2's "commits on close" is observed as the close publishing a bundle into the journal (its files change across
  the close), since a deferred clean close changes nothing there; the kill -9 checks run before and after the
  host's stop.
- Not touched, the lead's: `campaign brief` flags tests/test_pool.cc (outside the file set; the Decisions return
  it after `cluster`) and the reviewer's commits to reviews/clean-close-durability.md on this branch.
- msg-10: tests/test_clean_close_exit.py runs as a job, not a ctest: registering it needs tests/CMakeLists.txt or
  the root CMakeLists.txt, outside the set (the lead may register it at landing). Its marker is main's INFO line
  "Removing the pid file." (`-vv --pidfile`), the last line main logs before Logging::finish().
- msg-10: a status stop now waits for Stop 3's closes to the deadline (it used to skip them after 10 ms by
  throwing): a status stop closes its indexes as a graceful stop does; an abandoned one still exits 75.
- Round 2: the first status is kept in atom_sig itself (store_sig: a write lands only while atom_sig is not
  negative), not in a new member: a member needs src/manager.h, outside the set, and one variable keeps one
  reader. Its cost: once a status is held, SIGUSR1/SIGINFO no longer print the dump (the process is exiting).
- Round 2: the retired node's data is erased after the join on every path, status or not (it was only on the
  graceful path): the join closed everything, and retirement does not depend on the exit status.
- Round 2: the A1/A2 targeted job (270888's shape) and the t10 base build (b5bbcc's) are not resubmitted: the
  whole-build job covers the same four cases, and no run of the six uses the base build.

