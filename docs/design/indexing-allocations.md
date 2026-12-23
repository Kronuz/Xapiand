# Indexing allocations: a document borrows its storage

> Status: DESIGN for quest indexing-allocations (owner D223: in the first release), for the `design` lens. Baseline:
> master at indexing-throughput's merge-base (Xapiand:fda5726eb), Release, speed-floor's load (`--processors 4
> --shards 1`, 4 senders of 1,000-document RESTOREs), every allocation counted by count_interpose and attributed to
> its first return address in the executable and that frame's caller. Jobs: 261223-114700-822810 (the top 60 sites,
> indexing-throughput's) and 261223-142415-3b03b8 (every site, grouped by layer; probe scripts in the home's
> `.scratch/xapiand/indexing-allocations/`). It completes docs/design/indexing-pipeline.md's S1, S4 and S6 and its
> "Allocation ownership" table, and replaces that table where they differ (D1).

## The target

| Corpus | Master (A3's base) | A3: 5x below | indexing-throughput's site-by-site plan |
|---|---|---|---|
| C-logs 200,000 | 295.2 per document | **59.0** | about 131 (2.2x) |
| C-wiki 50,000 | 455.3 per article | **91.1** | about 227 (2.0x) |

Counted, not sampled, with identical output: the identity harness (`xapiand_test_indexing_restructure`, prepare
digests against the goldens) and the turn tests (`xapiand_test_indexing_restructure_turn`, both corpora) at every
step; the steps that change JC's apply and merges (S5, S6) add a third: the index's digests after a full load of
each corpus, against master's.

## Where every allocation comes from

Job 261223-142415-3b03b8 at Xapiand:fda5726eb, every site and its caller, grouped by the frame that names the
layer (`sites_all.py`; the layer order of its `LAYERS`, as rerun on the job's binary). Its totals, 306.3 and 438.5,
differ from A3's base run (295.2 and 455.3) mostly in the merges, whose count follows when checkpoints fall
(14.2 against 28.6 per C-logs document, 105.3 against 98.6 per C-wiki article); the rest differs by 3.3 and 10.1
per document, unattributed (the base run's binary is gone, so its sites past the top 60 stay unsymbolized).

| Layer | C-logs | C-wiki | Largest sites | Shape |
|---|---|---|---|---|
| MsgPack tree (`_init_map`, `Body`, zones) | 76.1 | 65.2 | 19.0 / 14.0 maps' keys indexed: `finalise_write` 7, `_put` 5, `document_id_of` 5, `emplace` 2 | node |
| `StrataDocument` build, prepare side | 56.4 | 52.7 | `add_value` 6, `field_of` 10, `intern` growth 8.2, `add_posting` 4.1 / 7.4, `Document::field` 4, `group` 4, `get_data` 2 | grown, node |
| JC: prospect transaction (`append_write`, `fill`) | 37.6 | 99.8 | a `std::string` per term over 22 bytes 23.0 / 7.9; a positions vector per term 6.6 / 82.8 | node, copy |
| JC: second `StrataDocument` (`apply_entry`) | 31.4 | 31.8 | values map 7.0 / 3.1, fields 6.0 / 4.0, `intern` 8.3 / 11.3, nodes 4.1 / 7.4 | copy, grown |
| Merges (background) | 28.6 | 98.6 | a positions vector per posting 22.1 / 67.1; `positions_reader::read` 0.6 / 22.0 | node |
| Schema walk (`index_item`, `Schema::index`) | 24.0 | 24.2 | `map_values` and per-field sets, a hash and a tree node per value, id strings | node |
| Record (`Data`, `finish_prepared`, `finalise_write`) | 20.7 | 21.0 | `serialize` 4, `parse` 3, `flush` 3-5, copies 3 | grown, copy |
| HTTP, JSON, reactor | 12.8 | 15.5 | an asio post per document 4.6 / 5.0, rapidjson per line 5, `Request::append` 3 | grown |
| Other | 9.3 | 11.6 | `make_shared` pairs the size of a msgpack zone and its chunk, from an unsymbolized caller, 4.0 / 2.1; a deque block 2; chore functions 2 | node |
| Journal, consensus, endpoint | 6.6 | 12.7 | `leadership` 4, the command's vector and copies 2 / 6 | copy |
| Term generation | 2.0 | 1.0 | date strings | grown |
| strata's write buffer | 0.9 | 4.3 | chunk growth (`chunked::more`) | amortized already |
| **All** | **306.3** | **438.5** | | |

The write buffer, the one store that outlives the document, already allocates less than one per document: its
chunks are the pattern the other layers lack.

## The class

Every layer builds its own copy of the document in storage only that copy owns, so the copy is born empty and is
freed when the document is done. The copies are the request's MsgPack tree, the stored data object, the record,
the `StrataDocument`, its log bytes, the command, JC's second `StrataDocument` and prospect's transaction (E1-E9 in
indexing-pipeline.md). The cause takes three shapes, and a site fix removes one instance of one shape:

1. **A node per element.** MsgPack's map index makes two `Body`s and a hash node per key it indexes
   (msgpack_init.h:53-58); `StrataDocument::values_` is a `std::map` (document.h:137); prospect's `term_entry` owns a
   `std::string` and a `std::vector` per term (prospect reader.hh:59-63), filled by `fill` (shard.cc:733-737); merge
   copies each posting's positions into a vector of its own (prospect merge.hh:73). Counts grow with keys and terms.
2. **Grown from empty.** `StrataDocument`'s terms, bytes, table and position nodes (document.cc:238-256), the
   `Grouped` vectors, `serialize`'s string, `Data`'s buffers and `fill`'s vectors restart at zero capacity for every
   document and double their way up. Counts grow with the logarithm of the document's size, per container.
3. **A copy at a hand-off.** `get_data()` copies the record (document.cc:431); `finish_prepared` and
   `finalise_write` decode and re-pack it (handler.cc:320, shard.cc:99); JC decodes the log bytes into a second
   `StrataDocument` (shard_group.cc:375, document.cc:498) and copies it again into prospect's types (shard.cc:697).
   Counts grow with the number of representations.

The class is removed when no per-document object owns heap storage: each one borrows from a scope that outlives
the document and is reset, not freed, when the document is done. That is one rule with four scopes (D1), applied
to each layer (D2-D5).

## D1. Four scopes own the storage; a document borrows

| Scope | Storage | Lives | Reset | Holds |
|---|---|---|---|---|
| Batch | The bulk's `msgpack::zone` (msgpack-zone-decode) and its byte region: a `std::pmr::monotonic_buffer_resource` over `allocators::make_charged_resource` on the index's byte account | One RESTORE bulk: decode, prepare, turn, until its entries are proposed | Freed once, when the batch's results are recorded | Input objects, the prepared `StrataDocument`s, their records, the data objects |
| Thread | `thread_local` scratch, taken and released inside one synchronous section | The thread | Size 0, capacity kept (trimmed past 1 MiB, see Limits) | The walk's temporaries, `Grouped`, JC's decode arrays, merge's positions |
| Entry | The journal entry's payload, as strata hands it to the application | One entry's apply | strata's | JC's view of the document: term bytes, record, key |
| Write buffer | prospect's tuple buffer chunks (tuple_buffer.hh:281-309, exists) | Until the flush | strata's | The inverted copy |

Lifetime rules, the contracts between the layers:

- **L1.** Nothing from a batch scope outlives the batch. The journal copies an entry's bytes into its own storage
  when the entry is proposed; the reply's `_packed` results are built before the batch ends (handler.cc's batch
  end). A write that leaves the batch (a retried single write, a script's slow path) takes an owned copy first.
- **L2.** Thread scratch is never held across a suspension point. It is taken after a section's last `co_await` and
  released before its next one: the schema walk (`index_fields` down to `GenerateTerms`), `serialize`, JC's
  `transaction`, merge's term loop. A debug guard per scratch asserts it is not taken twice (a coroutine that
  resumed on the thread inside another's section). prospect already uses this pattern (reader.hh:216, 554).
- **L3.** JC's views into an entry end when strata's `index::apply` returns. strata copies what it keeps into the
  write buffer (tuple_buffer.hh:298-309) and rebuilds the transaction when it retries the entry (group.hh:1128-1135),
  so no view is read after the apply call: prospect's contract states it, and its tests run the transaction's
  storage poisoned after `apply` under ASan.
- **L4.** The write buffer is strata's and does not change.

Alternatives, and why they lost:

1. *A per-document arena* (a monotonic resource per document). It still allocates the arena's first block and its
   resource per document (2 per document at least), and it cannot hold what crosses from the prepare chore to the
   turn, which runs after the chore's document is done. The batch is the shortest scope that holds everything the
   write carries.
2. *Polymorphic allocators through every type* (`std::pmr` in MsgPack, `specification_t`, prospect's types). It
   changes three libraries' public types and puts a resource pointer in every container. Views over a scope's bytes
   do the same with no allocator in any public type; pmr stays private to the two types that grow inside a batch
   (`StrataDocument` and `Data`'s packer, D3).
3. *Per-thread object pools* (a free list of `StrataDocument`s). A prepared document crosses threads (prepare chore
   to the turn's encode chore), so a pool needs a cross-thread return path; the batch region has one owner and is
   freed once.
4. *A faster general allocator* (mimalloc, jemalloc). It lowers the cost of each allocation, not their number, and
   leaves every copy in place; A3 counts allocations. It stays available later as a CPU measure.

## D2. MsgPack: one allocation per indexed map, none per scalar (a Kronuz/msgpack quest)

Now: indexing a map of k keys makes 3k + 1 allocations (two `make_shared<Body>` and a hash node per key, the bucket
array), msgpack_init.h:43-58; a scalar `MsgPack` (`MsgPack(0)`, `MsgPack::NIL()`, a version assigned into a tree)
makes a `msgpack::zone` of its own, an object and an 8 KiB chunk, whatever the value (`Body(T&&)`,
msgpack_class.h:640-646): about 5 zones per C-logs document, 41 KB.

Mechanism, inside msgpack, no caller changes:

1. **The map's index is one block.** The first search of a k-key map allocates one block holding its 2k child
   `Body`s and an open-addressing table of `uint32_t` slots (keys hashed as the `unordered_map` does now, iteration
   by the object's order as now). Children are `shared_ptr` aliases of the block (`shared_ptr<Body>(block, &b[i])`),
   so a child kept after its parent still holds its storage, as the `weak_ptr<Body> _parent` design already allows.
   A map grown by `_put` or `emplace` past its block's capacity chains a block twice the size for the new
   bodies and rebuilds the table there; bodies never move. One allocation per doubling, not three per key.
2. **A scalar needs no zone.** A `Body` over a nil, boolean, integer or float keeps the object inline
   (`_root`, msgpack_class.h:586) and creates its zone on the first write that needs storage (a string, an array,
   a map).

Contract: unchanged public API and iteration order (the object's order, as now); a `Body` never moves, and a
child held past its map keeps its block alive through the alias. Test: msgpack's counting test (a counting `operator new` in its test binary) asserts one allocation for a
k-key map's first search, at most log2(k) + 1 for k `_put`s, and none for a scalar.

Alternative: the schema walk reading the raw `msgpack::object` with no `MsgPack` (indexing-pipeline.md S1's
intent). The walk and the data object's build are written against `MsgPack` across src/database/schema/, and
removing the tree there is a rewrite of the schema; the block takes the tree's count to one per map with no caller
change. It stays open (Q2).

## D3. The prepared document lives in the batch region (Xapiand, src/engine/strata/document.* and data.*)

`StrataDocument` keeps its layout (terms, bytes, table, position nodes: already one arena per document in shape)
and changes where its storage comes from and what is node-shaped:

1. The document and its containers are allocated from the batch's region: `engine::Document(resource)` places
   the `StrataDocument` there (document.cc:34 makes it with `new` now) and its containers are `std::pmr` ones over
   the same resource. Growth costs no heap allocation, at most 2x the final bytes in the region. The region is
   shared by the batch's prepare chores and the turn's encode chores (T3), which run on several threads, so it is a
   monotonic resource behind a lock: it is taken only when a container grows (a few times per document), and the
   step's A/B shows whether it is ever contended.
2. `values_` becomes a flat vector of (slot, offset, size) over the document's bytes, sorted by slot on insert
   (documents carry 2-10 values); `DocField::name` becomes an (offset, size) in the same bytes.
3. `serialize_into(std::pmr::string&)` writes the log form once into region storage; `serialize()` stays for
   callers outside the hot path. `get_data()` returns `std::string_view` (its callers read it; finalise_write's F1
   patch writes a new record into the region).
4. `Data`'s pack and parse (data.cc: `set_obj`, `flush`, `parse`) write into the thread's scratch packer and copy
   the finished record once into the document's region bytes; its locator list is a small inline array.

The schema walk's temporaries (`Fields`, `map_values`, partial paths, `specification_t` copies, term strings) move
to the walk's thread scratch (L2), the `IndexScratch` that indexing-pipeline.md's ownership table names.

## D4. JC applies from the entry: views in strata's document (a strata quest, then src/engine/strata)

The transaction's carrier types become views, and the group lends the application one transaction to refill:

```cpp
// prospect (reader.hh, values.hh): every byte and position is borrowed until index::apply returns (L3).
struct term_entry { std::string_view term; std::uint32_t wdf = 1; std::span<const std::uint32_t> positions; };
struct field_part { field_ref field; std::span<const term_entry> terms; std::uint32_t length = 0;
                    std::string_view text; std::span<const text_token> tokens; bool split_text = false, checked = false; };
struct slot_value { std::uint32_t slot = 0; std::string_view bytes; };
struct document { std::string_view key; std::span<const field_part> fields; std::string_view stored;
                  std::span<const slot_value> values; std::optional<std::uint32_t> length; /* as now */ };
// strata::group application hook (group.hh:1130): fills a transaction the group owns, cleared with its
// capacity kept; false for an entry with no strata write.
bool transaction(const state&, const entry&, transaction& out) const;
```

The arrays the spans point at are the application's (Xapiand: JC's thread scratch), the bytes the entry's. Xapiand
decodes the log form (document.cc:498's format, unchanged) straight into those arrays: term bytes are views into the
payload, positions decode into one scratch vector of `uint32_t` (the log keeps them as delta varints), values and
the record are views. No second `StrataDocument`, no `fill` copy. A replaced key's restamp (shard_group.cc:381-419)
patches the record into a scratch copy (F1's patch) instead of a `Data` decode.

Migrated callers (no shims): Xapiand's engine bridge and shard_group.cc, strata's `placement/root.hh`,
`test/group/blob_app.hh`, `test/group/ingest_bench.cc`, `bench/eager_open`, prospect's tests. Detent uses neither.

Alternative: change the log form to raw `uint32_t` positions so the spans point into the payload too. The entry is
unaligned bytes in the journal, a span over it is undefined behavior, and the format would change for one
decode loop JC runs anyway; the scratch vector costs no allocation in steady state.

## D5. Merges reuse their positions (a prospect quest)

`inverted_plugin::merge` copies every posting's positions into a `std::vector` of its own (merge.hh:73) and
`positions_reader::read` allocates per call: 14.2 per C-logs document and 105.3 per C-wiki article at master,
background work that A3 counts. Mechanism: one flat positions buffer per merge with (offset, count) per posting,
cleared per term; the reader decodes into a caller's buffer. Output is the same bytes (a merge's segment digest test
against today's). This is prospect's alone.

## Limits

- The batch region grows by `monotonic_buffer_resource`'s geometric blocks, 64 KiB first, and is charged to the
  index's byte account (allocators' `ChargedMemoryResource`), so its bound is memory-floor's budget for in-flight
  RESTOREs, not a new cap. A bulk too large for the account fails the way an over-budget batch does now.
- Thread scratch keeps its capacity up to 1 MiB per scratch and shrinks to its first block after a document that
  grew it past that (mechanism: the reset checks capacity). 1 MiB holds the largest C-wiki article's walk with room;
  a larger document still indexes, it pays the allocations once. Lucene's per-thread byte and int block pools
  recycle fixed blocks the same way.
- No limit on document size, keys, terms or positions is added: each scope grows as far as its owner's budget.

## Steps

Each step lands on its own counted test, keeps the identity harness and the turn tests (and, from S5, the load's index digests)
unchanged, and is measured by counts_all.sh (the probe above) on both corpora. Expected counts are per C-logs
document / per C-wiki article, cumulative, from the baseline's sites.

| Step | Owner, files | C-logs / C-wiki after | Test that fails before it |
|---|---|---|---|
| S0. indexing-throughput lands: T2 (one leadership check per turn), F1 (the version patched into the packed record) | its quest | about 274 / 412 (-4 and -28 / -22; F1's rows are its own measurement) | its jobs |
| S1. D2: a map's index in one block, scalars without a zone | **Kronuz/msgpack quest** (msgpack_class.h, msgpack_init.h, msgpack_modify.h, msgpack_ctor.h, test/); Xapiand's pin | about 221 / 366 (tree 55 / 50 to about 6; scalar zones -4 / -2) | msgpack counting test: one allocation per map's first search, at most log2(k) + 1 for k `_put`s, none per scalar |
| S2. D3.4 and L2: the walk's and the record's scratch | Xapiand: src/database/schema/index.cc, value.cc, src/database/data.{h,cc}, handler.cc (`finish_prepared`), tests/test_indexing_restructure.cc | about 182 / 328 (walk 24 to about 2, record 17 to about 2, term generation 2 / 1 to 0) | the identity harness gains a counted mode: allocations of the prepare per document at most 25 / 35 on both corpora, digests unchanged |
| S3. D3.1-3: the prepared document in the batch region | Xapiand: src/engine/document.{h,cc}, src/engine/strata/document.{h,cc}, handler.cc (the region's owner), shard.cc (`serialize_into`) | about 125 / 274 (`StrataDocument` 56 / 53 to about 1; the command's copies -2) | the same counted mode, at most 3 per document for the document, and an ASan run with the region poisoned at the batch's end (L1) |
| S4. D4, library half: borrowed document types; the group lends a transaction | **prospect quest** (reader.hh, values.hh, its tests) and **strata quest** (group/group.hh, placement/root.hh, test/group/, bench/eager_open) | unchanged (the bridge still owns its copies) | prospect: a document whose storage is poisoned after `apply` under ASan, and a counted apply of N documents with no allocation per term; strata: N entries refill one transaction with no allocation after the first |
| S5. D4, Xapiand half: JC decodes the entry into views | Xapiand: src/database/shard_group.cc, src/engine/strata/shard.{h,cc}, document.cc, values.h | about 56 / 143 (JC's 69 / 132 to about 0) | a shard_group apply of N entries counted at most 1 per entry; turn tests and index digests unchanged |
| S6. D5: merges reuse their positions | **prospect quest**, with S4 or after it (merge.hh, reader.hh's `positions_reader`) | about 29 / 46 (merges 29 / 99 to about 2) | a counted merge of two segments with no allocation per posting; the merged segment's bytes equal today's |

S0 and S1 are not this quest's code; S1, S4 and S6 are their repositories' quests, each landing before the Xapiand
step that needs its pin. S2-S3 need indexing-throughput's files; S5 needs S4's pins. After S6 the request path keeps
the asio post per document, rapidjson's per-line pool (indexing-pipeline.md S1's Xapiand half), the command and
leadership leftovers: about 20 / 30, inside A3 with room for the merges' run-to-run spread.

## Proof of A3

A counting job at the landed head: `counts_all.sh` on both corpora, light, the layer table above beside master's,
cited in docs/perf/indexing-restructure.md; pass is at most 59.0 and 91.1. The merges' count moves with checkpoint
timing (14.2 and 28.6 per C-logs document in two runs of one binary), so the proof runs three loads and takes the
median, and reports the request path and the merges as separate rows. The probe (counts_all.sh, sites_all.py) is
scratch outside this step's file set; S2 commits it beside the identity harness so every later step reruns it. Each step's test bounds its layer's
allocations for N documents (a counting `operator new` in the test binary, linear in N with a constant per batch),
and fails on the code before the step: the A3 jobs carry `--fails-without` at each step's mutant.

## Open questions for the owner

- **Q1. prospect's document becomes a borrowed view (D4).** A public API change in prospect and strata's group
  hook; every caller is ours. Options: (a) views only, callers that own their bytes keep them in their own storage
  (recommended: one shape); (b) owned and borrowed variants side by side (two ways to say one thing); (c) keep the
  owned types and reuse them across entries (removes growth, keeps a string and a vector per term: about 30 per
  C-logs document and 90 per C-wiki article stay, A3 fails on C-wiki).
- **Q2. The tree stays (D2).** Options: (a) msgpack's one block per map now, the walk unchanged (recommended: no
  schema rewrite, the count reaches one per map); (b) the walk over raw `msgpack::object`s, which removes the tree
  and its teardown CPU too (C-logs' largest CPU site, 10.8% plus 8.0%) at the cost of rewriting the schema's walk
  and data-object build. (b) can follow if A6's CPU rows ask for it after A3.
- **Q3. Merges count in A3 (D5).** A3 counts every allocation, and C-wiki cannot reach 91.1 without D5 (merges are
  79.3 + 26.0 per article at master). Options: (a) count them and fix them in prospect (recommended); (b) define A3
  over the request path only (the quest's outcome changes: the lead's and the owner's call).
- **Q4. Order of the library quests.** The msgpack (D2) and prospect/strata (D4, D5) quests touch disjoint
  repositories and can start now, before indexing-throughput lands; Xapiand's steps follow each pin bump.
  Recommended: start both library quests now (parallel ready quests).
