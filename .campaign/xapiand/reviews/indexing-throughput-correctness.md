# indexing-throughput review: correctness

Commit: f86ba3cdb
Verdict: CHANGES
Date: 2026-12-23

APPROVE: lands as is, at this commit's code, with no blocking finding. CHANGES: lands once each
blocking finding's fix and its test pass the suite at the fixed commit; with only nits, an APPROVE.
REJECT: the approach is wrong; the quest is re-planned. APPROVE pending J1 J2: an APPROVE once the
named jobs pass (a fails-without job by failing); the tool settles it, CHANGES naming a job that does
not pass, and reads it pending until then. A job still running is never a gap, nor a CHANGES. A
re-check after an APPROVE covers the diff since that APPROVE's commit; a new class outside the diff is
a new quest or a hunt row, not a CHANGES.

Fresh reviewer for the whole feature. The code at f86ba3cdb is Xapiand:2760c2fb1's (later commits are
journal only), so jobs at 2760c2fb1, 5f37f5c1a and 9ff44cdd4 ran this code.

## Evidence I relied on

- Turn tests (`once`, `moved`, `entries` on both corpora, `throws`, `cancelled`, `closing`, `failed`)
  261223-152426-6d9ff3 and under TSan 261223-152426-649cc2, both at this code.
- Crash test (survive, shards, prefix) 261223-152158-9ded3f; TSan of the crash test and loop_yield's
  5-shard restore 261223-152200-0e8a1c; the one-child mutant 261223-152203-9c37f4 (failed as it must).
