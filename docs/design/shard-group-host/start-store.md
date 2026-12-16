# The replica list: what a start reads instead of a walk (D6's start store, R76, R77)

> Status: ACCEPTED (D192, 2026-12-07); L1-L8 BUILT (`src/database/replica_list.{h,cc}`, the pool's wiring; how it
> works: docs/mechanisms/journal-durability.md, "The replica list"). Q6 (a), Q7 waits for the owner, Q8 (b): the
> offline rebuild is BUILT (`xapiand replicas rebuild`, `rebuild_replica_list`). The list's directory is `<journal>.replicas` (`.xapiand/groups.replicas`),
> named as the dropped directory is, so every journal has its own. Before the build: It gives D6 of
> [shard-group-host.md](../shard-group-host.md) its start store, which S3, S5 and T10 of
> [reconcile.md](reconcile.md) need (Q4), and the wake's group-to-path lookup (R77). Lines cite
> Xapiand:7a963cd2b, journal:cf2bebb (the pin), strata:a16bd14. Measured numbers are jobs, named in
> "Cost".

## Summary

A node keeps one durable list of its replicas, `.xapiand/groups.replicas`: for each group it holds, the
member incarnation, a state and the index path. Start reads it with one sequential read and knows
every replica without listing a directory. It stores each in the transport (`Groups::keep`,
`groups.h:138`), hands the reconcile its replicas (`reconcile.h`'s `Replica`), and a frame for a
closed group finds its path in it to wake (R77).

The marker stays the replica's truth (D3). The list is an index over the markers that never
misses one whose found answered: a found's entry is durable after its marker and before it
answers, and goes after its marker is removed. Start reads a marker only for the entries a crash can have left behind their marker
(`pending`, `dropping`), never for a `live` one, so start costs one read of the list plus the
replicas in flight, not one file per index.

What start does today (`pool.cc:1428-1458`, `register_indexes`): a walk of the whole data
directory (`indexes_under`, `pool.cc:610-629`) that stats every directory and lists every index's
own, at every start. The list replaces it, and D8's start (one marker read per index, which the
walk would need on top) never begins.

## Decisions

**L1. A journal, its owned backend, in its own directory.** The list is a `kronuz::journal::Journal`
(journal's README: batches durable on return, checkpoint generations, a torn tail cut at recovery,
fail-closed on corruption) on a `PosixIO` over `.xapiand/groups.replicas` with
`engine::strata::posix_io_options()` (`io_options.h`, D177's flush). Batches carry the changes;
a checkpoint carries the whole list.
*Not chosen:*
1. The walk: what start pays today, measured below.
2. A file per replica in a directory (the drop note's shape, R84): start lists the directory and
   opens each file, the walk's per-index marker read without the walk's stats (measured as
   `walk_markers`); every found pays a create, a rename and two syncs more.
3. The host's group table: it holds no application data (D3), and a replica is marked before it
   has a row (crash table, "marker, no row").
4. A group of the host's shared turn log (`Journal(Host&, group)`, `journal.h:105`): its barrier
   is shared, but the list would open with the host, which a refused copy must never open (R73,
   A11), and its appends would run on a host loop while a found runs on a catalog chore.
5. A hand-written log: journal already does what it would need (torn tails, fences, admission,
   checkpoints), and is the dependency every group's log already is.

**L2. Two records and a checkpoint, little endian.** A batch holds records:
`put` = `'P'`, group (8), member incarnation (8), state (1), path length (2), path, and for a
`pending` entry its marker: length (2), bytes (52 + 8 per founding voter, C1);
`erase` = `'E'`, group (8). The checkpoint: entry count (8), then 24 bytes per entry sorted by
group (group, member, path offset (4), path length (2), state, a zero), then the paths, a
`pending` entry's followed by its marker as in the record. The journal's identity carries `XRPL`
and the format byte, 2; start refuses another format before decoding its bytes, naming
`xapiand replicas rebuild` (format 1, without the marker, is refused so). A path is at most 65,535 bytes, past both systems' `PATH_MAX` (1,024 on macOS, 4,096 on
Linux), so the length never binds before the filesystem does. Formats stay open until the release.

**L3. States and the durable order.** An entry is `pending` (its marker may not exist yet),
`live` (its marker was found live after its row), or `dropping` (its tombstone may exist).

- A found or a join makes the directory chain and writes the marker, unsynced, then appends
  `put pending` carrying the marker's bytes and waits for it: the one durability point (C1). A cut
  past it may lose the chain or the marker, or tear it: start writes them again from the entry
  (L4). It then makes the engine's `strata` directory and syncs each made directory's parent and
  the index's own (the marker's name and `strata`), plain syncs that precede any commit of the
  engine's (on macOS full its first `F_FULLFSYNC` flushes them). The marker's file is synced on the
  pool's executor before `put live` (on macOS full off the list's device, the index's flush too), so
  a `live` entry's marker is durable. A marker no entry names, with no `strata` directory, is a found that never answered, a
  leftover the next found or join at its path replaces; `strata` exists only once the entry is
  listed, so an unlisted marker beside one is not a leftover and refuses `path`.
