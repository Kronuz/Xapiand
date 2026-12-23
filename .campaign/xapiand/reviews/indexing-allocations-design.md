# indexing-allocations review: design

Commit: 77707c6b8
Verdict: CHANGES
Date: 2026-12-23

APPROVE: lands as is, at this commit's code, with no blocking finding. CHANGES: lands once each
blocking finding's fix and its test pass the suite at the fixed commit; with only nits, an APPROVE.
REJECT: the approach is wrong; the quest is re-planned. APPROVE pending J1 J2: an APPROVE once the
named jobs pass (a fails-without job by failing); the tool settles it, CHANGES naming a job that does
not pass, and reads it pending until then. A job still running is never a gap, nor a CHANGES. A
re-check after an APPROVE covers the diff since that APPROVE's commit; a new class outside the diff is
a new quest or a hunt row, not a CHANGES.

## Evidence I relied on

- Job 261223-142415-3b03b8 (done, exit 0, at Xapiand:fda5726eb): 306.34 allocations per C-logs document
  (61,267,412 over 200,000) and 438.47 per C-wiki article (21,923,524 over 50,000). The design's layer
  table matches `counts-base/{logs,wiki}/layers2.txt` (the same counts reclassified by the later
  `sites_all.py`, outside the job), totals equal. I accept the counts; the regrouping is a reading of
  them, which I checked row by row against the per-site lists.
- No job runs the design itself; this is a text review against the code it changes.

## What I checked myself

Code reading only, no probe jobs: every finding below cites `file:line` at the pins Xapiand builds
(strata be39b21b, prospect 4e676ab, msgpack 38e58a0) and the worktree at Xapiand:77707c6b8.

1. The class against the counts: the three shapes (node, grown, copy) cover every layer but HTTP/JSON,
   "Other" and journal (about 29 / 40 per document), which the design leaves in the remainder; the
   remainder fits A3. D1 ends the class for `StrataDocument`, the record and JC; for the walk's node
   containers it moves them (N5), and for the batch region it moves storage to a scope with no bound
   (B1).
2. Per-step arithmetic against `layers2.txt`: S1, S3, S5 and S6 add up. S0 and S2 count F1's
   `finalise_write` record rows twice (N4). S2's test bound cannot pass at S2 (N3).
3. Lifetimes: DocIndexer's pending lifecycle (handler.cc:2989-3512, 3640-3770), the RESTORE stream
   (search_views.cc:2306-2323), `Schema::index`'s suspension points, JC's `transaction` and `resolved_`
   (shard_group.cc:246-430), strata's apply, write buffer, group retry and logged-index replay
   (index_apply.hh, index.hh, group.hh:1120-1185, index_turns.hh:160-190, command.hh), and msgpack's
   map index (msgpack_init.h:43-58, msgpack_class.h:572-660).

## Findings

