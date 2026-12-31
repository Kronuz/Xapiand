# tsan-unit-races: journal

State: working (A1: probes at master queued, 261231-075454-a4aa24 builds build-tsan)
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
- Cause 2 (hypothesis, probe 082336-40e9d3): the CI text "Index fs is being deleted" has no quotes, so it is
  src/cluster/shard_map.cc:808 (placement), not search_views.cc:3103 (repr quotes). The foreign save waits on
  fs's gate, which the leave frees at src/database/index_delete.cc:770 (end of the gate scope) before its ack
  erases the tombstone (:775-779); a save let in between places into the tombstone and answers 503.
- Cause 3 (hypothesis, probe 082337-266fae): the seed's autocommit (debounce 200-400 ms) or an owed checkpoint
  takes the turn after levels_index's check and waits on the held apply chore; the ack=none PUT waits for the
  turn to its 8 s budget (cluster/deadline.h:42) and answers 503 inside the test's 10 s.
- Probe refs (local, never land): probe/tsan-unit-races-fix (485de8b10, the run_blocking fix),
  probe/tsan-unit-races-why (fcc0ccabd: ack 1 s after the gate frees; PUT 600 ms after the hold).

## Next

1. Read probes 261231-075502-b1d264 (index_delete) and 261231-075504-7e2acd (test_node), name causes 2 and 3.
2. Mutant job: the new test at master's run_blocking must FAIL under TSan; the fix at a probe commit passes.

## Blocked on

- Lead (A4): src/database/shard_group.cc is blob-read-at-catchup's; fix 1 needs it. Diff, in
  ~/.scratch/xapiand/tsan-unit-races/run_blocking.patch:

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

Jobs prove criteria by their tags (`--for A1`); paste `campaign brief`'s generated table here.
Write the rows of [artifact], [decision] and [manual] criteria (a `path`, a decision id, who
checked what). A row cites only what proves its criterion: every job it names passed at the code,
or is a fails-without result that still holds; a proof job still running stays in its row, where
`land` waits for it. Name the other jobs you examined, failures included, below the table (`campaign brief`
lists failed jobs no journal names), and answer each message by its id (msg-N).

| Criterion | Evidence |
|---|---|
| A1 | pending probes at master e4a6b2bbc: 261231-075454-a4aa24 (linearizable_rejected 20x), 261231-075502-b1d264 (index_delete foreign save 20x), 261231-075504-7e2acd (test_node ack_none 20x); each 4 at once, stalled 0.3-0.6 s every 2-4 s, TSan, ~/.scratch/xapiand/tsan-unit-races/stress.sh |

## Result

<When the round's jobs pass: what changed, its measured effect with numbers and the jobs behind them,
and what it leaves open. Results and how it works go in the docs of the repository it changed
(docs/perf/, docs/mechanisms/, a library's own); name them here. `campaign map` shows this.>

## Rulings I made

<Decisions inside the quest's scope, so the reviewer can check them.>
