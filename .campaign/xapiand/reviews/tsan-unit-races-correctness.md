# tsan-unit-races review: correctness

Commit: c8547ffb3a905602d09094d7eb3d1266d74bce68
Verdict: APPROVE
Date: 2026-12-31

The head's code is 65ae73537's (c8547ffb3 changes only the journal), so the round's jobs at 65ae73537, b561b7e8f
(mutant 1) and 4fb8e3e94 (control) are this head's evidence. They were still queued or running when I wrote
this. Landing already waits for them (A2, A3), so this APPROVE covers the code, and each job must end as its row
under "Not run" says.

## Evidence I relied on

- 261231-091529-559044: the foreign-save test fails at mutant/tsan-unit-races-2 (master's index_delete.cc, the
  tests at the fix). index_delete.cc is unchanged since, so it still stands as fix 2's fails-without.
- Round 1 at 6ef1bac80 (8d3255, b39990, df4319, 613738) passed; index_delete and both tests are unchanged by the
  master merge. That is context only: the reruns at the head are the evidence.
- Pending, the round at 65ae73537: TSan 50x of each fixed test (161334-ae003f, 161350-7e3b1c, 161355-f9aaec), the
  whole test_index_delete_node 4x (161402-ff23ff), ASan over the four delete and refusal binaries (161409-7633f5),
  fix 1's mutant must FAIL (161341-50215a), and the control must pass (161345-9706b6).

## What I checked myself

I read the code and ran no probe jobs. I read the pinned task library (Kronuz/task 477a7d3,
`task/coroutine.hh`: `run_then`, `spawn`, `task::operator co_await`, `sync_wait`).

1. Fix 1 (`src/database/shard_group.cc:860-887`) answers question 1 on the throw and success paths.
   - On master, `run_then` keeps the work task as its own parameter. It calls `done(e)` while that frame's
     `promise.error` and the copy `e` are still alive, and it drops both only after the caller can wake. When
     the worker is the last owner, `~Error` runs on the worker, and the only ordering TSan could see is the
     refcount inside libsupc++/libc++abi, which TSan does not instrument. That is the CI stack.
   - At the head, `running` is a local of the try block, so unwinding from `await_resume`'s `rethrow_exception`
     destroys the inner frame (and every child frame it owns) before the handler runs. The dependent exception
     ends with the catch. `failed` is the only reference left, and it moves into `error` under the lock before
     the notify.
   - After the unlock, the outer frame holds a moved-from `work`, references and no error. `run_then`'s `done`
     is the fire-and-forget lambda and receives a null `e`. Nothing on the worker touches the caller's
     `mtx`/`cv`/`error` after the unlock.
   - The success path also drops the work's frame before the signal. The lambda captures nothing, so it has
     no dangling-closure hazard.
   - "Cancel" through a token is the throw path. A spawn destroyed unrun (a closed root list) or a root
     destroyed at teardown never signals, so the caller hangs. Master does the same; that is N2.
2. Fix 2 (`src/database/index_delete.cc:744-781`) answers question 2.
   - A drop still happens only at a tombstone that names this node, read under this node's gate. Such a
     tombstone cannot be erased until this node acks, and the ack is now under that same gate. A second leave,
     or a create, that waited at the gate therefore reads either the erase (`absent`, false) or a record made
     anew (no `tombstone_holders`, false). It drops nothing and acks nothing.
   - After an ack answered unknown, the loop releases and retakes the gate. Whatever runs in between rereads
     under the gate, and the replace stays a compare-and-set at the stamp read under it. So a stale leave still
     cannot remove a re-created index (R6), and `docs/mechanisms/index-delete.md:61-63` states that order.
   - Deadlock: only request paths take `IndexGates` (`index_resolver_lru.cc:517`, `schemas_lru.cc:98`,
     `search_views.cc:3062`, `index_delete.cc:746,944`), always with `co_await`. A root's `replace_attributes`
     takes none. The leave already held the same gate across `server.read` and `drop_holding`, both root and
     chore waits, so holding it across the ack adds no new kind of wait. `enter` (a foreign save) waits only on
     `removing`, and the leave waits on nothing that the save holds.
