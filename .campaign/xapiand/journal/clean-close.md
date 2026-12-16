# clean-close: journal

State: waiting on jobs 261216-142353-15f384 261216-142844-47b763 261216-142438-5b2fdb 261216-142440-cecd5e 261216-142440-16df15 261216-142441-1b0976 261216-142442-a272ae 261216-142443-3fb328 261216-142444-2c2b69 261216-142444-0cf16e
Quest: .campaign/xapiand/quests/clean-close.md (the lead's; never edit it)
History: clean-close.history.md (older Doing, Next, re-check, review rounds, Messages texts, diagnosis tables)

## Doing

2026-12-16, resume after cluster landed (converge ruling Xapiand:aa402d0ed: no open finding; design APPROVE at
16cec668f, durability accepted at 7a88800e20cf; waits for a design-lens APPROVE after it):
- Merged master at Xapiand:1d35e514b. Every .campaign file but this journal is master's (`git diff master --
  .campaign` shows only journal/clean-close*). shard.cc conflicted in `ShardEndpoint::close_group`: master's
  3d5914139 moved `Groups::closing()` after strata's close (into Off's destructor, so the transport carries the
  close); clean-close's cf44692fd passes `Close::deferred` once the pool finishes. Kept both: Off as master's, the
  close takes the mode. `refuse_opened_group` stays master's (a refused open closes now).
- tests/test_loop_yield.cc no longer differs from master.
- Local, quiet light at 1d35e514b (RelWithDebInfo, Ninja, -j4): `xapiand_test_pool` clean_close 59 checks,
  dirty_close 49, staged_close 6, the whole binary 2858 checks, all pass. Pushed at aeb905d60 (CI runs there and at
  b272dcfaa). `campaign verify clean-close` queued nothing (build-test is CI's).
- Evidence at Xapiand:b272dcfaa (State "ready for review"): A1/A2 plain 261216-142353-15f384 (replaces 8040c9; its
  own --build ends `cmake --build build -j4`); A2 fails-without 261216-142844-47b763 (the brief asked for a mutant at
  the head: 2dfa52 and 5c2795 no longer count); A3's six t10_lua_asan runs rerun with their slot builds: builds
  261216-142438-5b2fdb (head ASan), 261216-142440-cecd5e (base d44135cf6), runs 261216-142440-16df15,
  261216-142441-1b0976, 261216-142442-a272ae, 261216-142443-3fb328, 261216-142444-2c2b69, 261216-142444-0cf16e.

## Next (for whoever resumes)

1. When the jobs end: fill Evidence's A1-A3 rows with them (A3's stop pairs at 25a342d42 stay the timing
   evidence; the t10 runs are the 6-of-6 clause). The lead launches the design-lens review of the ruling.
2. A void (timeout under host load) gets one `campaign job rerun`; a failure is investigated at master first.

## Messages

All answered; full texts in the history file: msg-1, msg-2, msg-3, msg-4, msg-5 (design rounds), msg-474, msg-476
(Detent's rebase notes), msg-489, msg-490 (Detent's conditions, cited by msg-3 and msg-5), msg-6 (T1's files,
option 3), msg-7 (stop pairs: A3's timing evidence), msg-8 (exclusive t10 runs void by the speed limit), msg-9 (t10
at light: 6 of 6).

## Findings

- A3's pairs: writing and committing the 70 indexes takes a median 4.44 s (3.85-4.72) at the head against 2.14 s
  (2.02-2.80) at master's source of 2026-12-07, 2.1x slower in every pair; clean-close changes only the close path,
  so this is cluster's or the pins' until a cluster-only build says otherwise. Not attributed; for the lead.
- The stop after its last request (probe 261208-031003-a25017): 0.93 s the shutdown retry's tick wait, 0.12-0.14 s
  cluster's `Server::stop()`, 0.16-0.24 s the closes and Stop 4, then the log's finish (1.00-1.02 s after Stop 1 at
  both commits). Hunt rows, not this quest's.
- CI at Xapiand:edddd2b45 failed three cluster tests (history file); recheck at the merged head.

## Blocked on

Blocked on lead: file set. After the merge the branch changes, outside its set (src/engine/shard.h,
tests/test_clean_close*, docs/mechanisms/clean-close.md): src/cluster/groups.cc, src/cluster/groups.h,
src/database/pool.h, src/database/shard.cc, src/manager.cc, tests/test_pool.cc (cluster's until its landing; the
Decisions return them). src/engine/shard.h is in the set and unchanged. Recommendation: add those six paths to the
set (`git diff --name-only master -- . ':!.campaign'` lists every changed path).

## Evidence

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
