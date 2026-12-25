# log-full-turn: journal

State: ready for review (round 8 evidence at the merged head 2fdb8f5e9; code c712c167f, design re-check APPROVE)
Quest: .campaign/xapiand/quests/log-full-turn.md (the lead's; never edit it)

## Doing

- Round 8 evidence at the merged head (master a4d24ceb6 merged): design re-check APPROVE at c712c167f
  (Xapiand:b03002611, accepted at bc7c5f6d7). Round 8's local runs and the attribution are in
  log-full-turn-history.md ("Moved from the journal").

## Next

1. Queue round 8's evidence at the merged head (mutant refs from r8/mutants.sh at this head, pushed as
   mutant/log-full-turn/*-r8; the c712c167f-based local refs kept as *-r8-c712), then wait on the jobs.

## Blocked on

- Nothing.

## Messages

- None listed by `campaign brief` this session.

## Evidence

| Criterion | Evidence |
|---|---|
| A1 | attribution (history file, "Attribution (A1, round 0)"; logs in .scratch/xapiand/log-full-turn/{base,diag,diag-docs}/); round 5: 261224-162157-a9e051 (`--fails-without`, the head's test over the base's code, mutant/log-full-turn/base-r5) |
| A2 | round 5: 261224-162132-dfaef1 (the test at the head); 261224-162138-cc34c3 (`--fails-without` at no-owe-r5); D1: round 6: 261224-185433-f69812 (moved at the head, reaching D1's path); its `--fails-without` at no-d1-r6 not queued (converge); round 5's 23e119 PASSED at no-d1-r5 (cause in Doing); C1: 261224-162114-8b6ab7 (`failed` at the head) and 261224-162127-c6405a (`--fails-without` at no-c1-r5) |
| A3 | [artifact] docs/mechanisms/shard-checkpoint.md, the lifecycle table first, design-checked (CHANGES, D1-D8) and updated for D1, D3-D7 at 17efe9ad1; round 7: one row per end of autocommit and the open (A1-A6, O1-O6, none moot), the measure listing, D12's barrier rule, the unpinned case, at 8906de8e5+; round 8: the listing's no-call-under-lock rule, "The stop" (S1-S4 x owe(false), owe(true), unpinned end), A1/A2/A6 rows, D15's joined-flight proof, at c712c167f |
| A4 | round 5: 261224-162210-b5d113 and 261224-162216-853feb (TSan: test_shard_group, test_pool, the replica checkpoint test, its failed and moved cases); 261224-162221-6ea1a5 (`campaign verify`, build-test; M1, cluster_server_root_write_handoff, is master's hunt row) |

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

