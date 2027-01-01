# deposed-turn-held review: correctness

Commit: 40b25917bca9f63e41931aa0700cfcd5b1369305
Verdict: CHANGES
Date: 2027-01-01

## Evidence I relied on

- A2 at the fix, 270101-104948-02f439 (at 3ff381b11, the same code as the head; the commits after it touch only the
  journal). It passed, and its log shows the install path was reached: the held write answered 503 "The shard's group
  lost the write's outcome: an install covered its placement". Its deposed node read after0..after2 in 0.2 s, and all
  three nodes stopped in about 1.1 s with exit 0.
- A2 fails without the fix, 270101-104953-7bfee0 (mutant f97f2e472, the old strata pin). It fails as F5 does: the
  deposed node answers "The index is busy: its turn did not come in time" for 24.4 s, the held write is never
  answered, and node2 does not stop within 40 s. So the test reproduces the holder and fails without the strata answer.
- A4 seeds 146-151, 270101-104958-b0ed33: all pass at the fix. Seeds 1-24 (A4) and the A3 TSan jobs were still
  queued or running when I reviewed, so I relied on none of them.
- strata b0e267e7..3fc4fb58, read as a diff. It is one commit (group.hh, a new adopt_waiters_test, a CMake test
  registration, docs) on strata main. strata's own FetchContent pins are identical at both commits.

## What I checked myself

- `answer_covered` (strata group.hh:1415-1429 at 3fc4fb58). It runs under `mu_` and answers registered quorum waiters
  at or below P_b with `compacted`. `await_ready` and `await_suspend` check `recent_` first (an outcome that apply
  recorded wins), then `covered_`, both under `mu_`, so a proposal placed before the install but registered after it
  is answered too. `adopt_damaged` answers the same way. Readers resume through `wake_readers`. I found no
  registration race.
