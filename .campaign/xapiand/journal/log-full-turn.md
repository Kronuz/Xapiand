# log-full-turn: journal

State: waiting on jobs 261224-210249-bf71fb 066d96 cbc0b3 cc4c7f 80def5 a63b41 2ef462 4a6b26 028b24 f0b1fc 5e6c2c 45c3b2 f6ffbf e130d5 59e5cd 0af736 e64839 e75366 (round 8 evidence at 78282c1cb, master merged at 2fdb8f5e9)
Quest: .campaign/xapiand/quests/log-full-turn.md (the lead's; never edit it)

## Doing

- Round 8 evidence at the merged head (master a4d24ceb6 merged): design re-check APPROVE at c712c167f
  (Xapiand:b03002611, accepted at bc7c5f6d7). Round 8's local runs and the attribution are in
  log-full-turn-history.md ("Moved from the journal").

## Next

1. The lead waits on the jobs (State). Mutant refs (pushed, parent 78282c1cb, from r8/mutants.sh):
   no-owe-r8 7ad537f59, no-d1-r8 abe14bf09, no-d9-r8 6bd191668, no-d12-r8 522c9930f, no-c1-r8 2bf5a9bd5,
   no-d14-r8 a87aea45a, no-d15-r8 254d138c3, base-r8 7cabb9a79. The c712c167f-based ones the design re-check read
   are kept locally as mutant/log-full-turn/*-r8-c712.

## Blocked on

- Nothing.

## Messages

- None listed by `campaign brief` this session.

## Evidence

| Criterion | Evidence |
|---|---|
| A1 | 261224-210302-066d96 (the replica checkpoint test passes at the head); fails without: 261224-210416-e64839 (the head's test over master's src, base-r8: document 43 of 160 stalls 30 s, the next write 503s); attribution in the history file, "Attribution (A1, round 0)"; logs in .scratch/xapiand/log-full-turn/{base,diag,diag-docs}/ |
| A2 | round 8 at 78282c1cb: 261224-210302-066d96 (the default case at the head), 261224-210409-59e5cd (`--fails-without` at no-owe-r8); C1: 261224-210308-cbc0b3 (`failed` at the head), 261224-210413-0af736 (`--fails-without` at no-c1-r8); D1/D12/D15: 261224-210314-cc4c7f (`moved` at the head), 261224-210354-f0b1fc (no-d1-r8), 261224-210357-5e6c2c (no-d12-r8), 261224-210400-45c3b2 (no-d15-r8), each `--fails-without`; D9: 261224-210348-4a6b26 (`unpinned` at the head), 261224-210403-f6ffbf (`--fails-without` at no-d9-r8); D14: 261224-210351-028b24 (test_log_full_turn and test_shard_group at the head), 261224-210406-e130d5 (`--fails-without`, test_log_full_turn at no-d14-r8) |
| A3 | [artifact] docs/mechanisms/shard-checkpoint.md, the lifecycle table first, design-checked (CHANGES, D1-D8) and updated for D1, D3-D7 at 17efe9ad1; round 7: one row per end of autocommit and the open (A1-A6, O1-O6, none moot), the measure listing, D12's barrier rule, the unpinned case, at 8906de8e5+; round 8: the listing's no-call-under-lock rule, "The stop" (S1-S4 x owe(false), owe(true), unpinned end), A1/A2/A6 rows, D15's joined-flight proof, at c712c167f; design re-check APPROVE (Xapiand:b03002611) |
| A4 | round 8 at 78282c1cb: 261224-210249-bf71fb (`campaign verify`, build-test); TSan: 261224-210320-80def5 (test_shard_group, test_pool, the default and moved cases), 261224-210326-a63b41 (test_shard_group, test_pool, the default case), 261224-210331-2ef462 (the failed and moved cases), 261224-210418-e75366 (test_log_full_turn incl. D14's deadlock case, test_shard_group; build-tsan, those two targets only) |

## Confirms

- C1=261224-210308-cbc0b3 (the correctness review's one blocking finding: `failed` at the head, the first owed
  checkpoint per node failing once with a non-busy error, both copies cut; its mutant no-c1-r8 is 261224-210413-0af736)

## Review findings

- Correctness (dbdfaa30f) C1, C2, N1 fixed, M1 master's: history. Design converge check (873cb982a): D9, D10,
  D11, D12 in round 7 (Doing); D13 is the ruling's text, the lead's.
- Design re-check round 7 (Xapiand:dc0445129): D9-D12 resolved; D14 (blocking), D15, D16 fixed in round 8
  (round 8); N7 the lead's hunt row; N8 noted (the listing goes if strata gains an unpinned peek); N9 kept (Rulings).
- Design re-check round 8 (Xapiand:b03002611): APPROVE; D14-D16 resolved; D17 (owe-site fallbacks proved by
  reading) the lead's call; D18 (the abandoned stop's row) and N10, N11 noted for the lead.

## Result

- docs/mechanisms/shard-checkpoint.md: the replica checkpoint's lifecycle, the follower's cut, leadership and
  restart, on_checkpoint under the turn, every co_await under a shard's turn; the proof's two cases.
- tests/cluster/test_replica_checkpoint.py: A1/A2's test (3 nodes, one shard at two copies, 40 MiB of documents and a
  40 MiB stream in 4 s, the next write in its turn, read back at both copies, deadlines) and D1's `moved` case.
- src/database/shard.cc: the test switch XAPIAND_AUTOCOMMIT_DELAY_MS; the owed checkpoint's notices.

## Rulings I made

- Round 8, D14: `owe(true)` posts the debounce's own call (`fire_autocommit` -> committer_commit) through
  `post_detached` rather than calling committer_commit: run_detached runs a task inline once the control is cleared,
  which on the applying chore is a sync_wait on the chore's own work. A refused post schedules nothing, like a refused
  `touch`. The hop keeps autocommit_and_rearm (handler.cc, outside the file set) the one re-arm wrapper.
  `post_detached` moved to pool.h's public part for it.
- Round 8, D14: the unpinned re-arm is not marked (`modified`): the endpoint may be gone once the listing unlocks.
  The next attempt's pinned end (A4, a `commit` that finds nothing modified) marks it with `owe` if it still owes:
  one more autocommit in that rare case (a FLUSH committed between the owe and the empty pin).
- Round 8, N9 not done: L_DEBUG compiles to nothing without LOGGER_DEBUG (logger.h:767-772), and the moved case's
  D10 check reads the precondition notice, so the notice stays L_INFO (twice per autocommit while `unapplied_` stays).
- Round 8, N7 (the FLUSH's per-key catch) left to the hunt row, per the lead.

