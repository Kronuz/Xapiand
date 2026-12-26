# Indexing allocations: measured counts per step

The steps of docs/design/indexing-allocations.md, each measured by its counted test
(`tests/test_indexing_restructure_counted.cc`) and, at the step's head, by the server count
(`counts_all.sh`: speed-floor's load under count_interpose, every site by layer). Counts are allocations per C-logs
document / per C-wiki article: every malloc, calloc and realloc, operator new's included.

The counted test has two cells. **prepare** is `prepare_plain` on its own thread, the chore's prepare: the schema walk,
the `StrataDocument` build and the record, on the corpus's schema as it evolves. **take** is `DocIndexer::index` on a
one-shard index whose first document is written, every write left pending (`seams.pending_bytes` = 1 TiB): admit,
the rounds' prepares and `pend`, on every thread. The first 20,000 C-logs documents and 5,000 C-wiki articles each.

## S2: the walk's values flat, the record built once, the pending keys viewed

Counted locally under `quiet light` at the parent (Xapiand:750694f19's sources) and at S2 (Xapiand:db8c9f408),
macOS x86_64, Release, `XAPIAND_IR_SITES=1` for the sites; the step's jobs are below.

| Cell | Parent | S2 | Change | Bound (the design's rows) |
|---|---|---|---|---|
| C-logs prepare | 130.62 | 107.32 | -23.30 | 103.32 |
| C-logs take | 132.85 | 108.47 | -24.38 | 103.55 |
| C-wiki prepare | 103.91 | 90.08 | -13.83 | 85.31 |
| C-wiki take | 107.16 | 91.29 | -15.87 | 86.56 |

Each S2 row, as its sites show in the cells (parent minus S2, per document, C-logs / C-wiki):

| Row (design) | Design | In the cells | Sites |
|---|---|---|---|
| walk nodes | 12 / 4 | 12 / 4.22, all | `index_item`'s hash and `std::set` nodes; SlotValues grows 0 in prepare, its buffers kept per thread |
| record, 14.3 / 14.5 to 2 / 2 | 12.3 / 12.5 | 8.32 / 8.59 (9.32 / 9.59 to 1 / 1) | `set_obj`'s pack 2, `flush` 2.2, `Locator::serialize` 1.1-1.3, `finish_prepared`'s copies 2, the locator vectors 2; `record_with`'s one copy stays |
| id strings | 2 / 2.1 | 1 / 1.05 | the slot list's copy into `add_value` and `StringList::serialize`'s copy (sites `Schema::index`, the design's +7565/+7639); the list itself stays, owned by `StrataDocument` (S3) |
| term generation | 2 / 1 | 2 / 0 | `field_name` in `doc_field`; C-wiki's cells reach no datetime |
| `_pending_terms` (take) | 2 / 2 | 1 / 2 | the hash node, and the key's string where it passes 22 bytes (C-wiki's keys) |

The cells see the whole of every row except two: the record's other 4 (`Data::Data`'s `parse` 3, the finalise side)
run in the shard's turn, which neither cell reaches, and the id row's remaining copy is the value list
`StrataDocument` owns. A bound written from the design's rows (parent minus rows, plus one per document) would sit 4.0 /
4.8 (prepare) and 4.9 / 4.7 (take) below what S2 reaches in the cells. By the lead's ruling each cell's bound is the
parent's count less S2's rows as that cell holds them, plus one per document: prepare 108.30 / 91.04, take 109.53 /
92.29. The parent fails it (job 261224-070349-c3eca3 at the design-row bound; the ruled bound's own run is below).

Server count (`counts_all.sh`, all layers, per document): the parent 250.53 / 394.97 (job 261224-071315-38c367),
S2 219.38 / 363.81 (job 261224-075321-832763) against the design's 201.7 / 355.2 after S2.

## S3: what S2 hands it

S3's bound counts, besides its own rows, what S2's rows name but the cells did not reach:

- The record row's other 4 per document: `Data::Data`'s `parse` 3 and the finalise side (`finalise_write`'s
  `set_obj`, `flush` and copies, shard.cc), in the shard's turn.
- The id row's last copy, 1 / 1.05: the slot value list `StringList::serialize` builds, which `add_value` moves
  into the `StrataDocument` that owns it; it goes when the document borrows its storage.

## S3: the prepared document in its generation's region

Counted locally under `quiet light` at the parent (Xapiand:dd0311d16, S2) and at S3's first build, macOS x86_64,
Release, `XAPIAND_IR_SITES=1`. The prepare cell prepares into a `Region` through a lease, as a chore does.

| Cell | Parent | S3 | Change | Bound (S3's row as the cell holds it) |
|---|---|---|---|---|
| C-logs prepare | 107.32 | 70.04 | -37.28 | 66.01 |
| C-logs take | 108.58 | 71.18 | -37.40 | 67.27 |
| C-wiki prepare | 90.08 | 54.33 | -35.75 | 55.09 |
| C-wiki take | 91.40 | 55.53 | -35.87 | 56.41 |

S3's row in the cells, the `StrataDocument` and `engine::Document` sites (C-logs prepare; take holds the same):

| Site | Parent | S3 |
|---|---|---|
| `values_`'s map nodes (`add_value`) | 6.00 | 0 |
| `field_of`'s `slot_` and `fields_` vectors | 12.00 | 0 |
| `engine::Document::field`'s `fields_` and `table_` | 7.00 | 0 |
| `intern`'s terms, bytes and table; `push_position`'s nodes | 13.31 | 0 |
| field names over 22 bytes (`Field`'s, `DocField`'s) | 4.00 | 4.00: `DocField::name`, the builder's 2 and the copy's 2 |
| value bytes over 22 bytes | 0.99 (moved in) | 1.98: `DocValue::bytes`, the builder's and the copy's |
| the native object (`new_native`) | 1.00 | 0 |
| the region's blocks | | 0.06 |
| **All** | **43.31** | **6.04** |

C-wiki: 36.99 to 2.22 (value bytes 1.05 + 1.05, blocks 0.12).

The two string rows stay because `DocField::name` and `DocValue::bytes` are `std::string`: the strata shard declares
fields from the name (src/engine/strata/shard.cc's `fill`, `t.fields.push_back({name, ...})` into
`field_declaration::name`) and the values plugin copies from the bytes (src/engine/strata/values.h, `{slot, bytes}`
into `slot_value::bytes`), neither in S3's file set. As `std::pmr::string`s they go into the region like every other
container: C-logs would count about 64.1 / 65.2, under the bound.

## S3: the regions' peak, the charge's identity, the count cell and the move

Local runs at Xapiand:de12a2285 (tests/test_indexing_restructure_region.cc; the table is the Debug+ASan run, 14 chores
per round on this host's pool). Each run streams about 100 × P bytes of documents, every 10th failing its prepare
with a 10 B to 100 KiB message, an update of an earlier id after every 25th (the inline path):

| Run | P | R | Peak | Bound 2 × (P + R + width × B) + Q | Q (apply growth) | Swaps | Identity |
|---|---|---|---|---|---|---|---|
| fixed round (4 per chore) | 32 KiB | 896 KiB | 1.38 MiB | 3.56 MiB | 0 | 60 | holds at every swap |
| one per chore | 32 KiB | 576 KiB | 1.13 MiB | 2.94 MiB | 0 | 107 | holds at every swap |
| a schema change every round | 8 KiB | 896 KiB | 1.75 MiB | 3.52 MiB | 0 | 282 | holds at every swap |

R and the peak vary by run with the pool's timing (Release saw 448 KiB / 576 KiB at the first run). A failed
object's `error_bytes` runs from 585 to 307,766 bytes: a located exception holds its message three times (message,
context, `runtime_error`'s copy). Q, the D3.3 interim's growth after the swap, measured 0 in every run at block
granularity: the apply's copies fit the blocks the region already held.

The count cell (P = 1 MiB): updates of 120 distinct ids, each document holding 138,176 to 138,184 bytes (P / 8 to
P / 7), keep at most 7 pending. The move: D3.1's move assignment of every prepared document (20,000 C-logs, 5,000
C-wiki) allocates nothing and keeps the region's resource; the counted bounds hold (prepare 70.04 / 54.33, take
71.17 / 55.53).

## S5: field names and value bytes in the document's resource

`DocField` and `DocValue` (src/engine/strata/document.h) are allocator-aware, their `name` and `bytes`
`std::pmr::string`s, so the builder's vector puts them in the thread's scratch and the copy-out puts them in the
region, as every other container of the document. `fill` and values.h still build prospect's owned strings at
strata 153f0d02 / prospect 4e676ab; their views wait on the pin bump (below).

Counted locally under `quiet light`, macOS x86_64, Release, `XAPIAND_IR_SITES=1`, at the parent (Xapiand:7e740e91d)
and with the change:

| Cell | Parent | S5 (names, values) | Change | Bound |
|---|---|---|---|---|
| C-logs prepare | 70.04 | 64.08 | -5.96 | 65.06 |
| C-logs take | 71.17 | 65.21 | -5.96 | 66.19 |
| C-wiki prepare | 54.33 | 52.22 | -2.11 | 53.23 |
| C-wiki take | 55.53 | 53.42 | -2.11 | 54.43 |

The rows it removes, C-logs: `field_of`'s name 2.00, the copy-out's names 2.00, `add_value`'s bytes 0.99, the
copy-out's values 0.99 (C-wiki: the values' 1.05 and 1.05). None of them is left at the change.

The pin bump to strata 159c2ff6 and prospect 0113374 does not build without src/database/shard_group.{h,cc}: strata's
group concept now asks `bool transaction(const state&, const entry&, transaction&)` (shard_group.h:269), and
prospect's document parts are spans and views. Its errors at those pins, outside this step's files:
shard_group.h:269 and :275 (and every file including it), tests/test_group_chunk_group.cc (its own application),
tests/test_journal_replay.cc:165, tests/cluster/test_root_admit_rate.cc:103 and test_root_pin_index.cc:116
(`placement::root::transaction`'s third argument). Inside them: src/engine/strata/shard.cc's `fill` (:706-745) and
values.h's `put` (:50-55).

## S5: the pin bump (strata b0d2321f, prospect 0113374) and the apply over the log form

The group's hook reads each command's log form in place (`read_log_form`, src/engine/strata/document.cc) into views
taken from the group's one transaction's `view_storage`, and `fill` builds the leader's parts the same way. A
refilled transaction allocates nothing after its first entry: 12 allocations at the first of 64 entries of 8
documents, 0 over the 63 after (tests/test_indexing_restructure_apply.cc, job 261225-123659-fe4341; at a mutant that
also decodes each document on the heap, 15.6 per document, 261225-123703-6d3260).

Server allocations per document by layer (`counts_all.sh`, Release, macOS x86_64, 4 × 1000-document requests), at
Xapiand:e50349d85 before the bump (job 261225-044832-8d1ff0) and Xapiand:661c87eb5 after it (261225-123724-0d4eba):

| Corpus | Before | After | Change |
|---|---|---|---|
| logs, 200,000 documents | 174.25 | 95.83 | 45% fewer |
| wiki, 50,000 documents | 336.63 | 124.95 | 63% fewer |

The logs rows that move: "apply: transaction build" 37.64 to 0.00, "apply: StrataDocument decode" 23.05 to 0.97,
"StrataDocument build" 15.31 to 10.01, "merge (background)" 14.10 to 3.59 (strata's merges settle at the stop,
b0d2321f). Bytes allocated per document, logs: 165,536 to 158,307. The count run's throughput is not a timing: the
interposer runs under load.


## A3's proof at the head (S1 and S6's pins: msgpack c3a7b36, prospect 00012a9)

`tests/test_indexing_restructure_a3.py`, the design's Proof of A3: per corpus, three loads of 4 × 1000-document
requests, each a plain server (peak RSS, sampled every 0.2 s) and one under count_interpose (allocations per document,
the request path and the merges apart, `sites_all.py`'s "merge (background)" layer); master gets three plain loads.
It exits 1 when a median passes its bar, when a load is not `ok` or indexed another document count, or when the
head's RSS median passes master's plus 2 × (P + R + `width` × B) per open indexer. Release, macOS x86_64, at the
landed code (Xapiand:1d76670e6, job 261225-204406-5924b2: PASS):

| Corpus | Load 1 | Load 2 | Load 3 | Median: request path + merges = all | Bar |
|---|---|---|---|---|---|
| logs, 200,000 documents | 47.56 | 47.43 | 47.69 | 44.04 + 3.48 = 47.56 | 59.0 |
| wiki, 50,000 documents | 82.91 | 83.07 | 82.72 | 72.57 + 10.33 = 82.91 | 91.06 |

| Corpus | Head peak RSS, median of 3 | Master's | Bound (master + 2 × (P + R + `width` × B)) |
|---|---|---|---|
| logs | 402 MiB (411,600 KiB) | 390 MiB (399,716 KiB) | master + 70.2 MiB (71,851 KiB; R 136,545 bytes) |
| wiki | 426 MiB (435,712 KiB) | 411 MiB (421,296 KiB) | master + 109.5 MiB (112,157 KiB; R 1,426,365 bytes) |

Peak RSS moves between rounds by more than the gap: the round before at Xapiand:122c88325 (261225-163659-fa7a05)
read wiki 446 MiB at the head and 396 MiB at master. Three loads per side bound the difference only to a few percent.

At mutant a3-without-pins-2 (Xapiand:1ab82e466: the head with 59d2f6a69's msgpack 1e9aaaf and prospect 0113374) the
same job fails, 90.71 per C-logs document and 125.38 per C-wiki article (261225-204410-9237f4). The pins take 43.15
and 42.47 off. The regions' peak is the region tests' row (S3, above): the server exposes no region stats.
