# dump-cli-hang review: correctness

Commit: b7f2c8583bb0b845fdcd369fbc4cca0a17dfc3ef
Verdict: APPROVE
Date: 2026-12-30

APPROVE: lands as is, at this commit's code, with no blocking finding. CHANGES: lands once each
blocking finding's fix and its test pass the suite at the fixed commit; with only nits, an APPROVE.
REJECT: the approach is wrong; the quest is re-planned.

## Evidence I relied on

- 261230-205517-473e79 (be2564e24, src and tests identical to b7f2c8583): 16 ok, 0 FAIL. 40 documents over the
  default 5 shards (src/opts.h:78) dumped (2551 bytes), restored into an empty directory, every document back by
  value through GET and a search counting 40; the empty index dumps 0 bytes with exit 0; the absent index exits 70
  naming `absent/.__1`, 0 bytes.
- 261230-205521-d93d64 (mutant 00c2cfde8, main.cc at master): 3 FAIL, the dumped, empty and absent dumps each
  `hung`. The dump site fails without its fix.
- 261230-205524-fd0438: tests/test_clean_close_exit.py at the head, passed (its absent dump ends cleanly).
- CI run 52889936477 at 8e161acd4 (code identical to b7f2c8583): job 163739218037, "Unit tests under TSan"
  (Debug -O1, asserts on), `test_dump_cli_http` Passed in 13.94 s, 339 of 339 tests. This is the asserts-on and
  race evidence for the paths the test drives; the Release jobs above cannot show an assert.

## What I checked myself

Question 1, what a cleared control does on every pool path a command reaches:
- `DatabasePool::post_detached` (src/database/pool.cc:2134-2145) counts, reads the null control, uncounts and
  returns false: no post, no assert. `SingleFlight::join` (src/single_flight.h:217-220) then runs the flight's
  work inline in its first caller, the documented no-loop fallback (single_flight.h:196-197), so the three resolver
  flights (src/index_resolver_lru.cc:773, :784, :811; the restore's settings save is :811) run under the command's
  own `engine::sync_wait`, on the main thread. Nothing else reads `control_`.
- `run_detached` with no control runs to its end under `BlockingAllowed` (pool.cc:2191-2205). None of its callers is
  reachable from a command: the group wake (pool.cc:1872) fires only from a bound transport's deliver
  (src/cluster/groups.cc:347-365, bound by the servers); PoolReplicas and the move runner (src/manager.cc:185,
  :286-292) answer cluster RPCs; the reconcile (manager.cc:1275) is in `setup_node_task`, which `run()` starts.
- The catalog timers and autocommits are armed on the control host directly, not through `control_`; a command
  never ran them before or after this change, and join's Stop 2 handles them as before (manager.cc:1596-1621).
- Re-entrancy: the inline flights await only their own work; the save's gate wait is bounded by `unrequested`'s 30 s
  per wait (src/cluster/deadline.h:89; index_resolver_lru.cc:511-517). The TSan/asserts-on CI run above drives the
  load (dump of an existing index), the save (restore into an empty directory) and the absent load, and passes.

Question 2, other commands: `XapiandManager::make` has three callers in src: `server()` (src/main.cc:851, runs the
loop) and the two `make_command_manager()` calls (main.cc:888, :919). The opts.cc one-shot cluster commands
(src/opts.cc:369-403) are HTTP clients through `cluster::control_command` and make no manager. The C++ tests that
call `make()` run the loop on a thread (tests/test_clean_close_status.cc:94-99, tests/test_coverage_database.cc:91-98).
No other command hangs this way.

Question 3, the test: documents compared by value per id after the round trip (tests/test_dump_cli_http.py:178-186)
and the count by a search (:187-189), which also rules out extra documents; the empty and absent cases are checked
by exit code, file size and, for absent, the message (:194-204). Each CLI call is bounded at 30 s (:110-121). A3: the
diff adds no wait bound or retry; the 30 s is the test's.

Probe submitted, queued behind the host's queue when this review was written: 261230-224818-caca0f, a
restore-only mutant (scripts under
`/Users/kronuz/code/Kronuz/Xapiand/.scratch/xapiand/review-dump-cli-hang-correctness/`: `build-restore-mutant.sh`
reverts only `restore_documents`' call to `XapiandManager::make()`; `run-restore-mutant.sh` passes when the test
reports the restore `hung`). The fails-without job above never reaches the restore (the dump hangs first), so this
is the restore site's own fails-without.

## Findings

| ID | Blocking | Kind | Introduced | Finding | Evidence | Fix | Class | Regression |
|---|---|---|---|---|---|---|---|---|
| N1 | no | gap | this branch | The restore site (main.cc:919) has no fails-without run of its own: mutant 00c2cfde8 hangs at the dump, before the restore runs. The test does reach it (its restore call is bounded and checked), so a reverted restore site would FAIL there. | job 261230-205521-d93d64 output; probe 261230-224818-caca0f queued | none if the probe passes; a failing probe makes this blocking next round | command manager runs no control loop | "" |
| N2 | no | nit | main | Posts made inside `make()`, before the clear, still go to the host nobody runs: `set_groups` (manager.cc:551) reaches `finish_index_deletes` (pool.cc:1024, :1060-1068), whose pending delete finishes run only in join's drain (manager.cc:1552), bounded by the stop. Not a hang; a choice of the control at construction instead of after it would cover them too. | file:line | the lead's call; none required | command manager runs no control loop | "" |
| N3 | no | nit | main | `--out` opens without O_TRUNC (main.cc:883): a dump over a longer existing file keeps its old tail, which a restore then reads. The contributor noted it; a hunt candidate. | main.cc:883 | O_TRUNC, with a test | dump file integrity | "" |

## Not run

The restore-only mutant probe 261230-224818-caca0f had not run when this was written; its result settles N1 (a
failing probe, the restore not hanging at the mutant, is a blocking gap next round). Linux, FreeBSD and the ASan job
at this code are CI's (run 52889936477 still running its Build + unit + smoke and ASan unit tests). A delete pending
in the data directory during a command (N2) was not exercised.
