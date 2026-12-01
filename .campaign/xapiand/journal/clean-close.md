# clean-close: journal

State: ready for design review; waiting on jobs 261201-074811-e85666 261201-074814-c701ec 261201-074817-029df5 261201-074819-ea4a66 (t10 Stop 3 breakdown for the note's (e))
Quest: .campaign/xapiand/quests/clean-close.md (the lead's; never edit it)

## Doing

Nothing: the design note waits for the lead's design review (durability) and Detent's lead on consensus's rule.

## Next

1. Fill the note's (e) t10 table from the four t10 timing jobs (927204 and 11acac are in (e) at Xapiand:2965f0b19; their
   per-close cost explains about 1.4 s release / 3.3 s ASan of Stop 3, not 24-35 s) (msg-476: where Stop 3's
   time goes at t10's scale, with and without the close's checkpoint, quiet and loaded). The timing probe is
   two patches never landed: .scratch/clean-close/strata-probe.patch (sums each close step's wall time;
   STRATA_PROBE_SKIP_CLOSE_CHECKPOINT=1 skips the close's checkpoint, so the journal close then refuses and
   the table record is skipped too) and xapiand-probe.patch (prints the sums after Stop 3); build.sh/run.sh
   apply them in the job's checkout.
2. After the review: per-repository quests (the lead's); here, Stop 3's commit_closes() and the A1/A2 tests.

## Messages

- msg-1 (lead's ruling: option 1 with consensus's NoOp-only tail, then option 2; option 3 rejected; design first):
  wrote docs/mechanisms/clean-close.md with (a) the predicate and its completeness table, (b) consensus's
  closed_state and rebase over a NoOp-only tail, (c) the journal's staged close records and commit_closes(),
  (d) crash points, (e) today's costs and the expected t10 Stop 3, and the files per repository. Finding while
  writing: journal's Store::close requires a checkpoint covering every batch, so (b) needs a rebase record
  (manifest only, no artifact); and (a)+(b) alone leave one journal sync per close, so (c) is needed for t10's
  bound under load, not only a follow-on. No strata, consensus or journal file edited.
- msg-474 (lead's ruling after Detent: no closed_state change, the rebase leaves base == applied; crash points
  around the rebase and table record; per-open cost; Detent's open questions; consensus files narrowed):
  done in the note at Xapiand:95db7a20d.
- msg-476 (Detent: the rebase is a new small bundle plus seal, one sync; citing the image needs a journal change;
  applied = base covers install activation; measure where t10's stop time goes first): the first three are in
  the note at Xapiand:95db7a20d; the measurement is the four t10 timing jobs above.

## Findings

Probes (tests/test_pool.cc `test_probe_clean_close`, `test_probe_many_clean_closes`): index files on faultfs,
its syncs and mutations counted across `pool.finish(); pool.join()`; the journal compared byte for byte. Local runs
at Xapiand:1ac727c34 (RelWithDebInfo, quiet light); job 261201-072553-927204 reruns them.

| Case (one shard) | index syncs | index mutations | journal |
|---|---|---|---|
| written + committed, closed in the same pool | 0 | 0 | table record (groups-f07) rewritten |
| new pool (= new process), reopened and only read | 4 | 5 | 2 new artifacts (a bundle), turn log, table record |
| new pool, reopened, nothing done | 4 | 5 | same |

| 64 shards, 8 partitions | index syncs | wall | per shard |
|---|---|---|---|
| created, half written + committed (half never written) | 64 (2 per unwritten shard) | 227 ms | 3.55 ms |
| new pool, reopened and read | 256 (4 each) | 800 ms | 12.5 ms |
| new pool, reopened, written + committed | 0 | 122 ms | 1.9 ms |

The expensive close is the clean one; the committed one is cheap. Mechanism:

1. Neither ShardEndpoint nor the catalog commits a clean shard: the catalog's shutdown runs the host commit only
   when `index->uncommitted()`, and `commit_blocking` returns when `!modified` (it syncs only a finished merge's
   output). `engine_->dirty()` is not on the close path.
2. The writes come from `close_payload` -> `ShardEndpoint::close_group` -> strata `group::close()` (group.hh:360),
   which checkpoints until the bundle covers the commit index. A group opened without a closed record (every first
   open in a process: `ShardGroups::closed_` is in memory only) elects itself, and consensus's `become_leader`
   appends a NoOp (core.h:1463). The NoOp moves the applied position past the bundle P_b, so `checkpoint_held`
   does not short-circuit (`b.position <= published_`): it syncs the named files, commits strata (the 4 syncs),
   and publishes a bundle into the journal, though nothing of the application changed.
3. Every close, clean or not, then writes the journal's table record: `driver().close` -> journal
   `Host::close_group` -> `close_into_table` -> `commit(groups)` (host.h:545): one table commit per group.

t10: about 70 indexes x 5 shards created in that process, most shards never written (one document per index lands
on one of its 5 shards). Each unwritten shard's close checkpoints its election NoOp, 44 such closes serial per
partition: the per-close cost arm64-flakes measured.

## Blocked on

The lead. Xapiand already commits nothing for a clean shard; the writes are strata's group close and journal's
close_group, outside the file set. Options:

1. strata include/strata/group/group.hh `close()`: skip the closing checkpoint when nothing above P_b changes what a
   recovery rebuilds (only NoOp/membership entries applied since the bundle, strata's index has nothing
   uncommitted, no file-set change); the journal holds those entries durably and a reopen replays them. Catch:
   consensus `closed_state()` (core.h:308) requires `base_index_ == applied_`, so no closed record, and the next
   open in the process elects again (a term record and a NoOp per open/close cycle, bounded by the log's pressure
   checkpoint) unless consensus also accepts a NoOp-only tail. Removes the 4 index syncs and the bundle per clean
   close.
2. journal include/journal/host.h `close_group`: one table commit per close. A batched close for the shutdown
   (close_into_table already takes a vector), or none for a group whose table entry already covers it, removes the
   last fsync. Needed for A1's "writes nothing" as written.
3. Xapiand only (in the set): checkpoint a newly created group once at open (shard.cc open_blocking) and persist
   closed records across processes (shard_group.*; no fsync needed, a stale or missing record only costs an
   election). Moves t10's cost to creation and avoids the restart election, but every close still writes the table
   record, so A1 as written fails. Not recommended: it shapes Xapiand around strata.

Recommendation: 1 (strata, with consensus's closed_state rule) as the fix, 2 as its follow-on; amend A1 to "no
index sync, no checkpoint" if 2 is deferred. Measure A3 after 1 alone first: the committed case's 1.9 ms per shard
(table record only) suggests 1 already brings t10's Stop 3 well under the bound.

## Evidence

| Criterion | Evidence |
|---|---|
| A1 | none yet; diagnosis probe job 261201-072553-927204 (261201-072538-033c48 cancelled: its filter ran one probe) |
| A2 | none yet |
| A3 | none yet |
| A4 | docs/mechanisms/clean-close.md (design; the implemented version follows the fix) |

## Result

Not ready: diagnosis only.

## Rulings I made

- The probes stay in tests/test_pool.cc: they reproduce the diagnosis and become A1's test once the fix exists.
