# traceback-thread-exit: journal

State: waiting on jobs (evidence round at eb49f18; ids follow) 270101-222648-b89e65 270101-222652-d660aa 270101-222656-7035cb 270101-222721-9307ca 270101-222724-e8f49a 270101-222728-e2e030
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

## Next

1. Read round 1's jobs (Evidence) and CI runs 53248231142 (eb49f18, Linux A1 rows) and 53248236299
   (Linux mutant, must fail in traceback_exit); on a pass, set ready for review.
2. Tell Detent's lead the traceback commit once it lands (quest Contracts); the lead moves Xapiand's pin.

## Blocked on

Nothing.

## Evidence

Jobs prove criteria by their tags (`--for A1`); paste `campaign brief`'s generated table here.
Write the rows of [artifact], [decision] and [manual] criteria (a `path`, a decision id, who
checked what). A row cites only what proves its criterion: every job it names passed at the code,
or is a fails-without result that still holds; a proof job still running stays in its row, where
`land` waits for it. Name the other jobs you examined, failures included, below the table (`campaign brief`
lists failed jobs no journal names), and answer each message by its id (msg-N).

| Criterion | Evidence |
|---|---|
| A1 | macOS: 270101-222648-b89e65 (RelWithDebInfo ctest + exit test 200x), 270101-222652-d660aa (ASan+UBSan, 30x), 270101-222656-7035cb (TSan, 30x); fails-without 270101-222721-9307ca (no-drain traceback:7f63377), 270101-222724-e8f49a (no-guard traceback:8c9e82a); Linux (plain, ASan+UBSan, TSan, FreeBSD): CI run 53248231142 at eb49f18; Linux fails-without: CI run 53248236299 on quest/xapiand/traceback-thread-exit-mutant (no-drain traceback:7f63377) |
| A2 | 270101-222648-b89e65, 270101-222652-d660aa, 270101-222656-7035cb (exit_test.cc test_deregister_then_exit, test_registered_by_another); contract stated in traceback.h register_thread/deregister_thread |
| A3 | 270101-222648-b89e65, 270101-222652-d660aa, 270101-222656-7035cb (test_registers_twice, test_reused_pthread, test_reused_pthread_stale_slot); fails-without 270101-222728-e2e030 (no-replace traceback:bc6d250) |
| A4 | [artifact] ARCHITECTURE.md "Slot lifetime" (traceback:eb49f18) |
| A5 | CI at the landed commit (run 53248231142 at eb49f18 pending) |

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
