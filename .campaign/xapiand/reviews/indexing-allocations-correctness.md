# indexing-allocations review: correctness

Commit: fae4385294fb6aed9ec863e7a6c1a8c6712de856
Verdict: CHANGES
Date: 2026-12-25

APPROVE: lands as is, at this commit's code, with no blocking finding. CHANGES: lands once each
blocking finding's fix and its test pass the suite at the fixed commit; with only nits, an APPROVE.
REJECT: the approach is wrong; the quest is re-planned. APPROVE pending J1 J2: an APPROVE once the
named jobs pass (a fails-without job by failing); the tool settles it, CHANGES naming a job that does
not pass, and reads it pending until then. A job still running is never a gap, nor a CHANGES. A
re-check after an APPROVE covers the diff since that APPROVE's commit; a new class outside the diff is
a new quest or a hunt row, not a CHANGES.

Scope: the whole quest (S1 design, S2, S3, S5a, S5b), `git diff origin/master...fae438529` (37 code and doc
files). Code at fae438529 is the same as at 096faf984 (the ready commit); the commits after it are journal only.

## Evidence I relied on

- S5a, passed at Xapiand:661c87eb5, which has the same apply hook and log-form reader as the head:
  261225-123659-fe4341 (a refilled transaction allocates nothing after its first entry; the log form equals `fill`),
  261225-123703-6d3260 (mutant s5-jc-copy fails, so the refill count is live), 261225-123705-3e875c (ASan clean over
  the storage's first block), 261225-123709-52dbb6 (mutant s5-moving-positions hits heap-use-after-free under ASan,
  so the ASan probe detects views that outlive a growing buffer), 261225-123723-3c1ccd (turn, log-full-turn, journal
  replay, group digests and the identity harness unchanged at the pin bump). Measurement 261225-123724-0d4eba beside
  261225-044832-8d1ff0.
- S5b at 59d2f6a69 (same code as the head), still pending, so not relied on: 261225-132951-6c81eb (running),
  2b69da, b481d2, cc4939, 18204b, 5b47bc, 518999, 456278 (the full RelWithDebInfo ASSERTS=ON ctest). None of them
  can change the A3 finding: D3.3 changes no step count (design, "Step counts are unchanged").
- A3's base: the quest's Outcome, job 261223-114700-822810 (295.2 per C-logs document, 455.3 per C-wiki article);
  the design's target table (docs/design/indexing-allocations.md:14-17: 59.0 / 91.1).

## What I checked myself

I read the code. I ran no probe job: each lifetime suspicion was settled by reading, or the jobs listed above
already settle it. No scripts were written.

