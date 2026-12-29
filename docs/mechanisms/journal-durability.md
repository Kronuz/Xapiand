> Status: in progress (quest journal-replaces-wal). Built: the prepared write, the command codec, the group's
> application, each index's group in its catalog slot, the writes, blobs and RESTORE through it, the commit
> as the checkpoint, and the HTTP levels. The WAL, its fsync threads and the scheduler library are deleted. An index's
> `DELETE` deletes its group with it (`Host::delete_group`, `docs/mechanisms/index-delete.md`).
> Design: `docs/design/cluster-release.md` D2, D3, D4, D12, D16, D17; strata `docs/mechanisms/replication-group.md`.

# Journal durability (how it works)

Every shard is a `strata::group`: a lone voter at `rf = 1`. The group's journal is the shard's only durability
path; a write is durable once its command is in the log, and `commit()` is the group's checkpoint.

```
 request ─▶ prepare (leader, under the turn) ─▶ Command ─▶ split_command ─▶ propose ─▶ log
                                                                                   │ committed, in order
  every voter, on the group's chore:  effects (blobs, chunks) ─▶ strata write ─▶ advance (state)
```

## The prepared write

`engine::Shard::prepare(op, did, key, doc, args)` checks a write against the index as the writes left it,
resolves its id and version, finalises the document and stamps its version; it writes nothing. It returns a
`PreparedWrite`: op, id, key, and the version apply requires (`expected`, 0 for absent). `apply(prepared, doc)`
writes it. The old `add`, `replace`, `replace_by_key`, `erase` and `erase_by_key` are `engine::Shard`'s wrappers
over the two.

Apply builds the strata transaction with `engine::strata::transaction_of` (or `append_write` for a batch)
against the applying index's own field table, so a field an earlier entry declared resolves the same on every
voter, and passes `expected` to strata as the operation's `expected_version`. A write prepared against a state
that changed before it applied is then refused by strata itself (`version_conflict`), the same on every replica.
A delete by id carries no expectation (strata checks versions only by key); prepare checks it.

## The command

`src/database/command.h` (contract `xapiand:command`, `xapiand:chunked-command`). A log entry is its kind and
version byte, then:

| Kind | Fields |
|---|---|
| command | schema version, writes |
| chunk | command id, stream (staging or upload), offset, bytes to the entry's end |
| final | command id, then a command whose staged bytes are ranges of what the chunks wrote |

A write is op, flags, id, key, expected version, the document's `engine::Document::serialize()` bytes (a
metadata write's value), and its blobs: content type and record as prepare compressed it. Integers are LEB128.
A batch (RESTORE, D17) is a command of many writes in one strata transaction.

