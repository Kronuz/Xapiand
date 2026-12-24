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
S2 SERVER_S2 against the design's 201.7 / 355.2 after S2.

## S3: what S2 hands it

S3's bound counts, besides its own rows, what S2's rows name but the cells did not reach:

- The record row's other 4 per document: `Data::Data`'s `parse` 3 and the finalise side (`finalise_write`'s
  `set_obj`, `flush` and copies, shard.cc), in the shard's turn.
- The id row's last copy, 1 / 1.05: the slot value list `StringList::serialize` builds, which `add_value` moves
  into the `StrataDocument` that owns it; it goes when the document borrows its storage.
