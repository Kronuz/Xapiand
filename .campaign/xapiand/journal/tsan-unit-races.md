# tsan-unit-races: journal

State: waiting on jobs 261231-203328-4cba63 261231-203330-0d164c: A3 cause 1's fails-without at mutant/tsan-unit-races-1b (fe5502465, must FAIL) and its control probe/tsan-unit-races-fix-late-1b (73e17d672, must pass), both under Linux's TSan interceptor defaults. Mutant 1 (50215a 2/2, ea82df 24/24 passed) is superseded: its pause ran before the root's unlink. The other round jobs passed: ae003f, 7e3b1c, f9aaec, ff23ff, 7633f5, control 9706b6; CI at the head is the lead's.
Quest: .campaign/xapiand/quests/tsan-unit-races.md (the lead's; never edit it)

Keep this current and commit it with the work, so a fresh contributor can continue. `campaign
status` reads State and the first step under Next. State is one of: working, evidence
round at <sha>, waiting on jobs <ids>, ready for review, fixing <findings>, blocked on <who>: <what>.

## Doing

One entry (a `-` bullet) per step, newest last; the live part of this journal (State, Next, Evidence,
open findings) stays under about 150 lines: `campaign journal <id> --trim` moves old entries out.

- Fix 2 (ack under the gate) breaks R6, test_a_stale_leave_keeps_a_recreated_index (:981, its second leave can
  no longer reach "acking" while the first holds it): whole binary at the fix, 2 of 108 checks failed
  (083445-8883e2, the other failure is that void sleep variant). R6 is a design case, so fix 2 is the lead's.
- Cause 3 (moved to hunt.md by the lead, D247): not reproduced here (0 of 20 at master, 075504-7e2acd). Ruled out: a commit flight taking the
  turn during the hold (probe 082337-266fae, the PUT 600 ms after the hold, 4 of 4 placed 202). Remaining
  hypothesis: the ready point owed at the PUT (shard.cc:421-446 ensure_ready, read_caught_up's read_applied on
  the held apply chore) when the shard's open ran catch_up before the lone voter led (shard.cc:660-667), so the
  PUT waits to its 8 s budget (cluster/deadline.h:42) and answers 503 within the test's 10 s. Next probe:
  print leadership_reads (shard.cc:426) and the placed body; tests/test_node.cc is root-close-answers-pending's.
- Cause 1 locally: the stress test does not reproduce on macOS clang/libc++ (0 of 20 at master's run_blocking,
  082035-80f0d9; 0 of 20 at the fix, 082037-9c78e8): the race needs CI's Linux gcc-13 libstdc++.
- Probe refs (local, never land): probe/tsan-unit-races-fix (485de8b10, fix 1), -why (fcc0ccabd),
  -ackgate (c93f9e102), -ackgate2 (5b3133172, fix 2 at head), -ackgate-time.
- Fix 2 option a (lead, 2026-12-31) at 6ef1bac80: the leave acks under its remove gate (index_delete.cc leave);
  R6's test rewritten: the second leave counts at the gate the first holds (`index_delete::counted`), ends with
  false and no second ack, the re-created index stays; docs/mechanisms/index-delete.md step 3, the gate paragraph
  (R6), the foreign-save row and the node-local note state the order; the seam comment in index_delete.h too.
  Mutant mutant/tsan-unit-races-2 (cc3dc54bd): index_delete.cc at master, the rest at 6ef1bac80.
- Round 2 (2026-12-31): merged master (d68513eee: blob-read-at-catchup, root-close-answers-pending; index_delete
  and both tests unchanged since 6ef1bac80). Fix 1 at ccec0e249: run_blocking runs the work inside a coroutine
  that ends the work's frame within its try (a named local, not a co_await temporary), moves the error out and
  signals last; syntax-checked against a clang build. Fix 2's round-1 jobs all passed (8d3255, b39990, df4319,
  613738; the mutant 559044 failed as it must); rerun at the merged head.
  Mutant mutant/tsan-unit-races-1 (b561b7e8f): master's run_blocking, its done callback pausing 5 ms after it
  signals. Probe probe/tsan-unit-races-fix-late (4fb8e3e94): the fix with the same 5 ms pause at the same point.
