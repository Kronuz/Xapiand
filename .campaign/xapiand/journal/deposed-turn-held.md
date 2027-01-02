# deposed-turn-held: journal

State: waiting on jobs (evidence round at 32db2ef85; ids follow) 270101-214215-2fe5f3 270101-214233-5b585d 270101-214238-c99ec1 270101-214243-3693f0 270101-214247-e6fdad 270101-214452-17c322 270101-214456-808f44 270101-214501-c553dc 270101-214505-3e1f78 270101-214509-61df38 270101-214317-25e44e 270101-214321-bebe8c 270101-214326-332b77 270101-214331-b8ea4c 270101-214336-339f2e 270101-214341-989468 270101-214346-e7aa30 270101-214350-0f58cf (A3 TSan) 270101-214354-d541b3 270101-214359-425fec 270101-214403-60fe60 (A2) 270101-214407-213959 270101-214411-4e86b4 270101-214416-a8de36 270101-214420-bd9593 270101-214424-dda11b 270101-214429-8cde79 270101-214433-d71171 270101-214437-e69002 (A4) 270101-214529-8afc3c (probe at master)
Quest: .campaign/xapiand/quests/deposed-turn-held.md (the lead's; never edit it)

Keep this current and commit it with the work, so a fresh contributor can continue. `campaign
status` reads State and the first step under Next. State is one of: working, evidence
round at <sha>, waiting on jobs <ids>, ready for review, fixing <findings>, blocked on <who>: <what>.

## Doing

One entry (a `-` bullet) per step, newest last; the live part of this journal (State, Next, Evidence,
open findings) stays under about 150 lines: `campaign journal <id> --trim` moves old entries out.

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
- Sweep 2 (a Host timer armed or dropped off its loop's thread): in the set, every Host timer is armed on
  Host::current() from its own thread, or posted to the loop first (pool.cc:556 Timer::after): safe. Outside the set:
  IndexGates' four Expiry sites (index_delete.cc:175, 199, 234, 290), all on the control host from request threads.

## Lifecycle of the held write (round 4)

| State | Who owns the wait | Scheduler / timer that ends it | deadline | shutdown | step-down | install | lost quorum |
|---|---|---|---|---|---|---|---|
| turn taken (take_turn, pool.cc) | the request's task, its reactor loop (release: asio_scheduler; debug: Counted over it) | turn_deadline(bound) on Host::current() (reactor AsioHost) | busy 503 "its turn did not come in time" | HTTP drains first (Stop 1); the request's bound ends it | barrier refused NotLeader | n/a | barrier bounded by the request's deadline |
| held before the proposal (XAPIAND_TURN_HOLD only) | the request's task | engine::sleep_for: reactor AsioHost timer (no token), 300 ms in the test | not watched: the hold is shorter | ends at the hold | ends at the hold | n/a | ends at the hold |
| placing (ack none, propose_entry -> group loop) | strata's group loop | the request's token (turn_cancel_) | n/a: needs no peer | request cancel | placement refused NotLeader: the refusal | n/a | placement needs no peer |
| placed, awaiting quorum/apply (strata `co_await p`) | strata's group waiter | task::deadline<engine::Host> at turn_bound_ on the reactor's host, linked to turn_cancel_ (placed_in_turn) | `task::cancelled` -> 504 "its deadline passed"; unapplied_ | by the deadline, inside the stop's bound; group close -> `closed` | no event: ends at truncation (`superseded`), install, or the deadline | `compacted` -> 504 "an install covered its placement" | the deadline -> 504 |
| answered (propose_entry back on the caller's scheduler) | the request's task | none | - | - | - | - | - |
| turn released (Turn guard in the request frame) | the pool | none: the next holder runs; after a 504 it catches up first (unapplied_) | - | closers take the turn (Stop 3) | next holder refused NotLeader at its barrier, serves as follower | next holder runs at once | next holder's barrier ends by its own bound |

## Next

1. When the round's jobs end: fill the Evidence rows; a failed one is investigated first. If all pass and CI is
   green, State "ready for review" with the per-finding jobs (the list under Evidence).

## Blocked on

- The lead: the TSan race of A3's CASE random (270101-185534-84bc3c) is master's, in files outside the set
  (src/database/index_delete.cc, src/engine/host_asio.h). IndexGates' Expiry arms the control loop's AsioHost timer
  from a request's reactor thread, and AsioHost::arm/Armed are loop-thread-only. It can fail any A3 random shard
  (1 in 8 runs here). Options: (1) recommended, AsioHost::arm and ~Armed hop to the loop when `!runs_here()` (as
  pool.cc's Timer::after posts its arm), which makes Host::start_timer safe from any thread for every caller;
  (2) Expiry arms on `engine::Host::current()` when set, `timers_` only off any loop (four sites: index_delete.cc
  :175, :199, :234, :290); (3) waive it for A3 and open a quest. Diff for (2):
  `Expiry(engine::Host& timers, ...)` -> `deadline_.emplace(engine::Host::current() ? *engine::Host::current() :
  timers, bound.deadline(), cancel);` (the Expiry lives in the request's frame on that thread, so it is dropped there).

## Evidence

Jobs prove criteria by their tags (`--for A1`); paste `campaign brief`'s generated table here.
Write the rows of [artifact], [decision] and [manual] criteria (a `path`, a decision id, who
checked what). A row cites only what proves its criterion: every job it names passed at the code,
or is a fails-without result that still holds; a proof job still running stays in its row, where
`land` waits for it. Name the other jobs you examined, failures included, below the table (`campaign brief`
lists failed jobs no journal names), and answer each message by its id (msg-N).

| Criterion | Evidence |
|---|---|
| A1 [artifact] | docs/mechanisms/pool-shutdown.md "A deposed turn holder" (the wait's four ends, the stop, the class's other waits with verdicts); this journal's Doing (seed 150 sub-stage proof; the lost-quorum member, F2; round 4's two sweeps) and its lifecycle table |
| A2 | 270101-214359-425fec (CASE install at the fix, F1's exact 504); 270101-214403-60fe60 (CASE lost_quorum at the fix, F2); fails-without 270101-153307-64e26f (install at mutant-f1 90687bdef), 270101-153313-5c6a7f (lost_quorum at mutant-f2 cd107ff30) |
| A3 | TSan (D251 options), build 270101-214215-2fe5f3; units 25x, 4 stalled at once, strict: 270101-214233-5b585d (test_pool_name), 270101-214238-c99ec1 (test_pool_size), 270101-214243-3693f0 (test_shard_group), test_pool 4+4+4+4+4+4+1: 270101-214247-e6fdad 270101-214452-17c322 270101-214456-808f44 270101-214501-c553dc 270101-214505-3e1f78 270101-214509-61df38 270101-214317-25e44e; CASE install 13+12x 270101-214321-bebe8c 270101-214326-332b77; CASE lost_quorum 13+12x 270101-214331-b8ea4c 270101-214336-339f2e; CASE random 9+8+8x seeds 1-3 270101-214341-989468 270101-214346-e7aa30 270101-214350-0f58cf |
| A4 | gate_faults.py sigstop, --budget 14, host 270101-214354-d541b3: 270101-214407-213959 (146-148), 270101-214411-4e86b4 (149-151), 270101-214416-a8de36 (1-4), 270101-214420-bd9593 (5-8), 270101-214424-dda11b (9-12), 270101-214429-8cde79 (13-16), 270101-214433-d71171 (17-20), 270101-214437-e69002 (21-24) |
| A5 [ci] | CI at the pushed head |

Per finding, for the lead: F1 = 270101-214359-425fec (CASE install, the exact 504) + the TSan install shards,
fails-without 270101-153307-64e26f; F2 = 270101-214403-60fe60 (CASE lost_quorum) + the TSan lost_quorum shards,
fails-without 270101-153313-5c6a7f (and the review's probe 270101-115955-dadda2 at 40b25917b).

Examined, failed at 2c992a642 (the code before 32db2ef85; each shows cause 1 or 2): 270101-185531-35ece5,
270101-185532-134aeb (install, 500 "sleep_until on a scheduler without timers" in every run), 270101-185532-fe7320
(lost_quorum, the same), 270101-185534-84bc3c (random seed 2: master's gate-timer race, Blocked on);
270101-185551-c53365 (test_pool at light, stopped at its 30-minute hold with 24 of 25 runs ok: now strict shards).
Passed there, superseded by the code change: 270101-185529-87aca8, -185530-bf1214, -185531-f5b867, -185533-ac92fc,
-185534-0b89a2. Round-3 A2/A4 jobs at a442e0765 (270101-203419-071d76 .. -203423-12816e): superseded by this
round's. Probe at master for cause 2: 270101-214529-8afc3c (CASE random seed 2 16x under TSan at df5fe73d8 with
this branch's test; a report there places the race on master; none is inconclusive, the empty diff stands).

## Result

<When the round's jobs pass: what changed, its measured effect with numbers and the jobs behind them,
and what it leaves open. Results and how it works go in the docs of the repository it changed
(docs/perf/, docs/mechanisms/, a library's own); name them here. `campaign map` shows this.>

## Open findings (for the lead)

- F-superseded-500 (outside the file set: handler.cc, http_utils.h): a single-entry write whose placement another
  term's entry took raises `cs::superseded` unmapped, a 500 "another term's entry committed at the placement"
  (run12's held write). It applied nothing: a retryable 503 is right. Mapping it in propose_entry (in the set) would
  leave handler.cc propose_final's `catch (superseded)` dead, so the fix is the lead's call: map both verdicts in
  propose_entry and delete propose_final's catch (recommended), or map it in propose_command's single-entry path.

- F-handler-h-466 (for quest superseded-write-503; handler.h is outside this file set): handler.h:465-468 says a
  `not_available` from a cut "applied nothing ... retried whole". A chunked final's unknown outcome now reaches
  propose_command as errc::timeout (504), not not_available, so the comment is true again for what reaches it as
  not_available; superseded-write-503 should keep it so when it maps `superseded`.
- F-abort-cancelled (outside the set, handler.cc): propose_abort after a failure uses the same proposer; a
  proposal cancelled by the request's own token (a pinned upload's EOF) makes the abort refused cancelled too, so
  the staging waits for the next term's first entry. The turn holder's deadline no longer reaches aborts
  (in_turn_proposer), so this round adds no such case.

- F-counted-no-timers (outside the set: src/engine/host_asio.h): `engine::Counted` (debug builds) declares no
  `arm`/`cancel`, so a task timer on task::current() in a request works in release and throws in debug. Recommend
  Counted forward both to its loop's asio_scheduler (it runs on that thread), so both builds run one scheduler shape.

## Rulings I made

- The held turn's deadline is the request's (`bound.deadline()`, 8 s from the body's end), or `unrequested`'s 30 s
  from the proposal; no shutdown token of its own: the manager closes HTTP (Stop 1) before the pool's closers
  (Stop 3), so every holder ends by its bound inside the stop's. No step-down event either: consensus gives the
  host none, and the deadline bounds the wait whether or not the leader steps down (A3: "on step-down or at its
  deadline").
- Every `task::cancelled` from group.propose maps to the unknown outcome, placed or not: consensus's propose "an
  accepted entry is still written and may commit", and the host cannot tell accepted from not.
- The deadline bounds quorum waits only (in_turn_proposer); ack=none placements keep the request's token alone.

- XAPIAND_TURN_HOLD lives in shard.cc write_document, past the schema record read and before the proposal (one
  switch, one place; pool.cc is master's again); documented in docs/mechanisms/pool-shutdown.md.
- (superseded by F1) compacted maps to 504 `errc::timeout`, the unknown outcome, never a retry-safe 503.
- A2's fails-without mutant is the old strata pin (b0e267e7) with everything else of the fix: the answer removed.
- tests/test_deposed_turn.py is a direct-run probe (not in CMake: the root CMakeLists is blob-read-at-catchup's).
- (superseded by F2) the placed wait is bounded by the holder's deadline through strata's token (e848381a).
- Round 4: request-path test switches sleep on the host's timer (`engine::sleep_for`), never the current
  scheduler's wheel; the control loop's two `task::sleep_for` stay (their scheduler has a wheel, and one needs a token).
