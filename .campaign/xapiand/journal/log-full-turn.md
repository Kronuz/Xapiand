# log-full-turn: journal

State: waiting on jobs 261224-135944-c77081 261224-135946-688569 261224-135948-852770 261224-135951-101a73 261224-135954-f9b13b 261224-140002-991cf7 261224-140004-4d9a21
Quest: .campaign/xapiand/quests/log-full-turn.md (the lead's; never edit it)

## Doing

- Round 4 (lead's prompt, 2026-12-24): D1's test, A2 restated, the stream's re-cache write kept naming A9, at
  Xapiand:d6aa064c0. The lead cancelled round 3's five jobs.
  - D1's test: `test_replica_checkpoint.py BINARY moved`. Switch XAPIAND_AUTOCOMMIT_DELAY_MS (shard.cc `autocommit`,
    read once): every autocommit sleeps it (cancelled by the server's stop) before pinning. Sequence: one shard at
    three copies (two copies cannot move the lead: a stopped leader's peer cannot elect alone, and at SIGCONT the
    leader refuses its pre-votes, run moved3); a RESTORE `?ack=none` of 11 documents of 400 KiB (one entry each,
    about 800 KB with terms: 8.80 MB in 14 entries, all but the last under half, so no in-turn proposal pays it);
    A's `owes a checkpoint` notice; SIGSTOP A; a write lands at another copy, whose term is new; SIGCONT A; 6 s to
    follow; SIGSTOP the other two; A logs `checkpointed what it owed` and closes with its log under half.
  - Local: head 3 of 3 (moved4, runs/moved.out rounds 1-2): A closes with 0 bytes. No-D1 mutant (pool.cc skip
    removed): fails as it must (moved-nod1: `Autocommit of 'xapiand://node1/moved' failed after 170µs: consensus call
    rejected`, A closes with 8,803,511 bytes, 15 entries).
  - A2: STREAM_SECONDS 4 (10 MiB/s); each document and the stream (from its body's end) answer within
    REQUEST_SECONDS (8 s, request_budget); the follower's peak is printed against PEAK, no longer checked; RETAINED
    kept (fails at the base by absence, at the no-owe mutant by value). Local 3 of 3 (runs/a2.out): docs 4.9-5.7 s,
    the stream 204 0.0-0.1 s after its body, follower peaks 9.24-9.99 MB (docs), 8.39 MB (stream).
  - Scratch: .scratch/xapiand/log-full-turn/r4/ (runs, mutants.sh).

## Next

1. The round's jobs, at dfd357ba2 (code d6aa064c0): c77081 A2 at the head; 688569 A2 `--fails-without` at
   mutant/log-full-turn/no-owe-r4 (91eb0d9e7); 852770 D1's test at the head; 101a73 D1's test `--fails-without` at
   mutant/log-full-turn/no-d1-r4 (c4f565a5a); f9b13b A1 `--fails-without` at mutant/log-full-turn/base-r4 (9ec591bee,
   the base's src under the head's test); 991cf7 A4 TSan (test_shard_group, test_pool, both cases); 4d9a21
   `campaign verify` (build-test). The mutants are built by .scratch/xapiand/log-full-turn/r4/mutants.sh. TSan risk:
   A2's 8 s per-write bound under TSan's slowdown is unproven locally. Then the lead's correctness review.

## Blocked on

1. File set: D1's site is pool.cc:390-397 (`take_turn`), unchanged this round; per the lead's ruling the quest lands
   after stop-registry-task and takes pool.{h,cc} then.

## Messages

- None listed by `campaign brief` this session.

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
| A1 | attribution above (logs in .scratch/xapiand/log-full-turn/{base,diag,diag-docs}/); round 4: 261224-135954-f9b13b (`--fails-without`, the head's test over the base's code, mutant/log-full-turn/base-r4) |
| A2 | round 4: 261224-135944-c77081 (the test at the head); 261224-135946-688569 (`--fails-without` at mutant/log-full-turn/no-owe-r4, the no-owe mutant rebuilt at the head); D1's test 261224-135948-852770 (moved, at the head) and 261224-135951-101a73 (`--fails-without` at mutant/log-full-turn/no-d1-r4) |
| A3 | [artifact] docs/mechanisms/shard-checkpoint.md, the lifecycle table first, design-checked (CHANGES, D1-D8) and updated for D1, D3-D7 at 17efe9ad1; its Proof section names A2's rate and the moved case at d6aa064c0 |
| A4 | round 4: 261224-140002-991cf7 (TSan: test_shard_group, test_pool, the replica checkpoint test and its moved case); 261224-140004-4d9a21 (`campaign verify`, build-test) |

## Result

- docs/mechanisms/shard-checkpoint.md: the replica checkpoint's lifecycle, the follower's cut, leadership and
  restart, on_checkpoint under the turn, every co_await under a shard's turn; the proof's two cases.
- tests/cluster/test_replica_checkpoint.py: A1/A2's test (3 nodes, one shard at two copies, 40 MiB of documents and a
  40 MiB stream in 4 s, the next write in its turn, read back at both copies, deadlines) and D1's `moved` case.
- src/database/shard.cc: the test switch XAPIAND_AUTOCOMMIT_DELAY_MS; the owed checkpoint's notices.

## Rulings I made

- Round 4: the switch delays every autocommit, not only the owed one: the debounced autocommit of the RESTORE fires at
  A's SIGCONT, and its turn (barrier passing while a leader is up) would clear `unapplied_` and pay the owed checkpoint
  before the others stop, so the mutant would pass. It lives in shard.cc's `autocommit`, in the file set.
- Round 4: D1's test uses three copies, so the lead moves (two can elect) and the ex-leader is then alone; "the other
  copy stopped" is every other copy.
- Round 4: two L_INFO notices, `owes a checkpoint` (shard.cc owe hook) and `checkpointed what it owed` (commit_group,
  when the owed flag was set), once per half bound each: L_DEBUG compiles out (LOGGER_DEBUG unset), and the test needs
  both. An in-turn pressure payment is not noted.
- Round 3: the stream's 503 is fixed in the test (the record cached before the body), not in the product: the
  defect is request-deadline's A9 (the lead's ruling).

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
