# tsan-unit-races: journal

State: blocked on lead: fixes 1 and 2 need files outside the set (shard_group.cc, index_delete.cc) and fix 2 a design ruling; cause 3 open
Quest: .campaign/xapiand/quests/tsan-unit-races.md (the lead's; never edit it)

Keep this current and commit it with the work, so a fresh contributor can continue. `campaign
status` reads State and the first step under Next. State is one of: working, evidence
round at <sha>, waiting on jobs <ids>, ready for review, fixing <findings>, blocked on <who>: <what>.

## Doing

One entry (a `-` bullet) per step, newest last; the live part of this journal (State, Next, Evidence,
open findings) stays under about 150 lines: `campaign journal <id> --trim` moves old entries out.

- A1 cause 1 (test_linearizable_rejected, CI 52944193108): src/database/shard_group.cc:804-822 run_blocking signals
  its caller from spawn's done callback, while the loop still holds two references to the error: run_then's
  frame (`e` and the task `t`, whose promise keeps `error`; .deps task.hh:722-733, promise_base::error :601) and
  done's by-value parameter. Those drop on the loop after the caller woke (TSan stack: ~task -> frame destroy at
  shard_group.cc:891 -> exception_ptr::_M_release -> ~NotLeader -> ~Error error.h:118). The refcount itself is
  atomic acq_rel in libstdc++ (eh_ptr.cc), so no thread reads freed memory; libstdc++.so is not instrumented,
  so TSan sees no edge from the caller's read (http_utils.h:62) to the loop's free: a false positive in effect,
  caused by a cross-thread exception_ptr that the loop keeps after the handoff. The other cross-thread errors in
  shard_group.cc (:1128, :1162: catch on the loop, hop home, rethrow) hand over a single owner and are clean;
  engine::sync_wait (src/engine/sync.h) resumes on the caller and is clean.
- Fix 1 (A2, A4): run_blocking wraps `work` in a coroutine that ends `work`'s frame inside its try, moves the error
  out and signals last, so the caller wakes as the only owner and frees it. Patch under Blocked on. Test:
  tests/test_linearizable_rejected.cc test_a_ready_point_s_refusal_is_its_caller_s_alone, 300 catch_up refusals.
- Probes at master e4a6b2bbc (macOS clang TSan, 4 at once, stalled): linearizable 0/20 (075454-a4aa24),
  index_delete foreign save 0/20 (075502-b1d264), test_node ack_none 0/20 (075504-7e2acd). This host does not
  reproduce any of the three by load; hunt.md:790's 1-of-30 repro was a first run after the build.
- Cause 2 (A1, shown): the CI text "Index fs is being deleted" carries no quotes, so it is
  src/cluster/shard_map.cc:808 (placement), not search_views.cc:3103 (repr quotes). The foreign save waits on
  fs's remove gate, which the leave frees at src/database/index_delete.cc:770 (end of its gate scope) before its
  ack erases the tombstone (:774-779); a save let in between places into a tombstone that still names this node
  and answers 503. The DELETE answers 204 right at "acking" (timing probe 090011-d2e07a), so the window is
  the ack's root write, wider under TSan. Shown with the sharpened test (held at "acking"): master's leave
  fails it 4 of 4 (083521-1b1bf5, CHECK_FALSE(written) at :348, then 503); the leave acking under its gate
  passes it 8 of 8 (083522-ef98ea at probe/tsan-unit-races-ackgate2). The why-probe's sleep_for variant
  (082336-40e9d3, 083444-7e20b1) is void: task::sleep_for inside the step ends the leave (no "slept" line).
- Fix 2 (ack under the gate) breaks R6, test_a_stale_leave_keeps_a_recreated_index (:981, its second leave can
  no longer reach "acking" while the first holds it): whole binary at the fix, 2 of 108 checks failed
  (083445-8883e2, the other failure is that void sleep variant). R6 is a design case, so fix 2 is the lead's.
- Cause 3 (open): not reproduced here (0 of 20 at master, 075504-7e2acd). Ruled out: a commit flight taking the
  turn during the hold (probe 082337-266fae, the PUT 600 ms after the hold, 4 of 4 placed 202). Remaining
  hypothesis: the ready point owed at the PUT (shard.cc:421-446 ensure_ready, read_caught_up's read_applied on
  the held apply chore) when the shard's open ran catch_up before the lone voter led (shard.cc:660-667), so the
  PUT waits to its 8 s budget (cluster/deadline.h:42) and answers 503 within the test's 10 s. Next probe:
  print leadership_reads (shard.cc:426) and the placed body; tests/test_node.cc is root-close-answers-pending's.
- Cause 1 locally: the stress test does not reproduce on macOS clang/libc++ (0 of 20 at master's run_blocking,
  082035-80f0d9; 0 of 20 at the fix, 082037-9c78e8): the race needs CI's Linux gcc-13 libstdc++.
- Probe refs (local, never land): probe/tsan-unit-races-fix (485de8b10, fix 1), -why (fcc0ccabd),
  -ackgate (c93f9e102), -ackgate2 (5b3133172, fix 2 at head), -ackgate-time.

## Next

