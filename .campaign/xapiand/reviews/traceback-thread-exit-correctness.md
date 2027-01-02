# traceback-thread-exit review: correctness

Commit: 8443c5d14f8a41016c885e28aa383b49fbace6e8
Verdict: APPROVE
Date: 2027-01-01

APPROVE: lands as is, at this commit's code, with no blocking finding. CHANGES: lands once each
blocking finding's fix and its test pass the suite at the fixed commit; with only nits, an APPROVE.
REJECT: the approach is wrong; the quest is re-planned. APPROVE pending J1 J2: an APPROVE once the
named jobs pass (a fails-without job by failing); the tool settles it, CHANGES naming a job that does
not pass, and reads it pending until then. A job still running is never a gap, nor a CHANGES. A
re-check after an APPROVE covers the diff since that APPROVE's commit; a new class outside the diff is
a new quest or a hunt row, not a CHANGES.

The first round below reviewed traceback:eb49f18 (CHANGES, F1); the fix round at traceback:8443c5d
follows it.

## Evidence I relied on

- 270101-222648-b89e65 (macOS RelWithDebInfo, ctest + exit test 200x): done, exit 0.
- Fails-without, each failing for its stated reason: 270101-222721-9307ca (no-drain
  traceback:7f63377, which deletes only the pin wait) fails at exit_test.cc:113 with "exit during a dump: 1
  signals sent to a thread that had exited"; 270101-222724-e8f49a (no-guard traceback:8c9e82a, which deletes
  `at_exit.armed = true`) fails at :135 (slot left); 270101-222728-e2e030 (no-replace traceback:bc6d250,
  which deletes the pre-claim `release_own_slots()`) fails at :357 (two slots). Each mutant is a
  one-line deletion of the mechanism it names.
- CI run 53248231142 at eb49f18: linux-tsan and freebsd-x86_64 succeeded. The other rows (linux
  plain gcc/clang/arm64, asan-ubsan, macOS) were still running when I wrote this.
- Still queued, not relied on: 270101-222652-d660aa (ASan+UBSan), 270101-222656-7035cb (TSan), and the
  Linux mutant CI run 53248236299.

## What I checked myself

Scripts are in `.scratch/xapiand/review-traceback-thread-exit-correctness/`: `exit_probe.cc` (scenarios
S1-S5 plus a `main-exit` mode, with the test's oracle, a `before_kill` seam checked against a
thread_local marker constructed first), `run_probe.sh SRC BUILD plain|tsan|asan RUNS` and
`hang_sample.sh`.

1. **Pin/drain handshake (risk 1), by reading.** All four accesses are seq_cst: the pin's
   fetch_add, the dump's pthread load, the release's CAS and its pins load. In the single total
   order S, either the dump's load precedes the CAS (its pin precedes the pins load, so the release
   waits, and the fetch_sub release synchronizes with the load that reads 0, which orders
   pthread_kill before the name clear and the thread's exit) or it follows it (it reads 0, or a
   later owner's pthread). The ABA case is safe: a load that reads a new owner's `claim_slot` release
   store cannot follow that owner's later seq_cst CAS in S ([atomics.order]: the store happens
   before the CAS), so the new owner's release also sees the pin. A pin covers only the load,
   the test seam and pthread_kill. glibc's pthread_kill takes the target's `exit_lock`, which
   the target does not hold while it runs TLS destructors, so the exit's wait is bounded by
   pthread_kill calls already in flight.
2. **Probes, run locally under `quiet light` and as job 270101-225432-cb1a18 (plain macOS):**
   - S1: 480 self-registered threads, joined and detached, each dump or snapshot and then exit
     while a background dumper runs. This covers nested dumps and dumps whose own thread is
     exiting. 0 signals went to gone threads.
   - S2: dumps and snapshots from the exiting thread's own TLS destructors, before and after the
     guard: no slot left, 0 gone kills.
   - S3: 30 `pthread_exit` and 30 `pthread_cancel` exits with a dumper running: no slot left, 0
     gone kills.
   - S4: a thread whose first registration runs inside a TLS destructor: no slot left.
   - main-exit: main registers and returns while a detached dumper loops, so exit() runs main's
     guard with dumps in flight. It exited 0 in 5 plain runs and 3 TSan runs.
   - S5 fails. See F1.
