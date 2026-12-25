# shutdown-applies-race: journal

State: waiting on jobs 261225-064441-78c132 261225-064442-c45901 261225-064442-c6f4a6 261225-064442-2d7ef4 261225-064442-bc2a05 261225-064452-06a3f9 261225-064504-0ac612 261225-064454-31c016 (ready for review at Xapiand:bfacddd7c75f849128c8ab4810149d2b97de1879; journal at Xapiand:e734c3ceb)
Quest: .campaign/xapiand/quests/shutdown-applies-race.md (the lead's; never edit it)

## Doing

- 2026-12-25 T1 fix round 2 (session 4). S2 (below): reproduced locally at Xapiand:1f802b7a5 (build-tsan, -O2 TSan):
  test_node's abandon test, the child's log (node_abandon.log) ends in "ThreadSanitizer: thread leak ... created at
  DatabasePool::begin_shutdown() pool.cc:1982" and SIGABRT from `XapiandManager::join`'s `_Exit`. Sweep before the
  fix: the registry, second-signal and autocommit-drain abandon cases fail the same way; the let-finish case (exit 0,
  the destructor's join) passes. At the fix (closers detached): all five pass under TSan, locally
  (.scratch/xapiand/shutdown-applies-race/r2/{pre,post}).

- 2026-12-25 T1 fix round 1 (session 3). Merged origin/master (Xapiand:16477ef7f). F1, F3, F4, F5 at
  Xapiand:c747d8f66; S1 at Xapiand:a3b894e30 (see Findings). Mutants pushed, one commit each on a3b894e30:
  mutant/shutdown-applies-race/late-open (Xapiand:2c24eebcc, only the F1 refusal reverted) and
  mutant/shutdown-applies-race/skip-early-close-2 (Xapiand:6fbd364f4, the closers skip close_for_shutdown; the
  round-0 mutant skip-early-close is on the old walk, which this round rewrote).
  Local TSan (.scratch/xapiand/shutdown-applies-race/run): test_shutdown_applies 5 of 5 arms at the fix (late_open:
  "refused: ... the pool is shutting down"); late_open at the F1 mutant (on c747d8f66): FAIL, signal 6 at owner.hh:55
  from ShardApplication::transaction (shard_group.cc:398); test_node's two abandon cases ok at a3b894e30 (the log line
  "'abandon' (open, 1 pin, pinned)"); test_pool (2797 checks), test_index_delete (689), test_clean_close_status pass
  (fork tests need TSAN_OPTIONS=die_after_fork=0 under TSan).

- 2026-12-25 T1 session 2, A1's window: the first test shape passed at the mutant. Probes (timestamps at the hold and
  each delayed apply) showed why: one RESTORE's B is one entry, placed before its log sync, so the shutdown's chore scope
  ran before B applied, with nothing uncommitted (no hold), and the power cut kept B from committing at all. Now B is two
  RESTOREs (B1 applied and uncommitted, B2 placed), and the test waits until B2's apply has begun
  (ShardApplication::delayed_writes, shard_group.h) before the power cut and the shutdown. At the mutant (local TSan,
  .scratch/.../run/mut3.log) both ack=none arms FAIL with signal 6; quorum arms pass (nothing left to apply).
- 2026-12-25 T1 session 2: merged origin/master (faultlab list, Xapiand:a12fec57c). Wrote the lifecycle table and
  the deadlock check (docs/mechanisms/pool-shutdown.md). Then the fix (pool.cc, pool.h, shard.cc), the test switches
  and the A1/A2 tests.

- 2026-12-25 T1 session 1: read the quest, shard-checkpoint.md, pool.cc's shutdown, strata's run_close and the C2
  repro (indexing-throughput/.scratch/indexing-throughput/c2). Root cause confirmed from the master hit logs (below).
  Started a TSan build dir, build-tsan (-G Ninja, RelWithDebInfo, ASSERTS, TSAN), configure only; stopped it when
  blocked. No code written: both designs need files outside the file set.

## Next

1. Round 2's jobs (Evidence), then the correctness re-review (the lead's).

