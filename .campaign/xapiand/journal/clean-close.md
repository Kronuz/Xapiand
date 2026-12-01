# clean-close: journal

State: blocked on lead: the rebase plus batching does not meet the 35 s bound with margin under load (options under Blocked on); waiting on jobs 261201-090451-1583ab (close-only checkpoint split, confirms the bounds)
Quest: .campaign/xapiand/quests/clean-close.md (the lead's; never edit it)

## Doing

Nothing: the t10 breakdown is in the note's (e) at the commit after Xapiand:6c396b5bf; the lead decides the mechanism.

## Next

1. When 261201-090451-1583ab ends (strict; the lead says p50 about 11 h): put its close-only capture, encode,
   sync_commit, publish, unlink and bundle bytes into the note's (e) in place of the bounds. It builds with
   .scratch/clean-close/build-v2.sh (probe v2: strata-probe-v2.patch, never landed) and runs run.sh with
   HOGS_LIST=8 SKIP_LIST=0.
2. After the lead's ruling: per-repository quests (the lead's); here, Stop 3's commit_closes() and the A1/A2 tests.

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

- Lead (mid-task, no id): strict jobs now drain the host, p50 about 670 min; submit only if the four runs
  can't give the estimate, put the id in State, don't wait. The four runs can't split the close's publish from the
  workload's (the probe's capture..unlink fields are process-wide), so 261201-090451-1583ab (already queued) stays;
  its id is in State and nothing waits on it. The estimate in (e) is made from the four runs as bounds.

## Findings

t10 at its scale (jobs 261201-074811-e85666, -074814-c701ec, -074817-029df5, -074819-ea4a66; all quiet-invalid,
CPU speed limit): Stop 3's span = Σclose / 8 within 1 s. Under 8 busy loops the close's checkpoint loop is 79-81%
of Σclose; capture + encode + sync_commit + unlink (what a rebase drops) are at most 28% / 23% of it (process-wide
sums). Stop 3 at 360 closes: today 36.2 / 10.2 s; rebase 28.3-36.2 / 8.4-10.2 s; rebase + batching 24.8-32.7 /
7.7-9.5 s; no close checkpoint 2.1 / 0.70 s.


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

The lead: which close mechanism. Under load the rebase keeps most of the close's cost (its publish through the
driver and turn log); in the run that overran, rebase + batching lands at 25-33 s of 35 s. Options (note (e)):

1. Closed record over a NoOp-only tail (consensus `closed_state()` accepts base < applied when (base, applied] is
   effect-free NoOps), plus (c)'s batched table records. Writes nothing per clean close; measured path 0.7-2.1 s
   of Stop 3 under load. Reopens msg-474's ruling with numbers; Detent's call.
2. No election NoOp until the first proposal (a group only read keeps an empty tail). Same cost as 1; needs
   consensus's read-index rule for a single voter; moves the open's 2 syncs to the first write.
3. Rebase + batching as designed: 25-33 s under the heavy run, 8-10 s under the other; no margin proven.
4. Wait for 261201-090451-1583ab's close-only split before ruling (hours).

Recommendation: 1, with (c); keep (a)'s predicate as its gate. 4 only refines 3's range: it cannot move 3 below
its 24.8 s floor in the heavy run.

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
