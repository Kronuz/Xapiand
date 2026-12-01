# Clean close (design)

Status: design for review (quest clean-close; lead's rulings msg-1 to msg-5). Nothing here is implemented yet.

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

The fix has three parts. Consensus defers a lone voter's election NoOp until the group needs one, and its close
carries the closed hard state into the journal's table record, so a group that is only read closes into the table
over its ballot (b); strata's close finds nothing to checkpoint (a); and the journal batches Stop 3's table records
into one commit (c). Consensus's and the journal's parts are Detent's (lead's msg-489 and msg-490, relayed as
msg-3 and msg-5).

Measured at t10's scale (e): under load the close's checkpoint is about 80% of Stop 3, and a rebase over the
NoOp tail would keep most of it (its publish), leaving the run that overran at 25-33 s of the 35 s bound. With no
close checkpoint the same runs spend 0.7-2.1 s in Stop 3 under load and 0.2-0.3 s quiet, the shape the lazy
election plus batching gives t10; A3 measures it.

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
| Write accepted with ack=none, placed and not applied | its entry, persisted before the answer (shard.cc:590-595), above applied_ | committed: commit > published_; placed and not committed: neither term, its persisted record keeps it, and a close with a batch past the checkpoint releases the group instead of closing it into the table (worker.h:690-693), so recovery replays it |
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

## (b) Consensus: no NoOp until the first write, and a close over the ballot

Today a group opened without a closed record (each first open in a process, and each group created in it) elects
itself in two journal batches: `become_candidate` persists the ballot (`persist(StorageBatch{hard_, nullopt})`,
core.h:1594), then `become_leader` appends a NoOp (core.h:1600-1602). Both follow the bundle's checkpoint record,
and the bundle carries the hard state (checkpoint.h:97). Each batch alone keeps the group out of the table:
`close_store` closes into the table only when no batch follows the checkpoint (worker.h:692, `frontier.sequence !=
frontier.base_sequence`), the journal's `Store::close` requires a checkpoint covering every batch (journal.h:359),
and a released group never parks, since park takes only a group whose one live record is a checkpoint
(turn_log.h, `idle()`). consensus's own test shows it (driver_close_test.cc:676-725: "released, not closed into
the table").

The design removes both obstacles and keeps persist-before-act:

- The NoOp waits for the first proposal, under Detent's conditions (msg-489, below). A group that is only read
  keeps base == applied == last, so `closed_state()` holds.
- The ballot persists before the voter leads, as today: one sync per open without a closed record.
- The close carries the closed hard state into the table record, so the ballot batches above the base need not
  survive in the log (msg-490, below).

### The NoOp: Detent's conditions (msg-489, read at consensus:901b677)

The general rule "a lone voter reads at its durable commit" is unsound: in group {L leaving, A}, L appends {A} and
commits w; A holds w but its commit lags a batch (core.h:1406); TimeoutNow needs only matched == last
(core.h:1094); A wins alone (core.h:1594, 800), and with no NoOp A's read index sits below w, a stale read of an
acknowledged write. So:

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

### The ballot: the table record carries the closed hard state (msg-490, msg-5)

