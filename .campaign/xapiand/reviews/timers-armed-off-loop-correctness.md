# timers-armed-off-loop review: correctness

Commit: 432b7f3731dd1e00d6adec3b2f0f941940fc5517
Verdict: APPROVE
Date: 2027-01-01

## Evidence I relied on

None passed yet. The seven round-1 jobs were all queued when I reviewed: 270101-225154-67980d, 270101-225203-67f890,
270101-225205-72922b, 270101-225215-633f85, 270101-225251-ce32b1, 270101-225254-40ed8b and 270101-225257-c501b1.
CI at 4cba5e014 was still running. Landing waits on them: their A1-A3 and A5 results are the suite's claims, and
nothing below stands in for them. The review reads the code at 432b7f373. 4cba5e014 differs only in the journal.

## What I checked myself

By reading the code, against task-src (the FetchContent checkout in the worktree) and asio:

1. Deadlock in the drop that waits. An AsioHost drop waits only in phase `firing`, and only off the loop. A fire
   runs only inside the loop's handler (host_asio.h:100-110), so a stopped loop never leaves a drop waiting. A drop
   inside its own fire, including one through a resumed frame, runs on the loop and does not wait
   (host_asio.h:119-128). A drop on the loop while it fires another node finds that node armed or fired. What each
   fire callback does:
   - Every fire callback in src/ posts or settles. `deadline_fire` requests its state. The cancel callbacks it runs
     either set events (single_flight.h:120, wide_search.cc:66, shard.cc:964) or take `IndexGates::mtx_` and set one
     (index_delete.cc:153).
   - `task::event::set` resumes through `resume_on`, which posts, and `asio_scheduler::post` always posts
     (task_asio.hh:77).
   - So no fire blocks on the dropping thread. `mtx_` is never held across an Expiry drop: in `write` and `enter`,
     `co_return` destroys the inner `lock_guard` before the outer `expiry`, and `remove` and `pass` drop it by
     throwing after the lock scope.
   - No fire drops a timer, so two loops cannot wait on each other's fires.
2. The phase machine. One CAS out of `armed` decides the winner: the fire (`firing`) or the drop (`dropped`). The
   node is touched only by the winner, and the fire's handler reads it only after a successful CAS.
   - Drop before the posted arm: the arm skips (the load in the posted lambda), and even without that check the
     handler's CAS would fail.
   - Order between the drop and the fire: the fire's release store of `fired` pairs with the drop's acquire load, so
     the node's reset happens-before the drop returns.
   - Lifetime: the posted arm, the posted cancel and the wait handler each hold the `State`, so the last reference
     and `~steady_timer` die on the loop, or in io_context destruction (asio's documented handler-owns-object
     pattern).
   - Constructing the `steady_timer` off the loop is thread-safe in asio: the service lookup is locked, and
     `construct()` does not touch the queue.
3. The fast path. `runs_here()` is `io_->running_in_this_thread()` on an io_context run by one thread
   (task_asio.hh:52 and :101), so it is exact. Drop and arm on the loop add one call-stack TLS test each, plus the
   CAS. Fires add the store and `notify_all` (see N1). Both are negligible against asio's timer-queue work on
   `take_turn`'s per-request deadline.
4. Counted. `arm` and `cancel` forward to the loop's `asio_scheduler`. The arm comes from `sleep_awaiter::await_suspend`
   inside the pump, on the loop. The cancel comes from `hop` through `post_call`, also on the loop, or at teardown,
   when the scheduler is closed (task_asio.hh:146 allows it then). The `counted()` reorder is right by C++ rules:
   a coroutine's locals are destroyed before its parameter copies, so `body` dies before `run` (see N2).
5. BlockingScheduler's new drop rule. The only new behavior is that a cross-thread drop waits for a running fire.
   That fire posts or settles (item 1) and drops `m_` while it runs, and `fired_.wait` releases `m_`, so the fire's
   own posts cannot deadlock against the drop. A drop on the driving thread (`firing_thread_`) returns. I found no
   caller that relies on the old immediate return.