| ID | Blocking | Kind | Introduced | Finding | Evidence | Fix | Class | Regression |
|---|---|---|---|---|---|---|---|---|
| B1 | yes | defect | this branch | The batch region's scope does not match a lifetime in the code, and its bound is not a mechanism. Prepared writes outlive the `take()` batch that prepared them: they stay in `_pending` across stream batches until `PENDING_BYTES` × children or the close. A region per `take()` batch would leave those writes dangling. A region per RESTORE grows with the request: a streamed RESTORE of N documents keeps all N prepared documents' storage, since flushing `_pending` frees nothing from a monotonic region. That undoes memory-floor's fix 2, which made the pending bound a memory bound, and adds up to 2x growth garbage on top. "The index's byte account" does not exist in Xapiand (no `ByteAccount` in src/), and "fails the way an over-budget batch does now" points at nothing: over the bound, pending writes flush, they do not fail. The design never relates the region to the group log's pressure points. | handler.cc:2985-2989, 3483-3497, 3506-3513, 3668, 3769; search_views.cc:2306-2323; docs/perf/memory-floor.md:392-408; design :77, :187-189 | One region per pending generation: rotated at `apply_pending`'s swap (handler.cc:3487), freed after its `objs.clear()`, two live at most (pull_round overlaps apply_pending, :3668). `pend` charges the region's bytes, growth garbage included, so `PENDING_BYTES` stays the bound. Either drop the byte-account sentence or name an account that exists. Test: a streamed RESTORE of far more documents than the bound keeps the live region bytes at or under 2 × bound, and fails with a region per request. The proof of A3 reports peak memory beside the counts. | a borrowed scope outgrows or outlives its owner | |
| B2 | yes | defect | this branch | D2's one block per map leaks every indexed map. A value `Body` holds its key as a strong `MsgPack _key`, which is a `shared_ptr<Body>`. If key and value bodies are both aliases of one block, the block holds a strong reference to itself and is never freed. Its bodies hold the zone (`_zone`) too, so the document's whole tree leaks. | msgpack_class.h:49, :590; msgpack_init.h:53-54; design :146-149 | The contract says links inside a block do not own (a raw pointer, or an alias with no owner); only the parent's handle and outside copies own the block. Test in msgpack's counting test: index a map, drop it, and allocations equal frees; a child kept after its parent keeps the block until the child goes. | ownership cycle in borrowed storage | |
| B3 | yes | gap | this branch | D4's contract leaves out where strata keeps owned copies of the document. (1) The write buffer copies `document` by value: a whole record (`record::emplace` → `document(*doc)`) and the buffer-hook copy (`buffered = *doc`). That path runs on any non-inverting index (`flush_threads > 1`), so with view types the buffer holds views into JC's scratch until the flush. L3 and L4 ("strata copies what it keeps", "the write buffer does not change") hold only while the index inverts. (2) prospect's `resolve` and `buffered` hooks rewrite parts in place, which `std::span<const field_part>` cannot do. (3) The logged index's replay decodes owned transactions (`command::decode`, `decode_document`), which views give no storage to. (4) `key` and `stored` belong to strata core (`core_part`, the stored plugin), not to prospect's reader.hh and values.hh, so strata's fuzz and tests are callers too. | strata index_apply.hh:300-320; index.hh:2049-2069, :2831; command.hh:105-116, :161; index_turns.hh:183-188; reader.hh:98, :401-402; prospect reader.hh:231-268; fuzz/fuzz_stored.cc, test/reader_check_test.cc | The strata quest's contract names its owned form: for example, a whole record encodes the document into lane bytes with strata's existing `encode_document` and decodes it at the flush; the hooks work on a mutable copy whose storage strata owns; `decode` returns its storage with the transaction. It also lists the core files and callers. Tests: a non-inverting index (`flush_threads = 2`) applies documents whose storage is poisoned after `apply` and flushes them under ASan; a logged index replays. | a view kept past apply | |
| B4 | yes | defect | this branch | L2 puts `Fields` in the walk's thread scratch, but `Fields` is built before `Schema::index`'s suspension points (the id placement and `call_script`) and read after them. That takes scratch across a `co_await`: a scripted prepare that resumes on another thread reads the first thread's scratch, and nothing serializes the two. | src/database/schema/index.cc:107, :185, :249, :324, :387 | `Fields` stays in the coroutine frame, or is built after the last `co_await`. L2 names only temporaries made after it (`index_fields` on). Test: a scripted prepare that suspends in `call_script` and resumes on another worker, with the scratch guard on (Debug). | thread scratch across a suspension | |
| N1 | no | gap | this branch | The Entry scope names the wrong owner. JC's document bytes are in `ShardApplication::resolved_`: `decode_entry`'s `Command`, or staging reads for a chunked command. They are not the entry payload. `resolved_` lives until the next entry's `effects`, which covers retries and replay. | shard_group.cc:246-290, :323, :330-337; shard_group.h:147-157 | State D1's Entry row and L3 against `resolved_`. | a view kept past apply | |
| N2 | no | gap | this branch | Decoding positions into "one scratch vector" while handing out spans into it leaves the earlier spans dangling when the vector reallocates. | design :176-178 | Reserve an upper bound first (the payload's byte count, since each varint is at least a byte), or bind the spans after the decode. S5's ASan test covers a document whose positions outgrow the first capacity. | a view kept past its storage | |
| N3 | no | gap | this branch | S2's counted bound (prepare at most 25 / 35 per document) includes the `StrataDocument`'s heap allocations until S3 moves them into the region (56 / 53 per document), so it fails at S2's own head. | design :230-231; layers2.txt "StrataDocument build" | Define what the counted mode attributes to the prepare and what to the document, or set S2's bound net of the document. | rerunnable check per step | |
| N4 | no | nit | this branch | S0 takes 21 from the tree and S2 still starts the record at 17. The `finalise_write` record rows (about 6.3 per C-logs document) are F1's, so about 3 per document are counted twice. A3's margin absorbs it. | logs/layers2.txt "record" rows with caller `finalise_write` | Recount S2 from F1's measured rows. | | |
| N5 | no | gap | this branch | The walk layer keeps rows that no decision covers: coroutine frames (`Schema::index` ← `BlockingScheduler::drive`, 2), `_pending_terms` nodes and `take`'s lambdas (about 6 per document). Its node containers (`map_values`, the per-field sets) also free their nodes on `clear()`, so "thread scratch" alone does not end them; they need a flat shape or a pool that is reset. | logs/layers2.txt "schema walk"; handler.cc:3510 | Name the shape for each, or count them in the remainder. | node per element | |
| N6 | no | nit | this branch | Every container growth goes through the region's one lock, about 50 times per document, shared by `width` prepare chores and K encode chores. | design :161-164 | Hand each chore 64 KiB blocks from the region and bump-allocate inside them: one lock per block, not per growth. | | |
| N7 | no | nit | this branch | JC's arrays have no reason to be thread_local, because a group applies serially. A member of `ShardApplication`, as `resolved_` is, ends the thread question. The "refill on every attempt" rule (group.hh:1130) is a contract line without a test. | strata group.hh:1120-1135 | A member arrays object, and a strata test that retries an entry on another thread after that thread applied another group's entry. | | |
| N8 | no | gap | this branch | Order: S4 changes the public types, so the next strata or prospect pin bump in any Xapiand quest breaks the bridge until S5 lands. | CMakeLists.txt:752, :758; design :240-243 | S4 merges to its main only when S5's branch bumps both pins in one commit, and the other quests that bump strata are told. | intermediate states work | |
| N9 | no | nit | this branch | Some named rows have no file in their step: `compress_zstd` per record (0.99) and the command's `CommandBytes` copies (command.h). | logs/layers2.txt; design S3's "the command's copies −2" | Add the files, or move the rows to the remainder. | | |
| N10 | no | nit | this branch | With views, JC no longer interns, so the decode's "term twice" check disappears. Say whether the view decode sets `checked` and keeps that check, or leaves it to prospect's `valid_field`. | src/engine/strata/document.cc:544-551; prospect reader.hh:175-179 | One sentence in D4. | | |

## Answers to the lead's questions

1. The class explains the counts: the node, grown and copy shapes account for every layer the design
   targets, and the rest (about 29 / 40) is named as remainder. D1 ends the class for the document, the
   record and JC once B1 and B3 are fixed. For the walk's node containers it moves the class rather
   than ending it (N5). S3, S5 and S6's expected counts add up. S2's bound cannot be reached at S2 (N3),
   and S0 and S2 overlap by about 3 per document (N4).
2. Views that can outlive their owners:
   1. The region against pending writes that cross batches (B1).
   2. Value-to-key links inside a msgpack block, a cycle rather than a dangling view (B2).
   3. strata's write buffer on a non-inverting index, its buffer hooks, and the logged replay (B3).
   4. `Fields` across `call_script` (B4).
   5. Spans into a growing positions vector (N2).

   JC's real owner is `resolved_`, which outlives each attempt (N1). The strata group refills the
   transaction on every retry (group.hh:1130), and replay takes the same path. Merges and caches touch
   no batch storage.
3. As written, a batch region raises peak memory with the request's size and has no bound by
   mechanism (B1). Scoped to the pending generation and charged by `pend`, it is bounded by
   `PENDING_BYTES` × children per request, with two generations live at most. That sits beside the group
   log's 8 MiB / 32,768 entries per shard. A LogFull's in-turn checkpoint holds one generation, not the
   request.
4. The msgpack contract is ready once B2 is fixed. The strata and prospect contract is not: B3 lists
   what it leaves out. The order is safe only if S4 lands with S5's pin bump (N8).
5. Open questions:
   1. Q1: (a), views as the one public shape, with strata owning what it keeps through its own codec
      (B3). (b) is two shapes; (c) misses A3 on C-wiki.
   2. Q2: (a). It reaches one allocation per map with no schema rewrite. (b) follows only if A6's CPU
      rows ask for it.
   3. Q3: (a), as the lead holds. Background work is not free, and C-wiki needs D5. Take the median of
      three loads, with merges as their own row. indexing-throughput's S7 (no checkpoint per RESTORE)
      changes the merges' cadence, so measure A3 after it lands.
   4. Q4: start the msgpack quest now. Start the strata and prospect quest now on branches, landing as
      N8 says.

## Not run

- No probe jobs: every finding comes from code reading. B2's cycle follows from the aliasing
  semantics and the file:lines given; msgpack's counting test is its probe.
- I did not check indexing-throughput's F1 counts (S0's −28 / −22), which the design leaves to F1's own
  measurement.
- I did not measure the region lock's contention (N6), or peak memory under any scope.
