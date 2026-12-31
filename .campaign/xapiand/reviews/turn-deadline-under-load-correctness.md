# turn-deadline-under-load review: correctness

Commit: b8d8c2eade79ce5655ff7b87ecea22aec01080f5
Verdict: APPROVE
Date: 2026-12-30

APPROVE: lands as is, at this commit's code, with no blocking finding. CHANGES: lands once each
blocking finding's fix and its test pass the suite at the fixed commit; with only nits, an APPROVE.
REJECT: the approach is wrong; the quest is re-planned. APPROVE pending J1 J2: an APPROVE once the
named jobs pass (a fails-without job by failing); the tool settles it, CHANGES naming a job that does
not pass, and reads it pending until then. A job still running is never a gap, nor a CHANGES. A
re-check after an APPROVE covers the diff since that APPROVE's commit; a new class outside the diff is
a new quest or a hunt row, not a CHANGES.

## Evidence I relied on

- test_turn_deadline 261230-160958-3bfe61 (ASan+UBSan, 6ad36c3e3): 5 tests pass.
- Fails-without, read from the logs: 261230-163900-65e559 (restore-commit: test 1's "threw" line FAILs),
  261230-163903-a825d0 (refresh: tests 4 and 5 FAIL), 261230-163906-937107 (commit-flags: test 3's autocommit line
  FAILs).
- t7 as CI runs it 261230-163909-00c789: model == dump over 150,869 docs, differ_ids 0, failures 0, no busy write.
- Tight probe 261230-163912-63a5b2 (turn timeout 0.3 s, probe build 52bca41b3): differ_ids 0, failures 0; 4 busy
  writes (put, replace, delete, one whole-request RESTORE 503), none applied; no RESTORE ?commit busy answer at all.
- The master merge (6ad36c3e3..b8d8c2ead) changes only shard_group.{h,cc} (read_refusal), tests/test_linearizable_rejected.cc
  and a cluster test; its effect on this quest's class is checked below (Q1).

## What I checked myself

Q1, truthful answers. `deferred` (src/database/shard.cc:2122) is used at two sites only: finish_write's refresh steps
(shard.cc:2144-2155) and commit_writes (shard.cc:2165-2176). Every finish_write call follows a do_* that returned
(shard.cc:1690, 1743, 2192-2326), so a write whose proposal or apply failed (landed()'s not_available, shard.cc:1167;
a propose refusal; its own take_turn's busy) throws before any deferral and keeps its 503. A cancelled request throws
task::cancelled (pool.cc:409, shard.cc:968), which is not an engine::Error and is never deferred. A closing group
(take_turn's not_available, pool.cc:415) after the write is deferred: the write is in the group's log, the close
checkpoints what applied and the log replays the rest at the next open (commit_blocking returns on group_closed_,
shard.cc:863). The merge's read_refusal raises NotLeader, an engine::Error of kind busy (shard_group.h:360), from
caught_up: deferred, which is the ruled answer (the write is logged; ack=none's answer is placement). Errors of kind
internal or the engine's own still throw (500, not a retry-safe 503).

Q2, autocommit. `asked` (shard.cc:2111) schedules regardless of DB_DISABLE_AUTOCOMMIT; at shutdown the refused
schedule falls back to committer_commit (handler.cc:4449, run_detached), and an autocommit for a closed group does
nothing while its log keeps the writes (shard.cc:863). No lost commit: every deferred write is in the group's log,
which the manager always has (manager.cc:549-551).

Q3, explicit COMMIT: commit_database_view calls commit() with the default false (search_views.cc:2058), so its busy
still propagates; only DocIndexer::commit passes true (handler.cc:4141).

Q4, harness: a busy 503 leaves the model untouched and its ids certain, so a busy write that applied makes the dump
differ; a RESTORE's items are taken one by one; busy searches are counted, not failures. It cannot hide an
acknowledged lost write.

Probe 261230-182405-cb30d9 (script `.scratch/xapiand/review-turn-deadline-under-load-correctness/run_probe.sh`,
source `probe_evicted_commit.cc` there; 261230-180432-23d81e is the same run without -V): a RESTORE ?commit applies
20 docs, the catalog demotes and closes the index, the deadline passes, then DocIndexer::commit. The commit keeps the
writes (no throw) and 20 of 20 read back; commit(true)'s pin, outside the try (handler.cc:2627-2628), did not fail.
The catalog's snapshot still listed the key after the close, so this run does not prove that a non-resident index
was reopened.

## Findings

| ID | Blocking | Kind | Introduced | Finding | Evidence | Fix | Class | Regression |
|---|---|---|---|---|---|---|---|---|
| F1 | no | gap | this branch | test_a_restore_past_its_deadline_keeps_its_writes passes at all three mutants: no error happens at all past the deadline (the turn is free, the index is resident), so it guards behavior that was already there and does not fail without a fix. The journal still lists it as one of the five "test per site, failing without the fix" and as the check of commit(true)'s pin. | 261230-163900-65e559 (ok lines 3-4), tests/test_turn_deadline.cc:296 | Relabel it as a guard in the journal; the pin is F5 | a logged write's later waits never become its answer | |
| F2 | no | nit | this branch | Test 1's "the autocommit commits the busy restore's writes" passes at restore-commit and commit-flags: something else commits that index within 5 s, so the line does not show the asked autocommit. Test 3 proves it on the same commit_writes. | 261230-163900-65e559, 261230-163906-937107; tests/test_turn_deadline.cc:285 | Check the read-back of the 20 docs instead, or drop the line | same | |
| F3 | no | nit | this branch | The tests check counts (1, 20), not each id's stored value. That is enough for applied-or-not; values would also catch a wrong document. | tests/test_turn_deadline.cc:318, 333, 345, 384 | Read each key's `n` back | same | |
| F4 | no | gap | this branch | No test pins the explicit COMMIT's busy answer: a mutant that defaults `writes` to true passes every test. | search_views.cc:2058, handler.h:398 | A COMMIT behind a held turn must throw busy | explicit commit answers busy | |
| F5 | no | gap | this branch | DatabaseHandler::commit(true)'s pin sits outside commit_writes' classification. A busy or not_available pin there (e.g. the finishing pool's "Shard is not available", pool.cc:2246) would answer 503 for an applied RESTORE. The evicted-index probe did not reach it. | handler.cc:2627-2628; probe 261230-182405-cb30d9 passes | Optional: classify the pin in commit(true) the same way | same | |
| F6 | no | nit | this branch | The harness's is_busy reads the whole body, so in a RESTORE 503 that has a busy item, a non-busy 503 item is not counted as a failure. It is still checked as not applied, so no lost write hides. | harness/engine_mixed_load.py is_busy, writer | Test each item's message | harness accounting | |
| F7 | no | nit | this branch | `what()` prints "an unknown exception" for engine::Error, so the FAIL lines do not name the error. | 261230-163900-65e559 log; tests/test_turn_deadline.cc:191 | Catch engine::Error and print description() | | |

## Not run

The five tests and t7 at b8d8c2ead itself (the evidence ran at 6ad36c3e3; the merge's only change in this class is
read_refusal, checked by reading); CI (running at bcae076aa); the pin of F5 at a finishing pool (shutdown) and when a
catalog open fails; a request whose budget token is cancelled mid-commit; arm64's t7_asan (post-landing, the lead's).
Session: I ran as a subagent of the lead, not as a titled session of my own.
