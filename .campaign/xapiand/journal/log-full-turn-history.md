# log-full-turn: journal history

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

## Rulings moved from the journal (round 5)

- Seen once (run2, not this quest's): a fresh index's leader answered its own 40 MiB stream 503 `shard rpc: not_leader: 3`
  naming itself, 8 s in, with Retry-After 1, right after its ready point. The test now lands a write at the leader
  before its bulk writes. For the lead to file if it matters (routing of a fresh lead's own write).

- The attribution probe lives in .scratch (not committed); its diagnostic patch is reverted, and build/ was rebuilt
  at base before the A1 run.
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

## Rulings moved from the journal (round 7)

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

## Review findings (correctness, dbdfaa30f)

- C1 (blocking), fixed at 0667b05d5: class "owes() implies owed implies an autocommit scheduled or running"; sites
  and value test in Doing; test 8b6ab7 / c6405a.
- C2, fixed by the same change: a failed end re-arms on the debounce (unit test's `settled(true)` row).
- N1, done: no blocking hop at close; the notice logs atomics from close_group.
- M1: master's (hunt row), not touched.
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

## Moved from the journal (round 8 evidence round)

### Round 8 Doing

- Round 8 (design re-check CHANGES at 8906de8e5: D14 blocking, D15, D16, N9; the lead's ruling Xapiand:9041d152e).
  Code bdced24be and c712c167f (the hold switch), tests through b4a0f05f5.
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
  - Test fixes after the code (each a head-side false result or a confounded mutant failure, seen locally):
    6d3757aaa a FLUSH whose checkpoint neither took nor skipped the barrier (nothing unapplied) gives None, not a
    D12 failure; 40db26bd5 the D15 step runs only on a held flight (no-d1 then fails on D1's check, not on the hold);
    b4a0f05f5 D16's rule needs the refusal (at no-d12 the FLUSH's own commit notes the precondition); c712c167f
    the hold switch holds only the autocommit's flight (`use == chore`): a FLUSH's skipped flight at no-d12 slept on a
    scheduler without timers and failed for that.
  - Results (.scratch/xapiand/log-full-turn/r8/<run>/out.txt; `CLUSTER_PROCESS_KEEP=1 quiet light NAME 30 ... --
    python3 tests/cluster/test_replica_checkpoint.py r8/xapiand.X [case]`; mutant refs from r8/mutants.sh over
    c712c167f, binaries by r8/build_mutants.sh; RelWithDebInfo, the worktree's build/):
    | Run (code, test) | Result |
    |---|---|
    | unit test_log_full_turn, test_shard_group (bdced24be) | OK 24, OK 156 |
    | unit test_log_full_turn, TSan (build-tsan, bdced24be; 8 min build with ccache) | OK 24, no TSan report |
    | unit test_log_full_turn, no-d14-r8 (8906de8e5's settled_unpinned body) | FAIL: 5 checks of the first case, then `settled_unpinned deadlocked` (10 s join timeout, exit 1): a self-deadlock on macOS, not EDEADLK |
    | unpinned, head (bdced24be) | OK: stream 204 0.1 s after its body; follower node1 closes 1,049,387 B (peak 15,729,198, as r7) |
    | unpinned, no-d9-r8 (over bdced24be) | FAIL: stream 0 (timeout) at 34,799,616 B sent; next write timed out; follower closes with 15,729,198 B owed |
    | A2 default, head (bdced24be) | OK: stream 204 0.1 s after body; follower peaks 8,867,600 (docs), 8,389,419 (stream), under PEAK |
    | failed, head (bdced24be) | OK: follower node1 notes the injected failure, closes 1,049,387 B |
    | moved, head (bdced24be, tests 6d3757aaa to b4a0f05f5) | OK at attempt 1 in all 3 runs: FLUSH 500 refused; reached; flight held; second FLUSH 500, refused in its own turn; owed checkpoint completes, barrier skipped; closes 0 B |
    | moved, no-d15-r8 (over bdced24be, test before 6d3757aaa) | FAIL on D15: attempt 3 reaches the path, the second FLUSH answers 200 (joined the skipped flight). Attempts 1-2 false-failed the D12 check (nothing unapplied): 6d3757aaa |
    | moved, no-d1-r8 (over bdced24be, test 40db26bd5) | FAIL only on `completes its owed checkpoint`: FLUSH refused, precondition noted, no skipped flight |
    | moved, no-d12-r8 (over bdced24be, test b4a0f05f5) | FAIL on the D12 check and the D15 check, both 500 from the hold's sleep (`task::sleep_until on a scheduler without timers`): confounded, fixed by c712c167f |
    | moved, head (c712c167f) | OK attempt 1: both FLUSHes refused, flight held, owed checkpoint completes skipped, closes 0 B |
    | moved, no-d15-r8 (over c712c167f) | FAIL only on D15: the second FLUSH answers 200 (joined the skipped flight) |
    | moved, no-d12-r8 (over c712c167f) | FAIL only on D12: attempt 1 None (nothing unapplied), attempt 2 FLUSH 200, checkpointed past the barrier |
    | moved, no-d1-r8 (over c712c167f) | FAIL only on `completes its owed checkpoint` (no skipped flight: the D15 step notes it and passes on) |
    | unit test_log_full_turn head, no-d14-r8 (rebuilt over c712c167f) | OK 24; FAIL, deadlocked (as above) |
    unpinned, A2 and failed ran at bdced24be: c712c167f changes only the hold switch, which those cases do not set.

### Attribution (A1, round 0)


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

### Rulings, rounds 2-7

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

## Moved from the journal (round 9, CI fix)

- Round 8 evidence at 78282c1cb (master a4d24ceb6 merged), design re-check APPROVE at c712c167f (Xapiand:b03002611,
  accepted at bc7c5f6d7). Mutant refs (pushed, parent 78282c1cb, from r8/mutants.sh): no-owe-r8 7ad537f59, no-d1-r8
  abe14bf09, no-d9-r8 6bd191668, no-d12-r8 522c9930f, no-c1-r8 2bf5a9bd5, no-d14-r8 a87aea45a, no-d15-r8 254d138c3,
  base-r8 7cabb9a79; the c712c167f-based ones are kept locally as mutant/log-full-turn/*-r8-c712.
