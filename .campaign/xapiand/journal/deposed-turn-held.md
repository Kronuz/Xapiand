# deposed-turn-held: journal

State: waiting on jobs (evidence round at 7c186c90d; ids follow) 270101-153248-c714a8 270101-153252-b1475a 270101-153307-64e26f 270101-153313-5c6a7f 270101-153326-944acb 270101-153331-d61c1f 270101-153336-87edca 270101-153340-1f298e 270101-153345-81d826 270101-153350-febbf4 270101-153355-528628 270101-153400-c0cc22 270101-153419-e92569 270101-153424-fe1a5b 270101-153430-2d7477 270101-153436-f45111 270101-153502-ef899c 270101-153506-cd741c 270101-153511-11f205 270101-153515-1c5fbb 270101-153518-f3cd42 270101-153522-bf62e9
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
- Mutants (never land): quest/xapiand/deposed-turn-held-mutant-f1 90687bdef (propose_entry's two mappings back to
  master's: compacted a 503, cancelled raw), -mutant-f2 cd107ff30 (placed_in_turn arms no deadline).
- A4 round-2 jobs 5778b1 and 5a3ef5 "failed" on the harness budget only (seeds 6 and 12 not run: "66 s / 20 s left
  of the 14-minute budget"); seeds 1-5 and 7-11 all ok. This round splits 1-24 into fours.

## Next

1. When the jobs end: fill the Evidence rows; a failed one is investigated before anything else. If all pass and CI
   is green, State "ready for review", with the per-finding jobs for the lead: F1 = 270101-153248-c714a8 (CASE
   install, the exact 504) with fails-without 270101-153307-64e26f; F2 = 270101-153252-b1475a (CASE lost_quorum)
   with fails-without 270101-153313-5c6a7f (and the review's probe 270101-115955-dadda2 at 40b25917b).

## Blocked on

Nothing.

## Evidence

Jobs prove criteria by their tags (`--for A1`); paste `campaign brief`'s generated table here.
Write the rows of [artifact], [decision] and [manual] criteria (a `path`, a decision id, who
checked what). A row cites only what proves its criterion: every job it names passed at the code,
or is a fails-without result that still holds; a proof job still running stays in its row, where
`land` waits for it. Name the other jobs you examined, failures included, below the table (`campaign brief`
lists failed jobs no journal names), and answer each message by its id (msg-N).

| Criterion | Evidence |
|---|---|
| A1 [artifact] | docs/mechanisms/pool-shutdown.md "A deposed turn holder" (the wait's four ends, the stop, the class's other waits with verdicts); this journal's Doing (seed 150 sub-stage proof, file:line; the lost-quorum member, F2) |
| A2 | 270101-153248-c714a8 (CASE install at the fix, F1's exact 504); 270101-153252-b1475a (CASE lost_quorum at the fix, F2); fails-without 270101-153307-64e26f (install at mutant-f1 90687bdef), 270101-153313-5c6a7f (lost_quorum at mutant-f2 cd107ff30) |
| A3 | TSan 25x, 4 at once with stalls: 270101-153419-e92569 (test_pool), 270101-153424-fe1a5b (test_pool_name), 270101-153430-2d7477 (test_pool_size), 270101-153436-f45111 (test_shard_group); CASE install 270101-153502-ef899c + 270101-153506-cd741c (13+12x), CASE lost_quorum 270101-153511-11f205 (25x), CASE random 270101-153515-1c5fbb + 270101-153518-f3cd42 + 270101-153522-bf62e9 (9+8+8x, seeds 1-3) |
| A4 | gate_faults.py sigstop, --budget 14: 270101-153326-944acb (146-148), 270101-153331-d61c1f (149-151), 270101-153336-87edca (1-4), 270101-153340-1f298e (5-8), 270101-153345-81d826 (9-12), 270101-153350-febbf4 (13-16), 270101-153355-528628 (17-20), 270101-153400-c0cc22 (21-24) |
| A5 [ci] | CI at the pushed head |

Builds the jobs wait on: 270101-153242-6d90e1 (gate.sh host), 270101-153414-82b604 (TSan). Examined, superseded:
round 2's 270101-104948-02f439, 270101-104953-7bfee0, 270101-104958-b0ed33 (passed at the old code), 270101-105002-5778b1
and 270101-105007-5a3ef5 (harness budget only, seeds 6 and 12 not run; every seed run was ok), the rest cancelled by
the lead; the review's probe 270101-115955-dadda2 (failed at 40b25917b, as F2 says).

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
