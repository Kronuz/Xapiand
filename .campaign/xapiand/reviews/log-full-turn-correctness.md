# log-full-turn review: correctness, round 9

Commit: Xapiand:c5d168cba19216fb6e9f1dd20b50b252a2adbe34
Verdict: APPROVE
Date: 2026-12-25
Earlier rounds: this file at Xapiand:137a5c639 (dbdfaa30f, CHANGES; accepted at 589f863d9 with confirms).

Scope: `git diff 589f863d9 c5d168cba -- . ':!.campaign'` (shard_group.{h,cc}, harness/async_allowlist.tsv,
tests/test_log_full_turn.cc, docs/mechanisms/shard-checkpoint.md), the fix for CI run 51714119940's hang at 589f863d9.
Branch head b222c30fe (journal only past c5d168cba).

## Evidence I relied on

- 261225-013445-ba960e (done, exit 0, at 00e893acf: code c5d168cba): test_log_full_turn incl.
  `test_a_checkpoint_takes_no_host_lock_on_the_loop` ("OK: 29 checks passed") and test_shard_group (156 checks).
- 261225-013448-ab1b84 (done, exit 1, at mutant ac45f8e4e): prints `FAIL: a checkpoint deadlocked with Groups::holds`.
  `git diff c5d168cba ac45f8e4e -- . ':!.campaign'` touches only shard_group.{h,cc} and restores them to 589f863d9, so
  the mutant is the base's src with the new test: the test fails at the base.
- The contributor's `sample` of that failing test at the base, .scratch/xapiand/log-full-turn/ci-hang/fix/base-sample.txt
  in the worktree: `Xapiand:JL` at sample:49-51 (`checkpoint(ShardGroup&)` shard_group.cc:884 -> `Groups::chore`
  groups.cc:232 -> `std::mutex::lock`), the asker at sample:387 (`Groups::holds` groups.cc:207, on_loop). That is the
  cycle the journal names, not another stall.
- 261225-013555-4c3294 (done, exit 0): `async_check --strict`, "unclassified 0", allow 537.
- CI run 51714119940's failed logs (fetched to .scratch/xapiand/log-full-turn-review/ci-base-failed.log in the
  worktree): async_check failed on `pool.cc [mutex] /./ covers 8 hit(s), the row allows 5` and the two shard.cc
  `[sleep] unclassified` hits, which the two new rows answer; ASan ctest failed only test_index_delete_http, a setup PUT
  unanswered (test_index_delete_http.py:165 -> 68 -> 53, `getresponse`), the symptom of a stopped JL.

## What I checked myself

By reading and grep; no probe job (the open questions are the queued jobs below, which landing already waits for).

1. Lifetime of the cached scheduler. The ref points at `Groups::chores_[group % chores_.size()]->scheduler`
   (groups.cc:234; owner `std::vector<std::unique_ptr<Chore>> chores_`, groups.h:209). The chores are made once, in
   `open_locked` (groups.cc:160-162), which returns at once when `host_` is set (groups.cc:146) and throws once
   `stopped_` (groups.cc:152); `host_` is assigned only at groups.cc:157 and reset only in `stop()` (groups.cc:459), and
   `chores_` is cleared only there (groups.cc:458). `shard_chores_` is fixed at construction (groups.cc:123), so the
   id's chore never changes: a close, reopen, delete or leave of the group maps the id to the same Chore, and a reopen
   builds a new ShardGroup that reads it again off-loop (shard.cc:615). Only Stop 4 destroys it, and `database_pool.reset()`
   (manager.cc:1676) destroys every ShardGroup before `cluster_groups->stop()` (manager.cc:1688). The cache widens no
   lifetime: the same ref was already held by strata's group (shard_group.cc:920, before and after) and by the shard's
   GroupChores (shard.cc:782), and the strata loop the group's member refers to is reset earlier in the same stop
   (groups.cc:453). Member order is right: `chore_scheduler` (shard_group.h:274) is declared before `group`
   (shard_group.h:275), which reads it in its initializer.