A deferred ballot was considered and is unsound at close (Detent's lead, msg-490): `closed_state()` records
`durable_` (core.h:332), which is T-1 while the ballot is deferred, and a reopen resumes as leader of that term
(core.h:752). In the D4 case T-1 was L's term, one A never won. The reopen precedent does not transfer: a reopen
requires `closed.hard == durable_` (core.h:340), and `term_record_` only re-carries an already durable hard state
(core.h:720). A reused term also defeats the response tokens, which restart at 0 per Core (core.h:686-688, 1738)
and which the term filter (core.h:1426) cannot tell apart across incarnations. So the ballot persists first, and
the close supersedes it instead:

- consensus's close. `close_store` (worker.h:690-693) closes into the table when every batch above the base
  holds only hard state: the base is the last entry (`base_index_ == applied_ == last_index()`, which
  `closed_state()` already requires of base and applied) and the batches after the checkpoint carried no log
  mutation. The table record is the checkpoint's manifest plus `closed_state()`'s hard state (`durable_`, the
  persisted ballot's term and vote). Any batch with a log mutation above the base keeps today's rule: the group is
  released, its records durable in the log, and recovery replays them.
- The journal's close. `Store::close` (journal.h:359) accepts batches above the base when its caller states that
  the record supersedes them (they hold only hard state the record carries); the table entry's base becomes the
  last record's sequence, so the log forgets the ballot batches with the rest. The table entry's manifest gains the
  closed hard state: a journal format change, open until release.
- Recovery. The closed hard state lives in the manifest, so it travels with every checkpoint record made from
  it, and recovery from any checkpoint record that carries one takes the later of the bundle's hard state and the
  record's (the higher term; at equal terms, the record's vote). The table is one such record. A reopen from the
  table writes the table's manifest back into the log as the group's first checkpoint record (`turns_->stage(...
  Checkpoint, entry->manifest ...)`, journal.h:609-610); a kill before the next ballot persists then recovers from
  that log record (`restore_checkpoint(records.front().payload)`, journal.h:617-621), which carries the same hard
  state and takes the same merge. A merge done only for the table would recover the bundle's older term there and
  elect T again. `reopen()`'s check `closed.hard == durable_` (core.h:340) then holds for a closed record of the
  same process, which resumes the term it won. A new process elects T+1 and persists its ballot.

Learners are unaffected: they persist any higher term (core.h:1197-1209), nothing is sent while a persist is out
(core.h:1178, 1515, 1129), and commit and read answers carry the durable commit (core.h:1134, 1660). The B28 path
does not conflict (core.h:1539). Reads stay linearizable under the NoOp's conditions.

### Consensus's and the journal's change, and tests

The change: `become_leader` leads and emits RoleChanged with no NoOp when condition (1) holds, the `admit_read`
clause (2), the deferred NoOp for `ChangeMembership` (3) and on a host's request (below), `close_store`'s close
over hard-state-only batches with the closed hard state in the record, recovery's merge, and the journal's close
and manifest field. Tests, Detent's list (msg-489) with the close's:

- A lazy election persists only the ballot, serves reads, and `closed_state()` holds with base == applied.
- A group opened in a new process and only read closes into the table (`status == closed`); its record holds
  the ballot's hard state, and the log forgets the ballot batch.
- Recovery from that record takes the later hard state; a mutant that takes the bundle's fails (it would elect
  the ballot's term again).
- A close with a log mutation above the base is still released, not closed.
- The D4/TimeoutNow sequence still appends the NoOp; a mutant that drops `commit == last` fails it.
- A crash that leaves commit < last takes the NoOp.
- `ChangeMembership` on a lazy leader appends the deferred NoOp, then the change.
- A learner's follower read on a lazy leader.
- A reopen of a lazy group's closed record, in the same process and from the table in a new one.
- A reopen from the table, then a kill before the next ballot persists: recovery from the log's checkpoint record
  (journal.h:617-621) takes the record's hard state T and elects T+1; a mutant that merges only from the table
  fails it (it recovers the bundle's term and elects T again).
- Xapiand's: chunked-command retirement, below.

Planning: a consensus quest with the journal's change, after consensus-timeoutnow-reservation (both touch
admission and the core), pending Detent's owner's yes.

### Chunked-command staging files

A chunked command's id carries the term its leader saw when the command began (`next_chunked_id` seeds the id
range from `driver().state(id).term`, shard_group.cc:957-966; `propose`, shard.cc:597-602). Its chunks apply only
in that term (`in_its_term`, shard_group.cc:75-81). The first entry of a higher term retires every open chunked
command of a lower one: `effects` retires its staging file and upload volume (shard_group.cc:247-255) and
`advance` drops it from `state.open` (:451). Today the election NoOp is that entry.

Stale is therefore "the term the group now leads at is above the command's term": the same comparison
`chunked_term(id) < e.term` that the retiring entry makes, with e.term the elected term. It is not decidable at
the open. After a kill -9 mid-upload at term T, the recovered hard term is T, equal to the command's, and the
election to T+1 runs after Start (core.h:752-757); a check at the open would find nothing stale (the review's
F2). A live command is one whose term is the leader's: a reopen from a closed record in the same process resumes
the closed term (core.h:342-345 and `Start`, core.h:752), so an upload in progress keeps its term and its
chunks still apply.

