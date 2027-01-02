> Status: CURRENT (2027-01-01) the host's timers, read from src/engine/host.h and src/engine/host_asio.h on
> quest/xapiand/timers-armed-off-loop; local, not landed.

# Host timers

## What

`engine::Host::start_timer(at, f)` runs `f()` once at `at` on the host, unless the returned timer is
destroyed first. The rule: any thread arms a timer and any thread drops it. Once the drop returns,
`f` never runs; a fire already running on another thread ends before the drop returns. A node that
did not run is destroyed by the drop. `f` only posts or settles (a wake, a cancel request): it never
blocks, so a drop that waits for it waits no longer than that fire.

A request's gate deadline (`IndexGates`' `Expiry`) is the case that needs it: the deadline is armed
on the control loop's host from an HTTP reactor's thread, and dropped there when the wait ends,
while the control loop fires it.

## How: AsioHost

Every Asio call on the timer (`expires_at`, `async_wait`, `cancel`, its destruction) runs on the
loop's thread. On the loop's own thread (`asio_scheduler::runs_here()`, the io_context's own test)
`arm` sets the timer at once, as before; from another thread it posts the setting to the loop. A
shared `State` holds the Asio timer, the node and an atomic phase, which settles who owns the node:

| phase \ event | loop fire (handler, no error)        | drop on the loop              | drop off the loop                                  |
|---------------|--------------------------------------|-------------------------------|----------------------------------------------------|
| armed         | to firing; runs the node; to fired   | to dropped; destroys the node; cancels | to dropped; destroys the node; posts the cancel |
| firing        | (cannot happen: one fire)            | the caller is inside the fire: cancels (a no-op) | waits for fired; posts the release |
| fired         | (cannot happen)                      | cancels (a no-op)             | posts the release                                  |
| dropped       | does nothing                         | (cannot happen: one drop)     | (cannot happen)                                    |

The posted setting checks the phase first, so a timer dropped before the loop ran it is never set.
The posted cancel (or release) carries the last reference, so the `State` and its Asio timer die on
the loop. A loop that never runs again drops what is posted when its io_context is destroyed
(task's teardown phase 4), after every frame that held a timer.

The loop's own path adds one TLS test (`running_in_this_thread`) and two uncontended atomic
operations per timer; `notify_all` skips the wake when no drop waits.

## How: BlockingScheduler

`drive()` fires a due timer outside its lock and records it as firing. A drop that finds the entry
still filed takes it out and destroys its node; a drop from another thread that finds it firing
waits on `fired_` until the fire ends. A drop inside the fire (on the driving thread) returns.

## Counted

A debug build's `engine::Counted` (the scheduler of one request's work, `engine::counted`) forwards
`arm` and `cancel` to the loop's `task::asio_scheduler`, so `task::sleep_until` and `task::sleep_for`
file their wheel entries on the loop's timers in both builds. Its resumes, and a cancelled sleep's
hop (through `post_call`), run on the loop's thread, where the wheel is filed. `counted` keeps the
work's frame in a local declared after the `Counted`, so a frame torn down asleep (teardown's phase
3) unfiles its entry through a `Counted` that is still alive.

## Tests

`tests/test_host_timers.cc`: timers armed and dropped from four threads while the loop arms, fires and
drops its own (a drop inside a fire included), each kept one firing once at or after its deadline and
none firing after its drop; a timer dropped before the loop set it; a BlockingScheduler drop that
waits for the fire; a request sleeping under Counted, woken by its time and by its token; one torn
down asleep. `tests/test_index_delete.cc`, `test_a_gate_deadline_armed_off_the_loop_races_its_fire`:
a gate wait whose deadline, armed from the waiting thread, fires as the wait ends.