- Why mutant 1 passed (50215a 2/2, ea82df 24/24), first reason: macOS's TSan runtime hides both accesses. The CI report (run 52944193108, job 163917606445 "Unit tests under TSan", x86_64 Linux gcc-13, the
  master arm64 rows are not TSan: their failure, 53020106011, is test_index_delete_node, cause 2) pairs:
  "Write of size 8 ... by thread T2: operator delete ... ~basic_string ... engine::Error::~Error() error.h:118 ...
  ~NotLeader ... exception_ptr::_M_release ... operator() shard_group.cc:891 ... ~task ... run_then
  coroutine.hh:174" with "Previous read of size 8 ... by main thread: memcpy ... basic_string::append ...
  operator() http_utils.h:62 ... raised test_linearizable_rejected.cc:89". Both sides are interceptor accesses
  (operator delete, memcpy), and on Darwin TSan defaults ignore_interceptors_accesses=1 and
  ignore_noninstrumented_modules=1 (Linux: 0 and 0); libc++'s string copy and append also run in libc++.dylib.
  Model (~/.scratch/xapiand/tsan-unit-races/mini/mini3.cc, master's shape, 5 ms late drop): 0 of 30 runs report at
  the Darwin defaults (30 runs, the caller copying, comparing or looping over the text); with both flags 0, 30 of
  30 report the worker's free against the caller's read.
- The second reason mutant 1 passed: its pause ran before the root's unlink. run_then's frame ends with its promise
  (~promise_type unlinks from the root list under its mutex, task coroutine.hh:227-241) before its parameters (the
  work task `t`, whose promise keeps the error, and `done`). In the 5 ms the caller already spawned its next round,
  linking under that mutex, so TSan orders the caller's read before the loop's free. Locally (build-tsan, Ninja,
  private deps dir), mutant 1 with Linux's interceptor defaults: 0 of 8 fail.
- Mutant 1b (mutant/tsan-unit-races-1b, fe5502465, pushed): master's run_blocking, `done` carrying a LateDrop copy
  of the error that sleeps 5 ms in its destructor, so the last reference drops past the unlink. Control
  probe/tsan-unit-races-fix-late-1b (73e17d672): the fix with the same LateDrop in spawn's done (it gets no error).
  Local, the stress harness ~/.scratch/xapiand/tsan-unit-races/stress-x.sh: mutant 1b at Darwin defaults 0 of 4
  fail; with TSAN_EXTRA=ignore_interceptors_accesses=0:ignore_noninstrumented_modules=0, 8 of 8 fail, each with
  CI's pair ("Write of size 8 by thread T2: operator delete, NotLeader::~NotLeader shard_group.h:360,
  __cxa_decrement_exception_refcount, run_then<... run_blocking ...>" vs "Previous read by main thread:
  __tsan_memmove, basic_string::__init_copy_ctor_external, test_linearizable_rejected.cc:182"); the control with
  the same flags 0 of 8 fail.

## Next

1. Read 4cba63 (must FAIL with the NotLeader pair) and 0d164c (must pass). If 4cba63 passes, the job checkout's
   binary differs from the local one: compare its log's TSan options line before another mutant shape.

## Blocked on

None. (1, fix 1's file: shard_group.cc joined the set, fix 1 committed at ccec0e249. 2, fix 2: ruled option a,
done at 6ef1bac80.)

Fix 1 diff (as proposed for A4; committed at ccec0e249 with the work in a named local):

```diff
-// Runs `work` on `scheduler` and blocks the calling thread until it ends, rethrowing its error.
+// Runs `work` on `scheduler` and blocks the calling thread until it ends, rethrowing its error. The loop drops
+// `work`'s frame and every reference to the error before it signals: the caller wakes as the error's only owner.
@@ run_blocking
-	task::spawn(scheduler, std::move(work), [&](std::exception_ptr e) {
+	task::spawn(scheduler, [](task::task<void> work, std::mutex& mtx, std::condition_variable& cv, bool& done, std::exception_ptr& error) -> task::task<void> {
+		std::exception_ptr failed;
+		try {
+			co_await task::task<void>(std::move(work));   // its frame, whose promise keeps the error, ends here
+		} catch (...) {
+			failed = std::current_exception();
+		}
 		std::lock_guard<std::mutex> lk(mtx);
-		error = e;
+		error = std::move(failed);
 		done = true;
 		cv.notify_one();   // under the lock: the waiter's frame outlives it
-	});
+	}(std::move(work), mtx, cv, done, error));
```

## Evidence

| Criterion | Evidence |
|---|---|
| A1 | [artifact] `.campaign/xapiand/journal/tsan-unit-races.md` Doing and `.campaign/xapiand/journal/tsan-unit-races-history.md` (cause 1): 1 at shard_group.cc:804-822 (CI 52944193108 stack; not reproducible on macOS libc++: 075454-a4aa24, 082035-80f0d9); 2 at index_delete.cc:770 vs :774-779 (083521-1b1bf5 fails 4/4 at master's leave, 083522-ef98ea passes 8/8 acking under the gate); 3 moved to hunt.md by the lead (075504-7e2acd 0/20, 082337-266fae rules out a commit flight) |
| A2 | round 2 at 65ae73537 (pending): cause 1, test_linearizable_rejected (with the 300-round refusal stress) 50x, 4 copies stalled, TSan 261231-161334-ae003f; cause 2, foreign-save test 50x 261231-161350-7e3b1c, R6 test 50x 261231-161355-f9aaec, whole test_index_delete_node 4x 261231-161402-ff23ff (TSan, 4 copies stalled); test_index_delete_node + test_index_delete + test_index_delete_http + test_linearizable_rejected under ASan 261231-161409-7633f5. Round 1 at 6ef1bac80 passed: 8d3255, b39990, df4319, 613738 |
| A3 | cause 1: test_linearizable_rejected at mutant/tsan-unit-races-1b (fe5502465, master's run_blocking, its last error reference dropped 5 ms past the root's unlink) must FAIL, --fails-without, TSan with TSAN_EXTRA=ignore_interceptors_accesses=0:ignore_noninstrumented_modules=0 (Linux's defaults), 261231-203328-4cba63 (pending); control: the fix with the same late drop, 8x must pass, probe 261231-203330-0d164c (pending); local 8/8 fail vs 0/8 (Doing). The plain runs at head: 161334-ae003f. Superseded: mutant 1 (50215a, ea82df passed; its pause ran before the unlink). Cause 2: the foreign-save test at mutant/tsan-unit-races-2 (cc3dc54bd) failed as it must, 261231-091529-559044 (index_delete.cc unchanged since); the plain run at head 261231-161350-7e3b1c |
| A4 | [artifact] `.campaign/xapiand/journal/tsan-unit-races.md` Blocked on 1: the shard_group.cc diff |
| A5 | CI at the pushed head 65ae73537+ (pending) |

Other jobs examined: 075502-b1d264 (index_delete 0/20 at master by load alone), 082336-40e9d3 and 083444-7e20b1
(void: sleep_for ends the leave), 083445-8883e2 (R6 fails under fix 2a), 085150-8723ae (probe compile error),
090011-d2e07a (timing).

Lead message (the --inputs correction): no job of this quest passed --inputs; all so far are probes. Evidence
jobs will pass bare globs `--inputs 'src/**,CMakeLists.txt,cmake/**,tests/**'`; nothing to resubmit.

## Result

<When the round's jobs pass: what changed, its measured effect with numbers and the jobs behind them,
and what it leaves open. Results and how it works go in the docs of the repository it changed
(docs/perf/, docs/mechanisms/, a library's own); name them here. `campaign map` shows this.>

## Rulings I made

- A3 cause 1's mutant 1b sets Linux's TSan interceptor defaults through the job's env (stress-x.sh's TSAN_EXTRA),
  not in the test: Darwin's defaults hide both accesses (a free and libc++'s string copy are interceptor accesses),
  and a test change would void the round's A2 jobs (inputs tests/**). CI's Linux TSan uses those defaults already.
  The harness script must stay unchanged until 4cba63 and 0d164c end (its bytes are the jobs' identity).
- Local builds use a private FETCHCONTENT_BASE_DIR (~/.scratch/xapiand/tsan-unit-races/deps): the home .deps
  subbuilds are Unix Makefiles (Ninja refuses them) and its sources are behind this branch's pins (datetime).
- A3's mutant for cause 1 pauses master's done callback 5 ms after it signals: unpaused, the loop drops its
  references before the caller reads on macOS (0 of 20, 082035-80f0d9), so CI's slow loop is modeled by the
  pause; the probe at the fix with the same pause at the same point is its control.
- Fix 1 moves the work into a named local inside the try rather than a co_await temporary: the frame's end at the
  block's close does not rest on how a compiler orders a co_await temporary's destruction during unwinding.

- Load model: 4 copies at once, each paused 0.3-0.6 s every 2-4 s (root-leave3-tsan's), not a loaded ctest -j4:
  the three binaries alone build in 30 min; nothing reproduces here by load, so the causes rest on
  deterministic probes.
- Cause 1 is fixed by ownership (the quest's preferred A2 shape), not a suppression: the loop's late reference
  is real, only its memory effect is hidden from TSan.
- R6's test sees the second leave wait through the existing `index_delete::counted` seam (fired once a remove
  counts itself at the gate), set only after the first leave paused at its ack: no new seam.
- A3's mutant keeps the rewritten tests and reverts only index_delete.cc, so it shows the ack's order alone.
- at_a_leaderless_replica: the leaderless setup is shared by the 503 test and the new stress test.