2. The sweep. Every reader of `open_mutex_` (groups.cc:179, 186, 199, 220, 226, 232, 344, 400, 420, 574) and every call
   to them outside groups.cc (grep of `open|opened|holds|loop_of|chore|bind|unbind|stop|delete_group`): shard.cc:615 ctor
   and shard.cc:695 (the open, off-loop), pool.cc:1281/1294/1302/1694 (WorkPool), node.cc:171/618/638 (start, stop),
   membership_root.cc:614-615 and 1228 (the root's open; 1228 runs after `blocking()` on the loop at 1224, so off-loop),
   manager.cc:1688. None runs on a group loop or a chore once shard_group.cc:884 reads the cache. The only lock besides
   `open_mutex_` held across one of these waits is `placing_mtx_[at]` (pool.cc:1267, across `holds()` at 1281/1294/1302);
   it is taken nowhere else and `place_replica` asserts `!must_not_block()` (pool.cc:1266), so no loop takes it.
   `stop()` also joins the chore threads under `open_mutex_` (groups.cc:457-458, ~Chore groups.cc:94-98); no chore code
   reads an `open_mutex_` reader after the fix, so that wait is clear too. The journal's table omits
   membership_root.cc:1228 and `placing_mtx_`; both are clear (N1).
3. The test reproduces the base's cycle (013448 with the sample above) and passes at the fix (013445). Its thread
   asks `holds()` without pause, the same lock-then-on_loop shape as the pool's open and drop (pool.cc:1281-1302, 1694);
   a hang ends in `std::_Exit(1)` after 60 s, so the base fails rather than hanging the suite.
4. The rows. `measures_mtx_` (3 hits, pool.cc:1040, 1052, 1062): map find/emplace/erase, and `settle()`
   (shard_group.cc:953-956, `owes()` shard_group.h:253) reads and exchanges atomics; no I/O, await or call out.
   shard.cc `sleep` (2 hits, shard.cc:941, 2399): 941 runs only when `XAPIAND_SKIPPED_FLIGHT_HOLD_MS` is set
   (shard.cc:883-886) and only for `TurnUse::chore`, which only `autocommit` passes (shard.cc:2424); 2399 only when
   the autocommit delay switch is set; both `co_await task::sleep_for` in a spawned task, so a suspension, not a
   blocked thread. Both rows are honest.

## Findings

| ID | Blocking | Kind | Introduced | Finding | Evidence | Fix | Class | Regression |
|---|---|---|---|---|---|---|---|---|
| N1 | no | nit | this branch | The journal's sweep table omits two sites it covers: membership_root.cc:1228 (`holds()` in the root's open, off-loop) and `placing_mtx_` held across `holds()` (pool.cc:1267 -> 1281/1294/1302). Both are clear by reading. | file:line | a row each in the journal's sweep | no group loop takes a lock held across a wait on it | "" |
| N2 | no | nit | this branch | The `measures_mtx_` row says "atomics only"; `measure_open`'s `emplace` (pool.cc:1044) also allocates the key's string. O(log n), no I/O: still honest. | pool.cc:1040-1046 | optional wording | allowlist rows | "" |

## Not run

- The confirmations that the CI hang is this cycle at full scale are queued, not done at writing: 261225-013540-df0d1d
  (ASan+UBSan e2e+tls, CI's step), 261225-013556-01963c (test_index_delete_http x5), the TSan jobs 261225-013522-36e879,
  013524-02ce0d, 013527-2d7056 (running), 013801-6e7e5b, build-test 261225-013537-6d9711, A1/A2's 013451-483a5b and
  013453-be0ede, and CI run 51749052145 at 8ed0bc42d (in progress). Landing waits for them; one that fails is a new
  finding for this lens, not covered by this APPROVE.
- CI run 51714119940's "Functional E2E (docs)" job stopped in its build (`ninja: build stopped: interrupted`, exit 143,
  03:25 UTC); I did not root-cause it. It is not this diff's code (a build interruption), and CI at the new head shows
  whether it repeats.
- I did not check the 60 s budget of the new test under TSan beyond 013527-2d7056, still running.