- The held turn after `compacted`. `propose_entry` rethrows `not_available`, `placed_in_turn` passes it through
  (no `unapplied_`: applied is already P_b >= the placement), and the turn guard releases it. The chunked path
  (`propose_final` -> `propose_command`'s catch -> `propose_abort` at ack::none) ends too: a deposed node's abort is
  refused NotLeader.
- The test switch (shard.cc:1306-1317, 1365-1368). It is off unless `XAPIAND_TURN_HOLD` is set. When unset, `path`
  is a null static and no syscall runs. It follows the same env-gated pattern as `XAPIAND_GROUP_APPLY_DELAY_US` and
  `XAPIAND_CLOSE_COMMIT_HOLD_MS`. It holds only `write_document`'s group writes, past prepare and before the
  proposal. It cannot change production behavior without the variable.
- The 503 contract. I read src/cluster/rpc.cc:133-155, docs/mechanisms/shard-rpc.md:90-104,
  docs/mechanisms/shard-groups.md:306-318, src/server/search_views.cc:4424-4425, src/cluster/write_route.cc:282-345
  and handler.h:465-468. route_write re-sends no `unavailable` failure and no served 503, so the server itself never
  double-applies; the risk is the client's retry (F1).
- The probe, a write held in its turn whose quorum never returns:
  `.scratch/xapiand/review-deposed-turn-held-correctness/probe_lost_quorum.py`. It reuses test_deposed_turn.py's setup
  and switch: the leader holds a write, both followers are killed and stay down, the test waits 8 s, then checks that
  the stranded node serves `dt` within 16 s and stops within 40 s with exit 0.
  - I ran it locally under `quiet light` against the fix's host binary
    (~/.scratch/xapiand/cluster-gate/host/ff301c6dc79f/xapiand, built from the quest slot at 3ff381b11). The log is
    ~/.scratch/xapiand/deposed-turn-held/review-probe/out.txt. Two checks FAIL:
    1. The node answers "The index is busy: its turn did not come in time" for 24.4 s.
    2. The held write is unanswered at 60 s, and node2 does not stop within 40 s (exit None).
  - Both match the mutant's signature. The same probe is queued as job 270101-115955-dadda2, at the head.

## Findings

| ID | Blocking | Kind | Introduced | Finding | Evidence | Fix | Class | Regression |
|---|---|---|---|---|---|---|---|---|
| F1 | yes | defect | this branch | `compacted` maps to `not_available`, which becomes 503. Every 503 carries `Retry-After: 1` (search_views.cc:4424-4425, "every 503 is a try-again"). The repository's contract reserves 503 for retry-safe failures and gives a write the server may have run 504 `unknown_outcome`, "never sent again; its retry is the client's, idempotent by version" (shard-rpc.md:98, shard-groups.md:313-317, rpc.cc:145,154). This write may have applied, as its own text says, yet the status tells the client to retry in 1 s: a non-idempotent write (a POST with a generated id, an unversioned update or script) applies twice. The comment's reason, "(a 503, like a relayed write's lost answer)" (shard_group.cc:1158), is false: a relayed write's lost answer is 504. handler.h:466-467 also still says a `not_available` from a cut "applied nothing ... retried whole", and a chunked final's `compacted` now reaches it as `not_available` too. | shard_group.cc:1156-1159; search_views.cc:4424; shard-rpc.md:98; shard-groups.md:313-317; job 270101-104948-02f439's log (the held write answers 503) | Answer it as the unknown outcome: 504 with no Retry-After (errc::timeout's mapping, or one errc for "proposed, outcome unknown" that the write route's 504 shares). Correct the comments at shard_group.cc:1158 and handler.h:466-467. If the lead prefers 503, the documented contract and the Retry-After on it must change instead. Test: CASE install asserts exactly that status and the outcome-unknown text, with no Retry-After, and drops its `200 <= status < 300` escape (test_deposed_turn.py:174-178). It fails without the fix: at 40b25917b the held write answers 503. | a write whose outcome is unknown answers unknown, never retry-safe | |
| F2 | yes | gap | this branch | A3 says "the holder's wait ends on step-down or at its deadline and releases the turn", and the Outcome says the node "stops within its stop bound". The fix ends the placed wait only when a new leader reaches this replica, by truncation (`superseded`) or by install (`compacted`). strata's `propose` `co_await p` (group.hh:411 at 3fc4fb58) still ignores its token, and the shutdown closer takes the turn before it closes the group (pool-shutdown.md, steps 1-3). So a leader whose placement gets no quorum and that no new leader contacts (both followers down, or a minority partition) holds the turn past every request bound and cannot stop. The A1 artifact claims this class is closed (pool-shutdown.md:114-128: "A step-down does not end it. A deposed leader ... either truncates ... or ... installs") and omits this member. `read_applied`'s verdict ("wakes at any later applied entry") has the same hole when no entry flows. The hang predates this branch; what this branch adds is the A1/A3 claim that it is closed. | probe_lost_quorum.py, local run (out.txt above): FAIL busy 24.4 s; held write unanswered at 60 s; FAIL node2 stops within 40 s (39.2 s, exit None). Job 270101-115955-dadda2 (queued) | Make the placed wait end at the holder's deadline or token, or at step-down: answer the unknown outcome (F1's status) and set `unapplied_` so the next holder catches up under its own bound, which `placed_in_turn`'s cancel path already does. Or have the shutdown close the group under a held turn so that `fail_waiters(closed)` ends it. Test: the probe as a CASE of test_deposed_turn.py, with a fails-without job at 40b25917b. If the lead splits this into its own quest, it needs an owner's decision id to defer it (`--deferred F2=D...`), and pool-shutdown.md's A1 text must drop the claim that the class is closed. | a wait inside a held turn ends without a leader-side event | |
| N1 | no | gap | this branch | CASE install does not show that it reached the install. It accepts 2xx or any 503 that is not busy (test_deposed_turn.py:174-178), so a run where the write replicated, or one that answered "The shard's group is closing", passes. The committed test checks no `installs=1`: that was the journal's instrumented print (run14), never committed. Job 02f439's log shows that this run did reach the install. | test_deposed_turn.py:173-178 | F1's test covers it by asserting the exact unknown-outcome answer. | | |
| N2 | no | nit | this branch | tests/test_deposed_turn.py is registered in no ctest or CI target, so after landing only jobs run it. This matches test_shutdown_applies_follower.py, and CMakeLists.txt is now in the file set if the lead wants it registered. | CMakeLists.txt, tests/CMakeLists.txt: no match | Optional. | | |

Answers to the lead's questions:

1. After `compacted`, the turn is released and the node serves as a follower (job 02f439, reads in 0.2 s). The
   release still depends on a new leader reaching the node, and without one it waits unbounded (F2). The verdicts
   for `read_caught_up` (refused NotLeader at step-down) and `checkpoint_held` (consensus releases flights
   LeadershipLost) rest on consensus code I did not probe.
2. The write can have applied: if the entry committed in its term, the image holds it. The answer's text says the
   outcome is unknown, but the status says to retry (F1). No consensus verdict on this path is newly unmapped.
   `fenced` and damage pass through as before. The journal's F-superseded-500 analysis is right: `superseded` means
   another term's entry holds the index, so the write applied nothing and a retryable 503 is correct. Its
   recommended fix (map it in `propose_entry` and delete `propose_final`'s dead catch) is sound.
3. The switch is off by default and inert in production. CASE install reached the install in its passing job and
   fails without the fix (7bfee0), but it does not assert that it reached the install (N1).
4. The pin bump brings only 3fc4fb58 (its parent is b0e267e7), and strata's pins are unchanged. Xapiand's own
   consensus (1f288fc), journal (9e507b4) and completion (e6e2d9c) pins differ from strata's (f6bc278, 811d0ce,
   9289796), as they already did before this branch; this quest does not change them.

## Not run

- The A3 TSan jobs and A4 seeds 1-24: still queued or running at review time. I assume none of them.
- Probe job 270101-115955-dadda2 was still queued; its local twin above failed.
- Whether consensus steps a leader down when it loses its quorum. F2 holds either way, since the wait ignores
  step-down.
- The `read_caught_up` and `checkpoint_held` verdicts under a real step-down (consensus core_election.h:27-32),
  which I only read.
- strata's adopt_waiters_test, which is the strata quest's evidence. I did not build or run anything in strata.
- Session title: I ran as a subagent, not a titled session.
