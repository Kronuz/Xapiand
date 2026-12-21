# clean-close: journal

State: ready for review (lead, 2026-12-21): D222 evidence round done at d8d72c8fb; A1/A2 261217-103801-bf41d0 and fails-without 261217-103916-9631e6; A3 stop runs 8 of 9 (one unexplained, output lost). Next: the design re-check of D222.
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

0. D222 evidence-only round (2026-12-17): master merged (campaign files only, Xapiand:748d6e196, pushed); jobs in
   Evidence, "D222 round". When they end: fill the rows with results; the lead lands. Items 1-4 below are superseded
   by D222 (the flood leaves this quest).
1. Flood attribution: when 73de5c and the six pairs end, read each run's "A3 flood" lines (~/.scratch/campaign/jobs/
   <id>/a1/log): status, body, time, load. Sources: "The server is busy" (search_views.cc:4067, demoted >= 256),
   "The request was cancelled" (search_views.cc:4188), errc not_available/busy/reopen (http_utils.h:72-75, e.g. the
   catalog's busy, pool.h:577's readers), cluster unknown (cluster/server.cc:709, place_index while the root is
   unknown). Before only, or both: a master load flake: write the hunt row here (source, rate per side) and rule
   whether lua_bounds' flood check belongs in A3 (A3 is the stop). After only: find it in the change, fix with a
   fails-without test, rerun A1-A3, and add the lead's D4 ruling to the note's (c) (a second signal during a status
   stop's join abandons it with 75).
2. Round 3's rows (Evidence, "At round 3"): the status test passes at the head and fails at d1-exit and store; the
   exit test passes at the head and fails at term (exits 78) and d2 ("still alive"). A1/A2 plain now 5030ef.
3. CI run 50062442070 at Xapiand:df421a27e: separate master's cluster load flakes (hunt.md 2026-12-17) from this
   quest's. Not pushed since: 4ff4ef190 changes only tests/test_clean_close_t10.sh (no CI runs it), and a push
   would cancel that run. Push once it ends.
4. A void (timeout under host load) gets one `campaign job rerun`; a failure is investigated at master first.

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

- Older findings (A3's 2.1x slower index writes, the stop's tail after its last request): history file.
- CI at Xapiand:edddd2b45 failed three cluster tests (history file); recheck at the merged head.
- For the lead (not this quest's files' behavior to change): `o.stopping` and `is_detaching()` read `atom_sig != 0`,
  and signal_sig stores SIGUSR1/SIGINFO there too, never cleared: a SIGUSR1 dump request during the admission aborts
  it (still logged L_CRIT, 78: no SIGINT/SIGTERM was asked), and after a dump `is_detaching()` stays true. The
  stop's predicate is `shutdown_signals != 0 || atom_sig < 0`. A hunt row; not fixed here (it changes the dump's
  effect on a running node).

## Blocked on

Nothing. msg-11 is the lead's root-close-deadline quest (Xapiand:0e0062dec); the history file keeps the options.

## Evidence

D222 round (journal Xapiand:8b54f64ac, code fdf5f0215 plus master's campaign files): A1/A2 the four cases plain
261217-103801-bf41d0; A2 fails-without (strata's checkpoint loop skipped) 261217-103916-9631e6, fresh since 1e5975's
inputs changed; A3 exit test 261217-103805-c68f52, status test 261217-103810-0d0b77; t10 ASan build
261217-103817-cb3f0a, then SCENARIO=stop x6 at light: 261217-103829-b50567, 261217-103833-b9e651, 261217-103900-2e6b79,
261217-103904-d3e151, 261217-103908-a2d4a7, 261217-103911-22f3f1. Round 3's and the attribution jobs below are superseded.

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
| A1 | D222 round (head after merging master, code fdf5f0215): the four cases plain (pending, below). Before: 261216-151631-14bbbd (plain, the four cases, replaces 261207-174418-8040c9); 261207-142529-df6732 (fails-without at the mutant Xapiand:65ee857e9: 10 checks fail, the journal changes at the close and stop() commits 0) |
| A2 | D222 round: the four cases plain and the fails-without (strata's checkpoint loop skipped) at the head (pending, below). Before: 261216-151631-14bbbd (plain, replaces 261207-174418-8040c9); 261207-174442-5c2795 (fails-without: `test_a_dirty_close_keeps_its_state_through_a_kill` fails 11 of 49 checks) |
| A3 | (D222: the stop bound) D222 round at the head: `SCENARIO=stop` runs at d8d72c8fb (ASan, light): 8 of 9 exit 0 inside the 35 s bound. Wrapper runs 261217-103829-b50567, 261217-103833-b9e651, 261217-103904-d3e151, 261217-103908-a2d4a7, 261217-103911-22f3f1 pass; 261217-103900-2e6b79 failed with its cause unknown (the wrapper deletes a failed run's output when no line matches its grep; hunt row); direct runs of tests/test_clean_close_stop.py keeping output 261221-125007-95bb51, 261221-125008-7ec61e, 261221-125009-77df71 pass (node exits 0 in 26.2 s, about 2 s after the in-flight PUT). Exit test 261217-103805-c68f52 and status test 261217-103810-0d0b77 pass. Fails-without at round 3 (code-identical mutants): exit test at clean-close-term 261217-052133-9525c0 and clean-close-d2 261217-052136-0b4b86; status test at clean-close-d1-exit 261217-052139-4cf7dc and clean-close-store 261217-052142-3edaa0. Timing before/after: five strict Release stop pairs at Xapiand:25a342d42 against Xapiand:d44135cf6 (261207-222401-2fd30a, 261207-222403-a5b645, 261207-222404-84e0ab, 261207-222406-e40b00, 261207-222408-f70cc4): Stop 3 0.213 s median before against Stop 3 0.039 + Stop 4 0.114 s after; graceful stop 26.0-26.2 s at both. t10 under the flood is arm64-flakes' A2 (D222; attribution: base 2/6, head 1/6) |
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

- T1's rulings (the job shapes, the probes, (a)-(c), the pins, commit_closes in Groups::stop, A2's observation): history
  file, "(moved) Rulings, T1".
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

