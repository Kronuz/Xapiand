# deposed-turn-held: journal history

Doing entries trimmed from the journal, oldest first.

- Forensics (seed 151, job 261230-200104-f58831 a1): node2 led `gate` in term 1; exactly one HTTP request was
  unanswered at its SIGSTOP (3529 arrivals, 3528 answers): a prefix `GET /gate/k7` at 09:10:57. It never answers:
  shutdown at 09:20:56 still reports "HTTP is busy". The turn is held throughout (autocommit busy every 30 s), so the
  GET is the holder or is stuck beside it. A prefix GET's turn: `ShardEndpoint::fresh` (pool.cc:467) ->
  `take_turn` (pool.cc:390; caught_up only when `unapplied_`) -> `engine_->refresh()`, a chore that runs on the
  group's chore behind its applies (test_pool `test_a_group_index_is_used_on_its_chore`).

- Unbounded awaits under a turn found by reading (strata b0d2321f, consensus 1f288fc): strata `group::propose`'s
  `co_await p` after placement ignores the token (ends at this replica's apply of the placement index);
  `read_applied`'s `applied_at` and `on_chore` ignore it; `read_caught_up` (the ready point, ensure_ready under a
  write's turn) passes no token at all; `checkpoint_held` waits `release_since` for a Sending flight's release, a
  leader-side event (commit's checkpoint and the pressure checkpoint run under a turn); the strata chore queue halts
  while `hold_`/`installing_`/`stalled_`/`build_parked_`, and a refresh queued behind it waits with it.

- Probe: tests/test_deposed_turn.py (3 processes, load on every node, SIGSTOP the `dt` leader 5-8 s per round, the
  deposed node must serve within 16 s, every node stops within 40 s) over a build with temporary stage
  instrumentation (~/.scratch/xapiand/deposed-turn-held/xstage-instrumentation.patch, never committed): a busy
  refusal prints the holder's stage.
- Runs at master+switch (31f634fde), instrumented: CASE install passes (the deposed leader truncates its term-1
  entry by append, its waiter answers `superseded`, the turn frees; no install: the new leader's log still covered
  it); CASE random 6 rounds pass; gate seeds 146 and 151 pass locally (122.5 s, 71.8 s; the host at load 38-74).
- Other awaits of the class, by reading: `read_applied`'s `applied_at` (:416) ignores its token but wakes at any
  later applied entry (upper_bound), so it is delayed, not stuck, while entries flow; `read_caught_up`
  (shard_group.cc:844, the ready point under a write's turn) passes no token, but consensus refuses pending reads
  NotLeader at step-down (core_election.h:32); `checkpoint_held`'s `release_since` (:1497) ends on a flight's release,
  close, or fence, not on step-down (whether consensus releases a Sending flight at step-down: unverified); a
  refresh posts to the group's chore scheduler (GroupChores::run, shard_group.cc:1033) and waits only if that lane's
  thread blocks. Consensus releases snapshot flights at step-down (`follower` -> `release_snapshots(LeadershipLost)`,
  core_election.h:27), so `release_since` ends there.
- Reproduced at master+switch (31f634fde, instrumented): gate sigstop seeds 141-160 in three concurrent lanes, seed
  149 FAILs as F5 (627 s; node1 led `gate` in term 1, SIGSTOP 16.8-23.4 s, node2 leads term 2; node1's turn held to
  the end, autocommit busy every 30 s, SIGTERM hangs on "HTTP is busy"). Every busy refusal at node1 names the holder
  `write:propose` (shard.cc:1303, `propose_in_turn`), up to 382 s old. 19 other seeds pass; busy refusals there name
  `write:propose` (<= 15 s, a stopped quorum) and `commit:checkpoint` (<= 53 s). Kept at
  ~/.scratch/xapiand/deposed-turn-held/seed149-run1.
- Holder proven (sub-stage build; 3 lanes of seeds 146-151 beside 24 busy loops, load ~41): seed 150 sticks as F5
  at node2 (led `gate` in term 2, deposed by node3's term 3). Every busy refusal names
  `write:propose sub=pe:placed-awaiting-apply placed=650/2`: propose_entry (shard_group.cc:1077) is in strata's
  `propose` `co_await p` (group.hh:404). strata's applied index moves 649 -> 717 with installs 0 -> 1 and on to 719,
  while the waiter at 650 stays unanswered for 254 s+: the install covered the placement, and `adopt` (group.hh:1673;
  strata main :1735) stores applied = P_b without answering a waiter at <= P_b, and `answer_waiter` (:1322) answers
  only the exact index of each later entry. Kept at ~/.scratch/xapiand/deposed-turn-held/seed150-run2.

- Round 2 (after the lead lifted the block): merged master (clean); strata pin b0e267e7 -> 3fc4fb58 (its own pins
  unchanged between the two: only tests and group.hh changed); propose_entry maps `cs::compacted` to
  `not_available` (503, the write's outcome unknown); the XAPIAND_TURN_HOLD switch moves from take_turn (before the
  schema record read) to write_document (after it, before the proposal), so CASE install places the write in the
  leader's log alone; pool.cc is back to master's. How it works: docs/mechanisms/pool-shutdown.md "A deposed turn
  holder". tests/test_deposed_turn_stress.sh: RUNS x COPIES with stalls, fails on a FAIL or a TSan report (A3).

- CASE install at the fix, local (instrumented placement/checkpoint prints, never committed): with one restart, the
  held write (dt index 3, term 1) answered 500 superseded: node2 led term 2 and cut its log at 8, but a follower that
  kept its log (no checkpoint) could lead and append index 3. The test now restarts both followers a second time, each
  closing at a checkpoint (node3 cut at 4..7), so any leader installs: run14 shows `installs=1 applied=7` at node1 and
  the held write answers 503 "lost the write's outcome"; run15 (final shape, uninstrumented test) passes, 25 s. The
  commit writes retry a transient 503 (tcp.landed): one right after the election answered 503 in 4 s.

- Round 3 (fix round 2, review CHANGES at 40b25917b): merged master (clean, 0b2f4594b). strata pin 3fc4fb58 ->
  e848381a (propose-wait-bounded; strata's own pins unchanged between them: only a test registration in its
  CMakeLists). F2: `placed_in_turn` (shard.cc) links the holder's token to a deadline at `turn_bound_` (take_turn
  stores the bound), and `in_turn_proposer` passes it to ack::quorum entries only (an ack=none placement needs no
  peer, so a chunked command's abort still proposes). F1: propose_entry maps `compacted` and `task::cancelled` to
  errc::timeout (504, no Retry-After) "The write's outcome is unknown: ..."; placed_in_turn sets `unapplied_` on
  either. Test: CASE install asserts 504/no Retry-After/the unknown text (its deadline passes while the node is
  stopped, or the install comes first: either text); new CASE lost_quorum (the reviewer's probe). Doc:
  pool-shutdown.md "A deposed turn holder" (the four ends of the wait, the stop, the other waits).
- Local, at 7c186c90d (quiet light, not evidence; .scratch/xapiand/deposed-turn-held/lq1.txt, in1.txt): CASE
  lost_quorum OK (the held write 504 "its deadline passed" at 8.0 s, the node serves in 7.0 s, stops in 1.2 s);
  CASE install OK (504 "its deadline passed" at 26.6 s: the deadline fires at the resume, before the install).
  So no test reaches the `compacted` answer now: it needs an install within a request's 8 s; strata's
  adopt_waiters test proves the answer, and propose_entry maps it with the same errc and text prefix.
- A4 round-2 jobs 5778b1 and 5a3ef5 "failed" on the harness budget only (seeds 6 and 12 not run: "66 s / 20 s left
  of the 14-minute budget"); seeds 1-5 and 7-11 all ok. This round splits 1-24 into fours.
- Rounds 1-2 (history file): the holder is strata's `propose` `co_await p` (group.hh:404) at
  propose_entry (shard_group.cc:1077), an install-covered quorum waiter nobody answered (seed 150, placed=650/2,
  ~/.scratch/xapiand/deposed-turn-held/seed150-run2); strata adopt-answers-waiters answers it `compacted`.


- Round 3 (history file): F2, placed_in_turn links the holder's token to a Host deadline at turn_bound_
  (ack::quorum only); F1, compacted and cancelled answer 504 errc::timeout "The write's outcome is unknown: ...";
  CASE install asserts it, CASE lost_quorum added. Locally no test reaches `compacted` (the deadline comes first).

- Mutants (never land): quest/xapiand/deposed-turn-held-mutant-f1 90687bdef (propose_entry's two mappings back to
  master's: compacted a 503, cancelled raw), -mutant-f2 cd107ff30 (placed_in_turn arms no deadline).


- Round 4 (fix round 3; A3 TSan at 2c992a642 failed). Cause 1, "task::sleep_until on a scheduler without timers"
  (500 at 0.0 s in 13/13 install, 12/12, 25/25 lost_quorum runs): XAPIAND_TURN_HOLD's `task::sleep_for` in
  write_document (shard.cc:1396 at 2c992a642) arms the current scheduler's wheel (task timing.hh:168). A debug build
  runs every request view on `engine::Counted` (engine::counted, search_views.cc:4388; host_asio.h:102-207), which
  forwards posts to the loop but declares no `arm`/`cancel`, so the sleep throws at its first suspend. Release builds
  (gate.sh host, RelWithDebInfo: NDEBUG) return the work in place on the loop's asio_scheduler, whose wheel has
  timers: A2 never met it. The deadline in placed_in_turn is `task::deadline<engine::Host>` on Host::current() (the
  reactor's AsioHost, an asio steady_timer): it has timers in both builds. Fix 32db2ef85: the switch sleeps with
  `engine::sleep_for` (the host's timer; the resume posts through the scheduler it suspended on), as the request
  path's other switches do (search_views.cc:1135, 1152, 1290). Allowlist rows split (2 task::sleep_for, 1 engine).

- Cause 2, the TSan race (270101-185534-84bc3c run 4): read by the main thread in asio wait_handler::do_complete of
  AsioHost::arm's handler (host_asio.h:71-75, the control loop: XapiandManager::run_loop), previous write by T42 (an
  HTTP reactor, TcpServer::start) in `AsioHost::Armed::~Armed` (host_asio.h:90, `cancelled = true` and
  timer.cancel()), the State allocated by T42 in AsioHost::arm from `Expiry::Expiry` (index_delete.cc:72) in
  `IndexGates::write` (index_delete.cc:175). IndexGates arms every bound on one host, `timers_` = the pool's
  (pool.cc:965, manager.cc:548 `_rx->host`, the control loop), from whatever reactor thread the request runs on
  (search_views.cc:3197), while AsioHost's timers are its loop thread's only (host_asio.h:86 "the loop's thread
  only"). It races when the write's gate deadline expires on the control loop as the request's thread drops the
  Expiry. Not this branch: `git diff master...HEAD -- src/database/index_delete.* src/engine src/server src/manager.cc`
  is empty; probe job at master (below). Outside the set: Blocked on.

- Sweep 1 (a sleep/wait in the set on a scheduler without task timers; the schedulers without them: engine::Counted
  in debug builds, engine::BlockingScheduler, scheduler_ref::of(Host)): shard.cc:1396 TURN_HOLD, fixed (request
  path, Counted). shard.cc:1008 SKIPPED_FLIGHT_HOLD `task::sleep_for`: safe, `use == chore` only, reached by
  autocommit (shard.cc:2625) run detached (handler.cc:4458 run_detached -> pool.cc:2141 control->spawn, AsioHost ->
  asio_scheduler, has a wheel). shard.cc:2600 AUTOCOMMIT_DELAY `task::sleep_for(delay, stopping)`: safe, same
  detached path. shard_group.cc:1248 readable(): engine::sleep_for, host timer, safe. Every deadline in the set is
  `task::deadline<engine::Host>` on Host::current() or a caller's host: shard.cc:959, :1310, pool.cc:399, :452,
  :2066, :2219: safe (host timers, armed on the running thread). Thread sleeps (pool.cc:259, :627, shard_group.cc:289,
  :434) block a worker/main thread, no scheduler: safe. pool.cc:825 PoolExecutor::sleep_until: strata's work-pool
  executor, a blocking sleep on a worker: safe.

