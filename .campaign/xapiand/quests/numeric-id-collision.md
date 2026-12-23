# numeric-id-collision: A new numeric id never collides with an explicit _id in the same batch

Risk: high. The lead writes this quest; contributors read it and never edit it. Its machine state
(status, branch, checks, reviews) is in `state.json`: `campaign status numeric-id-collision`.

## Outcome

A document without an `_id` gets a new numeric id that no other document in the index, or later in
the same batch (RESTORE, bulk), holds or will hold: no document is lost or replaced by an id
collision, whatever the shard placement and buffer flush timing. tests/test_loop_yield.cc's
test_new_numeric_ids_match_their_serial_model (:858, :862) passes under load. Seen: job
261202-163410-50222b (parallel RESTORE gave id-less object 137 where serial gave 136; 137 is also an
explicit `_id` later in the batch, so a document is lost), again at master code on 2026-12-16 and in
CI run 50968200902 (TSan). Hunt row 15 asks why least-used-shard placement can pick a shard whose
next id is taken later in the batch, and whether a lone write has the same exposure.

## Acceptance criteria

- A1 The collision's mechanism named in the journal with file:line (how a new id is chosen, per shard or per index, and why an explicit id later in the batch can equal it), and whether a lone write (outside RESTORE) has the same exposure, shown by a deterministic test.
- A2 A deterministic test that loses or replaces a document at master (a batch with an id-less object followed by an explicit `_id` equal to the next new id, under each placement that can pick it) passes at the head; a mutant restoring the cause fails it on a FAIL line (a fails-without job).
- A3 test_loop_yield passes 20 rounds in a row beside 8 busy processes (a job), and under TSan (a job).
- A4 [ci] CI green on every platform at the landed commit.

## Contracts

New numeric ids keep their current range and type; only collisions change. If the fix needs a
different id scheme (a per-index counter, reserving explicit ids), the contributor writes it under
Blocked on and the lead decides.

## Decisions

- Lead, 2026-12-22 (fix round 1, R5): the pending floor skips updates (update, merge, patch), so N1 stays as it is. The windows a new id still cannot see are named in document-ids-and-versions.md and in hunt row option 4, which closes them; they do not block this quest.
- Lead, 2026-12-22 (review F1): fix option (1). Before apply_pending writes the pending objects ahead of an object that reads its stored document (`_schema`, `_script`, `_op_type` other than index; handler.cc:3684), the pending new ids' floor rises with that object's numeric id, read as merge_key reads it. The review's E4 (RESTORE `{"n":-1}` then `{"_id":2,"_schema":{},"n":2}`, 1 and 5 shards) becomes a test_loop_yield case that fails at d90472240. document-ids-and-versions.md says which windows a new id cannot see (only the pending bound's, once F1 is fixed). N3's stale `least_used_shard` name in docs/design/one-id.md:41-42 is fixed with it; docs/mechanisms/shard-groups.md:362 (held by strata-pin-leave-rows and records-view) goes with the N5 hunt row. N1 (an update of the id a pending new id takes merges into it, pinned at test_loop_yield.cc:1170-1183) and N2 (an id-less object before `_id` 2^63-1 answers 400) stay as they are: the lead's default, owner may override. N4-N6 are follow-ups.
- Lead, 2026-12-21: from hunt row 15 (HIGH, data loss).
- Lead, 2026-12-22 (round 1 diagnosis): option 1. A new numeric id goes above the batch's later explicit numeric ids the indexer holds (a suffix max over the range as an extra floor) and to its own bucket's shard, the placement explicit ids already have, instead of the least-used shard: one placement for every numeric id, independent of flush timing. Ids keep range and type. Option 4 (the whole-stream guarantee past the pending window) is a follow-up hunt row. The fix is in src/database/handler.{cc,h} (DocIndexer, handler.h:515, handler.cc:3001-3725), held by memory-floor-wiki: this quest waits for it to land.

## May land early

The deterministic test (A2), if it is marked expected-to-fail until the fix.

## Tasks

None: one contributor (implementation, strong, high).