1. After the lead rules: commit fix 1 (and fix 2 or its alternative), push, and let CI's TSan job run the stress
   test (A3 for cause 1 can only fail on Linux gcc); mutant branches mutant/tsan-unit-races-1 (master's
   run_blocking) and -2 (master's leave) with --fails-without jobs; then A2's 50x runs, with bare --inputs globs.
2. Cause 3: the probe named above, at a probe ref of tests/test_node.cc.

## Blocked on

1. Lead (A4): fix 1 needs src/database/shard_group.cc (blob-read-at-catchup's). Diff below; also at
   ~/.scratch/xapiand/tsan-unit-races/run_blocking.patch and in probe/tsan-unit-races-fix.
2. Lead (decision): fix 2 needs src/database/index_delete.cc (no active quest holds it) and changes the delete
   mechanism's R6 contract (docs/mechanisms/index-delete.md: the ack runs with no gate held). Options:
   a. The leave acks under its remove gate (diff below): a writer the gate holds back never meets a tombstone
      naming this node. R6's second leave then waits at the gate, reads the erased or re-created record and
      acks nothing; test_a_stale_leave_keeps_a_recreated_index is rewritten to that (it keeps its point: the
      re-created index stays). Recommended: one invariant, the gate frees once the tombstone no longer names
      this holder.
   b. Keep R6; the placement's "deleted" for a create that waited on the gate runs index_delete::gone (as the
      view's write path does, search_views.cc:3100) and places once more. Touches manager.cc
      (root-close-answers-pending's) and may change test_a_foreign_save_into_a_tombstoned_index_is_refused.
   Until then the sharpened test in tests/test_index_delete_node.cc fails at this branch by design: not
   pushed, so CI runners stay free.

Fix 1 diff:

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

Fix 2 option a diff:

```diff
--- a/src/database/index_delete.cc
+++ b/src/database/index_delete.cc
@@ -727,7 +727,7 @@
 // This node's leave of `path`'s tombstone: its replicas of the record's groups, then its ack, which erases the record
 // when it is the last. Its drop runs under its own remove gate, at the record read under it: while that tombstone names
 // this node nothing erases it, so the path is not created again, and a second leave here reads it without this node.
-// The ack and the erase are replaces at the stamp read, with no gate held; an ack answered unknown is read back: a
+// The ack and the erase are replaces at the stamp read, under that gate; an ack answered unknown is read back: a
 // tombstone no longer naming this node (or no record) is the ack made, else it is sent once more. False when the
 // tombstone does not name this node (left already, or no delete).
 task::task<bool>
@@ -741,6 +741,7 @@
 		cluster::membership::RootRead read;
 		std::vector<NodeId> holders;
 		bool mine = false;
+		cluster::membership::AttributesAnswer acked;
 		{
 			auto gate = co_await pool.gates().remove(path, bound, {});
 			read = co_await server.read(path, bound);
@@ -770,12 +771,13 @@
 				co_await drop_holding(pool, path, shard_keys(path, *read.record), std::move(groups), {}, bound);
 				holders.erase(std::find(holders.begin(), holders.end(), self));
 			}
+			co_await at("acking");
+			// The holders less this node; none left: the replace is the erase (the root stores no empty tombstone).
+			// Under the gate: a writer it holds back meets no tombstone that still names this node.
+			const auto deadline = bound.deadline();
+			acked = co_await index_delete::send_root_write<cluster::membership::AttributesAnswer>("ack", path, sends++, deadline,
+				[&] { return server.replace_attributes(path, read.stamp(), cluster::tombstone(std::move(holders)), deadline); });
 		}
-		co_await at("acking");
-		// The holders less this node; none left: the replace is the erase (the root stores no empty tombstone).
-		const auto deadline = bound.deadline();
-		auto acked = co_await index_delete::send_root_write<cluster::membership::AttributesAnswer>("ack", path, sends++, deadline,
-			[&] { return server.replace_attributes(path, read.stamp(), cluster::tombstone(std::move(holders)), deadline); });
 		if (acked.outcome == cluster::membership::AttributesAnswer::Outcome::unknown) {
 			++unknowns;
 			left = mine;
```

## Evidence

| Criterion | Evidence |
|---|---|
| A1 | [artifact] causes in Doing: 1 at shard_group.cc:804-822 (CI 52944193108 stack; not reproducible on macOS libc++: 075454-a4aa24, 082035-80f0d9); 2 at index_delete.cc:770 vs :774-779 (083521-1b1bf5 fails 4/4 at master's leave, 083522-ef98ea passes 8/8 acking under the gate); 3 open (075504-7e2acd 0/20, 082337-266fae rules out a commit flight) |
| A2 | none yet: blocked (Blocked on 1, 2) |
| A3 | none yet: the tests are on the branch (fd54ba659, 1e4226344); mutant jobs follow the fixes |
| A4 | [artifact] Blocked on 1: the shard_group.cc diff |
| A5 | CI not run: branch not pushed (Blocked on 2) |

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

- Load model: 4 copies at once, each paused 0.3-0.6 s every 2-4 s (root-leave3-tsan's), not a loaded ctest -j4:
  the three binaries alone build in 30 min; nothing reproduces here by load, so the causes rest on
  deterministic probes.
- Cause 1 is fixed by ownership (the quest's preferred A2 shape), not a suppression: the loop's late reference
  is real, only its memory effect is hidden from TSan.
- at_a_leaderless_replica: the leaderless setup is shared by the 503 test and the new stress test.
