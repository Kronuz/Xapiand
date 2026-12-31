> Status: CURRENT (2026-11-03) the control plane, the caches and the stop as built through phase 7c step X6, the task C3 wave and X-POOL step 3; the design is `docs/design/phase7c.md` D1, D11, D13, D14, D16.

# The control plane and the caches

## What

The control loop runs the node's own work as tasks on its host: the setup, the shutdown checks, the signal reader, the minute housekeeping and the debounced autocommit. Nothing on it
waits on a thread. A task that has to wait awaits a timer, an event or a chore, and a `stop()` ends one that waits at once. The schema and settings caches take no lock across a read, and
concurrent first uses of one schema, or of one index's settings, read it once.

## How

```
 control loop (reactor::Reactor + AsioHost)
   signal_loop        co_await the self-pipe read              (cancelled by join)
   Periodic           timer 60 s -> schemas->cleanup()
   Debounce<Endpoint> touch() from any thread -> one watch task per pending key -> committer_commit -> run_detached(autocommit_and_rearm)
   setup, shutdown checks   spawned by the loop's signals
```

1. **`control::Tasks`** (`src/control_plane.h`) spawns a task on a host and counts it until it ends; `join` runs the stopped loop on the main thread until the counts reach zero. A task
   that throws is logged, except the node setup and the shutdown checks, which end the process (`XapiandManager::control_task_failed`, status 70 or the `SystemExit` code, through the path a
   negative signal takes). The signal reader logs a signal that fails to run and reads the next. The housekeeping tick and an autocommit log their failure and are tried again.
2. **`control::Periodic`** runs the minute housekeeping, the schema cache's cleanup. Its wait is an event that the host's timer or `stop()` sets, so a stop does not wait out the minute. Idle
   indexes are closed by the index catalog's sweep, not here (`index-registry-on-catalog.md`).
3. **`control::Debounce`** is the autocommit. A write calls `XapiandManager::schedule_autocommit` (a lock on a small map, `touch`); the first touch of a key starts a watch
   task, a later one moves its target (`busy` after the touch, never past the first touch plus a random 8 to 10 s) and the key fires once it has been quiet for `debounce`. `stop()` ends the watchers without firing: closing an index commits what it has pending, so nothing is lost. After
   `stop()`, `touch` returns false and the writer commits now. An autocommit that leaves a merge pending, or whose turn did not come, touches its key again (x-pool D8).
4. **`SingleFlight<Key, Value>`** (`src/single_flight.h`) is the caches' single flight. The first caller of `run(key, load)` loads; the others wait on a `task::event` and get the value, or
   the error. A leader that was cancelled or whose frame was destroyed leaves its waiters to load for themselves. The map's lock covers a lookup or an erase.
5. **Where a flight is used.** `SchemasLRU` joins one flight for an index's schema metadata and one for a foreign schema, only on a first use (nothing cached) and only outside a nested load
   (`context` empty): a nested load never waits for a flight, so a load cannot wait for itself. The resolver joins one flight per index for `load_settings`, unless the call is a reload. The
   maps' own locks stay short (O(log n) lookups, inserts and trims) and are never held across a read.
6. **Startup reads.** `preloadStopWords()` and `preload_mime_types()` read their files in `XapiandManager::init()`, before any listener opens; a lookup after that reads an immutable table.
   `kind_of` is gone with the Xapian engine, the census is compiled out of every gate build, and nothing in Xapiand, strata or prospect calls the spinning
   `published_position`, so inventory J has no read left on a request path.
7. **The node name** is read and saved by `run()` on the main thread, before the loop exists.

## The stop: its order and its one bound