Round 0's Next, kept:

1. Jobs (Evidence below): A1/A2 at the fix, the fails-without jobs at the mutant, the suite (`campaign verify`).
2. Then a correctness review (the lead's).

Local iteration (TSan, build-tsan, .scratch/xapiand/shutdown-applies-race/run): A1's test 3 of 3 at the fix (about 15 s
each); the follower case 1 of 1 at the fix (15 RESTOREs acknowledged past the follower's Stop 3, exit 0); at the
mutant both ack=none arms FAIL (signal 6) and the follower FAILs (exit -6, owner.hh:55's assert); test_shard_group,
test_clean_close_status, test_indexing_restructure_crash, test_log_full_turn, test_index_delete, test_cheap_reopen
pass under TSan at the fix.

## Blocked on

Nothing. (Session 1's blocks: the lead ruled option B on 2026-12-25 and extended the file set; the faultlab link is
on master.)

Session 1's race analysis (kept for the reviewer): at master (strata 153f0d02) `catalog::run_close(close_mode::shutdown)`
takes the chore bit (catalog_transitions.hh:493) and runs `uncommitted()`, `h_.commit` (pool.cc:883,
`commit_blocking`, which for a grouped index only schedules its group commit, shard.cc:818-824) and the scope's
check-in, and only then `close_payload` (catalog_transitions.hh:566, pool.cc:880, `close_group`). The group's applies
(JC01, `ShardApplication::transaction`'s `find_key`, shard_group.cc:386) run inside the chore scope while entries are
still applying. At a follower the remote leader's appends keep applying through Stop 3 (manager.cc:1517).

## Evidence

Fix round 2, jobs at Xapiand:e734c3ceb (code at Xapiand:bfacddd7c), TSan -O1 with asserts. The mutants' reverted
code (F1's refusal, the closers' close_for_shutdown call) is unchanged, so their fails-without jobs stand.

| Criterion | Evidence |
|---|---|
| A1 | 261225-064442-c45901, 261225-064442-c6f4a6 (test_shutdown_applies, 5 arms, runs 1-25 and 26-50); 261225-064442-2d7ef4 (follower case); fails-without: 261225-053114-8bebe6, 261225-053117-2d6be0, 261225-053119-8df28a |
| A2 | 261225-064442-c45901, 261225-064442-c6f4a6; 261225-064442-bc2a05 (test_indexing_restructure_crash) |
| A3 | 261225-053117-2d6be0, 261225-053119-8df28a; the rule at src/database/shard.cc `ShardEndpoint::close_for_shutdown` |
| A4 | [artifact] docs/mechanisms/pool-shutdown.md |
| A5 | 261225-064454-31c016 (campaign verify: build-test); 261225-064441-78c132 (test_node's two abandon cases, S1 and S2); 261225-064452-06a3f9 (S2's sweep: second signal, autocommit drain, let-finish); fails-without S2: 261225-064504-0ac612 (second signal and registry cases at Xapiand:1f802b7a5), 261225-053121-95bf6b and 261225-062756-6da828 (the abandon case at Xapiand:30656ba35); [ci] CI at the pushed head |

Fix round 1's table (superseded by round 2's code):

Fix round 1, jobs at Xapiand:30656ba35 (code at Xapiand:a3b894e30), TSan -O1 with asserts. Mutants, one commit each
on a3b894e30, pushed: late-open Xapiand:2c24eebcc (F1's refusal reverted), skip-early-close-2 Xapiand:6fbd364f4.

| Criterion | Evidence |
|---|---|
| A1 | 261225-053101-482271, 261225-053101-87e7d6 (test_shutdown_applies, 5 arms incl. late_open, runs 1-25 and 26-50); 261225-053101-00c44f (follower case, 5 rounds); fails-without: 261225-053114-8bebe6 (late_open at late-open), 261225-053117-2d6be0 (test_shutdown_applies at skip-early-close-2), 261225-053119-8df28a (follower at skip-early-close-2) |
| A2 | 261225-053101-482271, 261225-053101-87e7d6 (every arm reads back all acknowledged writes); 261225-053102-02c5d8 (test_indexing_restructure_crash) |
| A3 | 261225-053117-2d6be0, 261225-053119-8df28a (the mutant that skips the early close, and the catch-up, killed); the rule named once at src/database/shard.cc `ShardEndpoint::close_for_shutdown`'s comment, linked from the doc |
| A4 | [artifact] docs/mechanisms/pool-shutdown.md |
| A5 | 261225-053126-9fe50e (campaign verify: build-test); 261225-053121-95bf6b (test_node's two abandon cases, S1); [ci] CI at the pushed head |

One confirming job per finding: F1 261225-053101-482271 (late_open refused) with 261225-053114-8bebe6 (killed without
it); F3 and S1 261225-053121-95bf6b; F4, F5 261225-053126-9fe50e (the suite; no seam throws a non-std exception or
reports a key twice, so these two are code-read fixes).

Round 0's jobs (at Xapiand:ebafbf776be8, superseded by round 1's code): 261225-043530-648430, -043533-b88c4d,
-043535-aba2b1, -043538-fed101, -043548-f790d1, -043551-09720a, -043557-591404 (its test_node failure is S1).

## Findings (correctness review, round 0) and the lead's S1, S2

- F1 (blocking, fixed at Xapiand:c747d8f66): no index opens once the shutdown began. The check is at the top of the
  pool's `h.resolve` (src/database/pool.cc, `make_host`), the first step of every open (new key, failed key's retry,
  reopen after a close), under `shutdown_mtx_` (`shutdown_began`), which `begin_shutdown` holds while it sets
  `shutdown_` and starts the closers. Class: every grouped index's group closes before its shutdown close chore.
  Sites: wake_index, end_drop, pinned() past finished_, a failed slot's retry, a closing slot's reopen: all go through
  run_open → resolve, so the one check covers them. Test: test_shutdown_applies's late_open arm (close_step seam holds
  the closer past its snapshot; the late key's open is refused); fails without at mutant late-open. Lifecycle table:
  two rows (an open in flight at the snapshot; an open that begins after it) and "No open after the snapshot".
- F2 (non-blocking): stays as is (the lead's ruling).
- F3 (fixed at c747d8f66, reshaped at a3b894e30): no busy fallback. A turn that does not come within
  `CLOSE_TURN_TRY` (100 ms) is asked for again after the other keys' tries, until it comes; the key keeps the
  closer's pin, so its catalog close cannot run first. Test: test_node's abandon cases (a turn held through the stop,
  then released in the restart arm's path) and test_shutdown_applies.
- F4 (fixed): each per-key close catches `engine::Error`, `std::exception` and `...`, and records the key failed;
  the pin loop catches `...` too.
- F5 (fixed): `join`'s report sorts and dedupes `failed` before it logs, so a key is named once.
- S1 (lead, the round-0 suite 261225-043557-591404: test_node's two abandon cases, CHECK(names_the_abandoned_index)):
  root cause: the closer waited for the held turn while holding its own pin, and the catalog's shutdown began only
  after the whole walk, so `busy()` took its snapshot branch: "'abandon' (open, 2 pins)", no hold named. It also held
  every later key of the partition from both closes behind that turn. Fix at a3b894e30: the closer pins every key of
  its snapshot, starts `catalog.shutdown()`, then closes the pinned groups round-robin; `busy()` leaves the closers'
  pins out (`Shutdown::held`), so the line reads "'abandon' (open, 1 pin, pinned)" again. Class: the stop's report
  names every abandoned index by its other holders. Sites: busy()'s shutting-down branch and its snapshot branch
  (both subtract the closers' pins). Test: the two test_node cases at the head.

- S2 (lead, round 1's TSan job 261225-053121-95bf6b and rerun 261225-062756-6da828; passes at master
  261225-062743-25905f): root cause: S1's closers were joinable threads (`Shutdown::closers`, pool.cc:584, started at
  pool.cc:1982 in `begin_shutdown`) joined only by `~DatabasePool` (pool.cc:1961). A stop that ends at its bound or
  at a second signal never destroys the pool: `join` returns false and manager.cc:1663 `_Exit(EX_TEMPFAIL)`s. A
  closer whose partition had nothing held had already ended, unjoined, so TSan's `_exit` finalizer reports a thread
  leak and, under halt_on_error=1, aborts: signal 6 instead of 75. Not an owner check and not the retry loop; release
  builds exit 75 (the non-TSan suite passed). Fix: the closers run detached, as `shutdown_wait`'s stop thread does;
  `Shutdown::closing` counts the closers not ended, each closer drops it under `Shutdown::mtx` after
  `close_groups` returns, and `~DatabasePool` waits for 0 after `done`, before the catalogs go (a closer uses the
  catalog and `this` until then). Lifecycle table: three rows added (a close throws, a closer's thread ends, the
  abandon at the bound or a second signal), and "Who runs it" says why the closers are detached.
  Class: no thread the stop starts is joinable when the stop can end past it. Sweep of the ways the stop ends while
  a closer runs: (1) bound: test_a_shutdown_abandons_what_it_cannot_finish_within_its_bound,
  test_a_registry_that_cannot_close_ends_the_stop_at_the_bound, test_an_autocommit_during_the_shutdown_drain_runs_on_the_control_loop
  (all three failed before, pass at the fix); (2) second signal: test_a_second_signal_ends_the_shutdowns_wait (failed
  before, passes); (3) error: a close's throw is caught per key (F4) and the closer goes on, so its thread still ends
  and counts down; an escape from `close_groups` (only the snapshot's allocation) is `std::terminate` as on any
  thread, before and after; (4) clean stop: the destructor waits for `done`, then `closing` 0:
  test_a_write_waiting_for_its_turn_is_let_finish_while_the_budget_has_time and test_shutdown_applies. The other
  site of the class, `shutdown_wait::wait`'s stop thread (src/shutdown_wait.h:71), is already detached. Threads
  started before the stop (cluster writer, groups' loops) still run at the `_Exit`, so they are no leak.

## Result

None yet.

## Messages

- S1 message (lead, mid-round 1: test_node's two abandon cases fail at the round-0 suite): fixed at
  Xapiand:a3b894e30, root cause and fix under Findings S1, confirming job 261225-053121-95bf6b, suite rerun
  261225-053126-9fe50e.
- msg-1 (lead: option B ruled, shard.cc in the file set, faultlab link at Xapiand:a12fec57c): done. Merged origin/master,
  built option B in this session (see Doing and Evidence).

## Rulings I made

- Round 1, F1's shape: the refusal in `resolve`, not "close the group in open_blocking". It is one check before any
  file is touched, and a group never opens, where the other shape opens a group to close it at once. No separate
  drain of in-flight opens: the catalog registers a key's slot (`opening`) before its open runs `resolve`, and the
  check and `begin_shutdown` share `shutdown_mtx_`, so an open that passed the check is in the closers' snapshot,
  whose resident pin waits for that open to end.
- Round 1, S1 and F3: the closers do not run their keys as concurrent tasks (when_all): the closer's
  BlockingScheduler counts one turn per host (`TaskCounters::turns`), and without symmetric transfer two tasks could
  interleave between a turn's grant and its release. The round-robin with a 100 ms try keeps one turn at a time.

- The catch-up is the group's close itself (strata group.hh `close`: checkpoints until one covers the commit index,
  waiting on no peer), run under the turn; the closer skips the turn's ack=none barrier (`TurnUse::shutdown`). That
  barrier is a linearizable read, and at a leader of several copies it waits for a quorum that may be stopping too.
  So the mutant that skips the early close skips the catch-up too: one mutant, not two.
- The closers are threads of their own, one per catalog partition (at most 8): on the transition pool they could
  starve the opens they wait on, and on the work pool the checkpoints' seal builds.

- A deterministic window for A1, when built: a test switch in shard_group.cc (an apply delay read from the
  environment) so the shutdown starts while B's entries still apply, at master and at the mutant every time, instead
  of the C2 repro's 5 hits in 6 runs.