3. **TSan run of S1-S4 and main-exit (local, 3 runs, clean).** The first TSan attempt hit the
   probe's 60 s alarm. I sampled the hang (`build-tsan/hang.1.txt`) and traced it to TSan, not
   traceback: a thread canceled in `usleep` was inside the probe's own marker destructor (after
   traceback's release had returned), stuck in TSan's report path. TSan on macOS loses a canceled
   thread's interceptor state and reported the probe's mutex-held `live` accesses as a race. Under
   TSan the probe now uses `pthread_exit` in place of `pthread_cancel` and a 300 s budget. The
   cancel path is covered only by the plain runs. The slowness is S2's ~80 `callstacks_snapshot()`
   calls, each spending its retry budget (~0.7 s) because the background dumper keeps changing the
   stacks. That budget predates this branch. Job 270101-225434-f934df (TSan) was still queued when
   I wrote this.
4. **Thread-local guard order (risk 2).** glibc's start_thread runs `__call_tls_dtors` before
   `__nptl_deallocate_tsd` and before a detached thread frees its own descriptor. `pthread_exit`
   and cancellation take the same path through the setjmp. On macOS the sampled stack shows
   `dyld::ThreadLocalVariables::finalizeList` running under `_pthread_exit`, before termination.
   At `exit()`, glibc runs the calling thread's TLS destructors first, and the main-exit probe
   passes on macOS. A SIGUSR2 that arrives after the release finds no slot, and the handler
   returns.
5. **Async-signal safety (risk 3).** `collect_callstack_sig_handler` is untouched by the diff and
   never reads `pins`. `register_thread` was never async-signal-safe (pthread_getattr_np allocates,
   and so do the function-local static and, now, the thread_local's first use). Calling it from a
   handler that interrupted the same thread's `signal_slot` would now spin forever in
   `release_slot`. That is outside the contract, and the header claims no signal safety for it.
6. **Xapiand registration (risk 4).** Every registration goes through workpool's and threadpool's
   `set_thread_name`, which passes `pthread_self()` (.deps/workpool-src/thread.cc:122-143, same in
   threadpool). `src/` calls `register_thread` nowhere else, and nothing in Xapiand calls
   `set_thread_name` from a destructor or uses `pthread_exit` or `pthread_cancel`. So the
   other-registration stale-slot case is unreachable in Xapiand, and the five cluster threads are
   freed by the guard. F1 is not reached by Xapiand today either. That does not make it
   non-blocking.
7. **Tests (risk 5).** The forced race is deterministic for the fix: with the pin held, the exit
   cannot complete, and the seam waits its full 200 ms. Timing matters only for the mutant, which
   would pass spuriously if the exiting thread took more than 200 ms to finish; that errs toward a
   missed fails-without, never a false pass. The churn check (`churn_gone[i] > dump.started`) is
   sound: the release's seq_cst CAS happens before the marker's `gone_seq` bump, which the dump's
   initial load reads.

## Findings

| ID | Blocking | Kind | Introduced | Finding | Evidence | Fix | Class | Regression |
|---|---|---|---|---|---|---|---|---|
| F1 | yes | defect | this branch | A self-registered thread can still exit with a slot, and a later dump then signals its dead `pthread_t` (the original crash). The guard is a block-scope `thread_local` (traceback.cc:1190-1191), so it is initialized once. A `register_thread(pthread_self(), ...)` made from a TLS destructor that runs after `~release_at_exit` sets `armed` on a destroyed object and claims a slot that no guard frees. Any thread_local constructed before the thread's first registration is destroyed after the guard, so this is the path a logger or name-cache destructor would take. | Probe S5 in job 270101-225432-cb1a18 (also local): after the join, `slots_naming(thread) == 1`, and "a dump after the join sent 1 signal(s) to the exited thread". | Make a registration after the guard has run a no-op for the calling thread. One way: a trivially destructible `thread_local bool` that `~release_at_exit` sets after `release_own_slots()`, with `register_thread(pthread_self())` returning early once it is set. State this in traceback.h. Add an exit_test.cc case: a thread_local constructed before registration whose destructor registers again; assert `slots_naming(thread) == 0` after the join and no gone kill on the next dump; mutant: drop the flag check. | a self-registered thread's slot is freed before its descriptor | |
| N1 | no | defect | main | workpool's and threadpool's `set_thread_name` overwrite the `thread_names` string with `insert_or_assign` before `register_thread` replaces the slot (.deps/workpool-src/thread.cc:140-143). When a thread names itself a second time, a concurrent dump can read the old, freed `c_str()` through the old slot. Xapiand's threads name themselves once. Hunt candidate. | file:line | Register with a pointer whose lifetime covers the replacement, or copy the name | name lifetime | |
| N2 | no | nit | this branch | `release_slot` spins on `sched_yield` (traceback.cc:1124). A SCHED_FIFO thread that exits while a lower-priority dumper on the same core holds a pin can livelock. Xapiand uses no real-time priorities. | file:line | Accept as is, or back off to a short nanosleep after N yields | exit wait | |

## Not run

- My probe on Linux glibc and FreeBSD. Only the quest's own test runs there (CI).
- Main-thread `pthread_exit` on glibc. I believe `__libc_start_call_main`'s second-return path
  runs `__nptl_deallocate_tsd` but not `__call_tls_dtors`, so main's guard may not run and main's
  slot may stay. The main descriptor is static, so pthread_kill would not fault there, but the call
  is still undefined behavior. Xapiand never calls `pthread_exit`. This is unproven and worth one
  Linux probe if the fix round touches the guard.
- `fork()` children: they inherit slots that name the parent's other threads. This predates the
  branch and is outside the quest.
- Jobs still queued: 270101-222652-d660aa, 270101-222656-7035cb, 270101-225434-f934df, and CI runs
  53248231142 (remaining rows) and 53248236299.

## Fix round (Commit: 8443c5d14f8a41016c885e28aa383b49fbace6e8)

Commit: 8443c5d14f8a41016c885e28aa383b49fbace6e8
Verdict: APPROVE
Date: 2027-01-01

Diff reviewed: `git diff eb49f18 8443c5d` in the traceback worktree. The exit hook is now a pthread key
destructor. Every self-registration arms it with `pthread_setspecific`, so a registration made during the
exit re-arms it for the next round. It also moves `thread_stack()` after the release, adds
test_registers_while_exiting (4 sites), adds the `main-exit` CTest, and changes the reuse test's stack
address.

### Evidence I relied on

No job at 8443c5d had ended when I wrote this. The contributor's round (270101-232637-25b924 ctest, exit
test and main-exit 200x; -232641-31efdd ASan; -232645-0eddd4 TSan; fails-without -232656-603330 F1,
-232701-a9ba73, -232706-14bfaf, -232711-ee3d86) and CI runs 53254323605 (head), 53254175970 (F1 Linux
mutant) and 53254328845 were all still queued. The campaign tool gates landing on them. My verdict rests on
my own runs below and on reading the code.