An entry is at most `COMMAND_ENTRY_BYTES` (1 MiB, consensus's `command_bytes`, D12) with its header.
`split_command` returns the command alone when it fits; otherwise it stages the largest in-place bytes into the
command's staging stream until the final entry fits, and cuts the stream into chunks. A command that does not
fit with every byte staged is refused (`invalid`), never proposed over the limit.

## The application

`src/database/shard_group.h`, `ShardApplication`, the group's application over the catalog slot's index. Its
state (`ShardGroupState`, contract `xapiand:volume-file-set`) is the current volume and its length, the next
volume number, and the open chunked commands by id with their upload volumes. A chunked command's id carries
its proposer's term in its high 32 bits (`chunked_id`). Every function reads the entry's starting state only:

1. **Effects.** An open command of a lower term is retired at the first entry of a higher one (its staging and
   upload volume). A chunk or a final placed in another term than its id names applies nothing: a leader
   change cut its command, and a deposed proposer's queued chunks must not write a retired file again. A chunk
   writes its bytes at its offset into `stage-ID` or its upload's volume (numbered at its first chunk). A
   command or a final entry writes each in-place blob record at the offset `place_blobs` names, rotating a
   volume past `VOLUME_BYTES` (32 GiB, master's volume bound), and a final reads its staged bytes back and
   retires its staging. A final whose blob names its upload seals the upload's volume; one that names none (an
   abort, a final with no writes) retires it, so an abandoned upload frees its space.
2. **Transaction.** Each write's document with its blobs' locators set from the placement, through
   `append_write`; none for a chunk, a final whose chunks were retired, or a non-command entry.
3. **Advance.** The placement's state, the chunk's open command, the final's close.

Files live in the index's directory under the file set's `app.` prefix, written positionally (a retry rewrites
the same bytes) and never unlinked by apply: the group unlinks a retired file once a bundle that omits it
publishes. A write owes that checkpoint anyway (its commit or autocommit); an entry that retires a file no write
names does not, so the application reports it (`ShardApplication::freed`) and the shard owes one:

| Event | Where | Endpoint's `freed_`, `applied_`, `modified` | Autocommit |
|---|---|---|---|
| an abort (a final with no writes: a client that left mid-upload, a failed final, a failed chunked command, A9's ready point) or an open command of an earlier term retires its files | the group's chore, after the entry applied | +1, +1, true | touched |
| a commit's checkpoint publishes (`commit_group`) | the turn's holder | `freed_covered_` rises to `freed_` as read before it; `modified` stays true when `applied_` moved during the checkpoint | |
| the catalog's commit chore commits the engine (`commit_blocking`, a demotion) | a catalog worker, no pin | unlinks nothing: `modified` stays true while `freed_` is past `freed_covered_` | |
| the autocommit fires | the control loop, then the turn | the checkpoint omits the retired file, which the group unlinks | |

## The group of an index

`src/database/shard_group.h`, `ShardGroups` and `ShardGroup`. The process keeps one journal host over
`.xapiand/journal` in the data directory (Xapiand's own namespace, beside its system indexes) (`DatabasePool::set_journal`, called by the manager), its group loop on a
thread of its own (`Xapiand:JL`), and two chore threads the groups apply on (`Xapiand:JC00`, `Xapiand:JC01`); T1's
thread census allows both names. The journal's IO completes inline on the loop's
thread, and its `PosixIO` takes `engine::strata::posix_io_options()`, as the indexes' do: the flush mode is
completion's `FlushMode::plain` by default and `FlushMode::full` under `--full-flush-ordering` (D177). On macOS plain
syncs with `fsync` and orders with the barrier, full with `F_FULLFSYNC` at both; the per-volume barrier warning
names the switch (D10). Each index the catalog opens is a lone voter (D2) whose group borrows the slot's
directory and index (strata's group-catalog, D169):

1. **Open.** `open_payload` builds the entry, which opens the group last: the group recovers from its last
   bundle on the index as the open left it, or creates itself. Its id is the first 8 bytes of the index's
   uuid, and its journal identity the uuid.
2. **Catch-up.** Before the open returns, a linearizable read's barrier waits until the group applied what its
   log committed (a replay included). On the chore it reads the chunked
   commands still open and the id counter's metadata. The ready point then proposes an abort for each open
   command (A9): a reopen that resumed its term with no election would otherwise leave an earlier proposer's
   upload open, its volume never freed.
   The ready point belongs to a leadership term: see "The ready point per term" below.
3. **Writes.** Under the index's turn, `ShardEndpoint::write_document` prepares on the engine, encodes the
   prepared write as a command (`command_write`) and proposes it on the group's loop at the write's `ack` level,
   chunked past the entry limit with an id of the term the loop sees; at `quorum` the answer's verdict is the
   write's result, checked against what prepare predicted (`engine::strata::Shard::landed`). Every apply marks
   the engine (`applied_by_group`, from `ShardApplication::applied` on the chore, before the answer): reads owe a
   refresh and the index a commit, whatever the level. A metadata write is a `set_metadata`
   command. A write that moves the id counter past what the log holds carries it as a `set_metadata` write of
   its own command, so the counter is durable with the document. There is no other log: the WAL is gone, and a
   pool with no journal (a test's, the CLI's) is durable only at its commits.
4. **Blobs.** An index with a group has no data storage: its blobs are records in the group's file set. At
   prepare, `stage_blobs` compresses each new stored blob (zstd, kept only when smaller) into its write's
   `CommandBlob` and leaves the document's locator a placeholder at volume 0 with the record's codec
   (`stored` or `zstd_compressed_stored`) and size; apply places it (`place_stored`), so a locator is a function
   of the log. A blob too big to buffer streams as an upload (`upload_stored`): its chunk entries at `none` into a
   volume of its own, then the document as the upload's final entry, proposed once; a failure before it proposes
   the upload's abort. A read opens the record's volume through the slot's directory (`read_stored`): a document
   names only records its entry wrote before it was visible.
5. **RESTORE.** A RESTORE's prepared objects, plain ones and updates of an id (`update`, `merge`, `patch`, no
   script or schema), stay pending across the body's chunks (`DocIndexer::_pending`, input order). They are written
   by shard, as one write each, at the pending bound (4 MiB of document data per writing child, so each shard's
   share fills its entries), before an update of a pending id or of an id an id-less pending object may take, before
   any other stored read or a schema script's objects, and at the closing commit; the answer follows that commit, so
   every acknowledged write is applied and durable. An update reads its stored document on the loop after the
   earlier writes of its id only. `Shard::apply_slice` on an index with a group (`restore_slice`): in the turn,
   chores of 1 ms each prepare the shard's writes to the end of its sub-run, each an unconditional replace by key
   (`do_replace_term` leaves its `CommandWrite`, proposing nothing), into `RestoreBatcher`'s commands of as many
   writes as fit one entry; the last chore closes the last command and adds the id counter's write to it, so the
   counter is durable with the writes that moved it. Each command is proposed at `quorum` in input order, and
   `restore_results` reads its document writes' docids and versions from the verdict. Each proposal waits for its
   entry's syncs (two turn-log syncs, full flushes of ~25 ms each on macOS in full mode), so a proposal carries an entry's worth of
   writes. A write whose document left its placed shard is missed, as before, and takes the serial path.
6. **Commit.** A request's commit (`COMMIT`, a RESTORE's closing commit, the autocommit) awaits the group's
   checkpoint (`commit_group`): its bundle covers what the writes before it applied, and the group truncates its
   log behind it; the engine's view is then refreshed past anything applied since the capture. The catalog's
   commit hook commits nothing while the group is open: its chore holds the index's lease, which the checkpoint
   takes (D169), so it schedules commit_group through the autocommit and returns. A bound close of an uncommitted
   group is refused for that pass and closes on a later one. At shutdown and in a replace, the group's close
   commits. An index with no open group keeps x-pool D7's plain strata commit.
7. **Close.** Every catalog close runs `close_payload` before the index's close: the group checkpoints until
   its bundle covers what it committed, and the process keeps its closed record, so a reopen resumes its term
   with no election.

## The replica list

`src/database/replica_list.{h,cc}` (docs/design/shard-group-host/start-store.md, L1-L8). Every group this node holds
has one entry in `<journal>.replicas` (`.xapiand/groups.replicas`): its member incarnation, a state and the index
path, in a `kronuz::journal::Journal` of its own on a `PosixIO` with the flush mode above. Batches carry `put` and
`erase` records; a checkpoint carries the whole list, sorted by group. A `pending` entry also carries its marker's
bytes (format 2; the journal's identity names the format, and a list of another is refused at start, naming
`xapiand replicas rebuild`). The marker is the replica's truth once its entry is `live`: the list names every marker
whose found answered, and a marker it does not name is a found's leftover, replaced by the next found or join at its
path.

| Step | Waits | Why |
|---|---|---|
| a found's `put pending` with the marker's bytes, after its directory chain and marker (written, unsynced) and before the engine's `strata` directory | yes | the found's one durability point: a start writes a lost or torn marker again from the entry, with its chain; the found answers once it is durable, and an open that finds `strata` never founds |
| the found's directory syncs, past `strata`: each made directory's parent, then the index's own (the marker's name and `strata`) | yes (plain syncs) | before any commit of the engine's: on macOS full the engine's first `F_FULLFSYNC` flushes them |
| a drop's `put dropping`, before the tombstone | yes | a tombstone never sits behind `live`, which start keeps unread |
| `put live` once the group is stored, on the pool's executor after the marker's file sync (on macOS full off the list's device, the index's flush too); `erase` after the marker and the empty directories | no | the marker is durable before `live`, which start keeps unread; a lost one leaves `pending` or `dropping`, which the start checks against the marker |

Concurrent waited puts share a batch: the one that writes takes every record queued meanwhile. A start
(`set_groups`, `start_replicas`) reads the list once: a `live` entry is stored in the transport (`Groups::keep`)
unread; an entry in flight is checked against its marker (L4). The registration reads the list's live paths (L7),
and a frame for a closed group finds its path in it off the loop (`DatabasePool::wake`, L5). A checkpoint is due
once the changes past the last one reach 4,096 or 1/64 of the list (L6); it runs on the pool's executor, freezes
the changes and encodes them with no lock held, then takes the writer's role, merges the changes made meanwhile into
the encoded bytes (one pass over the slots, their paths appended), and publishes covering the journal's whole
sequence, as the journal requires. The next checkpoint's full encode drops the paths a merge left unreferenced.
The journal is single-owner (`journal.h`): a read of the checkpoint updates the journal's session as a batch does, so
every call into the journal or the checkpoint's reader holds the list's one owner lock (`journal_mtx_`, taken before the
list's own lock, never while holding it). A lookup that misses the changes waits for at most one batch's barrier, or one
checkpoint's publish, verification and swap; a waited put's batch waits for a read in flight, an unwaited put or an
erase for none.
The found's power cuts (C1): before the put returns, any part of the chain and the marker (its bytes too) may survive
with no entry. Start reads only the list, so it sees none of it; the retried found, or the next found or
join at the path, reads the marker, finds no entry naming that path for its group (an undecodable marker: one pass over
the list) and no `strata` directory, and writes its own over it. An unlisted marker beside a `strata` directory is a
replica the list never named (a data directory from before the list, which `xapiand replicas rebuild` lists) and
refuses `path`. The `strata` directory exists only past the put, so an open never creates an
index under an unlisted marker. Past the put, a cut may lose the chain or the marker, or tear the marker, until the
marker's file sync before `live`: start writes it again from the `pending` entry (the chain made and synced, the
marker through a temporary file, synced and renamed) and lists it `live`. A listed `live` marker that does not decode
fails closed, as a tombstone does.
A damaged list (an acknowledged record or the checkpoint that does not decode) stops the start naming it; a torn
last batch is cut by the journal's recovery. A new list is made in `<dir>.tmp` and renamed into place, so a crash
during its creation leaves none or a whole one.

D5's replica side (docs/design/shard-group-host/join-leave.md) uses the same order. `join_replica` (G, m) puts
`pending` after the chain and the joiner's marker (place_replica, the found's steps), and stores the group closed (`Groups::keep`), so the
leader's first frame wakes it and its open creates the row; a retry finds its own marker and answers `ok`. When the
node holds G as another member m0, the join goes on only when the membership the caller read attests m0 gone
(`member_gone`: `next_incarnation > m0` and no (m0, this node)), after m0's leave; else it refuses `member`.
`leave_replica` (G, m) is keyed by the member: a stale m answers done with nothing changed. An installed replica
leaves as a drop without the root's record (`drop_local`); one joined and never installed has no index to open, so
its steps run directly (`drop_files`: `put dropping`, tombstone, the files) and the group is no longer stored
(`Groups::unkeep`). `check_member` leaves on the same evidence from a scan or a `members` answer, and keeps
otherwise.