Xapiand's check runs once the group leads. strata's loop receives consensus's RoleChanged and drops it (its Sink's
empty handler, group.hh:83); strata forwards it to a host callback on the group, and `ShardGroup`'s callback sees
Leader at term E, waits `caught_up` (so `state.open` holds every recovered command), and if any open command has
`chunked_term(id) < E` while the group still leads at E, asks consensus for the deferred NoOp. That NoOp, at E,
retires exactly those commands, and the group's close checkpoints, as its image changed. Groups with no stale
command, nearly all of them, stay lazy. If consensus offers no such request, Xapiand proposes a Command entry with
no operation instead: any entry at E retires them the same way.

Per-open cost:

- With a closed record (same process): 0 syncs, as today.
- Without one (a new process, or a group created in this one), lone voter, commit == last: the ballot, 1 journal
  sync (today 2: the ballot and the NoOp).
- Otherwise (commit < last, several voters, a stale chunked command): the ballot and the NoOp, as today.

The close of a group that was only read: no checkpoint (a) and no log write; its table record, which (c) stages
for Stop 3's one commit.

## (c) Journal: Stop 3's table records in one commit

Every close commits its own table record (`Host::close_group` → `close_into_table` → `commit`), one sync per group,
and each close waits for it before the catalog posts the next. Under this design the shutdown's closes stage their
records and Stop 3 commits them once. Sweep evictions keep the per-close commit: their closes are posted chores
(catalog.hh:844-860), so a pass bounds no window in which the same key can reopen.

- `Store::close(deferred)`: `close_group`'s checks run as today (nothing staged or in flight, the sequence not
  behind the group's last acknowledged record, host.h:545-553); the record goes to the host's staged list, the
  group's entry stays open in memory and in the table, and the Store releases the group.
- `Host::commit_closes()`: `close_into_table` over the records still staged, then the forgets (host.h:676-694).
  The pool calls it once, at the end of Stop 3, after `finish()`.