### What I checked myself

Scripts are in `.scratch/xapiand/review-traceback-thread-exit-correctness/`: `exit_probe_r2.cc` +
`run_probe_r2.sh`, `order_probe.cc` and `mutant_f1.sh`. Outputs are in `r2-plain-local.log`,
`r2-old-and-mutant-local.log` and `order_probe.log`.

1. **F1 closed (risk 1), macOS, local under `quiet light` (job 270101-233604-4c7636 reruns it).**
   `exit_probe_r2` uses a marker key created after every other key. The marker re-arms until the last
   round, so a thread counts as alive until the end of its last destructor round. A background dumper runs
   throughout, and each case has 20 reps. 0 slots were left and 0 signals went to gone threads for these
   cases:
   - A thread_local destructor registering, again (S5, F1's exact case) and first (S4).
   - A key destructor registering in rounds 1, 2 and 3 of 4. I ran each round with a key created before
     traceback's and with one created after it, each again and first.
   - A thread_local first built inside a key destructor.
   - Churn: 360 joined, detached and pthread_exit workers and 30 cancels.
   - main-pthread-exit, 5 runs: main's slot was freed with a dump running.
   - main-return, 5 runs: exit 0.

   The last-round row is as traceback.h states. A registration in round 4 from a key created before
   traceback's is freed, because the hook runs later in the same round. One from a key created after it
   leaks, and later dumps then sent 116922 signals to the exited thread. See N4.
2. **Old S5 probe at 8443c5d (local; job 270101-233612-09feb3 reruns it).** Its S1 now reports 9 gone
   kills, and then it hits its alarm. I root-caused this to the old oracle, not the code. Its marker is a
   thread_local, and on macOS thread_local destructors run in round 1 as dyld's TLV key destructor
   (`build-tsan/hang.1.txt:68-69`), before traceback's key. `order_probe.log` shows the slot still set in
   the thread_local destructor and 0 in a later key's round 1. So the old marker marks a live, still
   registered thread gone. It expects the round-1 design, and that probe is retired. `exit_probe_r2`
   replaces it and covers S1-S5 with a correct oracle (item 1).
3. **Ordering by reading, for glibc and FreeBSD.** glibc's start_thread runs `__call_tls_dtors()` and then
   `__nptl_deallocate_tsd()`. The latter repeats rounds while `specific_used` is set, which a non-null
   `pthread_setspecific` sets, for up to PTHREAD_DESTRUCTOR_ITERATIONS = 4 rounds. After that it clears the
   values, so the last round is the only gap. On a main-thread `pthread_exit`, glibc's
   `__libc_start_call_main` runs `__nptl_deallocate_tsd()` and not `__call_tls_dtors`. That is why the key
   hook now covers round 1's "Not run" item, and traceback_exit_main tests it in CI.
   - glibc: `pd->exiting` is set under `exit_lock` only after the TSD rounds. A dumper's pthread_kill
     therefore never waits on the exiting thread while its hook waits on pins, so the wait stays bounded.
   - FreeBSD libthr: `exit_common()` calls `__cxa_thread_call_dtors()` before `exit_thread()` and its
     `_thread_cleanupspecific()` (up to 4 rounds, re-armed by a set). The ARCHITECTURE order holds there.
   - glibc, macOS and FreeBSD all run key destructors on main's pthread_exit.
   - A thread_local first built in a key destructor is never destroyed on glibc, so its registering
     destructor never runs and claims no slot.
4. **Key lifetime (risk 2).** `static exit_hook at_exit` is a function-local static, so its
   initialization is thread-safe. It is trivially destructible (no atexit entry), and no code calls
   `pthread_key_delete`, so the key is never deleted.
   - If `pthread_key_create` fails, `created` stays false and every self-registration returns before
     claiming a slot.
   - If `pthread_setspecific` fails (glibc ENOMEM, only on a key's first set in a thread when its index is
     32 or more), the registration returns before `release_own_slots()`. Any earlier slot keeps its name,
     and the key that already held a value keeps it, so the hook stays armed.
   - A dropped registration is safe for dumps: without a slot the thread is never signaled, and a
     re-registration that fails leaves the earlier hook-covered slot. The drop is silent, like a drop past
     the cap. See N5.
   - Registration by another thread is unchanged (no hook, the header contract).
5. **Pin/drain handshake (risk 3).** `claim_slot`, `release_slot`, `release_own_slots` and `signal_slot`
   are unchanged between eb49f18 and 8443c5d (the diff touches only the hook and `register_thread`). Round
   1's reading stands. Moving `thread_stack()` after `release_own_slots()` changes nothing the handshake
   reads.
6. **ASan change (risk 4).** `test/exit_test.cc:455` compares `__builtin_frame_address(0)` with the
   registered bounds, where it used to compare `&local`. Under `detect_stack_use_after_return` a local can
   live on ASan's fake (heap) stack, so the old address could fall outside the real bounds and fail
   spuriously (CI 53248231142 linux-asan-ubsan). The frame address is on the thread's real stack, so the
   check still requires the registered bounds to be this thread's. This is a test-only change. The
   discriminating check for the no-replace mutant is `one_slot`, and it is unchanged.
7. **Mutants (risk 5).** Each is a minimal reversal of the mechanism it names:
   - f1-thread-local-hook bb17e05 restores eb49f18's traceback.cc/h exactly and keeps the new test. Built
     locally from `git archive bb17e05`, it aborts at exit_test.cc:435 with "registration while exiting
     (thread_local destructor, registered before): 1 slot(s) left naming the exited thread". That is F1's
     stated reason. Its main-exit passes on macOS, as expected, because macOS runs thread_local
     destructors on main's pthread_exit. On Linux it should also fail "key destructor, first
     registration" and traceback_exit_main. That is CI 53254175970, still queued.
   - no-hook 3d935ee drops only the `pthread_setspecific`.
   - no-drain-r2 b48893c drops only the pin wait.
   - no-replace-r2 18605fa drops only the pre-claim `release_own_slots()`.

### Findings

| ID | Blocking | Kind | Introduced | Finding | Evidence | Fix | Class | Regression |
|---|---|---|---|---|---|---|---|---|
| F1 | no | defect | this branch | Closed. A self-registration from a thread_local destructor (after an earlier one, or first) and from a key destructor in rounds 1 to 3 leaves no slot. So does main's pthread_exit. Each has a test site in test_registers_while_exiting and traceback_exit_main. | exit_probe_r2 (local, job 270101-233604-4c7636); mutant bb17e05 fails at exit_test.cc:435 (local; job 270101-232656-603330) | Fixed in 8443c5d | a self-registered thread's slot is freed before its descriptor | |
| N1 | no | defect | main | Carried from round 1: workpool/threadpool `set_thread_name` frees the old name before the slot is replaced. Hunt row. | .deps/workpool-src/thread.cc:140-143 | As round 1 | name lifetime | |
| N2 | no | nit | this branch | Carried from round 1: the `sched_yield` spin in `release_slot` (traceback.cc:1124) can livelock a SCHED_FIFO exiter. | file:line | As round 1 | exit wait | |
| N3 | no | nit | this branch | ARCHITECTURE.md:86 says macOS runs thread_local destructors "before the key rounds". On macOS they run inside round 1 as dyld's TLV key destructor, which comes before traceback's key. The outcome is the same, but the wording is off. | build-tsan/hang.1.txt:68-69; order_probe.log | Say "in round 1, before traceback's key (macOS)" | docs | |
| N4 | no | gap | this branch | A registration in the last destructor round, from a key ordered after traceback's, leaks a slot that later dumps signal (116922 signals to the exited thread in the probe). traceback.h rules it out, and POSIX gives no later hook. It is a stated precondition, like the registered-by-another contract, not a defect, and it has no test. | exit_probe_r2 INFO row | Accept as documented | a self-registered thread's slot is freed before its descriptor | |
| N5 | no | nit | this branch | A failure to create or set the key drops every self-registration silently, so threads go missing from dumps with no diagnostic. This is consistent with the cap drop. | traceback.cc:1194-1197 | Optional: count or log the first drop | registration drop | |
| N6 | no | nit | this branch | The key is never deleted, so a shared libtraceback unloaded with dlclose while registered threads live would run an unmapped destructor at their exit. A thread_local destructor pinned its DSO on glibc. This does not arise with the static builds. | traceback.cc:1154-1160 | Note it in ARCHITECTURE.md, or delete the key in a library destructor | hook lifetime | |

### Not run

- My probe on Linux glibc and FreeBSD. There, the quest's own test_registers_while_exiting and
  traceback_exit_main (CI 53254323605) cover the sites, and the F1 Linux mutant is CI 53254175970. Both
  were queued.
- Jobs still queued when I wrote this, not relied on:
  - The contributor's: 270101-232637-25b924, -232641-31efdd, -232645-0eddd4, -232656-603330,
    -232701-a9ba73, -232706-14bfaf, -232711-ee3d86.
  - Mine: 270101-233604-4c7636 (plain r2 probe), 270101-233608-cf6f67 (TSan r2 probe) and
    270101-233612-09feb3. The last is the retired round-1 probe; it is expected to fail S1 for the oracle
    reason in item 2 and is not evidence.
- The TSan run of exit_probe_r2 (job 270101-233608-cf6f67 only).

### Probe jobs (ended after the above was written)

My three probe jobs ended after I wrote the sections above. They leave the verdict as it is.

- 270101-233604-4c7636 (plain r2 probe): done, exit 0. It matches item 1.
- 270101-233608-cf6f67 (TSan r2 probe): exit 1. Every required scenario passed (0 failed), and main-pthread-exit passed. The exit 1 comes from main-return, and I root-caused it to the probe, not to traceback.
  - TSan's 3 warnings are all races on the probe's own globals (`live`, `live_mutex`). Static destructors destroy them while the probe's detached main-return dumper is still inside the before_kill seam. traceback appears only as the seam's caller.
  - The INFO row "thread_local first built in a key dtor" reported 5 signals to gone threads but left no slot. Only the thread a slot names can free it (the CAS from `pthread_self()`), and the release waits out the pins. So each of those signals reached a live thread, and the marker's "gone" was premature under TSan in that case.
  - That case is informational and outside the header's promise.
- 270101-233612-09feb3 (retired round-1 probe): failed S1 with 5 gone kills. That is the thread_local-oracle artifact from item 2, as expected.