A data directory with no list (made before it) or a damaged one is listed again offline by `xapiand replicas
rebuild -D DIR` (`rebuild_replica_list`, Q8 (b)): one walk of the data directory, skipping the journal's own
directories and each replica's `strata`, reads every marker (a live one is listed `live`, a tombstone `dropping`),
writes the fresh list in `<dir>.rebuild`, checkpoints it, moves the old list to `<dir>.old`, renames the fresh one
into place, syncs the parent and removes `<dir>.old`. It takes the old list's owner lock first, so it refuses while a
node holds the list (exit 75) and no node starts during the swap. A start that finds `<dir>.old` and no list stops
naming the cut rebuild, never starting on an empty list; running the rebuild again makes it whole. A damaged marker,
or a second path naming a group already listed, is left out and printed.

## Who writes the index

The shard's turn (`ShardEndpoint::turn`) orders the host's users of the index among themselves: strata lets a thread
read the index outside a view (`find_key`, the buffers, the field table) only while no other thread writes it (x-pool
D5), and lets one thread at a time hold its write lease. A replica's apply is no turn's: a replica that does not lead
applies its leader's entries whenever they commit. So while the group is open, each host use of the index outside a
view has one owner for every moment it can be called: the engine's chores, which any replica runs, go through
`GroupChores` (`ShardEndpoint::index_chores`) to the group's chore, the thread that applies, installs and
checkpoints it, between its items, and the turn's holder awaits them; a write's own uses (its prepare and its
written reads) run only at a replica that leads past its ready point, whose turn is the index's one writer once it
caught up, so its holder runs them and they never wait behind the chore's applies and syncs (an `ack=none` write
answers at its placement, D4). The chore's thread outlives the group: `cluster::Groups` goes after the pool.

