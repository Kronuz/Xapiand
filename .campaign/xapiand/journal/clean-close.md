# clean-close: journal

State: waiting on jobs 261217-062340-73de5c 261217-062349-7ed79e 261217-062354-c1f63e 261217-062356-e45bad 261217-062358-19c4c9 261217-062404-8c0de1 261217-062406-e162fc 261217-062454-5030ef 261217-052114-1e5975 261217-052127-6a0a40 261217-052130-336ad9 261217-052133-9525c0 261217-052136-0b4b86 261217-052139-4cf7dc 261217-052142-3edaa0
Quest: .campaign/xapiand/quests/clean-close.md (the lead's; never edit it)
History: clean-close.history.md (older Doing, Next, re-check, review rounds, Messages texts, diagnosis tables)

## Doing

2026-12-17, attribution (lead): t10's flood check failed 2 of 6 at Xapiand:b66b808cf before the SIGTERM
(261217-052150-2425bf every flood PUT 503; 261217-052200-eb61d9 [400, 503]); the stop passed 6 of 6.
1. Reading: the head's source diff against its merge base Xapiand:64cfeb1e5 (master at the last merge) touches
   only the close and exit paths (shard.cc close_group's mode when finishing(), pool.h finishing(), Groups::stop,
   manager.cc/main.cc signal and run()); nothing a request before the SIGTERM runs. The jobs decide, not this.
2. Xapiand:4ff4ef190: t10's harness patch prints each non-400 flood answer (status, body, time, client), the load
   average, and the node log's 503/busy/reject/demotion lines ("A3 flood" lines).
3. Pairs, interleaved, light, bench slot, ASan: before = Xapiand:64cfeb1e5 (ref-base; not d44135cf6, which
   predates cluster), after = the head; 6 pairs, order alternating (FIRST).

Round 3 (code Xapiand:df421a27e): items 1-3 in the history file; item 4:
4. Local (quiet light, RelWithDebInfo): status test 10 of 10 checks; exit test port 69, term 0, name 78, dump ok. The
   d1-exit mutant fails the status test at its last check (run() returns 0, not 69).
   Mutants (refs/mutants/*, each the head plus one revert): clean-close-d1-exit Xapiand:94307623c (run() reads the
   status before the join), clean-close-store Xapiand:2079bd1b8 (store_sig a plain store), clean-close-term
   Xapiand:6f5d14e43 (a stop during the admission fails with 78), clean-close-d2 Xapiand:319f3a7aa (no ManagerScope).
   Class (unchanged): a stop ends with one join on the main thread, and the process exits with the first status
   raised; a stop's own abort raises none. Sites as in round 2, plus start_cluster's catch (term case).

## Next (for whoever resumes)

1. When the round-3 jobs end (Evidence, "At round 3"): fill the rows. The status test passes at the head and fails at
   d1-exit and store; the exit test passes at the head and fails at term (term exits 78) and d2 ("still alive").
2. CI at Xapiand:df421a27e (full SHA df421a27ecefee07ee116ef0f4373337240f3649), polled at 240 s or more: separate
   master's cluster load flakes (hunt.md 2026-12-17 rows) from this quest's failures. Run 50062442070, queued at
   05:23 (host load 33 on 16 CPUs): the round's jobs exceed 40 min, so this session ended on them.
3. A void (timeout under host load) gets one `campaign job rerun`; a failure is investigated at master first.
4. The lead sends the design reviewer a re-check of main.cc and manager.cc after this round.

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
- For the lead (not this quest's files' behavior to change): `o.stopping` and `is_detaching()` read `atom_sig != 0`,
  and signal_sig stores SIGUSR1/SIGINFO there too, never cleared: a SIGUSR1 dump request during the admission aborts
  it (still logged L_CRIT, 78: no SIGINT/SIGTERM was asked), and after a dump `is_detaching()` stays true. The
  stop's predicate is `shutdown_signals != 0 || atom_sig < 0`. A hunt row; not fixed here (it changes the dump's
  effect on a running node).

## Blocked on

Nothing. msg-11 is the lead's root-close-deadline quest (Xapiand:0e0062dec); the history file keeps the options.

## Evidence

At round 3 (journal Xapiand:b66b808cf, code Xapiand:df421a27e, pushed): A1/A2 plain 261217-052059-22660a (whole
build); A2 fails-without 261217-052114-1e5975 (strata's checkpoint loop skipped); the exit test plain
261217-052127-6a0a40, fails-without at clean-close-term 261217-052133-9525c0 and clean-close-d2 261217-052136-0b4b86;
the status test (D1) plain 261217-052130-336ad9, fails-without at clean-close-d1-exit 261217-052139-4cf7dc and
clean-close-store 261217-052142-3edaa0; A3 t10 build 261217-052148-547e92, then t10_lua_asan x6 at light:
261217-052150-2425bf, 261217-052152-fef351, 261217-052154-e700e7, 261217-052156-a19d0e, 261217-052158-868410,
261217-052200-eb61d9. Gate: build-test is CI's ('Build + unit + smoke') at the pushed head.
Void by my mistake, for the lead to cancel (lead's rule: I cancel nothing): 261217-052101-ea079d, the A2 mutant job
submitted with --env BUILD_ONLY=1, which makes its run only build; 1e5975 replaces it.

Attribution of t10's flood 503 (journal Xapiand:29f654f7d, harness patch Xapiand:4ff4ef190): build 261217-062340-73de5c
(ASan, ref-base at the merge base Xapiand:64cfeb1e5 and the head), then pairs at light (before = 64cfeb1e5, after =
the head; --for A3 by the after run): 261217-062349-7ed79e (before first), 261217-062354-c1f63e (after first),
261217-062356-e45bad, 261217-062358-19c4c9, 261217-062404-8c0de1, 261217-062406-e162fc (alternating). A1/A2 plain
again at 29f654f7d: 261217-062454-5030ef (22660a passed at b66b808cf; t10.sh's change made it "ran other code").

| Criterion | Evidence |
|---|---|
| A1 | pending at round 3: 261217-052059-22660a (plain). Before the merge: 261207-174418-8040c9 (plain, the four cases, passes at Xapiand:36871b732); 261207-142529-df6732 (fails-without at the mutant Xapiand:65ee857e9: 10 checks fail, the journal changes at the close and stop() commits 0) |
| A2 | pending at round 3: 261217-052059-22660a (plain), 261217-052114-1e5975 (fails-without). Before the merge: 261207-174418-8040c9 (plain, passes); 261207-174442-5c2795 (fails-without, strata's close loop skipped: `test_a_dirty_close_keeps_its_state_through_a_kill` fails 11 of 49 checks) |
| A3 | pending at round 3 (t10_lua_asan x6, light, after build 261217-052148-547e92): 261217-052150-2425bf, 261217-052152-fef351, 261217-052154-e700e7, 261217-052156-a19d0e, 261217-052158-868410, 261217-052200-eb61d9; the stop's exit: 261217-052127-6a0a40, 261217-052130-336ad9 (plain), 9525c0, 0b4b86, 4cf7dc, 3edaa0 (fails-without). Before the merge: stop scenario, five strict Release pairs at Xapiand:25a342d42 against Xapiand:d44135cf6 (master's src), alternating order, all exit 0 at both: 261207-222401-2fd30a, 261207-222403-a5b645, 261207-222404-84e0ab, 261207-222406-e40b00, 261207-222408-f70cc4. Stop 3 0.213 s median (0.210-0.222) before against Stop 3 0.039 (0.037-0.042) + Stop 4 0.114 (0.111-0.116) s after; the PUT's answer to exit 1.896 (1.887-1.905) before against 2.010 (2.002-2.024) after; graceful stop 26.0-26.2 s at both, 24 s of it the PUT's body. t10 as arm64-flakes runs it (t10_lua_asan, light, its level there): passes 6 of 6 at the head, 261208-020111-6ea45a, 261208-020114-47d00d, 261208-020116-aeb648, 261208-020119-53fccd, 261208-020122-b109c6, 261208-020125-35f5f7 (exit 0 in 26.3-26.8 s; Stop 3 0.067-0.131 s + Stop 4 0.143-0.366 s), and once at d44135cf6, 261208-020128-8b2f6a (exit 0 in 27.5 s; Stop 3 1.387 s). Void, not failed: every strict or exclusive t10 run (CPU speed limit on this Intel host: 0fa653, 824946, fbdb3f, 05fa5a, dc404f, 7be54e, 6177a8, 187461) |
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
- Round 3: "the stop caused the abort" is read as a SIGINT or SIGTERM asked (`shutdown_signals != 0`) with no status
  held, not by matching the exception's text: server.cc (outside the set) throws plain runtime_errors exactly when
  `stopping()` holds. Any start failure after such a stop exits 0 (the stop came first); a held status still wins.
- Round 3: a status raised after a pending SIGTERM still replaces it (store_sig unchanged): only the stop's own
  abort raises none. The status test checks this (sig_exit(-69) over SIGTERM -> 69).
- Round 3: D1's test runs a node in process (a pin holds Stop 3) instead of a unit test of store_sig alone: store_sig
  is file-static in manager.cc (a header for it is outside the set), and the in-process run covers run()'s read
  after the join too. It reaches only public members (signal_sig, sig_exit, atom_sig, database_pool->finishing()).
- Round 2: the A1/A2 targeted job (270888's shape) and the t10 base build (b5bbcc's) are not resubmitted: the
  whole-build job covers the same four cases, and no run of the six uses the base build.

