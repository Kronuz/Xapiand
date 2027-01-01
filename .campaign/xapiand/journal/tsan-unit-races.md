# tsan-unit-races: journal

State: waiting on jobs 261231-183435-ea82df 261231-183438-665a03 and CI (the lead's): A3 cause 1's mutant 50215a passed 2 of 2 runs (no race seen, so it proves nothing); ea82df runs the mutant 24 times, 4 at once, stalled (must FAIL), 665a03 the same at the control (must pass). If the mutant still passes, A3 cause 1 needs another mutant shape (the lead decides). The other round jobs passed: ae003f, 7e3b1c, f9aaec, ff23ff, 7633f5, control 9706b6.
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

## Next

1. Read the round's jobs (State); a failure is fixed at its cause, its test first. Then the lead's correctness
   review covers both fixes.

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
| A3 | cause 1: the refusal stress test at mutant/tsan-unit-races-1 (b561b7e8f, master's run_blocking, the loop dropping its references 5 ms after it signals) must FAIL, --fails-without, TSan 261231-161341-50215a; control: the fix with the same 5 ms pause, 10x, must pass, probe 261231-161345-9706b6; the plain runs at head: 161334-ae003f. Cause 2: the foreign-save test at mutant/tsan-unit-races-2 (cc3dc54bd) failed as it must, 261231-091529-559044 (index_delete.cc unchanged since); the plain run at head 261231-161350-7e3b1c |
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
