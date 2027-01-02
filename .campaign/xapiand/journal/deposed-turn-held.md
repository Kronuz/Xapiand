# deposed-turn-held: journal

State: waiting on jobs (evidence round at 2e44bd1d3; ids follow) 270102-004712-a54746 270102-004738-3e55d3 270102-004741-e7dc2a 270102-004743-379724 270102-004746-3a4d7e 270102-004750-fc7474 270102-004753-69c315 270102-004756-02531b 270102-004759-cc933e 270102-004802-cc48b7 270102-004805-0a62b5 270102-004808-74f9f8 270102-004811-bcc3f8 270102-004815-899d62 270102-004818-fc10e1 270102-004821-305052 270102-004824-a0ae7a 270102-004827-87124b 270102-004830-80ecc6 270102-004833-c892be (A3 TSan) 270102-004716-f0ad9d 270102-004720-de827d 270102-004837-942b92 270102-004842-363725 (A2) 270102-005011-8544cb 270102-005015-62dd7d (A2 fails-without)
Quest: .campaign/xapiand/quests/deposed-turn-held.md (the lead's; never edit it)

Keep this current and commit it with the work, so a fresh contributor can continue. `campaign
status` reads State and the first step under Next. State is one of: working, evidence
round at <sha>, waiting on jobs <ids>, ready for review, fixing <findings>, blocked on <who>: <what>.

## Doing

One entry (a `-` bullet) per step, newest last; the live part of this journal (State, Next, Evidence,
open findings) stays under about 150 lines: `campaign journal <id> --trim` moves old entries out.

- Sweep 2 (a Host timer armed or dropped off its loop's thread): in the set, every Host timer is armed on
  Host::current() from its own thread, or posted to the loop first (pool.cc:556 Timer::after): safe. Outside the set:
  IndexGates' four Expiry sites (index_delete.cc:175, 199, 234, 290), all on the control host from request threads.

- Round 5 (converge, test only; the lead's ruling: one deterministic test per unknown-outcome cause). Code commit
  2e44bd1d3: tests/test_deposed_turn_install.cc:289 `test_an_install_over_a_held_write_answers_its_outcome_unknown`,
  three ShardGroups (one cluster::Groups journal host each) in one process, wired through each strata loop's public
  `send`/`send_transfer`/`fetch` to a test network that cuts one member both ways (strata adopt_waiters_test's
  shape). The leader writes once (CheckQuorum fresh), is cut, places `Kheld` (quorum, no token) at placed=last+1;
  the others are woken (`driver().wake`, they rest under quiesce), elect, commit Ka and Kb, apply them and
  checkpoint (base >= placed); healed and woken, the cut-off replica installs (installs()==1, installed_at >=
  placed) and propose_entry answers engine::errc::timeout with the exact install text, catch_http_errors 504, not
  503 (SearchService::on_error gives Retry-After to a 503 alone). Each step waits on state up to 60 s; none is a
  sleep. Local: debug, 13 runs pass (3-5 s each; placed 3, base 5); at the mutant (line 1159 alone -> 503
  not_available) it FAILs the kind, text and status checks ("the held write answers 503: The shard's group lost
  the write's outcome: an install covered its placement").
- Mutants (never land), each 2e44bd1d3 with one site reverted: -mutant-f1-install 79d076346 (shard_group.cc:1159, the
  compacted mapping, back to the 503 not_available), -mutant-f1-deadline 8fed9640c (the task::cancelled mapping
  removed), -mutant-f2b 9cbd91afd (placed_in_turn arms no deadline, as cd107ff30). The host-binary A2 jobs share the
  slot's build/ with the two --build mutant jobs; the A2 reruns were queued first (FIFO in the slot), so they run at
  d541b3's fix binary: check their log's binary if one fails like a mutant.
- CASE install (tests/test_deposed_turn.py) now asserts its own reason only, "its deadline passed" (the node is
  stopped past the write's 8 s bound, so the deadline fires at SIGCONT, rounds before an install); unknown_outcome
  takes one reason. pool-shutdown.md's Tests names the new test; its install row (and this table) say the next
  holder catches up first (N3).

## Lifecycle of the held write (round 4)

| State | Who owns the wait | Scheduler / timer that ends it | deadline | shutdown | step-down | install | lost quorum |
|---|---|---|---|---|---|---|---|
| turn taken (take_turn, pool.cc) | the request's task, its reactor loop (release: asio_scheduler; debug: Counted over it) | turn_deadline(bound) on Host::current() (reactor AsioHost) | busy 503 "its turn did not come in time" | HTTP drains first (Stop 1); the request's bound ends it | barrier refused NotLeader | n/a | barrier bounded by the request's deadline |
| held before the proposal (XAPIAND_TURN_HOLD only) | the request's task | engine::sleep_for: reactor AsioHost timer (no token), 300 ms in the test | not watched: the hold is shorter | ends at the hold | ends at the hold | n/a | ends at the hold |
| placing (ack none, propose_entry -> group loop) | strata's group loop | the request's token (turn_cancel_) | n/a: needs no peer | request cancel | placement refused NotLeader: the refusal | n/a | placement needs no peer |
| placed, awaiting quorum/apply (strata `co_await p`) | strata's group waiter | task::deadline<engine::Host> at turn_bound_ on the reactor's host, linked to turn_cancel_ (placed_in_turn) | `task::cancelled` -> 504 "its deadline passed"; unapplied_ | by the deadline, inside the stop's bound; group close -> `closed` | no event: ends at truncation (`superseded`), install, or the deadline | `compacted` -> 504 "an install covered its placement" | the deadline -> 504 |
| answered (propose_entry back on the caller's scheduler) | the request's task | none | - | - | - | - | - |
| turn released (Turn guard in the request frame) | the pool | none: the next holder runs; after a 504 it catches up first (unapplied_) | - | closers take the turn (Stop 3) | next holder refused NotLeader at its barrier, serves as follower | next holder catches up first (unapplied_, N3) | next holder's barrier ends by its own bound |

## Next

1. When the round's jobs end: fill the Evidence rows; a failed one is investigated first. If all pass and CI is
   green, State "ready for review": the design lens reviews the converge ruling's test.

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
| A2 | 270102-004716-f0ad9d (F1: tests/test_deposed_turn_install.cc at the fix, Debug+ASSERTS+TSan build 270102-004712-a54746: the install's 504 "an install covered its placement", no Retry-After); fails-without 270102-004720-de827d (mutant-f1-install 79d076346: shard_group.cc:1159 alone back to 503); 270102-004837-942b92 (CASE install at the fix: 504 "its deadline passed", its own reason); 270102-004842-363725 (CASE lost_quorum at the fix, F2); fails-without 270102-005011-8544cb (lost_quorum at mutant-f2b 9cbd91afd: no deadline armed) and 270102-005015-62dd7d (lost_quorum at mutant-f1-deadline 8fed9640c: the cancelled mapping removed) |
| A3 | TSan (D251 options), build 270102-004712-a54746; units 25x, 4 stalled at once, strict: 270102-004738-3e55d3 270102-004741-e7dc2a (test_deposed_turn_install 13+12x), 270102-004743-379724 (test_pool_name), 270102-004746-3a4d7e (test_pool_size), 270102-004750-fc7474 (test_shard_group), test_pool 4+4+4+4+4+4+1: 270102-004753-69c315 270102-004756-02531b 270102-004759-cc933e 270102-004802-cc48b7 270102-004805-0a62b5 270102-004808-74f9f8 270102-004811-bcc3f8; CASE install 13+12x 270102-004815-899d62 270102-004818-fc10e1; CASE lost_quorum 13+12x 270102-004821-305052 270102-004824-a0ae7a; CASE random 9+8+8x seeds 1-3 270102-004827-87124b 270102-004830-80ecc6 270102-004833-c892be |
| A4 | gate_faults.py sigstop, --budget 14, host 270101-214354-d541b3: 270101-214407-213959 (146-148), 270101-214411-4e86b4 (149-151), 270101-214416-a8de36 (1-4), 270101-214420-bd9593 (5-8), 270101-214424-dda11b (9-12), 270101-214429-8cde79 (13-16), 270101-214433-d71171 (17-20), 270101-214437-e69002 (21-24) |
| A5 [ci] | CI at the pushed head |

Per finding, for the lead: F1=270102-004716-f0ad9d (the install's own test at the fix), fails-without 270102-004720-de827d (mutant
79d076346, line 1159 alone), plus the TSan shards 270102-004738-3e55d3 270102-004741-e7dc2a; F2 = 270102-004842-363725 (CASE lost_quorum) + the
TSan lost_quorum shards, fails-without 270102-005011-8544cb; the deadline's mapping, fails-without 270102-005015-62dd7d.

Superseded by 2e44bd1d3 (its inputs name tests/**, or tests/test_deposed_turn.py, which this round changed): the
round-4 A3 jobs 270101-214215-2fe5f3 .. -214350-0f58cf and A2's 270101-214359-425fec, -214403-60fe60 (both passed at
32db2ef85), and the fails-without 270101-153307-64e26f (mutant-f1, both mappings: failed on the cancel site, not the
install's), 270101-153313-5c6a7f (mutant-f2 cd107ff30) and 270101-104953-7bfee0 (the old strata pin: at today's code
the deadline ends that wait, so the pin alone is no longer a mutant of the fix), replaced by mutants at 2e44bd1d3's
code, one site each: 79d076346 (install), 8fed9640c (cancelled), 9cbd91afd (deadline armed). Examined in
round 4, failed at 2c992a642 (cause 1 or 2, history file): 270101-185531-35ece5, -185532-134aeb, -185532-fe7320,
-185534-84bc3c, and 270101-185551-c53365 (its 30-minute hold); the master probe 270101-214529-8afc3c.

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
- Round 5: the C++ test replaces CASE install's install branch, not the case: CASE install keeps proving a deposed
  node with a held write serves after a real SIGSTOP and an install, and asserts its own reason, the deadline.
- Round 5: the test drives ShardGroups directly (no DatabasePool) so three members share one process; their
  transport is the test's, through strata's loop hooks, the seam Groups::wire itself fills. No production code changed.
- Round 5: A3's TSan suite reruns at 2e44bd1d3 (its inputs name tests/**), with the new test 25x added; A2's two
  Python cases rerun (test_deposed_turn.py changed); A4's jobs name no tests/ input and still count.
