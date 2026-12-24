# Indexing pipeline: one pass per document, from request body to strata

> Status: DESIGN for quest indexing-restructure (owner D200; floor D198), revised for the design review
> (reviews/indexing-restructure-design.md: D1-D6, N1-N3, N5), its re-check (R1-R3) and the architecture review
> (reviews/indexing-restructure-architecture.md). S2's memo is built (phase 1); the rest is not. Measured costs are from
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
body chunk -> decode into the batch's zone (E1+E2) -> schema walk, the field plan its memo (per thread, raw objects)
   -> terms into the thread's document arena, stored bytes packed once, values flat
   -> encoded log bytes (E7')                         [parallel prepare chores, no turn]
   -> turn: order + id counter + propose              [serial per shard, short]
   -> JC: apply entry views to strata's write buffer  [serial per group]
```

| Stage | C-logs share, CPU-s/1k | C-wiki share, CPU-s/1k | Mechanism | Target CPU-s/1k (logs / wiki) |
|---|---|---|---|---|
| HTTP receive, reactors | 7.0%, 0.011 | 10.3%, 0.024 | unchanged here; the lag probe is reactor's (below) | 0.010 / 0.022 |
| Decode (`Request::append`) | 1.6%, 0.002 | 3.6%, 0.008 | S1: SAX straight into the batch's zone | 0.002 / 0.005 |
| Schema mapping and data object | 30.0%, 0.045 | 11.5%, 0.027 | S2: the field plan, raw walk; S3: stored bytes packed once | 0.008 / 0.006 |
| `specification_t` copies | 4.7%, 0.007 | 1.9%, 0.004 | S2: none (the plan is referenced) | 0 / 0 |
| Term generation | 10.5%, 0.016 | 19.3%, 0.045 | S2 and S2t (below) | 0.011 / 0.030 |
| Stored data zstd per document | 3.5%, 0.005 | 5.9%, 0.014 | S3: no per-record codec (strata's block codec, counted on JC) | 0 / 0 |
| Log encoding (`finalise_write`, `Shard::prepare`) | 5.8%, 0.009 | 5.4%, 0.013 | S4: one encode, outside the turn | 0.003 / 0.005 |
| Freeing request objects | 8.3%, 0.012 | 5.0%, 0.012 | S1/S2: arenas freed once per batch, scratch reused | 0.001 / 0.001 |
| Other `DocIndexer` | 7.2%, 0.011 | 4.4%, 0.010 | S2/S4: id read from the walk, no `Data` reparse | 0.004 / 0.004 |
| **Xapiand's layer (decode to log encoding, no HTTP; the profile's scope)** | **71.6%, 0.107** | **57.0%, 0.132** | | **0.029 / 0.053** |
| strata apply on JC | 7.0%, 0.011 | 9.7%, 0.023 | S6: apply from entry views | 0.007 / 0.015 |
| strata segment build at commit, on JC | 4.4%, 0.007 | 12.6%, 0.029 | strata-parallel-ingest | 0.007 / 0.029 |
| strata block codec over raw records, on JC (new, N1) | - | - | S3 moves compression here | +0.003 / +0.008 |
| strata merge, syncs | 7.3%, 0.011 | 7.5%, 0.017 | unchanged (O2 cuts merges) | 0.011 / 0.017 |
| Other (the profile's) | 2.6%, 0.004 | 3.0%, 0.007 | unchanged | 0.004 / 0.007 |

Estimated CPU per document, all rows: C-logs 0.150 to about 0.069 CPU-s/1k (2.2x less), C-wiki 0.232 to about
0.156 (1.5x less). Each phase's measurement replaces its row.

### Throughput model: the serial chain, not CPU alone (D4)

docs/s is the smaller of the CPU bound (cores used over CPU per document) and the serial chain's bound (one over
its seconds per document). Today the turn holds the in-turn prepare (log encoding and zstd: 0.014 / 0.027) and
waits for each batch's apply on JC (0.011 / 0.023). The commit's segment build (0.007 / 0.029) takes the turn
too. That chain is 0.032 / 0.079 CPU-s/1k: 72% / 73% busy at today's 22.4k / 9.2k docs/s, the profile's
estimated 76-80% with the sync waits. C-logs is CPU-bound (3.34 cores); C-wiki is chain-bound (2.13 cores used
of 4). The first job of phase 1 measures the turn's occupancy directly (the profile's Next 3).

| After | Serial chain CPU-s/1k (logs / wiki) | CPU-s/1k | Expected docs/s (logs / wiki) |
|---|---|---|---|
| today | 0.032 / 0.079 (turn + JC) | 0.150 / 0.232 | 22.4k / 9.2k |
| phase 1 (S2) | unchanged | ~0.101 / ~0.199 | ~25k (chain ~80%) / ~9.5k |
| phase 3 (document arena, S2t) | unchanged | ~0.095 / ~0.185 | ~25k / ~9.5k |
| phase 4 (S3, S4, S5): the turn only orders; JC alone is the chain | 0.021 / 0.060 (JC) | ~0.073 / ~0.164 | ~38k / ~13k (JC ~80%) |
| S6 (apply from views) | 0.017 / 0.052 | ~0.069 / ~0.156 | ~45k / ~15k |
| O2 (fewer commits) | segment build per document unchanged | merges fall | small |

Phases 1 and 3 cut CPU in the parallel chores and move C-wiki's docs/s little. Phase 4 is where C-wiki gains.
After it, JC (apply, inversion, segment build, block codec, all serial per group) is the cap. Each term is also
hashed and interned three times: the prepare's `StrataDocument`, JC's decode, and strata's inversion; Lucene and
Tantivy invert once. Removing JC as the cap is strata's quest **strata-parallel-ingest** (lead, Q4): inversion
and the segment build off the group's serial apply. This design does not design it. A6's 2x target waits on it.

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

- **`IndexPlan`, one per schema snapshot.** Immutable, built on first use from the schema's properties and
  attached to the snapshot's root properties as the feed cache is (`set_data`, an atomic `shared_ptr`): built
  once per index and schema version, shared by every prepare thread, and rebuilt only when a schema change makes
  a new snapshot. Phase 1 builds it flat, over the root's typed fields: the root's fed specification, and per
  field its emission specifications (one per partial index specification, completed), its concrete type and
  whether it is stored. The later increments make it a tree of `FieldPlan` nodes and add the rest of this list:
  - each node's completed `specification_t` (D1). The feed cache (walk.h:226-235, :254) stores a field's
    specification before completion, and `restart_specification` resets `flags.complete` (walk.h:169, :197), so
    today `index_item_value` completes every field of every document again (value.cc:78-79, types.cc:79-128;
    the 6 and 4 `get_partial_paths` calls per document). The plan builder runs that completion once per typed
    field, read-only: into the plan's own specification, never through `get_mutable_properties`. A field whose
    type the schema does not fix yet has no `FieldPlan`: the memo misses it and the walk types it;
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
- **One walk: the plan is its per-field memo (D6).** `Schema::index`'s walk is the only indexing walk, and the
  only code that writes the schema from a document (`add_field`, `validate_required_data`,
  `dispatch_write_properties`). `index_new_object` asks the plan before it copies the specification
  (`Schema::index_memo`, plan.cc). The memo takes a field when the walk is at the snapshot's root with no schema
  written yet, the root's specification is the plan's (no root key of the document is a reserved one the walk
  processes), the field has a `FieldPlan`, and its value is a plain scalar. It then stores the value through the
  walk's own `stored_form` and emits under the field's `emit` specifications. Any other field takes the code
  below it, unchanged. Eligibility is per field: a document with one array or one new field still gets the memo
  on its other root fields, and there is no node kind to port. Objects and arrays get plan nodes in later
  increments of the same walk, each landable alone, when a corpus that has them shows the cost; the feed cache
  (`FedSpecification`, walk.h) is then a second memo of the same thing, and `FieldPlan` replaces it.
- **The stored object** stays the walk's tree of inserts. Packing it once, in walk order, with a map's header
  patched when it closes, is the one walk's stored sink in phase 4, when `Schema::index` hands bytes on (S3).
  The values are sorted by (slot, bytes) and deduplicated at the end. That is `std::set`'s order, so
  `StringList::serialize` gives the same bytes.
- `Schema::index`'s signature does not change in phase 1. Phase 4 hands the stored bytes on directly.
- `GenerateTerms` takes its field's configured generator and resolved `FieldRef`s from the plan instead of
  building a `term_generator`, `"Z" + prefix` and a `doc.field()` lookup per call (generate_terms.cc:224-572).

### S2t. Term generation, broken down (D2)

From the profile's `sample` call graphs (inclusive samples under `GenerateTerms::*`):

| Part | C-logs (2,078 samples, 9.2% of busy) | C-wiki (1,692 samples, 18.8% of busy) | Mechanism | Files |
|---|---|---|---|---|
| `engine::Document::field` per accuracy or text term | 29% | 1% | S2: `FieldRef` cached per plan node | schema, generate_terms (phase 1) |
| Generator setup, prefixes, string assigns | ~10% | ~10% | S2: configured once per field | schema, generate_terms (phase 1) |
| `StrataDocument::add_term`/`add_posting`: `intern` | 19% (all of `add_term`) | 26% | hash computed once, table sized from the thread arena's last document, no rebuild growth | memory-floor's document.* (phase 3) |
| `StrataDocument::field_of` per posting (a name compare each time) | small | 6.5% | the field index resolved once per text value | memory-floor's document.* (phase 3) |
| Tokenizer `word_scanner::word` | 5% | 38%: per-character `push_back` 6.4%, UTF-8 append 2.2%, infix 2.4% | append ASCII runs in bulk | Kronuz/analysis (its own quest, analysis-bulk-append) |
| Stemming | none sampled | none sampled | - | - |

Target (A2), stated honestly. "Schema::index with its terms" is the profile's mapping, copies and term rows:
C-logs 0.068, C-wiki 0.076 CPU-s/1k (45.2% / 32.7% of busy).

| After | C-logs CPU-s/1k, share | C-wiki CPU-s/1k, share |
|---|---|---|
| phase 1 alone (S2) | 0.019 (-72% CPU): **meets** | 0.047 (-38% CPU): not yet |
| plus phase 3's `intern`/`field_of` and analysis-bulk-append | 0.017 (-75% CPU) | 0.036 (-53% CPU): **meets** |

A2 is CPU-seconds per 1,000 documents. Phase 1 proves it on C-logs. Phase 3 with analysis-bulk-append proves it on
C-wiki: the tokenizer and per-document term interning are most of what phase 1 leaves there.

### S3. The stored record: packed once, compressed by strata (phase 4; data.*, shard.cc, shard_group.cc)

Now: the record is packed in prepare (E4). It is then unpacked and repacked in the turn to set `_version` and
zstd-compressed there per record (E5, 3.5% / 5.9%). On JC it is unpacked and repacked again when the landing
version moved (E8). strata then packs stored records into blocks: the search layout's are 64 KiB, zstd level 3,
no dictionary (strata reader.hh:606-612, writer.hh:397-398). So a Xapiand record is compressed twice, the second time to no gain.
A 135-byte C-logs line also compresses poorly on its own.

Mechanism:

1. **No per-record codec.** The main locator stays `inplace`, raw MsgPack, and strata's stored block codec
   compresses it with its neighbours, as Tantivy's doc store (16 KB blocks) and Lucene's stored fields (80 KB
   chunks) do. Records already written compressed still read; `Locator` keeps both types. Stored blobs (a
   locator `stored`) keep their own codec. This is a **format change** (record bytes, and log bytes per
   document), pre-release and allowed on proof: A6 reports index bytes and log bytes per document for both
   corpora. The cost moves, it does not vanish (N1): the block codec now compresses raw MsgPack in the segment
   build on JC (counted in JC's row above, +0.003 / +0.008) and again in merges. Log and replication bytes per
   document grow, most on C-wiki. If they matter, a codec over each log entry (a batch of documents, one
   compression per entry) recovers them; A6 decides.
2. **`_version` written once** (owner decision O1). Recommended: the record does not carry `_version`. strata's
   key version and `DB_SLOT_VERSION` already hold it, and every read path injects it when the record lacks it
   (search_views.cc:1943, :2097). E5's and E8's rewrites then disappear. The fallback with no visible change:
   prepare records the offset of `_version`'s value in the packed record. JC splices the packed version there
   (a memmove of the tail, no unpack), and the map header stays as it is. S4's gain depends on this choice
   (N2): an encode made before the turn cannot know a re-RESTORE's landing version, so without (a) or the
   splice, JC restamps every overwrite (shard_group.cc:385-413). S6's entry views need the same version
   override. A6 measures a re-RESTORE of the same corpus.
3. The blob check (E6) becomes a flag the walk sets. A plain `RESTORE` object never names a blob, so the turn
   parses nothing.

### S4. One encode, outside the turn (non-turn half phase 3; turn half phase 4, D5)

Now: `restore_slice` holds the shard's turn through `do_replace_term` for each write (shard.cc:1182-1270), which
runs `stage_blobs`, `prepare_write` with `finalise_write`, and `command_write`, plus `doc.serialize()`. The batch's
commands are then split into entries and proposed one at a time, each awaited to its apply verdict. The turn is
held for the whole chain.

Mechanism, in two halves:

1. **Phase 3, memory-floor's document files (part of A3).** `StrataDocument` builds into the thread's reusable
   arena (its term table, bytes and position nodes keep their capacity across documents) and gains
   `serialize_into(buffer)`: its log form written once into one exactly-sized buffer (or a slice of a per-batch
   byte arena). That buffer is the only per-document allocation that outlives the thread's scratch.
2. **Phase 4, cluster's files (A4).** The prepare chore (handler.cc's `prepare_plain`, `finish_prepared`) ends
   with those bytes; the write carries them, not a live document. For a `RESTORE` write (an unconditional
   `replace_key`) the landing version is decided on JC (shard_group.cc:380-392), so the turn appends the bytes
   into entries without re-encoding: E7 happens once, E5 and E6 are gone (`finalise_write`, `stage_blobs`,
   `restore_slice` in shard.cc). Writes that are not a `RESTORE`'s (PUT with a version, update, delete) keep
   today's in-turn prepare: they read the index's state for the version check.

### S5. The write path per shard group: the turn only orders (phase 4; handler, shard, command)

Writes for different shards already run in parallel: `apply_shards` places them, and up to
`min(n_shards, workers / 2)` children each hold one shard's turn (handler.cc:3029-3240). What is serial is the
chain inside one shard. It takes 76-80% of the run, which is why 16 clients index no faster than 4 (21.6k
against 22.4k docs/s on C-logs).

Mechanism: hold the turn only for ordering and placement; await commit and apply outside it. Placement (an
append to the group's log on its loop) stays one entry at a time, in order: only the wait for quorum and the
apply verdict is pipelined. That keeps a slice's entries in slice order through every refusal (D3).

| Step | Today | Target |
|---|---|---|
| Encode documents (E5-E7) | in the turn, in chores | before the turn, in the prepare chores (S4) |
| Staleness check of a placed docid (`written_key`) | in the turn | in the turn, after the conditional wait below |
| Id counter (`id_high_`) | in the turn | in the turn |
| Place the slice's entries | in the turn, each awaited to its verdict before the next | in the turn, in order, each placed before the next; none awaited |
| Await commit and the verdicts | in the turn | after the turn passes on; results matched by position as today |

Lifecycle of one entry of a slice (states x events; "later" means the slice's entries after this one):

| State | Event | Effect |
|---|---|---|
| encoded | placed (index i) | record i as the shard's `placed_` high-water mark; place the next entry |
| encoded | refused at placement: LogFull | in the turn: run the checkpoint (shard_group.cc:890-930, the pressure checkpoint's place), then place again; later entries wait, so order holds |
| encoded | refused at placement: Busy, closed | this entry and every later one fail (retriable), in order; nothing later is placed |
| placed | superseded or lost (leader change) | this entry and every later entry of the slice fail (retriable), in order, as today (shard.cc:1300-1309); never proposed again, since the request's next slice may already be placed (lead ruling R1) |
| placed | committed (quorum) | nothing for the shard; the request's ack waits for it |
| committed | applied (JC verdict) | `applied_` and `modified` advance here, never at placement; the write's result is recorded |
| applied | answered | the request answers once every entry it placed is applied (or at placement for `ack=none`) |
| (turn) | passes on | allowed once the slice's entries are placed; nothing awaited |

Rules for the next holder and for commits:

- **Conditional wait.** Only a holder that reads the index waits: a non-`RESTORE` write (version check), a
  staleness check of a placed docid, a placement read, or a commit. It waits until the group has applied
  through `placed_` (`applied_at(placed_)`), a placement index, not `read_applied`'s commit-time read index
  (shard_group.cc:938-955), which does not cover a placed but uncommitted entry. A `RESTORE` holder that only
  places does not wait. Today the wait is unconditional whenever `unapplied_` is set (pool.cc:371-374); that
  would keep the turn and JC serial and the pipelining would not happen.
- **Commits.** `commit()` joins or skips by `applied_` (shard.cc:455-480), and the catalog's scheduled commit
  runs on `modified` (cluster's shard.cc:538). Both advance only at the verdict. A commit that finds `placed_`
  above the group's applied index (the log index `applied_at` waits on, not the `applied_` write count) waits
  for `applied_at(placed_)` before it joins, skips or builds. Its own entry is placed after
  the request's last entry, so it covers them.
- **strata changes.** The group's proposer must return the placement index before the verdict (two stages:
  placed, then applied), and the group must offer `applied_at(index)`. If strata's group does not expose them,
  they are a strata group change, named for strata-parallel-ingest or a quest of its own.

The invariants, with these rules:

- **Order.** A group's log orders its entries in turn order, and a slice's entries in slice order, including
  after refusals and losses. Within a request, a shard's writes keep input order.
- **Durability.** A write is acknowledged only once its entry is durable at the request's ack level and applied.
  A crash before quorum loses only unacknowledged entries, as today. The id counter rides in the slice's last
  command (shard.cc:1215).
- **The commit row** (the group's commit or checkpoint entry). The request's closing commit is placed after its
  last slice's entries and applies after them in log order.
- **Versions and docids** of a `RESTORE`'s writes are assigned on JC, in log order (shard_group.cc:380-392).

Proof (A5): a TSan run of the parallel `RESTORE` tests; a crash test that kills between placement and quorum and
checks that every acknowledged write is present and every unacknowledged one is present whole or absent; a
LogFull refusal mid-slice with a repeated key (fails without the in-order rule: the older document would win); a
commit flight concurrent with a slice in flight (fails with `applied_` counted at placement); a non-`RESTORE`
write after a `RESTORE` slice reads its writes (fails with the wait on `read_applied`); a seam that supersedes
slice k after slice k+1 is placed, with a key repeated across them (fails if the lost entries are proposed again,
R1); and a mutant that passes the turn before placing.

### S6. Apply from entry views on JC (strata and memory-floor; after phase 3)

Now: JC decodes every entry into a new `StrataDocument` (E8). Its hash table is rebuilt and a vector reserved per
field. `fill` then copies every term into a `std::string` and every position list into a vector (E9). Then strata
inverts it into the write buffer.

Mechanism: strata accepts a document as a view: field and term bytes that point into the entry, with positions
decoded lazily, valid for the apply call. `fill` and the second `StrataDocument` go. This is a strata API change,
**its own quest in strata** (prospect document views), with the Xapiand side in `src/engine/strata/` once
memory-floor and drop-open-verify release those files.

S6 trims JC's apply (0.011 to 0.007, 0.023 to 0.015) and leaves the segment build. It is not the way past the
JC cap; strata-parallel-ingest is.

### S7. A RESTORE ends without its checkpoint (indexing-throughput; durability, the lead's check 2026-12-23)

Before: every RESTORE request checkpointed at its end, whether it asked `?commit` or not. `restore_database_view`
opened its `DocIndexer` with `DB_DISABLE_AUTOCOMMIT` and called `indexer->commit()` on every exit, success or
failure: `DocIndexer::commit`, `ShardEndpoint::commit`, `commit_group`, `checkpoint(*group_)` and its
`sync_and_commit`, whose device flush was 14.0% of C-logs' wall after T3 (docs/perf/indexing-restructure.md).
speed-floor's driver sends `?commit` on its last batch only, so every other request paid a checkpoint it did not ask
for: the Xapian path's closing commit, kept after journal-replaces-wal made the group's log the WAL.

Mechanism: a RESTORE closes with the checkpoint only when it asks `?commit` or a refresh level (`refresh=true`,
`wait_for`: the checkpoint is what refreshes a RESTORE before its answer). Otherwise it opens with the autocommit on,
`DocIndexer::commit` writes what is pending and skips the checkpoint, and each slice's `finish_write(false)`
schedules the debounced autocommit, as a PUT without `?commit` does. Every write, PUT or RESTORE, is acknowledged at
the log's durability; `?commit` is the one opt-in to a checkpoint. A RESTORE that fails answers its error as before;
what it wrote before the failure is logged and acknowledged per write, so it stands and replays as a PUT's would,
and the autocommit checkpoints it.

What an acknowledged write rests on: at `ack=none` its placement in the local log (strata/group/answer.hh), at
`ack=quorum` the proposer's apply of that placement. Either way the log's turn sync came first, and the reopen replays
the log past the last checkpoint. The checkpoint adds publication (the index's revision, the log's truncation point),
not a write's durability, except where the log's sync is weaker than the checkpoint's device flush:

| Platform, flush mode (D177) | the log's sync before an acknowledgement | the checkpoint's device flush | an acknowledged RESTORE write, before and after S7 |
|---|---|---|---|
| macOS, plain (the default) | `F_BARRIERFSYNC`: ordered ahead of later writes, left in the drive's cache | `F_FULLFSYNC`: `PosixIO::flush_device` in `sync_and_commit`'s `settle_journal` and `settle` (T3's profile: 985 samples); an ordering point instead where the loop's durability names one device | before: power-loss durable once the RESTORE answered (its checkpoint flushed the journal device first); after: survives a kill and an OS crash; a power loss can lose every acknowledged write since the last checkpoint (the crash test keeps 0 of 250 every run), as a PUT's write can today |
| macOS, `--full-flush-ordering` | `F_FULLFSYNC` | `F_FULLFSYNC` | durable at its acknowledgement, before and after |
| Linux | `fdatasync` | `syncfs` | durable at its acknowledgement, before and after |
| FreeBSD | `fsync` | the directory's `fsync` | durable at its acknowledgement, before and after |

So on macOS's default plain mode S7 gives a RESTORE a PUT's durability, where before its answer also meant a full
flush: a client that needs the power-loss guarantee per request asks `?commit`, or runs the node with
`--full-flush-ordering`. Elsewhere nothing changes per acknowledgement.

Proof: tests/test_indexing_restructure_crash.cc puts the index's files and the group's journal on faultlab's faultfs
(the journal through `Groups::set_journal_io`), writes a checkpointed slice, then a slice of replaces and new keys
acknowledged with no checkpoint, cuts the power and crashes keeping durable bytes only. With full syncs and with
Linux's calls, every acknowledged document is there at its version after the reopen, at `ack=quorum` and `ack=none`;
in macOS plain mode the checkpoint survives whole and what survives past it is an ordered prefix, measured empty (0 of
250 acknowledged writes every run), so that arm does not check the order of a non-empty prefix.
Its mutant skips the strata write of every entry above strata's durable head at a recovered open (the replay past
the checkpoint) and must fail. tests/test_indexing_restructure_turn.cc's `closing` shows a RESTORE without `?commit`
answers with no checkpoint, reads its writes at once and is checkpointed by the autocommit, at both ack levels, and
that `?commit` and the refresh levels close with one; its mutant restores `DB_DISABLE_AUTOCOMMIT` on every RESTORE.
`failed` shows a RESTORE one of whose writes fails at the server (an encode that throws) answers that error, and the 299 writes it acknowledged stand and are checkpointed (the failed write's stale index is replaced, and that close may checkpoint first). Upper bound on C-logs:
1 / (1 - 0.14) = 1.16x docs/s, less on this latency-bound load.

Independent of group-commit-flush's B2 hazards (shard.cc `modified`, pool.h `committed_`, the single
`commit_flight_`): no turn is released early, and the commit left is the one the autocommit already runs.

Memory: what a RESTORE holds between checkpoints, and its bound. Without the closing checkpoint, a RESTORE's writes
stay in two places until a checkpoint cuts them:

1. The index's write buffer (prospect's `tuple_buffer` chunks, filled by `group::write`).
2. The group log's retained entries (consensus `take_staged`, `persist`).

At the high-water mark these two account for S7's extra heap; the turn's batches, the request bodies and the
allocator are the same as T3's (docs/perf/indexing-restructure.md, "indexing-throughput S7"). The bound is the
log's pressure checkpoint, one mechanism for every write. An in-turn proposal, PUT or RESTORE, checkpoints before
its turn passes on once the shard's retained log reaches `LOG_BYTES / 2`: 8 MiB placed, or 32,768 entries
(shard_group.cc `propose_entry`, `ShardGroup::pressed`). Within a load nothing else cuts: no strata indexing
budget is configured (engine/strata/shard.cc `index_options`), and the autocommit waits 1 to 10 s. Per shard
being written, that is at most 8 MiB of log, the write buffer of its documents (2.2 bytes per log byte measured,
about 18 MiB), and the cut's segment build overlapping the next turn: about 30 MiB, the 38 MiB drop measured at
C-logs' first cut. It scales with the shards written at once, not with a RESTORE's size. T3 bounded a RESTORE more
tightly, by its request (1,000 documents under speed-floor's driver); S7 gives it the bound a PUT stream already
has. The cost shows as a transient: the first cycle overlaps the load's start, so the peak is 33.5% higher on
C-logs and 11.4% on C-wiki, while the settled footprint is lower than T3's (about 80 against 95-100 MiB on
C-logs; T3 builds a segment per request, S7 one per cut: why the settled level differs is not profiled).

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
| 1 | S2: the field plan as the one walk's per-field memo; S2t's generator setup and `FieldRef`s | src/database/schema.*, src/database/schema/**, src/multivalue/generate_terms.* | now | A2 on C-logs |
| 2 | S1 (library); S2t's tokenizer | Kronuz/msgpack (quest msgpack-zone-decode); Kronuz/analysis (quest analysis-bulk-append) | now | their own suites, fuzz |
| 3 | S4's non-turn half, S2t's `intern`/`field_of` | src/engine/strata/document.*, src/engine/document.* (memory-floor's), src/engine/strata/shard.cc (drop-open-verify's) | when released | A2 on C-wiki (with analysis-bulk-append), part of A3 |
| 4 | S1 (Xapiand side), S3, S4's turn half, S5 | src/server/search_views.cc, src/database/handler.*, shard.*, shard_group.*, command.*, pool.* (cluster's); src/database/data.* (unheld) | cluster lands | A3, A4, A5 |
| 5 | S6 | strata (prospect document views); src/engine/strata/ | after 3 | JC's apply share |
| - | JC off the serial path | strata, quest strata-parallel-ingest (lead's) | its own | A6's 2x |
| - | measure | docs/perf/indexing-restructure.md | each phase | A6 |

Not in this quest:

- **The reactor's lag probe** re-arms a 1 ms timer while busy: 1.8% / 2.7% (reactor_lag.h:105). It needs a
  coarser interval under load, in the reactor library.
- **A commit per request** (owner decision O2, below).

## Proof per phase

- **Identity.** A test (tests/test_indexing_restructure*) indexes every document of both corpora, a fixture
  of edge documents from the schema tests (new fields, arrays, nested objects, casts, nulls, reserved keys,
  namespaces, explicit `_id` and `_version`), with ids given per line, and the probe corpora: the correctness
  review's base-against-head differential (every scalar type on a typed schema, D92 numbers in JSON and
  MessagePack, nested keys equal to root fields, persisted root flags, a uuid `_id`), plus one input for each
  conjunct of the memo's accept set that has one. It compares against golden bytes captured from the walk at the
  branch base and committed with the test.
  Documents around one with a reserved key the walk processes (`_store: false`) are outside the goldens: the
  base fed each field on its first touch, under whatever document's keys, and replayed that specification to
  later documents (R1, F-FC). The feed cache now serves only specifications fed from the schema alone, and
  tests/test_feed_cache_root_keys.cc checks those documents by value.
  Its digest tells two prepared documents apart exactly when their `StrataDocument::serialize()` bytes differ by
  more than the order of terms inside one field: version, key, stored data, values, fields in arrival order (the
  order `fill` declares new fields in, which gives them their ids, src/engine/strata/shard.cc:709-728), and each
  field's terms with wdf and positions, sorted by bytes. That order is the one the index erases: prospect keys each
  posting by (field, term) and sorts the keys before writing (prospect writer.hh:184-191). It is also
  platform-bound: `GenerateTerms::geo` emits trixels from an unordered set. The digest also covers the schema a
  document writes, as its bytes. The engine document and the schema are all the index receives, so equal digests
  mean an equal index. The journal line is not pinned: within-field term order reaches it through `serialize`, so a
  phase claiming identical journal bytes (S4) needs its own check.
  Phases 3 and 4 add the same comparison at the entry bytes and at the documents read back. Where O1 or S3
  changes the record, the comparison is of the decoded stored object, with the format change named.
- **Coverage (D1).** The identity test reports, per corpus, the root fields the memo took and the documents it
  took whole, and asserts that every document of C-logs and C-wiki that leaves the schema as it is has every root
  field taken by the memo. A mutant that leaves `complete` unset in the plan builder fails that assertion.
- **A mutant per mechanism**, each failing the identity test or its own test. For the memo, the unit is the
  conjunct of its accept set (30, listed in docs/mechanisms/indexing-pipeline.md with each one's end: killed,
  equivalent or carried):
  - a plan entry with a wrong prefix;
  - the memo storing a value as given (uuids, dates);
  - the memo's document declaring its fields in another order, its stored record unchanged (`field-order`);
  - the root's specification left unfed on an unwritten schema instead of the plan's (`root-spc-unfed`, e2);
  - a plan specification left uncompleted (the coverage assertion);
  - values left unsorted;
  - a map header left unpatched;
  - a `FieldRef` generation that is not bumped;
  - a turn passed on before its entries are placed;
  - `applied_` or `modified` advanced at placement, and the next holder's wait on `read_applied` (S5's tests).
- **Measurement** (A6): speed-floor's driver, exclusive, macOS and Linux, five rounds with A/A beside A/B. It
  reports docs/s, CPU per document, peak memory, index and log bytes per phase, and losses.

## Decisions for the owner

- **O1 `_version` in the stored record.** (a) Not stored; reads inject it, as they already do for records without
  it. This removes two rewrites per document, and one is on the serial JC. Visible change: when an input object
  places `_version` before other keys, a read, a dump and an export return it last (N5). The internal readers
  of `_version` fall back to `DB_SLOT_VERSION` (schemas_lru.cc:135-147; index_resolver_lru.cc's `settings_version`,
  for index and shard settings alike). Dumps and exports, a Lua script's old document and a JSON patch's base
  inject it from the slot when O1 lands.
  (b) Stored, spliced in place on JC: no visible change, one memmove per document on JC. S4's gain on a
  re-RESTORE needs one of them (N2). Recommended: (a).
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
