# shutdown-applies-race: journal

State: waiting on jobs 261225-043530-648430 261225-043533-b88c4d 261225-043535-aba2b1 261225-043538-fed101 261225-043548-f790d1 261225-043551-09720a 261225-043557-591404 (ready for review at Xapiand:7b7c8241281d; journal at Xapiand:ebafbf776be8)
Quest: .campaign/xapiand/quests/shutdown-applies-race.md (the lead's; never edit it)

## Doing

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

Jobs at Xapiand:ebafbf776be8 (code at Xapiand:7b7c8241281d), TSan -O1 with asserts, the slot's build-tsan. The mutant
is mutant/shutdown-applies-race/skip-early-close, Xapiand:4a39a6d5dc13 (pushed), one commit on 7b7c8241281d.

| Criterion | Evidence |
|---|---|
| A1 | 261225-043530-648430 and 261225-043533-b88c4d (test_shutdown_applies, runs 1-25 and 26-50); 261225-043535-aba2b1 (follower case, 5 rounds); fails-without at the mutant: 261225-043548-f790d1 (test_shutdown_applies), 261225-043551-09720a (follower case) |
| A2 | 261225-043530-648430, 261225-043533-b88c4d (every arm reads back all 250 acknowledged writes at ack=none and ack=quorum, after a power cut and after a clean stop); 261225-043538-fed101 (test_indexing_restructure_crash) |
| A3 | 261225-043548-f790d1, 261225-043551-09720a (the mutant that skips the early close, and with it the catch-up, killed by both A1 tests); the rule named once at src/database/shard.cc `ShardEndpoint::close_for_shutdown`'s comment, linked from the doc |
| A4 | [artifact] docs/mechanisms/pool-shutdown.md |
| A5 | 261225-043557-591404 (campaign verify: build-test); [ci] CI at the pushed head |

## Result

None yet.

## Messages

- msg-1 (lead: option B ruled, shard.cc in the file set, faultlab link at Xapiand:a12fec57c): done. Merged origin/master,
  built option B in this session (see Doing and Evidence).

## Rulings I made

- The catch-up is the group's close itself (strata group.hh `close`: checkpoints until one covers the commit index,
  waiting on no peer), run under the turn; the closer skips the turn's ack=none barrier (`TurnUse::shutdown`). That
  barrier is a linearizable read, and at a leader of several copies it waits for a quorum that may be stopping too.
  So the mutant that skips the early close skips the catch-up too: one mutant, not two.
- The closers are threads of their own, one per catalog partition (at most 8): on the transition pool they could
  starve the opens they wait on, and on the work pool the checkpoints' seal builds.

- A deterministic window for A1, when built: a test switch in shard_group.cc (an apply delay read from the
  environment) so the shutdown starts while B's entries still apply, at master and at the mutant every time, instead
  of the C2 repro's 5 hits in 6 runs.