| Path | Thread | Held off by |
|---|---|---|
| a command's apply, an install, a checkpoint (its capture, `sync_and_commit`, `on_checkpoint`), the open's catch-up, the close's checkpoint | the group's chore | the chore: one item at a time, no lease held across a suspension |
| the engine's chores (a read's refresh, a reclaim, a commit, a check, a transaction), `settle_merges` | the group's chore, awaited in the turn | the chore, between its items; the turn among the host's users |
| prepare and the written reads (`written_key`, `written_count`, a RESTORE slice's prepares) | the turn's holder | the turn and the ready point (`ensure_ready`): only at a leader past its ready point, whose applies are its own proposals, each awaited in the turn (`quorum`) or by the turn's next holder (`none`, `caught_up`); a replica that does not lead raises `NotLeader` before it reads |
| the check-in at a turn's end; the catalog's commit, demotion and wake | the turn's holder; a catalog worker | strata's `chore_scope`: it takes the lease only when free, and an apply waits for it |
| a merge | a work pool worker | nothing: it holds no lease (`off_owner_scope`); a refresh or a check-in publishes it |
| the index's close, after the group's close | an index chore (`IndexChores`) | no pin: the group's chores were handed back at its close |
| a read through a view | any | nothing: views are published (D5) |

The group's chore is a device lane, as the work pool's workers are: strata syncs there, and an install's
`abandon_merges` waits there for the merges in flight (`WorkGroup::wait`), so `cluster::Groups` lets its chore threads
block (`engine::BlockingAllowed` for their life). A checkpoint runs only for a pinned task in the turn: none starts in
the background, so the catalog never closes or demotes an index under one, and the close waits for nothing of its own.

## The log's bound

A shard's retained log holds at most `LOG_BYTES` (16 MiB) and `LOG_ENTRIES` (65,536) between checkpoints
(`src/database/shard_group.h`, consensus's `log_bytes` and `log_entries`). The bound is what replay re-applies
after a crash and what the group keeps in memory per open index; with millions of indexes per host, it is the
per-index cost, so it is not raised to fit a write. It bounds no single write: an entry is at most 1 MiB and a
larger command is chunked (D12); an upload streams through as many checkpoints as it needs (up to its 4 GiB
limit); a buffered body is at most 16 MiB, as before. 16 MiB is Lucene's default in-memory buffer
(`IndexWriterConfig.DEFAULT_RAM_BUFFER_SIZE_MB`), past which it flushes a segment instead of refusing a write;
Tantivy's per-thread budget is at least 15 MB and flushes the same way; Xapian flushes every 10,000 documents.
None refuses a write at its buffer, and neither does the group:

1. **Pressure.** Each placement counts its bytes and entries on the loop (`ShardGroup::placed_bytes`,
   `placed_entries`); the log's measure is what was placed less what a published checkpoint cut
   (`log_bytes()`, `log_entries()`). A proposer in the turn whose placement leaves the log past half of either
   bound (`ShardGroup::pressed`) checkpoints before it answers, still in its turn, so the index's writes never
   meet a full log. A checkpoint raises the cut to what was placed before it began, never lowers it, so
   checkpoints that overlap never subtract twice.
2. **A full log.** A proposal that consensus still refuses as `LogFull` (an upload's chunks, which hold no turn
   and do not checkpoint at half, or applies behind) waits on a checkpoint that cuts the log, run in the turn and
   taking it when it holds only a pin (`ShardGroup::checkpoint_in_turn`), and proposes again. Concurrent writers
   may refill what a cut freed, so a refused writer waits on as many checkpoints as it meets, never on a count of
   attempts or a timeout. Each consensus step retires about a command's worth of the cut log (one entry of about
   1 MiB), so a proposal may meet a full log again right after a cut; it proposes again after each checkpoint
   until it fits. It ends placed, or with the checkpoint's own error. Why the wait ends:
   - **Every waiting entry fits an empty log.** Consensus refuses an entry over `command_bytes` (1 MiB) as
     `TooLarge` before it checks the log's room, and its open refuses a bound under `rpc_bytes` (2 MiB), which is
     at least `command_bytes` (consensus `core.h`, `handle(Propose)` and the core's constructor). So only an entry
     that fits once the log is cut meets `LogFull`; larger commands are chunked (D12).
   - **Each wait frees the log.** A checkpoint cuts all the group applied before it began, and each consensus step
     it drives retires at least one cut entry, so the log empties unless other writers refill it, and then each
     refusal is their placement: the shard makes progress, though no writer is promised the next room.
   - **A close wakes it.** A group closing refuses every proposal from its start, and a checkpoint racing the close
     answers `closed`: the waiter ends with 503 (`not_available`), at its next proposal or its checkpoint
     (`test_a_full_log_waiter_fails_when_its_group_closes`), whether the catalog closes the index or replaces a
     fenced one. A pinned writer waiting for the turn has the turn's own deadline (`turn_timeout`, 503).

   A refusal that passes with time (busy, not the leader, not ready) answers 503 naming consensus's reason; an
   entry too large or a duplicate request is a proposer's bug and answers 500. `ShardGroups::log_bytes` sets the
   bound groups open with, so a test shrinks it (`test_concurrent_uploads_into_one_shard_all_stream`: three uploads of
   five times a 4 MiB bound at once into one shard, none refused).
3. **RESTORE.** An object the server left unwritten (any 5xx in its result) makes the RESTORE's own answer that
   status; its items say which objects. A client's object refused for itself (a 4xx) leaves the answer 200, as
   before.

## Refusals at open

An index refuses to open, with one error line naming its cause and the same text as the request's answer, when:

1. **Its journal lost its group.** The journal holds no group for the index (moved, deleted, or lost), and the
   index holds state: strata applied a log position, or the file set has `app.` files. A new group would
   restart the log and the file set over that state: the file set's recovery deletes the committed blob volumes,
   and new records land where old locators point. The open checks before the group is built
   (`refuse_without_journal`) and touches nothing. Recovery: put back the journal's directory this index last
   stopped with, never an older copy (below), or delete the index and RESTORE it from a dump. An index directory copied to another node is this case: its acknowledged
   writes and its group membership live in the source node's journal, so the target refuses it rather than adopt
   a directory that may have lost writes. An index moves between nodes by replication (raise
   `number_of_replicas`, or drain the source node, so a replica on the target catches up, then remove the source)
   or by DUMP/RESTORE.
2. **A volume is damaged.** strata opens the group damaged (a file shorter than its bundle names, a sealed file
   failing its CRC32C) and arms its repair, which at `rf = 1` has no peer to repair from. The open closes the group
   on its loop, which skips the checkpoints, and refuses (`refuse_opened_group`), so the whole index refuses at
   `rf = 1`; master served all but that volume's blobs. Recovery: restore the volume from a copy of the index
   taken at a clean stop and remove the damage marker (`rd` in the index's `strata` directory), or delete the
   index and RESTORE it from a dump.
3. **The index is older than its journal.** The index's directory was put back from an earlier copy while the
   journal kept running: the journal's bundle is past strata's durable head (P_b > P_H), and the log before the
   bundle is cut, so nothing can replay the gap. strata fences its own open before the file set's recovery, and
   the open refuses with strata's reason (`P_b > P_H`); the index's files are untouched, though a lone voter's
   refused open may add a term and a NoOp to the journal (journal binding's gate removes that). Recovery: put back the index as of the journal's
   last stop, or delete the index and RESTORE it from a dump.

Only the journal the index last stopped with may be put back with it. A journal older than the index (an earlier
copy, or a copy of a running data root that took the journal before the indexes) still holds the group, so the
first check passes, and recovery cuts the index's blob volumes to the older bundle's lengths: acknowledged writes
are lost and blobs read other bytes. A power cut in plain flush mode on macOS can leave the same pair: the drive
keeps strata's last commit and drops the journal's last turns. This is a known hazard until strata's journal
binding lands (strata docs/design/journal-binding.md): the index records the (position, term) of the entry it
applied last, and the open refuses, before consensus starts, a log that does not hold it. The first release
waits for it (PLAN D182).

The journal's directory holds the journal's files only. The pool refuses an index path at or inside it
(`errc::invalid`, a 400) before anything is created, with or without a create: first by name, then, on a path
whose `strata` directory does not open, by identity. Its deepest existing ancestor is made physical
(`canonical`) and it and each parent are compared with the journal's directory by device and inode, read once
at `set_journal`; so another spelling on a case-folding volume (APFS: `.Xapiand/journal/x`) or a symlink to the
journal is refused too, and a reopen of an existing index pays no added syscall. A directory found there at
start (left by a build that let an index be made there) is moved to `<journal>.strays` with a warning naming
both paths, so the host's scan never takes it for its own; its bytes are kept and its old path answers 400. A
move the volume refuses (EXDEV: the journal on another volume) ends the start naming the directory to move out.

## Levels

The HTTP levels (D4) are flags of a request's use of an index (`src/database/flags.h`), parsed in
`src/server/search_views.cc` (`write_levels`, `query_field_maker`):

| Level | Flag | Mechanism |
|---|---|---|
| `ack=quorum` (default) | none | `write_document` awaits the proposer's apply of its placement and answers the verdict. |
| `ack=none` | `DB_ACK_NONE` | Answered at `ProposalPlaced` (`202`): the result is the key, with no docid or version. The endpoint marks itself `unapplied_`, and the turn's next holder (`take_turn`) awaits `caught_up` first, so a prepare, a placement read or a commit sees the write. A RESTORE proposes its batches at `none` too, and its results carry no version. |
| `refresh=true` | `DB_REFRESH` | `finish_write` refreshes the engine (`fresh`) before the answer. |
| `refresh=wait_for` | `DB_REFRESH_WAIT_FOR` | `finish_write` awaits the write's apply (`caught_up`, at `ack=none`): a read refreshes a dirty shard first (Q-F27 (a)), so every read on the leader's replica sees an applied write. |
| `read=linearizable`, `?volatile` | `DB_LINEARIZABLE` | `Shard::engine_for_read` awaits `caught_up` (the group's `read_applied` barrier) before its refresh. |
| `?commit` | `DB_REFRESH` | `ack=quorum&refresh=true`; any other level beside it answers 400. |

`read=prefix` reads what has applied, refreshing first when the shard is dirty. A metadata write (a schema's, a
setting's) is always at `quorum`. A RESTORE's refresh levels ask nothing more of its closing commit, which refreshes.

### A read's refresh

The engine's `Core` counts what reads owe in a `Freshness` (`src/engine/strata/freshness.h`): the visible applies,
and the applies the published view holds. `dirty()` is the second below the first. A read
(`ShardEndpoint::fresh`) checks it with no turn: clean, it reads the published view; dirty, it takes the turn and
refreshes. A refresh lowers nothing before its view is published, so a read that finds the shard clean reads a
view holding every apply counted before its check, its own write's among them.

| Event | Where | Applies | Published | `dirty()` after |
|---|---|---|---|---|
| a visible apply (`applied_by_group`; a transaction that changed what reads see) | the group's chore; the turn's holder | +1, once the index holds it | | true |
| a refresh begins (`Core::refresh`, `Core::commit`, `reclaim`, an owed flush in `apply_t`, `checkpointed`) | the turn's holder; the group's chore under the turn; the merge chore | read once: its `target` | | unchanged |
| its `index->refresh()` publishes | same | | raised to `target`, never lowered | true only when an apply landed after `target` was read |
| its `index->refresh()` throws | same | | unchanged | unchanged: the applies stay owed |
| the index opens, or closes after its commit | the catalog, the close | | raised to the applies | false |

Overlapping refreshes (the merge chore's `reclaim` beside the turn) each raise the published count to their own
`target`, and the larger stands. A commit's `pending` mark stays a flag, cleared before its work, so an apply
landing meanwhile marks it again, and set again on a failure.

## Proof

- `tests/test_group_prepare.cc`: a voter applying the leader's prepared writes from their bytes holds the same
  ids, versions, data and field table; a stale expectation is refused at apply on both; prepare writes nothing.
- `tests/test_group_command.cc`: round trips, every entry within the limit at limits around a command's size,
  refusals over the limit, and corrupt bytes at every prefix refused.
- `tests/test_pool.cc` (`test_an_index_is_a_lone_voter_group`): the open opens the index's group, the shutdown
  leaves it closed in the journal's table, and a second process recovers it under the same id.
  `test_an_acknowledged_write_survives_a_kill`: a write acknowledged with no commit and no close is read
  back after `kill -9` by the next process. `test_stored_blobs_survive_a_kill`: stored blobs, compressed and
  not, and an upload's blob read back byte-equal after `kill -9` with no commit and no close.
  `test_a_restore_slice_is_batch_commands`: 200 RESTORE writes take a handful of log entries, and each write's
  docid and version are its batch verdict's. `tests/test_loop_yield.cc` (`test_a_restores_writes_share_their_log_entries`):
  400 updates, 400 plain objects and 400 plain objects of numeric ids (~1.2 MB) of a RESTORE take at most 8
  entries each (2 measured; a command per body chunk was 18, one per update 400), and the numeric ids' counter
  takes no entry of its own; `test_an_update_sees_the_earlier_objects_of_its_stream`: an update of a pending id,
  and of the id a pending id-less object takes, sees that write. `test_a_commit_is_the_groups_checkpoint`,
  `test_the_id_counter_is_in_the_log` (issued ids survive `kill -9` with no commit) and
  `test_a_reopen_aborts_an_upload_left_open` (A9's ready point). `test_a_cold_pin_reads_what_the_log_replays`,
  `test_a_fenced_index_is_replaced_and_replays_its_log` and `test_the_id_counter_persists_replays_and_advances`:
  a write whose checkpoint failed on a faulted disk is read back from the journal by the next open.
- `tests/test_node.cc`: `test_ack_quorum_answers_once_applied` (a PUT waits while its apply is held),
  `test_ack_none_answers_at_placement_and_linearizable_reads_wait_for_it` (`202` while the apply is held, a
  `prefix` get misses it, a `linearizable` get waits and sees it), `test_refresh_levels_and_commit` (the shard
  is clean after `refresh=true` and `?commit`, `wait_for` at `none` waits for the apply, unknown levels answer
  400), `test_a_restore_at_ack_none_reports_no_versions`. `tests/test_pool.cc`
  (`test_a_lone_voter_reads_its_writes`): a get and a search right after each write see it.
- `tests/test_pool.cc`: `test_a_refresh_in_flight_leaves_the_shard_dirty` (a read's refresh, above),
  `test_an_aborted_upload_frees_its_volume_at_the_next_writes_checkpoint` (an abort owes a checkpoint, and its
  volume goes at the next write's checkpoint: strata unlinks a retired file past a journal flush, and an idle
  checkpoint publishes no bundle), `test_an_idle_shards_retired_volume_goes_at_its_reopen` (an idle shard's
  volume goes at the group's reopen, whose recovery unlinks what the bundle omits), `test_the_catalogs_commit_keeps_a_freed_volume_owed` (the catalog's engine commit
  keeps the mark), `test_concurrent_uploads_into_one_shard_all_stream` (a writer refused for a full
  log waits on a checkpoint, above), `test_a_full_log_waiter_fails_when_its_group_closes` (a close wakes it with 503), `test_a_log_past_its_bound_checkpoints_instead_of_refusing` (1.5 times the bound at each
  level, a RESTORE slice and a 2.5-times upload with no commit, all read back),
  `test_an_index_inside_the_journal_is_refused` (paths inside the journal answer `invalid` and create nothing; a
  stray directory is moved aside), `test_an_index_without_its_journal_refuses_and_keeps_its_volumes` and
  `test_a_damaged_volume_refuses_its_index` (both refusals, twice each, naming their cause, the volume's bytes
  untouched). `tests/test_loop_yield.cc` (`test_a_stale_marking_failure_ends_its_slice`): a RESTORE with one
  object left unwritten answers 503.
- `tests/test_shard_group.cc` (`test_the_journal_io_takes_the_io_options`): a file the host's IO opens syncs plain
  by default and full under `--full-flush-ordering`, the options carry the barrier warning, and the IO admits a
  group-writable directory, which PosixIO's defaults refuse.
- `tests/test_shard_group.cc`: offsets from the state and idempotent effects, rotation in log order, a chunked
  command applied at its final entry, an upload into its own volume, a higher term retiring open commands,
  entries outside their id's term applying nothing, an abort retiring its upload's volume, the state's bytes, and
  `place_stored`'s two flushes: each leaves the locators viewing the bytes it built, never the ones it replaced.

## The ready point per term

The ready point (catch-up, A9's aborts, the id counter raised to the log's) is what makes a replica fit to
propose; it holds for one leadership term. An endpoint keeps `ready_term_`, the term of this replica's leadership
its ready point ran in (0: none). A follower's applies do not raise the in-memory id counter, so a replica that
led, lost the lead and won it back must run the ready point again before it issues an id.

| Event | ready at T (this replica led at T) | owed (opened as a follower, or `ready_term_` = 0) |
|---|---|---|
| The open, this replica leading at term T | ready point runs; ready at T | - |
| The open, this replica's lead coming or moving during the ready point's read (a lone voter's election finishing under it) | the read runs again in the term it leads now (at most 3 reads); ready at that term | owed when it still moves |
| The open, another replica leading or none | - | owed; reads serve what it applied |
| A write, this replica leading at T | proposes | - |
| A write, this replica leading at T' != T | the ready point runs again, under the turn, before the write's id or proposal; ready at T' | the ready point runs; ready at T' |
| A write, this replica not leading | refused not_leader naming the leader it knows (a relay's redirect, else 503 with Retry-After); state kept | as left |
| The lead moves away and back (T -> T'' > T) | nothing until the next write, which runs it (row 4) | as left |

One ready point at a time: it runs under the index's turn, which every write holds, so two writes in a new term
run it once. Each run logs a notice naming the index and the term it leads in. Test `cluster_process_ready_term`:
the leader's host is stopped (SIGSTOP) and resumed after the next leader wrote, until a node leads again with its
process running throughout; every write answers 2xx (a reused id answers 409) and the ids stay unique and
increasing. Its mutant `ready-point-once` (harness/cluster/replica_list_mutants.sh) skips the rerun once a term ran.
`test_pool`'s `test_the_id_counter_is_in_the_log` reopens a lone voter after `kill -9` and reads its id counter
before any write: under load the voter's election finishes during the open's read, which the read once counted as
a moved lead, leaving the counter at 0. Its mutant `ready-read-once` reads once again; `harness/cluster/loaded.sh`
runs the case in four lanes at once, where the mutant fails most runs.
