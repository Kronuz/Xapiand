# Indexing allocations: a document borrows its storage

> Status: DESIGN, revision 5, for quest indexing-allocations (owner D223: in the first release), for the `design`
> lens. Baseline: master at indexing-throughput's merge-base (Xapiand:fda5726eb), Release, speed-floor's load
> (`--processors 4 --shards 1`, 4 senders of 1,000-document RESTOREs), every allocation counted by count_interpose and
> attributed to its first return address in the executable and that frame's caller. Jobs: 261223-114700-822810 (the
> top 60 sites, indexing-throughput's) and 261223-142415-3b03b8 (every site, grouped by layer; probe scripts in the
> home's `.scratch/xapiand/indexing-allocations/`). Library lines cite the pins Xapiand builds: strata be39b21b,
> prospect 4e676ab, msgpack 38e58a0. It completes docs/design/indexing-pipeline.md's S1, S4 and S6 and its
> "Allocation ownership" table, and replaces that table where they differ (D1).

## The target

| Corpus | Master (A3's base) | A3: 5x below | This design, after S6 |
|---|---|---|---|
| C-logs 200,000 | 295.2 per document | **59.0** | about 54 |
| C-wiki 50,000 | 455.3 per article | **91.06** | about 82 |

Counted, not sampled, with identical output: the identity harness (`xapiand_test_indexing_restructure`, prepare
digests against the goldens) and the turn tests (`xapiand_test_indexing_restructure_turn`, both corpora) at every
step; the steps that change JC's apply and merges (S5, S6) add the index's digests after a full load of each corpus,
against master's. The margins (about 5 / 9 per document) are the size of their known uncertainties; "The remainder"
states them, and S7 is the step that covers them.

## Where every allocation comes from

Job 261223-142415-3b03b8 at Xapiand:fda5726eb, every site and its caller, grouped by the frame that names the
layer (`sites_all.py`). Its totals, 306.3 and 438.5, differ from A3's base run (295.2 and 455.3) mostly in the
merges, whose count follows when checkpoints fall (14.2 against 28.6 per C-logs document, 105.3 against 98.6 per
C-wiki article); the rest differs by 3.3 and 10.1 per document, unattributed (the base run's binary is gone).

| Layer | C-logs | C-wiki | Largest sites | Shape |
|---|---|---|---|---|
| MsgPack tree (`_init_map`, `Body`, zones) | 76.1 | 65.2 | a map's index 48.0 / 36.1 (hash nodes 19 / 14, two `Body`s per key 24 / 18, buckets 5 / 4); scalar zones 6.0 / 8.0; `finalise_write`'s map 22 / 16 (its 8 / 6 nodes and bucket inside the index's) | node |
| `StrataDocument` build, prepare side | 56.4 | 52.7 | `add_value` 6, `field_of` 10, `intern` growth 8.2, `add_posting` 4.1 / 7.4, `Document::field` 4, `group` 4, `get_data` 2 | grown, node |
| JC: prospect transaction (`append_write`, `fill`) | 37.6 | 99.8 | a `std::string` per term over 22 bytes 23.0 / 7.9; a positions vector per term 6.6 / 82.8 | node, copy |
| JC: second `StrataDocument` (`apply_entry`) | 31.4 | 31.8 | values map 7.0 / 3.1, fields 6.0 / 4.0, `intern` 8.3 / 11.3, nodes 4.1 / 7.4 | copy, grown |
| Merges (background) | 28.6 | 98.6 | a positions vector per posting 22.1 / 67.1; `positions_reader::read` 0.6 / 22.0; strata's `merge_plan` hash 3.3 / 1.6 | node |
| Schema walk (`index_item`, `Schema::index`, `take`) | 24.0 | 24.2 | `map_values` and per-field sets 12 / 4; frames 5.8 / 6.0; `_pending_terms` 2 / 2; id strings 2 / 4.1 (C-wiki: `take`'s copies 5) | node |
| Record (`Data`, `finish_prepared`, `finalise_write`) | 20.7 | 21.0 | `serialize` 4, `parse` 3, `flush` 3.3, copies 2, `compress_zstd` 1; `finalise_write` 6.3 / 6.5 | grown, copy |
| HTTP, JSON, reactor | 12.8 | 15.5 | an asio post per document 4.6 / 5.0, rapidjson per line 5, `Request::append` 3 | grown |
| Other | 9.3 | 11.6 | `make_shared` pairs the size of a msgpack zone and its chunk, unsymbolized caller, 4.0 / 2.1; a deque block 2; chore functions 2 | node |
| Journal, consensus, endpoint | 6.6 | 12.7 | `leadership` 4; `write_document`'s command vector and copies 2 / 4; `do_replace_term` 0 / 3 | copy |
| Term generation | 2.0 | 1.0 | `GenerateTerms::datetime` strings | grown |
| strata's write buffer | 0.9 | 4.3 | chunk growth (`chunked::more`) | amortized already |
| **All** | **306.3** | **438.5** | | |

The write buffer, the one store that outlives the document, already allocates less than one per document: its
chunks are the pattern the other layers lack.

## The class

Every layer builds its own copy of the document in storage only that copy owns, so the copy is born empty and is
freed when the document is done. The copies are the request's MsgPack tree, the stored data object, the record,
the `StrataDocument`, its log bytes, the command, JC's second `StrataDocument` and prospect's transaction (E1-E9 in
indexing-pipeline.md). The cause takes three shapes, and a site fix removes one instance of one shape:

1. **A node per element.** MsgPack's map index makes two `Body`s and a hash node per key (msgpack_init.h:53-58);
   `StrataDocument::values_` is a `std::map` (document.h:137); `Schema::map_values` is a hash of `std::set`s
   (schema.h:584); prospect's `term_entry` owns a `std::string` and a `std::vector` per term (prospect reader.hh:59-63);
   merge copies each posting's positions into a vector of its own (prospect merge.hh:73).
2. **Grown from empty.** `StrataDocument`'s terms, bytes, table and position nodes (document.cc:238-256), the
   `Grouped` vectors, `serialize`'s string, `Data`'s buffers and `fill`'s vectors restart at zero capacity for every
   document and double their way up.
3. **A copy at a hand-off.** `get_data()` copies the record (document.cc:431); `finish_prepared` and
   `finalise_write` decode and re-pack it (handler.cc:320, shard.cc:99); JC decodes the log bytes into a second
   `StrataDocument` (shard_group.cc:375, document.cc:498) and copies it again into prospect's types (shard.cc:697).

The class is removed when no per-document object owns heap storage: each borrows from a scope that outlives the
document and whose lifetime is one the code already has (D1). An owning link inside borrowed storage is the class's
inverse, a cycle, and L4 excludes it.

## D1. Scopes own the storage; a document borrows

| Scope | Storage | Lives | Holds |
|---|---|---|---|
| Generation | One region per pending generation: `DocIndexer::_region`, declared before `_pending` and `_pending_terms` (handler.h:547-548) so it is destroyed after them; 64 KiB blocks from the heap, each chore bump-allocating in a block of its own and handing its unused tail back when its round ends | From the swap that opens it (handler.cc:3487) to the flush chore that clears its generation (:3496) | The generation's prepared documents: the `engine::Document` wrapper, its `StrataDocument` and record (the log form is the command's, D3.3) |
| Frame | `Schema::index`'s coroutine frame | Across its suspensions | `Fields` (index.cc:107, read at :387) |
| Thread | `thread_local` scratch, taken and released inside one synchronous section | The thread | The document builder, the walk's temporaries, `Data`'s packer, term strings |
| Entry | `ShardApplication::resolved_` (shard_group.h:147-157) and a member arrays object beside it | From entry e's `effects` (shard_group.cc:248) to entry e+1's | JC's views: the command's bytes (`decode_entry` or the staging reads, :262-290), its arrays |
| Write buffer | strata's lanes (index.hh:2049-2069) | Until the flush | Inline records, and whole records' encoded bytes (D4) |
| Merge | One positions buffer per merge (D5) | The merge | Postings' positions |

The generation is the scope because it is the lifetime the prepared documents already have: they stay in `_pending`
across `take()` batches and stream batches (search_views.cc:2306-2323) until `pend` reaches the bound
(handler.cc:3505-3513) or the request closes (:3769), and apply_pending's swap (:3487) is the one point where a set
of them is handed off whole. A region per batch would free documents still pending; a region per request would keep
every document a streamed RESTORE prepares.

Lifetime rules, the contracts between the layers:

- **L1. Nothing in a region outlives its generation.** Invariant: every live document in a region is in its
  generation's `_pending`, or in `run[at, stop)` and pended before the next swap. Its mechanisms:
  1. The swap rotates the region with the pending set and clears `_pending_terms` in the same statements
     (handler.cc:3487-3489), before apply_pending's first `co_await`; the region moves into apply_pending's frame and
     is released after `objs.clear()` in the same flush chore (:3496). The swap runs whenever the charge reached
     the bound, documents pending or none (apply_pending's empty check, :3484, tests both), so a region whose rounds
     accepted nothing is still released.
  2. The one overlap of a round with an apply, `when_all(apply_pending(), pull_round(round))` (:3668), swaps before
     the round prepares: task's `when_all` resumes its children in order, each to its first suspension. A round
     reads `_region` when it starts, and no other swap runs during a round.
  3. The round's stragglers, objects past `stop` that a chore prepared before a schema change cut the round
     (:3576-3593, `accept` :3609-3634), are dropped right after each `accept` (:3657, :3673), while their region is
     still the current one; the next round prepares them again. Their bytes stay in the region until its release
     and are charged with the round's growth (Limits).
  4. The inline path (`take_one`'s `prepare_inline`: a script's objects and stored reads, :3715-3752) prepares into
     the heap: the document is copied out of the builder into whatever resource its caller names (D3).
  5. In Debug, `pend` asserts that a document's resource is the current region or the heap, and the swap seals the
     region it rotates out: an allocation from a sealed region asserts. Nothing grows a region after its swap (the
     apply never writes to a pended document, D3.3). The swap also seals each pended document, and every mutator of
     `engine::Document` and `StrataDocument` asserts it is not sealed, so a write that fits its capacity asserts too.
     The seal follows the contents: a move carries it and unseals its source, a copy starts unsealed, and every
     assignment, copy or move, asserts its target is not sealed.

  The commands copy the bytes they carry when `write_document` builds them (the journal layer's rows), and the
  reply's `_packed` is built inside `apply_range` (:3493), so the region need only outlive `apply_range`.
- **L2. Thread scratch is never held across a `co_await`.** Each holder, against its section:

  | Holder | Section | Suspension points around it | Scope |
  |---|---|---|---|
  | `Fields` (index.cc:107-387) | built before the id placement and `call_script` | :185, :249 (`lk_shard.pin`, `engine_for_read`), :324 (`call_script`) | **frame**, not scratch (a `std::deque`, schema.h:573: 1 per document stays) |
  | Document builder, `map_values`, per-field sets, partial paths, `specification_t` copies, id and term strings | `index_fields` (:387, a plain function, schema.h:663) to `co_return` (:402) | none after :324 | scratch |
  | `Data`'s packer, `serialize`, `compress_zstd`'s input | `finish_prepared`, inside `prepare_plain` | none: `Schema::index` is CPU only there (handler.cc:2991-2992) | scratch |
  | `_pending_terms` | a member, views of the generation's terms | crosses `co_await`s by design | generation (L1.1) |
  | JC's arrays | `transaction` | the group applies one entry at a time | entry: a `ShardApplication` member |
  | Merge positions | one merge | merges are synchronous | merge: a member of the merge |

  A Debug guard per scratch asserts it is not taken twice, which catches a coroutine that resumed on a thread inside
  another's section.
- **L3. JC's views end when strata's `index::apply` returns.** strata copies or encodes what it keeps (D4's
  contract) and asks for the transaction again when it retries an entry (group.hh:1128-1133), which reads
  `resolved_` again; replay takes the same path.
- **L4. Every link owns or is weak, and ownership points down.** A link stored in a tree owns what it points to (a
  `shared_ptr`, a pool count) or is a `weak_ptr`; a pool owns only its chunks, so no storage owns the map that owns
  it (D2, D227). References and views (`MsgPack&`, string views of the zone) borrow as on main.
- **L5. strata owns what it keeps.** Its write buffer, its hooks and its replay keep owned bytes, made with strata's
  own codec (D4).

Alternatives, and why they lost:

1. *A per-document arena.* It allocates the arena's first block and its resource per document (2 at least), and a
   prepared document outlives its prepare chore.
2. *A region per `take()` batch, or per request.* The first frees pending documents; the second grows with the
   request and undoes memory-floor's pending bound (docs/perf/memory-floor.md:392-408).
3. *Polymorphic allocators through every type* (MsgPack, `specification_t`, prospect's types). It changes three
   libraries' public types; views over a scope's bytes do the same with no allocator in a public type. pmr stays
   private to `StrataDocument` and `Data`'s packer.
4. *A faster general allocator* (mimalloc, jemalloc). It lowers the cost of each allocation, not their number; it
   stays available as a CPU measure.

## D2. MsgPack: one allocation per indexed map, none per scalar, every link owning (a Kronuz/msgpack quest)

Now: indexing a map of k keys makes 3k + 1 allocations (two `make_shared<Body>` and a hash node per key, the bucket
array; msgpack_init.h:43-58); a scalar `MsgPack` made from a value creates a zone of its own, an object and its chunk
(`Body(T&&)`, msgpack_class.h:641-646). Ownership: a map's table owns each key's and value's `Body` (a `MsgPack` pair,
msgpack_class.h:573), a value owns its key (`_key`, :590), `_parent` is a `weak_ptr` (:587), every body shares its
tree's zone (:585). A part leaves a tree only by a move (msgpack_ctor.h:174-178): a copy is deep, into a zone of its
own (:167-171), and a store copies the value into the tree's zone (msgpack_modify.h:360), so no tree stores a handle.

Mechanism, inside msgpack, no caller changes: main's ownership unchanged, its memory from one pool per map. D2.1 and
D2.2 are the msgpack-map-blocks bake-off's candidate (b) with grow-only buckets (msgpack:4da816d, branch
quest/xapiand/msgpack-map-blocks-b-grow-only, on d742bf3 and main's 38e58a0; msgpack docs/design/map-ownership.md at
msgpack:a1e93c8). D2.3 is not in the candidate (`Body(T&&)` still makes a zone): it is new S1 work.

1. **A map's index memory is one chunk.** The first search of a k-key map makes one allocation: a pool header and a
   chunk sized for max(8, k) keys' control blocks (an `allocate_shared<Body>` for the key and the value), hash nodes
   and a power-of-two bucket array; the table's allocator names the pool. A map grown past its chunk chains one twice
   the size, so up to 8 `_put`s into a new map stay in one allocation and k keys put one by one take
   ceil(log2(k / 8 + 1)) (1, 1, 2 and 7 for 1, 8, 9 and 1,000 keys, the bake-off's count). Freed
   control blocks and nodes go on per-size free lists that later puts pop. The buckets only grow: a fill rehashes
   only when bit_ceil(max(4, capacity)) is over the bucket count, so a map refilled smaller (an overwrite through
   `put`, a `_deinitialize`) keeps its peak array. An outgrown array stays in its chunk until the pool goes; growth
   doubles, so those arrays sum to under the peak one, and a pool's memory is bounded by its map's peak. Chosen over
   per-size free lists for arrays, which also keep the count: it adds no state (six lists would need a slot per
   array size, and a full list strands arrays again), leaves the ownership table as it is, and a refill skips two
   O(k) rehashes. Its cost: a cleared map keeps its peak array, memory its pool held anyway, and `clear` zeroes it.
2. **Every link owns (L4).**

   | Link | What it owns | Why it closes no cycle |
   |---|---|---|
   | A table entry's key and value (`MsgPack`: a `shared_ptr` to the body's own control block) | the body, as on main | points down |
   | A value's `_key` | its key's body, as on main | a key owns no value |
   | `_parent` | nothing: a `weak_ptr`, locked for path updates and root lookups as on main (msgpack_init.h:516, :625) | not owning, never dangles |
   | `_zone` | the tree's zone, as on main | a zone holds objects and older zones, never a body |
   | The table's allocator | one count of its pool, the hold, given back when the table is destroyed or takes another pool | a pool owns only its chunks, by value |
   | Each pooled allocation (a body's control block, a node, a bucket array) | one count of its pool, taken in `allocate`, given back in `deallocate`; the allocator copy the allocation carries names that count | as above |

   The pool, the one new object, owns nothing but its chunks, so a cycle would have to run through main's body links,
   which point down or are weak. A part moved out of a map holds its control block, which holds a count of the map's
   pool, so the chunks live as long as the map or any part of it (main's contract, ARCHITECTURE.md:27). A kept
   part's `_parent` also pins its map's control block, which lives in the grandparent map's pool (msgpack_init.h:70),
   so a held part keeps two pools' chunks, its map's and its grandparent's: memory only, released with the part. The pool
   goes with its last count, on whichever thread gives it back; its count and free lists are under a spin lock,
   uncontended on the tree's thread.
3. **A scalar needs no zone.** A `Body` over a nil, boolean, integer or float keeps the object inline (`_root`,
   msgpack_class.h:586) and its `_zone` empty until the first write that needs storage; `_zone` stays an owning
   `shared_ptr`, empty or not.

Contract: public API, iteration order, wire format and thread rule unchanged; ownership is main's, so `MsgPack&` and
string views borrow for their source's lifetime exactly as on main. Main's hazards stay main's: erasing or growing a
map after a move out of it (hunt.md, the d4k probe) is its own fix.

Costs, from the bake-off's walk (map-ownership.md "Results" and "(b)'s cost step"):

| | main | block model (dropped, D227) | pool (this D2) |
|---|---|---|---|
| Allocations per C-logs / C-wiki-like document (index part) | 65 (62) / 41 (38) | 11 (8) / 6 (3) | 10 (7) / 6 (3) |
| ns per document, walk (job 261223-204447-b16ed0) | 9,290 / 5,012 | 4,929 / 3,178 | 6,441 / 4,000 |
| Bytes held per document, 1,000 held | 11,424 / 6,792 | 23,280 / 13,792 | 26,168 / 15,688 |

The walk is 1.44x / 1.25x faster than main and 31% / 26% slower than the block model (about 18 atomic
read-modify-writes per new key against 8, and a node table). Xapiand's load at 2015f52d2 (counts_all.sh, light,
C-logs / C-wiki), msgpack at the pin 1e9aaaf against the pool d742bf3:

| | pin | pool |
|---|---|---|
| Request path per document (job 261224-162540-460cb3, 261224-162542-98ea5b) | 166.06 / 247.34 | 124.95 / 216.42 |
| msgpack tree per document | 50.11 / 45.12 | 10.06 / 15.06 |
| Counted cells, prepare (261224-162510-f06ed1, 261224-162513-4a812d) | 70.04 / 54.33 | 26.04 / 23.31 |
| CPU-s per 1,000 documents, same-window pairs (460cb3 / 98ea5b; 261224-163157-4ad800 / 261224-163159-2d22a0) | 0.1499 / 0.338; 0.1446 / 0.28 | 0.1436 / 0.3332; 0.1184 / 0.3198 |
| Peak server RSS, MiB (rss_load.sh, the second pair) | 431 / 478 | 425 / 459 |

So the pool removes 41.1 / 30.9 per document from the request path against the index row's 36 / 27.1, and on the
bake-off's Xapiand commit it equals the block model (232.29 against 232.02 C-logs, msgpack tree identical; jobs
261224-163046-24f02b, 261223-215710-80857a); the scalar zones (4 / 6 in that run) wait for D2.3. The count per map
is one, as revision 4's was, and S1's row and A3's margins (5.4 / 9.3) stand. The CPU and RSS pairs are light runs
and show no loss within their spread; A6's number needs a strict interleaved A/B at S1's head. Held parts' chunks
and the free lists return memory only when the pool goes; these bytes are the uncharged rows (Limits, N16), and A3's
peak RSS row measures them.

Test, in msgpack's counting test (a counting `operator new` in its binary), ASan and TSan:

1. **Counts.** One allocation for a k-key map's first search (k = 1, 8, 9, 1,000), one for up to 8 `_put`s into a
   new map, ceil(log2(k / 8 + 1)) for k put one by one, none for a scalar; index, iterate and drop: allocations equal
   frees. Fails at main (3k + 1).
2. **A link that stops owning.** A value and a key moved out of a map, the map dropped, then each read and modified
   under ASan; frees stay below allocations until the last part goes, then equal them. Mutant: `Pool::release()`
   destroys the pool when the table lets go, ignoring `_live` (msgpack_class.h:646): heap-use-after-free on the
   kept part (`--fails-without`).
3. **No cycle.** Every case above, and a nested map modified after its first search (the root's path updates), ends
   with allocations equal to frees. Mutant: the table never gives its hold back: the count fails.
4. **Threads.** Parts released on another thread than their map's, under TSan (the bake-off's d4 probe).
5. **Scalars.** A scalar-born value then assigned a string and a map, read under ASan.
6. **A pool bounded by its map's peak.** A long-lived map's value refilled with maps of 512 and 1 keys, searched
   after each fill: no refill keeps an allocation over 1,000 cycles (alloc_test, msgpack:4da816d). Fails at
   d742bf3: 4 chunks kept; the review's probe there grows by 4,648 / 37,183 bytes a cycle at 512 / 4,096 keys
   (job 261224-162908-08eab6).

Alternatives, and why they lost:

1. *One block per map with borrowed links* (revision 4, quest msgpack-map-blocks): D227.
2. *An exact first chunk* (`MSGPACK_POOL_MIN_KEYS=1`): 20,000 / 12,576 bytes held per document against the 8-key
   chunk's 26,168 / 15,688, for one more allocation per C-wiki document (map-ownership.md:62). Not taken; it is the
   lever if A3's peak RSS row tightens.
3. *One block per map whose links own it.* The API returns `MsgPack&` into the map (`at`, `operator[]`, the
   iterator's `operator*`, msgpack_class.h:530-548), so a handle object lives in the block for every key and value:
   owning the block, the block owns itself; not owning, it is borrowed. Values found by position and a table of
   indexes remove the pointers but not those handles, and returning values instead changes every caller. Five review
   rounds of msgpack-map-blocks found a hole of this class each time.
4. *The walk over raw `msgpack::object`s with no tree* (indexing-pipeline.md S1's intent, Q2): it removes the
   remaining chunks too, but rewrites Xapiand's schema walk and still needs a tree for its `_put`s. It stays a later
   option, taken only if A6's CPU rows ask for it.

## D3. The prepared document lives in its generation's region (Xapiand, src/engine/ and src/database/)

`StrataDocument` keeps its layout (terms, bytes, table, position nodes) and one type; only its resource varies:

1. **Built in scratch, copied once.** From `index_fields` (index.cc:387) to `co_return` (:402) the walk fills the
   thread's builder, a `StrataDocument` over the thread's scratch resource. At :402 it is copied into the resource
   its caller names: the generation's region for `prepare_plain`, the heap for the inline path (L1.4). The copy is
   pmr's allocator-extended copy, so every container is exact: a document leaves no growth garbage, and `held_bytes`
   (document.h:172) still states what the write holds. The bound charges the region's growth instead (Limits).
   The copy takes the whole `engine::Document`: its `fields_`, `table_` and field names (document.h:205-207) become
   pmr containers over the same resource, and its native object is made in the resource, owned by a deleter that
   destroys it through the resource. The term, `std::get<0>` of the prepared tuple (handler.h:329), stays a
   `std::string` in the `Admitted`, outside every region, on both paths.
   A move keeps the source's resource. Move construction does by itself (pmr's move constructor takes the source's
   allocator); move assignment does not (`propagate_on_container_move_assignment` is false, so containers over two
   resources copy element by element onto the target's). So `engine::Document`'s move assignment destroys the target
   and move-constructs it in place from the source, adopting its resource and native object. That covers
   `SliceWrite::doc` (handler.cc:3313, then :3320 / :3322, a default-constructed document assigned) and the move back
   into the tuple of a write missed since placement (:3415): no move allocates, and the document stays in its region.
   In Debug, the move asserts that the target's resource is the source's after it.
2. `values_` becomes a flat vector of (slot, offset, size) over the document's bytes, sorted on insert (documents
   carry 2-10 values); `DocField::name` becomes an (offset, size) in the same bytes. `map_values` (schema.h:584)
   becomes a flat (slot, bytes) list in the walk's scratch, sorted and deduplicated when the document's values are
   added (index.cc:392).
3. `serialize_into` computes the log form's size, then writes it once into the bytes the command carries
   (`w.document.bytes`, shard_group.cc:126), reserved to that size; `get_data()` returns `std::string_view`.
   **The rule: the apply never writes to a pended document; every change is an argument of `serialize_into`.** The
   changes are the `PreparedWrite`'s (engine/shard.h:84): its `key` and `result.version`, plus two new members,
   `record` (the record the write stores, when the apply rewrote it; F1's version patch after S0) and `id_slot` (an
   issued id's slot value). `finalise` (shard.h:69) takes a `const Document&` and returns the record, and
   `serialize_into(bytes, prepared)` writes the log form with the key, the version slot, the id slot and the record
   taken from the `PreparedWrite`. Changes made before `prepare` (the issued id's record, key and id slot at
   shard.cc:1226, then the placed blobs' record in `stage_blobs`) enter it as `WriteArgs` members of the same names;
   each record step reads `args.record` when set, else `doc.get_data()`, so the record is threaded through
   `issue_id`, `place_stored` and `finalise` in today's order, and `prepare` moves the result into the
   `PreparedWrite`. Every write the apply makes to a document today, and where it goes:

   | Site | Writes | Reached from a pended document by | Becomes |
   |---|---|---|---|
   | handler.cc:3324 | `DB_SLOT_SHARDS` (0, 1, floor): a new id, one shard | `apply_range`'s slice writes | `SliceWrite::placement`, a (shard, shards, floor) argument read where shard.cc:1216 reads the slot |
   | handler.cc:3328 | `DB_SLOT_SHARDS` (shard, shards): more than one shard | the same | the same |
   | handler.cc:2199, :2220 | `DB_SLOT_SHARDS` in `replace_document_term` | the serial `apply` (:3169), from :3190, :3413, :3431 | the same placement, an argument of `do_replace_term` (shard.cc:1205) |
   | shard.cc:295 | clears `DB_SLOT_SHARDS` (`finalise_write`) | every write | removed: no document carries the slot (:1216 is its only reader) |
   | shard.cc:330 | `finalise_write`'s record | every write: in `finish` (strata/shard.cc:651-656) on the serial path, the slice's own encode chore (shard.cc:1842-1846) on the slice path, where prepare leaves `finalise` unset (:1341-1346) | `record`, `finalise`'s result |
   | shard.cc:489 | an issued id's record (`issue_id`, from :1226) | a new id, either path | `record` |
   | shard.cc:492 | an issued id's key | the same | `PreparedWrite::key` (set from it already, :1249) |
   | shard.cc:493 | `DB_SLOT_ID` of an issued id | the same | `id_slot` |
   | shard.cc:1088 | `place_stored`'s record, the blobs' locators | a stored blob (the group path) | `record`, which `finalise` then patches in place of `doc.get_data()` |
   | shard.cc:1139 | the record restored after a failed push | the same | removed: the document is never changed, so a retry stages from it again |
   | shard.cc:1189, :1234 | clears `DB_SLOT_VERSION` (`version_` false) | a slice replace (:1557, `do_replace`); slice and deferred new keys (:1570, :1692) and the serial path (`do_replace_term`) | removed: the version slot is the stamp's (next row) |
   | strata/shard.cc:651-652 | `stamp_version`: the native's version and `DB_SLOT_VERSION`, from :873, :930, :963 | every write | `result.version`, which `serialize_into` writes into both |
   | strata/shard.cc:961 | the native's key | a replace by key | `PreparedWrite::key` |
   | handler.cc:3313-3322, :3415 | moves the document into and out of `SliceWrite` | slice writes, a write missed since placement | not a change: the move keeps the resource (D3.1) |

   Not sites: `finish_prepared` (handler.cc:322-335) runs inside `prepare_plain`, before `pend`, so its writes are
   the region's growth; shard_group.cc:375-419 writes a document unserialized from the command, on the heap;
   `do_add` (shard.cc:1157, strata :873) has no pended document (`Shard::add_document` has no caller). The sweep, at
   cefb15630: grep every mutator of `engine::Document` and `StrataDocument` (`add_value`, `set_data`, `set_key`,
   `add_term`, `add_boolean_term`, `add_posting`, `field`, `stamp`, `stamp_version`, a move into a document) in
   src/database/ and src/engine/, then trace each site's document to its source. A pended `Admitted` reaches the
   apply only through `apply_range`'s slice writes (shard.cc:1557, :1570, :1692) and the serial `apply`
   (handler.cc:3148); the rows are those paths' callees.
   The group-less write (shard.cc:1100-1105: no `database_pool.groups()`, so no command; a pool without the
   server's groups, which manager.cc:551 sets at every start, so unit tests' pools) builds the log form the
   group path would carry, `serialize_into` into the thread's scratch, and applies `engine::Document::unserialize`
   of it, on the heap, as shard_group.cc:375 does. Preparing onto a heap copy instead costs the same full copy and
   keeps a second way for an apply to learn its changes, by writing them into a document. With the log form every
   apply reads a document the log form made, and the pended document is read only by `serialize_into`. The
   group-less path refuses stored blobs (:1101-1102), so it adds no blob site. So a region is read-only after its
   swap (L1.5).
4. `Data`'s pack and parse (data.cc: `set_obj`, `flush`, `parse`) work in the thread's scratch packer, and the
   finished record is copied once into the document's bytes; its locator list is a small inline array.
5. `_pending_terms` (handler.h:548) becomes a flat open-addressing set of `string_view`s into the generation's
   documents, its capacity kept across generations and cleared at the swap (L1.1). A view points at the document's
   key inside its native object, which its owner keeps in place when `_pending` reallocates, or at
   `NEW_NUMERIC_KEY`'s constant; never at the tuple's term, a short string that moves with its `Admitted`.
   The view is valid while the native key equals the term: index.cc:397 sets it at prepare, and the apply never
   sets it again (D3.3). In Debug, `pend` asserts `native.key() == term || term == NEW_NUMERIC_KEY`.

The region's blocks are 64 KiB; a chore takes one under the region's lock and bump-allocates in it, so the lock is
taken once per block, not per container. A document larger than a block takes a block of its own size. When a
chore's `pull` returns, it hands its block's unused tail back to the region, and the next chore to need storage
takes a returned tail before a new block: the region holds at most `width` partial tails at any time.

## D4. JC applies from the entry: views in prospect's document (prospect and strata quests, then src/engine/strata)

The transaction's carrier types become views (Q1 (a): one public shape), and the group lends the application one
transaction to refill:

```cpp
// prospect (reader.hh, values.hh) and strata core (reader.hh): every byte and position is borrowed until
// index::apply returns (L3).
struct term_entry { std::string_view term; std::uint32_t wdf = 1; std::span<const std::uint32_t> positions; };
struct field_part { field_ref field; std::span<const term_entry> terms; std::uint32_t length = 0;
                    std::string_view text; std::span<const text_token> tokens; bool split_text = false, checked = false; };
struct slot_value { std::uint32_t slot = 0; std::string_view bytes; };
// strata's core_part::key and stored_plugin::part::stored (strata reader.hh:97-99, :401-403) become string_views.
// strata::group application hook (group.hh:1130): fills a transaction the group owns, cleared with its capacity
// kept; false for an entry with no strata write.
bool transaction(const state&, const entry&, transaction& out) const;
```

strata's contract, the places it keeps the document past `apply` (L5):

1. **The write buffer on a non-inverting index.** `inverting()` is false with `flush_threads > 1` or no inverter
   (index.hh:2831); then `record::emplace` keeps a whole record holding a `document` by value (index_apply.hh:300-321,
   index.hh:2066-2069). With views, a whole record keeps the document's bytes from strata's existing
   `encode_document` (command.hh:101-107) in the buffer's byte chunks (an oversized chunk when larger than one), and
   the flush decodes it with `decode_document` into the flusher's own arrays. Inline records already copy key and
   stored (index.hh:2056-2064).
2. **The in-place hooks.** prospect's `resolve` and `buffered` (prospect reader.hh:231-235, :264-268) rewrite field
   refs and lengths in the copy the buffer keeps (`buffered = *doc`, index_apply.hh:308-318). They take the part and a
   header scratch the buffer path lends: they copy the part's `field_part` headers into it, rewrite them there and
   point the part's span at the copy, and the encode of (1) writes the copy. The headers hold no bytes, so nothing
   the buffer keeps points into the scratch.
3. **Replay.** `command::decode` (command.hh:161) returns the transaction with the storage its views need (the arrays
   and the positions), its bytes views of the input, which its callers keep alive for the transaction's life:
   `whole` (index_turns.hh:180-183) and `r.payload` (:187-188). `decode_document`'s `d.key = std::string(...)`
   (command.hh:110) becomes a view.
4. **key and stored are strata core's.** Their callers are strata's too: about 40 files across include/, test/,
   fuzz/ and bench/ build documents (fuzz/fuzz_stored.cc, test/reader_check_test.cc, test/index_test.cc,
   test/group/blob_app.hh, test/group/ingest_bench.cc, bench/eager_open/eager_open.cc, placement/root.hh among them),
   and about 36 in prospect. Each keeps its bytes in storage of its own. Detent uses neither.

Xapiand's half: JC reads the log form (`StrataDocument::serialize`'s format, unchanged) in place
(`read_log_form`, engine/strata/document.cc): term, value, record and key bytes are views into `resolved_.command`;
the parts, term entries, values and positions are arrays taken from the transaction's `storage`, strata's one
storage for views (`view_storage`: blocks that never move, kept by `clear()` for the next refill, freed with the
transaction when the group goes idle), each sized from the count the log form writes before it. So no span moves
under a later take, and an idle group holds none of it. No second `StrataDocument`, no `fill` copy. A replaced key's
restamp (rare: only when the key's version moved since prepare) still decodes the record into `Data`, and its
bytes, like the placed blobs' record and the restamped version slot, are copied into `storage`. The view decode leaves `checked` false, so prospect's
`valid_field` (reader.hh:553-560) keeps the repeat check JC's intern made (document.cc:544-551), with its own thread
scratch; setting it true for logs the interned build wrote is a CPU follow-up for A6.

Alternative: raw `uint32_t` positions in the log so spans point into the payload. The entry is unaligned bytes in
the journal, a span over it is undefined behavior, and the format would change for a decode loop JC runs anyway.

## D5. Merges reuse their positions (a prospect quest)

`inverted_plugin::merge` copies every posting's positions into a `std::vector` of its own (merge.hh:73) and
`positions_reader::read` allocates per call: 22.7 per C-logs document and 89.1 per C-wiki article in the job's run,
background work A3 counts. Mechanism: one flat positions buffer per merge with (offset, count) per posting, cleared
per term; the reader decodes into a caller's buffer. Output is the same bytes (a merge's segment digest test against
today's). strata's `merge_plan` hash (3.3 / 1.6) stays in the remainder.

## Limits

- **The regions' peak.** Let P be the pending bound, `PENDING_BYTES` × children (handler.cc:2989, :3506); B the
  64 KiB block; R the bytes one round copies into the region: every document its `width` chores prepare (:3038,
  each for `PREPARE_SLICE`, :2905, or `seams.objects_per_prepare` objects), stragglers and documents prepared again
  included, and the tails a chore skips when a document does not fit its block (each smaller than that document).
  The charge is the region's growth, not each document's `held_bytes`: `pend_range` (:3641), once per round, adds to
  `_pending_bytes` the bytes of the blocks the region took from the heap since its last charge, so block tails and
  dropped or re-prepared documents (:3576-3593, :3609-3634) are charged when taken; `pend` charges the rest by the
  one rule below. A generation's charge is under P
  before its last round, and that round grows the region by at most R plus one open tail per chore, so a region
  holds at most P + R + `width` × B by construction, for any round size and any rate of schema changes. The tails
  chores hand back (D3) keep a short round from spending a block per chore, so generations do not shrink. At most
  two regions are live: the one applying and the one a round fills meanwhile (:3668); the filling one becomes the
  applying one only after the `when_all` joins. Peak: 2 × (P + R + `width` × B) per open indexer, next to the group
  log's 8 MiB / 32,768 entries per shard. Over P, pending writes flush; they never fail. No new byte account:
  `_pending_bytes` against `pending_bound` is the account, as memory-floor made it.
- **The charge: every allocation a pended `Admitted` holds is charged once.** One row per allocation (handler.cc:2831-2845
  is the `Admitted`; `pend` is :3505-3513):

  | Allocation | Lives | Charged by |
  |---|---|---|
  | The `Admitted`: its tuple's `engine::Document` object, the body's handle, `error`'s and `changed`'s pointers | `_pending`'s buffer | `pend`, every pended object: `sizeof(Admitted)` (today only with a term, :3508-3509; N15) |
  | `_pending`'s spare capacity | heap | uncharged: doubling keeps it under the slots' own `sizeof(Admitted)` |
  | The term, `std::get<0>` of the tuple (handler.h:329, read at handler.cc:2843) | a `std::string` in the `Admitted`, on both paths (D3.1) | `pend`, every document: `heap_bytes(term)`, as :3509 does today |
  | `_pending_terms`' entry | a view and a slot of the flat set (D3.5) | uncharged: one slot per pending key, under its document's `sizeof(Admitted)` |
  | `engine::Document`'s `fields_`, `table_`, field names and native object (document.h:172-176, :205-207) | the document's resource (D3.1) | plain path: the region's growth, in `pend_range` (:3641); inline path: `pend`, `held_bytes()` |
  | `StrataDocument`'s containers and the record | the document's resource | as the row above (`held_bytes`, engine/strata/document.cc:438-450) |
  | Block tails, stragglers, re-prepared documents | the region | the region's growth (`pend_range`) |
  | The apply's changes: the placement, finalise's and the blobs' record, the issued key and id slot, the stamped version (D3.3's table) | the `PreparedWrite` and the command's log form (D3.3) | not pending: made after the swap, never in the document; the region is sealed then (L1.5) |
  | The body, `std::get<2>`: its zone's first chunk | its zone, on the heap | `pend`, every object with a body: `MSGPACK_ZONE_CHUNK_SIZE` (8192, msgpack cpp11_zone.hpp:22), as today |
  | The body's later zone chunks, its `Body` blocks, its maps' key indexes | heap | uncharged by design (handler.cc:3502-3503, N16; below) |
  | `changed`, the schema the prepare left (:2836, kept at :3511) | its own zone | `pend`: `MSGPACK_ZONE_CHUNK_SIZE`, as a body (new) |
  | `error`, a failed prepare's exception (:2835) | heap | `pend`: `one.error_bytes` (new, N15, N17), measured where `error` is set. The four sites (handler.cc:3096, :3586, :3620, :3630) and the two resets (:3091, :3581) go through one `Admitted::fail(std::exception_ptr)`, which rethrows once and sums `ERROR_OBJECT` (the runtime's exception header plus the thrown object, 512 B, a `static_assert` over the types prepare throws) and the `heap_bytes` of BaseException's `type`, `message` and `context` strings and of `runtime_error`'s copy of `what()` (located-exception exception.h:72-75, :116-119), or `what()`'s length for any other `std::exception`. It runs only on failure, so the hot path pays nothing |
  | The parsed object | not pended: `std::nullopt` (:3511); `run` keeps it until the next round frees it (`free_next`, :3662-3663) | none (`pending_bodies()` is 0) |

  The rule: `pend` charges what lives outside the region for every pended object, failed and termless ones
  included, plus `held_bytes()` when the document's resource is not the current region (L1.5's check):

  ```cpp
  outside(one) = sizeof(Admitted) + heap_bytes(term) + MSGPACK_ZONE_CHUNK_SIZE * (has body + has changed) + one.error_bytes;
  _pending_bytes += outside(one) + (one.prepared && doc.resource() != _region.resource() ? doc.held_bytes() : 0);
  ```

  No path charges twice. The growth counts only region bytes, `held_bytes()` only a document outside the region, and
  `outside` only rows in neither. `pend`'s two callers:

  1. `pend_range` (:3641-3647, from :3664 and :3685): every document was prepared by `prepare_plain` into the
     current region. No swap runs between a round's start and its `pend_range` (L1.2), and :3685 follows the last
     round with no apply between. So each document pays `outside` once, and its bytes are paid once as growth. A
     failed object has no document and pays `outside` with its `error_bytes`. A termless one pays `outside` with its
     body's chunk, and its document's bytes are growth.
  2. `take_one` (:3741), after `prepare_inline` (:3090-3097): the document is on the heap, in no region, so no
     growth counts it, and `pend` charges `outside` plus `held_bytes()`.

  Why the uncharged rows keep the bound: the body is the stored object. `finish_prepared` packs it raw into the
  record (handler.cc:318-329), which the rule charges. Its later chunks hold the same values unpacked, and its key
  indexes hold one entry per key the record packs. So they grow with the record, by a factor the document's shape
  sets. The factor is largest for tiny values: a 16-byte `msgpack::object` against a 1-byte packed integer, and two
  `Body`s per map key in a pool chunk of at least 8 keys (D2: 26,168 / 15,688 bytes held per document against
  main's 11,424 / 6,792). Charging them exactly would walk the body at every `pend`. Pending memory stays within
  that factor of P, and A3's peak RSS row measures it on both corpora.
- **Thread scratch** keeps its capacity up to 1 MiB per scratch and shrinks to its first block after a document
  that grew it past that (the reset checks capacity). 1 MiB holds the largest C-wiki article's walk; a larger
  document still indexes and pays the allocations once. Lucene's per-thread byte and int block pools recycle fixed
  blocks the same way.
- No limit on document size, keys, terms or positions is added: each scope grows as far as its owner's budget.

## Steps

Each step lands on its own counted test and keeps the identity harness and the turn tests (from S5, the load's
index digests) unchanged. Expected counts are per C-logs document / per C-wiki article, cumulative, from the job's
sites; each step removes only rows no earlier step names. A step's counted test bounds the layer it changes at the
parent head's measured count minus the step's rows, less one per document of slack, written into the test by the
step's first commit, so it fails before the step by construction (`--fails-without` at the step's mutant).

| Step | Owner, files | After | Rows it removes | Test that fails before it |
|---|---|---|---|---|
| S0. indexing-throughput: T2 (one leadership check per turn), F1 (the version patched into the packed record) | its quest | 274.0 / 412.0 | `finalise_write`'s rows: tree 22 / 16 (its map's two `Body`s per key, 7 / 5 hash nodes and a bucket), record 6.3 / 6.5; `leadership` 4 / 4 | its jobs |
| S1. D2 | **Kronuz/msgpack quest**, from the bake-off's pool with grow-only buckets (msgpack:4da816d; D2.1, D2.2) plus D2.3, which is new: msgpack_class.h, msgpack_init.h, msgpack_modify.h, msgpack_ctor.h, test/; Xapiand's pin | 232.0 / 376.9 (one chunk per map; Xapiand's counted load at the pool confirms the index rows, D2 Costs) | a map's index, net of S0's map, 40.0 / 30.1 to 4 / 3 pool chunks (the 8-key first chunk); scalar zones 6.0 / 8.0 (D2.3, not in the candidate) | D2's six tests: counts (fail at main), parts kept past their map under ASan (mutant: `Pool::release()` destroying the pool regardless of `_live`, `--fails-without`), allocations equal frees (mutant: the hold never given back), parts released on another thread under TSan, a nested map modified after its search, a scalar-born value assigned a map, and a value refilled with maps of alternating sizes keeping no allocation over 1,000 cycles (fails at d742bf3) |
| S2. D3.2's `map_values`, D3.4, D3.5, L2 | Xapiand: src/database/schema/index.cc, value.cc, schema.h, src/multivalue/generate_terms.cc, src/database/data.{h,cc}, handler.{h,cc} (`finish_prepared`, `_pending_terms`), tests/test_indexing_restructure.cc, the probe (counts_all.sh, sites_all.py) beside it | 201.7 / 355.2 | walk nodes 12 / 4, `_pending_terms` 2 / 2, id strings 2 / 2.1; record 14.3 / 14.5 to 2 / 2; term generation 2 / 1 | the harness's counted mode: the prepare and `take` per document at the bound; scripted prepares that suspend in `call_script` and interleave on one loop, as a reactor runs them, scratch guards on (Debug) |
| S3. D3.1-3, L1 | Xapiand: src/engine/document.{h,cc}, src/engine/strata/document.{h,cc}, src/database/schema/index.cc (the copy-out), handler.{h,cc} (`_region` declared before `_pending`, the rotation and seal, the tails, the growth charge in `pend_range`, `pend`'s one rule), src/engine/shard.h (`PreparedWrite::record`, `id_slot`, `finalise`'s result), shard.cc and shard_group.cc (`serialize_into` into the command, the apply's changes as its arguments, the placement argument, the group-less write's log form), src/engine/strata/shard.cc (the key and version stamp), tests | 145.3 / 302.5 | `StrataDocument` 56.4 / 52.7 to about 1 (the wrapper's sites, `engine::Document::field` 7.0 / 4.9, are inside it); the record's copy 1 / 1 | the counted mode at the bound; a streamed RESTORE of 100 × P bytes of documents with a small P (`seams.pending_bytes`) keeps the live regions' peak (region stats) at or under 2 × (P + R + `width` × B), plus Q, the apply's record copies, until S5 (Build order 2), R the largest round's copied bytes, in three runs: a fixed round (`seams.objects_per_prepare`), `objects_per_prepare = 1`, and a schema change in every round (each document adds a field); it fails with a region per request; under ASan, a run with a schema change mid-round (stragglers) and an indexer destroyed with writes pending. **The charge's identity**, in the three runs, with a failing object every 10th (its message from 10 B to 100 KiB, so `error_bytes` is measured, N17) and an inline update stream: at each swap, before the rotation, `pending_held_bytes()` equals the region's taken bytes (region stats) plus, per pending object, the table's `outside` rows and the bytes its document holds in a resource other than the region, measured per container by the test (`engine::Document::for_each_held` visits each container's resource and bytes; `held_bytes()` is their sum). It fails on a missing or a double charge: mutants `pend` charges `held_bytes()` for every document (the resource check removed, `--fails-without`), the term charged only on the inline path, failed objects uncharged, and the copy-out leaving `fields_` on the heap. **The seal**: at each release a region's taken bytes equal its taken bytes at its swap, in Release and with the Debug seal's assert, in runs that reach each class of D3.3's sites: a new numeric id of a one-shard index with an id floor (:3324) and of a 2-shard index (the serial path, :2220, `issue_id`), a 2-shard index's new keys (:3328), a stored blob (:1088) and a slice replace of an existing id (:1189 via :1557), each run proving it took its path (the shards placed, the parallel apply, the serial writes); the failed push (:1139) and the group-less write (shard.cc:1100-1105, which applies the log form from the heap) have no run, since the region test's node has groups: the guard's asserts hold them in any Debug run that reaches them. Each run also checks the stored document (key, version, id slot, record, no shards slot) equals today's. Mutants: the `DB_SLOT_SHARDS` write at :3324 put back on `write.doc` (`--fails-without`), and finalise's record set back on the document at each of its two sites: in `finish`, which the 2-shard run's serial path reaches, and in the slice's encode chore, which the one-shard run reaches. **The move**: the counted mode at the bound counts no allocation at handler.cc:3313-3322 and :3415 (D3.1's move assignment), and the Debug move assert holds in every run above. **The count cell**: P = 1 MiB (`seams.pending_bytes`), updates of distinct ids (the inline path) whose documents each hold between P / 8 and P / 7 (`held_bytes()`, asserted) keep `pending()` (:3775) at or under 9 at every `take`; mutant: `pend` without `held_bytes()` on the inline path, where `pending()` passes 100 (each then charges about `sizeof(Admitted)` + 8 KiB) |
| S4. D4, library half | **prospect quest** (reader.hh, values.hh, its ~36 test files) and **strata quest** (core/reader.hh, command.hh, index.hh, index_apply.hh, index_turns.hh, group/group.hh, placement/root.hh, ~40 test, fuzz and bench files) | unchanged | none: the bridge still owns its copies | prospect: a document poisoned after `apply` under ASan; a counted apply of N documents, none per term. strata: a non-inverting index (`flush_threads = 2`) applies poisoned documents and flushes under ASan, digests equal to an inverting index's; a logged index replays after reopen under ASan; N entries refill one transaction with none after the first; a retried entry refills |
| S5. D4, Xapiand half | Xapiand: src/database/shard_group.{h,cc}, src/engine/strata/shard.{h,cc}, document.cc, values.h, CMakeLists.txt (strata :752 and prospect :758 in one commit) | 76.3 / 170.9 | JC 69.0 / 131.6 to about 0; `DocField::name`, `DocValue::bytes` and `fill`'s copy 6.0 / 2.1 (S3's ruling: `std::pmr::string`s once `fill` and values.h take views; A3's C-logs margin, 5.4 after S6, needs all 6.0: N22) | a shard_group apply of N entries counted at the bound; a document whose positions outgrow the first capacity under ASan; turn tests and index digests unchanged |
| S6. D5 | **prospect quest**, with S4 or after (merge.hh, reader.hh's `positions_reader`) | 53.6 / 81.8 | merges' positions 22.7 / 89.1 | a counted merge of two segments, none per posting; the merged segment's bytes equal today's |
| S7. Conditional: runs if A3's count after S6 is above 55 / 83 | **Kronuz/task quest** (task_asio.hh: a recycling allocator associated with the posted resumption); Xapiand: handler.{h,cc} (`take`'s frames and lambdas kept in the indexer across batches), the pin | about 45 / 73 | the asio post 4.6 / 5.0; `take`'s frames and lambdas 3.8 / 4.0 | the counted mode: the post and `take` rows under 1 per document |

Landing order (intermediate states work):

1. S1 lands in msgpack and Xapiand bumps its pin; S2 and S3 need indexing-throughput's files (after it lands).
2. S4 changes prospect's and strata's public types, so a strata or prospect pin bump in any other Xapiand quest
   would break the bridge until S5. S4 merges to strata's and prospect's mains only when S5's branch bumps both pins
   in one commit, with the suite run on that branch first; the lead tells the quests that bump strata before then.
3. S6 changes no type Xapiand reads; it joins S5's pin bump or a later one.
4. S7 is decided by the counting job after S6; its task change lands in Kronuz/task and Xapiand bumps the pin.

Build order, by the lead's rulings on S3 (2026-12-24):

1. S3's C-logs counted bound is its measured count plus one, 71.0 prepare and 72.2 take (local count at
   Xapiand:f26cd00ee, docs/perf/indexing-allocations.md, "S3"). `DocField::name` and `DocValue::bytes` stay
   `std::string` in S3: src/engine/strata/shard.cc's `fill` and src/engine/strata/values.h build `std::string`s from
   them. S5 takes the 6.0 per C-logs document (2.1 per article): both become `std::pmr::string`s in the document's
   resource when `fill` and values.h move to views.
2. D3.3 (the apply never writes a pended document), L1.5's seal and the seal test, N20 and N21 are S5's, after
   quest log-full-turn, whose files they touch. Prepare leaves the document as the pipeline built it: the caller's
   record and id slot (`issue_id`, `stage_blobs`) go in `WriteArgs`, finalise returns its record, and prepare moves
   them into the `PreparedWrite`; the handler's id placement is an `IdPlacement` argument of the write, never a
   slot. `Document::serialize_into` writes the log form with them in one pass at its exact size; the group-less
   write and `Shard::write` apply `Document::logged`, that log form on the heap. The swap seals the region it
   rotates out (`Region::seal`, a Debug assert in `do_allocate`), and the peak test bounds the live regions at
   2 × (P + R + `width` × B) with no growth after a swap (`stats.largest_apply_growth` is 0).
3. S3 keeps the rest of its row: the peak test (under the interim above), the charge's identity at each swap, the
   count cell, `Admitted::fail`'s `error_bytes` and the move's no-allocation count, in
   tests/test_indexing_restructure_region.cc and tests/test_indexing_restructure_counted.cc. The identity test
   measures a pending document with `held_bytes()`, the sum `for_each_held` would visit.

## The remainder

After S6, about 54 / 82 per document; A3's bar is 59.0 / 91.06.

| Rows | C-logs | C-wiki | Why it stays |
|---|---|---|---|
| HTTP, JSON, reactor | 12.8 | 15.5 | the asio post per document, rapidjson's per-line pool (indexing-pipeline.md S1's Xapiand half) |
| MsgPack tree's rest | 12.0 | 13.9 | one pool chunk per indexed map (4 / 3), the request's decode zone, the data object, `document_id_of`'s reads |
| Other | 9.3 | 11.6 | unsymbolized zone pairs, a deque block, chore functions |
| Schema walk's rest | 8.0 | 16.0 | coroutine frames (`Schema::index` 2, `take`'s 3.8 / 4.0), `Fields` 1 (L2), `take`'s id copies 0 / 5, id strings before the last suspension 0 / 2, unlisted 1.2 / 1.5 |
| Merges' rest | 5.9 | 9.5 | strata's `merge_plan` hash, the builders' `competitive` and position writers, at this run's checkpoint timing |
| Journal, endpoint | 2.6 | 8.7 | `write_document`'s command vector and copies, `do_replace_term` |
| Write buffer, `StrataDocument` blocks, the zstd context | 2.9 | 6.3 | already amortized; zstd's context per record is the compressors library's |

The margins, 5.4 / 9.3, are about the size of three known uncertainties:

1. The base run's request path was 3.3 / 10.1 per document above the job's, unattributed (its binary is gone).
   Carried over, the count after S6 is about 57 / 92, over C-wiki's bar.
2. The timing rows: the asio post and `take`'s frames vary with round and post timing, and the merges with
   checkpoint timing (the proof's median of three handles the merges only).
3. S0's rows rest on indexing-throughput's own measurement of F1 and T2.

S7 is named for them: it removes the post and `take`'s rows (8.4 / 9.0), most of the run-to-run delta with them,
and runs if the count after S6 is above 55 / 83. Past S7, the `merge_plan` hash (3.3 / 1.6) is the next site fix.
S1's 8-key first chunk covers the one shape a chained chunk would add: a small map grown by `_put`.

## Proof of A3

A counting job at the landed head: `counts_all.sh` on both corpora, light, the layer table above beside master's,
cited in docs/perf/indexing-restructure.md; pass is at most 59.0 and 91.06, measured after indexing-throughput lands
(its S7 changes the merges' cadence). The merges' count moves with checkpoint timing (14.2 and 28.6 per C-logs
document in two runs of one binary), so the proof runs three loads and takes the median, with these rows apart:

| Row | Source | Pass |
|---|---|---|
| Request path, per document | count_interpose, merges' sites excluded | reported |
| Merges, per document | merges' sites | reported |
| All, per document | the sum | at most 59.0 / 91.06 |
| Peak RSS | the server's maximum resident size (`/usr/bin/time -l` on macOS, `-v` on Linux), beside master's | at most master's plus 2 × (P + R + `width` × B) per open indexer |
| Regions' peak | the indexer's region stats (live region bytes, high-water) | at most 2 × (P + R + `width` × B) |

## Decisions

The lead's rulings on the review, 2026-12-23 (the quest file's Decisions):

- **Q1 (a).** Views are the one public shape; strata owns what it keeps through its own codec (D4, L5).
- **Q2 (a).** msgpack's one pool per map, every link owning or weak (D2, L4, D227); the walk over raw
  objects follows only if A6's CPU rows ask for it.
- **Q3 (a).** Merges count toward A3 (background work is not free); A3 is measured after indexing-throughput lands.
- **Q4.** The msgpack, strata and prospect quests start once this revision's re-check approves; S4 lands with S5's
  pin bump.

## Revision 1

What the design review (CHANGES, B1-B4, N1-N10) changed:

| Finding | Change |
|---|---|
| B1 | The batch scope is now the pending generation: rotated at the swap (handler.cc:3487), released after `objs.clear()` (:3496), two live at most (:3668); L1's five mechanisms (the overlap's order, stragglers, the inline path); `pend` charges region bytes as `held_bytes` through the exact copy-out; the peak bound (Limits) and its test (S3); peak rows in A3's proof. The invented byte account is gone: `_pending_bytes` is the account. |
| B2 | L4 and D2.2: `_key` and the table's entries are borrowed; handles that leave the block own it; S1's test checks allocations equal frees and kept keys and children. |
| B3 | D4's strata contract: whole records keep `encode_document` bytes; the hooks rewrite a header copy; `decode` returns its storage; key and stored are strata core's, with its callers in S4's file set and tests. |
| B4 | `Fields` stays in the frame; L2's table states every holder against its suspension points; S2 tests a resumed scripted prepare. |
| N1 | The Entry scope is `resolved_` (D1, L3). |
| N2 | Positions reserve to their byte count before spans bind (D4); S5's ASan test. |
| N3, N4 | One rule for every step's bound (the parent's measured count minus the step's rows); S0 takes `finalise_write`'s rows, and S1 and S2 start net of them. |
| N5 | Walk rows: `map_values` and the sets flat (S2), `_pending_terms` views (S2), frames and `Fields` in the remainder. |
| N6 | 64 KiB blocks per chore, one lock per block (D3). |
| N7 | JC's arrays are a `ShardApplication` member (L2); strata tests a retried entry (S4). |
| N8 | Landing order: S4 with S5's pin bump, other quests told. |
| N9 | `compress_zstd` and the command's copies are in the remainder. |
| N10 | `checked` stays false; prospect's `valid_field` keeps the repeat check (D4). |

The recount also corrects revision 0's totals: about 55 / 83 after S6, not 29 / 46. Revision 0 counted S0's rows
twice and took the walk, the record and the merges to about 2 each, which their rows do not support.

## Revision 2

What re-check 1 (CHANGES, B5, N11-N14) changed:

| Finding | Change |
|---|---|
| B5 | Limits: `pend_range` charges the region's growth once per round (block tails, stragglers and re-prepared documents included); `pend` charges only what lives outside the region; the peak bound holds by construction. D3: a chore hands its block's unused tail back when its round ends. L1.1: the swap runs when the charge reaches the bound with nothing pending. L1.3: stragglers' bytes are charged. S3's peak test runs with `objects_per_prepare = 1` and with a schema change in every round. |
| N11 | D2.2: `_parent` comes from the enclosing block's owning alias; S1's test modifies a nested map after its search. |
| N12 | D1: `_region` is declared before `_pending` and `_pending_terms`; S3 destroys an indexer with writes pending under ASan. |
| N13 | D2.1 and S1: an 8-key minimum first block. The remainder states the margin's three uncertainties; S7 (the asio post, `take`'s frames and lambdas) is a named step, run if the count after S6 is above 55 / 83. |
| N14 | `finalise_write`'s map (8 / 6) moves from S1's rows to S0's: S0 274.0 / 412.0, S1 232.0 / 376.9 (4 / 3 blocks), each later step 1 / 1 lower, S6 53.6 / 81.8, S7 about 45 / 73. |

## Revision 3

What re-check 2 (B6) and re-check 3 (CHANGES, B6's test, B7, N15, N16) changed, by the lead's converge ruling of
2026-12-24 (one charging rule for every pended `Admitted`):

| Finding | Change |
|---|---|
| B6, B7 | Limits: the class table, one row per allocation a pended `Admitted` holds, each with where it lives and who charges it; one rule, `outside(one)` for every pended object plus `held_bytes()` off the region, checked against both `pend` callers. The term stays a heap string charged on both paths, so the region path keeps today's charge. D3.1: the whole `engine::Document` (wrapper containers, names, native object) is copied into the document's resource. S3: the identity test and the count cell, each with its mutants, replace the bound cell that could not fail. |
| B7's class, two more sites | Allocations made after the swap: finalise's record, the issued key and the stamped version grew the applying region uncharged. D3.3 writes them into the command's log form, and L1.5 seals a region at its swap, with S3's seal test. D3.5: `_pending_terms` views point at the document's key in its native object, not at the tuple's short term, which moves when `_pending` reallocates. |
| N15 | Failed and termless objects pay `outside` (`sizeof(Admitted)`, `ERROR_HELD` for the exception, the body's chunk); `changed`'s schema pays a zone chunk. |
| N16 | The body's later chunks, `Body` blocks and key indexes are a row, uncharged by design, with the reason the bound holds. |

Step counts are unchanged: the wrapper's sites are already inside S3's `StrataDocument` row, the log form's buffer is
S3's remaining one, and the new charges allocate nothing.

## Revision 4

What re-check 4 (CHANGES, B8; N17-N19) changed, by the lead's ruling of 2026-12-24 (the reviewer's fix (a), no
allowance):

| Finding | Change |
|---|---|
| B8 | D3.3 states the rule, "the apply never writes to a pended document; every change is an argument of `serialize_into`", carried by the `PreparedWrite` (`key`, `result.version`, new `record` and `id_slot`), with a table of every write site: the reviewer's (handler.cc:3324, :3328; shard.cc:295, :330, :489, :492, :493, :1088, :1139, :1189; strata/shard.cc:961, :963) and four more the sweep found (handler.cc:2199, :2220 on the serial path; shard.cc:1234; `stamp_version`'s callers :873, :930). `DB_SLOT_SHARDS` becomes a placement argument and leaves the document. The group-less write applies from its log form, on the heap, as the group path does. S3's seal test reaches each class of site, with a mutant at :3324. |
| N17 | Limits: `error` is charged its measured bytes, set by one `Admitted::fail` at the four sites that set it; the identity test's failures carry messages up to 100 KiB. |
| N18 | D3.1: `engine::Document`'s move assignment adopts the source's resource (destroy, then move-construct in place), so `SliceWrite::doc` and the move back at :3415 allocate nothing; S3's counted mode shows it. |
| N19 | D3.5: a Debug assert in `pend` that the native key equals the term, or the term is `NEW_NUMERIC_KEY`. |

Step counts are unchanged: the new members and arguments allocate nothing, and the group-less write, whose log form
and heap document cost what the group path's apply costs, does not run under A3's load (a server's pool has groups,
manager.cc:551).

## Revision 5

D227 (owner, 2026-12-24) drops msgpack-map-blocks: msgpack keeps owning references only. D2 is now main's ownership
over one pool per map, the bake-off's candidate (b): every link owns or is weak, and the pool owns no body (L4
restated). The count per map stays one (the walk: 10 / 6 per document against the block model's 11 / 6), so S1's row,
every later count and A3's margins are unchanged; the walk costs 31% / 26% more CPU than the block model (still
1.44x / 1.25x faster than main) and holds 12% / 14% more per held document. The remainder and Decisions' Q2 (a) name
the pool.

## Revision 6

What re-check 5 (CHANGES, B1; N27-N32) changed:

| Finding | Change |
|---|---|
| B1 | D2.1: the buckets only grow (a fill rehashes only over the bucket count), so a pool's memory is bounded by its map's peak; chosen over free lists for arrays (no new state, the same count). The candidate is msgpack:4da816d (d742bf3 plus that condition and its test). D2 test 6 and S1's row: a value refilled with maps of alternating sizes keeps no allocation over 1,000 cycles, failing at d742bf3. |
| N27 | D2 and S1's row: D2.3 is not in the candidate; the scalar row is new S1 work. |
| N28 | D2.2: a held part keeps two pools' chunks, its map's and its grandparent's. |
| N29 | D2 Costs: Xapiand's load (counts, counted cells, same-window CPU pairs, peak RSS) in place of the inference; A6 needs a strict A/B at S1's head. |
| N30 | The remainder and Decisions' Q2 (a) edited in place. |
| N31 | D2 alternatives: the exact first chunk, the lever for A3's peak RSS row. |
| N32 | D2 test 2 and S1's row: the mutant is `Pool::release()`. |

Step counts are unchanged: grow-only buckets allocate less, never more.
