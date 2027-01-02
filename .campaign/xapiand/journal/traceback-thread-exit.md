# traceback-thread-exit: journal

State: waiting on jobs (evidence round at 8443c5d; ids follow) 270101-232637-25b924 270101-232641-31efdd 270101-232645-0eddd4 270101-232656-603330 270101-232701-a9ba73 270101-232706-14bfaf 270101-232711-ee3d86
Quest: .campaign/xapiand/quests/traceback-thread-exit.md (the lead's; never edit it)

Keep this current and commit it with the work, so a fresh contributor can continue. `campaign
status` reads State and the first step under Next. State is one of: working, evidence
round at <sha>, waiting on jobs <ids>, ready for review, fixing <findings>, blocked on <who>: <what>.

## Doing

- 2027-01-01 start: brief, check, git at traceback:8a66463 (0 ahead). Read quest, AGENTS/ARCHITECTURE,
  parity-parts-segfault's journal (Linux cause: stale slots pthread_kill'd after join) and its prototype
  (thread_local guard only: no exit/dump handshake), review N2.
- Design (before code):
  1. Exit guard. register_thread(pthread_self(), ...) arms a thread_local guard whose destructor calls
     deregister_thread(): a self-registered thread leaves the registry as its TLS is destroyed, before
     its descriptor can be freed (join/detach). Explicit deregister first makes the guard a no-op.
  2. Per-slot pin (the handshake). Every pthread_kill goes through one helper, signal_slot():
     `pins.fetch_add(1, seq_cst); p = pthread.load(seq_cst); if (p) kill(p); pins.fetch_sub(1, release)`.
     Release of a slot (deregister, guard): `pthread.compare_exchange(self -> 0, seq_cst)`, then
     `while (pins.load(seq_cst)) sched_yield()`, then name = null (slot reusable). Dekker on
     {pins, pthread}, both seq_cst: either the dump's load sees 0 (no kill) or the releaser sees the
     pin and waits until the kill returned; the release fetch_sub -> releaser's load gives the kill a
     happens-before to the thread's end, hence to the descriptor's free. Signals already queued to the
     exiting thread are delivered to a live thread (the handler finds no slot) or discarded at exit.
  3. Bounded: a pin spans one load and one pthread_kill (a non-blocking syscall), never a wait; the
     dump's ack wait runs unpinned and counts only live slots, so a stuck thread costs the dump its
     10 yields, and an exiting thread waits at most one kill per dumper. Handler untouched: no pins,
     no locks, reads slots only (async-signal-safe as before).
  4. One slot per live thread (N2, A3). deregister_thread() clears every slot naming the caller (its
     own, or a stale one of a dead thread whose pthread_t it reuses), and register_thread(pthread_self())
     clears them before claiming, so a re-registration or a reused pthread_t gets a fresh slot with the
     new thread's bounds. Only the thread a slot names ever clears it (the CAS self -> 0), so no handler
     on another thread can be reading bounds being rewritten.
  5. register_thread(other, name) keeps today's contract: the named thread must call
     deregister_thread() itself before it exits (traceback cannot see its exit); stated in traceback.h.
  6. Tests (test/exit_test.cc, CTest traceback_exit, seams under TRACEBACK_TEST_SEAMS): a before_kill
     seam inside the pin checks the target is still alive (a test thread_local constructed before
     register_thread, destroyed after the guard, marks the thread gone). Cases: exit without deregister
     (next dump does not name or signal it); forced race (the seam tells the target to exit and waits
     up to 200 ms for it to finish: with the pin it cannot, without it the seam sees a gone thread);
     stress (spawners of joined and detached self-registered threads vs dump and snapshot loops);
     explicit deregister then exit; registered by another, deregisters itself; reuse (one slot, fresh
     bounds).
- Round 1 code: traceback:eb49f18 (design as above; test/exit_test.cc, CTest traceback_exit). Local
  iteration (quiet light, macOS x86_64, RelWithDebInfo): 4/4 ctest pass; exit test 0.3 s, churn 2000
  threads vs ~300 dumps. Mutants (local branches in the traceback repo, off eb49f18), each fails:
  no-drain traceback:7f63377 (the prototype: guard, no pin wait) at exit_test.cc:113 (forced race: 1
  signal to a gone thread); no-guard traceback:8c9e82a at :135 (slot left); no-replace traceback:bc6d250
  at :357 (two slots). Linux mutant for CI: no-drain, pushed as quest/xapiand/traceback-thread-exit-mutant.

