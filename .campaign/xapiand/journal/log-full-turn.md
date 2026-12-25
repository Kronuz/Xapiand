# log-full-turn: journal

State: in progress (round 8: D14 D15, local runs)
Quest: .campaign/xapiand/quests/log-full-turn.md (the lead's; never edit it)

## Doing

- Round 7 (converge check CHANGES at 873cb982a: D9 blocking, D10, D11, D12; D13 is the ruling's sentence, the lead's).
  Master merged first (eb7490f20: stop-registry-task, pool.{h,cc} into the set). Code 8906de8e5, test fix after it.
  - D9: class "every end of the autocommit and of the open settles the owed checkpoint's attempt". The empty-pin end
    could not reach the group, so the pool lists each open group's measure by key (`measure_open` at the open's end,
    before its `settled`; `measure_closed` first in `close_group`, in `refuse_opened_group`, in `~ShardEndpoint`, only
    when it is the one listed) and `settled_unpinned(key)` settles a failed attempt on it under the lock unlisting
    takes. Sites, each a row of the doc's new table (12 rows: A1-A6 autocommit, O1-O6 open): A1 the delay switch's
    stop end, A2 empty pin (closing, not open, open failed, the switch), A3 no group, A4 success, A5 busy, A6 failure
    before/in the checkpoint or merges' settle; O1 before the group, O2 fenced, O3 failure before listing, O4 not
    leading, O5 leader, O6 refused opened group. No row says moot. Value tests: test_log_full_turn (listing: unlisted,
    listed past half -> debounce, listed under half -> clears, replaced by a reopen, unlisted after close; 16 checks),
    test_shard_group's settled rows (A4-A6), cluster `unpinned` (A2) and `failed` (A6). A1 and O1-O3/O6 are not run
    by a test: A1 is the test switch's own end; O-ends make no measure or settle on none (by reading).
  - D12: `TurnUse::checkpoint` became `TurnUse::chore`, passed only by the autocommit (`commit(..., chore)`,
    `settle_merges`); `checkpoint_in_turn` and every request's commit (COMMIT, FLUSH) are `any` and take the barrier.
    Class "only the autocommit's turn skips": sites commit's own turn, a joined flight (`CommitFlight::skipped`: an
    `any` commit never joins a flight that skipped), settle_merges, checkpoint_in_turn. Value test: the moved case's
    FLUSH at A (a COMMIT is relayed to the leader, search_views.cc commit_database_view, so a FLUSH is the request
    that commits at a non-leader; nodes run --admin-commands). The joined-flight site has no test (timing).
  - D10: take_turn notes `takes its autocommit's turn with an ack=none write unapplied, at a replica that does not
    lead` before the skip (the no-d1 mutant keeps it), and `could not apply an ack=none write before its turn` on a
    refused barrier. The case waits for the precondition note, then requires the owed checkpoint's completion.
  - D11: `mark` is taken right after A owes, before A's stop, so no owed checkpoint ends unseen.
  - Local results (.scratch/xapiand/log-full-turn/r7/<run>/out.txt and its node logs; binaries
    xapiand.{head,no-d9-r7,no-d12-r7,no-d1-r7}; each `CLUSTER_PROCESS_KEEP=1 quiet light NAME 30 ... -- python3
    tests/cluster/test_replica_checkpoint.py r7/xapiand.X [unpinned|moved|failed]`):
    | Run | Result |
    |---|---|
    | unit test_log_full_turn, test_shard_group | OK 16, OK 156 |
    | unpinned, head | OK: stream 204 0.5 s after its body; follower node1 notes the empty pin, closes 1,049,387 B |
    | unpinned, no-d9-r7 | FAIL: stream 0 (timeout) at 36,241,408 B sent; next write timed out; follower node2 closes with 15,729,198 B owed |
    | moved, head (after the test's log-wait fix) | OK attempt 1: FLUSH 500 `consensus call rejected`, A node2 notes the precondition, completes `... its ack=none barrier skipped`, closes 0 B |
    | moved, no-d12-r7 | FAIL only on the FLUSH check: FLUSH 200 and it checkpointed past the barrier |
    | moved, no-d1-r7 | FAIL only on `completes its owed checkpoint`: FLUSH refused (ok), precondition noted (ok); node1.log:106-108 `takes its autocommit's turn ...`, `could not apply ... consensus call rejected`, `Autocommit ... failed`, retried on the debounce (:110-111) |
    | A2 default, head | OK: docs 160 in 7.2 s, stream 204 0.1 s after body, every close under 12,582,912 |
    | failed, head | OK: follower notes the injected failure; closes 1,049,387 B |
    The first moved run at head failed the FLUSH check only because the test read A's log before the logger wrote the
    refusal (node3.log:36 had it); the case now waits 5 s for it.
  - Mutant refs over cd0958407 (code 8906de8e5; refs/heads/mutant/log-full-turn/*, from r7/mutants.sh): no-owe-r7
    0932968fb, no-d1-r7 1e4526e8f, no-d9-r7 630cbe2db, no-d12-r7 8744b9673, no-c1-r7 f2e6d0bd6, base-r7 8f6d83f65.
    Local binaries built by r7/build_mutants.sh (swap, build, restore).

- Round 8 (design re-check CHANGES at 8906de8e5: D14 blocking, D15, D16, N9; the lead's ruling Xapiand:9041d152e).
  Code and tests bdced24be.
  - D14: class "no call leaves the listing while `measures_mtx_` is held, and no owe schedules once the stop began".
    Calls under the lock, swept (pool.cc): `measure_open` (map find/emplace), `measure_closed` (find/erase),
    `settled_unpinned` (find + `LogMeasure::settle()`, atomics only; it answers "owes again" and calls no hook). The
    autocommit (A1, A2) schedules that after unlocking with its own endpoint (`owe_autocommit(pool, endpoint, false)`).
    Owe sites, swept (shard.cc): `owe(false)` (A5, A6 via `settled(true)`): the debounce's `touch`, refused -> nothing
    (the committer_commit fallback is gone); `owe(true)` (an apply past half, A4, O4, O5): posts `fire_autocommit`
    (committer_commit on the control loop) through `post_detached`, refused once the control is cleared -> nothing,
    never inline on the applying chore (the same chain reached sync_wait there before); the unpinned re-arm: `touch`,
    as owe(false). Other `committer_commit`/`schedule_autocommit` callers (a write's autocommit shard.cc
    `schedule_autocommit`, `commit_blocking`, `app.freed`, `autocommit_and_rearm`) are not the owed checkpoint's and
    hold no lock. Table: new section "The stop" (S1 Stop 2's debounce stop, S2 its drains, S3 set_control(nullptr),
    S4 Stop 3's closes) x (owe(false), owe(true), unpinned end); A1/A2 rows name `settle()` and the unlocked
    schedule; A6 says no failure re-arms at once after S1. Value test: test_log_full_turn
    `test_the_listing_calls_nothing_under_its_lock` (a listed measure whose owe re-enters `settled_unpinned` and
    `measure_closed`, settled on a thread joined with a 10 s timeout; `_Exit(1)` on a deadlock).
  - D15: test switch `XAPIAND_SKIPPED_FLIGHT_HOLD_MS` (shard.cc `commit`): a flight whose turn skipped the barrier
    waits that long, published, before its checkpoint. The moved case sets 5000 and sends a second FLUSH once A notes
    the hold: it must not join (the refusal note appears after it). Mutant no-d15-r8 drops shard.cc's
    `(use == TurnUse::chore || !commit_flight_->skipped)`.
  - D16: the moved case gives None when `reached` comes before the FLUSH's `refused`, and looks for `done` only
    before `refused`.
  - Results (.scratch/xapiand/log-full-turn/r8/<run>/out.txt; binaries xapiand.{head,no-d15-r8,no-d9-r8,no-d12-r8,
    no-d1-r8}; mutant refs from r8/mutants.sh, built by r8/build_mutants.sh):
    | Run | Result |
    |---|---|
    | unit test_log_full_turn, test_shard_group (head) | OK 24, OK 156 |
    | unpinned, head | OK: stream 204 0.1 s after its body; follower node1 closes 1,049,387 B (peak 15,729,198, as r7) |
    | unit test_log_full_turn, no-d14-r8 (8906de8e5's settled_unpinned body) | FAIL: 5 checks of the first case, then `settled_unpinned deadlocked` (the 10 s join timeout, exit 1): a self-deadlock on macOS, not EDEADLK |
    | unpinned, no-d9-r8 | FAIL: stream 0 (timeout) at 34,799,616 B sent; next write timed out; follower node1 closes with 15,729,198 B owed |
    | A2 default, head | OK: stream 204 0.1 s after body; follower peaks 8,867,600 (docs) and 8,389,419 (stream), under PEAK |
    | moved, no-d15-r8 (test before 6d3757aaa) | FAIL on D15: attempt 3 reaches the path (FLUSH 500 refused, the flight held), then the second FLUSH answers 200: it joined the skipped flight. Attempts 1-2 found nothing unapplied: their FLUSH checkpointed with no barrier (200), a head-side false failure of the D12 check, fixed by 6d3757aaa (None when the FLUSH's checkpoint neither took nor skipped the barrier) |
    | moved, head | OK attempt 1: FLUSH 500 refused; reached; holds the flight; second FLUSH 500, refused in its own turn; owed checkpoint completes, barrier skipped; closes 0 B |

## Next

1. Design-lens re-check of round 7 (the converge ruling's gate); then the lead queues the evidence: `unpinned` at the
   head and its `--fails-without` at no-d9-r7; `moved` at the head and at no-d1-r7 and no-d12-r7; A1 at base-r7; A2,
   `failed` (and no-c1-r7, no-owe-r7); A4 (TSan: test_log_full_turn, test_shard_group, test_pool, the cluster cases;
   build-test). Mutant commits from r7/mutants.sh at the pushed head.

## Blocked on

1. Evidence budget: `campaign job submit --for` refuses until a design-lens APPROVE after the converge ruling; no
   tagged job queued this round (the lead's instruction).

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
| A3 | [artifact] docs/mechanisms/shard-checkpoint.md, the lifecycle table first, design-checked (CHANGES, D1-D8) and updated for D1, D3-D7 at 17efe9ad1; round 7: one row per end of autocommit and the open (A1-A6, O1-O6, none moot), the measure listing, D12's barrier rule, the unpinned case, at 8906de8e5+ |
| A4 | round 5: 261224-162210-b5d113 and 261224-162216-853feb (TSan: test_shard_group, test_pool, the replica checkpoint test, its failed and moved cases); 261224-162221-6ea1a5 (`campaign verify`, build-test; M1, cluster_server_root_write_handoff, is master's hunt row) |

## Review findings

- Correctness (dbdfaa30f) C1, C2, N1 fixed, M1 master's: history. Design converge check (873cb982a): D9, D10,
  D11, D12 in round 7 (Doing); D13 is the ruling's text, the lead's.

## Result

- docs/mechanisms/shard-checkpoint.md: the replica checkpoint's lifecycle, the follower's cut, leadership and
  restart, on_checkpoint under the turn, every co_await under a shard's turn; the proof's two cases.
- tests/cluster/test_replica_checkpoint.py: A1/A2's test (3 nodes, one shard at two copies, 40 MiB of documents and a
  40 MiB stream in 4 s, the next write in its turn, read back at both copies, deadlines) and D1's `moved` case.
- src/database/shard.cc: the test switch XAPIAND_AUTOCOMMIT_DELAY_MS; the owed checkpoint's notices.

## Rulings I made

- Round 7, D9: option (b) in Xapiand, no strata change: the pool lists open groups' measures by key (a map node per
  open group) rather than a catalog lookup (strata's resident pin and try_pin both answer empty on `closing`, and
  `snapshot()` is O(slots) per call). Settling under the listing's lock is safe: unlisting precedes every close and
  the entry's destruction, and the owe hook only logs, sets two atomics and touches the debounce.
- Round 7, D9: the stop end of the delay switch settles too (A1), so every end of autocommit goes through a settle.
- Round 7, D12: the request in the check is a FLUSH (`--admin-commands` on the moved case's nodes): a COMMIT at a
  replica that does not lead is relayed to the leader and never takes this replica's turn. A refused barrier is
  noted at L_WARNING (the failure path only); the precondition note is L_INFO and only on the autocommit's turn, so
  the leader's turns read no leadership they did not read before.
- Round 7, D10: the precondition note repeats for each autocommit turn while `unapplied_` stays (its commit and its
  settle_merges each take one), once per autocommit at most twice.

- Round 5: `owed` is cleared only at the autocommit's end, not by `checkpoint()`: a checkpoint in the turn
  (pressure, full log, COMMIT) that fails leaves the owed autocommit, which is scheduled or running, to settle it, so
  one owner decides every retry. The busy end re-arms twice (settled and autocommit_and_rearm); the debounce
  coalesces them by endpoint.
- Round 5: the C1 switch lives in shard.cc `commit` after its turn (the reviewer's probe threw at the end of
  `take_turn`, pool.cc, outside the file set): the same exit for the owed autocommit, the first one per process.
- Round 5: master merged (5d4772fea: index_resolver_lru, test_node; no conflict) so the round's evidence runs at
  what lands.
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
