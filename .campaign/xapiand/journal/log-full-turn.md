# log-full-turn: journal

State: waiting on jobs 261224-185433-f69812; blocked on lead: converge (6 evidence rounds), no-d1-r6's `--fails-without` refused until it rules
Quest: .campaign/xapiand/quests/log-full-turn.md (the lead's; never edit it)

## Doing

- Round 6 (the lead's question: no-d1-r5's 23e119 PASSED the moved case). Cause: the lead-move write at a copy
  that still names A its leader is forwarded to A (shard rpc); its frame stays in A's socket while A is stopped
  and A serves it at its SIGCONT, in a turn (TurnUse::any) whose ack=none barrier passes at the new leader, so
  `unapplied_` is false when the owed checkpoint's turn comes and D1's skip is never needed. Trace (diag build:
  mutant + L_INFO in take_turn, r6/diag2/replica_checkpoint_moved.4gtzzkol/node2.log:63-65): `DIAG take_turn
  'xapiand://node2/moved' use=0 unapplied=true` at 182012.81, right after A's resume, then `DIAG barrier passed`
  at 182013.78; the root node1 answered that write `504 shard rpc: timed_out` (node1.log:87). It is a race in the
  test, not round 5's code: with A at node1 (round 4's failing run, r4/moved-nod1) the forward ends `aborted` and
  A serves nothing; locally no-d1 passed 5 of 5 with A at node2 and failed 2 of 2 with A at node1 (r6/nod1,
  r6/diag, r6/diag2). D1 is still needed: when the path is reached, no-d1's barrier is refused
  (`consensus call rejected`, r6/nod1x5/.../node2.log:37-40, A at node2).
  - Fix (6ad023e76): the owed notice says `its ack=none barrier skipped` when `unapplied_` is still set under its
    turn (shard.cc commit_group); the case checks it; the lead-move write waits for A's `suspect -> down` at the
    others; an attempt whose notice lacks it (a turn cleared `unapplied_`) proves nothing and runs again in a new
    cluster, MOVED_ATTEMPTS = 5. Locally at the head: 10 attempts with the down-wait, 7 reach the path (every A at
    node1; 3 of 4 with A elsewhere do not), every round passes (r6/head5b: 5 of 5); at no-d1: FAIL `completes its
    owed checkpoint` (r6/nod1x5b, A at node2).
  - Mutants: .scratch/xapiand/log-full-turn/r6/mutants.sh (no-d1-r6 f12bd9a62 over 6ad023e76).

