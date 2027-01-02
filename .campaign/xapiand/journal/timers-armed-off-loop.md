# timers-armed-off-loop: journal

State: waiting on jobs (evidence round at 432b7f373; ids follow) 270101-225154-67980d 270101-225203-67f890 270101-225205-72922b 270101-225215-633f85 270101-225251-ce32b1 270101-225254-40ed8b 270101-225257-c501b1
Quest: .campaign/xapiand/quests/timers-armed-off-loop.md (the lead's; never edit it)

Keep this current and commit it with the work, so a fresh contributor can continue. `campaign
status` reads State and the first step under Next. State is one of: working, evidence
round at <sha>, waiting on jobs <ids>, ready for review, fixing <findings>, blocked on <who>: <what>.

## Doing

- Round 1: AsioHost timers settle node ownership with an atomic phase (armed, firing, fired, dropped); every Asio call
  on the timer runs on the loop (off-loop arm and drop post there); an off-loop drop that finds the node firing
  waits for the fire. BlockingScheduler's cross-thread drop waits for a running fire too (one Host contract).
  Counted forwards arm/cancel to the loop's asio_scheduler; counted() keeps the work frame in a local after the
  Counted. Tests: tests/test_host_timers.cc (new, picked up by the tests/test_*.cc glob), one gate test in
  tests/test_index_delete.cc. Doc: docs/mechanisms/host-timers.md (with the phase x event table).
  Local debug build (quiet light): test_host_timers 18 checks ok, test_index_delete 954 checks ok.
  Mutant: quest/xapiand/timers-armed-off-loop-mutant = host.h, host_asio.h at b7ea10fda, tests kept.

## Next

1. When the jobs end: fill Evidence and Result; then a correctness review (the lead's).

## Blocked on

Nothing.

## Sweep (A4): every Host timer creation and drop in src/

Host::start_timer (AsioHost::arm / BlockingScheduler::arm), with the thread that arms, the one that drops, verdict:

| Site | Host | Arms on | Drops on | Verdict |
|---|---|---|---|---|
| control_plane.h:143 Periodic | tasks_.host() (control) | control loop (its task) | control loop (block end) | safe before and after |
| control_plane.h:294 Debounce | tasks_.host() (control) | control loop | control loop | safe before and after |
| database/pool.cc:557 DatabasePool::Timer::after | control AsioHost | control loop (posted) | loop: fire() extract, close() posts clear | safe before and after |
| database/index_delete.cc:92 Expiry, armed :175 write, :199 enter, :234 remove, :290 pass, :828 nudge | gates' timers_ = control AsioHost (pool.cc:965, manager.cc:548) | the request's thread (HTTP reactor, sync_wait) | same request thread | UNSAFE before (the TSan race, 270101-185534-84bc3c); safe after: posted arm, CAS drop + posted cancel |
| index_resolver_lru.cc:527 bounded | Host::current() | its own loop / BlockingScheduler | the frame's thread | safe; a frame that hopped threads drops safely after |
| database/pool.cc:399 take_turn | Host::current() | same | same | as above |
| database/pool.cc:451 caught_up | Host::current() | same | same | as above |
| database/pool.cc:2065 shutdown close | Host::current() = BlockingScheduler (sync_wait) | waiting thread | waiting thread | safe |
| database/pool.cc:2218 pin | Host::current() | same | same | as bounded |
| database/shard.cc:958 joined flight | Host::current() | same | same | as bounded |
| database/handler.cc:1671 wide search pins | Host::current() | same | same | as bounded |
| engine::sleep_for (host.h SleepFor): shard_group.cc:1239, server/search_views.cc:1135, :1152, :1290, engine/strata/shard.cc:510 | Host::current() | await_suspend's thread | the resumed frame (task::current()'s scheduler) | safe; cross-thread resume safe after |

Not Host timers, for completeness: cluster/membership_root.cc:834 `task::deadline<task::asio_scheduler>` (task's wheel
start_timer/drop_timer post off-loop themselves: safe). task::sleep_for/sleep_until on task::current()'s wheel:
database/shard.cc:1007, :2552, database/index_delete.cc:1014, manager.cc:202: filed on the scheduler's own thread;
under a debug build's Counted they threw "sleep_until on a scheduler without timers" before, and file on the loop
after (A3). Count: 12 Host timer rows (22 call sites), 1 unsafe (Expiry's 5 arms), 0 unsafe after.

## Evidence

| Criterion | Evidence |
|---|---|
| A1 | 270101-225203-67f890 (test_host_timers under TSan 5x, after build 270101-225154-67980d); fails-without 270101-225254-40ed8b (at the mutant, TSan build 270101-225251-ce32b1) |
| A2 | 270101-225205-72922b (gate tests incl. test_a_gate_deadline_armed_off_the_loop_races_its_fire under TSan 5x); 270101-225215-633f85 (debug: test_index_delete, test_index_delete_node whole) |
| A3 | 270101-225203-67f890 (TSan debug), 270101-225215-633f85 (debug test_host_timers); fails-without 270101-225257-c501b1 (at the mutant) |
| A4 [artifact] | this journal's Sweep; docs/mechanisms/host-timers.md |
| A5 [ci] | CI at the pushed head |

## Result

<When the round's jobs pass.>

## Rulings I made

- The loop test is `asio_scheduler::runs_here()` (the io_context's running_in_this_thread), not `Host::current()`:
  a HostBinding (manager.cc:1502 run_control) marks a thread between polls, where only the io_context knows.
- A drop off the loop that finds the node firing waits for the fire (atomic wait on the phase) instead of
  documenting a bound: TimerNode's fire only posts or settles, and task's cancel_callback deregistration waits for
  a running callback the same way. A drop inside the fire (on the loop) does not wait.
- A dropped node is destroyed by the drop (Timer's comment: "destroyed unrun"), on the dropping thread; a fired
  node is destroyed on the loop right after its fire.
- BlockingScheduler's Armed gets the same rule (waits for a fire running on the driving thread), so Host has one
  contract; its own cv (`fired_`), so post()'s notify_one never wakes a drop instead of drive().
- counted() moves the work into a local after the Counted: a frame torn down asleep unfiles through Counted::cancel,
  which must still be alive (parameters outlive locals in a coroutine frame).