- Round 2 (fix round 1, review F1): traceback:8443c5d. Cause of F1: the exit hook was a block-scope
  thread_local guard, constructed once; a self-registration after its destructor claimed a slot nothing
  freed. Sweep of the class ("a self-registered thread's slot is freed before its descriptor"), sites =
  each context a self-registration can run in: normal life; thread_local dtor, again (F1) or first (S4);
  pthread key dtor, again or first; main thread's pthread_exit; last key round. On glibc a thread_local
  guard also misses the key-dtor-first site (TLS dtors run before the key rounds and never again) and,
  per the review's reading, main's pthread_exit (no TLS dtors). Fix: the hook is a pthread key destructor
  every self-registration arms (re-arms during exit); key create/set failure drops the registration.
  Last-round registrations are ruled out in traceback.h. Probe (.scratch/probe/order.cc, macOS):
  thread_local dtors run before the dynamic key rounds; a key set from one re-arms.
  Test oracle moved to a marker key gone two rounds later (after the hook); new test
  test_registers_while_exiting (4 sites) and `main-exit` mode (CTest traceback_exit_main). Also fixed a
  Linux CI failure at eb49f18 (run 53248231142, linux-asan-ubsan, exit_test.cc:399): ASan's fake stack
  put `&local` off the thread's stack; the reuse check reads __builtin_frame_address(0).
  Local (quiet light, macOS x86_64): rel 5/5 ctest; ASan (detect_stack_use_after_return=1) and TSan
  3x each + main-exit, clean. Mutants off 8443c5d (local branches mutant/traceback-thread-exit/*), each
  fails locally: f1-thread-local-hook bb17e05 (eb49f18's hook, new test) at the F1 case ("thread_local
  destructor, registered before: 1 slot left"); no-drain-r2 b48893c at :130 (gone kill); no-hook
  3d935ee at :152 (slot left); no-replace-r2 18605fa at :374 (two slots).

## Next

1. Read round 2's jobs (Evidence) and CI: quest branch not pushed (see Blocked on); F1's Linux mutant
   CI on quest/xapiand/traceback-thread-exit-mutant-f1 (bb17e05) must fail in traceback_exit (key
   destructor, first registration) and/or traceback_exit_main. On a pass, set ready for review.
2. Tell Detent's lead the traceback commit once it lands (quest Contracts); the lead moves Xapiand's pin.

## Blocked on

- Not pushed (lead): the quest branch (8443c5d) and the Linux mutant branch: their CI runs at the
  superseded round 1 (53248231142 at eb49f18, 53248236299) are still queued, and a push would cancel
  them. Both are stale: push quest/xapiand/traceback-thread-exit, and for a Linux no-drain
  fails-without move quest/xapiand/traceback-thread-exit-mutant to mutant/traceback-thread-exit/no-drain-r2
  (b48893c, local branch). Round 1's 53248231142 also failed linux-asan-ubsan at exit_test.cc:399 (ASan
  fake stack; fixed in 8443c5d).

## Evidence

Jobs prove criteria by their tags (`--for A1`). A row cites only what proves its criterion.

| Criterion | Evidence |
|---|---|
| A1 | macOS at 8443c5d: 270101-232637-25b924 (RelWithDebInfo ctest + exit test and main-exit 200x), 270101-232641-31efdd (ASan+UBSan, detect_stack_use_after_return=1, 30x), 270101-232645-0eddd4 (TSan, 30x); fails-without 270101-232656-603330 (F1: f1-thread-local-hook bb17e05), 270101-232701-a9ba73 (no-drain-r2 b48893c), 270101-232706-14bfaf (no-hook 3d935ee); Linux/FreeBSD: CI at 8443c5d (not pushed yet); Linux F1 fails-without: CI on quest/xapiand/traceback-thread-exit-mutant-f1 (bb17e05) |
| A2 | 270101-232637-25b924, 270101-232641-31efdd, 270101-232645-0eddd4 (test_deregister_then_exit, test_registered_by_another); contract in traceback.h register_thread/deregister_thread |
| A3 | 270101-232637-25b924, 270101-232641-31efdd, 270101-232645-0eddd4 (test_registers_twice, test_reused_pthread, test_reused_pthread_stale_slot); fails-without 270101-232711-ee3d86 (no-replace-r2 18605fa) |
| A4 | [artifact] ARCHITECTURE.md "Slot lifetime" (traceback:8443c5d, with the exit-time table) |
| A5 | CI at the landed commit (8443c5d not pushed yet) |

Examined, not cited: round 1 at eb49f18 (superseded by 8443c5d): 270101-222648-b89e65 passed; 270101-222652-d660aa,
270101-222656-7035cb queued; fails-without 270101-222721-9307ca, 270101-222724-e8f49a, 270101-222728-e2e030
passed (failed as mutants). Review probe 270101-225432-cb1a18 failed (S5 = F1, the finding this round fixes).

### Review findings (correctness, CHANGES at eb49f18)

- F1 (blocking) fixed in 8443c5d. Confirming job: F1=270101-232637-25b924 (passes at the fix) with
  fails-without 270101-232656-603330 (mutant f1-thread-local-hook bb17e05 fails at the F1 case).
  Class: a self-registered thread's slot is freed before its descriptor. Sites, one value check each in
  test_registers_while_exiting / main-exit: thread_local dtor again (F1), thread_local dtor first (S4),
  key dtor again, key dtor first (missed by a thread_local guard on glibc), main's pthread_exit
  (traceback_exit_main), last key round (ruled out in traceback.h, not testable).
- N1 (main, workpool/threadpool set_thread_name frees the old name before the slot is replaced): left,
  outside this file set (workpool/threadpool); the lead's hunt.md row.
- N2 (sched_yield spin can livelock a SCHED_FIFO exiter): left; no user runs real-time threads, a pin
  spans one non-blocking syscall, and a test needs RT privileges. Hunt row if wanted.
- Review "Not run", main pthread_exit on glibc: now tested (traceback_exit_main), freed by the key hook.

## Result

<When the round's jobs pass: what changed, its measured effect with numbers and the jobs behind them,
and what it leaves open. Results and how it works go in the docs of the repository it changed
(docs/perf/, docs/mechanisms/, a library's own); name them here. `campaign map` shows this.>

## Rulings I made

- Synchronization is a per-slot pin (dump: pin, load, kill, unpin) and a release that CASes the
  pthread to 0 and waits for the pins; chosen over an epoch wait because it bounds the exit's wait to
  the kills in flight, not to whole dumps (whose ack wait can spin on a stuck thread).
- Only the thread a slot names ever frees it (CAS from pthread_self()): no cross-thread release, so a
  handler never reads bounds being rewritten. Consequence (N2 residue): a thread registered by another
  that exits without deregister_thread() (a contract breach) leaves a stale slot until a thread that
  reuses its pthread_t registers itself; if that reuser is registered by another, both slots stay.
- register_thread(pthread_self()) replaces the caller's earlier slots (a rename gives one slot, not
  two), so the exit guard's one release covers every registration of the thread.
- The test oracle is a before_kill seam inside the pin (TRACEBACK_TEST_SEAMS), checked against a test
  thread_local marker destroyed after the guard: it catches a signal to a gone thread on macOS too,
  where pthread_kill answers ESRCH instead of faulting.
- F1's fix is a pthread key destructor hook, not the review's "exited" flag on the thread_local guard:
  the flag fixes F1 but leaves the same class open on glibc (a first registration from a key destructor
  builds a thread_local nobody destroys; main's pthread_exit runs no TLS destructors). The key re-arms
  on every self-registration, so no flag or state is added; the lifecycle is round 1's (registered ->
  freed at exit or deregister), with the exit-time table in ARCHITECTURE.md. Not blocked for a design
  check: the hook is replaced, no new state. Limit: a registration in the last destructor round or after
  it (on macOS, a thread_local first built in a key destructor) is ruled out in traceback.h.
- Key create/set failure drops a self-registration (as past the cap): no slot without a hook.
- The test oracle is a marker key gone in the third destructor round, after the hook's first.
