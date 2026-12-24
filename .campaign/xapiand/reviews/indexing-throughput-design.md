# indexing-throughput review: design

Commit: f86ba3cdb
Verdict: APPROVE
Date: 2026-12-23

APPROVE: lands as is, at this commit's code, with no blocking finding. CHANGES: lands once each
blocking finding's fix and its test pass the suite at the fixed commit; with only nits, an APPROVE.
REJECT: the approach is wrong; the quest is re-planned. APPROVE pending J1 J2: an APPROVE once the
named jobs pass (a fails-without job by failing); the tool settles it, CHANGES naming a job that does
not pass, and reads it pending until then. A job still running is never a gap, nor a CHANGES. A
re-check after an APPROVE covers the diff since that APPROVE's commit; a new class outside the diff is
a new quest or a hunt row, not a CHANGES.

Fresh reviewer for the whole feature (T2, T3, S7, F1, A5's proof). The code at f86ba3cdb is
Xapiand:2760c2fb1's: every commit after it touches only the journal. The correctness lens is in
indexing-throughput-correctness.md; this file answers the shape.

## Evidence I relied on

- Throughput, from the perf doc's rows and their jobs: S7 merged against X 3.445x docs/s on C-logs and
  4.256x on C-wiki (exclusive, 5 rounds, 261223-114712-384506, 261223-114714-7ed86f); F1 against S7
  CPU per document 0.978 and 0.993 beside A/A 0.999 (261223-124243-3df372, -a7edd9, -194913, -02325a).
  T4 measured and reverted (no `finalised_record` or speculation left in src/).
- Identity of the deferred encode: the turn tests' `entries` (in-prepare, 1 chore, 4 chores, both
  corpora) passed at the head's code (261223-152426-6d9ff3) and under TSan (261223-152426-649cc2).
- A5: master's per-shard children (handler.cc:3349-3397, limit handler.cc:3037) are unchanged; the
  branch adds the crash test's two-shard arm (261223-152158-9ded3f), TSan (261223-152200-0e8a1c) and
  the one-child mutant (261223-152203-9c37f4, failed as it must).

## What I checked myself

Read the whole diff against origin/master (src/database/shard.cc, pool.h, handler.*, search_views.cc,
cluster/groups.*, the two new tests), docs/design/indexing-pipeline.md S7, docs/mechanisms/
indexing-pipeline.md "The write turn of a RESTORE slice", and the quest's Decisions.

1. The turn (T2). One `ensure_ready()` per turn (shard.cc:1603-1608), the per-write hops skipped by
   `ready_in_turn_` (shard.cc:416), and one term comparison before the proposals (shard.cc:1784-1791).
   This is the right shape: the turn is the unit that owns the ready point, every `ensure_ready()`
   caller holds the turn (shard.cc:1099, 1208, 1307, 1481, 1492, 1502, 1603), so the flag cannot leak
   to a writer outside the slice. It is also strictly narrower than before: master re-ran the ready
   point mid-slice on a term change and still proposed the writes prepared in the old term; T2 fails
   them all unproposed. Prepare "changes nothing" (engine/shard.h:146-148), so a slice failed before
   proposing leaves no engine state behind, only issued ids (a gap, never reuse).
2. The per-shard write (A5). One mechanism: a work queue of shards drained by
   `min(n_shards, workers / 2)` children, each holding one shard's turn; the limit names its mechanism
   (half the pool's workers, the rest for prepares; handler.cc:3024-3038). The design's S5 pipelining
   is correctly out of this quest (lead's A5 ruling): it changes ordering and durability and needs
   strata group API.
3. The encode (T3). Ordering stays serial in the turn; finalise and the command write run in K
   contiguous runs awaited with `task::when_all` from the coroutine (no loop thread blocks); batching
   in input order in one chore. Chores never throw out of `encode_chore` (shard.cc:1582-1590), so
   `when_all` cannot return while a run still references the frame.
4. S7. One closing rule for every write: `?commit` and the refresh levels checkpoint, everything else
   is the autocommit's (search_views.cc:2266-2280, handler.cc:3823). The durability change on macOS
   plain is stated per platform and ruled by the lead against D10; the bound on what a RESTORE holds
   is the group log's existing pressure point (shard_group.cc:1053, `pressed()` at
   shard_group.h:267), one mechanism shared with PUT.
5. F1. The packed patch writes only where it can prove the tree would write the same bytes
   (shortest forms, distinct string keys, no float32/bin/ext; shard.cc:104-286), else the tree.

## Findings

| ID | Blocking | Kind | Introduced | Finding | Evidence | Fix | Class | Regression |
|---|---|---|---|---|---|---|---|---|
| D1 | no | gap | this branch | `finalise_write` now runs in two places: inside prepare through `args.finalise` (every PUT, add, replace; engine/strata/shard.cc:869, 926, 956) and after prepare in the slice's encode (shard.cc:1733-1735), with `seam_finalise_in_prepare` keeping the first for RESTORE as a test oracle. T3 proves the two orders give identical bytes for `replace_key` only. | shard.cc:1153, 1185, 1243-1246; mechanisms note step 3 | Either move every write to finalise after prepare and delete the engine's `finalise` hook (one place, one order), with the identity proof extended to add and replace; or record why the single-write paths keep the hook. Owner's/lead's call; not needed to land. | one mechanism per step | "" |
| D2 | no | gap | this branch | The encode's limits name no mechanism: K at most 4 (`encode_chores`, pool.h:291) and runs of at least 32 writes (shard.cc:1714-1717). The plan predicted K=4 from T1's shares (history.md:96-99); no K=2/8 measurement, and K is not derived from the pool's width or the children count (up to 4 x children encode chores queue on a pool sized for `workers / 2` children). | pool.h:291; shard.cc:1714-1717 | Derive K from the pool (e.g. its flush width over the children running) or cite the measurement that chose 4 and 32 beside the constants. | limits name their mechanism | "" |
| D3 | no | nit | this branch | The per-turn ready state lives on the endpoint (`ready_in_turn_`, pool.h:239) with two resets (the RAII guard, shard.cc:1605-1608, and the explicit one, shard.cc:1711), and the before-propose check re-implements `ensure_ready`'s leadership read and term compare inline (shard.cc:1784-1791). | shard.cc:416, 1603-1611, 1711, 1785-1792 | A turn-scoped "ready at term T" (on the Turn, or an `ensure_ready` verify mode) would keep the leadership read in one function. | one place per mechanism | "" |
| D4 | no | nit | this branch | `patch_version` falls back to the tree above 64 top-level keys (`std::array<std::string_view, 64>`, shard.cc:232-235) without saying why 64 (the quadratic duplicate-key scan). | shard.cc:232-257 | One comment naming it. | limits name their mechanism | "" |
| D5 | no | nit | this branch | Nine static test seams and counters now sit on `ShardEndpoint` (pool.h:280-298); `group_checkpoints` and `leadership_reads` are bumped in production. Cheap (relaxed adds), but the seam surface grows with each step. | pool.h:280-298 | Group them in a seams struct as `DocIndexer::seams` does. | test seams | "" |

## Not run

- No probe jobs for this lens: the shape questions are answered from the code and the measured rows.
- A6's Linux half and the final table at the landing code are not run (criterion gap the tool tracks;
  the speed-floor load is `--shards 1`, so it does not exercise A5's concurrency either).
- Whether every write can finalise after prepare (D1's first option) is not proven for add and replace.
