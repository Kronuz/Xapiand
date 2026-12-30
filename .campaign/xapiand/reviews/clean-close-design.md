# clean-close review: design

Commit: Xapiand:4581f347a
Verdict: APPROVE pending 261217-040505-f8a269 261217-040508-3881bc
Date: 2026-12-17

Scope: the converge ruling (Xapiand:aa402d0ed): no finding was open, the design was APPROVED at 16cec668f, the
durability review was accepted at 7a88800e2, and the quest waits only on `after=cluster`. This review asks whether
the code at the head implements that ruling as one mechanism or still fixes instances. I read the quest's net diff
against the master it merged (`git diff 64cfeb1e5 4581f347a`, 11 files), its delta since 7a88800e2, the journal,
and docs/mechanisms/clean-close.md. Against 7a88800e2, the quest's own source delta is only msg-10's fix
(Xapiand:e013363a1, src/manager.cc). Everything else in `git log 7a88800e2..4581f347a` came from merging master.
cluster has landed, and the strata pin moved 7c6f95e2 → 85c64fba, which touches only placement and root records
(strata `git diff --stat`), not the group close.

## Evidence I relied on

- The durability rounds up to 7a88800e2 (reviews/clean-close-durability.md): F1-F3, the close paths and Stop 4's
  ordering. At the head the predicate and the mode code are byte-identical to those rounds (the diff-of-diffs
  above).
- The msg-10 test jobs at the head are queued: 261217-040505-f8a269 (plain) and 261217-040508-3881bc (must fail at
  the mutant Xapiand:513e7787c). The verdict is pending on them. The rest of the head's evidence (A1/A2 reruns, t10)
  belongs to the durability re-check and to A3. CI at 4581f347a (run 50048633808, including the TSan unit tests
  that found msg-10) is queued and is a landing gate.

## What I checked myself

No probe was run: reading settled each question, and the jobs that would settle the rest are already queued.
`.scratch/xapiand/review-clean-close-design/` holds the two diff captures (`old.diff` = 3fa467bb2..7a88800e2,
`new.diff` = 64cfeb1e5..4581f347a, both `-- src`).

- One mechanism, one decision point. The question "is this close staged?" is answered in one place:
  `close_group` passes `Close::deferred` exactly when `database_pool.finishing()` (shard.cc:496, pool.h:800).
  Staged closes are committed in one place, `Groups::stop` (groups.cc:438-446), in one table commit, and that runs
  from one caller, Stop 4 (manager.cc:1664-1673). The clean predicate is strata's close (applied ≤ published), not
  a Xapiand-side check. The mode travels per call through journal's own API, not through a host-wide switch, as the
  journal's "Rulings" entry says. No close path is special-cased. A sweep close after `finish()` stages and Stop 4
  commits it. `refuse_opened_group` (shard.cc:461) closes now on an open's failure, as the note's (b) says. The
  membership root's group closes (membership_root.cc:1267, 1408) are the root's, not index shards. Their stop bound
  is msg-11's, which is quest root-close-deadline.
- The pins at the head: the strata move did not reach the group close. Journal a2f10bf's `adopt_loop` and
  `commit_closes` (host.h:125, 330) are unchanged since the durability round.
