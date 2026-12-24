# log-full-turn: journal

State: waiting on jobs 261224-132951-c299b8 261224-132956-fc3340 261224-133001-b6fc19 261224-133004-7b451b 261224-133007-9355c0 (probe 261224-131934-416027)
Quest: .campaign/xapiand/quests/log-full-turn.md (the lead's; never edit it)

## Doing

- Round 3: A2's stream 503 attributed (below): not the fix's, a pre-existing request-deadline defect the fix exposes
  (at the base the stream stalls before its end). The stream case now caches the root's record before its body
  (b9b7cfff1, the test only). A2 local at b9b7cfff1: 3 of 3 rounds pass.

## Next

1. The round's jobs (State), at 604818c93: c299b8 A2 (the test at the head); fc3340 A2 `--fails-without` at the
   no-owe mutant rebuilt at the head (refs/heads/mutant/log-full-turn/no-owe-r3, f12cf76c4); b6fc19 A1
   `--fails-without` at the head's test over the base's code (refs/heads/mutant/log-full-turn/base-r3, b40802e93:
   17efe9ad1's src reverted); 7b451b A4 TSan (test_shard_group, test_pool, the replica checkpoint test); 9355c0 A4
   `campaign verify` (build-test). Round 2's baab3d, 94f3a2 (queued) and 5970a5 (running) are at 66b7c7d14,
   superseded; I cancel no jobs (the lead's prompt): the lead cancels them. Probe 416027 at master (Blocked on 3).
   Each > 40 min with queueing: a fresh agent reads them; then the lead's correctness review.
2. D1's test (Blocked on 2): not written this session (budget); the sequence for the next agent is there.

## Blocked on

1. File set: D1's site is pool.cc:390-392 (`take_turn`); per the lead's ruling it lands after stop-registry-task and
   takes pool.{h,cc} then. Nothing to do here until then.
2. D1's test (lead's ruling: a switch delaying the owed autocommit). Not written: it needs a seam in shard.cc's `owe`
   (`XAPIAND_OWED_DELAY_MS`, read once; the delayed call via `database_pool.run_detached` + `task::sleep_for`, then
   `committer_commit`) and a SIGSTOP choreography I could not iterate inside this session's budget. Sequence: A leads,
   B follows; `?ack=none` writes at A whose last apply crosses half (no later in-turn writer pays it); SIGSTOP A at
   once (inside the 1 s debounce, so no turn at A clears `unapplied_` while B is up); wait for B to lead; SIGSTOP B;
   SIGCONT A (its overdue autocommit's barrier fails at CheckQuorum, `unapplied_` stays); the delayed owed attempt
   (delay > the stop plus election_max) runs with no leader: with D1 it checkpoints (A's close notes < half),
   without it `caught_up()` waits. The no-D1 mutant reverts pool.cc:390-397 only.
3. For the lead (pre-existing, outside the file set): a request's one deadline runs from its arrival
   (search_views.cc `deadline_of`, request_budget 8 s), so every wait after a body that outlasts 8 s runs past it: a
   record read that misses the node's cache fails at once (`ShardMap::ask`: min(now+2 s, until) is past;
   `again` gives up), and the write answers 503: pass_gates (search_views.cc:2994) "The root did not answer the record
   of index ...: the write waits for it", or record_schema (schemas_lru.cc:398-400) "The root's record of ... is not
   available". Probe 261224-131934-416027 at master (b818cdacf): 3 nodes, one copy, a 4 MiB blob over 11 s at a node
   that does not lead the root, a new field written mid-body: local run at this branch answered 503 (pass_gates).
   Options: (a) recommended: the waits after a streamed body take `part_of` (request_budget from where the body ends),
   as a RESTORE's parts do, and shard-groups.md's table says so; (b) `request.begins` at the body's end for a body
   past one budget; (c) leave it, documented. A hunt row or a quest, the lead's call.
4. For the lead (A2's zero-refusal proxy depends on the rate): at the test's 5 MiB/s the follower peaks 8.0-11.1 MiB
   past a cut (under 12 MiB); at ~8.5 MiB/s (a 4 s stream, run in .scratch/.../r3/runs-pace4) it peaked 12,583,470 B,
   558 B past the proxy, with every other check passing (204, next write, read back): the peak is half the bound plus
   rate x the follower's checkpoint latency. Past (bound/2 - window) / latency a follower refuses appends for capacity
   transiently (back-pressure, no stall). A2's "refuses no append" holds at the test's rate; at any rate it is not a
   property of this design. Options: (a) recommended: A2 states the rate (as the test does); (b) owe earlier (a
   quarter) to widen the margin; (c) a rate-independent bound needs flow control from the follower's cut (consensus).

## Attribution (A2 round 2 failure: the stream's 503)

Job 261224-130040-e1b974 (and the predecessor's local run 1): the stream answered 503 in 8.0 s, the docs case passed.
Reproduced locally at 17efe9ad1 + a diagnostic patch (.scratch/xapiand/log-full-turn/r3/diag.patch, reverted;
logs r3/diag/): at the stream's leader node2,
`DIAG stamped miss stream remaining_ms=3999` (its last read before the body, cached), then
`DIAG changed whole=0 known=27 epoch=28 paths=stream,` (a root notice of the index's record change, arriving after that
read: ShardMap::changed erases the cached record, shard_map.cc:143-146), then at the body's end (8.0 s in)
`DIAG stamped miss stream remaining_ms=-3` x3 and `DIAG record_schema state=2 stream` (unknown, writable:
schemas_lru.cc:398-400) -> "unhandled exception in PUT /stream/big: The root's record of 'stream' is not available".
The request's deadline is its arrival + 8 s (search_views.cc:158-166); the stream is paced over 8 s; ShardMap::stamped
(shard_map.cc:516-533) answers from the cache, else asks the root with that deadline, already past: unknown at once.
In passing runs the notice arrived before the leader's last read, so the record stayed cached. The lead's suspects:
the root's own groups' checkpoints (no: the notices are `whole=0` with paths, no lead change or clear), the placement
count (no reader outside shard_group.cc's checkpoint and pressure check, at master and at the fix), on_checkpoint off
`read_applied` (it refreshes the engine, not the root's record cache), D1's skip (a non-leader's checkpoint turn; the
503 is at the leader's handler). Why the base never showed it: its stream stalls at 22-32 MiB, before the body ends.
"Keeps answering it": the next read after the 503 caches the record again (`remaining_ms=3999`), so a retry within
the budget lands; each 8 s retry of the same stream may meet the same miss only if another notice erases it.
Fix (test, b9b7cfff1): the stream case sleeps SETTLE_SECONDS (2 s) after create and writes at the leader once more, so
the record is cached after the last notice; the product defect is Blocked on 3.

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
| A2 | local at b9b7cfff1 (.scratch/xapiand/log-full-turn/r3/runs/rounds.out): rounds 1-3 all pass: the stream 204 in 8.4, 8.1, 8.3 s; followers peak 10.38, 11.14, 10.38 MiB (docs) and 8.39 MiB (stream) under 12 MiB. Round 2 jobs: 261224-130040-e1b974 (at 66b7c7d14) failed: the stream's 503 (attributed above); 261224-130045-baab3d (mutant d77160c32) queued, superseded by this round's |
| A3 | [artifact] docs/mechanisms/shard-checkpoint.md, the lifecycle table first, design-checked (CHANGES, D1-D8) and updated for D1, D3-D7 at 17efe9ad1 |
| A4 | round 2 (at 66b7c7d14): 261224-130052-5970a5 (`campaign verify`) running, 261224-130049-94f3a2 (TSan) queued; both superseded by this round's |

## Result

- docs/mechanisms/shard-checkpoint.md: the replica checkpoint's lifecycle, the follower's cut, leadership and
  restart, on_checkpoint under the turn, every co_await under a shard's turn.
- tests/cluster/test_replica_checkpoint.py: A1's test (3 nodes, one shard at two copies, 40 MiB of documents and a
  40 MiB stream, the next write in its turn, read back at both copies, deadlines).

## Rulings I made

- Round 3: the stream's 503 is fixed in the test (the record cached before the body), not in the product: the
  defect is a request-deadline contract outside the file set (Blocked on 3). The stream keeps its 8 s pace: a faster
  one (4 s, within the budget) breaks A2's peak proxy (Blocked on 4), so pacing under the budget is no fix either.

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