A signal reaches a task on the control loop, which runs `shutdown_checks`: the loop keeps running while requests are in flight (`http_clients`), and ends when they are done or after the old
`try_shutdown` retries (up to about 45 s measured). Then `join()` runs on the main thread, with one deadline, `XapiandManager::shutdown_write_bound` after it starts (35 s: the longer of a turn's deadline,
`DB_TIMEOUT` = 30 s, and the reactors' default grace, 5 s, plus the 5 s reserve for the registry and the responses). Every step below ends by it:

1. The housekeeping stops, the signal read is cancelled, and the control tasks drain (`drain_control`) until what is left of the budget is the HTTP stop's two graces: a detached task that
   cannot end (an autocommit waiting for an index a request or a held chore keeps) does not take the requests' time.
2. **Stop 1, the HTTP service**: `http::HttpAsioService::stop()` on a thread of its own (`shutdown_wait::wait`, `src/shutdown_wait.h`). It requests every session's and request's token, closes the acceptors, lets the sessions finish
   within the grace, closes the sockets stalled peers still hold, lets them finish within a second grace, then stops the loops: `stop()` returns within twice the grace. `join()` sets the grace from the
   budget that is left when this step starts, `max(250 ms, (left - 5 s) / 2)` (`XapiandManager::http_shutdown_grace`): 15 s when nothing else took time (14.25 s with a cluster, whose unbind keeps the bound's last 1.5 s), so the stop takes at most 30 s and 5 s remain for the
   autocommits and the registry. An admitted write waits for its turn for at most `DB_TIMEOUT` (30 s) from its admission, which is before this step, so it applies or answers 503 within twice the grace and is not
   destroyed while the budget has time; its client is answered only when that happens within the first grace, since the connections of what is left are cut after it. A stalled client holds the stop for the first grace.
   A read ends at its next checkpoint; a write still waiting when the grace runs out is left suspended for the phases below.
   Then the tasks left suspended on the stopped loops (on a turn, a chore, a body read) go, in task's teardown phases (task `docs/design/cancellation.md` D8):
   `IndexChores::cancel_all()` drops every index's queued chores (their awaiters resume with `task::cancelled`) and waits for the running ones, to the deadline: one still running there runs in the awaiter of a suspended task, so the stop is abandoned instead and nothing below runs; `HttpAsioService::close()` closes
   every reactor's scheduler (`post` drops, `spawn` destroys its task); then `destroy_roots()` destroys the tasks still suspended on them, which releases their turns and shard uses before the indexes close. A task is counted by its
   frame, and the control plane's published wakes are cleared by a scope guard, so a destroyed task leaves no count and no dead event behind.
3. **Stop 2, the autocommits**: the scheduler stops; the waits that had not fired are dropped, because closing an index commits what it has pending. Then it drains, and the control tasks
   with it, to the deadline. A task still unfinished there is inside index work (a turn, a commit, a group's checkpoint) whose awaiters its frame may not outlive, so the stop warns ("The control
   loop's unfinished tasks are left running") and is abandoned with the loop running. Otherwise the control loop stops, and its scheduler closes and destroys its roots: every root that may hold
   a pin is gone before Stop 3 awaits every pin (x-pool C24).
4. **Stop 3, the indexes**: `DatabasePool::finish()` and `join()` await the catalog's shutdown, which commits each index through its entry and closes it once unpinned, polling in
   slices of at most 500 ms.
   Then `cluster::Server::unbind`: a closed node's own root closes and the cluster transport drains and unbinds, by the same deadline (D245); past it the stop is
   abandoned as below, the cluster's tasks left running (`docs/mechanisms/node-teardown.md`). With a cluster, the deadline's last `Server::unbind_reserve` (1.5 s) is unbind's: the steps
   above that go on past their own end (the control drain ahead of Stop 1, Stop 1's graces) end by `Server::before_unbind(deadline)`; the steps whose end abandons the stop (Stop 1's wait,
   the chores' cancel, Stop 2, Stop 3) keep the deadline, and the quiesce its slice ahead of the graces (`XapiandManager::stop_bounds`, stop.md "The bound of each step").
5. **Stop 4, the journal** finishes (closing an index appends to it, so it comes after the indexes; see `journal-durability.md`); **Stop 5, the fsync threads** finish.
6. The hosts are destroyed before the service whose io_contexts they post to; then the registry (and with it the `WorkPool`), the logs and the schemas.

D16 states this order: the acceptors close at the start of `join()`, after the clients wait, and the loops stop before the indexes close (the registry closes on the main thread, so it needs none). The
order is logged (`Stop 1` to `Stop 5`) and tested (`test_node`: `test_the_stop_runs_in_its_stated_order`).

If the service has not stopped by the deadline, or an index is still in use at it, the stop logs what was unfinished (requests in flight per loop, and each index whose turn or references are held), keeps
the service alive for the thread that still waits in it, finishes the journal and the fsync threads, and exits with status 75 (`EX_TEMPFAIL`) after flushing the log, without destroying what the abandoned
threads use. A write that was not acknowledged was never promised to be durable; an acknowledged one is in the journal.

A second SIGINT or SIGTERM from the start of `join()` on (`XapiandManager::shutdown_signals`, counted by the signal handler) ends the wait and the registry's at once, with the same report and exit.
The worst case after the graceful wait for clients is the one bound, 35 s, and the flush of the logs, which has no limit of its own. The control tasks' and the autocommits' drains end by the same deadline.
`site/src/content/docs/options.md` ("Stopping the node") tells operators.

## Limits

- The control loop's probe stays at its 100 ms idle interval unless something calls `note_activity()` on it; a task started with `Tasks::spawn` does not. Tests keep it at 1 ms by hand.
- A hung disk keeps a chore running and its index's turn held past the bound: the shutdown abandons that index and exits 75, and the next start replays its log.