1. Lifetimes in the apply hook (src/database/shard_group.cc:343-438). `read_log_form` (src/engine/strata/document.cc:778-856)
   views the resolved command's bytes and arrays from `t.storage`. strata's `view_storage` (strata b0d2321f,
   include/strata/core/reader.hh:102-170) is a list of `unique_ptr` blocks that never move, so a later `take` (the
   restamp's `set_value`, shard_group.cc:404; `fill_logged`'s parts) leaves earlier spans valid. The group calls
   `tx_.clear()` and then `transaction` once per entry and once per retry, and applies before the next entry (strata
   group.hh:1137-1143). So `resolved_.command` (replaced only by the next entry's `effects`) outlives every view.
   `written` (shard_group.cc:360-361) is a thread_local map keyed by views of the command, cleared on entry, and the
   function never suspends. The restamp patches a local `std::string` and copies it into storage (:433). No view
   outlives its storage, and no buffer grows after a view of it is taken.
2. D3.3 paths. `finish` (src/engine/strata/shard.cc:647-657) moves `args.record` and `id_slot` into the
   PreparedWrite and gives `finalise` the record built so far. `serialize_into` (document.cc:636-669) writes the
   version slot and header from `result.version`, the key from `prepared.key` for replace_key, and the record from
   `prepared.record`. That is what `stamp_version`, `set_key`, `issue_id` and `finalise_write` used to write into the
   document. Paths checked:
   - The group path: `command_write`, shard_group.cc:130.
   - The group-less write and `engine::Shard::write`: `Document::logged`, src/database/shard.cc:1224 and
     src/engine/shard.h:270-276, used only by `apply`, never by prepare, so `replayed_` on the logged copy is harmless.
   - Replace by term with an issued id: shard.cc:1320-1330 and `IdPlacement`, which matches the slot's old
     (shard, shards, floor) encoding at handler.cc:2197-2219 and :3470-3476.
   - The restore batch's deferred encode, N20: shard.cc:1840-1847.
   - The slice's serial replace, N21: shard.cc:1669.
   - A retried apply: `written` is cleared, and the placement is a pure function of state and command.
   - The failed push: the document is `const` in `stage_blobs` and `command_write`, and prepare only reads `native`.
   `DB_SLOT_SHARDS` has no writer left in src/. No remaining `serialize()` call serializes a pended document
   (handler.cc:4111 and search_host.cc:537 serialize read documents). I found no path that loses or doubles a change.
3. `serialize_into`'s two passes. The two passes run the same `write_log_form` over the same inputs, and `put` has
   the same LEB128 length in both sinks (document.cc:42-56 and :548-560). The size pass only reserves, so a
   disagreement could not change the bytes anyway.
4. The seal. `apply_pending` takes the region before `objs`, seals it at the swap (handler.cc:3649) and releases it
   after `objs.clear()`. The seal tests (tests/test_indexing_restructure_region.cc:517-545) cover:
   - new numeric ids under a floor on one shard;
   - a 2-shard index's keys and issued ids;
   - replaces of existing ids.
   They cover no stored blob, no failed push and no group-less pool (finding B2).
5. A3, from the evidence:
   - The latest server count (0d4eba, S5a; S5b adds no count change) is 95.83 per C-logs document and 124.95 per
     C-wiki article.
   - Against the quest's base of 295.2 / 455.3 that is 3.08x / 3.64x. Against the design's full-layer base of
     306.3 / 438.5 it is 3.20x / 3.51x.
   - The bar is 59.0 / 91.1, which needs 36.8 / 33.9 fewer allocations per document.
   - The branch pins msgpack 1e9aaaf, an ancestor of msgpack-map-pool's c3a7b36. So S1's rows (40.0 / 30.1 to
     4 / 3) are not in this count.
   - S6 (the merges' positions, 22.7 / 89.1) is a prospect quest that has not landed. S7 is conditional.

## Findings

| ID | Blocking | Kind | Introduced | Finding | Evidence | Fix | Class | Regression |
|---|---|---|---|---|---|---|---|---|
| B1 | yes | gap | this branch | A3 is not met. Allocations per document fall 3.08x on C-logs (295.2 to 95.83) and 3.64x on C-wiki (455.3 to 124.95), against a bar of at least 5x (59.0 / 91.1). The two steps that close the gap are not on this branch: S1 (msgpack map pool, msgpack:c3a7b36; the pin is msgpack 1e9aaaf, older) and S6 (prospect merges). | job 261225-123724-0d4eba; docs/perf/indexing-allocations.md, "S5: the pin bump"; CMakeLists.txt:629; design :14-17 and :486-492 | Bump msgpack to c3a7b36 or later and land S6 (and S7 if the count asks for it), then run the design's "Proof of A3" count on this branch at or under 59.0 / 91.1. Or the owner moves A3 to a carrying quest with a recorded decision (`--deferred B1=D…`). | allocation budget per stage (A3) | |
| B2 | yes | gap | this branch | The seal and D3.3's stored output are untested for a stored blob in a batched object. Such an object (`_data` with a stored blob, inject_data at handler.cc:258-288) is pended in the region and staged by `stage_blobs` (shard.cc:1172) into `args.record`, then `prepared.record`. No test in the suite indexes stored blobs through DocIndexer: only test_indexing_restructure_region.cc and test_loop_yield.cc drive it, and neither has blobs. The design's seal proof names this class (shard.cc:1088, design :488) with a check of the stored record. The code reads correctly (the document is `const` there), but no run shows it. | tests/test_indexing_restructure_region.cc:517-545 (two runs, no blobs); design :488, "The seal" | Add `test_seal_stored_blobs`: a seal run whose objects carry stored `_data` blobs. It checks `largest_apply_growth == 0` and that each blob and record read back equals what was indexed (its locator placed, version embedded, no shards slot). It must pass in Release and under the Debug seal assert. | D3.3: the apply never writes a pended document | |
| N1 | no | gap | this branch | The seal has no run for a failed push with a retry, nor for a group-less pool, though the design lists both (design :488). Neither path is a risk to the output today: the restore is removed and `stage_blobs` and `command_write` take the document `const`. The group-less write applies `Document::logged`, the same mechanism as `engine::Shard::write`, which test_engine_strata covers. | shard.cc:1213-1252; design :488 | Either add the two runs or edit the design's seal list to match the tests. | D3.3 | |
| N2 | no | nit | this branch | The perf doc carries an unfilled placeholder: "S2 SERVER_S2 against the design's 201.7 / 355.2". | docs/perf/indexing-allocations.md:43 | Fill in job 261224-075321-832763's count. | | |
| N3 | no | nit | this branch | A test seam runs in the production prepare path: `fail_as_seamed` is called on every plain and inline prepare (one empty-string check per object). | handler.cc:3025, :3042, :3242 | Keep it, or move it behind the seams' existing test-only switch. | | |
| N4 | no | nit | this branch | Several thread-local scratch buffers keep their largest capacity for the life of the thread: `Document::logged`'s `scratch` string, the apply hook's `written_pool`, and `LogScratch`. Unlike data.cc's 1 MiB rule (L2), none releases above a size. | src/engine/document.cc:132; shard_group.cc:360; strata/document.cc:563-575 | Apply L2's 1 MiB release rule to them. | L2 scratch rule | |

## Not run

- No probe job. The S5b jobs (6c81eb, 2b69da, b481d2, cc4939, 18204b, 5b47bc, 518999, and the full ASSERTS=ON
  ctest 456278) were still running or queued; I did not wait for them, and B1 blocks whatever they show.
- I did not re-derive the counted cells' bounds (S2/S3/S5) or check the identity harness's digests myself.
- TSan was not run. S5's own changes add no concurrency; Region's lease and lock were reviewed in S3's rounds.
- No reading of the msgpack or prospect quests' code.
- Not checked: whether `task::when_all` starts `apply_pending` before `pull_round` (L1.1's order at
  handler.cc:3866), beyond the Debug assert at the swap.
