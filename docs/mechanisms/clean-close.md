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

The fix has three parts, one per repository: strata skips the checkpoint (a), consensus closes over a
NoOp-only tail (b), and the journal batches the stop's table records (c).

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

## (b) Consensus: a closed state over a NoOp-only tail

`Core::closed_state()` (consensus core.h:308) requires `base_index_ == applied_`. A clean close would leave
the NoOp tail above the base, so it would get no closed record, and the next open in the process would
elect again. The rule change:

- `closed_state()` also answers when every entry in (base_index_, applied_] is a NoOp, the other conditions
  hold, and the host says the tail is ineffective (strata's predicate; consensus can't see effects).
- To close the journal group, consensus *rebases* over the tail. It writes a checkpoint record that names
  the current image unchanged (no new artifact, no capture) with its base moved to the last NoOp. The
  journal's `Store::close` requires a checkpoint covering every batch, and this record covers it. The
  image's P_b stays below the new base. On recovery, strata takes `applied = base` when the snapshot
  metadata says the image covers a NoOp-only gap (`through > P_b`). Strata can't check those NoOps once
  the log forgets them, so the rule rests on consensus writing the rebase only over a NoOp-only tail.
- A reopen with the closed record matches the hard state and last entry exactly and resumes the term with
  no election and no NoOp. The term record goes out with the first storage batch, which a read-only use
  never makes. A reopen-close cycle then writes nothing in the log.
- A recovery with no closed record (a new process) elects. That costs one hard-state persist and one NoOp
  persist, two journal syncs at open, as today. The NoOp makes the tail NoOp-only again, so the close
  rebases (one record, see (c)) and doesn't checkpoint.

Leaving a NoOp-only tail unclosed is safe because NoOps carry no application data. They are durable before
they commit, and replaying them rebuilds nothing; the predicate has already excluded the NoOp that retires
open commands. For a lone voter, a committed NoOp that a rebase drops from the log only advances an index
that no state depends on. A multi-voter group needs Detent's lead to confirm the rebase keeps log matching:
the base keeps the NoOp's term, so the next append's consistency check is against (base, term).

Per-open election cost with no closed record is two journal syncs. With a matching record it is zero until
the first write.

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
| After the skip, before the rebase record is durable | open | same | same as above |
| After the rebase record, before the table commit (or before `commit_closes`) | open | rebase record (base = last NoOp, image at P_b) | recover image at P_b with applied = base, nothing to replay, elect |
| After the table commit | closed, base = last NoOp | forgotten | reopen from the table record; in the same process, with the closed record, no election |
| During the batched table commit | all staged or none (one commit) | not forgotten until durable | one of the two rows above |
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

- strata: `include/strata/group/group.hh` (`last_effective_` at apply, the predicate in `close()`, the
  rebase call, `applied = base` in recovery over a NoOp-only gap), `docs/mechanisms/group-catalog.md`, and
  a group close test (`test/group/`).
- consensus (Detent's): `include/consensus/core.h` (`closed_state()` over a NoOp-only tail, the rebase),
  `include/consensus/driver.h` (the close's rebase step), and `docs/mechanisms/quiescence.md`.
- journal: `include/journal/journal.h` (`Store::close(deferred)`, accepting the rebase record as covering
  every batch), `include/journal/host.h` (staged close records, `commit_closes()`, forget after durable),
  and a host test.
- Xapiand: `src/database/pool.cc` (`commit_closes()` at the end of Stop 3 and after a sweep pass), the
  pins in `CMakeLists.txt` (the lead's), the probes turned into A1/A2 tests in `tests/test_pool.cc`, and
  this note.
