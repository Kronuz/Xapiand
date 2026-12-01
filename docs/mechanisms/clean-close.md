# Clean close (design)

Status: design for review (quest clean-close; lead's rulings msg-1, msg-2, msg-3). Nothing here is implemented yet.

A shard's close should cost time and syncs only for what a recovery could not rebuild without it. Today
Xapiand commits nothing for a clean shard: the catalog's shutdown runs the host commit only when
`index->uncommitted()`, and `ShardEndpoint::commit_blocking` returns when nothing was applied. The writes
happen below Xapiand, in two places:

1. strata `group::close()` checkpoints until the bundle covers the commit index. A group opened with no
   closed record (each first open in a process) elects itself, and consensus's `become_leader` appends a
   NoOp. The NoOp moves the applied position past the bundle's position P_b, so the close's checkpoint
   runs in full: it syncs the named files, commits strata (4 index syncs and 5 mutations), and publishes a
   bundle (2 journal artifacts and a checkpoint record).
2. The journal's `Host::close_group` commits a table record for every close, clean or not.

The fix has three parts. Consensus defers a lone voter's election NoOp until the group needs one (b), so a group
that is only read keeps an empty tail; strata's close then finds nothing to checkpoint (a); and the journal
batches the stop's table records into one commit (c). Consensus's part is Detent's (lead's msg-489, relayed as
msg-3).

Measured at t10's scale (e): under load the close's checkpoint is about 80% of Stop 3, and a rebase over the
NoOp tail would keep most of it (its publish), leaving the run that overran at 25-33 s of the 35 s bound. With no
close checkpoint the same runs spend 0.7-2.1 s in Stop 3 under load and 0.2-0.3 s quiet, which is what the lazy
election NoOp plus batching gives t10.

## (a) The predicate: nothing applied past the last bundle

