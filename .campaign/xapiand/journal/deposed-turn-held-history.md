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
