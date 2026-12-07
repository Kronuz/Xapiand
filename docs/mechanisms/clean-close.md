# Clean close (design)

Status: design for review, fix round 2 (quest clean-close; lead's rulings msg-1 to msg-5). Consensus's and the
journal's parts are landed (consensus:b2c59c5, journal:dbd0dc4); strata's and Xapiand's are not implemented.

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
into one commit (c). Consensus's and the journal's parts are Detent's and landed (consensus:b2c59c5,
journal:dbd0dc4); (b) names the two things they leave: the deferred close's mode does not reach the Store, and a
group created and never written is still released.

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

## (b) Consensus and the journal: the lazy NoOp and the close over the ballot

Before the change a group opened without a closed record (each first open in a process, and each group created in
it) elected itself in two journal batches, the ballot and the NoOp, both after the bundle's checkpoint record, and
`close_store` closed into the table only when no batch followed the checkpoint, so a group that was only read was
released and never parked (consensus driver_close_test.cc:676-725 at 901b677). Both parts are now landed:

- consensus:b2c59c5 (quest detent:consensus-lazy-noop-close; consensus `docs/mechanisms/lazy-noop.md`). A lone
  voter leads with its ballot alone when `defers_noop` holds (core.h:776): `lone_voter()`, durable commit == last,
  and `retained.batch_entries >= 2`, so the NoOp rides in the first write's batch. Reads are admitted at the commit
  index while deferred (`reads_at_commit`, core.h:1173-1176); `ChangeMembership` appends the NoOp and answers
  NotReady until it commits (core.h:1020); `Driver::append_noop` (driver.h:429-437) appends it on the host's
  request and rejects `Current` once the term has its entry (core.h:1184); a closed record naming a leader with no
  entry of its term is refused at reopen unless `defers_noop` holds (core.h:346). Every other election appends
  the NoOp as before: several voters, the D4/TimeoutNow target whose commit lags its log, commit < last after a
  crash, one entry per batch. `close_store` (worker.h:777-789) closes into the table over batches that hold only hard state
  (`closes_over_ballot`, worker.h:792-795: `closed_state()`, the log at its base, no log record after the
  checkpoint), passing the durable hard state as RFTHARD1 (36 bytes); recovery merges it after the bundle
  (`Recovery::supersede`, worker.h:217-218): the higher term, at equal terms the record's vote.
- journal:dbd0dc4 (consensus's journal pin; the quest detent:journal-clean-close, journal
  `docs/mechanisms/clean-close.md`). `Store::close(closed, mode)` (journal.h:374) closes over the batches `closed`
  supersedes, the manifest carries it (`Frontier::closed`, KRNZJMC1/2), and every recovery path returns it, the
  record a table reopen restages in the log included; `Close::deferred` (host.h:95) stages the record and
  `Host::commit_closes()` (host.h:326) commits every staged one at once, under (c)'s staged-window rules.