- Round 5 (correctness review CHANGES at dbdfaa30f: C1 blocking, C2, N1; M1 is master's, a hunt row).
  - C1/C2 fix: `owed` is cleared only at the owed autocommit's end (`LogMeasure::settled(failed)`, called once at
    every end of shard.cc `autocommit` that pinned the index, and at the open's end); while `owes()` holds it owes
    again, on the debounce (`schedule_autocommit`) after a failure (before the checkpoint, in it, or busy), at once
    otherwise. `checkpoint()` no longer touches `owed`. Class (one line): owes() implies owed implies an autocommit
    scheduled or running. Sites: failure before the checkpoint (C1), in it (C2), busy, published past half,
    published under half, covered by another commit, not pinned / stopping (moot: the reopen settles), the open's
    replay, a failed in-turn pressure / full-log / COMMIT checkpoint (owed stands). Value test:
    test_shard_group `test_an_owed_checkpoint_stays_scheduled` (the measure as `LogMeasure`, ShardGroup's base).
  - C1 test: `test_replica_checkpoint.py BINARY failed`: A2's cases, stream first (no merges to rescue it), under
    XAPIAND_OWED_CHECKPOINT_FAILS_ONCE (shard.cc `commit`, after its turn: the first owed checkpoint per process
    throws a non-busy std::runtime_error, the reviewer's probe's shape moved into the file set); also checks the
    stream follower logged the injected failure. Mutant no-c1-r5: the autocommit's settle removed, checkpoint()
    settling at once (round 4's mechanism).
  - N1: closes_notice removed; close_group logs the measure's atomics (no loop hop); the test no longer reads
    consensus's retained entries (it only printed them).
  - Scratch: .scratch/xapiand/log-full-turn/r5/ (mutants.sh, build and run logs).

## Next

1. Local (before the jobs): test_shard_group 156 checks pass; `failed` at the head passes (r5/failed-head.out:
   stream 204 0.1 s after its body, follower peak 15.7 MB, closes at 1.0 MB; docs 160 in 13.6 s); at no-c1-r5 it
   fails (r5/failed-noc1.out: the stream stalls at 36 MB sent, the follower node3 closes with 15,729,198 bytes owed;
   docs passes there: merges pay the owed checkpoint, as the reviewer predicted, hence stream first).
2. Round 5's jobs at b1fb6ad01 (code 0667b05d5 + master): 8b6ab7 C1 `failed` at the head; c6405a its
   `--fails-without` at mutant/log-full-turn/no-c1-r5 (0866ae705); dfaef1 A2 at the head; cc34c3 at no-owe-r5
   (d519673e7); c5cf8d D1 `moved` at the head; 23e119 at no-d1-r5 (f5ad9f199); a9e051 A1 at base-r5 (64857b4c9);
   b5d113 TSan (test_shard_group, test_pool, A2's test); 853feb TSan (`failed`, `moved`); 6ea1a5 build-test.
   Mutants: .scratch/xapiand/log-full-turn/r5/mutants.sh. Reviewer's probe 261224-154359-84e4d5 (old head) still
   queued: read it with `campaign job show` when it ends. Then `campaign accept log-full-turn correctness`.

## Blocked on

1. Converge (round 6): `campaign job submit` refused no-d1-r6's job with "converge log-full-turn: 6 evidence rounds
   since its last decision". The class here is not the product's: the case must prove its precondition (an
   unapplied ack=none write at A at the owed checkpoint's turn), and now does by the notice. Ready to queue once the
   lead rules: `campaign job submit --quest log-full-turn --for A2 --fails-without --commit f12bd9a626d1
   --level light --minutes 30 --cpus 4 --build '<the head job's>' -- sh -c 'python3
   tests/cluster/test_replica_checkpoint.py build/bin/xapiand moved'`. Round 6 changed the test file and shard.cc,
   so per `campaign status` A1 (base), A2 (dfaef1, no-owe, C1 failed/no-c1) and A4 (TSan, build-test) need
   resubmitting at f10bbf86b+ (mutants base-r6 528d05964, no-owe-r6 30f267fa8, no-c1-r6 0f0a7caad already built).
1. File set: D1's site is pool.cc:390-397 (`take_turn`), unchanged this round; per the lead's ruling the quest lands
   after stop-registry-task and takes pool.{h,cc} then.

## Messages

- None listed by `campaign brief` this session.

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
| A1 | attribution above (logs in .scratch/xapiand/log-full-turn/{base,diag,diag-docs}/); round 5: 261224-162157-a9e051 (`--fails-without`, the head's test over the base's code, mutant/log-full-turn/base-r5) |
| A2 | round 5: 261224-162132-dfaef1 (the test at the head); 261224-162138-cc34c3 (`--fails-without` at no-owe-r5); D1: round 6: 261224-185433-f69812 (moved at the head, reaching D1's path); its `--fails-without` at no-d1-r6 not queued (converge); round 5's 23e119 PASSED at no-d1-r5 (cause in Doing); C1: 261224-162114-8b6ab7 (`failed` at the head) and 261224-162127-c6405a (`--fails-without` at no-c1-r5) |
| A3 | [artifact] docs/mechanisms/shard-checkpoint.md, the lifecycle table first, design-checked (CHANGES, D1-D8) and updated for D1, D3-D7 at 17efe9ad1; round 5: rows for every end of the owed autocommit (C1, C2, busy, published, not pinned) and the failed case in its Proof section, at 0667b05d5 |
| A4 | round 5: 261224-162210-b5d113 and 261224-162216-853feb (TSan: test_shard_group, test_pool, the replica checkpoint test, its failed and moved cases); 261224-162221-6ea1a5 (`campaign verify`, build-test; M1, cluster_server_root_write_handoff, is master's hunt row) |

## Review findings (correctness, dbdfaa30f)

- C1 (blocking), fixed at 0667b05d5: class "owes() implies owed implies an autocommit scheduled or running"; sites
  and value test in Doing; test 8b6ab7 / c6405a.
- C2, fixed by the same change: a failed end re-arms on the debounce (unit test's `settled(true)` row).
- N1, done: no blocking hop at close; the notice logs atomics from close_group.
- M1: master's (hunt row), not touched.

## Result

- docs/mechanisms/shard-checkpoint.md: the replica checkpoint's lifecycle, the follower's cut, leadership and
  restart, on_checkpoint under the turn, every co_await under a shard's turn; the proof's two cases.
- tests/cluster/test_replica_checkpoint.py: A1/A2's test (3 nodes, one shard at two copies, 40 MiB of documents and a
  40 MiB stream in 4 s, the next write in its turn, read back at both copies, deadlines) and D1's `moved` case.
- src/database/shard.cc: the test switch XAPIAND_AUTOCOMMIT_DELAY_MS; the owed checkpoint's notices.

## Rulings I made

- Round 5: `owed` is cleared only at the autocommit's end, not by `checkpoint()`: a checkpoint in the turn
  (pressure, full log, COMMIT) that fails leaves the owed autocommit, which is scheduled or running, to settle it, so
  one owner decides every retry. The busy end re-arms twice (settled and autocommit_and_rearm); the debounce
  coalesces them by endpoint.
- Round 5: the C1 switch lives in shard.cc `commit` after its turn (the reviewer's probe threw at the end of
  `take_turn`, pool.cc, outside the file set): the same exit for the owed autocommit, the first one per process.
- Round 5: master merged (5d4772fea: index_resolver_lru, test_node; no conflict) so the round's evidence runs at
  what lands.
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