A recovery rebuilds a replica from the bundle at P_b (the application state and the file set's lengths),
strata's durable head P_H ≥ P_b, the committed log entries above P_b (replayed), and consensus's durable hard
state. The close may skip its checkpoint when it has nothing above P_b to cover:

```
clean  ⇔  applied_ ≤ published_      (nothing applied past the bundle P_b)
       ∧  commit index ≤ published_  (nothing committed and still unapplied)
```

strata's close already ends there: `checkpoint_held` returns without a sync or a publish when the capture's
position is at or below `published_`, and the loop stops once the bundle covers the commit index. With an empty
tail the close's only costs are that capture (a chore hop) and the table record. strata adds a fast path that
tests the predicate before the capture, so a clean close takes no chore hop.

The predicate needs no term for strata's own transactions: the bundle at P_b is published after
`sync_and_commit` covers P_b, and any transaction strata holds short of a commit comes from an entry above P_b, so
`!ix_->uncommitted()` follows from the first term (a debug assertion checks it). A write accepted with ack=none
and placed but not committed keeps today's handling: the driver's close drains a waiter that holds a record
(`holds_record`), and the loop then checkpoints what it commits.

The predicate is complete because every kind of state a close could lose is an applied entry above P_b, an entry
committed and not applied, or a placed proposal:

| State that must survive | Where it lives before the close | What makes the close checkpoint |
|---|---|---|
| Document added, replaced or deleted | Command entry; strata transaction | applied_ > published_ |
| Schema, settings or metadata (`set_metadata`, the id counter `ID_HIGH_METADATA`) | Command entry | applied_ > published_ |
| Write accepted with ack=none, placed and not applied | entry above applied_, or a proposal in flight | commit > published_; the driver drains a placed proposal |
| Chunked upload or staging file; a blob volume freed (`app.freed`) | file effects, state.open | applied_ > published_ |
| Open chunked commands of an earlier term, retired by the term's first entry | that entry's effects | applied_ > published_ once the entry applies; see (b) for when it is appended |
| Membership change | Configuration entry | applied_ > published_ |
| An election NoOp (a non-lazy election, see (b)) | NoOp entry | applied_ > published_: checkpointed as today |
| Term or vote | consensus hard state | durable at election (not the close's) |
| A finished merge's unsynced output | strata segments | not state: its inputs are committed; skipping it loses merge work, not data |

Xapiand's own predicate (`modified`, `applied_ != committed_`, `freed_ != freed_covered_`) stays as it is:
it decides the catalog's commit chore, not the group's close. `engine_->dirty()` means "needs a refresh"
and plays no part.

The A2 mutants each drop one term or compare against the wrong position. With a kill -9 after the close, each
mutant loses the state in its row.

## (b) Consensus: a lone voter's election NoOp waits for the first write

Today `become_leader` appends a NoOp at every election, so every group opened without a closed record (each first
open in a process, and each group created in it) has an entry above its bundle and its close checkpoints. Under
this design a lone voter elects itself lazily: it takes leadership and persists its ballot, and appends its term's
NoOp only when the group needs an entry of its term. A group that is only read keeps base == applied, so
`closed_state()`, `close_store`'s close into the journal table, and `Host::park` work unchanged.

Detent's conditions (lead's msg-489, read at consensus:901b677). The general rule "a lone voter reads at its
durable commit" is unsound: in group {L leaving, A}, L appends {A} and commits w; A holds w but its commit lags a
batch (core.h:1406); TimeoutNow needs only matched == last (core.h:1094); A wins alone (core.h:1594, 800), and
with no NoOp A's read index sits below w, a stale read of an acknowledged write. So:

1. The NoOp is skipped only when `lone_voter()` and the durable `commit_index == last_index()` at
   `become_leader` (core.h:756-759, 1596-1605). With commit == last the membership in force is committed and the
   log holds every committed entry. Otherwise the NoOp stays: the D4/TimeoutNow path above, a crash that left
   commit < last (recovery takes commit from the persisted hard state, core.h:124), and an uncommitted
   configuration in the tail (it makes commit < last).
2. `admit_read` (today it needs `log_term(commit) == term`, core.h:1139) admits a lazy lone voter only while no
   earlier-term entry sits above commit. Follower reads go through `admit_read` too (core.h:1306), and a reopen
   from a closed record, which already resumes without a NoOp (core.h:752), must satisfy the same clause.
3. `ChangeMembership` needs a current-term commit (D3(a), core.h:302-304, 1003): on a lazy leader it appends the
   deferred NoOp first, or it would answer NotReady forever.
4. `leader_at_rest` needs `log_term(last) == term` (core.h:623): a lone voter with learners does not rest until
   its first write. Accepted: learners are not a lone-voter shard's normal shape.

The change in consensus: `become_leader` leads and emits RoleChanged with no persist when (1) holds (the persist
then has nothing to write, core.h:719), the `admit_read` clause (2), and the `ChangeMembership` trigger (3).
Detent's test list (msg-489):

- A lazy election persists only the ballot, serves reads, and `closed_state()` holds with base == applied.
- The D4/TimeoutNow sequence still appends the NoOp; a mutant that drops `commit == last` fails it.
- A crash that leaves commit < last takes the NoOp.
- `ChangeMembership` on a lazy leader appends the deferred NoOp, then the change.
- A learner's follower read on a lazy leader.
- A reopen of a lazy group's closed record.
- Xapiand's: chunked-command retirement, below.

Planning: a consensus quest after consensus-timeoutnow-reservation (both touch admission and the core), pending
the owner's yes.

Chunked-command staging files. An open chunked command of an earlier term retires at the first entry of a higher
term (shard_group.cc:247-255 retires its staging file and upload volume; :451 drops it from `state.open`). Today
the election NoOp is that entry. Under lazy election a group that is never written appends none, so a staging file
left by an upload that a crash or a leader change interrupted would stay for as long as the group is only read,
across any number of opens. That is not acceptable for millions of mostly idle groups, so Xapiand retires them at
the open: when the recovered state holds an open chunked command of an earlier term than the group's current one,
`ShardGroup`'s open asks consensus for the deferred NoOp (a driver call next to the `ChangeMembership` trigger,
part of Detent's quest). The NoOp is effective there: it retires the files, so that group's close checkpoints, as
its image changed. Groups with no stale chunked command, nearly all of them, stay lazy. If Detent declines the
call, the fallback is the first write, bounded per group by one staging file and one upload volume per open
chunked command; the note then says so and A2's chunk test asserts retirement at the first write.

Per-open cost:

- With a closed record (same process): 0 syncs, as today.
- Without one (a new process, or a group created in this one), lone voter, commit == last: the ballot persist,
  1 journal sync (today 2: the ballot and the NoOp).
- Otherwise (commit < last, several voters, a stale chunked command): the NoOp, as today.

The close of a group that was only read: no checkpoint (a), and its table record staged for (c)'s commit.

## (c) Journal: the stop's table records in one commit

Every close commits its own table record (`Host::close_group` → `close_into_table` → `commit`), one sync
per group, and each close waits for it before the catalog posts the next. The change:

- `Store::close(deferred)`: the record is staged in the table and the group is released. The log does not
  forget the group's records until the table commit that carries the record is durable.
- `Host::commit_closes()`: one table commit of every staged close record, then the forgets. The pool calls
  it once at the end of Stop 3, and the catalog's sweep calls it once per pass for its evictions.
- `close_into_table` already takes a vector, so the commit is the existing one over more groups.

## (d) Crash points and what an open finds

The clean close writes nothing in the group's log, so its crash points are the table record's.

| Crash point | Table | Log | What the open finds |
|---|---|---|---|
| Before the close, group only read | open | bundle at P_b (or none), ballot record, empty tail | recover P_b, nothing to replay, commit == last: lazy election (ballot only) |
| During the close's skip decision | open | same | same: nothing was written |
| With (c): after the close returned, before `commit_closes()` | open (record staged, not durable) | not forgotten | same as before the close |
| During the table commit | open or closed (one commit, atomic) | not forgotten until durable | the row above, or the row below |
| After the table record | closed, base == applied | forgotten | reopen from the table record; in the same process, with the closed record, no election |
| After a lazy leader's first write was appended, before it committed | open | an entry above commit | commit < last: the NoOp is appended at election (safe), the entry commits or is superseded |
| A stale chunked command, group only read | open | its chunks below P_b, in state.open | the open asks for the NoOp, which retires the files; the close checkpoints |
| A dirty shard at any point | as today: the close checkpoints, crash points unchanged | | |

## (e) Cost: measured today, expected after

### The pool probes (one partition set, 64 shards)

The probes (tests/test_pool.cc `test_probe_clean_close`, `test_probe_many_clean_closes`) run at
Xapiand:1ac727c34. They put the index files on faultfs, count its syncs and mutations across
`pool.finish(); pool.join()`, and compare the journal byte for byte. faultfs syncs are in memory, so the
wall times below include the journal's real syncs but not the index's.

| 64 shards, 8 partitions | index syncs | release (job 261201-072553-927204) | ASan+UBSan (job 261201-073018-11acac) |
|---|---|---|---|
| Created; half written and committed, half never written (2 syncs each) | 64 | 137 ms (2.1 ms per shard) | 359 ms (5.6 ms per shard) |
| New pool, reopened and read (election NoOp; 4 syncs each) | 256 | 250 ms (3.9 ms per shard) | 604 ms (9.4 ms per shard) |
| New pool, reopened, written and committed (table record only) | 0 | 70 ms (1.1 ms per shard) | 120 ms (1.9 ms per shard) |

Serial per close (wall × 8 partitions / 64): about 31 ms (release) and 75 ms (ASan) for a reopened clean
shard, against 9 ms and 15 ms for the table record alone. At t10's 350 shards over 8 partitions that is about
1.4 s (release) and 3.3 s (ASan) of Stop 3. The arm64-flakes stop took 24.2 s, and up to 35 s, so the
probes' close cost does not explain t10's overrun. Detent made the same challenge: 350 × 10.6 ms is about
3.7 s serial.

### t10 at its own scale

Jobs at Xapiand:95db7a20d run t10_lua_asan twice each under a strict hold, with arm64-flakes' harness, a 25 s
PUT in flight at the SIGTERM, and a timing probe that is never landed (.scratch/clean-close/strata-probe.patch,
xapiand-probe.patch). "Skipped" sets STRATA_PROBE_SKIP_CLOSE_CHECKPOINT=1: the close's checkpoint loop does not
run, and the journal's close then refuses, so no table record is written either. "8 busy loops" runs `nice -n
10 yes` ×8 beside the node. Caveat: quiet flagged every run invalid (the CPU speed limit, 60%), and the busy job
also ran beside 8 light holds, so its load is not controlled. The numbers show shape, not a publishable time.

The stop's deadline is one 35 s bound from the join; the in-flight PUT ends before it, so Stop 3 has about 35 s.
Stop 3's close span tracks the summed close time over the 8 serial partitions (Σclose / 8 is within 1 s of the
span in every run), so the per-step sums below divide by 8 to give seconds of Stop 3.

| Job | Host | Close checkpoint | Graceful stop | Stop 3 span (Σclose / 8) | Close loop / Σclose |
|---|---|---|---|---|---|
| 261201-074811-e85666 | quiet | runs | 27.7 / 28.0 s | 1.6 / 1.8 s (1.5 / 1.7) | 82% / 80% |
| 261201-074814-c701ec | quiet | skipped | 26.7 / 26.6 s | 0.28 / 0.20 s (0.27 / 0.19) | 0 |
| 261201-074817-029df5 | 8 busy loops | runs | exit 75 at 65.7 s / 37.5 s | 34.2 s, 330 of 360 / 11.1 s (33.2 / 10.2) | 79% / 81% |
| 261201-074819-ea4a66 | 8 busy loops | skipped | 28.5 / 26.9 s | 2.2 / 0.75 s (2.1 / 0.70) | 0 |

The probe's fields and how they nest (seconds summed over every close, busy runs with the checkpoint, run 1 /
run 2):

```
close_ns            265.8 / 82.0    the catalog's whole shutdown close
├ commit_ns           0.0 / 0.03    the catalog's commit chore (nothing uncommitted)
├ index_close_ns      0.05 / 0.02
└ payload_ns        265.7 / 81.9    the payload close, which runs strata's group close:
  ├ ckpt_loop_ns    210.6 / 66.3    the close's checkpoint loop (close only), nesting per checkpoint:
  │   capture, encode, sync_commit, publish, unlink   (process-wide, see below)
  ├ driver_close_ns  26.1 / 5.6     consensus close and the journal's table record
  ├ release_ns        8.5 / 3.0     the pin release
  ├ leave_ns          0.004 / 0.003
  └ (rest)           20.5 / 7.0     hops between the steps
```

capture, encode, sync_commit, publish and unlink are timed inside `checkpoint_held`, which every checkpoint in the
process runs: the workload's own checkpoints (92 to 127 in the skipped runs) count in them as well as the close's.
They are therefore not a breakdown of ckpt_loop. In the busy runs publish alone sums 293.4 / 81.2 s, more than
ckpt_loop. What they do give is an upper bound on what a rebase would drop, since capture, encode, sync_commit and
unlink of the close's checkpoints are at most their process-wide sums:

| Busy, checkpoint runs | capture | encode | sync_commit | unlink | Their sum, against ckpt_loop | publish (process-wide) |
|---|---|---|---|---|---|---|
| run 1 (029df5) | 19.9 s | 0.001 s | 31.8 s | 6.2 s | ≤ 58.0 of 210.6 s (28%) | 293.4 s |
| run 2 (029df5) | 4.5 s | 0.001 s | 8.9 s | 1.7 s | ≤ 15.1 of 66.3 s (23%) | 81.2 s |

So under load at least 72-77% of the close's checkpoint loop is its publish (the bundle's journal artifacts, the
seal, the checkpoint record and the driver's queue) and the loop's hops. Quiet, the bound says nothing (83% in run
1, where background checkpoints were heavy; 16% in run 2).

### Why not a rebase over the NoOp tail

A rebase (a new small bundle and seal over the same image, its base moved past the NoOps) drops capture, encode,
sync_commit and unlink but keeps the publish, through the same driver and turn log. Those four are at most their
process-wide sums above: 28% / 23% of the close loop. Scaled to 360 closes, the rebase with batched table records
leaves the busy runs at 24.8-32.7 s / 7.7-9.5 s of Stop 3 (low end: every process-wide nanosecond of the four was
the close's; high end: none was). The run that overran stays under 35 s only without margin, so the rebase is
dropped (lead's msg-2).

### Expected after the fix

Under the lazy election NoOp, t10's shards (created in the process; most never written) have empty tails at the
stop, and the written ones are committed, so no close checkpoints: the skipped runs measure that close. They also
wrote no table record, which (c) replaces with one commit per stop. Without (c), each close's table record adds
the difference in driver_close between the runs with and without the checkpoint.

| Run | Today | Lazy election NoOp + (c) (skipped runs) | Lazy election NoOp alone |
|---|---|---|---|
| quiet | 1.5 / 1.7 s | 0.27 / 0.19 s, plus one table commit | about 0.27 / 0.27 s |
| 8 busy loops, run 1 | 36.2 s (overran) | 2.1 s, plus one table commit | about 4.5 s |
| 8 busy loops, run 2 | 10.2 s | 0.70 s, plus one table commit | about 1.1 s |

Under the same load as the run that overran, Stop 3 drops from 36.2 s to about 2.1 s (17× faster), leaving about
33 s of the 35 s bound; A3 measures it at the head once the three parts land. All these runs carry quiet's
invalid flag (above).

## Files each repository changes

- consensus (Detent's quest, after consensus-timeoutnow-reservation, pending the owner's yes): the lazy
  `become_leader` under condition (1), the `admit_read` clause (2), the deferred NoOp for `ChangeMembership` (3)
  and on the host's request at open, their tests (b), and the doc.
- strata: `include/strata/group/group.hh` (the close's fast path on the predicate before the capture, and the
  debug assertion of `!ix_->uncommitted()`), `docs/mechanisms/group-catalog.md`, and a group close test
  (`test/group/`). No recovery or install change.
- journal: `include/journal/journal.h` (`Store::close(deferred)`), `include/journal/host.h` (staged close records,
  `commit_closes()`, forget once durable), and a host test.
- Xapiand: `src/database/pool.cc` (`commit_closes()` at the end of Stop 3 and after a sweep pass),
  `src/database/shard_group.cc` (ask for the deferred NoOp at open when the recovered state holds a stale
  chunked command), the pins in `CMakeLists.txt` (the lead's), the probes turned into A1/A2 tests in
  `tests/test_pool.cc` (with the chunked-command retirement test), and this note.