The ballot still persists before the voter leads, one sync per open without a closed record. A deferred ballot was
considered and is unsound at close (Detent's lead, msg-490, relayed as msg-5): `closed_state()` records
`durable_`, T-1 while the ballot waits, and a reopen resumes as leader of that term, which in the D4 case it never
won; a reused term also defeats the response tokens, which restart at 0 per Core (core.h:686-688 at 901b677). So
the close supersedes the ballot instead of the open deferring it.

### What the landed form leaves to this design

1. The deferred close does not reach the Store. consensus's `close_store` calls `store_.close(closed)` with the
   default `Close::now` (worker.h:786), and neither `Driver::close(id)` (driver.h:489) nor strata's `group::close()`
   takes a mode. (c) needs it carried: `Driver::close(id, Close mode)` keeps the mode on the Worker until
   `close_store` passes it, and strata's `group::close(mode)` and `close_blocking(mode)` pass it to the Driver. A
   host-wide "stage every close" switch in the journal would avoid the plumbing but give the journal two ways to
   ask for a staged close; rejected.
2. A group created in this process and never written is released, not closed (consensus driver_close_test.cc:
   1387-1400, `lazy_created_close`): its initialization record (the founding configuration) follows its bare v1
   checkpoint, so `closes_over_ballot` fails on `log_sequence_`. The close itself writes nothing, so Stop 3 stays
   cheap; but the group never parks, the host keeps its entry, retention forwards its records, and each new-process
   open adds one ballot batch, until its first write's checkpoint: the class of the review's F1, for t10's shape
   (most shards created and never written). Options:
   1. consensus closes over the initialization record too when it is the options' own (no founding override:
      `encode_initialization(configuration_, founding()) == encode_initialization(configuration_)`, worker.h:807-813):
      recovery already rebuilds that record from the options for a bare checkpoint (worker.h:222-226); the bootstrap
      branch then accepts a closed record (sequence > 0) and merges `frontier.closed` into `initial_state()`. No
      cost at create or close. A founding override keeps the release.
   2. Create founds the group with journal's `Store::found` (journal:59f8c95; consensus's `create_from_capture`
      uses it, consensus:fd4dd95), so its first record is a publication: strata publishes an empty bundle at
      create, a per-create cost (today's created-shard close, 2 index syncs and a bundle), paid once per group.
   3. Accept the release: A1 states the per-restart ballot record and the resident entry.

   Recommended: 1 (Detent's to confirm), in the same consensus change as item 1. Tests: a created group, only
   read, closes into the table and the next park takes it; a new process recovers its configuration from the
   options and the hard state from the record and elects T+1; mutants: the bootstrap branch ignores
   `frontier.closed` (re-elects T), and a founding override closes (loses its membership).

Tests on Xapiand's side are in the files list; the consensus and journal ones are in their landed docs.

### Chunked-command staging files

A chunked command's id carries the term its leader saw when the command began (`next_chunked_id` seeds the id
range from `driver().state(id).term`, shard_group.cc:957-966; `propose`, shard.cc:597-602). Its chunks apply only
in that term (`in_its_term`, shard_group.cc:75-81). The first entry of a higher term retires every open chunked
command of a lower one: `effects` retires its staging file and upload volume (shard_group.cc:247-255) and
`advance` drops it from `state.open` (:451). Today the election NoOp is that entry.

Stale is therefore "the term the group now leads at is above the command's term": the same comparison
`chunked_term(id) < e.term` that the retiring entry makes, with e.term the elected term. It is not decidable at
the open. After a kill -9 mid-upload at term T, the recovered hard term is T, equal to the command's, and the
election to T+1 runs at a Tick after Start (core.h:761-767 at b2c59c5); a check at the open would find nothing stale (the review's
F2). A live command is one whose term is the leader's: a reopen from a closed record in the same process resumes
the closed term (`reopen`, core.h:340-348, and `Start`, core.h:763), so an upload in progress keeps its term and its
chunks still apply.

Xapiand's check runs once the group leads. strata's loop receives consensus's RoleChanged and drops it (its Sink's
empty handler, group.hh:83); strata forwards it to a host callback on the group, and `ShardGroup`'s callback sees
Leader at term E, waits `caught_up` (so `state.open` holds every recovered command), and if any open command has
`chunked_term(id) < E` while the group still leads at E, calls `Driver::append_noop` (driver.h:431 at b2c59c5)
on the group's loop, reaching the Driver as `next_chunked_id` does (`group.owner().driver()`). That NoOp, at E,
retires exactly those commands, and the group's close checkpoints, as its image changed. A `Current` rejection
means a write already placed the term's NoOp, which retires them the same way. Groups with no stale command,
nearly all of them, stay lazy.

Per-open cost:

- With a closed record (same process): 0 syncs, as today.
- Without one (a new process, or a group created in this one), lone voter, commit == last, two entries per
  batch: the ballot, 1 journal sync (2 before consensus:b2c59c5: the ballot and the NoOp).
- Otherwise (commit < last, several voters, one entry per batch, a stale chunked command): the ballot and the
  NoOp.

The close of a group that was only read: no checkpoint (a) and no log write; its table record, which (c) stages
for Stop 3's one commit. A group created in this process and never written writes nothing and is released, until
(b)'s item 2 closes it into the table too.

## (c) Journal: Stop 3's table records in one commit

