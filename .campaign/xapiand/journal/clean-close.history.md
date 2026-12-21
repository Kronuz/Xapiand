# clean-close: journal history

Older Doing, Next, re-check, review rounds, Messages texts and diagnosis tables, moved out of the live journal on 2026-12-16 (live part under ~150 lines). Not read by the Resume prompt.

## (moved) Doing

Handed off (context) after merging cluster's B51 pin head (Xapiand:5db141bd1) at Xapiand:2cdb75ba3: CMakeLists.txt
conflicts resolved to cluster's lines (the same strata 7c6f95e2 set; varint back to cluster's 4dd60a8, no diff to
cluster's CMakeLists.txt). The first build reached 19 of 223 steps under a shared host and was stopped; build/ keeps
what compiled. T1's code is unchanged; `Groups::stop()` merged cleanly with cluster's bulk loops. Not pushed yet.

## (moved) Next (for whoever resumes)

Takeover (2026-12-08, after the previous contributor's context limit), the lead's three steps:
1. Evidence: done; the table below cites the replacing jobs (brief's list) and msg-7, msg-8, msg-9 are answered.
2. The stop gap (about 0.17 s more after the PUT's answer at the head, outside the timed phases): one instrumented
   strict probe, 261208-031003-a25017, at refs/probes/clean-close-gap-head (Xapiand:5716a38c8, the head plus
   timestamped notices on the stop path and a driver timeline) against refs/probes/clean-close-gap-base
   (Xapiand:aa9551197, d44135cf6 plus the same notices), 3 pairs, slot xapiand-clean-close-stop. Its "A3 timeline"
   lines place every step from the SIGTERM to the exit on one clock, zero at the PUT's answer.
3. CI at Xapiand:edddd2b45 (25a342d42 changes only this journal): three failures, all cluster's (Findings).

Lead (mid-task, no id, 2026-12-08: probe a25017 exit 124; settle clean-close's 0.1 s, hunt rows, cost model in A4):
- The exit 124 is quiet's CPU speed limit (68% at 03:52:07), printed as the log's last line; all 3 pairs ran (the
  command exited 0), so its timelines are diagnosis, not evidence.
- Correction to the reading: the growth is not in Stop 4. Stop 3 to `join()`'s end is 0.218-0.235 s before and
  0.160-0.216 s after (shorter). The head's 0.12-0.14 s is `cluster_server->stop()` at join's start, before Stop 1
  ("join begins" to "the cluster side stopped": 0.000 before, 0.122-0.140 after): cluster's, not removable here.
- Correction: "main ends" to "main returns" is `Logging::finish()` and `Logging::join()` (the stderr stamp is after
  them); destructors and the exit take 3-6 ms. Main returns 1.00-1.02 s after Stop 1 in all six runs, whatever the
  work in between, so the closes' gain is hidden under that floor (suspect: the cleared 1 s L_MANAGER_TIMED lines
  at Stop 1 and Stop 3 still come due in the log's finish).
- Nothing for clean-close to fix. Hunt rows (.campaign/xapiand/hunt.md): the tick wait and the log's finish
  (master's), and cluster's `Server::stop()`. The A4 note's "The stop's cost model" has the spans.

Handoff (2026-12-07 ~22:05, context): one step left, the A3 evidence. Read the jobs below, fill the A3 row, report.
- Lead (mid-task, no id: the host froze 18:15-21:55; jobs timed out in that window are void; resequence A3 so the t10
  and stop chains never share a slot): done. The stop pairs had failed "slot moved" because the ASan build ran in
  the bench slot between the Release build and the pairs. Now:
  - t10 chain, slot xapiand-clean-close-bench, base d44135cf6: head ASan build 261207-220246-c1c266 (the lead's
    rerun) -> base ASan build 261207-220433-ef53f7 (ONLY=before) -> six strict t10_lua_asan runs at the head,
    --for A3: 261207-220437-0fa653, 261207-220442-824946, 261207-220447-7af2cb, 261207-220452-ee10f8, 261207-220456-020e48, 261207-220500-7d1268 -> one strict run at d44135cf6 (ONLY=before, no --for): 261207-220505-757457. A3's clause
    "passes 6 of 6 at the head": the six's exits. If they fail at both commits, bring the lead the flood p99 lines
    (the clause is the lead's to rule; changing it is a criterion change).
  - stop chain, slot xapiand-clean-close-stop: Release builds (head and base) 261207-220513-7a688b -> five strict
    pairs, --for A3, odd before-first: 261207-220517-501760, 261207-220521-cd7bed, 261207-220525-59b573, 261207-220529-12b4e5, 261207-220534-a6ef32. Medians and ranges of stop3, stop4, put_to_exit per build; the A3 row
    says the stop is not faster unless these differ from the first five (A3 row).
  - Cancelled: stop pairs 261207-174512-c7c813, -174513-9afe01, -174513-744a9b, -174514-4c0753 (shared slot);
    -174511-9fe7fd failed "slot moved". Skipped by the freeze: 74808e's dependents (52fc2f, 739f28, 75ae1f, 341d56,
    e4a266, 33415d, 88dbea, 9ff65f), void.
  - A1/A2 stand: 261207-174418-8040c9 (plain, running at 36871b732) and 261207-174442-5c2795 (A2 mutant, queued);
    A1's mutant 261207-142529-df6732 counts. If 8040c9 or 5c2795 ends void, `campaign job rerun` it.
- Durability review: accepted at 7a88800e2 (brief); tests/test_clean_close_stop.py and _t10.sh changed since
  (test-only). CI fails cluster_server_clusters and cluster_rpc_methods_replicas (TSan), pre-existing on cluster
  (its CI at 0011827ab). master moved 2 files (bottle action), not merged: the lead's.

000000000. Lead (mid-task, no id: A3's row without a stop-time win; run t10 as the arm64-flakes job defines it, 6
   strict at the head and 1 at d44135cf6; p99 numbers if it fails at both): A3's row rewritten with the numbers.
   The arm64-flakes job (261201-050414-3269e2) runs gate7c_rows.sh's t10_lua_asan row on an ASan+UBSan build with the
   in-flight PUT; its flood p99 limit is --max-flood-p99-ms 5000, not t10_lua's computed limit (58.9 ms), which is
   the row the flood pairs ran. The driver runs it as VARIANT=asan SCENARIO=t10 (Xapiand:bbaa76267). Jobs below.
   CI at f5e72e6a7 failed cluster_server_clusters (test_cluster_node.cc:1418-1419, members()) in all three unit
   jobs and cluster_rpc_methods_replicas under TSan (a data race); cluster's own CI at 0011827ab (after the merged
   3fa467bb2) fails the same two: pre-existing, cluster's.
   Jobs at Xapiand:36871b732 (the driver change moved tests/test_clean_close*, so A1/A2 and the stop pairs rerun):
   A1/A2 plain 261207-174418-8040c9; A2 fails-without 261207-174442-5c2795; t10 asan builds 261207-174256-74808e, 261207-174304-52fc2f; t10_lua_asan at head x6 (strict, --for A3) 261207-174318-739f28, 261207-174327-75ae1f, 261207-174336-341d56, 261207-174343-e4a266, 261207-174349-33415d, 261207-174357-88dbea; t10_lua_asan at d44135cf6 (strict) 261207-174404-9ff65f; stop pairs rerun (strict) 261207-174511-9fe7fd, 261207-174512-c7c813, 261207-174513-9afe01, 261207-174513-744a9b, 261207-174514-4c0753. A1's mutant 261207-142529-df6732 still counts.

00000000. Lead (mid-task, no id: pairs 3-4 throttled too, 4 of 4; t10's flood heats the host; time a short scenario,
   5 alternating strict pairs, medians and spread; the throttled pairs are context): cancelled pairs 5-6 and the
   exclusive reruns. tests/test_clean_close_stop.py (Xapiand:ff907069e) is t10's shape without its workload: 70
   indexes, each one committed document (5 shards: one written, four never), the 25 s in-flight PUT and SIGTERM 1 s
   into it; the driver runs it by default (SCENARIO=stop). Light probe 261207-163717-0dad01 proves it; the strict
   pairs run --after it: 261207-163722-f1c413, 261207-163726-d338e5, 261207-163730-b8738d, 261207-163735-433861, 261207-163740-8f2755 (odd before first). Then: medians and spread per phase.

0000000. Lead (mid-task, no id: pairs 1-2 invalid by the speed limit; rerun exclusive; t10's own check is
   pre-existing): pairs 1 and 2 rerun at exclusive as 261207-162010-af31d6 (before first) and 261207-162012-8045c8
   (after first), same commit, slot and env; pairs 3-6 left queued, and any that ends invalid reruns at exclusive.
   t10's light-GET p99 beside the flood fails at both commits (before: 3 of 3 runs in b69974, 9d0660, a02061; after:
   1 of 3), so it is pre-existing and not A3's. The A3 jobs still exit 1 when the head's t10 row fails that check;
   if a valid pair fails only on it, its A3 lines stand and the lead rules (option: an A3-only exit, the node's exit
   0 inside D16's bound with phases found, in tests/test_clean_close_t10.sh; not done, to keep the queued jobs'
   code).

000000. Lead (mid-task, no id: A3 part 1 timed out; phases not found; what the 24 s is; one pair per strict job,
   alternating; does the light-GET p99 failure hit before too):
   - 261207-142639-d8be38 was stopped by quiet's CPU speed limit (64% at 14:58:50) after 434 s for 4 runs, so a
     pair is about 3.6 min. Parts 2 and 3 cancelled.
   - Phases: the node's default timestamps are compact (YYYYMMDDHHMMSS.mmm); the parse wanted HH:MM:SS.mmm. Fixed
     at Xapiand:739f632ed (both forms; prints the log's head and Stop lines when it finds none); proved by the light
     one-pair probe 261207-150407-b69974 before any strict timing.
   - The 24.1 s is the A3 PUT itself, not a timeout: its 25-byte body goes a byte a second from 1 s before the
     SIGTERM, so it completes 24 s after; Stop 1 drains it (D16 allows 45 s for requests in flight). The stop's own
     cost is what follows the PUT's answer: before 3.1 and 3.0 s, after 2.1 and 2.1 s in d8be38 (invalid hold,
     indicative only). Each run now prints that span ("s after the in-flight PUT answered").
   - The light GET p99 limit (67.0 against 58.9 ms) failed in after run 1 only; both before runs and after run 2
     passed it. One sample beside the flood under a speed-limited host: t10's own latency check, not A3's.
   - Probe 261207-150407-b69974 (light, one pair) parses: before stop3 1.710 s (to the last line, no Stop 4);
     after stop3 0.133 s + Stop 4 (commit_closes and the loops' end) 0.662 s; PUT answer to exit 3.64 vs 2.86 s.
     The before run failed t10's light-GET p99 (134.9 against 132.4 ms), the after run passed.
   - Next: six strict jobs, one pair each, FIRST alternating, --for A3.

00000. Lead (mid-task, no id: a fails-without counts only with a test that ran and failed, e.g. a `FAIL <what>` line):
   no change needed. tests/test_clean_close_mutant.sh execs xapiand_test_pool, whose runner prints `FAIL <test>` at
   column 0 for each failed case (tests/test_pool.cc main, after the case runs), as df6732's log shows for A1.

0000. Lead (mid-task, no id: durability review at Xapiand:7a88800e2; evidence as jobs at 7a88800e2; commit the
   journal): the round's jobs run at Xapiand:91c6c73c5, which differs from 7a88800e2 only in this journal (`git diff
   7a88800e2 f5e72e6a7 -- . ':!.campaign'` is empty), so they are the same code; the A1 mutant's parent is 91c6c73c5.
   Journal committed and pushed at Xapiand:f5e72e6a7; the Evidence table names each job.

000. Evidence round at Xapiand:91c6c73c5 (T1 + cluster Xapiand:3fa467bb2 merged at Xapiand:7a88800e2):
   A1/A2 plain 261207-142525-33761d (the four cases, one by one); A1 fails-without 261207-142529-df6732 at the mutant
   Xapiand:65ee857e9 (refs/probes/clean-close-a1-mutant: close_group always Close::now; `xapiand_test_pool
   clean_close`, both A1 cases); A2 fails-without 261207-142532-2dfa52 (`bash tests/test_clean_close_mutant.sh`, its
   build in the job's build step); `campaign verify clean-close --for A1,A2` queued nothing (build-test is CI's:
   pushed). A3: Release builds 261207-142625-ebf329 (bench slot, head and the ref checkout at d44135cf6), then three
   strict parts (strict caps a job at 10 min): 261207-142639-d8be38, 261207-142643-e7a481, 261207-142648-362e23,
   each RUNS=2 interleaved pairs, before (d44135cf6) then after (head); their "A3 stop phases" lines are the
   timings. When they end: fill Evidence, report the before/after phases. master moved 2 files (bottle action);
   not merged (the lead's).

00. 2026-12-07: the four A1/A2 tests had never run. Probes (unversioned jobs in this worktree: 261207-125124-e4c093,
   261207-125348-68ad39, 261207-133326-711ad5) found three test faults, all fixed at Xapiand:be6208f7c: ClosingNode
   gave every index the faultfs root (owner lock held at the second index); the fork children reported the parent's
   failure count; a parent with the watchdog thread (or control_loop's) at a fork trips macOS's objc fork check when
   the child initializes a class the parent never did (dirty test alone). Also the many-closes test's pool held 8
   open indexes, so evictions closed with Close::now before the shutdown. At 711ad5 all four pass alone and the whole
   test_pool binary passes (2894 checks). The targeted suites at Xapiand:49b6dd719 (261207-114935-937932) failed
   only these four. Cluster moved to Xapiand:3fa467bb2 (pool.cc, shard_group.*): merged at Xapiand:7a88800e2;
   261207-134859-47097e reruns the targeted suites there.

0. Lead (mid-task, no id, 2026-12-07): builds and tests only through `campaign job submit`, never a direct `quiet
   light` hold. Built locally once at 1eb662185 (rc 0, before the message); from here everything is a job. Probes
   queued at Xapiand:db645ead4: 261207-111936-d23945 (the four A1/A2 cases), 261207-112006-eff824 (ctest
   test_pool, test_shard_group, test_index_delete, test_replica_list, test_node). The before timing
   261207-093557-96eb5e timed out in its ASan build (30 min cap under load 123); rerun as 261207-113108-999624 at
   d44135cf6 in slot xapiand-clean-close-before (benches never share the mutants' slot). When the probes pass:
   push, then Next 4 (after-timing in slot xapiand-clean-close-bench).
   Lead (mid-task, no id: the probe failed on the slot's restamp, rerun it): rerun as 261207-114928-121fa5 and
   261207-114935-937932. The build failed in FetchContent's strata update: the slot's .deps/strata-src still held the
   2026-12-01 diagnosis probe patch (close_probe.hh, catalog.hh, group.hh; never landed) and its stash, so the pin move
   could not unstash. Cleaned it (checkout, rm, stash drop). That patch was in the original before job's build too,
   so 261207-093557-96eb5e would not have measured master's code; the rerun's slot has none.

1. Done (2cdb75ba3). Before each evidence round, merge origin/quest/xapiand/cluster again (lead's ruling).
2. Build: `quiet light clean-close 90 ... -- sh -c 'cmake -G Ninja -S . -B build -DFETCHCONTENT_FULLY_DISCONNECTED=OFF
   && ninja -C build -j4 xapiand xapiand_test_pool'` (the cache had FULLY_DISCONNECTED=ON; stale .deps otherwise).
   At cf44692fd the five touched units compile at the new pins (groups.cc, shard.cc, pool.cc, manager.cc,
   test_pool.cc; build/objs.log rc 0); only cluster's identity.cc, membership_root.cc and node.cc fail (B51's).
3. Run locally: `build/bin/xapiand_test_pool clean_close`, `... dirty_close`, `... staged_close` (the four cases:
   test_a_clean_close_writes_nothing, test_many_clean_closes_write_nothing,
   test_a_dirty_close_keeps_its_state_through_a_kill, test_a_reopen_after_a_staged_close_keeps_its_write). Not run
   yet. Expect to check: the journal tree unchanged across a deferred clean close; `Groups::stop()` returning the
   staged count (2 per round; 32); commit_closes after the loops end (journal's documented form).
4. Push, then the evidence round: State "ready for review"; A1 `--fails-without --for A1` at a mutant commit whose
   close_group passes `Close::now` (plain test `xapiand_test_pool clean_close`); A2 `--fails-without --for A2` with
   `bash tests/test_clean_close_mutant.sh` (strata's close loop skipped, a patched copy via
   FETCHCONTENT_SOURCE_DIR_STRATA); `campaign verify clean-close --for A1,A2`; A3 `bash tests/test_clean_close_t10.sh`
   (RUNS=6, light, --build as in job 261207-093557-96eb5e) at the head, `--for A3`; its "A3 stop phases" lines are
   the after timing, against the before job's.
5. A4: recheck the note's Status and Files list once the tests pass.

## (moved) Re-check against strata:7c6f95e2 (strata-close-mode, consensus:ba2ab65), 2026-12-07

Verdict: the design holds; the landed form closes (b)'s two gaps. Nothing in Xapiand reaches it yet.

1. Xapiand's call path. `engine::Shard::close` (src/engine/shard.h:229-247) is the index's close (prospect
   `begin_close`/`finish_close`), not the group's; it never reaches strata's group close. The group's close is
   the catalog's `close_payload` (src/database/pool.cc:722-724) -> `ShardEndpoint::close_group`
   (src/database/shard.cc:368-376) -> `group.close_blocking()` with no mode, so `Close::now`; also the failed
   open's `refuse_opened_group` (shard.cc:356). And Xapiand's strata pin (CMakeLists.txt:763, strata 7a4284c4,
   consensus 6e1122cc) has neither close(mode) nor the lazy NoOp (consensus b2c59c5 and ba2ab65 are not
   ancestors of 6e1122cc). Reaching it needs the pin moved to strata 7c6f95e2 with what it pins: journal
   fc5c59b -> a2f10bf (:762), completion b4600a8 -> 9ca83cc (:761), task 95798a0 -> 477a7d3 (:737), faultlab
   83fbde7 -> 0d1d33d (:1920); each of Xapiand's is an ancestor of strata's, so the bump only moves forward.
2. strata's close (group.hh:382-416 at 7c6f95e2) loops `checkpoint_held` until `published.through >= committed`;
   `checkpoint_work` (group.hh:1145-1147) returns without a sync when the capture's position (applied) is
   <= published_. That is (a)'s predicate, applied <= published_ and commit <= published_. strata did not add
   the fast path before the capture (one chore hop per clean close remains) nor the `!ix_->uncommitted()`
   assertion: cost, not correctness; A3 measures whether the hop matters.
3. The mode reaches the Store on every strata path: `close(mode)` (group.hh:382, :399), `close_blocking(mode)`
   (:424), a failed open's teardown (:248, :308); group-close.md's table measures a clean deferred close at 0
   host and 0 directory syncs, a clean close made now at 2 host syncs (one table record). (b) item 1 is landed.
4. (b) item 2 is landed as option 1: a created, never-written group closes over its founding record (RFTHARD2,
   group-close.md "A created, never-written group"); t10's shape parks. The old Blocked on is answered.
5. A2's kinds: added, replaced, deleted documents and schema or settings changes are Command entries, so
   applied_ > published_ and the close checkpoints in either mode (group-close.md: 8 directory syncs both
   modes). An ack=none write is answered at placement (strata group.hh:319-325; Xapiand shard.cc:592-595,
   1281): placed and committed, commit > published_ and the loop checkpoints; placed and not committed, the
   log has a record after the checkpoint and the Store writes no record in any mode (group-close.md "What
   reaches the Store"), so recovery replays it. A deferred close of a dirty group leaves its log unforgotten
   until `commit_closes()`. The predicate is complete for A2's list.
6. One gap left, not A2's: strata still drops RoleChanged (group.hh:87 at 7c6f95e2), so (b)'s chunked check
   (retire a stale chunked command's staging file once the group leads) has no event to run on. Under the lazy
   NoOp the bump brings, a killed upload's staging file and volume stay until the group's first write (disk,
   not data; today the election NoOp retires them). Needs strata's forward, a strata file.

## (moved) Messages

- msg-7 (lead: stop pairs re-chained after the reboot, Release build 261207-222327-b57e53, pairs 2fd30a, a5b645,
  84e0ab, e40b00, f70cc4; earlier ids cancelled): all five passed at Xapiand:25a342d42 against d44135cf6 and are A3's
  timing evidence (Evidence; their numbers in the A3 row). The exit after the PUT's answer is 1.889-1.905 s before
  against 2.002-2.024 s after; the gap is Next 2's probe.
- msg-8 (lead: t10 runs moved to exclusive; strict 0fa653, 824946 voided by the CPU speed limit): the six exclusive
  runs (261208-000155-fbdb3f, 261208-000157-05fa5a, 261208-000159-dc404f, 261208-000201-7be54e, 261208-000202-6177a8,
  261208-000204-187461) ended timeout; the before run 261208-000206-27cd75 was cancelled. All are
  void, not failed: the CPU speed limit voids every strict or exclusive t10 run on this Intel host (msg-9). The
  voided strict runs' in-flight PUT answered 24.1-24.2 s after SIGTERM, as in the before run.
- msg-9 (lead: t10 at light, as arm64-flakes runs it; phase timings from the five stop pairs; find the ~0.17 s):
  the six light runs at the head passed, 6 of 6 (6ea45a, 47d00d, aeb648, 53fccd, b109c6, 35f5f7, at Xapiand:edddd2b45,
  the same code as 25a342d42), and the run at d44135cf6 passed (8b2f6a). Every strict or exclusive t10 run is void
  by the speed limit (64-68%), not failed. The 0.17 s: Next 2.

- msg-1 (lead's ruling: option 1 with consensus's NoOp-only tail, then option 2; option 3 rejected; design first):
  wrote docs/mechanisms/clean-close.md with (a) the predicate and its completeness table, (b) consensus's
  closed_state and rebase over a NoOp-only tail, (c) the journal's staged close records and commit_closes(),
  (d) crash points, (e) today's costs and the expected t10 Stop 3, and the files per repository. Finding while
  writing: journal's Store::close requires a checkpoint covering every batch, so (b) needs a rebase record
  (manifest only, no artifact); and (a)+(b) alone leave one journal sync per close, so (c) is needed for t10's
  bound under load, not only a follow-on. No strata, consensus or journal file edited.
- msg-474 (lead's ruling after Detent: no closed_state change, the rebase leaves base == applied; crash points
  around the rebase and table record; per-open cost; Detent's open questions; consensus files narrowed):
  done in the note at Xapiand:95db7a20d.
- msg-476 (Detent: the rebase is a new small bundle plus seal, one sync; citing the image needs a journal change;
  applied = base covers install activation; measure where t10's stop time goes first): the first three are in
  the note at Xapiand:95db7a20d; the measurement is the four t10 timing jobs above.

- Lead (mid-task, no id): strict jobs now drain the host, p50 about 670 min; submit only if the four runs
  can't give the estimate, put the id in State, don't wait. The four runs can't split the close's publish from the
  workload's (the probe's capture..unlink fields are process-wide), so 261201-090451-1583ab (already queued) stays;
  its id is in State and nothing waits on it. The estimate in (e) is made from the four runs as bounds.

- msg-2 (lead: rebase dropped, 261201-090451-1583ab cancelled, option 2 preferred, gated by (a), with (c)):
  done in the note. (b) is the lazy election NoOp; (e) keeps the rebase's bound as "Why not a rebase". (a)'s
  predicate is now applied_ ≤ published_ ∧ commit ≤ published_: with no rebase, last_effective_ has nothing
  left to decide (a non-lazy NoOp tail checkpoints as today), see Rulings.
- msg-3 (Detent's conditions for option 2, lead's msg-489): (b) cites conditions (1)-(2), the ChangeMembership
  and leader_at_rest dependants, the consensus change and the test list from msg-489; (d) rewritten for a close
  that writes nothing; (c) kept; (e) restates the expected Stop 3 from the skipped-checkpoint runs (0.70-2.1 s
  under load, 0.19-0.27 s quiet, plus one table commit). Chunked-command staging files: not acceptable to wait
  for a first write that may never come; Xapiand's open asks consensus for the deferred NoOp when the recovered
  state holds an earlier-term open chunked command (a driver call in Detent's quest), with the first write as
  the fallback if Detent declines it.

- msg-4 (lead: F1 takes the review's option 2, a deferred ballot; F2 and F3 fixed in the note): F2 and F3 are done
  as below; msg-4's F1 choice was written and then superseded by msg-5 before commit, so the note carries option 1.
- msg-5 (lead, after Detent's msg-490: a deferred ballot is unsound at close; option 1): done. (b) now keeps
  persist-before-act (one ballot sync per open), and the close carries `closed_state()`'s hard state into the
  table record; consensus's `close_store` (worker.h:692) and the journal's `Store::close` (journal.h:359) accept
  batches above the base that hold only that hard state; recovery takes the later of the bundle's and the
  record's. Cites msg-490's references (core.h:332, 340, 342, 686-688, 720, 752, 1129, 1134, 1178, 1197-1209,
  1426, 1515, 1539, 1660, 1738). The deferred ballot is recorded in (b) as considered and unsound, with why.

### Durability review, fix round 1 (reviews/clean-close-durability.md at Xapiand:bd2469859)

- F1 (blocking): fixed in (b), (d), (e) and the files list per msg-5. Class: every batch past the checkpoint
  that keeps a clean group out of the table (the ballot, the election NoOp, a reopen's term record). The NoOp is
  lazy (msg-489), the ballot is superseded by the table record, and a reopen's term record goes out only with a
  first batch, which a read-only use never makes. Tests named in (b): close into the table with the ballot's hard
  state; recovery takes the later hard state (mutant: the bundle's); a log mutation above the base still releases.
- F2 (blocking): the stale check runs in ShardGroup's RoleChanged sink after `caught_up`, against the elected
  term E: stale ⇔ `chunked_term(id) < E`, the very comparison the retiring entry makes (shard_group.cc:247-255,
  451). Proof against shard_group.cc:957-966 (ids take the loop's term), core.h:752-757 (election after Start) and
  core.h:342-345 (a same-process reopen resumes the term, so a live upload keeps its term). Class: term-scoped
  state checked before the election; the other member, `next_chunked_id`, reads the term at proposal, after it.
  Test in the files list: kill -9 mid-upload, reopen, read only, close; files gone.
- F3 (blocking): (c) is limited to Stop 3 after `finish()` (sweep evictions keep per-close commits) and defines
  the five cases: reopen withdraws the staged record; park skips staged groups; another commit writes the staged
  entry open; `commit_closes()` takes only records still staged; a staged entry stays resident (delete or lose
  withdraws it). Test in the files list: deferred close, reopen, acknowledged write, `commit_closes()`, kill -9.
- N1: (e) states the range as shape and leaves the number to A3. N2: strata's consensus pin bump and what it
  brings in are in the files list. N3: (a)'s ack=none row names the persisted record and the release path.

### Durability re-check, fix round 2 (review at Xapiand:14e02966a)

- F1-r (blocking): (b) puts the closed hard state in the manifest and merges it on recovery from any checkpoint
  record that carries it, naming the reopen's write-back (journal.h:609-610) and the log recovery
  (journal.h:617-621); (d) adds the crash row "after a reopen from the table, before the next ballot persists";
  the test list adds that kill with a mutant merging only from the table. Class: every path that restores a
  manifest (the table, the log's checkpoint record, a released group's live records, journal.h:600-621); all go
  through `restore_checkpoint`, where the merge sits.
- N4: strata forwards RoleChanged (group.hh:83) to a host callback; added to strata's file list. Reading
  `driver().state()` after open would race the election, which runs at a Tick after Start (core.h:752-757).

- Lead (resume, no id: fix round 2 on F1-r and N4, cite consensus:b2c59c5 as the landed lazy NoOp, name each
  repository's files): F1-r and N4 were already in the note at Xapiand:fb31d5454 (durability second re-check
  APPROVE, bbff34363). This round, at Xapiand:16cec668f: master merged (4d074d7fb); (b) rewritten on the landed
  form, consensus:b2c59c5 and journal:dbd0dc4 (journal-clean-close: `Store::close(closed, mode)`, `Close::deferred`,
  `Host::commit_closes()`, the staged window), with line cites at those commits; (c) cites the journal's landed
  rules and adds what Xapiand does above them; the chunked check calls `Driver::append_noop` (the no-op Command
  fallback is gone); the files list names what is landed and what each repository still changes, the strata pins
  (consensus deb12f7, journal 9c7e31cd) and what the bump brings in. Reading the landed form found two gaps, now
  (b)'s "What the landed form leaves": the deferred mode never reaches the Store (worker.h:786 calls
  `store_.close(closed)`; `Driver::close` and strata's close take no mode), and a group created and never written
  is still released (driver_close_test.cc:1387-1400 `lazy_created_close`), the F1 class for t10's shape.

- Lead (mid-task, no id, 2026-12-07: short re-check, then build T1; revert any edit to reviews/clean-close-durability.md):
  re-check above. After merging master the branch carries no diff to .campaign/xapiand/reviews/ (`git diff
  master HEAD -- .campaign/xapiand/reviews/` is empty), so nothing to revert. T1 is blocked on its files (below).

- msg-6 (lead's ruling on T1's files: option 3, built ahead; merge cluster before each evidence round; lands after
  cluster; RoleChanged gap named): done. Cluster merged at Xapiand:2cdb75ba3 (cluster head Xapiand:5db141bd1, unmoved
  at the evidence round); T1 builds on it; tests/test_pool.cc and the pins stay outside the file set until cluster
  lands. The RoleChanged gap is the note's (b) item 6, left to strata's forward.
- Lead (mid-task, no id, 2026-12-07: cluster's B51 pin head builds at Xapiand:5db141bd1; T1 backed up at
  refs/probes/clean-close-t1): merged at 2cdb75ba3; build, tests, push and evidence are Next 2-5 (handed off).
- Lead (mid-task, no id, 2026-12-07: option 1 on the pin blocker): cluster does B51's pin move at strata
  7c6f95e2's set (bulk loop owner: Groups, one loop, thread JB); keep T1 here unpushed; merge cluster's building
  pin head when the lead messages. Done: T1 committed at Xapiand:cf44692fd; the journal hands off (Next).
- Lead ruling (mid-task, no id, 2026-12-07; quest Decisions at Xapiand:519dfb37a): option 3 built ahead: merge
  cluster's branch, build T1 there, merge cluster before each evidence round; clean-close lands after cluster and
  gets the files then. RoleChanged gap accepted (hunt row). Done: cluster merged (e1666b313); T1 in progress.
  Before-timing job 261207-093557-96eb5e at Xapiand:d44135cf6 (src identical to 074fa2111 and master f715c04ab:
  `git diff 074fa2111 d44135cf6 -- src CMakeLists.txt harness` is empty).
- Lead (mid-task, no id: third design re-check APPROVES at 16cec668f; fold N5 and N7 before T1): N5, (b)'s
  "What landed after" (consensus 05f7843/ba2ab65 in f6bc278, strata 04e9d330, RFTHARD2 binding the fixed
  configuration), the Status, (c), (d), (e) and the Files list against the new pins; N7, the note names the form:
  `Groups::stop()` after the loops' turns and Drivers end, on the stopping thread with every loop adopted (the
  journal's form; a call on one running loop races the others' tables once a host runs several loops). N6 is
  cluster's.

## (moved) Findings

- CI at Xapiand:edddd2b45 (run 47965238102; 25a342d42 differs only in this journal) fails three tests, all cluster's
  and none touched by clean-close (`git diff 3fa467bb2 HEAD -- tests/test_node.cc tests/cluster src/cluster/server.cc
  src/cluster/rpc_methods.cc` is empty); cluster must fix them before either quest lands:
  1. cluster_server_clusters, test_cluster_node.cc:1418-1419 `members() == 1u`: all three unit jobs here; cluster's
     own CI fails it at 0011827ab, a6348dc8e, 4f0f07d86 and c53579f9d.
  2. cluster_rpc_methods_replicas under TSan, a data race at test_rpc_methods.cc:373 in test_replicas: here and on
     cluster's CI at 0011827ab, a6348dc8e, 4f0f07d86, c53579f9d.
  3. test_node's `test_a_kill_during_create_leaves_the_records_consistent` (B35), "THE RECORDS DIFFER: 25 recorded,
     22 on disk", in "Build + unit + smoke" only; cluster's own CI fails it at a6348dc8e (run 47947381272, TSan), and
     its sibling `test_a_kill_at_each_create_step_is_resumed_by_its_retry` at c53579f9d. A SIGKILLed node never
     reaches Stop 3, where clean-close's deferred closes are the only change.
  The previous handoff named two; the third is test_node's.
- A3's pairs: writing and committing the 70 indexes takes a median 4.44 s (3.85-4.72) at the head against 2.14 s
  (2.02-2.80) at master's source, 2.1× slower, in every pair. clean-close changes only the close path; the head also
  carries cluster's B51 pin move (strata 7c6f95e2's set) and branch, so this is cluster's or the pins' until a
  cluster-only build says otherwise. Not attributed; for the lead.
- The stop after its last request (probe 261208-031003-a25017): 0.93 s the 5 s shutdown retry's tick wait, 0.12-0.14 s
  cluster's `Server::stop()` (head only), 0.16-0.24 s the closes and Stop 4, then the log's finish, which ends 1.00-1.02 s
  after Stop 1 at both commits. The head's extra 0.11 s is cluster's stop; the tick and the log's finish are master's.
  Hunt rows, not this quest's.

t10 at its scale (jobs 261201-074811-e85666, -074814-c701ec, -074817-029df5, -074819-ea4a66; all quiet-invalid,
CPU speed limit): Stop 3's span = Σclose / 8 within 1 s. Under 8 busy loops the close's checkpoint loop is 79-81%
of Σclose; capture + encode + sync_commit + unlink (what a rebase drops) are at most 28% / 23% of it (process-wide
sums). Stop 3 at 360 closes: today 36.2 / 10.2 s; rebase 28.3-36.2 / 8.4-10.2 s; rebase + batching 24.8-32.7 /
7.7-9.5 s; no close checkpoint 2.1 / 0.70 s.


Probes (tests/test_pool.cc `test_probe_clean_close`, `test_probe_many_clean_closes`): index files on faultfs,
its syncs and mutations counted across `pool.finish(); pool.join()`; the journal compared byte for byte. Local runs
at Xapiand:1ac727c34 (RelWithDebInfo, quiet light); job 261201-072553-927204 reruns them.

| Case (one shard) | index syncs | index mutations | journal |
|---|---|---|---|
| written + committed, closed in the same pool | 0 | 0 | table record (groups-f07) rewritten |
| new pool (= new process), reopened and only read | 4 | 5 | 2 new artifacts (a bundle), turn log, table record |
| new pool, reopened, nothing done | 4 | 5 | same |

| 64 shards, 8 partitions | index syncs | wall | per shard |
|---|---|---|---|
| created, half written + committed (half never written) | 64 (2 per unwritten shard) | 227 ms | 3.55 ms |
| new pool, reopened and read | 256 (4 each) | 800 ms | 12.5 ms |
| new pool, reopened, written + committed | 0 | 122 ms | 1.9 ms |

The expensive close is the clean one; the committed one is cheap. Mechanism:

1. Neither ShardEndpoint nor the catalog commits a clean shard: the catalog's shutdown runs the host commit only
   when `index->uncommitted()`, and `commit_blocking` returns when `!modified` (it syncs only a finished merge's
   output). `engine_->dirty()` is not on the close path.
2. The writes come from `close_payload` -> `ShardEndpoint::close_group` -> strata `group::close()` (group.hh:360),
   which checkpoints until the bundle covers the commit index. A group opened without a closed record (every first
   open in a process: `ShardGroups::closed_` is in memory only) elects itself, and consensus's `become_leader`
   appends a NoOp (core.h:1463). The NoOp moves the applied position past the bundle P_b, so `checkpoint_held`
   does not short-circuit (`b.position <= published_`): it syncs the named files, commits strata (the 4 syncs),
   and publishes a bundle into the journal, though nothing of the application changed.
3. Every close, clean or not, then writes the journal's table record: `driver().close` -> journal
   `Host::close_group` -> `close_into_table` -> `commit(groups)` (host.h:545): one table commit per group.

t10: about 70 indexes x 5 shards created in that process, most shards never written (one document per index lands
on one of its 5 shards). Each unwritten shard's close checkpoints its election NoOp, 44 such closes serial per
partition: the per-close cost arm64-flakes measured.

## Doing, 2026-12-17 resume (moved at round 2)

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

## Blocked on, msg-11 options (moved at round 2)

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


## Doing, round 2 (moved 2026-12-17 at round 3)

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

Round 2's Evidence row (cancelled by the lead at 24c0e926d, 2026-12-17): 045900-cff88d, 045904-6b094b, 045908-4495c1, 045915-b2c315, 045923-f72c24, 045931-55cc62, 045936-d09782, 045941-f44ade, 045945-1ed643, 045948-0755bd, 045953-8b6474, 045957-1bd6e2; mutants Xapiand:8bc01918c (d1), Xapiand:6f5da6708 (d2).

Behavior for the lead (round 2, answered by the lead's ruling of 2026-12-17): a SIGTERM during the cluster's admission exited 78 under D1's rule; the lead ruled it a stop (exit 0, logged as the stop).

## (moved) Round 3 Doing, items 1-3 (2026-12-17)

1. start_cluster: an exception while a SIGINT or SIGTERM was asked (`shutdown_signals != 0`) and no status is held
   is the stop's abort (`ServerOptions::stopping` ended the join or the admission wait): it logs "cluster: stopped
   before admission" at notice and throws a file-local `StoppedBeforeAdmission`, which run() catches with no
   status, so the join runs and main returns 0. A failure with no stop asked still logs L_CRIT and exits 78.

2. D1's deterministic trigger: none exists outside the process (every status a CLI test can raise comes before the
   loop, or in a few-ms window). tests/test_clean_close_status.cc (auto-registered by the tests/test_*.cc glob) runs a
   node in its process, holds a read pin so the join waits in Stop 3 (`database_pool->finishing()` says the loop has
   ended), then calls what the signal handler calls: a status (sig_exit(-69)) over the pending SIGTERM, then
   SIGUSR1 and a second status (-78); atom_sig keeps -69 at each step and run() throws 69. No production hook.

3. The exit test's term case checks the new rule: exit 0, "cluster: stopped before admission", no "stopped while
   waiting for admission" line, Stop 2-4 once and in order before main's last line.


## (moved) Findings, 2026-12-17

- A3's pairs: writing and committing the 70 indexes takes a median 4.44 s (3.85-4.72) at the head against 2.14 s
  (2.02-2.80) at master's source of 2026-12-07, 2.1x slower in every pair; clean-close changes only the close path,
  so this is cluster's or the pins' until a cluster-only build says otherwise. Not attributed; for the lead.
- The stop after its last request (probe 261208-031003-a25017): 0.93 s the shutdown retry's tick wait, 0.12-0.14 s
  cluster's `Server::stop()`, 0.16-0.24 s the closes and Stop 4, then the log's finish (1.00-1.02 s after Stop 1 at
  both commits). Hunt rows, not this quest's.

## (moved) Next, round 3 (2026-12-17)

1. When the round-3 jobs end (Evidence, "At round 3"): fill the rows. The status test passes at the head and fails at
   d1-exit and store; the exit test passes at the head and fails at term (term exits 78) and d2 ("still alive").
2. CI at Xapiand:df421a27e (full SHA df421a27ecefee07ee116ef0f4373337240f3649), polled at 240 s or more: separate
   master's cluster load flakes (hunt.md 2026-12-17 rows) from this quest's failures. Run 50062442070, queued at
   05:23 (host load 33 on 16 CPUs): the round's jobs exceed 40 min, so this session ended on them.
3. A void (timeout under host load) gets one `campaign job rerun`; a failure is investigated at master first.
4. The lead sends the design reviewer a re-check of main.cc and manager.cc after this round.


## (moved) Rulings, T1 (2026-12-17)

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
