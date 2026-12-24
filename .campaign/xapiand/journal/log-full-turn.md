# log-full-turn: journal

State: waiting on jobs 261224-130040-e1b974 261224-130045-baab3d 261224-130049-94f3a2 261224-130052-5970a5
Quest: .campaign/xapiand/quests/log-full-turn.md (the lead's; never edit it)

## Doing

- Round 2 (the fix, design check 48bfa65bc folded in): one measure (`applied_*` at apply, every role), one scheduler
  (the autocommit, fired at once past half: `ShardGroup::owe`), on_checkpoint on the chore off `read_applied`, D1 in
  take_turn (`TurnUse::checkpoint` skips the ack=none barrier at a replica that does not lead), the table (D1, D3-D7),
  A2's checks and D5 in tests/cluster/test_replica_checkpoint.py.

## Next

1. The four jobs in State (each > 40 min end to end with queueing: a fresh agent reads them); then the lead's correctness
   review. D1's own test waits on Blocked on 2.

## Blocked on

1. File set: D1's site is pool.cc:390-392 (`take_turn`), outside the quest's file set; I changed src/database/pool.h
   (`TurnUse`, one parameter) and pool.cc (the skip, 6 lines) as the ruling names that site. The lead extends the file
   set to src/database/pool.{h,cc} or rules otherwise.
2. D1's second test (the ex-leader completes an owed checkpoint with the other copy stopped) is not written: no
   deterministic sequence exists without a seam. Any turn the ex-leader takes while its peer is up clears `unapplied_`
   (the forwarded read succeeds), and the owed trigger fires at the apply that crosses half, which needs the peer up,
   so the owed attempt runs milliseconds after it is owed, peer up, and succeeds without the fix. Options:
   (a) recommended: a test seam that holds the owed autocommit (env `XAPIAND_SEAM_OWED_DELAY_MS`, read once in
   shard.cc), so the test crosses half at the ex-leader, stops the peer, and the delayed attempt runs with no leader;
   it still needs the ex-leader to keep `unapplied_` across the move, which its own debounced autocommit clears unless
   the move happens inside the 1 s debounce (SIGSTOP of the leader right after the ack=none RESTORE, then its overdue
   autocommit fails at CheckQuorum); (b) an in-process two-voter harness in tests/test_log_full_turn.cc (none exists:
   test_pool and test_shard_group run one voter); (c) accept D1's fix on reading (the review's own trace) with A4.

## Attribution (A1, round 0)


| Run | Result |
|---|---|
| 1 copy, 40 MiB stream | 204 in 8.1 s; next write 204 in 0.0 s |
| 2 copies, 40 MiB stream | stalls at 22.2 MiB sent (23,265,280 B): client timeout at 132 s; next write 503 "its turn did not come in time" at 30 s (the F4 symptom) |
| 2 copies, 40 MiB stream, diag | same stall; the follower node2 refuses every append from entry 18 on: `base=0 last=17 commit=17 applied=17 log_bytes=15728829`, `probe=83` (321+ refusals); the leader's LogFull checkpoint publishes through 17 in 65 ms, then `read_applied` never returns |
| 2 copies, 192 KiB random documents in turn at quorum, diag | the same stall with no upload and no LogFull: the follower refuses entry 46 at `log_bytes=16439264`, `base=0`; the leader's pressure checkpoint published through 24; the next document write times out (60 s) |

What `read_applied(on_checkpoint)` (shard_group.cc:881) waits for: strata's `read_applied`
(strata 153f0d02 include/strata/group/group.hh:411) awaits consensus's `Driver::read`, a linearizable read.
consensus bc89f1a core.h:1276 `admit_read` sends a correlated quorum probe on the next append to each voter;
`ready_reads` (:2072) answers only once a quorum acknowledged it. The follower's log holds its whole history
(`base=0`), so it refuses the append that carries the probe for capacity (core.h:1701, the retention check
against the 16 MiB bound), and a refused append acknowledges no probe (core.h:1784, the failure branch of
`receive_answer`, which never calls `acknowledge_read` :1821) and is retried each `rpc_timeout`. The read waits
until the follower's log is cut, and only the follower's own checkpoint cuts it.

Why that never comes: Xapiand starts no checkpoint at a replica that does not lead. A checkpoint runs only for a
pinned task in the turn (docs/mechanisms/journal-durability.md:238): the leader's writes in turn (pressure,
LogFull), a COMMIT, or the autocommit's commit_group (shard.cc:884), which runs only when `modified`
(shard.cc:770-776). At a follower nothing sets it: its applies reach `app.applied` (shard.cc:585,
`applied_by_group`, marks the engine's view) and only `app.freed` (shard.cc:586-591, an abort or an old term's
open command) raises `modified`. So past 16 MiB applied, every replicated shard stalls: the follower refuses all
appends, the commit index stops, quorum writes and linearizable reads wait forever, and an upload's chunks
(ack=none) fill the leader's log to LogFull.

