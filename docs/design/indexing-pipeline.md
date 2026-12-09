# Indexing pipeline: one pass per document, from request body to strata

> Status: DESIGN for quest indexing-restructure (owner D200; floor D198). Not built. Measured costs are from
> docs/perf/indexing-profile.md (Xapiand:dd7f6662e): master's Release build, `--processors 4 --shards 1`,
> 4 clients x 1,000-document `RESTORE` bulks, C-logs 200k and C-wiki 50k, macOS. Shares are of busy CPU
> samples; CPU-s/1k is CPU seconds per 1,000 documents. Targets are estimates until each phase measures them.

## The problem in one table

Bulk indexing is CPU-bound: 0.150 CPU-s/1k on C-logs and 0.232 on C-wiki. Xapiand's layer takes 72% and 57% of
that; strata takes 19% and 30%. The layer's cost is not one slow function. Each document is decoded, rebuilt and
encoded several times, and each step allocates and frees its own copy:

| # | Encode or copy of one document today | Where | Thread |
|---|---|---|---|
| E1 | NDJSON line to a `rapidjson::Document` (its own 64 KB pool) | search_views.cc:3089 `Request::append` | reactor |
| E2 | rapidjson DOM to a `MsgPack` in a fresh `msgpack::zone` | search_views.cc:3092 | reactor |
| E3 | A `Body` (two `shared_ptr`s, a hash map per map) for each node the schema walk touches | msgpack `_init_map` | prepare chore |
| E4 | A second tree, the stored data object, built by inserts, then packed and framed (`Data`) | value.cc:649, handler.cc:321 | prepare chore |
| E5 | The record unpacked again to set `_version`, repacked, zstd-compressed | shard.cc:98 `finalise_write` | **in the turn** |
| E6 | The record copied and parsed again to look for stored blobs | shard.cc:650 `names_stored`, :665 `stage_blobs` | **in the turn** |
| E7 | The whole document serialized for the log, then copied into an entry | strata/document.cc:440, command.cc | **in the turn** |
| E8 | The entry decoded into a second `StrataDocument` (and the record restamped when the version moved) | shard_group.cc:373-415 | JC (serial) |
| E9 | That document copied into `prospect::index::document`: a `std::string` and a vector per term | strata/shard.cc `fill` | JC (serial) |

Result: 465 allocations and 360 KB allocated per C-logs document (a 135-byte line), 505 and 392 KB per C-wiki
article. Lucene and Tantivy do none of this. Their per-document path (cited below) resolves each field once per
segment, inverts terms into arenas reset per segment, appends stored bytes to a 16-80 KB block compressed once,
and allocates almost nothing per document.

## Stages: what each does, its cost now, its mechanism, its target

The path, after the restructure (one encode, E7', is the only per-document copy that leaves the thread):

```text
body chunk -> decode into the batch's zone (E1+E2) -> schema plan walk (per thread, raw objects)
   -> terms into the thread's document arena, stored bytes packed once, values flat
   -> encoded log bytes (E7')                         [parallel prepare chores, no turn]
   -> turn: order + id counter + propose              [serial per shard, short]
   -> JC: apply entry views to strata's write buffer  [serial per group]
```

| Stage | C-logs share, CPU-s/1k | C-wiki share, CPU-s/1k | Mechanism | Target CPU-s/1k (logs / wiki) |
|---|---|---|---|---|
| HTTP receive, reactors | 7.0%, 0.011 | 10.3%, 0.024 | unchanged here; the lag probe is reactor's (below) | 0.010 / 0.022 |
| Decode (`Request::append`) | 1.6%, 0.002 | 3.6%, 0.008 | S1: SAX straight into the batch's zone | 0.002 / 0.005 |
| Schema mapping and data object | 30.0%, 0.045 | 11.5%, 0.027 | S2: the field plan, raw walk, stored bytes packed once | 0.008 / 0.006 |
| `specification_t` copies | 4.7%, 0.007 | 1.9%, 0.004 | S2: none (the plan is referenced) | 0 / 0 |
| Term generation | 10.5%, 0.016 | 19.3%, 0.045 | S2: generators configured per field, prefixes precomputed | 0.011 / 0.036 |
| Stored data zstd per document | 3.5%, 0.005 | 5.9%, 0.014 | S3: no per-record codec; strata's block codec compresses | 0 / 0 (plus strata's block codec) |
| Log encoding (`finalise_write`, `Shard::prepare`) | 5.8%, 0.009 | 5.4%, 0.013 | S4: one encode, outside the turn | 0.003 / 0.005 |
| Freeing request objects | 8.3%, 0.012 | 5.0%, 0.012 | S1/S5: arenas freed once per batch, scratch reused | 0.001 / 0.001 |
| Other `DocIndexer` | 7.2%, 0.011 | 4.4%, 0.010 | S2/S4: id read from the plan walk, no `Data` reparse | 0.004 / 0.004 |
| **Xapiand's layer** | **71.6%, 0.107** | **57.0%, 0.132** | | **~0.039 / ~0.079** |
| strata apply on JC | 7.0%, 0.011 | 9.7%, 0.023 | S6: apply from entry views (strata quest) | 0.007 / 0.015 |
| strata commit, merge, syncs | 11.7%, 0.018 | 20.1%, 0.047 | unchanged (owner decision O2) | 0.018 / 0.047 |

