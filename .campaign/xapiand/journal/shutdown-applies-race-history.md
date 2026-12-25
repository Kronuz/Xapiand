# shutdown-applies-race: journal history

Doing entries trimmed from the journal, oldest first.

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

## Evidence of rounds 0 and 1 (superseded)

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