The leader's turn is not in the cycle: the follower's turn is free, and nothing the leader awaits needs the
leader's turn. Holding it only spreads the stall to the next writer (the 503). Releasing it before the read (the
quest's option) would not end the stall, and is unsafe: `on_checkpoint` (`Shard::checkpointed`, a refresh) is a
writer call that must not overlap the turn holder's lease-less reads (journal-durability.md "Who writes the
index"). Not prospect's or consensus's defect: the read and the refusal behave as their contracts say; the
missing piece is Xapiand's follower checkpoint.


## Evidence

| Criterion | Evidence |
|---|---|
| A1 | attribution above (round 0, logs in .scratch/xapiand/log-full-turn/{base,diag,diag-docs}/); job 261224-120838-2c3b0a (`--fails-without`, at 09a0c6140, the test with no fix): done, failed as it must ("FAIL: docs: document 43 of 160 (10 MiB in) answers 0 in 30.0 s: TimeoutError"; exit 1) |
| A2 | local at 17efe9ad1 (logs .scratch/xapiand/log-full-turn/a2/): run 2 all checks ok: 160 documents (40 MiB) in 15.7 s, the stream 204 in 8.6 s, next writes 0.1-0.2 s, both copies read back; follower peaks 10.77 MiB (docs) and 10.49 MiB (stream) under 12 MiB; logs after the run 0-2.3 MiB, under 12 MiB. Run 1: the same except the stream answered 503 "The root's record of 'stream' is not available" at its end (schemas_lru.cc:396), seen once. Jobs: 261224-130040-e1b974 (the test at 66b7c7d14), 261224-130045-baab3d (`--fails-without` at the mutant d77160c32) |
| A3 | [artifact] docs/mechanisms/shard-checkpoint.md, the lifecycle table first, design-checked (CHANGES, D1-D8) and updated for D1, D3-D7 at 17efe9ad1 |
| A4 | 261224-130052-5970a5 (`campaign verify`, build-test ASSERTS=ON), 261224-130049-94f3a2 (TSan: test_shard_group, test_pool, the replica checkpoint test) |

## Result

- docs/mechanisms/shard-checkpoint.md: the replica checkpoint's lifecycle, the follower's cut, leadership and
  restart, on_checkpoint under the turn, every co_await under a shard's turn.
- tests/cluster/test_replica_checkpoint.py: A1's test (3 nodes, one shard at two copies, 40 MiB of documents and a
  40 MiB stream, the next write in its turn, read back at both copies, deadlines).

## Rulings I made

- Seen once (run2, not this quest's): a fresh index's leader answered its own 40 MiB stream 503 `shard rpc: not_leader: 3`
  naming itself, 8 s in, with Retry-After 1, right after its ready point. The test now lands a write at the leader
  before its bulk writes. For the lead to file if it matters (routing of a fresh lead's own write).

- The attribution probe lives in .scratch (not committed); its diagnostic patch is reverted, and build/ was rebuilt
  at base before the A1 run.
- The threshold counts what a replica applied, not what it received: a checkpoint cuts only what applied
  (consensus core.h:1035), and every entry kind reaches `advance` (strata group.hh:1114-1145).
- The test runs both cases in one cluster on two indexes (independent groups), so it runs once under 30 minutes;
  its whole-run deadline is 20 minutes (SIGALRM), every call has its own.
- Round 2. D7: one measure (`applied_*` at apply) and one scheduler (the autocommit, fired at once via
  `committer_commit`, the debounce's own call); the leader's in-turn pressure check stays as the turn holder paying the
  owed checkpoint on that measure, because L1 (journal-durability.md, outside the file set) and test_pool's
  `test_a_checkpoint_holds_the_turn` (outside it too) hold a writer's pressure checkpoint before its answer. Cost: at a
  leader under in-turn writes, the fired autocommit runs one checkpoint after the in-turn one, publishing little.
- D1's skip covers every turn taken for a checkpoint (`commit()`, `settle_merges`, `checkpoint_in_turn`), not only the
  owed one: at a replica that does not lead they are one path, and none serves a read. At the leader the barrier stays.
- A2's observable is Xapiand's measure at each group's close (`closes_notice`, L_INFO, the test runs `-v -v`), plus
  consensus's retained entries (last - checkpointed) printed beside it. The zero-refusal check is a proxy: the
  follower's peak under the bound less the window (12 MiB); consensus's charged bytes also hold a cut's stepwise
  retirement, which the measure does not see. Margin seen: 1.8 MiB (docs, 10.77 MiB).
- The open's end calls `settled()`: a replay past half fires the autocommit once the index is listed.
- A2 at the base: the base has no measure, so its checks fail there by absence (no close notice); the value-checking
  failure is the mutant's (refs/heads/mutant/log-full-turn/no-owe, d77160c32: no `owe` hook, so no replica that does
  not lead checkpoints; the leader keeps its in-turn and full-log checkpoints).