Estimated totals: C-logs 0.150 to about 0.068 CPU-s/1k (2.2x less CPU per document), C-wiki 0.232 to about
0.155 (1.5x). The term generator's tokenizer and strata's commit are most of what remains on C-wiki. These are
estimates from the stage shares; each phase's measurement replaces its row.

**The next cap is JC.** The group's chore thread runs 41% (C-logs) and 54% (C-wiki) of wall today. At 2.2x and
1.5x the throughput, it reaches about 90% on both. Going past that needs S6 and owner decision O2. Closing the
owner's 3-4x gap to Quickwit takes the strata items too, not this quest's phases alone.

### S1. Decode into one arena per batch (E1, E2, E3; Kronuz/msgpack and search_views.cc)

Now: each NDJSON line builds a `rapidjson::Document`, which allocates a 64 KB pool chunk, and is then converted
into a `MsgPack` with its own `msgpack::zone`. The schema walk then materializes a `Body` for every node it reads.
A batch of 1,000 documents thus makes 2,000 arenas, which are freed in a chore (handler.cc:3469). That free
alone takes 8.3% / 5.0% of CPU.

Mechanism: a RapidJSON SAX handler writes `msgpack::object`s straight into one `msgpack::zone` per batch. That zone
is owned by the batch and freed once, when the batch's results are recorded. Each document is a `MsgPack` view
over a borrowed zone and object, with no copy. The schema walk reads the raw `msgpack::object` (S2), as
`reads_stored` already does (handler.cc:2762), so no `Body` is built on the hot path. A `MsgPack` body still
materializes only where the slow path or a script edits the object.

This needs two Kronuz/msgpack additions, as **their own quest in that repository** (msgpack-zone-decode):

1. `xchange/rapidjson` SAX-to-zone decoding: a handler that appends objects to a caller's zone, with no DOM.
2. A `MsgPack` that borrows a zone and an object (the private `Body(zone, base, ...)` constructor made public as
   a view). Lifetime: the batch's zone outlives every view taken from it.

The search_views.cc side (`Request::append`, `next_batch`) is cluster's file, so it starts when cluster lands.

### S2. The field plan: schema work once per schema version (phase 1, schema files)

Now: `Schema::index` copies `default_spc` per document (index.cc:104). For every field of every document it copies
`specification_t` twice: `spc_start` at index.cc:560, and the feed cache's copy at walk.h:232. `specification_t`
holds about 10 strings, 8 vectors, an `unordered_set` and 5 owned `MsgPack`s, which are deep-copied.

The field name is resolved through `Split`, `feed_subproperties` (a map lookup in the properties tree) and
`restart_specification`. Each term rebuilds its prefix: `field_name(prefix, ctype)` at value.cc:272 and the
following lines, and `prefix + ctype` for global terms. `doc.field(name)` hashes the name again for each term.
Values go into `unordered_map<valueno, std::set<std::string>>` (one node per value).

The stored object is a second `MsgPack` tree, built by `insert`, `get` and `operator[]` and then collapsed
(`{_value: x}` becomes `x`) node by node. `GenerateTerms::text` builds an `analysis::term_generator` per call. It
looks up the stop words and the stemmer by language string, and builds `"Z" + prefix` (generate_terms.cc:525-572).

