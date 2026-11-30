# explore/restore-auto-id: parallel and serial RESTORE disagree on an auto id

## Verdict

Both, with the cause in the product: a nondeterminism, not a corruption. The test is right to assert it.

1. Placement of a new numeric id (`DatabaseHandler::least_used_shard`, `replace_document_term`) picks the shard with
   the smallest `Shard::written_count`, which is strata's `buffered_count()` plus the segments' live documents.
   `buffered_count()` counts a document replaced while buffered once per write (strata `write_buffer_test.cc`: chain
   tomb, v2, v1 gives 2), and a buffered tombstone not at all. So the count, hence the shard, hence the id
   (`next_auto_id` is the first id above the counters whose bucket that shard owns, up to n_shards - 1 ids ahead)
   changes when a buffer flushes. Flush timing differs between the parallel path (batch commands by shard) and the
   serial one, and between two runs of either.
2. Skipping ahead is what makes the stream collide: explicit ids 101..140 (multiples of 4 absent) leave exactly
   104, 108, ... free for the 10 id-less lines; an id that skips to 105..107 meets the explicit id that follows it.
3. A later explicit id replacing an earlier auto id (same numeric id) is by design: every write of an id is a replace
   by key (docs/mechanisms/document-ids-and-versions.md), the auto id is written with expected version 0 so it never
   overwrites what exists when issued, and an explicit PUT later replaces it (version 2), as an Elasticsearch `index`
   op on an existing id does. ES avoids the clash only because its auto ids are random UUIDs. So no silent data loss
   against the contract: both writes are acknowledged, the reply reports the id twice. The loss is a consequence of
   the skip, avoidable, and the count made it timing-dependent: in the failing run the serial path gave 137 (taken by
   a later explicit line, one document fewer) and the parallel path 136.
4. The docs promise parallel == serial for id-less objects (docs/perf/x7-loop-stalls.md, the test comment), and said
   one object per request was no model for exactly this reason: a known open edge, now closed.

## Deterministic repro (master, no race)

`tests/test_node.cc: test_a_new_numeric_id_does_not_depend_on_when_a_buffer_flushed`. 5 shards, ids 2..5 committed
(shards 1..4, one document each), then id 1 (shard 0) PUT twice: with `?commit` each (flushed) and without (the
second write buffered over the first). Shard 0 counts 1 against 2, so the next POST takes shard 0 (id 6) or shard 1
(id 7). On master: `6 flushed, 7 buffered`, FAIL at the equality and at `== 6`.

## Fix (one change)

`DatabaseHandler::new_id_shard` replaces `least_used_shard` for `NEW_NUMERIC_KEY`: one pass reading every active
shard's `id_high` (the floor), then the active shard whose `next_auto_id(floor)` is smallest. The id is the first
above every counter, dense, in its bucket's owner: a function of the ids written. `least_used_shard` stays for
`add_document` (no id issued). Cost: the same pass (one turn per shard), no count read.

Side effects, all intended:
- Balance: ids are dense, buckets round-robin over the shards, so 20 POSTs without a commit give 4 4 4 4 4 (the spread
  test passes). The old rule gave one shard every id when the others held explicit ids (stride_s3: 10, 13, 16 in
  shard 0); now 10, 11, 12 in shards 0, 1, 2 (test updated).
- Fewer collisions with later explicit ids: ids no longer jump up to n_shards - 1 ahead. (A later explicit write of
  the very next id still replaces the auto one, by contract.)
- Docs: placement.md (invariant 4), document-ids-and-versions.md, one-id.md, x7-loop-stalls.md, test comments.

Rejected: an exact live count (strata exposes only `buffered_count`; the fix would be in another repository and the
skip-ahead collisions would stay); loosening the test.

## Evidence

- Deterministic test fails on master: see jobs below. Passes with the fix.
- Fix commit: targeted test_node tests (new, spread, stride, ids, restore into shards, existing id) and 100 runs of
  test_loop_yield `test_new_numeric_ids_match_their_serial_model`.
- Baseline: 100 runs of the same loop_yield test on master (plain build) for the failure rate.

Local (quiet light, plain RelWithDebInfo): master `6 flushed, 7 buffered` FAIL; fix `6 flushed, 6 buffered`, and the
targeted tests pass (new 20 checks, spread 4 4 4 4 4, stride, ids 457, restore into shards, existing id); loop_yield
numeric-ids test 5 of 5 pass. Queued jobs (machine busy when written): fix 261130-150833-340bd3 (8b3804894),
baseline 261130-150841-0f0894 (5b5c307d4, expected nonzero: the new test fails there).
