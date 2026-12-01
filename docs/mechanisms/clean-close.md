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

Probes (tests/test_pool.cc `test_probe_clean_close`, `test_probe_many_clean_closes`) put the index files on
faultfs, count its syncs and mutations across `pool.finish(); pool.join()`, and compare the journal byte for
byte. Release (RelWithDebInfo) numbers are from a local run at Xapiand:1ac727c34. Job 261201-072553-927204
reruns them at that commit, and job 261201-073018-11acac runs them under ASan+UBSan. Their numbers go here
once the jobs end.

| One clean close, release | index syncs | journal writes | wall |
|---|---|---|---|
| Reopened in a new pool, read or not touched (election NoOp) | 4 | bundle (2 artifacts) + checkpoint record + table record | 12.5 ms per shard at 8 partitions, about 100 ms serial per partition |
| Created, never written | 2 | same | (mixed run) |
| Written and committed, closed in the same pool | 0 | table record | 1.9 ms per shard, about 15 ms serial per partition |

t10 today (arm64-flakes, ASan, 8 busy loops): Stop 3 took 24.2 s, and in the overrun run it reached join's
35 s bound. That is about 350 shards over 8 partitions, roughly 44 serial closes each, most of them created
and never written.

Expected:

- After (a)+(b) alone, a clean close costs the table record plus the rebase record, about the committed
  case's 1.9 ms per shard plus one journal record. Unwritten shards fall from 2-4 index syncs and a bundle
  to 0, but the per-close journal sync remains. In release that is roughly 1.4-1.9x less per close for
  t10's mix, and the same ratio of the 24.2 s stop under ASan and load is about 13-17 s. That is within
  35 s, but the 66 s overrun's load could still come near the bound. **(c) is part of the fix for t10, not
  only a follow-on.**
- After (a)+(b)+(c), a clean close makes no sync of its own: Stop 3 is the closes' chore hops plus one
  table commit for all of them. In release that is 64 shards in well under the committed case's 122 ms,
  and at t10's scale a few seconds under ASan and load. A3 measures it at named commits before and after.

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