Mechanism, as Lucene's per-segment `PerField` and Tantivy's per-field writers do, resolved once:

- **`IndexPlan`, one per schema snapshot.** An immutable tree of `FieldPlan` nodes, built on first use from the
  schema's properties. It is attached to the snapshot's root properties as the feed cache is today (`set_data`,
  an atomic `shared_ptr`): built once per index and schema version, shared by every prepare thread, and rebuilt
  only when a schema change makes a new snapshot. Each `FieldPlan` holds:
  - a pointer to its resolved `specification_t`, the one the feed cache keeps (never copied);
  - its children by name, a flat open-addressed table over `string_view`s into the schema;
  - an index-flags bitmask, its slot and the global slot;
  - the precomputed term prefixes: field, global, accuracy (`acc_prefix`), the text field, and `"Z" + prefix`;
  - a type emitter, a function pointer per concrete type (the `switch` of value.cc:218, split by type);
  - for text, the term generator's settings resolved: the stop list pointer, strategies, and the stemmer's
    language as a small index into a per-thread stemmer table.
- **`IndexScratch`, one per prepare thread** (`thread_local` on the work pool, reset per document, capacity kept):
  a term buffer, the flat value list `vector<pair<valueno, string_view>>` over a byte arena, the stored-data
  packer buffer, the per-thread stemmers, and a `FieldRef` table indexed by plan node. That table uses
  Lucene's `fieldGen` trick: a generation stamp per entry, so a new document clears nothing.
- **The fast path walks the raw object once** and emits, in today's order, the terms (through the cached
  `FieldRef`), the values, and the stored bytes. It packs the stored bytes with a msgpack packer into the
  scratch. A map's header is patched when the map closes; small maps move their body by the 4 bytes between a
  map32 placeholder and a fixmap. The bytes are the ones `MsgPack::serialize` gives for the tree that today's
  walk builds. The values are sorted by (slot, bytes) and deduplicated at the end. That is `std::set`'s order,
  so `StringList::serialize` gives the same bytes.
- **The slow path is today's code, unchanged.** A document takes it whole when any key is reserved (`_value`,
  `_type`, casts and the rest, except `_id` and `_version`, which the fast path handles as today). It also
  takes it when a field is not in the plan (a new or dynamic field, which changes the schema and restarts the
  round, handler.cc:3398-3444), or when a field is a namespace, partial-path, foreign, geo or script field. Fields
  whose `specification` is not complete, and value types the field's emitter does not take (a map for a typed
  field), go there too. Results stay identical by construction: the fast path covers only what the plan
  proves, and everything else runs today's code.
- `Schema::index`'s signature does not change in phase 1. Its data object becomes a `MsgPack` unpacked from the
  packed bytes into one zone, which costs two allocations, not a tree of inserts. Phase 4 hands the bytes on
  directly.
- `GenerateTerms::text` takes the configured generator from the plan instead of building one per call. That
  needs `src/multivalue/generate_terms.*` in this quest's file set; no quest holds it today.

