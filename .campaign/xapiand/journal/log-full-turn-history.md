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