Before journal:dbd0dc4 every close committed its own table record (`Host::close_group` → `close_into_table` →
`commit`), one sync per group, and each close waited for it before the catalog posted the next. The shutdown's
closes now stage their records and Stop 3 commits them once. Sweep evictions keep the per-close commit: their
closes are posted chores (catalog.hh:844-860), so a pass bounds no window in which the same key can reopen.

The journal's part is landed (journal `docs/mechanisms/clean-close.md`, Staged closes):
`Store::close(closed, Close::deferred)` runs the close's checks and stages the record on the host (host.h:316),
the entry still open in memory and in the table; `Host::commit_closes()` (host.h:326) closes every record still
staged with one table commit, then forgets their logs. The staged window's five cases (the review's F3) are its
rules, each with a host test: a reopen's hold withdraws the staged record (host.h:241); `park` skips a staged group
(host.h:382); another commit of the slot writes the entry open; `commit_closes()` takes only records still staged,
resident, open and not in doubt; a delete, a loss or a close made now withdraws it (host.h:167, 317, 355). A failed
`commit_closes()` leaves each taken entry open and in doubt, its log not forgotten, so an open replays it.

What this design adds above the journal:

- The mode reaches the Store through consensus's and strata's close ((b), item 1).
- `ShardEndpoint::close_group` closes deferred while the pool is finishing (after `finish()` the catalog opens
  nothing), and with `Close::now` otherwise.
- `ShardGroups` owns the Host and its one loop (shard_group.h:232); `ShardGroups::commit_closes()` runs the Host's
  on that loop, as the journal requires of a thread that owns it. The pool calls it once at the end of Stop 3,
  after the catalog's shutdown closes return and before `~ShardGroups` stops the loop.

## (d) Crash points and what an open finds

A clean close writes nothing in the group's log, so its crash points are the table record's. T is the ballot's
term, persisted at the open.

| Crash point | Table | Log | What the open finds |
|---|---|---|---|
| Before the close, group only read | open | the bundle's checkpoint at P_b, then the ballot batch (T) | recover P_b and hard state T from the log, nothing to replay, commit == last: a lazy election to T+1 (its ballot) |
| During the close's skip decision | open | same | same: nothing was written |
| After the close returned, record staged, before `commit_closes()` | open | not forgotten | same as before the close |
| During the table commit | open or closed (one commit, atomic) | not forgotten until durable | the row above, or the row below |
| After the table record | closed: base == applied, the manifest and hard state T | forgotten, the ballot batch with it | recovery takes the later of the bundle's hard state and T, so T; in the same process the closed record resumes T; in a new process it elects T+1 |
| After a reopen from the table, before the next ballot persists | open | the table's manifest restaged as the first checkpoint record (journal.h:609-610), hard state T | recovery from that log record (journal.h:617-621) takes the later of the bundle's and T, so T, and elects T+1 |
| After a lazy leader's first proposal was persisted, before it committed | open | the ballot and an entry above commit | commit < last: the NoOp is appended at election, the entry commits or is superseded |
| A stale chunked command, group only read | open | its chunks, in state.open at term T | elected at T+1 (or later), RoleChanged's check calls `append_noop`, which retires the files; the close checkpoints |
| A group created in this process and never written, after its close | open: released today; closed with hard state T under (b) item 2, option 1 | the bare v1 checkpoint, the initialization record and the ballot (T); forgotten under option 1 | the configuration from the options (worker.h:222-226), hard state T from the log or the record, a lazy election to T+1 |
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
bundle at the stop (the never-written ones, their initialization record and ballot), and the written ones are
committed, so no close checkpoints: the skipped runs measure that close. Their journal close refused, so they
wrote no table record. That is consensus:b2c59c5's outcome for a created, never-written group (released, (b) item
2); with item 2's option 1 each close stages a table record and (c) commits them once. Without (c), each close's
table record adds the difference in driver_close between the runs with and without the checkpoint. The ballot is
an open's cost, not Stop 3's.

| Run | Today | Lazy NoOp, (b) item 2 option 1, (c) (skipped runs) | Without (c) |
|---|---|---|---|
| quiet | 1.5 / 1.7 s | 0.27 / 0.19 s, plus one table commit | about 0.27 / 0.27 s |
| 8 busy loops, run 1 | 36.2 s (overran) | 2.1 s, plus one table commit | about 4.5 s |
| 8 busy loops, run 2 | 10.2 s | 0.70 s, plus one table commit | about 1.1 s |