3. Proof (question 3).
   - Mutant 1 (`b561b7e8f`) is master's `run_blocking` with a 5 ms sleep after the lock's scope, outside it, at
     the point where master's worker still holds `e` and the frame. The sleep adds no access; it only holds open
     master's existing window, as a preempted CI loop does.
   - The control (`4fb8e3e94`) puts the same sleep at the same point in the fix. A FAIL at the mutant with a
     pass at the control therefore shows the late reference, not the pause.
   - Fix 2's mutant reverts only index_delete.cc.
   - The tests judge states the node reaches: values of each refusal over 300 rounds, seams (`acking`,
     `counted`), `second_left`, `ackings == 1`, `whole("fs")` and the re-created document. The two 500 ms sleeps
     only give a wrong order its chance to show; 559044 shows that they catch it.
4. Release criteria (question 4): I found no acknowledged loss and no wrong answer. N3 is a transient,
   retryable 503 in a window that is new and narrow.

## Findings

| ID | Blocking | Kind | Introduced | Finding | Evidence | Fix | Class | Regression |
|---|---|---|---|---|---|---|---|---|
| N1 | no | gap | main | `cluster/membership_root.cc` `spawned`/`blocking` has the same late release as master's `run_blocking`. `[p](std::exception_ptr e) { p->set_exception(e) }` wakes the `.get()` waiter while `run_then`'s frame (its `promise.error`), `e` and the closure's `p` still own the error, and they drop only afterwards on the root's loop. It is reached through `blocking(...)` at `:1305`, `:1319`, `:1324`, `:1489` and `:1520`. CI has not flagged it. It is a hunt candidate in the same class, not this quest's cause. | src/cluster/membership_root.cc:76-90 (read, no probe) | The same shape as fix 1: a coroutine wrapper whose `try` holds the work as a local and signals last. | an error crossing to a blocked caller is owned by that caller alone when it wakes | "" |
| N2 | no | gap | main | `run_blocking` waits forever if its spawn is destroyed unrun (a closed root list: "t and done are destroyed at once, unrun, and done is never called") or if its root is destroyed by `destroy_all` at teardown. Master does the same. It is a possible hang at stop, not a race. | src/database/shard_group.cc:869,883; task/coroutine.hh `spawn` (pinned 477a7d3) | none here; hunt candidate | blocked caller always woken | "" |
| N3 | no | nit | this branch | While a leave's ack is in flight under the gate, an open with create at the path answers 503 "being deleted" (`pool.cc:895`). It does so even after the root has committed the erase, until the ack's answer returns. A peer that places the new incarnation's replica here inside that one round trip gets a retryable 503. Before the change it would have met the tombstone, which is also a 503, only earlier. No loss and no wrong answer. | src/database/pool.cc:895, src/database/index_delete.cc:775-779 | none needed; noted | gate covers the ack | "" |
| N4 | no | nit | this branch | `run_blocking` now repeats the ownership shape of `task::sync_wait` (the work moved into a local of a `try`, then signal last). One mechanism could serve both: `task::sync_wait` over a wrapper that does `co_await task::schedule_on{scheduler}` and then awaits the work. | src/database/shard_group.cc:869-881; task/coroutine.hh `sync_wait` | optional | one blocking bridge | "" |

## Not run

- No probe jobs and no local TSan build.
- The round's jobs: 261231-161334-ae003f, 261231-161350-7e3b1c, 261231-161355-f9aaec, 261231-161402-ff23ff and
  261231-161409-7633f5 must pass. When 261231-161341-50215a ends, the lead reads its output: the FAIL
  must be a "WARNING: ThreadSanitizer: data race" with `engine::Error::~Error` (or the exception's free) on the
  loop thread against the caller's read of the message, not a timeout or a crash. 261231-161345-9706b6 must pass
  10 of 10.
- N1 has no probe showing it reachable under TSan in a unit test.
- I did not check multi-node behavior of the ack under the gate beyond reading the code. The cluster suites in CI
  (A5) carry it.
- Failure 3 (test_node.cc:4142) is moved to hunt.md by the lead's D247 ruling, and I did not review it.
- This reviewer runs as a subagent, not a titled session.