- msg-10 as a class, not an instance. The journal names the class ("the manager's join completes on the main
  thread before main returns") and six sites. Both of run()'s catches now go through one routine,
  `join_with_status` (manager.cc:1094-1103). The Stop 3 throw that ended the join early and left the rest to the
  atexit handler is gone (it sat in join()'s Stop 3 loop, after the 10 ms `database_pool->join`). The dump and restore paths already join explicitly
  (main.cc:873-880, 911-918). The fix is the class's, but it leaves two shapes where one would do. See D1 and D2.
- The note's (c) gains the status stop, and its Files list names the exit test. The note matches the code.

## Findings

| ID | Blocking | Kind | Introduced | Finding | Evidence | Fix | Class | Regression |
|---|---|---|---|---|---|---|---|---|
| D1 | no | defect | this branch | run() exits two ways. The catches use `join_with_status`. The normal path (manager.cc:1129-1135) calls `shutdown_sig(0)` then `join()` and never rereads the status. A status raised during that join is therefore dropped. Here is how one arises: a task the join's drains resume (drain_control at manager.cc:1534 and 1584) fails, for example the node setup after a SIGTERM during `register_indexes` (which returns on `atom_sig != 0`, manager.cc:1306) followed by a taken HTTP port. `control_task_failed` (manager.cc:1009-1012) then sets `atom_sig = -69`. The removed Stop 3 check was the only reader of that value after the loop. Now run() returns, server() resets the manager, and main exits 0 right after logging "The node setup failed: ending the process with status 69". No data is at stake: the stop closes everything first. | manager.cc:1129-1135, 1009-1012, 1306; e013363a1 removed the Stop 3 reader | One exit routine on every path: join, then throw the status if `atom_sig` is negative after the join (the catches' captured status first). The normal path then calls the same routine. Owner's or lead's call: exiting 0 after a SIGTERM is defensible, but the log says 69. | a status stop ends with its status | msg-10 (e013363a1) |
| D2 | no | gap | main | The invariant still has a second site. `cleanup_manager` (main.cc:934-950) still calls `join()` at exit, after the main thread's thread-locals are destroyed. It does nothing only because every completed join resets `database_pool` (manager.cc:1656, checked at 1491). It decides `_Exit` from `atom_sig`, which any later signal overwrites (manager.cc:731: SIGTERM, SIGINT, SIGUSR1, SIGINFO). So if a signal lands in a status stop between Stop 3's wait and the exit, `_Exit` is skipped and `_manager`'s static destructor runs `~XapiandManager` in msg-10's order. By reading, it joins nothing and destroys only frames the join already destroyed (manager.cc:1602-1603). This was not run under TSan. | main.cc:934-950; manager.cc:731, 1491, 1656; main.cc:835-845 (server() resets the manager only when run() returns) | The design that ends the class: server() destroys the manager on the main thread on every path (a guard around `run()`, as dump and restore do), and `cleanup_manager` only maps a manager still alive to `_Exit`. A hunt row. | the manager's join completes on the main thread before main returns | "" |
| D3 | no | gap | this branch | tests/test_clean_close_exit.py takes only the first occurrence of each Stop line (`text.find`, lines 70-72). A join re-entered by the atexit handler after main's last line, which is what the removed Stop 3 throw caused once the pool's join took more than one 10 ms slice, would log its Stop lines a second time after "Removing the pid file." and still pass. In neither case is an index open, so Stop 3's wait does not iterate, and the throw's removal has no fails-without. | test_clean_close_exit.py:70-72; manager.cc:1613-1627 | Check that no Stop line follows main's last line (`rfind`), and that the join's end ("Stop 4: the journal host" when the cluster started, or "Server ended!" at -vv) comes before it. Optional. | the manager's join completes on the main thread before main returns | msg-10 (e013363a1) |

The clean close is one mechanism, with one decision point, one commit point and one caller. It is not a set of
instance fixes. msg-10's fix is a class fix. D1 and D2 are the two places where it stops short of one shape. Neither
loses data or reorders a close. D1 is the only behavior this branch changed, and the lead or owner can keep it.

## Not run

- No TSan run of the exit order (D2's late-signal path). CI's TSan unit tests at 4581f347a are queued, and the exit
  test runs as a plain job (f8a269), not under TSan.
- D1's trigger (a SIGTERM during `register_indexes`, then a taken port) was not run. It was read from the code.
- A3's t10 runs at the head are not this lens.

## Re-check at Xapiand:df421a27e

Commit: Xapiand:df421a27e
Verdict: APPROVE pending 261217-052127-6a0a40 261217-052130-336ad9 261217-052133-9525c0 261217-052136-0b4b86 261217-052139-4cf7dc 261217-052142-3edaa0
Date: 2026-12-17

Scope: the diff since 4581f347a in src, tests and docs (24c0e926d, then df421a27e): src/manager.cc, src/main.cc,
tests/test_clean_close_exit.py, the new tests/test_clean_close_status.cc, and the note's (c). The worktree head
397a05a74 changes only the journal after df421a27e. I read the four mutants against df421a27e
(refs/mutants/clean-close-{d1-exit,store,term,d2}). Each reverts exactly one site: the read after the join, the
first-status store, the admission predicate, and ManagerScope.

### Evidence I relied on

- None has run yet. All six jobs at the code df421a27e (journal b66b808cf) are queued, and the verdict is pending on
  them: the exit test 6a0a40 and its fails-without at clean-close-term (9525c0) and clean-close-d2 (0b4b86); the
  status test 336ad9 and its fails-without at clean-close-d1-exit (4cf7dc) and clean-close-store (3edaa0).
- I read each mutant against its test. d1-exit reads the status before the join, so run() returns 0 and
  `CHECK_EQ(ended, EX_UNAVAILABLE)` fails. store goes back to last-write-wins, so the SIGUSR1 replaces the status
  and the check after it fails. term exits 78 and never logs ADMISSION_STOPPED. d2 resets only the local copy in
  dump and leaves the static alive when run() throws, so cleanup_manager prints ALIVE.
- CI run 50062442070 at the pushed head is in progress, and it is a landing gate. The root CMakeLists.txt:1888 GLOB
  builds tests/test_clean_close_status.cc as a unit test, so CI's TSan unit tests run run()'s one exit and the
  manager's teardown under TSan.

### What I checked myself

I ran no probe: reading settled each question, and the queued jobs and CI cover what a run must show.

- **One store.** Every write to `atom_sig` goes through `store_sig` (manager.cc:723-730). The callers are
  signal_sig at 749, shutdown_sig's status write at 930 and its insistence write at 945, and run()'s two catches at
  1142 and 1145. Outside the constructor nothing else writes it (grep over src). sig_handler's catch is gone because
  signal_sig cannot throw. The CAS loop is lock-free and exits as soon as it sees a held status, so it is safe in a
  signal handler.
- **One join.** run() (1106-1158) sends the normal path, `StoppedBeforeAdmission`, `SystemExit` and `catch(...)`
  to a single `join()` at 1150. It then throws the status `atom_sig` holds, which it reads after the join.
  - The D1 trigger is a setup that fails inside the join's drains. `control_task_failed` → `shutdown_sig(-69)`
    stores the status first. Because the loop is not running, it then throws SystemExit. Tasks::counted catches
    that throw and logs it (control_plane.h:86-93), and run() reads 69 after the join.
  - A status raised by the main thread's `shutdown_checks` (sync_wait in `shutdown_sig(0, false)`) reaches run()'s
    SystemExit catch. That catch's store is a no-op once a status is held.
- **One exit.**
  - The process ends with the status `atom_sig` holds, except on three deliberate `_Exit` paths:
    1. An abandoned join (1654).
    2. AdmissionRefused (1237, master's).
    3. cleanup_manager.
  - `XapiandManager::make` has three callers, and each holds a ManagerScope that is declared before `make`
    (main.cc:849, 876, 907). So the static is null at exit on every path that returns through main, including a
    throw from `make`'s `init()`.
  - cleanup_manager (940-947) no longer joins. It only `_Exit`s a manager that is still alive, so no coroutine
    resumes from atexit, and `~XapiandManager` never runs as a static destructor.
- **Admission rule.** start_cluster's `std::exception` catch (1238-1246) reads "a SIGINT or SIGTERM was asked and no
  status is held". In that case it logs "cluster: stopped before admission" at notice and run() joins with no
  status, so the exit is 0. Otherwise it is L_CRIT and 78.
  - The only std::exceptions that `stopping()` produces are server.cc's two runtime_errors: "stopped while joining"
    (server.cc:769-770, in the constructor) and "stopped while waiting for admission" (300-301).
  - AdmissionRefused, NameTaken and LayoutRefused are caught first and keep their statuses.
  - A status raised by `on_refused` makes `atom_sig < 0`, so it wins over a pending SIGTERM.
  - The ruling is implemented as stated.
- **A status after a pending SIGTERM.** `store_sig` replaces any value ≥ 0, so a status raised after a pending
  SIGTERM wins. The status test checks this in process: SIGTERM, then -69, then SIGUSR1, then -78 exits 69.
- **The dump-request hunt row.** The change does not make it worse.
  - `o.stopping` and `is_detaching()` are unchanged.
  - A SIGUSR1 alone during the admission still fails the start with 78, because `shutdown_signals` is 0.
  - A SIGUSR1 after a SIGTERM now reads as the stop: exit 0, the ruling.
  - New: a dump request can no longer erase a held status.
  - The one narrowing: once a status is held, SIGUSR1 prints no dump. The loop is breaking at that point, and the
    reader is cancelled during the join.
- **D1, D2 and D3 closure.** Each site in the journal's class list (history, round 2 item 4) has a test or a
  mutant: run()'s read (d1-exit, status test), store_sig (store), server() and dump (d2, the exit test's ALIVE
  detector), and the admission rule (term). D3: the exit test counts each of Stop 2-4 exactly once, in order, before
  main's last line, and checks the exit code (69, 0, 78).

### Findings

| ID | Blocking | Kind | Introduced | Finding | Evidence | Fix | Class | Regression |
|---|---|---|---|---|---|---|---|---|
| D1 | no | defect | this branch | Closed. run() has one join and reads the status after it. A status raised during the join is the exit. | manager.cc:1147-1157; status test; mutant clean-close-d1-exit (4cf7dc) | - | a status stop ends with its status | msg-10 (e013363a1) |
| D2 | no | gap | main | Closed. ManagerScope joins and destroys the manager on the main thread for server(), dump and restore. cleanup_manager only `_Exit`s a live manager, and says so. | main.cc:823-835, 849, 876, 907, 940-947; mutant clean-close-d2 (0b4b86) | - | the manager's join completes on the main thread before main returns | "" |
| D3 | no | gap | this branch | Closed. The exit test checks the exit code and that Stop 2-4 are each logged once, in order, before main's last line, with no live manager at exit. | test_clean_close_exit.py check() | - | the manager's join completes on the main thread before main returns | msg-10 (e013363a1) |
| D4 | no | nit | this branch | A second SIGINT or SIGTERM during a status stop's join abandons the stop, and the process exits through `_Exit(EX_TEMPFAIL)`: 75, not the held status. The note's "the first status raised" reads as if no later signal can change the exit code, but this one does. The status is logged at L_CRIT, so it is not silent. | manager.cc:1506-1507, 1630, 1648-1654 | Say in (c) that an abandoned stop exits 75 over any held status, or `_Exit` with the held status. Owner's call; keeping 75 is defensible, since it says "abandoned". | a status stop ends with its status | "" |
| D5 | no | nit | this branch | `join()` has no exception contract. If a throw leaves run()'s join (1150, outside the try): (1) the exception, not the held status, becomes the exit (main.cc:1168-1173: 70); (2) `erase_retired` is skipped; (3) ManagerScope's destructor starts the half-done join over from the top, and `~XapiandManager` starts it a third time. Before this change cleanup_manager re-joined at exit on freed thread-locals, so this is strictly better. I found no callee that throws on the main thread in practice. No data is at stake: the journal replays. | manager.cc:1150; main.cc:827-835; pool.cc:2204 | Optional: catch around run()'s join, store EX_SOFTWARE, and let ManagerScope only destroy; or state that a throwing join is a bug. | the manager's join completes on the main thread before main returns | "" |
| D6 | no | gap | main | sig_handler calls `exit(EX_SOFTWARE)` from the handler when the manager is gone or deinited (main.cc:254-261). A SIGTERM between ManagerScope's reset and main's return, or during `~XapiandManager`, therefore exits 70 over a held status and runs static destructors while main is still running. The status path now has the same window the graceful path always had: master's server() reset too. Everything is closed by then. | main.cc:254-261, 834 | A hunt row: once the manager is gone, a signal only records itself, or `_Exit`s with the status main will return. | the manager's join completes on the main thread before main returns | "" |

No finding blocks. D6 is master's and goes as a hunt candidate.

Non-blocking notes:
- The term case depends on the SIGTERM landing between "founded cluster" and the admission. The port is taken, so
  a late SIGTERM exits 69 and fails the case. The journal reports 3 of 3 locally, and 6a0a40 is one more run. If it
  ever flakes, a hook that holds the admission open would make it deterministic.
- The exit test has no restore case. By reading, restore has dump's shape (main.cc:907-920).

### Not run

- No local TSan run of the exit order. CI 50062442070's TSan unit tests (including test_clean_close_status) are the
  gate, and the exit test's cases run only as plain jobs.
- No run of D4 or D5. D4 is certain by reading. D5 has no known trigger.

## Confirmation at Xapiand:fdf5f0215

Commit: Xapiand:fdf5f0215
Verdict: APPROVE
Date: 2026-12-17

Every job the last verdict was pending on has ended as expected. I read each record's exit file and log under
~/.scratch/campaign/jobs/<id>/a1. The passing jobs ran at b66b808cf, whose diff from df421a27e is the journal alone.
Each mutant is one commit whose parent is df421a27e, and it changes the one site its test targets.

| Job | Commit | Expected | Seen |
|---|---|---|---|
| 261217-052127-6a0a40 | b66b808cf | the exit test passes | exit 0; ok for port (69), term (0), name (78), dump (70) |
| 261217-052130-336ad9 | b66b808cf | the status test passes | exit 0; "OK: 10 checks passed", no FAIL line |
| 261217-052133-9525c0 | 6f5d14e43 (clean-close-term) | term fails | exit 1; "FAIL: term: ... exits 78, not 0; no 'cluster: stopped before admission' line"; the other three cases ok |
| 261217-052136-0b4b86 | 319f3a7aa (clean-close-d2) | the manager is alive at exit | exit 1; "FAIL: port/name/dump: the manager is alive at exit" (term ok, since a graceful stop resets) |
| 261217-052139-4cf7dc | 94307623c (clean-close-d1-exit) | the status read before the join is lost | exit 1; "FAIL test_clean_close_status.cc:139: CHECK(ended.load() == 69)" |
| 261217-052142-3edaa0 | 2079bd1b8 (clean-close-store) | a later write replaces the status | exit 1; FAIL at :127 and :129 (`atom_sig == -69`) and at :139 |

The diff from df421a27e to fdf5f0215 does not touch what I reviewed. src, docs, the exit test, the status test and
test_pool.cc are byte-identical (`git diff --quiet`). Besides the journal, two files changed:
- tests/test_clean_close_t10.sh: it adds prints for A3's flood answers to the lua_bounds.py patch and raises the
  log grep to 48 lines. That is A3's harness, which is not this lens.
- harness/async_allowlist.tsv: the src/main.cc file row goes from 25 to 26. The extra hit is cleanup_manager's
  `::write(STDERR_FILENO, ...)` (main.cc:943), the at-exit note D2 reviewed. It runs at exit, never on a reactor.

CI run 50075628456 at fdf5f0215 is green in all six jobs, including its async_check --strict step in "Build + unit +
smoke", and its "Unit tests under TSan" run test_clean_close_status. D1-D3 stay closed, and D4-D6 hold as
non-blocking. No new finding.

## Re-check of D222 at Xapiand:d8d72c8fb

Commit: Xapiand:d8d72c8fb
Verdict: APPROVE
Date: 2026-12-21

Scope: whether D222's evidence-only round carries the ruling (land at fdf5f0215 on A1, A2, A4 and A3's stop bound),
whether the one failed stop run must be reproduced first, and whether Xapiand:24c0e926d removes master's TSan
heap-use-after-free at exit (hunt.md:724). Read: the quest file (A3's tail restated by D222), PLAN.md D222, the
architecture review (Xapiand:679d41ad5), this file's earlier rounds, the journal at Xapiand:26e6722f5 and its
Evidence table, and every job log named below. `git diff fdf5f0215 d8d72c8fb -- . ':!.campaign'` is empty: the
head is the code this lens approved, plus master's campaign files.

### Evidence I relied on

- A1/A2: 261217-103801-bf41d0 (exit 0; the four cases, "OK: 49 checks passed" for the dirty-close case) and A2's
  fails-without 261217-103916-9631e6 (exit 1; `test_a_dirty_close_keeps_its_state_through_a_kill` 11 of 49 FAILED).
  A1's fails-without 261207-142529-df6732 still holds (the tool lists it).
- Exit and status: 261217-103805-c68f52 (port 69, term 0, name 78, dump 70 "the manager destroyed") and
  261217-103810-0d0b77 ("OK: 10 checks passed"). Their four mutants at round 3 are code-identical and stand.
- A3's stop: eight runs at this code reached the SIGTERM, and all eight exited 0 inside the bound: wrapper runs
  b50567, b9e651, d3e151, a2d4a7, 22f3f1 (261217-1038/1039) and direct runs 261221-125007-95bb51,
  261221-125008-7ec61e, 261221-125009-77df71. Exit 26.2-29.8 s after the SIGTERM, of which 24.1-24.2 s is the
  in-flight PUT; 2.0-5.6 s after its answer; Stop 3 0.17-0.92 s. That is more than D222's six.
- Before/after at named commits: the 2026-12-07 strict Release pairs (25a342d42 against d44135cf6) and the
  architecture review's 64cfeb1e5 table.
- CI 50075628456 at fdf5f0215 is green in all six jobs, including "ThreadSanitizer" and "Unit tests under TSan"
  (the cluster_process ctest cases, leader_restart among them, run there).

### What I checked myself

1. **The failed run, 261217-103900-2e6b79.** Its log has the wrapper's header and "failed 1 of 1" and nothing else.
   No "A3 70 indexes written" line was printed, so the run never reached the SIGTERM. The wrapper keeps only the lines
   that match `A3 |graceful stop|FAIL|Traceback|node ` (tests/test_clean_close_t10.sh:165) and deletes the rest (:166).
   Probe 261221-132814-bf96ec (exit 0; `.scratch/xapiand/review-clean-close-design/probe.sh` with `fake_node.py`)
   ran test_clean_close_stop.py against a fake node in six modes and filtered each run through that grep:
   - Every stop failure leaves a line: the node exits 75, the Stop lines are missing, or the node ignores the SIGTERM.
     So does a node crash mid-setup, which leaves a Traceback.
   - The only failure that leaves no line is a setup PUT answering a non-2xx status: "PUT into index 3 answered 503",
     exit 2 (test_clean_close_stop.py:127-130).
   - The bench slot's `.scratch` has no leftover `clean_close_stop_*` directory. That suggests the script's
     `finally` ran, so it was not killed.

   So 2e6b79 failed when one of the 70 index-creating PUTs before the SIGTERM did not answer 2xx, and its status was
   lost. No request before a signal runs the quest's code (architecture review §2: `close_group` passes master's
   `Close::now` until `finishing()`). The same pattern fails at master too: at 64cfeb1e5, under load, the first
   PUTs that create indexes answered 503 in 2 of 6 runs. The run was also on a loaded host: the runs beside it took
   123 s and 133 s to write the 70 indexes, against 6-14 s unloaded. **It need not be reproduced before landing.** A3
   is the stop bound, and this run says nothing about the stop. A rerun would only roll master's load dice again. The
   lead's `land --waive 261217-103900-2e6b79` with that reason is sound. If the lead wants its status anyway, the job
   that settles it is a loop of direct runs that keeps output, under load, at master and the head:
   `campaign job submit --quest clean-close --level light --minutes 30 -- sh -c 'for i in 1 2 3 4 5 6; do python3
   tests/test_clean_close_stop.py build-asan/bin/xapiand || exit 1; done'` after the ASan build. That belongs to
   arm64-flakes' or request-deadline's row, not to this landing.
2. **The TSan heap-use-after-free at exit (hunt.md:705, :724).** Master's path is `atexit(cleanup_manager)` →
   `XapiandManager::join()` → `drain_control`, which resumes a coroutine after glibc's exit has already run the main
   thread's TLS destructors (the freed `task::detail::trampoline`). At the head that path is gone:
   - server(), dump and restore each declare a ManagerScope before `make` (main.cc:849, 876, 907). Its destructor
     joins the manager and then resets it on the main thread before main returns (main.cc:823-835).
   - cleanup_manager (main.cc:940-947) no longer joins. A manager still alive there writes one line and calls
     `_Exit` with its status.
   - `XapiandManager::_manager` is a class static (manager.cc:386), constructed before main. Its destructor, which
     would run `~XapiandManager` → `join()` (manager.cc:577-582), is therefore registered before
     `atexit(cleanup_manager)` (main.cc:1049), so it runs after cleanup_manager, which `_Exit`s first.

   No join runs after the TLS destructors on any path that returns through main or calls exit(). Three things show
   it: the d2 mutant (261217-052136-0b4b86: no ManagerScope, "the manager is alive at exit"), the dump case's "the
   manager destroyed", and the green TSan CI at the same code. Confirmed: Xapiand:24c0e926d removes it, and the hunt
   row closes at the landing.

### Findings

| ID | Blocking | Kind | Introduced | Finding | Evidence | Fix | Class | Regression |
|---|---|---|---|---|---|---|---|---|
| R1 | no | gap | main | 261217-103900-2e6b79 failed before the SIGTERM: a setup PUT that creates an index answered non-2xx. Its status is unknown because the wrapper drops that line. It is outside A3's stop bound and runs master's code. | probe 261221-132814-bf96ec; 2e6b79's log; test_clean_close_stop.py:127-130 | Waive with this reason at the landing; the status is for arm64-flakes' A2 or the request-deadline hunt row | a create under load answers by the request deadline | "" |
| R2 | no | nit | this branch | The t10 wrapper's stop grep omits the one failure line the stop script can print silently, "PUT into index", so a setup failure looks unexplained. It is hunt.md:727 already. | tests/test_clean_close_t10.sh:165-166; probe bf96ec | Add `PUT into` to the grep, or print the tail when rc≠0, at the script's next owner (not before landing: it is in this quest's file set) | evidence keeps what attributes a failure | "" |
| R3 | no | nit | this branch | Four jobs at d8d72c8fb listed as "failed, in no journal yet" exited 125 without running, because build-asan was never built in the bench slot. They are void, not failures. | 261221-110528-554b26, -110530-48ea93, -110531-188c92, -123344-bcfb95 (exit 125, the runner's note) | Name them void in the journal's Evidence | evidence keeps what attributes a failure | "" |
| R4 | no | nit | this branch | The round ran the head alone, not the six BASE=64cfeb1e5 pairs from the architecture review §3. D222's text asks only for six runs, and A3's before/after is shown at named commits by the 12-07 strict pairs and the architecture's 64cfeb1e5 table. | journal Evidence, D222 round; 2e6b79's spec (no BASE) | None needed for landing | A3's before/after at named commits | "" |

No finding blocks. The round carries D222: A1 and A2 pass with their fails-without, the exit and status tests pass,
and every run that reached the stop (8 of 8) exited 0 inside the bound. R1 is master's class, not this quest's stop.

Non-blocking notes:
- A3's literal "six runs at the head exit 0" counts the five wrapper passes and three direct passes. The ninth run
  never stopped, so it is neither a pass nor a stop failure. The tool needs the lead's waive to see that.
- CI has not run at d8d72c8fb. Its code is fdf5f0215's (empty diff outside `.campaign`), so 50075628456 stands.

### Not run

- No reproduction of 2e6b79's setup failure, and no capture of its status (R1). The job above settles it if wanted.
- No run of a manager kept alive past ManagerScope by another shared_ptr copy (server()'s "uncleanly done" branch,
  main.cc:853-858). By reading, its last owner would destroy it wherever that copy drops. No site is known, and none
  is added without a probe.