This is shape, not a number: single runs under uncontrolled load, each flagged invalid by quiet, with the two busy
runs 3.3× apart. It says the close's checkpoint is the cost and the fix removes it, from tens of seconds to about
a second or two under load; A3 gives the number at the head once the parts land.

## Files each repository changes

- consensus. Landed at consensus:b2c59c5 (quest detent:consensus-lazy-noop-close): the lazy NoOp,
  `Driver::append_noop`, the close over the ballot and `Recovery::supersede`. Still to change, for (b)'s items 1
  and 2: `include/consensus/driver.h` (`Driver::close(id, Close mode)`), `include/consensus/worker.h` (the mode
  kept until `close_store` passes it; `closes_over_ballot` over the options' own initialization record, and the
  bootstrap branch's merge of `frontier.closed`), `test/driver_close_test.cc` (a deferred close leaves the table
  open with `staged_close(g)` until `commit_closes()`; `lazy_created_close` closes and the next park takes it; a new
  process elects T+1), `test/driver_mutants.py` (the bootstrap branch ignores `frontier.closed`; a founding
  override closes), `docs/DRIVER.md`, `docs/mechanisms/lazy-noop.md` and `CHANGELOG.md`.
- journal. Landed at journal:dbd0dc4, consensus's pin (quest detent:journal-clean-close): `Store::close(closed,
  mode)`, the manifest's closed hard state, `Close::deferred`, `Host::commit_closes()` and the staged window's
  rules, with host tests. Nothing more expected: `Journal::close` (journal.h:374) already accepts a closed hard
  state over a bare v1 checkpoint, which item 2's option 1 relies on; Detent confirms it with that test.
- strata: `include/strata/group/group.hh` (the close's fast path on the predicate before the capture, the debug
  assertion of `!ix_->uncommitted()`; `close(Close mode)` and `close_blocking(mode)` passed to the Driver; and
  RoleChanged forwarded from the Sink, group.hh:83, to a host callback on the group: the election runs at a Tick
  after Start, so Xapiand reading `driver().state()` after the open would race it and need a retry, while the
  forwarded event arrives once, at the term it names), `docs/mechanisms/group-catalog.md`, a group close test
  (`test/group/`), and its pins in `CMakeLists.txt` (consensus at :37, now deb12f7, and journal at :33, now
  9c7e31cd) moved to the consensus commit of items 1-2 and its journal pin. The consensus bump also brings in, since
  deb12f7: `Driver::create_from_capture` over journal's `Store::found` (fd4dd95), a quorum-1 win reserved for a
  received TimeoutNow (3a2904c), the boot tie-break checks (ecc1e8f, 67c118e), Bulk on its own loops (7731ae4,
  d8bc4e6), `Driver::leave` (5106335, 83dd3ec, 901b677), proposal pipelining (c3648b2, 7e9b561, a91992c, 2245d5d)
  and the join identity files synced in the journal's flush mode (83c8985).
- Xapiand: `src/database/shard.cc` (`ShardEndpoint::close_group` closes deferred while the pool finishes),
  `src/database/shard_group.cc` and `shard_group.h` (`ShardGroups::commit_closes()` on the loop; the RoleChanged
  callback that calls `append_noop` for a stale chunked command), `src/database/pool.cc` (`commit_closes()` at the
  end of Stop 3), the pins in `CMakeLists.txt` (the lead's: journal at :762 and strata at :763), the probes turned
  into A1/A2 tests in `tests/test_pool.cc`: A1 asserts the table state (closed, holding the ballot's hard state,
  for a shard written once and for one created and never written) besides zero commits and syncs at the close; A2
  includes a kill -9 mid-upload, reopen, read only, close, with the staging file and upload volume gone; a deferred
  close, reopen, acknowledged write, `commit_closes()`, kill -9, with the write recovered and no `group_closed`;
  and this note. `src/database/shard.*`, `pool.*`, `shard_group.*` and `tests/test_pool.cc` are in `cluster`'s
  file set until it lands (the quest's Decisions).