Target (A2): `Schema::index` with its terms (the profile's mapping, copies and term rows: 45.2% / 32.7%) falls by at
least half on both corpora. The plan removes the copies and the second tree entirely. It also removes the per-term
prefix and field lookups, and leaves the tokenizer as the main remaining cost.

### S3. The stored record: packed once, compressed by strata (phase 4; data.*, shard.cc, shard_group.cc)

Now: the record is packed in prepare (E4). It is then unpacked and repacked in the turn to set `_version` and
zstd-compressed there per record (E5, 3.5% / 5.9%). On JC it is unpacked and repacked again when the landing
version moved (E8). strata then packs stored records into blocks of up to 64 KB, each compressed with LZ4 or zstd
and a dictionary (strata format.hh:89-114). So a Xapiand record is compressed twice, the second time to no gain.
A 135-byte C-logs line also compresses poorly on its own.

Mechanism:

1. **No per-record codec.** The main locator stays `inplace`, raw MsgPack, and strata's stored block codec
   compresses it with its neighbours, as Tantivy's doc store (16 KB blocks) and Lucene's stored fields (80 KB
   chunks) do. Records already written compressed still read; `Locator` keeps both types. Stored blobs (a
   locator `stored`) keep their own codec. This is a **format change** (record bytes, and log bytes per
   document), pre-release and allowed on proof: A6 reports index bytes and log bytes per document for both
   corpora.
2. **`_version` written once** (owner decision O1). Recommended: the record does not carry `_version`. strata's
   key version and `DB_SLOT_VERSION` already hold it, and every read path injects it when the record lacks it
   (search_views.cc:1943, :2097). E5's and E8's rewrites then disappear. The fallback with no visible change:
   prepare records the offset of `_version`'s value in the packed record. JC splices the packed version there
   (a memmove of the tail, no unpack), and the map header stays as it is.
3. The blob check (E6) becomes a flag the walk sets. A plain `RESTORE` object never names a blob, so the turn
   parses nothing.

### S4. One encode, outside the turn (phase 3; memory-floor's document files, strata/shard.cc)

Now: `restore_slice` holds the shard's turn through `do_replace_term` for each write (shard.cc:1182-1270), which
runs `stage_blobs`, `prepare_write` with `finalise_write`, and `command_write`, plus `doc.serialize()`. The batch's
commands are then split into entries and proposed one at a time, each awaited at quorum. The turn is held for the
whole chain.

Mechanism: the prepare chore ends with the document's log bytes. `StrataDocument` builds into the thread's
reusable arena (its term table, bytes and position nodes keep their capacity across documents). At the end of
`Schema::index`, it writes its serialized form once into one exactly-sized buffer per document (or a slice of a
per-batch byte arena). That buffer is the only per-document allocation that outlives the thread's scratch. The
write carries those bytes, not a live document.

For a `RESTORE` write (an unconditional `replace_key`), nothing in the bytes depends on the turn. The landing
version is decided on JC (shard_group.cc:380-392). So the turn appends the bytes into entries without re-encoding:
E7 happens once, E5 and E6 are gone. Writes that are not a `RESTORE`'s (PUT with a version, update, delete) keep
today's in-turn prepare: they read the index's state for the version check.

### S5. The write path per shard group: the turn only orders (phase 4; handler, shard, command)

Writes for different shards already run in parallel: `apply_shards` places them, and up to
`min(n_shards, workers / 2)` children each hold one shard's turn (handler.cc:3029-3240). What is serial is the
chain inside one shard. It takes 76-80% of the run, which is why 16 clients index no faster than 4 (21.6k
against 22.4k docs/s on C-logs).

Mechanism: hold the turn only for what must be ordered, propose without waiting in the turn, and await the
answers outside it.

| Step | Today | Target |
|---|---|---|
| Encode documents (E5-E7) | in the turn, in chores | before the turn, in the prepare chores (S4) |
| Staleness check of a placed docid (`written_key`) | in the turn | in the turn (it reads the index's order) |
| Id counter (`id_high_`) | in the turn | in the turn |
| Append encoded writes into entries | in the turn | in the turn (a copy of bytes) |
| Propose the slice's entries | in the turn, each awaited at quorum before the next | in the turn, all queued in order, none awaited |
| Await quorum and the verdicts | in the turn | after the turn is released; results matched by position as today |
| The next holder's reads | see every landed write | wait until the group has applied the previous holder's entries, as an `ack=none` write's next holder does today (`unapplied_`) |

The invariants, unchanged:

- **Order.** A group's log orders its entries in turn order. Within a request, a shard's writes keep input
  order (one sub-run per shard, one child at a time per shard). Two requests to one shard interleave only at
  slice boundaries, as today.
- **Durability.** A write is acknowledged only once its entry is durable at the request's ack level (quorum by
  default). A crash before quorum loses only unacknowledged entries, as today. The id counter rides in the
  slice's last command, as today (shard.cc:1215).
- **The commit row** (the group's commit or checkpoint entry). The request's closing commit takes the turn after
  its last slice, so its entry follows every entry of the request in the group's log and covers them, as today.
  A commit joins one already in flight only if that one started after the request's writes were proposed
  (shard.cc:444-470).
- **Versions and docids** of a `RESTORE`'s writes are assigned on JC, in log order (shard_group.cc:380-392), so a
  pipelined proposal cannot change them.

Proof (A5): a TSan run of the parallel `RESTORE` tests; a crash test that kills between proposal and quorum and
checks that every acknowledged write is present and every unacknowledged one is either present whole or absent;
and a mutant that releases the turn before proposing, which the order test must catch (two requests to one
shard, interleaved, with per-id version checks).

### S6. Apply from entry views on JC (strata and memory-floor; after phase 3)

Now: JC decodes every entry into a new `StrataDocument` (E8). Its hash table is rebuilt and a vector reserved per
field. `fill` then copies every term into a `std::string` and every position list into a vector (E9). Then strata
inverts it into the write buffer.

Mechanism: strata accepts a document as a view: field and term bytes that point into the entry, with positions
decoded lazily, valid for the apply call. `fill` and the second `StrataDocument` go. This is a strata API change,
**its own quest in strata** (prospect document views), with the Xapiand side in `src/engine/strata/` once
memory-floor and drop-open-verify release those files.

If JC still caps throughput after S6, Lucene's next mechanism is per-thread inversion: one write buffer per
indexing thread (DWPT), each flushed to its own segment, ordered by sequence number. In strata, that is several
write buffers per group, ordered by log position. It is a strata architecture change, proposed only on JC's
measured occupancy after phase 4.

## Allocation ownership on the hot path

| Object | Owner | Lifetime | Reset |
|---|---|---|---|
| Input objects (raw `msgpack::object`) | the batch's zone | one batch | freed once, after its results are recorded |
| `IndexPlan` | the schema snapshot | one schema version | rebuilt only on a schema change |
| `IndexScratch` (terms, values, stored packer, `FieldRef` table, stemmers) | the prepare thread | the thread | per document: sizes to 0, capacity kept, generation +1 |
| `StrataDocument` arena (term table, bytes, positions) | the prepare thread | the thread | per document |
| Encoded log bytes | the write (or the batch's byte arena) | until its entry is proposed | moved into the entry |
| Entry bytes | the group's log | the log's | strata's |
| Results (`_packed`) | `DocIndexer` | the request | already one buffer |

Where the allocations are today, by site (job 261209-044306-ed4241: the profile's binary and load, with the
interposer fixed to take the main executable's image rather than image 0; the 60 largest sites, grouped):

| Group (mechanism that removes it) | C-logs per doc, bytes | C-wiki per doc, bytes |
|---|---|---|
| MsgPack tree: `_init_map`, `Body` (S1, S2) | 116, 20.6 KB | 85, 15.7 KB |
| `msgpack::zone`s, about 20 per C-logs document, mostly `MsgPack` temporaries built from scalars (S2) | 40, 166 KB | 32, 133 KB |
| `specification_t` copies (S2) | 43, 1.8 KB | 25, 0.6 KB |
| `engine::Document::field`, partial paths, values map, `index_item` (S2) | 78, 5.0 KB | 38, 2.7 KB |
| JC: `apply_entry` decode, `append_write`/`fill`, positions (S6) | 50, 4.6 KB | 104, 6.8 KB |
| `Data::parse` (S3) | 11, 1.3 KB | 11, 4.2 KB |
| Strings and the rest | 53, 44 KB | 98, 68 KB |
| strata merge, background (not this quest) | 16 | 53 |
| **All sites** | **465** | **505** |

Target (A3): at least 5x fewer allocations per document, counted with the interposer (not sampled): from 465 and
505 to at most 93 and 101. S1 and S2 remove the first four rows (277 and 180). S3, S4 and S6 remove most of the
rest. The fixed batch and thread arenas amortize to zero. What remains is the encoded bytes, the id's strings,
the tokenizer's allocations, and strata's merge. The full site list goes in docs/perf/indexing-restructure.md.

## Phases, file sets and owners

| Phase | Mechanisms | Files | Starts | Proves |
|---|---|---|---|---|
| 1 | S2 | src/database/schema.*, src/database/schema/**, src/multivalue/generate_terms.* (to add) | now | A2 |
| 2 | S1 (library) | Kronuz/msgpack, quest msgpack-zone-decode | now | its own suite, fuzz |
| 3 | S4, S3's walk flag | src/engine/strata/document.*, src/engine/document.* (memory-floor's), src/engine/strata/shard.cc (drop-open-verify's) | when released | A3, A4 |
| 4 | S1 (Xapiand side), S3, S5 | src/server/search_views.cc, src/database/handler.*, shard.*, shard_group.*, command.* (cluster's); src/database/data.* (unheld) | cluster lands | A3, A4, A5 |
| 5 | S6 | strata (prospect document views); src/engine/strata/ | after 3 | JC occupancy |
| - | measure | docs/perf/indexing-restructure.md | each phase | A6 |

Not in this quest:

- **The reactor's lag probe** re-arms a 1 ms timer while busy: 1.8% / 2.7% (reactor_lag.h:105). It needs a
  coarser interval under load, in the reactor library.
- **A commit per request** (owner decision O2, below).

## Proof per phase

- **Identity.** A test (tests/test_indexing_restructure*) indexes every document of both corpora, and a fixture
  of edge documents from the schema tests (new fields, arrays, nested objects, casts, nulls, reserved keys,
  namespaces, explicit `_id` and `_version`), through the slow path and the fast path, with ids given per line.
  It compares `StrataDocument::serialize()` byte for byte: key, terms in arrival order with wdf and positions,
  values, and stored data. The engine document is all the index receives, so equal bytes mean an equal index.
  Phases 3 and 4 add the same comparison at the entry bytes and at the documents read back. Where O1 or S3
  changes the record, the comparison is of the decoded stored object, with the format change named.
- **A mutant per mechanism**, each failing the identity test or its own test:
  - a plan node with a wrong prefix;
  - an eligibility check that lets a reserved key through;
  - values left unsorted;
  - a map header left unpatched;
  - a `FieldRef` generation that is not bumped;
  - a turn released before proposing.
- **Measurement** (A6): speed-floor's driver, exclusive, macOS and Linux, five rounds with A/A beside A/B. It
  reports docs/s, CPU per document, peak memory, index and log bytes per phase, and losses.

## Decisions for the owner

- **O1 `_version` in the stored record.** (a) Not stored; reads inject it, as they already do for records without
  it. This removes two rewrites per document, and one is on the serial JC. Visible change: when an input object
  places `_version` before other keys, a read returns it last. (b) Stored, spliced in place on JC: no visible
  change, one memmove per document on JC. Recommended: (a).
- **O2 A commit per `RESTORE` request.** Each request commits on exit (search_views.cc:1804), and strata builds a
  segment each time: 4.4% / 12.6% of CPU, and C-wiki's largest strata stage. Ten times fewer commits did not help
  today, because the layer's CPU caps first. After phases 1-4 the commits are JC's. Option: a bulk `RESTORE`
  makes its writes durable at its ack level and leaves visibility to the group's refresh and the autocommit. The
  final `?commit` and `/:commit` still give a searchable point. Visible change: a `RESTORE` answer no longer
  implies its documents are searchable. Recommended: decide on phase 4's measurement of JC.

## Reference mechanisms (open source, read for this design)

Tantivy 9e63fc5 and Lucene 9983b7c (Lucene paths under lucene/core/src/java/org/apache/lucene/):

- Fields resolved once per segment, nothing copied per document: Lucene `IndexingChain.getOrAddPerField` and
  `fieldGen` (index/IndexingChain.java:565, 592-596, 788-812); Tantivy's per-field postings writers by field id
  (src/postings/per_field_postings_writer.rs:8,26).
- Terms in arenas reset per segment: Tantivy `ArenaHashMap` over 1 MB `MemoryArena` pages
  (stacker/src/arena_hashmap.rs, memory_arena.rs:27) and one reused term buffer (src/indexer/segment_writer.rs:59,
  174); Lucene `ByteBlockPool` 32 KB and `IntBlockPool` (util/ByteBlockPool.java:43), analyzers reused per thread
  (analysis/Analyzer.java:183-197).
- JSON walked with one reused path buffer, paths interned to ids: Tantivy `JsonPathWriter` push/pop
  (src/core/json_utils.rs:77-123, src/indexer/path_to_unordered_id.rs:32-44).
- Stored data compressed per block, off the indexing thread: Tantivy 16 KB blocks, LZ4, a compressor thread
  (src/store/writer.rs:61-107, src/store/store_compressor.rs:173-200); Lucene 80 KB / 1,024 documents LZ4 or
  480 KB Deflate chunks (codecs/lucene90/Lucene90StoredFieldsFormat.java:159-185).
- Parallel inversion, ordered by stamps: Tantivy's per-thread `SegmentWriter` and opstamps
  (src/indexer/index_writer.rs:195, 218-262); Lucene's `DocumentsWriterPerThread` and sequence numbers
  (index/DocumentsWriterPerThread.java:226-353, index/DocumentsWriterDeleteQueue.java:566).