6. The sweep. I spot-checked four rows, all as the journal says:
   - control_plane.h:143 Periodic: armed and dropped in one block on the tasks' host.
   - pool.cc:557: armed in a post; the fire extracts the timer on the loop; `close()` posts the clear.
   - index_delete.cc:175, :199, :234, :290 and :828: Expiry on `timers_`, the control host.
   - index_resolver_lru.cc:527: `Host::current()`.

   I also grepped src/ for `start_timer`, `deadline<`, `Host::Timer`, `arm(` overrides, `engine::sleep_for` and
   `task::sleep_*`. Every hit is a journal row or one of its "not Host timers" lines; the sweep missed none.
7. The original race (TSan log of 270101-185534-84bc3c): `~Armed` in `IndexGates::write` on an HTTP reactor's Counted
   pump, racing the control loop's `wait_handler`. After the fix that drop takes the posted-cancel path.

Probe job (queued when I wrote this):
- 270101-230437-d10bc6, from `.scratch/xapiand/review-timers-armed-off-loop-correctness/mutants.sh`. It makes one
  debug build with two env-gated mutants of host_asio.h in its own build dir and restores the slot's file afterwards.
  - M1 (`MUT_NO_WAIT`): an off-loop drop does not wait for a running fire.
  - M2 (`MUT_HERE_FALSE`): no on-loop exemption, so a drop inside its own fire waits on itself.

  It runs the stress case once unmutated (it must pass), M1 five times and M2 once under a 60 s alarm. It exits 0
  only if every mutant run fails or hangs. If it exits non-zero, N3 becomes blocking: a fix must add a deterministic
  AsioHost drop-during-fire test.

## Findings

| ID | Blocking | Kind | Introduced | Finding | Evidence | Fix | Class | Regression |
|---|---|---|---|---|---|---|---|---|
| N1 | no | nit | this branch | The doc's cost line ("two uncontended atomic operations ... notify_all skips the wake") is inexact on libc++. `notify_all` on a 1-byte atomic is an out-of-line call that does a seq_cst fetch_add on a global contention-table slot on every fire. It costs only fires and is negligible next to asio's queue, but the doc should say so. | host_asio.h:109; docs/mechanisms/host-timers.md:37 | Reword the doc, or notify only when a drop flagged that it waits | timer drop waits for its fire | "" |
| N2 | no | gap | this branch | The `counted()` reorder (`body` declared after `run`) has no fails-without test. `test_a_request_torn_down_asleep_unfiles_before_its_counted_goes` most likely passes without it: the destroyed `Counted` still sits in the live frame, so its `host_` reads back fine and `armed_timers()` is 0 either way. The reorder is correct by the destruction order of locals and parameters. | host_asio.h:266-267; test_host_timers.cc:324 | Optional: a debug-only poison in `~Counted` that `cancel` asserts on | Counted lifetime in teardown | "" |
| N3 | no | gap | this branch | No deterministic AsioHost test forces an off-loop drop while the fire runs; BlockingScheduler has one (test_host_timers.cc:250). The stress case reaches it by chance (racing drops within a 50 us fire spin) and does not report how many drops hit the wait. Probe 270101-230437-d10bc6 (M1) measures whether the stress case kills the mutant; blocking if it survives. | test_host_timers.cc:131-220 | A deterministic case like :250 for AsioHost, or report the count of drops that waited | timer drop waits for its fire | "" |
| N4 | no | nit | this branch | The off-loop drop reads `state_->timer.get_executor()` off the loop while the loop may run `expires_at` or `async_wait` on the same object. These are different members, so it is not a data race, but it breaks the doc's "every Asio call on the timer runs on the loop". `scheduler_.executor()` is the same executor. | host_asio.h:132 | Post to `scheduler_.executor()` | Asio calls on the loop | "" |

## Not run

- Probe 270101-230437-d10bc6 was still queued (43 jobs ahead on the host). The lead reads its RESULT line.
- I did not check shutdown ordering for an `Armed` that outlives its AsioHost's io_context. The old code had the same
  contract: `timer.cancel()` on a dead io_context. The new code also calls `runs_here()` on the scheduler and posts
  to its executor. The doc relies on phase 4 running after every frame. I did not verify that for IndexGates'
  Expiry held by HTTP request frames at server shutdown: a hunt candidate, not this quest.
- No TSan or platform runs of my own. Those are the contributor's jobs and CI's.
