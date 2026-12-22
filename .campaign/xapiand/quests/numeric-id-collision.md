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

- Lead, 2026-12-21: from hunt row 15 (HIGH, data loss).
- Lead, 2026-12-22 (round 1 diagnosis): option 1. A new numeric id goes above the batch's later explicit numeric ids the indexer holds (a suffix max over the range as an extra floor) and to its own bucket's shard, the placement explicit ids already have, instead of the least-used shard: one placement for every numeric id, independent of flush timing. Ids keep range and type. Option 4 (the whole-stream guarantee past the pending window) is a follow-up hunt row. The fix is in src/database/handler.{cc,h} (DocIndexer, handler.h:515, handler.cc:3001-3725), held by memory-floor-wiki: this quest waits for it to land.

## May land early

The deterministic test (A2), if it is marked expected-to-fail until the fix.

## Tasks

None: one contributor (implementation, strong, high).
