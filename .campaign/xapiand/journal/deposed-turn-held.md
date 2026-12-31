# deposed-turn-held: journal

State: blocked on adopt-answers-waiters (strata fix), blob-read-at-catchup and tsan-unit-races (file sets); see Blocked on.
Quest: .campaign/xapiand/quests/deposed-turn-held.md (the lead's; never edit it)

Keep this current and commit it with the work, so a fresh contributor can continue. `campaign
status` reads State and the first step under Next. State is one of: working, evidence
round at <sha>, waiting on jobs <ids>, ready for review, fixing <findings>, blocked on <who>: <what>.

## Doing

One entry (a `-` bullet) per step, newest last; the live part of this journal (State, Next, Evidence,
open findings) stays under about 150 lines: `campaign journal <id> --trim` moves old entries out.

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

## Next

1. After the lead's ruling: at a strata pin with the fix, a hold past the write's schema record read (shard.cc
   write_document, before `propose_in_turn` :1303; or a strata `placed` hook) so CASE install places the write in
   the leader's log alone; run it at the old pin for the FAIL line (A2), then A3/A4 jobs.

## Blocked on

Lead, 2026-12-31: answered. Option 1 is the fix, in strata quest adopt-answers-waiters (its own quest, not folded
into install-activation-reads, which has landed); this quest lands after it. When it lands and blob-read-at-catchup
has landed, the lead adds CMakeLists.txt (the strata pin), src/database/shard.cc (the A2 hold after the schema
record read) and src/database/shard_group.cc (compacted -> 503 at propose_entry; after tsan-unit-races, which also
takes shard_group.cc) to the file set. A2 here is the Xapiand-level test; the strata unit tests are that quest's.

The holder and its fix are in strata (another repository; the quest's file set has no strata path). Lead: open a
strata quest (or fold into install-activation-reads, which changes the same activation path on strata main), then
bump Xapiand's strata pin; this quest's A2/A3/A4 run at that pin.

Cause (strata b0d2321f; same on main b0e267e7): include/strata/group/group.hh `adopt` (:1673; main :1735), an
install's activation via `activate_image` (:2071), stores `applied_ = P_b` and answers no quorum waiter at an index
<= P_b. `answer_waiter` (:1322) answers by `equal_range` on each later applied entry's own index, so a waiter the
image covered is never answered; `propose`'s `co_await p` (:404) ignores its token after placement, so the turn
holder (Xapiand shard.cc:1303 -> shard_group.cc:1077) waits forever. A step-down never wakes it: step-down refuses
consensus's own read and staged waiters (core_election.h:28-31), not strata's `waiters_`; only `fail_waiters`
(close, fence, damage) does. `adopt_damaged` ends in `enter_damaged` -> `fail_waiters`: not affected.

Proposed diff (strata group.hh), recommendation option 1:
1. In `adopt`, after `published_.store(b.position)`: `answer_covered(b.position);` where
   `answer_covered(through)` under `mu_` answers every `waiters_` entry at <= through with
   `cs::compacted{}` (consensus's own answer for a committed placement below its retained log,
   driver_waiters.h:172: the image holds that index's entry or another term's, unknown here), erases them, records
   `covered_ = through`; then `wake_readers(through)` (readers at <= P_b otherwise wait for the next entry).
   `pending::await_ready`/`await_suspend` answer `compacted` too when `placement.index <= covered_` and `recent_`
   has no outcome (a proposal placed but not yet registered at the activation).
2. Rejected: answering `superseded` (a lie when the entry committed in its term: a client retry would apply a
   non-idempotent write twice); a Xapiand-side token on the wait (a widened bound on an unbounded wait, not the
   mechanism).
Xapiand follow-up after the pin: map `kronuz::consensus::compacted` from a write's proposal to an indeterminate
503 like `shard rpc: aborted` (shard_group.cc propose_entry, held by blob-read-at-catchup).
A2: a strata unit test (test/group: a quorum waiter, then an image activation past its index, must answer) is the
deterministic one. Xapiand's CASE install does not reach the placement at master (run11: the held write's schema
record read, schemas_lru.cc:396, needs the root's quorum and refuses 503 before placing), so it needs a hold past
that read in shard.cc write_document (held by blob-read-at-catchup) before it can fail without the fix.

## Evidence

Jobs prove criteria by their tags (`--for A1`); paste `campaign brief`'s generated table here.
Write the rows of [artifact], [decision] and [manual] criteria (a `path`, a decision id, who
checked what). A row cites only what proves its criterion: every job it names passed at the code,
or is a fails-without result that still holds; a proof job still running stays in its row, where
`land` waits for it. Name the other jobs you examined, failures included, below the table (`campaign brief`
lists failed jobs no journal names), and answer each message by its id (msg-N).

| Criterion | Evidence |
|---|---|
| A1 [artifact] | this journal: Doing (holder proven at seed 150, sub-stage build), Blocked on (cause at file:line, why a step-down never wakes it, the class's awaits with verdicts) |
| A2-A5 | blocked: the fix is in strata (Blocked on) |

No jobs queued this round: every run was local under `quiet light` (instrumented builds, not committable). Gate
sweeps at master+switch: seeds 141-160 (seed 149 F5), 141-160 again (all pass), 146-151 x3 beside 6 busy loops
(all pass), 146-151 x3 beside 24 busy loops (seed 150 F5, the holder's sub-stage). Probes: CASE random 6 rounds
pass; CASE install runs 4-11 pass without reaching an install-covered placement (Blocked on, A2).

## Result

<When the round's jobs pass: what changed, its measured effect with numbers and the jobs behind them,
and what it leaves open. Results and how it works go in the docs of the repository it changed
(docs/perf/, docs/mechanisms/, a library's own); name them here. `campaign map` shows this.>

## Rulings I made

- XAPIAND_TURN_HOLD stays in pool.cc's take_turn (in the file set): it holds a write's turn before its schema read;
  documented in docs/mechanisms/pool-shutdown.md with tests/test_deposed_turn.py.
- tests/test_deposed_turn.py is a direct-run probe (not in CMake: the root CMakeLists is blob-read-at-catchup's).
- No Xapiand-side bound on the placed wait: it would widen a timeout over an unanswered waiter, not fix it.
