# Clean close (design)

Status: design for review (quest clean-close, lead ruling msg-1). Nothing here is implemented yet.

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

The fix has three parts, one per repository: strata skips the checkpoint (a), consensus rebases over a
NoOp-only tail (b), and the journal cites the existing image and batches the stop's table records (c).

## (a) The predicate: nothing above P_b changes what a recovery rebuilds

A recovery rebuilds a replica from four things: the bundle at P_b (the application state and the file
set's lengths), strata's durable head P_H ≥ P_b, the committed log entries above P_b (replayed: file effects
run again, and strata skips anything at or below P_H), and consensus's durable hard state. The close may
skip its checkpoint only when replaying the tail above P_b rebuilds exactly what the replica holds now. In
strata's group the predicate is:

```
clean  ⇔  applied_ == commit index            (nothing committed and still unapplied)
       ∧  no proposal placed and in flight    (no ack=none write placed and not yet committed)
       ∧  last_effective_ ≤ published_        (no effective entry above the bundle)
       ∧  !ix_->uncommitted()                 (strata holds no applied transaction short of a commit)
```

`last_effective_` is the index of the last applied entry that is effective. An entry is effective when it
is a Command or a Configuration entry, when its file effects ran (`effects` wrote, retired or unlinked
anything in the file set), or when `advance` changed the application state. In practice only a NoOp with no
effects is ineffective. strata records `last_effective_` at apply time, where it already holds the entry's
kind and the `effects` and `advance` outcome. It costs a compare per entry and no encode.

The predicate is complete because every kind of state a close could lose falls under one of its terms:

| State that must survive | Where it lives before the close | Term that makes it dirty |
|---|---|---|
| Document added, replaced or deleted | Command entry; strata transaction | last_effective_, uncommitted |
| Schema, settings or metadata (`set_metadata`, the id counter `ID_HIGH_METADATA`) | Command entry | last_effective_ |
| Write accepted with ack=none, placed and not applied | entry above applied_, or a proposal in flight | applied_ == commit; in-flight proposals |
| Chunked upload or staging file; a blob volume freed (`app.freed`) | file effects, state.open | last_effective_ (effects or advance) |
| Open chunked commands retired by a new term's first entry (a NoOp) | that NoOp's effects and advance | last_effective_: this NoOp is effective |
| Membership change | Configuration entry | last_effective_ |
| Term or vote | consensus hard state | already durable at election (not the close's) |
| A finished merge's unsynced output | strata segments | not state: its inputs are committed; skipping it loses merge work, not data |

Xapiand's own predicate (`modified`, `applied_ != committed_`, `freed_ != freed_covered_`) stays as it is:
it decides the catalog's commit chore, not the group's close. `engine_->dirty()` means "needs a refresh"
and plays no part.

The A2 mutants each drop one term (or treat one entry kind as ineffective). With a kill -9 after the close,
each mutant loses the state in its row.

## (b) Consensus: a rebase over a NoOp-only tail (no closed_state change)

A clean close writes a *rebase*: a checkpoint over the same application image, its base moved to the last
NoOp of the tail. After it, base == applied holds, so today's `closed_state()`, `close_store`'s close into
the journal table, and `Host::park` work unchanged.

- Gate: the host's predicate (a), `last_effective_ ≤ P_b`, and every tail entry a NoOp. A Configuration
  entry in the tail forces a real checkpoint.
- What a rebase writes. The consensus bundle binds the base index and term, the storage sequence and the
  image's identity (consensus checkpoint.h:83-113), so a rebase is a new small bundle plus its seal, one
  sync. It is not "no artifact". The image itself is cited, not rewritten. The journal accepts as
  dependencies only artifacts freshly prepared by this owner (journal.h:428-432), so citing the existing
  image needs a journal change: a dependency carried over from the current frontier.
- strata takes `applied = base` when the bundle's base is past the image's P_b over a NoOp-only gap. This
  holds both in recovery and in install activation: a follower that installs a rebase activates at
  applied_ = B while holding P_b's image (Detent, msg-476).
- A reopen with the closed record resumes the term with no election. Per consensus's `reopen()`, the term
  record goes out with the first storage batch, which a read-only use never makes. A reopen-close cycle in
  the process therefore writes nothing in the log, and its close is clean with no rebase (the tail is
  empty).
- Per-open cost under this rule:
  - With a closed record (same process): 0 syncs.
  - Without one (new process, or the first open after creation): an election, which is a hard-state
    persist plus a NoOp persist, 2 journal syncs, as today.
  - The close after an election writes the rebase (bundle and seal, 1 sync) plus the table record. Today
    it writes 4 index syncs, a bundle of the image, a record, and the table record.

Open questions (Detent's, open):

1. Log matching after a rebase with several voters. The base keeps the NoOp's term, so the next append's
   check is against (base, term). Confirm a follower behind the rebased base installs rather than appends.
2. Truncation or compaction against a base that moved with no new image. Confirm that retention, the
   log's forget, and any compaction keyed to the image's position accept a base past it.

## (c) Journal: the stop's table records in one commit

Every close commits its own table record (`Host::close_group` → `close_into_table` → `commit`), one sync
per group, and each close waits for it before the catalog posts the next. The change:

- `Store::close(deferred)`: the record is staged in the table and the group is released. The log does not
  forget the group's records until the table commit that carries the record is durable.
- `Host::commit_closes()`: one table commit of every staged close record, then the forgets. The pool calls
  it once at the end of Stop 3, and the catalog's sweep calls it once per pass for its evictions.
- `close_into_table` already takes a vector, so the commit is the existing one over more groups.

## (d) Crash points and what an open finds

| Crash point | Table | Log | What the open finds |
|---|---|---|---|
| Before the close | open | bundle at P_b, NoOp tail | recover P_b, replay the NoOps (they apply nothing), elect: one more NoOp |
| After the skip decision, before the rebase bundle is sealed | open | same (an unsealed artifact is not cited) | same as above; the unsealed artifact is swept |
| After the rebase is sealed and published, before the table record | open | rebase record (base = last NoOp, image at P_b cited) | recover the image with applied = base, nothing to replay, elect |
| During the table commit | open or closed (one commit, atomic) | not forgotten until durable | the row above, or the row below |
| After the table record | closed, base = last NoOp | forgotten | reopen from the table record; in the same process, with the closed record, no election |
| With (c): after the close returned, before `commit_closes()` | open (record staged, not durable) | not forgotten | as "after the rebase is sealed" |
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

### t10 at its own scale (pending)

Jobs 261201-074811-e85666 (quiet, checkpoint on), 261201-074814-c701ec (quiet, checkpoint skipped),
261201-074817-029df5 (8 busy loops, checkpoint on) and 261201-074819-ea4a66 (8 busy loops, checkpoint
skipped) run t10_lua_asan twice each under a strict hold, at Xapiand:95db7a20d. They use arm64-flakes'
harness and the in-flight PUT, plus a timing probe that is never landed (.scratch/clean-close/*.patch). The
probe sums each shutdown close's wall time by step:

- the catalog's commit chore, the payload close and the index close;
- in the group close: the checkpoint loop, capture, encode, sync and commit, the bundle's publish, the
  unlink, the driver's close (the table record), the pin release and the leave;
- the lease reposts;
- the first-to-last close span, against Stop 3's own times in the node log.

Queueing is the span × partitions minus the summed close time. Results go here as a table once the jobs end.

### Expected after the fix

Only after the t10 table above: whether the rebase and the batching are still the fix depends on how much
of Stop 3 the syncs explain.

## Files each repository changes

- strata: `include/strata/group/group.hh` (record `last_effective_` at apply, check the predicate in
  `close()`, call the rebase, take `applied = base` over a NoOp-only gap in recovery and in install
  activation), `docs/mechanisms/group-catalog.md`, and a group close test (`test/group/`).
- consensus (Detent's): the rebase only. A checkpoint over the current image with its base moved to a
  NoOp-only tail's end (`include/consensus/driver.h`, `include/consensus/checkpoint.h` for the bundle it
  writes), and its doc. No `closed_state()` change.
- journal: `include/journal/journal.h` (a checkpoint whose dependency is the current frontier's image, and
  `Store::close(deferred)`), `include/journal/host.h` (staged close records, `commit_closes()`, forget once
  durable), and a host test.
- Xapiand: `src/database/pool.cc` (`commit_closes()` at the end of Stop 3 and after a sweep pass), the
  pins in `CMakeLists.txt` (the lead's), the probes turned into A1/A2 tests in `tests/test_pool.cc`, and
  this note.
