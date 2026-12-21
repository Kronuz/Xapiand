# arm64 master flakes (2026-12-01)

Master's arm64 run (arm64.yml) failed at 4 of its 5 completed commits before 2026-12-01 10:00, each on another check.
Run 46612099832 is not one of them: its suite failed on `test_serialize_validation_date_http` (a `mkdtemp` under a
missing `~/.scratch`), so its 7c rows never ran. The three below were reproduced on an x86_64 macOS host (16
threads); `hw.ncpu` answered 4 through a `DYLD_INSERT_LIBRARIES` shim where the runner's core count matters.

## test_loop_yield: the restore's loop CPU ratio

`test_a_restore_prepares_and_writes_its_objects_off_its_loop` compared the HTTP loop's CPU time in two restores of
2,000 text-heavy documents into 5 shards: plain objects (prepared and written in chores) against updates (prepared
and written on the loop), with `chores_ms < on_loop_ms * 0.2`.

Cause: CPU time measures the host, not where the work runs. In chores mode the loop still does per-object work
(the body's receive and parse, the frees of written documents, timers), and its cost against the indexing it hands
off depends on the platform's allocator and kernel. The healthy ratio was 0.14-0.17 here (0.15-0.17 at 16 cores,
0.14-0.15 at 4) and 0.2007 and 0.202 on CI's arm64 runners (runs 46605156092 and job 142118258427), so the bound
sat on the healthy value. The idle loop uses 0.3 ms of CPU a second, so wakeups are not it.

Fix: the bound counts work. The test's `operator new` counts the blocks the loop's thread allocates during each
restore. The ratio is a property of the code: 0.113 at 16 cores and 0.116 at 4, the same to the hundred in every
run, against 0.30-0.38 with every write on the loop (`DocIndexer::seams.serial`, the fan-out off). The bound is
`chores < on_loop / 5`. The CPU times stay printed. The same mutant moves the CPU ratio to 0.55-0.67.

## test_node: settings loaded once

`test_concurrent_first_uses_of_index_settings_load_them_once` writes a marker into `.xapiand/indexes` without
refreshing it, holds the index's turn, and starts six settings lookups: the first one's read must take the turn to
refresh the marker, so all six wait on the one load. CI saw `waiting() == N - 1` and `done == 0` fail while
`loads == 1` held: the load ran to its end with the turn held.

Cause: an autocommit armed by an earlier case's write. At the marker, the node had an autocommit armed and running in
5 of 5 runs of the suite's load cases. When it fires between the marker's write and the hold, it commits and
refreshes the marker, the read no longer needs the turn, and the lookups finish under the hold. Arming an autocommit
of `.xapiand/indexes` after the marker (it fires in 200 ms) and holding 700 ms later left the marker refreshed in 3 of
3 runs and failed the case in 2 of 3, with CI's two failures.

Fix: `apply_unrefreshed` waits for the armed autocommits to run (`xapiand_committers_queue_size` and
`xapiand_committers_running` at zero) before the write, and each hold checks the write is still unrefreshed
(`engine().dirty()`). Every case that holds a turn over such a write uses it: the schema and settings once-loads, the
control loop's slow schema and settings loads, the cancelled request and search, and both wide-batch cases.

## t10_lua_asan: the swallowers' graceful stop

The row runs `harness/lua_bounds.py` on the ASan+UBSan binary. Its one failure on master (run 46615868914, rc 1 in
181 s; passing runs take 178-216 s) left no row log: the rows write to the hidden `.scratch/`, which CI does not
upload. Here, beside eight busy loops, one of ten runs failed with "the node did not stop within 20 s of SIGTERM";
the other nine stopped in 2.5-6.1 s with exit 0. That run kept no node log, so what it had in flight is not known.

Cause: the 20 s wait has no mechanism behind it. The node's graceful stop (D16, docs/design/phase7c.md) first waits
for the requests in flight, up to about 45 s, then ends within its 35 s bound and exits 75 when it abandons work.
A stop with work in flight is graceful and slower than 20 s. Forced: one PUT whose body arrives a byte a second (25 s)
started 1 s before SIGTERM; the node logged "HTTP is busy" every 5 s, answered the PUT 204, and exited 0 after
32.5 s. Under load the swallowers run 40-257 s, and a stop's own teardown with about 70 indexes takes 1.3-3.1 s.

Fix: the check waits on the node's exit for D16's bound (45 + 35 s) and requires exit 0, so an abandoned stop
(75) fails it as a hung one does, and it prints the stop's time. `gate7c_rows.sh` prints a failed gating row's
last 40 log lines, so the next failure on CI names its check.
A swallower in flight at SIGTERM instead outlives the bound once (62.5 s, exit 75): D16 abandons it, as designed,
and the check now fails such a run by its exit code rather than by the clock.

Under t10's load the stop also overran in Stop 3, the indexes' closes: 1 of 6 runs exited 75 after 66.1 s (job
261201-050414-3269e2), with Stop 3 at 24-35 s. Two causes multiplied. Each clean shard's close checkpointed (fixed
by clean-close, docs/mechanisms/clean-close.md), and every close of a catalog partition ran in series: the catalogs'
groups ran one item at a time, so Stop 3 took slots x latency / partitions, with partitions = min(threads, 8,
soft_open / 16). The pool's executor now gives the catalogs groups that run up to one item per worker (`PoolExecutor`
in src/database/pool.cc); the pool's merge cap (threads - 1) bounds them all, so Stop 3 takes slots x latency /
workers. At 8 threads or fewer (CI's 4-core runners) the partitions already equal the workers, so there it changes
nothing; at 16 threads a stop's closes run 15 at once instead of 8.

## Evidence jobs

Each A1 runs at the base (Xapiand:1e7c6936ae93) and must fail; each A2 runs the same job at the head with three times
the runs and must pass; each A3 runs a mutant of the head and must fail. Scripts: `.scratch/arm64-flakes/job-*.sh`
in the quest's worktree, passed inline to the jobs.

| Flake | A1 (base) | A2 (head) | A3 (mutant) |
|---|---|---|---|
| test_node, an autocommit armed at the marker | 261201-042846-6621ce (x6) | 261201-042849-612a9f (x18) | 261201-042853-1d8bbc (no wait) |
| test_loop_yield, 4 copies beside 4 busy loops | 261201-042904-b47df8 (x16) | 261201-042908-674498 (x48) | 261201-042912-b536ae (fan-out off) |
| t10_lua_asan, a 25 s PUT in flight at SIGTERM | 261201-050411-a2759e (x2) | 261201-050414-3269e2 (x6) | 261201-050417-7db826 (20 s bound) |

loop_yield's A1 is a bound on a host-dependent measurement, so it has two halves. CI's arm64 runners failed it at
0.2007 (run 46605156092) and 0.202 (job 142118258427). This host passes it at the base: job 261201-042904-b47df8
printed 0.109-0.143 in 16 of 16 runs at 16 cores beside four busy loops. Its mutant job measured the allocation
ratio at 0.301 with every write on the loop, against 0.113-0.116 healthy.