- CI 51441597649 green at f86ba3cdb (one more TSan pass of the crash test).
- Suite 261223-152205-0bfcc8 failed only cluster_parity_delete_writers ("the root did not answer the
  delete"). I accept the attribution to main: hunt.md:724 and :757 record the same 503 on main and on
  other quests before this branch (about 3 in 53 runs), root-caused at shard_map.cc:323/:415 and
  membership_root.cc:710-714, and root-write-not-leader's A3 carries it. No path this branch changes
  (RESTORE's turn, its closing checkpoint) is on a DELETE's root write.

## What I checked myself

Read every changed line of src/ and both new tests; scripts under
`.scratch/xapiand/review-indexing-throughput-correctness/` in the home checkout.

1. Ordering and durability across a turn. The slice prepares the whole sub-run in input order, encodes,
   batches in input order, then proposes in input order (shard.cc:1696-1830); nothing is acknowledged
   before the request answers, and an answered write rests on the log's sync (placement at ack=none,
   the proposer's apply at quorum). The crash test cuts the power after every write answered, at both
   acks, keeps durable bytes only, and checks each key's data and version and the order of what
   survives (test_indexing_restructure_crash.cc:167-202). Its mutant M-replay was killed at S7's code.
   That covers "every acknowledged write survives"; cut points later than the answer (inside the
   autocommit's or the pressure checkpoint) exercise main's checkpoint, not this branch (C4).
2. Leadership lost mid-turn. All `ensure_ready()` callers hold the turn (shard.cc:1099, 1208, 1307,
   1481, 1492, 1502, 1603), so `ready_in_turn_` is never seen outside the slice; the flag is reset by a
   guard on every exit. Prepare changes no engine state (engine/shard.h:146-148), so a slice failed
   NotLeader before proposing leaves only issued ids (a gap). The window between the term compare and
   each batch's proposal is not fenced by term (propose_entry carries none, shard_group.cc:1003-1065),
   but it was wider on master (proposals after the whole prepare there too); main's, not this branch's.
   The compare itself has no test that moves a term: C1.
3. The encode chores. Each run owns a disjoint range of `deferred` and `writes` (shard.cc:1714-1745);
   `encode_chore` swallows everything, so `when_all` returns only after every run (no frame use after a
   run's early exit); a failed write or chore fails only its writes, which keep their issued ids; the
   batching chore's failure proposes nothing and the trailing counter still logs the ids. The run index
   `i / run` maps each write to its chore for K at most 4 and runs of at least 32 (checked by hand: no
   empty run). `throws` and `cancelled` check that no id is reused, each id is written once at version 1
   and the next RESTORE's ids lie above (test_indexing_restructure_turn.cc:418-466).
4. RESTORE into several shards. Unchanged master mechanism (handler.cc:3349-3397): children pull shards
   from a queue, at most `min(n_shards, workers / 2)` (handler.cc:3037); a child's failed slice fails
   one write and retries the rest; results in input order. With S7 each shard's `finish_write(false)`
   schedules its own autocommit; `?commit` still checkpoints every endpoint. loop_yield's serial-model
   restores are master's oracle for the values; the soak job below runs them under TSan.
5. Backpressure. In the turn, a sub-run's deferred writes and its batches are bounded by the request's
   batch, as before (the prepare ran the whole sub-run before proposing on master too). Past the answer,
   the group log's pressure point cuts at 8 MiB or 32,768 entries per shard (shard_group.cc:1053,
   shard_group.h:267), on every in-turn proposal, PUT or RESTORE; an ack=none answer's apply is waited
   by the next turn (pool.cc:390). Bounded per shard being written, as the S7 memory ruling states.
6. The owner_break abort. CI 51409928867 (at 6c9e8a348) aborted in the crash test's plain_macos
   ack=none arm on strata's `owner_break` assert (owner.hh:55) with no stack (handle_abort was off
   then); the assert prints the expression, not the `what` string, so which of the eight
   `owner_break` sites fired (owner.hh:59, 85, 99; catalog_transitions.hh:693; catalog_table.hh:208,
   210; index_open.hh:71; index_apply.hh:165) cannot be read from that log. Probe: job
   261223-180106-0e824c (TSan build at f86ba3cdb, the crash test in two parallel loops for 20 minutes
   with handle_abort=1, plus loop_yield's three restore tests under TSan).

## Findings

| ID | Blocking | Kind | Introduced | Finding | Evidence | Fix | Class | Regression |
|---|---|---|---|---|---|---|---|---|
| C1 | yes | gap | this branch | The term compare that replaces the per-write ready point has no test that moves a term. `moved` sets `seam_term_moves`, which is OR-ed into the verdict (`lead.term == 0 \|\| lead.term != entry.ready_term_ \|\| entry.seam_term_moves.exchange(false)`), so a mutant deleting `lead.term != entry.ready_term_` passes every test: no other test changes a group's term during a RESTORE (tests/cluster has none). That predicate is what keeps a slice prepared under term T (its new numeric ids from T's counter) from being proposed after this node leads again in T+2, when T+1's leader may have issued the same ids: an id reused, which the T3 ruling forbids. | shard.cc:1784-1791; test_indexing_restructure_turn.cc:247-257 | Make the seam move the term the compare reads (e.g. `leadership()` answers `term + 1` once, or `ready_term_` is set one below), not the verdict; keep `moved`'s value checks; a `--fails-without` mutant removing `lead.term != entry.ready_term_` must fail `moved`. | leadership fenced per turn | "" |
| C2 | yes | gap | this branch | The new crash test aborted under TSan on strata's `owner_break` (CI 51409928867, plain_macos ack=none arm, 1 of 4 CI TSan runs); not reproduced locally in 28 runs, not attributed. Whether it is a teardown race of an ack=none apply in flight with the power-off close (main's, in pool or strata) or something this branch's slice does (the trailing id-counter proposal at ack=none, the encode) is unknown. A failing probe stays blocking until root-caused. | CI 51409928867 log: test_indexing_restructure_crash "Subprocess aborted", owner.hh:55; probe job 261223-180106-0e824c | Get the stack (the probe above, or the next CI TSan failure, which now prints it), name the `owner_break` site and the two threads; if it is main's, a hunt row with a test that fails without its fix and the arm kept; if it is this branch's, the fix with that test. | strata lease ownership at close | "" |
| C3 | no | gap | this branch | The macOS-plain arm is vacuous for its claim: it keeps 0 of 250 every run (CI 51409928867, the journal's S7 rows), so "an ordered prefix" is never checked with a non-empty prefix, and the design table's "a power loss keeps an ordered prefix of it" reads stronger than what was shown (every acknowledged RESTORE write since the last checkpoint can be lost on macOS plain). | test_indexing_restructure_crash.cc:282-288; docs/design/indexing-pipeline.md S7 table | State it as measured ("can lose every acknowledged write since the last checkpoint; the crash test keeps 0 of 250"), or cut at a point that keeps some so the order check bites. | durability stated as measured | "" |
| C4 | no | gap | this branch | The crash test has one cut point, after every write answered, and runs its slices with inline chores (`engine::inline_chores()`, crash.cc:125), so its encode is serial. Acknowledged writes are covered; a cut inside the autocommit's checkpoint that S7 now relies on for RESTORE (the pressure point, the debounced autocommit) is main's mechanism and is not swept here. | test_indexing_restructure_crash.cc:121-131, 244-246 | Optional: a `power_off_after(k)` sweep over the B slice and the following checkpoint. | durability at every cut | "" |
| C5 | no | gap | this branch | A slice that rethrows its `cut` skips `finish_write(false)` (shard.cc:1522-1523: the call after `co_await restore_slice` is not reached), so with S7 its proposed writes get no autocommit of their own; before S7 the closing checkpoint covered them. Reachable only when a later prepare chore throws (teardown cancels); the handler retries the rest, whose slice schedules it, so in practice only at teardown, where the close checkpoints. Durability unaffected (the writes are in the log). | shard.cc:1520-1524, 1700-1709; handler.cc:3368-3384 | Schedule the autocommit before rethrowing, or say why not. | autocommit after every acknowledged write | "" |
| C6 | no | gap | this branch | The tool reads the fails-without jobs F1 d4fb19, T2 a39fa6, M-replay 79ca14 and M-close 9ddfec as lapsed at f86ba3cdb (their quest-set files changed: the crash test, the allowlist, .scratch harness scripts), and the journal's Evidence table still cites d4fb19 as holding. The worktree also has three uncommitted edits to `.scratch/indexing-throughput/harness/` (in the quest's set). | `campaign status indexing-throughput` at f86ba3cdb; `git -C …/indexing-throughput status` | Rerun the mutants at the landing head after the fixes; commit or revert the harness edits. | evidence at the landing code | "" |
| C7 | no | gap | main | The window between the per-turn term compare and each batch's proposal has no term fence: `propose_entry` proposes whatever term the node leads in now (shard_group.cc:1003-1065). Narrower after T2 than on master. | shard_group.cc:1019-1035 | Hunt row: propose with the expected term, refused if it moved. | leadership fenced per turn | "" |

## Not run

- Job 261223-180106-0e824c (the TSan soak for C2, loop_yield's serial-model restores under TSan) was
  cancelled while queued (exit -1, never ran); resubmit it at the next head (same script) as the next
  round's input for C2. A pass does not attribute C2 (no repro is not a cause); a failure prints the stack.
- No Linux TSan run of my own (CI's); no repro in document-gate's VM.
- A6's Linux half and the final table at the landing code (queued by the contributor: jobs ending
  dfdc66, 8e8737, 00f6b4, 69c646, 09f2bf, c2245b, 7e5eac, a48981).
- C1's mutant is argued from the expression at shard.cc:1789, not run: the fix's fails-without job is
  that run.
