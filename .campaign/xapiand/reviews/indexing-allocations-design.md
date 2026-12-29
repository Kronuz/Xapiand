# indexing-allocations review: design

Commit: 77707c6b8
Verdict: APPROVE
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

## Re-check 1 (Commit a0cd82315)

Commit: a0cd82315
Verdict: CHANGES

Design text against the code at Xapiand:a0cd82315 (src/ unchanged from fda5726eb), strata be39b21b, prospect
4e676ab, msgpack 38e58a0 and task.hh in .deps. Code reading and the job's `counts-base/{logs,wiki}/layers2.txt`;
no probe jobs. Only B1-B4, the revision's new text and the step counts; settled parts not re-reviewed.

| ID | Status | Blocking | Kind | Evidence | Note |
|---|---|---|---|---|---|
| B1 | open (B5) | yes | defect | design :76, :91-104, :255-262, :282; handler.cc:3483-3497, :3657, :3668, :3673 | Scope closed: one region per pending generation, swapped with `_pending` and `_pending_terms` at :3487-3489 before the first `co_await`, released after `objs.clear()` in the flush chore (:3496). Two live at most holds: `task` is lazy (task.hh:603) and `when_all_awaiter::await_suspend` resumes children in order (task.hh, `when_all`), so apply_pending swaps before pull_round posts a chore, and every apply_pending call is awaited serially. apply_range awaits all its writes (:3440-3478). The peak bound does not yet hold by mechanism: B5. |
| B2 | closed | | | design :154-159, :163-167; msgpack_class.h:590, msgpack_init.h:53-54 | `_key` and table entries borrowed, outside handles own the block, test checks allocations equal frees and kept key and child. `MsgPack(const MsgPack&)` makes a new `Body` (msgpack_ctor.h:167), so a copy never stores an owning alias back inside a block. See N11 for `_parent`. |
| B3 | closed | | | design :212-232; strata index_apply.hh:300-321, command.hh:101-116, :161, index_turns.hh:180-188; prospect reader.hh:231-235, :264-268 | Whole records (including the tombstone and inverting fallback at index_apply.hh:302-306) keep `encode_document` bytes. The hooks only rewrite `field` and `length` in `field_part` headers, so a header copy is enough. Replay's owners `whole` and `r.payload` are named. The core files and callers are in S4's set and tests. The inverter already copies from `const document&` (prospect inverter.hh:26), so views move no cost into it. |
| B4 | closed | | | design :108-120; index.cc:107, :185, :249, :324, :387-402 | `Fields` stays in the frame. Nothing suspends between `index_fields` (:387) and `co_return` (:402). `Schema::update` (update.cc) has no `co_await`. The S2 test covers a resumed scripted prepare. |
| B5 | new | yes | defect | design :76, :191-192, :257-260; handler.cc:3509, :3576-3593, :3609-3634 | `pend` charges `held_bytes` per accepted document and calls that "exactly" the region's bytes, but a monotonic region also keeps bytes no accepted document holds: (1) each chore's partial 64 KiB block per round. A generation spans P / R rounds, so with a fixed small round (S3's own `seams.objects_per_prepare`) that is a block per chore per round, not `width` × B. (2) Stragglers and not-offered schema changes, prepared into the current region, then dropped or prepared again (L1.3). With a schema change in every round, that is up to R − 1 documents' bytes per round while the round accepts as few as one. Either way the region outgrows 2 × (P + R + `width` × B). | `pend` (or the round's accept) charges the region's growth since the last charge, block tails and dropped documents included. That is B1's original fix, and it makes the stated bound hold by construction. A chore hands its block's unused tail back to the region for the next chore, so tails stay at `width` × B and generations do not shrink. Tests, beside S3's: the peak test with `objects_per_prepare = 1`, and with a schema change in every round, both at or under 2 × (P + R + `width` × B). |
| N11 | new | no | gap | design :154-159; msgpack_init.h:516, :625, msgpack_ctor.h:133 | `_parent.lock()` is load-bearing (path updates, root lookup). A nested map whose `Body` sits in its parent's block hands its children a `_parent` taken from its own handle. If that handle is "an alias with no owner", the weak pointer is expired from birth. | State that `_parent` comes from the enclosing block's owning alias (a `weak_ptr` into the block's control block, so still no cycle). msgpack test: modify a value inside a nested map after its first search. |
| N12 | new | no | nit | design :76, :94-95 | Destruction order: `_pending`'s documents and `_pending_terms`' views live in `_region`. | Declare `_region` before `_pending` and `_pending_terms` in handler.h, so it is destroyed last when an indexer dies with writes still pending. |
| N13 | new | no | gap | design :21-29, :297-310; logs/layers2.txt "msgpack tree" | The C-logs margin of 4.4 (C-wiki 8.3) is about the size of known uncertainties: (1) the base run's request path was 3.3 / 10.1 per document above this run's, unattributed. With it, C-logs ends near 57.9 and C-wiki near 92.9, over the bar. (2) 5 `_put`s and 2 `emplace`s per C-logs document land on indexed maps (`_init_map ← _put`, `← emplace`). D2's chained blocks give a map grown past its first block log2(k) + 1 allocations, not the remainder's one. (3) S0 rests on F1's own measurement. | S1: give a map's first block a minimum capacity (for example 8 bodies), so a small map grown by `_put` stays one block. Make the reserves a conditional step S7, named now with its files: the asio post's handler (4.6) and `take`'s frames and lambdas (3.8). It runs if the count after S6 is above 55 / 83. Those rows vary with round and post timing, so S7 also removes most of the run-to-run delta. |
| N14 | new | no | nit | logs/layers2.txt "msgpack tree" | The 19 hash nodes are 5 + 7 + 5 + 2 keys. The 7 nodes and one bucket of `finalise_write`'s map are inside S1's 48, not S0's 14, so S0 removes about 8 more and S1 about 8 fewer than the table says. It is not a double count (the total after S1 is about 1 lower: 4 maps, not 5), and each step's bound is the parent's measured count minus its rows. | Move the 8 from S1's row to S0's. |

Step counts: each cumulative figure follows from its rows (S0 282.0 / 418.0 through S6 54.6 / 82.8; the remainder
sums to 54.5 / 82.5). No double count is left (N14 only moves rows between S0 and S1). S3, S5 and S6 are reachable
as their mechanisms state. S1 and the timing-dependent rows (N13) are where the C-logs margin can go, so S1 needs
the block minimum and S7 needs naming.

Not run: no probes. B5's growth follows from a monotonic region's semantics and handler.cc:3576-3593. S3's peak
test with `objects_per_prepare = 1` is the probe.

## Re-check 2 (Commit 549c15e9a)

Commit: 549c15e9a
Verdict: CHANGES

Design text at Xapiand:549c15e9a against handler.cc/handler.h at the same commit (src/ unchanged). Code reading
only, no jobs. Scope: B5 and N11-N14, and anything revision 2 introduced; settled parts not re-reviewed.

B5's mechanism holds. At each round's start every region block taken so far is charged: the loop charges in
`pend_range` (handler.cc:3641) before it swaps or starts the next round (:3661-3668), and each `apply_run` ends with
`pend_range` and a swap when full (:3685-3686). So a region is below P when a round starts. The round adds at most
R plus one open tail per chore. Returned tails were charged when their block was taken, so nothing is charged twice.
Dropped and re-prepared documents (stragglers, not-offered changes) are charged as growth whether or not the round
accepts anything. With L1.1's swap on an empty `_pending` (:3484), a round that accepts nothing still releases its
region. The 2 × (P + R + `width` × B) bound now holds by construction. The one gap is in the other half of the
account, `pend`'s heap side (B6).

| ID | Status | Blocking | Kind | Evidence | Note |
|---|---|---|---|---|---|
| B5 | closed | | | design :94-97, :102-105, :201-202, :265-280, :299; handler.cc:3484, :3641-3647, :3661-3668, :3685-3686 | As above. S3's peak test covers `objects_per_prepare = 1` and a schema change in every round, and fails with a region per request. |
| B6 | new | yes | defect | design :271-272, :106-107; handler.cc:3090-3097, :3741, :3509 | Revision 2 says `pend` "keeps charging only what lives outside the region (`sizeof(Admitted)` and the body's zone chunk)". But an inline document (L1.4: `prepare_inline` prepares into the heap) also lives outside the region and is pended at :3741. Under that text, an update-by-id stream's pending documents charge no `held_bytes`, so `_pending` can hold P / (`sizeof(Admitted)` + zone chunk) documents of any size. That breaks memory-floor's bound, which the Limits section keeps ("`_pending_bytes` against `pending_bound` is the account"). S3's region-stats test cannot see it. | Text that closes it, at :271-272: "`pend` keeps charging what lives outside the region: `sizeof(Admitted)`, the body's zone chunk and, for a document prepared into the heap (the inline path, L1.4, pended at :3741), its `held_bytes` and term (:3509)". In S3's test cell, add: "a stream of updates of distinct ids (the inline path) keeps `pending_held_bytes()` at or under P plus one document". |
| N11 | closed | | | design :163-168, :175, :297 | `_parent` is a `weak_ptr` taken from the enclosing block's owning alias, so it locks while the block lives, with no cycle. S1's test modifies a nested map after its first search. |
| N12 | closed | | | design :77, :299; handler.h:547-548 | `_region` is declared before `_pending` and `_pending_terms`, so it is destroyed after them. S3 runs an indexer destroyed with writes pending, under ASan. |
| N13 | closed | | | design :156-158, :297, :303, :328-337 | An 8-key minimum first block, with S1's test of 8 `_put`s in one block. S7 is named with its owner, files, rows (8.4 / 9.0) and trigger (above 55 / 83 after S6). The remainder states the three uncertainties. |
| N14 | closed | | | design :296-297, :398 | `finalise_write`'s 8 / 6 (7 / 5 nodes and a bucket) moved to S0: 282 − 8 = 274.0 and 418 − 6 = 412.0. S1: 274 − (36 + 6) = 232.0 and 412 − (27.1 + 8) = 376.9. The remainder sums to 53.5 / 81.5, against S6's 53.6 / 81.8. |

This is the design's last text round. B6 closes with the sentence and the test cell above. Nothing else is open.
A lead can confirm that edit against this row; it needs no further review.

Not run: no probes (none asked). B6 comes from reading :3741 with L1.4. The added S3 test cell is its probe.

## Re-check 3 (Commit 03517404c)

Commit: 03517404c
Verdict: CHANGES

Scope: B6 only. I read the design diff 549c15e9a..03517404c (Limits :271-273, S3 :300, change log :401) against
handler.cc, handler.h and engine/document.h at the same commit. src/ is unchanged in that range. Code reading only, no jobs.

`pend` is the only writer of `_pending` (handler.cc:3512). It is called from two paths:

1. Region path: `pend_range` (:3641-3647, called at :3664 and :3685). Every document in it was prepared in
   `pull_round` by `prepare_plain` (:3584), into the region (D3.1).
2. Heap path: `take_one` at :3741, after `prepare_inline` (:3090-3097, :3736).

The other two inline prepares do not pend. :3689 applies directly (:3691), and :3736 applies at :3751 when the term
is not the key. So no third path admits a heap document, and the heap-path text now charges the document there.

The text half of B6 is closed. The test half is not, and the same review of the allocations shows the rule
"charged exactly once" is not stated for every allocation a pending document holds.

| ID | Status | Blocking | Kind | Class | Regression | Evidence | Note |
|---|---|---|---|---|---|---|---|
| B6 | open (test) | yes | test gap | every allocation a pending document holds is charged exactly once | no | design :300; handler.cc:3509, :3741, :3782-3785 | The new S3 cell ("updates of distinct ids keep `pending_held_bytes()` at or under P plus one document") reads the account it is meant to check. If a heap document went uncharged, `_pending_bytes` would grow more slowly and stay under P, so the test still passes. It cannot fail without the fix. I proposed that cell in re-check 2; it was wrong. A test that fails without the fix asserts the count: "updates of distinct ids whose documents each hold about P / 8 flush by the ninth, so `pending()` (:3775) stays at or under 9". Uncharged, `pending()` grows to about P / (`sizeof(Admitted)` + `MSGPACK_ZONE_CHUNK_SIZE`). |
| B7 | new | yes | defect | the same class | yes: today's `pend` charges the term for every document (:3509) | design :181-187, :271-273, D3.5 :196-197; handler.h:329; handler.cc:2841-2843, :3509; engine/document.h:172-178 | Revision 2 splits a pending document's allocations into "in the region (charged as growth)" and "charged by `pend`". Two allocations are in neither. (a) The term, `std::get<0>` of the prepared tuple (handler.h:329, read at handler.cc:2843). It is a `std::string` outside the region, since D3 moves only `StrataDocument`. Revision 2 charges it on the heap path only, so on the region path, which today's code charges (:3509), it goes uncharged. That is a regression. (b) `engine::Document`'s own `fields_`, `table_` and field names (document.h:172-176), which `held_bytes` counts today. D3.1 copies only `StrataDocument` into the region. S3 touches src/engine/document.{h,cc}, but the design never says whether the wrapper moves. If it stays on the heap, it is uncharged on the region path. If the term moves into the region while `pend` still charges it, it is charged twice. Fix for the class: a table in Limits, one row per allocation of a pended `Admitted` (the `Admitted` itself, term, wrapper, `StrataDocument`, the body's first and later zone chunks, an error's exception), each with where it lives and who charges it. Then one rule: `pend` charges what lives outside the region for every document, plus `held_bytes` when the document's resource is not the current region (the same check L1.5 makes in Debug). Test: in S3's RESTORE runs, at each swap, `pending_held_bytes()` equals the region's taken bytes (region stats) plus pend's outside charge per pending document. It fails on an uncharged term or wrapper and on a double charge. |
| N15 | new | no | note | the same class | no (pre-existing, memory-floor) | handler.cc:3508-3512 | A failed or termless object is pended with no charge, not even `sizeof(Admitted)` or its exception. A stream of failing objects grows `_pending` without bound until the request closes. Charging `sizeof(Admitted)` for every pended object closes it. The class table should give it a row. Owner's or lead's call whether this quest does it. |
| N16 | new | no | note | the same class | no (acknowledged at :3502-3503) | handler.cc:3502-3503 | The body's later zone chunks and its maps' key indexes are uncharged by an explicit comment. The class table should list them as silenced, not leave them unstated. |

Not run: no jobs, no builds. Reading settled every question. B6's test gap and B7 come from :3509 against design
:300 and :181-187; their probes are the count and identity tests above.

## Re-check 4 (Commit 08557247e)

Commit: 08557247e
Verdict: CHANGES

Converge round on the lead's ruling (quest file, Lead 2026-12-24). I read the design diff 03517404c..cefb15630
(08557247e adds only the journal) against handler.cc, handler.h, shard.cc, shard_group.cc, engine/document.h and
engine/strata/{document,shard}.cc at cefb15630. Code reading only, no jobs.

The pend-time account now meets the ruling as a class. The `Admitted` (handler.cc:2831-2845) has `idx`, `obj` (nullopt
when pended, :3512), the tuple (term, `engine::Document`, body), `error`, `changed`, `offers`, `id_floor`; the table has
a row for each, and `StrataDocument::held_bytes` counts `sizeof(*this)` (engine/strata/document.cc:442), so the native
object is in it. `pend`'s callers are the two the rule names: `pend_range` from :3664 and :3685, prepared into the
current region (a document in a swapped region would be charged `held_bytes` again, and L1.5's Debug check names
exactly that case), and `take_one` :3741 after `prepare_inline`. :3689-3691 and :3736/:3749 apply without pending. The
identity test fails on each mutant it names: a double `held_bytes`, the term charged on one path, uncharged failed
objects, and `fields_` left on the heap (for_each_held reports it outside the region, but `pend` skips it because the
document's resource is the region). The count cell does not read the account. Unchanged, eight documents of P/8 to P/7
reach P and flush. In the mutant, each document charges about 8.3 KiB, so `pending()` reaches about 123. D3.5 holds:
index.cc:397 sets the native key to the term at prepare, except for a new id, whose term is `NEW_NUMERIC_KEY`.

The new mechanism, the seal at the swap (L1.5), rests on D3.3's claim that the apply changes a pended document at only
five sites. That claim is false.

| ID | Status | Blocking | Kind | Class | Regression | Evidence | Note |
|---|---|---|---|---|---|---|---|
| B6 | closed | | | every allocation a pending document holds is charged exactly once | no | design S3 (count cell); handler.cc:3741, :3775 | The count cell fails without the heap charge and does not read the account. |
| B7 | closed | | | the same | no | design Limits (class table, `outside`), D3.1; handler.cc:2831-2845, :3505-3513; engine/strata/document.cc:442 | One row per member and allocation. The term is a heap string, charged on both paths, so the region path keeps today's charge. The wrapper is copied into the resource. The identity test's four mutants each break the equality. |
| N15 | closed | | | the same | no | design Limits rows `Admitted`, `error`; `outside` | Every pended object pays `outside`. N17 covers the residue. |
| N16 | closed | | | the same | no | design Limits, "Why the uncharged rows keep the bound" | The row and its reason: the record is charged, and these grow with it by a shape factor that A3's peak-RSS row measures. |
| B8 | new | yes | defect | the apply's changes to a pended document after its swap (the seal's premise) | no (the seal is new) | design D3.3, L1.5; handler.cc:3324, :3328; shard.cc:295, :493, :1088, :1139, :1189 (reached from :1557 with `version_` false), :1100-1105 | D3.3 lists finalise's record (shard.cc:330, :489), the key (:492, strata :961) and the version stamp (strata :963). The apply also writes to the pended document at: `DB_SLOT_SHARDS` in `apply_range` (handler.cc:3324 for a new id, :3328 with more than one shard), its clear in `finalise_write` (shard.cc:295), `DB_SLOT_ID` for an issued id (:493), the stored blobs' `place_stored` record rewrite and its restore on failure (:1088, :1139), and `DB_SLOT_VERSION` cleared by `do_replace` on the slice path (:1189 from :1557). The group-less write (:1100-1105, `database_pool.groups()` null) has no command: `eng.apply(prepared, doc)` reads the document itself, so "the changes go to the command" has nowhere to go there. Not sites: shard_group.cc:375-419 works on a document unserialized from the command, on the heap. As written, each site either asserts on the sealed region in Debug or grows it uncharged in Release. The blob rewrite and finalise's record are each a full record copy. Fix, text only, confirmable by the lead against this row: (a, recommended) D3.3 states the class rule, "the apply never writes to a pended document; each change is an argument of `serialize_into`", lists every site above, and says whether the group-less apply builds a log form and applies from it or prepares onto the heap. The seal test's runs reach a new id, a 2-shard index, a stored blob, a slice replace and a group-less write, with a mutant at :3324 beside finalise's. (b) The seal allows a fixed per-document allowance for small value changes, charged in `outside`, with the record and blob rewrites moved into the command as in (a). |
| N17 | new | no | note | the same | no (today a failed object pays nothing) | design Limits row `error` ("a message past that is uncharged") | Unlike the ruling's other non-charges, this one gives no reason the bound holds: P / 1 KiB failed objects whose messages each run to 100 KiB would hold 100 × P. Charge the measured `what()` (and `context`) where `error` is set. That code runs only on failure, so it costs nothing on the hot path. Or show that prepare messages are capped. |
| N18 | new | no | note | allocations per document (A3) | no | handler.cc:3313, :3320, :3322; design D3.1 | `SliceWrite write;` then `write.doc = std::move(...)` move-assigns into a default-constructed document. `polymorphic_allocator` does not propagate on move assignment, so the pmr `fields_`, `table_` and names are copied element by element onto the heap. That is one allocation per container per document, and B8's :3324 write then lands on the heap copy. D3.1 should say the move keeps the source's resource: construct in place, or a move assignment that adopts the resource. S3's counted mode at the bound shows it. |
| N19 | new | no | note | `_pending_terms` views (D3.5) | no | index.cc:397; design D3.5 | The view is valid only while the native key equals the term. A Debug assert in `pend` (`native.key() == term` or `term == NEW_NUMERIC_KEY`) keeps it so. |

Ruling for the converge: the design is buildable once B8's text lands. The account, its one rule and its tests close
the class the ruling named. B8 is the seal's premise, a site list and one path, and the lead can confirm the edit
against this row without another review. N17-N19 are for the build.

Not run: no jobs, no builds. Reading settled each fact. B8's sites come from grepping the document setters in
handler.cc, shard.cc, shard_group.cc and strata/shard.cc at cefb15630 and tracing each to the pended document. Its
probe is the seal test with the runs and the mutant above.

## Re-check 5 (Commit 7d4eb2b6c)

Commit: 7d4eb2b6c
Verdict: APPROVE

Scoped to B8 and N17-N19 by the lead's ruling (quest file, Lead 2026-12-24, re-check 4). I read the design diff
08557247e..8d1ac9d12 (7d4eb2b6c adds only the journal) against the code at 7d4eb2b6c, whose src/ equals cefb15630's.
Code reading only, no jobs.

My own sweep: every `add_value`, `set_data`, `set_key`, `add_term`, `add_boolean_term`, `add_posting`, `stamp` call in
src/database/*.{h,cc} and src/engine/strata/shard.cc, every function taking an `engine::Document&` or
`StrataDocument&` on the write path, and each one traced from `pend` to the swap's apply. It finds the table's sixteen
sites and one call site the table does not name: the deferred encode's `finalise_write` at shard.cc:1742 (N20). The
remaining hits are not sites. handler.cc:329-334 is `finish_prepared`, called from :499 and :3002 before `pend`. The
apply-side readers are read-only: `fill` (strata/shard.cc:697) calls only the const `group`, `positions_into` and
`values::put(const StrataDocument&)`; `ENGINE_CENSUS_DOCUMENT` takes a `const Document&`; `serialize` is const. The
`Shard::replace_document*` wrappers (shard.cc:2043, :2062) forward the rvalue reference and write nothing.
`Shard::add_document` has no caller, and manager.cc:551 sets the groups.

`DB_SLOT_SHARDS` changes nothing on disk and nothing users see. Its only reader is shard.cc:1216, on the document
being written. `finalise_write` clears it at :295 before any early return, and every path that stores a document
runs `finalise_write` first: `do_add` :1153, `do_replace` :1185, `do_replace_term` :1243 or the deferred encode
:1742, and the group-less prepare through `args.finalise`. So neither a stored document nor a command
(`command_write`, shard_group.cc:111, runs after finalise) carries the slot. The replica apply (shard_group.cc:375-419)
never reads it. Slot 2 is below `DB_SLOT_RESERVED` (utils.h:42), so no user field reaches it.

The new members are sound. `record` and `id_slot` carry exactly what :330/:489/:1088 and :493 write today. `WriteArgs`
carries them across `issue_id`, `stage_blobs` and `prepare` in today's order. `PreparedWrite::key` already receives
the issued key (:1249). The group-less write (shard.cc:1100-1105) from its log form is buildable. The unserialized
document reads as replayed (strata/document.cc:510), but `Shard::apply` reads only `prepared.replayed` (strata/shard.cc:1145)
and `fill` reads the key, record and values that `serialize_into` wrote. The seal test reaches every site class. The
:3324 mutant fails the stored document's "no shards slot" check, whatever slack the document's bytes have, since
:295's clear is gone.

N17: the four `Admitted::error` sites and two resets are complete (handler.cc:3091, :3096, :3581, :3586, :3620, :3630;
the other `error =` sites at :1166, :2874, :3171 and :3377-3385 are locals or `SliceWrite`'s). :3620 and :3630 run
inside `accept`, before the round's `pend_range` (:3664, :3685), so `error_bytes` is set before the object is
charged. N18: `engine::Document` holds a `unique_ptr` (document.h:205), so it is move-only and `subruns`'
reallocation moves; destroy-then-construct covers :3320, :3322 and :3415. N19: index.cc:397 sets the key for every
term except `NEW_NUMERIC_KEY`, so the assert holds. It belongs under `one.prepared`, since a failed object has no
document.

| ID | Status | Blocking | Kind | Class | Regression | Evidence | Note |
|---|---|---|---|---|---|---|---|
| B8 | closed | no | defect | the apply's changes to a pended document after its swap | no | design D3.3 table, S3 seal row; sweep above | Rule stated, sites listed, the group-less path carries its changes in the log form, and the seal runs reach every class with the :3324 mutant. Residue in N20 and N21. |
| N17 | closed | no | note | every allocation a pending document holds is charged exactly once | no | design Limits row `error`; handler.cc:3091-3096, :3581-3630, :3664 | All sites go through `fail`, set before `pend`. The identity test's 10 B to 100 KiB messages measure it. |
| N18 | closed | no | note | allocations per document (A3) | no | design D3.1; document.h:205; handler.cc:3313-3322, :3415 | Move assignment adopts the source's resource. S3's counted mode at those lines shows it. |
| N19 | closed | no | note | `_pending_terms` views (D3.5) | no | design D3.5; index.cc:396-398 | Guard the assert with `one.prepared` (failed objects). |
| N20 | new | no | note | the same as B8 | no | shard.cc:1692, :1741-1745, :1088 | The deferred encode runs `finalise_write` after `prepare`, so "`prepare` moves the result into the `PreparedWrite`" does not cover it. There it must read `one.write.prepared.record` when set, which holds `stage_blobs`' placed record (a RESTORE can carry an inline stored blob: :1745 moves its blobs into the command). It must also write its result back there. If it read `doc.get_data()`, the blob's locators would be lost. Test: run the seal test's stored-blob case as a RESTORE through the deferred path (`seam_finalise_in_prepare` off), with the stored-record check. Add :1742 to D3.3's table. |
| N21 | new | no | note | the same as B8 | no | handler.cc:2212; shard.cc:2054 | The ":1189" row's "reached by" column also needs the serial path's replace of an existing id in a sharded index (`replace_document_term` to `replace_document` to `do_replace`). The site is already in the table; only the route is missing. |

Ruling: APPROVE. The design is buildable. B8's rule holds at every write site the sweep finds. N20's call site needs
a sentence and the S3 run named above, and N21 needs a cell. A test settles each, so neither blocks.

Not run: no jobs, no builds. The sweep is the grep and trace described above at 7d4eb2b6c. N20's probe is the
deferred-path stored-blob seal run.

## Design check: converge ruling (Commit 6d781160e)

Commit: 6d781160e
Verdict: CHANGES

Scoped to the lead's converge ruling (quest file, Lead 2026-12-24, converge), the design's Steps and Build order, the
perf doc's "S3", the journal, and the S3 diff ae23878c6..f26cd00ee (src/ at 6d781160e equals f26cd00ee's). Code
reading only, no jobs or builds.

Q1, stages or a loop: stages. The S2 rounds changed three different things: the bound's rule (design rows, then the
rows as the cells hold them), the scripted cell's driver (fad1a76b1, a test-only fix), and reruns at the head. None
of them re-fixed S2's code. S3 is one build of a new mechanism (pmr documents, the thread builder, flat values, the
Region) with one round of rulings. So no code mechanism loops. One rule did repeat: each step's counted bound was
re-ruled at S2 ("as the cells hold it") and again at S3 ("measured plus one"). That is N23.

Q2, the S3 rulings. The C-logs bound of 71.0 / 72.2 is safe as a ratchet: the heap-document mutant still fails it
(107 against 71). The 6.0 / 2.1 strings are recorded with a named owner (S5's files include strata/shard.cc and
values.h), so the 5x outcome is not quietly weakened. It does leave A3's C-logs margin, 5.4 after S6, depending on
S5 removing all 6.0 (54 + 6 = 60 > 59.0), which the Steps table does not yet show (N22).
The D3.3 interim is memory-safe as stated. Every apply-time write ends inside `apply_range` (handler.cc:3601-3603).
`SliceWrite::doc` lives in `subruns`, inside `apply_range`. The deferred path keeps only a `PreparedWrite` and blobs
(shard.cc:336-340, :1113-1114). `fill` copies (strata/shard.cc:733-745). `command_write` serializes into its own
bytes (shard_group.cc:125-126). So nothing that holds region storage outlives `objs.clear()`; region.reset()
(handler.cc:3609-3612) frees the region at the same point master freed the heap documents. The "few small strings"
wording understates the cost (N24), and the interim makes S3's peak bound untrue (B1).

Q3, Region lifetime: one hole (B2). Rotation at the swap is sound because `when_all` resumes its children in argument
order (task/sync.hh:452-457), so apply_pending rotates before pull_round reads `_region` (:3692). Stragglers are dropped
after every `accept` (:3789-3800, :3816), after the round's chores have joined. The growth charge in pend_range
(:3772-3775) runs with no rotation between a round and its charge. Applies on another thread fall to the locked
shared span, because `do_allocate` matches the lease to its own region.

| ID | Status | Blocking | Kind | Class | Regression | Evidence | Note |
|---|---|---|---|---|---|---|---|
| B1 | new | yes | design | S3's stage proof: the charging rule's identity and the regions' peak | no | journal Next 2; design Steps S3 row; handler.cc pend (`outside` without `error_bytes`) | The ruling closes S3 at jobs ff0d55..0007e8 and lists only S4, S5 and S1 as remaining. The journal's Next 2 says S3's peak test, the charge's identity at each swap, the count cell, N17's `Admitted::fail` (`error_bytes`) and the move's no-allocation count were not built, and no ruling moves them. The identity test and the count cell are the round-3 converge ruling's own test (owner rule V5). Fix: the Build order names them as S3's remaining rows, built before S3's review, or moves each by ruling with its interim stated. The peak test must also state its bound under the D3.3 interim (N24's record bytes), or move to S5 with D3.3. |
| B2 | new | yes | defect | a region outlives every object that points into it (N12's class) | yes (new in S3) | handler.cc:3596-3597, :3609-3612 | `objs` is declared before `region`, so an unwind that skips the flush chore destroys the Region (its blocks, and the resource the documents point to) before `objs`' documents. Two such paths: a throw from `chores.run` before it runs `fn` (its frame or `std::function`), or a frame destroyed while suspended. Then the destructors walk freed blocks and call `deallocate` on a deleted resource. Fix: take `region` first, then `objs`. Fails-without test: a Chores seam whose flush `run` throws before calling `fn`, with writes pending, under ASan. A heap-use-after-free without the reorder. |
| N22 | new | no | note | one source per step's rows | no | design Steps S3 and S5 rows; Build order 1-2 | The Steps table still gives S3 D3.3's files, its seal test and the record rows. S5's row omits the 6.0 / 2.1 strings, D3.3 and the seal test. Each step's bound is written from its row, so move them in the table; leave the Build order to say only why. |
| N23 | new | no | note | the step bound's rule | no | perf doc "S2", "S3"; design Steps intro | The rule was re-ruled at each stage. Write the one rule the next steps use (measured plus one, with the design rows recorded beside it), so S4 and S5 don't re-rule it. |
| N24 | new | no | note | the interim's uncharged growth | no | shard.cc:330 (`finalise_write`'s `set_data`), :1088 (`place_stored`); Region `do_deallocate` no-op | These are whole records, not "a few small strings": each document's record is copied again into the rotated region, and the old copy is not freed. During the apply, a region grows by up to its generation's record bytes, uncharged. That memory is bounded and freed after `objs.clear()`. Correct the Build order's wording. |
| N25 | new | no | note | the rotation's ordering | no | handler.cc:3811; task/sync.hh:452-457 | Correctness rests on the argument order of `when_all` (s3-mutant-overlap catches a swap). Rotating before `when_all` would make it local. |
| N26 | new | no | note | crediting allocation counts per step | no | design D3.3 (record becomes a heap `PreparedWrite::record`) | Until S5, the apply's writes are region bumps, not mallocs, so a server count at S3 is lower than the end state for those rows. Don't credit them to S3. A3 at the landed head is unaffected. |

Ruling: CHANGES. The rounds are stages, and both S3 rulings are safe and recorded. But the ruling closes S3 without
the stage's charge-identity, count-cell, peak and `error_bytes` proofs, built or ruled (B1). The Region also has one
destruction-order hole on the unwind path (B2), which is the reorder of two lines plus an ASan test.

Not run: no jobs, no builds. B2 has no probe yet. Its probe is the throwing-Chores ASan cell above, the same shape as
s3-mutant-n12's job 261224-120331-6b3062. The S3 jobs ff0d55..0007e8 were still queued at review time.

## Re-check: S1 under D227 (Revision 5)

Commit: 2015f52d2
Verdict: CHANGES
Date: 2026-12-24

Scope: docs/design/indexing-allocations.md D2, L4, the Steps row S1, the Limits rows that cite D2, and Revision 5,
against the candidate msgpack:d742bf3 (on main 38e58a0) and its note map-ownership.md at msgpack:a1e93c8. Probes
under .scratch/xapiand/review-indexing-allocations-s1/ (README lists them).

Evidence I relied on: the bake-off's final-head probes at d742bf3 (job 261223-204448-d0a257: every lifetime case
under ASan+UBSan exits as main's, D1-D3 under ASan, D4 under TSan, the 40-seed trace identical to main's; d4k
segfaults on main too, main's hazard) and its suite (261223-204449-1674b3).

Q1, the links. Every link owns or is weak, and no cycle keeps a dropped map alive:

| Link | Owner of the target | Kind |
|---|---|---|
| Table entry's key and value `MsgPack` | the entry (the map's `PoolIndex`); the body lives in its control block in the map's pool | strong, down |
| A value's `_key` | the value body; the key body in the same pool | strong, sideways to a key that owns nothing |
| `_parent` | nobody: `weak_ptr` | weak; pins only the parent's control block memory |
| `_zone` | every body over the tree | strong; a zone holds objects, never a body |
| `_obj`, the table's `string_view` keys | the zone, which `_zone` keeps | borrowed from an owned zone, as on main |
| The table's allocator (`PoolIndex`, msgpack_class.h:769) | `_held`, given back by `release()` (:646) after the table's nodes go | count |
| Each pooled allocation (control block, node, bucket array, extracted node handle) | `_live`, taken in `allocate`, given back in `deallocate` (:693) | count |
| Free-list and stranded chunk memory | the pool only | raw, unreferenced by any body |

The pool is destroyed exactly once, under its lock, at `!_held && _live == 0`; it owns only chunks. A `MsgPack&`
from `at`/`operator[]`/iteration is the entry's own `MsgPack`, valid while the entry is, as on main; a copied key or
child is a deep copy (msgpack_ctor.h:167-171); a moved-out part holds its control block, hence a pool count, and
its `_zone`. The only path where a table could take another pool is the first-key assignment at msgpack_init.h:56,
from an allocator with no pool, so no hold is lost. One consequence the doc understates is N28.

Q2, counts in Xapiand's own load. Request path is the total less the merges row (checkpoint timing; C-wiki's
merges moved 58.95 to 79.77 between the pin and pool runs).

| Load (Xapiand, msgpack) | C-logs total / request / msgpack tree | C-wiki total / request / msgpack tree | Job |
|---|---|---|---|
| 2015f52d2, pin 1e9aaaf | 176.96 / 166.06 / 50.11 | 306.29 / 247.34 / 45.12 | 261224-162540-460cb3 |
| 2015f52d2, main 38e58a0 | 174.26 / 163.11 / 48.11 | 333.31 / 244.59 / 43.14 | 261224-162545-6acabe |
| 2015f52d2, pool d742bf3 | 136.21 / 124.95 / 10.06 | 296.19 / 216.42 / 15.06 | 261224-162542-98ea5b |
| 2015f52d2, pin (RSS run) | 177.18 / 166.07 | 333.35 / 247.72 | 261224-163157-4ad800 |
| 2015f52d2, pool (RSS run) | 135.26 / 125.02 | 305.34 / 216.52 | 261224-163159-2d22a0 |
| 221d6d0, pool d742bf3 | 232.29 / msgpack 11.07 | 399.98 / msgpack 16.10 | 261224-163046-24f02b |
| 221d6d0, block 6939e30 (bake-off) | 232.02 / msgpack 11.07 | 402.67 / msgpack 16.10 | 261223-215710-80857a |
| 221d6d0, main 38e58a0 (bake-off) | 302.22 / msgpack 70.10 | 443.07 / msgpack 59.17 | 261223-215659-6e4e63 |

Counted cells at 2015f52d2 (prepare / take): pin 70.04 / 71.16 and 54.33 / 55.55 (261224-162510-f06ed1); pool
26.04 / 27.26 and 23.31 / 24.69 (261224-162513-4a812d), all 29 checks passing. So the pool removes 41.1 / 30.9 per
document from the request path, against D2's index row of 36 / 27.1, and it equals the block model on the bake-off's
Xapiand commit (232.29 against 232.02; msgpack tree identical). The pool's own count is `_init_map + 181`
(`Pool::create`), one per map's first search. The scalar zones are still there (`Body::Body`'s `make_shared`, 4 / 6
per document in the pool run): D2.3 is not in d742bf3 (N27). With it, S1 lands at or under its row; S1's row, the
later rows and A3's margins (5.4 / 9.3) stand.

Q3, costs. Same-window light pairs show no CPU or RSS loss at Xapiand's load: CPU-s per 1,000 documents
0.1499 to 0.1436 and 0.338 to 0.3332 (460cb3 against 98ea5b), 0.1446 to 0.1184 and 0.28 to 0.3198 (the RSS pair).
Peak server RSS, two server processes per corpus: pin 431 / 478 MiB, pool 425 / 459 MiB (rss_load.sh; differences
inside the run-to-run spread). The cross-day 221d6d0 run (0.2601 / 0.4531 against the block model's 0.2079 / 0.3191)
ran on a loaded host at light and is not a CPU comparison. So A3's peak RSS row and A6 are not at visible risk; the
doc's "below the noise" is an inference from the block model's run and should cite a measurement (N29).

Q4, tests. Test 2's mutant (the pool destroyed at the table's release, ignoring `_live`) turns a kept part's read
into a heap-use-after-free under ASan, and test 3's (the hold never given back) breaks allocations equal frees: they
catch a link that stops owning and a leak at drop. Neither catches B1, which frees everything at drop.

| ID | Blocking | Kind | Where | Finding | Evidence | Class | Regression |
|---|---|---|---|---|---|---|---|
| B1 | yes | defect | msgpack:d742bf3 msgpack_init.h:61, msgpack_class.h:691-693; design D2.1; map-ownership.md:138-140 | A live map's pool grows without bound. Each re-index rehashes to `bit_ceil(capacity)`, which shrinks the bucket array when the map was cleared (an overwrite through `put`, msgpack_modify.h:378; `_deinitialize`, msgpack_init.h:230; an array element after an erase). `deallocate` never reuses an array (`single` only), so every shrink-then-grow cycle strands the old array in a chunk and chains new chunks. "Bounded: rehashes double" and "index memory stays at its peak" are false. Introduced: this branch (the candidate); main frees its buckets. Fix: D2.1 states that the index never shrinks its buckets (rehash only when `bit_ceil(capacity) > bucket_count()`), or that arrays go on the size lists. S1's tests add a case: a long-lived map's value overwritten with maps of alternating sizes, indexed each time, live bytes flat over N cycles. It fails at d742bf3. | job 261224-162908-08eab6 (probe_rehash.sh): pool +4,648 B per cycle at 512 keys, +37,183 at 4,096 keys, 9.8 MB / 78 MB live after 2,000 cycles; main flat at 0.30 MB / 2.39 MB; both free everything at drop | a pool's memory is bounded by its map's peak | "" |
| N27 | no | gap | design D2 intro, D2.3, Steps S1 | D2 presents its three items as candidate (b) at d742bf3, but D2.3 (a scalar without a zone) is not in it: `Body(T&&)` still makes a zone. The scalar row (6.0 / 8.0; 4 / 6 visible in the pool run) is new S1 work. Say so in D2 and in S1's row. | `git diff 38e58a0 d742bf3`; 98ea5b's layers (`make_shared <- MsgPack::Body::Body`) | one source per step's rows | "" |
| N28 | no | gap | design D2.2 ("the chunk lives exactly as long as the map or any part of it"), Costs | A kept part's `_parent` pins its parent's control block, which lives in the grandparent map's pool (NewEntry, msgpack_init.h:70). So a held part keeps two pools' chunk chains, its map's and its grandparent's, not "its map's whole chunk". This is memory only, bounded by the holder. State it. | msgpack_init.h:70; Pool `_live` counts the control block until its weak count drops | held memory per part | "" |
| N29 | no | gap | design D2 Costs | Cite Xapiand-load numbers in place of the inference: the counts above, the same-window CPU pairs, the peak RSS pairs. A6's number needs a strict interleaved A/B at S1's head. | jobs above | measured, not argued | "" |
| N30 | no | nit | design "The remainder" ("one block per indexed map", "S1's 8-key first block"), Decisions Q2 (a) | Revision 5 corrects these by an errata sentence ("reads 'pool chunk'"). Edit the text in place. | design lines 500, 517, 539 | one source | "" |
| N31 | no | gap | design D2 alternatives | The exact first chunk (`MSGPACK_POOL_MIN_KEYS=1`: 20,000 / 12,576 bytes held per document, one more allocation per C-wiki document, map-ownership.md:62) is the lever if A3's peak RSS row tightens. List it. | map-ownership.md:62 | held memory per part | "" |
| N32 | no | nit | design D2 test 2 | The mutant is `Pool::release()` destroying regardless of `_live` (msgpack_class.h:646), not `deallocate`. | msgpack_class.h:646-655 | test names | "" |

Ruling: CHANGES. D227's shape holds. Every link owns or is weak, nothing a user holds dangles beyond main's own
hazards, and Xapiand's load confirms the count (equal to the block model; S1's row holds once D2.3 is built) with no
visible CPU or RSS cost. One probe fails: a live map's pool grows by a bucket array per shrink-and-grow re-index (B1).
Its fix is one condition in `_init_map` plus a counting case with a fails-without at d742bf3. The design names both.

Not run: the five S1 tests themselves (not built yet; S1's quest). No strict CPU A/B. Peak RSS is sampled by `ps` at
0.2 s, not `time -l`. Jobs 261224-162503-197826, 261224-162506-45e47f and 261224-162508-52fc79 were my first
submissions without the harness's CH ref: they failed or were cancelled, are superseded by 460cb3, 98ea5b and 6acabe,
and are evidence for nothing.

## Design check: the converge ruling's code (Commit 2e2ceb9e8)

Commit: 2e2ceb9e8
Verdict: CHANGES
Date: 2026-12-25

Scope: the 2026-12-25 converge ruling (quest file, Decisions) and the architect's sections 3-4
(reviews/indexing-allocations-architecture.md), against the code at Xapiand:70923f3aa (2e2ceb9e8 adds only journal
commits). Read: engine/document.{h,cc}, engine/strata/document.{h,cc}, handler.cc:3040-3160 (Region) and
:3455-3680 (apply, seal), shard.cc:1210-1252, tests/test_indexing_restructure_region.cc:440-660,
tests/test_indexing_restructure_a3.py, the closing_profile and sites scripts it runs, the mutant diffs, and the
job records named below. One probe, under .scratch/xapiand/review-indexing-allocations-design/ in the worktree.

Evidence I relied on, read from the job records and their outputs: A3 proof 261225-163659-fa7a05 (tagged A3; every
load `ok`, 200,000 / 50,000 documents indexed) and its fails-without 261225-163825-10dfbf at mutant 803808752
(CMakeLists.txt's two pins only, parent 122c88325); guard mutants 261225-192720-532263, 261225-192725-310a2a and
261225-163737-fe8a45 (each one added line of `set_data` on the pended document, all exit 134); the Debug and ASan
seal runs 261225-192730-254f0e and 261225-192733-a8587a ("2 shards placed of 2 ... 120 on the serial path");
CI 51858408873 at 122c88325, all six jobs green, async_check included. `git diff 122c88325 70923f3aa` touches only
tests/test_indexing_restructure_region.cc, so fa7a05, 10dfbf and the CI run stand for the head's production code.

Q1, the seal guard. Every named mutator asserts: `Document::field` and `clear` (document.cc:81, document.h:206);
`StrataDocument::add_term` (and `add_boolean_term` through it), `set_key`, `add_posting`, `clear`, `add_value`,
`set_data`, `unserialize_from`, `stamp` (strata/document.cc:381, :400, :408, :471, :490, :516, :681;
strata/document.h:160). The seal is set on every `objs` entry right after `region->seal()` (handler.cc:3649-3656),
before `apply_range` (:3663). Two mutators do not assert, and the probe shows both (B9): `Document::operator=`
(document.h:183-189) replaces a sealed document, and `StrataDocument`'s defaulted move assignment
(strata/document.h:103) copies `Native::sealed_` from its source through Native's implicit copy assignment
(document.h:115-172 declares none), so a sealed native comes out writable and then takes `set_data`. Every move
assignment in the apply today targets an unsealed or moved-from document (handler.cc:3469 and :3471 into a fresh
`SliceWrite`, :3564 into the slot the move emptied), so the rule holds in the code; the guard does not hold it.
The seal runs' shape: the 2-shard runs now prove theirs (`placed == shards`, `serial == 120`,
region.cc:617-618). The 1-shard runs check `serial == 0`, which a fallback to `apply_serial` (handler.cc:3600,
`parallel` false) also gives, so they do not prove they took the slice; 310a2a's abort shows they do at this commit
(N34). The group-less write and the failed push are still in the design's seal list (design :489) with no run (N35).

Q2, the A3 proof is honest. It counts every allocation count_interpose records between the reset after the server
starts and the dump when the match-all count reaches the documents sent (closing_profile.py:215, :205),
summed over all sites (sites_all.py:73), divided by the corpus size: the same window, interposer and total as the
base 295.2 / 455.3 (sites.py:36 on 822810's counts). Three loads, each a fresh plain server for RSS then a fresh
counted one; the median of the three totals; merges as their own row. Bars: 295.2 / 5 = 59.04, written 59.0
(stricter); 455.3 / 5 = 91.06, written 91.1 (looser by 0.04, no effect at 83.57; N37). The must-fail differs by the
two pins only and fails at 90.77 / 125.18. One gap: the script never reads the loads' `ok` (loadtest.py:385), so a
load that loses documents divides fewer allocations by the full corpus and passes (N36); every load in fa7a05 was
`ok`.

Q3, memory. The bound is the ruled mechanism, not fitted: with R = 0 it is still master + 66 MiB, so R_FACTOR's 4
(an assumed ratio, not the measured largest round the design names) decides nothing. It is not a sound regression
check, though. Master pends heap documents under the same P (pend keeps master's charge) and overlaps the apply the
same way, so the regions replace memory master already held: the delta they can add is the tails and the round's
overshoot, about 2 x (R + width x B) per indexer, not 2 x (P + R + width x B). The P term gives 64 MiB of allowance
to anything. A principled check bounds the delta by what the new mechanisms hold: the regions' peak minus master's
pending peak (both measurable: `Region::peak_bytes`, `pending_held_bytes()`), plus S1's pool chunks, or failing a
server stat, 2 x (R + width x B) x indexers with R measured. With R as the script takes it that is 6.3 MiB on
C-logs (delta -1.7 MiB: passes) and 46.6 MiB on C-wiki (delta +50.0 MiB: fails). The wiki rise comes with the pins:
at the old pins the same run reads +11.0 MiB (10dfbf: 423,596 against 412,308 KiB), at the new +50.0 (fa7a05:
456,212 against 405,032), against a master spread of 16 MiB. So about 40 MiB of peak RSS per C-wiki load arrives
with msgpack c3a7b36's pool or prospect 00012a9, not with this quest's regions (N38).

Q4, the allowlist. True at each line: :3067 (`~Lease`, a tail pushed on `tails_`), :3119 (a lease's refill: `take`
walks the returned tails or `block` takes 64 KiB, or a block of the allocation's size), :3130 (the shared span, the
same), :3145 (`release`, frees every block). Each is a plain function body with no `co_await`; the only work is
pointer bumps, a vector push or erase and `operator new`/`delete`, no I/O. `release` runs in the flush chore
(handler.cc:3668-3672). The anchor matches exactly those four; async_check passed at 122c88325 with `lock_shard` at
24, and handler.cc is unchanged since.

Q5, the ruling's conditions. (1) S6's jobs: 565371 never ran ("slot moved", exit 125); ASan reran at the same code
as 2577bf and a8587a, both passed, and d29f39 and 2dbf0e passed. The journal's S6 row still lists 565371 as pending
(N39). (2) Met: fa7a05 is tagged A3 and fails at the pins; counts_all.sh's 561b50 and b99835 still sit in the
journal's A3 rows as measurements (N39). (3) Not met: B9. (4) CI at the head's push (51877429255, 4e1eeffb5) is not
green yet: "Build + unit + smoke" stopped on a runner shutdown (exit 143, "The runner has received a shutdown
signal") and the ASan unit tests were still running at 02:27 UTC; CI at 122c88325 was green on the same production
code. A rerun settles it; not a design finding. (5) The correctness lens is the lead's (status: not accepted).

| ID | Blocking | Kind | Introduced | Finding | Probe | Class | Regression |
|---|---|---|---|---|---|---|---|
| B9 | yes | defect | this branch | D3.3's guard does not see an assignment into a pended document. `Document::operator=(Document&&)` (src/engine/document.h:183-189) destroys and rebuilds a sealed document with no assert; `StrataDocument::operator=(StrataDocument&&) = default` (src/engine/strata/document.h:103) runs `Native`'s implicit copy assignment, which copies `sealed_` from the source (document.h:115-172), so it unseals the target and later mutators pass. The ruling's condition (3) asks every mutator to assert. Fix: `Native` declares its copy and move assignment to keep the target's seal and assert `writable()`; `Document::operator=` asserts `moved_from() \|\| native_->writable()` before it destroys. The apply's three move assignments (handler.cc:3469, :3471, :3564) target unsealed or moved-from documents and pass. Test: the probe's cells (a) and (b) as test_engine_document cases, each a forked child that must end on SIGABRT in Debug, failing without the fix; the Debug seal runs (254f0e's command) stay green with the new asserts. | 261225-203034-e47004 (seal_assign.sh): control aborts; (a) "data 'another record', writable 1", no abort; (b) "writable 1", then "set_data then wrote 'written after the seal'", no abort; "FAIL: 1 of 3 cases abort" | D3.3: the apply never writes to a pended document (the guard's mutators) | the converge round's guard, 122c88325 |
| N33 | no | nit | this branch | `Document::Native`'s comment says "a move carries the seal with the native"; true for `Document`'s move (the pointer moves) and `StrataDocument`'s move constructor (`Native`'s copy constructor), false for its move assignment (B9). State the rule the fix makes. | document.h:140-141 | D3.3's guard | "" |
| N34 | no | gap | this branch | The 1-shard seal runs do not prove they took the slice: `serial == 0` holds as well when the apply falls back to `apply_serial` (handler.cc:3600), which skips the 1-shard placement (:3324's row) and the slice replace (:1189 via :1557). Check `DocIndexer::stats.largest_range > 0` (or a slice-write count) in `seal_run`. Today 310a2a's abort shows the slice ran. | region.cc:617-618; handler.cc:3600-3602 | a seal run reaches the path its shard count names | "" |
| N35 | no | gap | this branch | The design's seal list still names a group-less write and a failed push (design :489); no seal run reaches either (the region test's node has groups). The correctness review's N1 is still open. Either add the runs or edit the list; the guard now covers any path a sealed document reaches. | design :489; region.cc:76-130 | D3.3 | "" |
| N36 | no | gap | this branch | The A3 job passes a load that loses documents: it never reads summary.json's `ok` (`not failures and got == docs`, loadtest.py:385) and divides by the corpus size. Fail when any load's `ok` is false or its `docs` differs from the corpus. | tests/test_indexing_restructure_a3.py:181-189 | A3's proof can fail | "" |
| N37 | no | nit | this branch | C-wiki's bar is 91.06 (455.3 / 5), written 91.1. Write 91.06, or state the rounding. | tests/test_indexing_restructure_a3.py:54 | A3's bar | "" |
| N38 | no | gap | this branch | Peak RSS per C-wiki load rises 50 MiB (12%) at the head, 40 MiB of it with the msgpack and prospect pins. The ruled bound absorbs it because its P term counts the regions as new memory, which master already held on the heap. The owner's call: keep the ruled bound, or adopt the delta bound above (it fails C-wiki today) and attribute the 40 MiB per pin first (a plain RSS load at each pin alone), as a hunt row or before landing. | fa7a05 and 10dfbf a3.txt | memory beside master's | "" |
| N39 | no | nit | this branch | The journal's Evidence rows still list 565371 as pending (it never ran) and keep counts_all.sh's 561b50 and b99835 in A3 rows. Move them below the table as examined, not evidence, as the ruling's condition (2) says. | journal at 2e2ceb9e8, "A3, fix round", "A3, S6 pin bump" | one source of evidence | "" |

Ruling: CHANGES. The proof of A3 is honest and fails where it should, the allowlist is true, and the guard kills
every mutant the ruling names. But condition (3) asks every mutator of `engine::Document` and `StrataDocument` to
assert, and the move assignments do not: one replaces a pended document silently, the other clears its seal (B9).
The fix is two asserts and a seal-preserving assignment in `Native`, with two death cells that fail without it.

Not run: no build of the fix. I did not rerun the A3 loads, the seal runs or the suite (their records at this code
are above). 261225-202842-ed1f1c was my first probe submission, whose script parsed the link line as the compile
line; it ran nothing and is evidence for nothing (its rerun is e47004). CI 51877429255 was still running at review
time.

## Re-check: B9 (Commit 16d21eb5b)

Commit: 16d21eb5b
Verdict: APPROVE
Date: 2026-12-25

Scope: `git diff 2e2ceb9e8 16d21eb5b -- src tests docs` (16d21eb5b's code equals ed4735726 and 1d76670e6; the
range adds 7ae688174, a master merge whose src/tests delta is the B9 commit's alone), the journal's lifecycle table
and its B9 ruling, and the job records below. Two probes at 16d21eb5b, under .scratch/xapiand/review-indexing-allocations-design/
in the worktree (seal_assign.sh, B9's probe unchanged; seal_follow.sh, the class).

Evidence I relied on, read from the records at 1d76670e6: death cells 261225-204359-75e669 ("OK: 8167 checks
passed", every cell's "Assertion failed" line printed); their fails-without 261225-204403-2d93aa at
Xapiand:a5d52dbfb (parent ed4735726, only src/engine/document.h reverted): FAIL at test_engine_document.cc:324, :325,
:337, :339, :351, :361, the assignment and move cells, the member cells still aborting; Debug guard
261225-204355-a223b2 and ASan 261225-204357-6f795d (all four seal runs "largest parallel range 50", placed == shards,
serial 0 / 120); A3 261225-204406-5924b2 "A3: PASS" (47.56 / 59.0, 82.91 / 91.06) and its must-fail
261225-204410-9237f4 "A3: FAIL" (90.71, 125.38) at a3-without-pins-2; suite
261225-204412-6c7121 exit 0.

Q1, B9 as a class. The rule lives in one place, `Native`'s four special members (document.h:170-189): a move
constructor takes the source's seal and clears it, a copy constructor starts unsealed, both assignments assert
`writable()` on the target before anything moves, the move one then takes the seal. `StrataDocument`'s defaulted
move assignment (strata/document.h:104) assigns its base first, so the assert fires before any member moves (probe
h: "Assertion failed: (writable()), function operator=, file document.h, line 179"). `Document::operator=` asserts
`moved_from() || native_->writable()` before it destroys (document.h:206). Every row of the lifecycle table that can
write a sealed document asserts: rows 5, 19, 20, 26 by the new asserts, rows 10-13 and 28-30 by the mutators' (the
cells' lines: document.cc:81, :381, :400, :408, :471, :490, :516, :681; strata/document.h:161; document.h:229); rows 4, 8, 17, 18,
24, 25 write nothing. No other `Native` subclass exists (strata/document.h:95 is the only one), StrataDocument's
copy assignment is implicitly deleted by its declared move, and src has no native-level move at all (the only
`std::move` of a native is the `NativePtr` at document.h:199), so the Native rows serve the tests and any future
caller. The rule is sound: the target-side assert makes "keep the target's seal" and "take the source's" differ
only for a sealed source into an unsealed target, and there the contents are the pended ones, so their seal must
come along. B9's probe rerun at the head, 261225-215613-36ef9d: "OK: 3 of 3 cases abort". The class probe,
261225-215614-e87c4d: every carried seal aborts on the next write (c: Document move assignment into an unsealed
target; d: the same at Native level; e: `std::swap` of a sealed and an unsealed StrataDocument; f: two moves, then
`clear`; g: a sealed self move assignment; h: an unsealed source into a sealed native), and the relocations stay
legal (i: assignment into the moved-from slot, as handler.cc:3564 does; j: a moved-from native written; k: a copy
written): "OK: 0 wrong". The apply's three move assignments (handler.cc:3469, :3471, :3564, unchanged) pass the new
assert in a223b2 and 6f795d.

Q2, the ruling against "keep the target's seal". The contributor is right, and my fix text in B9 was wrong: with
the target asserted unsealed, keeping its seal would leave pended contents moved by assignment unsealed (probe c
and d's shape). An unsealed source into a sealed target cannot drop a seal any more: it aborts at both levels
(cells :324, :325; probes a, b, h). Unsealing a move's source is safe: the source then holds none of the pended
contents (its containers moved with their allocator), and a write that grows it allocates from the sealed region,
which asserts on its own (design :109).

Q3, the notes.

| ID | Status | Where |
|---|---|---|
| B9 | closed | document.h:170-189 (Native's members), :206 (Document's assignment); cells test_engine_document.cc:322-361, failing without at 2d93aa; probes 36ef9d, e87c4d |
| N33 | closed | document.h:140-142 states the rule; strata/document.h:102 points to it |
| N34 | closed | test_indexing_restructure_region.cc:614, :620: `largest_range` is reset by `stats.reset()` (:605) and set only past the `!parallel` fallback (handler.cc:3600-3606); a223b2 prints 50 for each run |
| N35 | closed | design :491: the failed push and the group-less write named as having no run, held by the guard |
| N36 | closed | test_indexing_restructure_a3.py:131-141, :199, :204: each head and master load fails unless every run in its summary.json (closing_profile.py:362-372's rows) is `ok` with the corpus's documents; no fails-without (non-blocking) |
| N37 | closed | test_indexing_restructure_a3.py:56; design :17, :528, :555, :563; perf doc :171 |
| N38 | open, the owner's | 5924b2: wiki head median 435,712 KiB against master's 421,296 (+14.1 MiB), master's three loads spanning 19.7 MiB; fa7a05 read +50.0. The 40 MiB I attributed to the pins is within load-to-load spread, so the per-pin attribution should come before any delta bound |
| N39 | closed | journal "Examined, not evidence (N39)": 565371, 561b50, b99835 below the table |

Q4, the ruling's conditions. (1) and (2) hold at 1d76670e6 (records above). (3) holds: every mutator and every
assignment asserts, and the death cells fail without the fix. (5) stays the lead's. (4) is not met yet: CI
51885647066 at 1d76670e6 has TSan, its unit tests, ASan + UBSan and the E2E docs green, "Unit tests under ASan +
UBSan" still running, and "Build + unit + smoke" stopped in its build step on "The runner has received a shutdown
signal" (exit 143), the same runner fault as 51877429255; 16d21eb5b adds only the journal. A rerun to green is the
landing gate's, not a design finding. Nothing in the diff weakens a condition: the A3 script only adds failure
paths, the bar tightens to 91.06, and the region test adds a check.

| ID | Blocking | Kind | Introduced | Finding | Probe | Class | Regression |
|---|---|---|---|---|---|---|---|
| N40 | no | nit | this branch | docs/perf/indexing-allocations.md:165-176 still reports the A3 proof at Xapiand:122c88325 (fa7a05: wiki 83.57, RSS +50.0 MiB); the head's record is 5924b2 (47.56 / 82.91, RSS +11.6 / +14.1 MiB). Cite the landed head's run. | docs/perf/indexing-allocations.md:165-176 | one source of evidence | "" |
| N41 | no | nit | this branch | The journal's State and its B9 Evidence row still say the round's seven jobs are pending; all ended as required (above). | journal at 16d21eb5b, State and "A3, the B9 round" | one source of evidence | "" |

Ruling: APPROVE. B9 is closed as a class: one rule in `Native`'s special members, an assert on every assignment
target at both levels, death cells that fail without it, and both probes clean at the head. The contributor's rule
is the right one. Land once CI at the head is green (condition 4).

Not run: no rerun of the suite, A3 or the seal runs (their records at the same code are above). CI rerun is the
lead's.
