# shutdown-applies-race: journal

State: implementing option B (lead 2026-12-25); lifecycle table committed in docs/mechanisms/pool-shutdown.md
Quest: .campaign/xapiand/quests/shutdown-applies-race.md (the lead's; never edit it)

## Doing

- 2026-12-25 T1 session 2: merged origin/master (faultlab list, Xapiand:a12fec57c). Wrote the lifecycle table and
  the deadlock check (docs/mechanisms/pool-shutdown.md). Then the fix (pool.cc, pool.h, shard.cc), the test switches
  and the A1/A2 tests.

- 2026-12-25 T1 session 1: read the quest, shard-checkpoint.md, pool.cc's shutdown, strata's run_close and the C2
  repro (indexing-throughput/.scratch/indexing-throughput/c2). Root cause confirmed from the master hit logs (below).
  Started a TSan build dir, build-tsan (-G Ninja, RelWithDebInfo, ASSERTS, TSAN), configure only; stopped it when
  blocked. No code written: both designs need files outside the file set.

## Next

1. Code: per-partition closer threads in begin_shutdown, ShardEndpoint::close_for_shutdown, close_group once,
   commit_blocking on a closed group, turns refused after the close.
2. tests/test_shutdown_applies.cc (single node, old crash shape) and the follower case; TSan build; mutant.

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

| Criterion | Evidence |
|---|---|
| A1 | <no evidence yet> |
| A2 | <no evidence yet> |
| A3 | <no evidence yet> |
| A4 | <no evidence yet> |
| A5 | <no evidence yet> |

## Result

None yet.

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