The staged window, case by case (the review's F3):

1. A reopen of a group whose record is staged. Its entry is still open, so no `reopen_group` runs (that needs a
   closed entry, host.h:532-534); the new Store's hold withdraws the staged record first, and the group continues as an
   open group. After `finish()` the pool opens nothing, so in Stop 3 this does not arise; the rule keeps the Host
   correct for any caller.
2. `park` of a staged group. `park` skips a group with a staged close record, as it skips `turns.staged` and
   `turns.sealed` groups (host.h:581-593). `commit_closes()` closes it instead.
3. Another transition's commit of the same slot. `commit` writes every resident entry (host.h:726-740); the staged
   group's entry is open, so it is written open, as it is today until its close commits. Nothing filed is erased
   from memory before `commit_closes()`.
4. `commit_closes()` after a reopen. It takes only records still staged; a reopen withdrew its record (case 1), so
   no `forget` reaches a reopened group, no `durable()` waiter fails with `group_closed`, and `opened_` keeps it.
5. An entry filed and erased before the batch commits. Under rule 3 a staged entry stays open and resident, so
   `close_into_table`'s `.at()` finds it; a group deleted or lost in between is withdrawn from the staged list by
   the operation that changes its state.

A failed `commit_closes()` restores each entry open and in doubt, as a failed close does today (host.h:676-694);
the log was not forgotten, so an open replays it.

## (d) Crash points and what an open finds

A clean close writes nothing in the group's log, so its crash points are the table record's. T is the ballot's
term, persisted at the open.

| Crash point | Table | Log | What the open finds |
|---|---|---|---|
| Before the close, group only read | open | the bundle's checkpoint at P_b (or nothing, for a group created and never written), then the ballot batch (T) | recover P_b and hard state T from the log, nothing to replay, commit == last: a lazy election to T+1 (its ballot) |
| During the close's skip decision | open | same | same: nothing was written |
| After the close returned, record staged, before `commit_closes()` | open | not forgotten | same as before the close |
| During the table commit | open or closed (one commit, atomic) | not forgotten until durable | the row above, or the row below |
| After the table record | closed: base == applied, the manifest and hard state T | forgotten, the ballot batch with it | recovery takes the later of the bundle's hard state and T, so T; in the same process the closed record resumes T; in a new process it elects T+1 |
| After a reopen from the table, before the next ballot persists | open | the table's manifest restaged as the first checkpoint record (journal.h:609-610), hard state T | recovery from that log record (journal.h:617-621) takes the later of the bundle's and T, so T, and elects T+1 |
| After a lazy leader's first proposal was persisted, before it committed | open | the ballot and an entry above commit | commit < last: the NoOp is appended at election, the entry commits or is superseded |
| A stale chunked command, group only read | open | its chunks, in state.open at term T | elected at T+1 (or later), RoleChanged's check asks for the NoOp, which retires the files; the close checkpoints |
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

Under the lazy NoOp, t10's shards (created in the process; most never written) hold only their ballot past the
bundle at the stop, and the written ones are committed, so no close checkpoints: the skipped runs measure that
close. Their journal close refused (the ballot batch above the base, (b)), so they wrote no table record; under
(b) each close stages one, and (c) commits them once. Without (c), each close's table record adds the difference
in driver_close between the runs with and without the checkpoint. The ballot is an open's cost, not Stop 3's.

| Run | Today | Lazy NoOp, close over the ballot, (c) (skipped runs) | Without (c) |
|---|---|---|---|
| quiet | 1.5 / 1.7 s | 0.27 / 0.19 s, plus one table commit | about 0.27 / 0.27 s |
| 8 busy loops, run 1 | 36.2 s (overran) | 2.1 s, plus one table commit | about 4.5 s |
| 8 busy loops, run 2 | 10.2 s | 0.70 s, plus one table commit | about 1.1 s |

This is shape, not a number: single runs under uncontrolled load, each flagged invalid by quiet, with the two busy
runs 3.3× apart. It says the close's checkpoint is the cost and the fix removes it, from tens of seconds to about
a second or two under load; A3 gives the number at the head once the parts land.

## Files each repository changes

- consensus (Detent's quest, after consensus-timeoutnow-reservation, pending Detent's owner's yes): the lazy NoOp
  under (b)'s conditions, the `admit_read` clause (2), the deferred NoOp for `ChangeMembership` (3) and on the
  host's request, `close_store`'s close over hard-state-only batches with the closed hard state in the record,
  recovery's merge of the bundle's and the record's hard state, their tests (b), and the doc.
- journal (with that quest): `include/journal/journal.h` (`Store::close` over superseded hard-state batches, and
  `Store::close(deferred)`), the table entry's manifest with the closed hard state (format), `include/journal/
  host.h` (the staged list, `commit_closes()`, (c)'s five rules in reopen, park, commit, delete and lose), and a
  host test of each.
- strata: `include/strata/group/group.hh` (the close's fast path on the predicate before the capture, the debug
  assertion of `!ix_->uncommitted()`, and RoleChanged forwarded from the Sink, group.hh:83, to a host callback on
  the group: the election runs at a Tick after Start, core.h:752-757, so Xapiand reading `driver().state()` after
  the open would race it and need a retry, while the forwarded event arrives once, at the term it names), `docs/mechanisms/group-catalog.md`, a group close test
  (`test/group/`), and its consensus pin (`CMakeLists.txt:37`, now 6e1122cc6) moved to the consensus quest's
  commit. That bump also brings in core.h's changes since 6e1122cc6 up to 901b677: proposal pipelining (c3648b2,
  7e9b561, a91992c, 2245d5d), a follower's Read forwarded to its leader (d2126d0), recover's refusal of a log with
  no accepted boundary (b6a604a), the removal deadline's gate (fcf7f66) and Tick deadline reporting (e42c01c).
- Xapiand: `src/database/pool.cc` (`commit_closes()` at the end of Stop 3), `src/database/shard_group.cc` (the
  RoleChanged check that asks for the deferred NoOp for a stale chunked command), the pins in `CMakeLists.txt`
  (the lead's), the probes turned into A1/A2 tests in `tests/test_pool.cc`: A1 asserts the table state (closed,
  holding the ballot's hard state) besides zero commits and syncs at the close; A2 includes a kill -9 mid-upload,
  reopen, read only, close, with the staging file and upload volume gone; a deferred close, reopen, acknowledged
  write, `commit_closes()`, kill -9, with the write recovered and no `group_closed`; and this note.
