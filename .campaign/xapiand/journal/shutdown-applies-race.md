# shutdown-applies-race: journal

State: blocked on lead: file set (CMakeLists.txt for A1's faultlab link; src/database/shard.cc for close_group) and the follower case (below)
Quest: .campaign/xapiand/quests/shutdown-applies-race.md (the lead's; never edit it)

## Doing

- 2026-12-25 T1 session 1: read the quest, shard-checkpoint.md, pool.cc's shutdown, strata's run_close and the C2
  repro (indexing-throughput/.scratch/indexing-throughput/c2). Root cause confirmed from the master hit logs (below).
  Started a TSan build dir, build-tsan (-G Ninja, RelWithDebInfo, ASSERTS, TSAN), configure only; stopped it when
  blocked. No code written: both designs need files outside the file set.

## Next

1. Lead: rule on the options under "Blocked on" and extend the file set.
2. Then: write the shutdown lifecycle table in docs/mechanisms/pool-shutdown.md, commit, design check, then code.

## Blocked on

The race, at master (strata 153f0d02): `catalog::run_close(close_mode::shutdown)` takes the chore bit
(catalog_transitions.hh:493) and inside it runs `uncommitted()`, `h_.commit` (pool.cc:883, `commit_blocking`: a
grouped index only schedules its group commit, shard.cc:818-824) and the scope's check-in (owed chores, off the owner's
thread); only after the scope ends does it call `close_payload` (catalog_transitions.hh:566, pool.cc:880,
`close_group`). So the group's applies (JC01, `ShardApplication::transaction`'s `find_key`, shard_group.cc:386) run
during the chore scope whenever entries are still applying. Master hit logs: holder `run_close` <- `begin_shutdown_close`
on Xapiand:T15, reader JC01 in `apply_entry`.

Two needs outside the file set:

1. CMakeLists.txt: A1's test (tests/test_shutdown_applies.cc) needs the power cut, so faultlab's faultfs; faultlab is an
   INTERFACE target reached only by `target_link_libraries(${PROJECT_NAME}_test_shutdown_applies PRIVATE
   faultlab::faultlab)`, beside test_indexing_restructure_crash's line (CMakeLists.txt:1924). One line.
2. The follower case decides the fix's shape. Catch-up bounds only what this replica placed: at a follower the
   remote leader's appends keep applying through Stop 3 (manager.cc:1517: the transport carries the groups until
   they close), and a follower slot with no pins goes to `run_close` at once, so catch-up cannot order its applies
   before the chore scope. Only closing the group first stops them.

Options:

- A. Catch-up only (pool.cc, pool.h): before `catalog.shutdown()`, the pool pins each open grouped index resident,
  takes its turn (whose ack=none barrier is `caught_up`), and marks the endpoint so later turns refuse; then the
  catalog's shutdown runs as today. Fixes A1's single-node shape (every applying entry was placed here). Leaves the
  follower race open.
- B. Catch-up, then close_group, then the close chore (the order the prompt names): as A, then the pool closes the
  group under that turn before unpinning; `close_payload`'s later `close_group` is a no-op and `commit_blocking` on a
  closed group commits nothing directly (the group's close covered it; a failed one leaves the log to replay). Needs
  src/database/shard.cc (`close_group` once, `commit_blocking`). Its hazard: unlike `close_payload`, an early close
  runs while other pins live, and `group_chores_off` swaps the engine's chores under them; safe only if every user of
  `index_chores()` holds the turn (writers do; spelling, written_key and the other engine calls need a check), or if
  the pool waits until its pin is the slot's last.
- Recommendation: B, file set + src/database/shard.cc + CMakeLists.txt; it closes the follower case too.

Also for the lead (the class, wider than the quest): every catalog transition that takes the chore scope off the
group's chore can overlap a group's applies the same way: run_wake (:345), run_demote (:449), run_close in sweep and
bound modes, run_replace (:627), run_stuck_retry (:730). At a follower, applies take no pin, so an idle-looking
follower can be swept or demoted while its leader writes. Not checked further; a separate quest or strata's own rule.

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

- A deterministic window for A1, when built: a test switch in shard_group.cc (an apply delay read from the
  environment) so the shutdown starts while B's entries still apply, at master and at the mutant every time, instead
  of the C2 repro's 5 hits in 6 runs.
