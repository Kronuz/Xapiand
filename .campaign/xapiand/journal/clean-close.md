# clean-close: journal

State: waiting on jobs 261217-040503-a02171 261217-040655-270888 261217-040658-bb4304 261217-040505-f8a269 261217-040508-3881bc 261217-040517-cc892e 261217-040517-b5bbcc 261217-040525-9a57ef 261217-040525-575ef1 261217-040526-52ae1f 261217-040526-08bf2a 261217-040526-569f48 261217-040527-fae5ec
Quest: .campaign/xapiand/quests/clean-close.md (the lead's; never edit it)
History: clean-close.history.md (older Doing, Next, re-check, review rounds, Messages texts, diagnosis tables)

## Doing

2026-12-17, resume (lead's four steps to land):
1. Merged origin/master (64cfeb1e5) at Xapiand:f55d2f5a7, clean. The 2026-12-16 jobs at Xapiand:1bd1a0017 all
   passed (A1/A2 14bbbd, the t10 builds a23aa7 and a567c9, the six t10 runs exit 0); 15f384 passed and 47b763
   failed as a fails-without must, at b272dcfaa.
2. msg-10 fixed at Xapiand:e013363a1 (src/manager.cc): run()'s catches called `shutdown_sig(negative, false)`,
   which throws once the loop has ended, so join() never ran there and was left to the atexit handler, after
   exit() ran the main thread's TLS destructors. run() now joins on the main thread, then throws the status for
   main to return. Stop 3's `throw SystemExit(-sig)` on a negative atom_sig is gone (every status exit carries one
   from the start: it skipped the pool's wait and left the rest of the join to the atexit handler again); a second
   signal and the deadline still end the wait. Test: tests/test_clean_close_exit.py (a taken HTTP port: 69 from
   the node setup on the loop; another node's name: 78 at run()'s start), each checks Stop 2/Stop 3 are logged
   before main's "Removing the pid file.". Local (quiet light, RelWithDebInfo): passes at the fix, both cases fail
   at the mutant (Stop lines after main's last line). Mutant commit Xapiand:513e7787c (refs/mutants/clean-close-exit).
   Note: docs/mechanisms/clean-close.md (c) gains the status stop.
3. msg-11: needs files outside the set; see Blocked on.

Class (msg-10): the manager's join completes on the main thread before main returns. Sites: run()'s SystemExit
catch (both test cases), run()'s catch(...) (the same lambda, no trigger without a fault), the loop's negative
atom_sig (the port case), join()'s Stop 3 throw (removed: no throw is left in join()), main.cc's dump/restore
paths (join explicitly before returning: correct), sig_handler's exit() when the manager is deinited (its
destructor is the join: not reachable as a deferred join).

## Next (for whoever resumes)

1. Run ended at 04:15 with every job queued or running (host shared; the bench ASan build alone takes up to
   30 min) and CI at Xapiand:4581f347a (pushed) running, about 70 min. The journal commits after it are not
   pushed, so its CI keeps running: push them with the next round.
2. When the jobs end: fill Evidence's rows (the "At Xapiand:4581f347a" paragraph lists which job proves what).
   The exit test's plain job must pass and its fails-without at Xapiand:513e7787c must fail (both cases FAIL
   locally there).
3. CI at 4581f347a (`GH_TOKEN=$(gh auth token --user Kronuz) gh run list --commit
   4581f347a28753c64f153d0459c29223def75709`): the TSan job is msg-10's check; separate master's cluster load flakes (hunt.md 2026-12-17
   rows) from this quest's failures, and fix the quest's own failures.
4. A void (timeout under host load) gets one `campaign job rerun`; a failure is investigated at master first.

## Messages

All answered; full texts in the history file: msg-1, msg-2, msg-3, msg-4, msg-5 (design rounds), msg-474, msg-476
(Detent's rebase notes), msg-489, msg-490 (Detent's conditions, cited by msg-3 and msg-5), msg-6 (T1's files,
option 3), msg-7 (stop pairs: A3's timing evidence), msg-8 (exclusive t10 runs void by the speed limit), msg-9 (t10
at light: 6 of 6).

- msg-10 (TSan heap-use-after-free at exit): fixed at Xapiand:e013363a1 (Doing 2), with
  tests/test_clean_close_exit.py; plain and fails-without (at the mutant Xapiand:513e7787c) jobs in Evidence (A3).
  The TSan run itself is CI's (Unit tests under TSan) at the pushed head.
- msg-11 (root close waits up to 60 s for a learner's install flight): not fixed here; the wait is in
  src/cluster/membership_root.cc (RootRecords::close), outside the set: plan and files under Blocked on.

## Findings

- A3's pairs: writing and committing the 70 indexes takes a median 4.44 s (3.85-4.72) at the head against 2.14 s
  (2.02-2.80) at master's source of 2026-12-07, 2.1x slower in every pair; clean-close changes only the close path,
  so this is cluster's or the pins' until a cluster-only build says otherwise. Not attributed; for the lead.
- The stop after its last request (probe 261208-031003-a25017): 0.93 s the shutdown retry's tick wait, 0.12-0.14 s
  cluster's `Server::stop()`, 0.16-0.24 s the closes and Stop 4, then the log's finish (1.00-1.02 s after Stop 1 at
  both commits). Hunt rows, not this quest's.
- CI at Xapiand:edddd2b45 failed three cluster tests (history file); recheck at the merged head.

## Blocked on

Blocked on lead: msg-11's fix needs files outside the set. `RootRecords::close()` (membership_root.cc:1381-1415)
runs `blocking(g->loop->scheduler(), g->close())`, and strata's close waits for a learner's install flight's answer
(60 s, cluster-membership.md:103) while the stop's budget is 35 s (manager.cc:401). The manager reaches it through
`cluster_server->quiesce()` at the start of join() and `unbind()` after Stop 3. Options:
(a) the lead's: `RootRecords::close(deadline)`: wait for the close until join()'s deadline, then leave the group
    (no index close; the process is exiting and the journal holds what was committed), logging what it left.
    Files: src/cluster/membership_root.{h,cc}, src/cluster/node.{h,cc} (quiesce/unbind), src/cluster/server.{h,cc},
    src/manager.cc (passes the deadline, in this set), docs/mechanisms/cluster-membership.md (the close row); test:
    tests/cluster/test_cluster_process.py root_close_in_flight with a stop timed against the 35 s bound.
(b) the cause: strata's close abandons a learner's install flight instead of waiting for it (the learner asks
    again at the next leader); strata's group close, then a pin.
Recommendation: (a) now as its own small quest (or flake-hunt's), after one-delete releases membership_root.* and
node.* (cert-renewal's journal names them held); (b) as a strata hunt row. Not folded here: clean-close's set and
its design review would grow by the cluster stop path, which its criteria do not cover.

## Evidence

At Xapiand:4581f347a (pending): A1/A2 plain 261217-040503-a02171 (whole build) and 261217-040655-270888 (targeted);
A2 fails-without 261217-040658-bb4304 (strata's checkpoint loop skipped); msg-10 (A3's stop) plain
261217-040505-f8a269, fails-without at the mutant Xapiand:513e7787c 261217-040508-3881bc; A3 t10_lua_asan x6 at
light with builds 261217-040517-cc892e (head) and 261217-040517-b5bbcc (base d44135cf6): 261217-040525-9a57ef,
261217-040525-575ef1, 261217-040526-52ae1f, 261217-040526-08bf2a, 261217-040526-569f48, 261217-040527-fae5ec.
CI at 4581f347a: running.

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