- A drop or a leave appends `put dropping` and waits for it before the tombstone. A tombstone
  therefore never sits behind a `live` entry, which start would keep without reading its marker.
- `put live` (after the host row and the store) and `erase` (after the marker and the empty
  directories go) wait for nothing: they are written with the next durable batch, at the next
  checkpoint or at stop. A crash that loses one leaves a `pending` or `dropping` entry, which start
  checks against its marker (L4), so neither needs a barrier of its own.
- Concurrent founds and drops coalesce: one batch carries every record queued while the last was
  in flight (64 measured below).

**L4. Start: one read, then the entries in flight.** At `set_groups` (`pool.cc:854`), before
`finish_drops`, on the start thread (B17: file IO never on a loop):

| Entry | The marker at its path | Start does |
|---|---|---|
| `live` (G, m) | not read | keeps (G, m) stored; a `Replica{G, m, live}` for the reconcile |
| `pending` (G, m) | live, naming (G, m) | as `live`, and appends `put live`; no row: `create` (the crash table's "marker, no row") |
| `pending` (G, m) | absent, or not decodable | writes it again from the entry (the chain made and synced, the marker durably), then as `live` (C1) |
| `pending` or `dropping` (G, m) | names another group | `erase`: G's replica finished before the path was reused (D3 never adopts) |
| `dropping` (G, m) | a tombstone naming G | finishes the steps (today's `finish_noted`, `pool.cc:1200`); a `Replica{G, m, tombstone}` for the reconcile |
| `dropping` (G, m) | live, naming (G, m) | appends `put live`: the drop stopped before its tombstone, the index is whole (R84's live row) |
| `dropping` (G, m) | absent | `erase`: the tombstone went after the scan (reconcile.md's note table) |

Start's cost is the list's read plus one marker read per entry in flight: a start after a clean
stop reads no marker.

**L5. The wake reads the list's checkpoint (R77).** `Groups::on_wake(group)` (`groups.h:148`)
posts to the pool, which finds the path in the batches past the checkpoint (kept in memory) or
by a binary search of the checkpoint's sorted slots through its `ArtifactReader::read_at`
(`artifact.h:504`), then pins the index as a frame's open. The list costs no memory per replica
in the checkpoint: N1's 64 B per stored group stays the transport's (T12). *Not chosen:* the
paths in memory, about 12 B plus the path per replica, past N1's budget; the root record's path,
which ties a shard group's wake to the root's availability.

**L6. A checkpoint when the tail passes 4,096 changes or 1/64 of the list.** On a WorkPool
worker, one at a time: the entries are encoded from the list as of a sequence, published at it,
and the batches past it stay. The tail in memory is bounded by the same rule. The rule's numbers
are the measured cost of a checkpoint against its tail (Cost).

**L7. `register_indexes` reads the list.** The indexes on this node are the list's live paths;
its walk (`indexes_under`) is deleted, and with it every directory walk at start (no-walk's
spirit, Q7).

**L8. The drop note becomes the list's `dropping` entry (R84).** The note was how start found a
tombstone without a walk; the `dropping` entry is the same fact, durable before the tombstone, in
the one list. `<journal>.deleted` keeps only the moved files and the delete intents
(`pool.cc:1224-1268`); the note's write (a file, a rename, two syncs) leaves each drop.

## Lifecycle: an entry

| From | Event | The node, durable steps first | To |
|---|---|---|---|
| absent | found or join call (D5) | directory chain, marker (unsynced); `put pending` with the marker (waited); `strata`; the directories' syncs; `create`; store | pending |
| pending | the row exists and the group is stored | on the pool's executor: the marker's file sync, then `put live` (unwaited) | live |
| pending (a found's, the marker a founder's) | a voter's frame (L5's wake) or a request's open, neither creating | the open makes the empty index (its live founder marker says it was placed, `placed_here`), stores the group; then the row above | pending |
| pending (a join's) | a frame, a read or a write | nothing: the joiner's index is its leader's install (join-leave.md) | pending |
| dropping | a voter's frame | nothing: a dropping replica is not woken | dropping |
| pending, start | the marker live (G, m) | `put live`; `create` if no row | live |
| pending, start | no marker, or a torn one | the marker and its chain written again from the entry; `put live` | live |
| pending, start | another group's marker | `erase` | absent |
| live | close, reopen, wake, install, a checkpoint | nothing: the list does not change while a replica lives | live |
| live | a drop or leave starts (D7, D5, D8's leave rows) | `put dropping` (waited); tombstone; the steps | dropping |
| dropping | the scan names G nowhere; marker and empty directories removed | `erase` (unwaited) | absent |
| dropping, start | the tombstone | finishes the steps; the reconcile decides its removal | dropping |
| dropping, start | the marker live (no tombstone yet) | `put live` | live |
| dropping, start | no marker, or another group's | `erase` | absent |
| any | node retire (M6) | the list's directory goes with the data (`erase_retired`) | absent |
| any | rejoin as m' after m (D5) | m's leave runs to `erase`, then the join's `put pending` (G, m') | pending |

One entry per group: a node holds at most one replica of a group (D5's rejoin leaves first), and
a path's reuse by another group is two entries, the old one `dropping` until its marker goes.

## Crash points

| Crash after | Start finds | Start does |
|---|---|---|
| the root's record (D5: it precedes the found) | no entry, no files; the root holds the record | nothing: nothing on disk creates or erases a record (D8), and start founds nothing from one (D5); the index is listed, a read answers 404, and the create's retry founds it |
| the chain or the marker, before `put pending` returns | part of the chain, the marker or its bytes; no entry | nothing (it reads the list); the retried found, or the next found or join at the path, replaces the unlisted marker |
| `put pending`, before the directories' syncs or the marker's file sync | `pending`; any part of the chain and the marker, torn or whole | writes the marker and chain again from the entry when lost or torn; `put live`; the open makes `strata` again (the found's resume) and `create`s |
| `put pending` | `pending`, the marker, no `strata` | `put live`; the open makes `strata` again (the found's resume) and `create`s |
| `strata` | `pending`, the marker, no row | `put live`; `create` (D3's crash row) |
| `create` | `pending`, the marker, a row | `put live`; `recover` |
| store, before `put live` | `pending`, the marker, a row | as the row before |
| `put dropping` | `dropping`, a live marker | `put live`: nothing was decided |
| tombstone | `dropping`, a tombstone | finishes the steps (`finish_noted`) |
| the steps, the ack | `dropping`, a tombstone | the reconcile removes it when the scan names G nowhere |
| marker removed, before `erase` | `dropping`, no marker | `erase` |
| a torn batch | the acknowledged prefix (journal's recovery cuts the tail) | each entry as above: a lost `put pending` leaves an unlisted marker, the first row |
| a checkpoint's publish | the old checkpoint and its batches, or the new one (journal's single commit point) | the same list either way |

A damaged list (a corrupt acknowledged record or checkpoint) fails closed: the node stops at
start naming the file, as journal does for any log; its remedy is Q8.

## Cost

One thread, the bench `harness/cluster/start_store_bench.{cc,sh}` (Xapiand:7aab648f6), journal:cf2bebb,
on host `kronuz`: the Intel i9-9980HK MacBook (APFS, 16 threads, 32 GB). Every job is at
Xapiand:7aab648f6 and ran under a `strict` hold in the slot `xapiand-cluster` (quiet: "strict
drains: no core split here", so each ran alone); the tree's setup ran under `light`. The paths are
`tenantNNNNNN/indexNNNN` (22 bytes, two levels). *Before* is the start as built at
Xapiand:7a963cd2b: `indexes_under` copied from `pool.cc:610-629`, plus one marker read (51 B) per
index, what D8's start needs on top. *After* is the list of L1 to L6.

| Job | What | Hold |
|---|---|---|
| 261207-014545-c5424b | built the bench; made the walk's tree of 200,000 indexes (setup 55.7 s) | light, 30 min |
| 261207-014553-39a794 | walk, 200,000 indexes, 3 runs (the before) | strict, 10 min |
| 261207-014557-e9b65b | list, 1,000,000 replicas, 2 runs (the after) | strict, 10 min |
| 261207-014600-45d185 | list, 4,000,000 replicas, 2 runs (the after) | strict, 10 min |

The tree's removal (261207-014610-2fcc42) never ran (the slot moved first: "the command did not run"), and
the lead requeued it as 261207-035445-b9c3ed. That job reads `skipped` at the time of writing
("a job it runs after did not succeed"), so the tree `~/.scratch/xapiand/start-store-tree-200000`
still stands; `start_store_bench.sh clean 200000` removes it.

**Before: the walk (measured at 200,000 indexes; 1M and 4M are projected).** The tree was made
46 minutes before the walk, other jobs ran between, and no cache was dropped: the first run
equals the later two, so the cost is not a cold-cache effect the repeats hid.

| Per index | run 0 | run 1 | run 2 | median |
|---|---|---|---|---|
| `indexes_under` (the walk's stats and listings) | 102.8 us | 96.0 us | 107.0 us | 102.8 us |
| One marker read | 283.5 us | 283.4 us | 273.1 us | 283.4 us |
| Start, at 200,000 indexes | 77.2 s | 75.9 s | 76.0 s | 76.0 s (380 us/index) |

The walk's peak RSS is 29,224 KiB (150 B/index, the found paths). The walk's cost is linear in
the indexes, so the start at 1,000,000 is projected at 380 s (6.3 min) and at 4,000,000 at
1,520 s (25 min). The projection holds the 200,000-index rate, so it does not charge a larger
tree's deeper directory cache pressure: a lower bound.

**After: the list (measured at 1,000,000 and 4,000,000 replicas; 200,000 is projected).** The
checkpoint holds every replica; the tail is what L6 allows before the next checkpoint,
max(4,096, N/64) changes: 15,625 at 1M, 62,500 at 4M. The start is `recover` of the checkpoint
and the tail, with no marker read and no directory listed.

| | 1,000,000 | 4,000,000 |
|---|---|---|
| Checkpoint bytes per index | 46 | 46 |
| Start (recover), run 0 / run 1 | 0.0404 s / 0.0414 s | 0.1708 s / 0.1691 s |
| Start per replica (checkpoint plus tail) | 0.040 / 0.041 us | 0.042 / 0.042 us |
| Wake lookup p50 / p99, run 0 | 26.9 us / 37.1 us | 29.0 us / 68.0 us |
| Wake lookup p50 / p99, run 1 | 28.4 us / 38.3 us | 30.2 us / 61.9 us |
| Tail memory per replica | 2.08 B (about 135 B per tail change) | 2.08 B |
| RSS growth over the two recovers | 4,176 KiB | 14,340 KiB |
| A checkpoint on a worker: encode + publish | 0.220 + 0.041 s | 0.928 + 0.202 s |

The wake lookups are 20,000 random groups of the checkpoint and the tail per run, each found at
its path. The start scales with the replicas (0.040 us each at 1M, 0.042 us at 4M), so at
200,000 it is projected at about 8 ms.

**Start time, before and after.**

| Replicas | Walk (before) | List (after) | Shorter by |
|---|---|---|---|
| 200,000 | 76.0 s, measured | about 8 ms, projected | about 9,500 times |
| 1,000,000 | about 380 s, projected | 0.041 s, measured | about 9,300 times |
| 4,000,000 | about 1,520 s, projected | 0.170 s, measured | about 8,900 times |

A start's two sides are never measured at one size: the walk's tree took 55.7 s of setup at
200,000 (2.5 ms per index) to make, so 1M would not fit a setup job. Each ratio therefore sets a
measured figure against a projected one, and carries the linear projection's error.

**What a found pays, per index (flush mode `plain` / `full`).** The list adds one durable append
before the marker, which the marker's own write (a file, a rename, two syncs) does not replace.
The same two runs, at 1M and 4M:

| | `plain` | `full` |
|---|---|---|
| Append of one `put`, p50 / p99 | 0.626 / 0.841 ms (1M); 0.623 / 0.950 ms (4M) | 63.1 / 79.0 ms (1M); 65.2 / 99.1 ms (4M) |
| Marker write, p50 / p99 | 0.374 / 0.528 ms (1M); 0.368 / 0.557 ms (4M) | 41.9 / 57.8 ms (1M); 42.3 / 63.3 ms (4M) |
| Per `put` in a batch of 64, p50 / p99 | 9.0 / 10.4 us (1M); 9.2 / 13.8 us (4M) | 1.00 / 1.02 ms (1M); 1.01 / 1.03 ms (4M) |

A found alone at `full` pays the append (63 ms) on top of the marker (42 ms); founds that coalesce
into a batch of 64 pay 1.0 ms each. The `plain` rows had 2,000 rounds and the `full` rows 160.
These do not depend on the list's size: both jobs agree.

## Tests

Each runs the pool's real steps with step hooks (N3), under faultlab's faultfs where it says so.

| Test | Proves | Mutant it kills |
|---|---|---|
| L-T1: a crash at every list step of a found, a join, a drop and a leave, under faultfs dropping unsynced entries | each crash row; a drop's marker is listed after the start, a found's after its retry, and a write committed before the cut survives it | the found's `put` unwaited, its chain unsynced, `live` before the marker's file sync (C1); tombstone before `put dropping`; `erase` before the marker's removal |
| C1's lost marker (`test_a_start_writes_a_lost_marker_again_from_its_entry`): a found's batch, then its marker lost with its chain, or torn | the marker exists and `strata` does not when the entry's batch is written; start writes the marker again from the entry and lists it `live`; a found after it is a retry | `strata` before the entry; start erasing the entry |
| A kill at each create step (`test_a_kill_at_each_create_step_is_resumed_by_its_retry`, test_node; through HTTP, a plain index and a sharded one at its second shard): the record, the marker, `put pending`, `strata`, the row | the crash rows above: the root records every index on disk, a plain index is on disk from `strata` on, no document is written; the create's retry answers, the document reads back, both shards exist, and the records equal the disk | the retry over a listed marker not making `strata` (`create-resume-no-strata`) |
| The leftover (`test_a_marker_no_entry_names_is_replaced`) | an unlisted marker with no `strata` is replaced, beside `strata` refuses `path` | an unlisted marker kept, or replaced beside `strata` |
| Format 2 (`test_a_pending_entry_carries_its_marker_and_format_1_is_refused`) | a batch's bytes are the fixture's; a checkpoint keeps the marker; format 1 is refused naming the rebuild | a `pending` record without its marker; another format decoded |
| L-T2: 1,000,000 replicas, a clean stop, a start (T12 extended) | every replica stored, none opened, no marker read, no directory listed | start reads every marker; `register_indexes` walks |
| L-T3: a torn last batch and a corrupt checkpoint | the prefix; the start stops naming the list | a torn tail read as corruption; corruption skipped |
| L-T4: a checkpoint while founds and drops run | the list after a start equals the markers on disk | a checkpoint that drops the tail past its sequence |
| T8 (rf 3, both followers closed) | the next write commits: each follower wakes through L5 | the wake hook not installed (R77) |
| T10, S3, S5 (reconcile.md) | the start's replicas come from the list | the list's `live` entries left out of the scan |

## Files

| File | Change |
|---|---|
| `src/database/replica_list.{h,cc}` (new, Q6) | the list: `put`, `erase`, `recover`, `lookup(group)`, the checkpoint |
| `src/database/pool.{h,cc}` | the list at `set_groups`; L3's steps in `found`, `drop_files`, `finish_moved`; L4; L5's wake; L7 (`indexes_under` deleted); L8 (the note's write and read deleted) |
| `src/database/shard_group.{h,cc}` | the entry's states beside `GroupMarker` |
| `src/cluster/reconcile.{h,cc}` | `Replica` gains the path; S3, S5 from the start's list |
| `src/manager.cc` | the list's directory beside `.xapiand/groups` |
| `tests/test_replica_list.cc` (new, Q6), `tests/test_shard_group.cc`, `tests/test_index_delete.cc` | L-T1 to L-T4, T12's extension, the note's tests moved to the list |
| `docs/mechanisms/journal-durability.md` | the list's order and crash points |
| `harness/async_allowlist.tsv` | the list's file IO rows (worker and start thread) |

## Questions for the lead

- **Q6. The file set.** The list is its own mechanism: `src/database/replica_list.{h,cc}` and
  `tests/test_replica_list.cc` join the quest's set. Option (b): the list inside
  `shard_group.{h,cc}`, beside the marker, which grows a file that already holds the group's
  options, marker and file helpers. Recommendation: (a), new files.
- **Q7. The no-walk check (a gate change: the owner's yes).** Today it greps
  `expand(Endpoint::cwd` only, so the start's walk (`indexes_under`) passes it. Option (a): the
  check also fails on `indexes_under` and on a `directory_iterator` over the data root in
  `src/database`; (b) unchanged, L7 deletes the walk without a check. Recommendation: (a), asked of
  the owner with L7's build.
- **Q8. A damaged list.** Options: (a) start stops naming the list; the remedy is the node's data
  removed and a rejoin as new (M9); (b) start stops; an offline `xapiand replicas rebuild` lists the
  markers by one walk, writes a fresh list and exits, run by the operator; (c) start walks by
  itself when the list is damaged. Recommendation: (b): a walk only when asked, never at a start,
  and no replica lost to a damaged index of them.
