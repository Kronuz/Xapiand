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


