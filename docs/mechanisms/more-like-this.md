> Status: DRAFT (2026-11-30) quest more-like-this; not landed.

# Document terms, more like this, nearest and fuzzy

## What

A document's terms are recomputed from what is stored for it, never kept: strata and prospect hold
no term lists (R-P2, D7). One mechanism serves three features:

1. `INFO` on a document lists each term with its frequency in the document, its positions and its
   statistics in the index, as Elasticsearch's `_termvectors` does.
2. The query DSL's `more_like_this` selects the best terms of the documents (or text) it is given.
3. `?nearest` and `?fuzzy` search with the best terms of the query's top results (alpha.10).

## How

```
stored data --Data::get_obj--> object --Schema::index (DatabaseHandler::prepare)--> engine::Document
engine::Document --Document::terms--> (field, term, wdf, positions)          mlt::terms_of
(field, term) --Shard::term_statistics--> (df, cf), doc_count               mlt::document_terms
```

1. `DatabaseHandler::rebuild_document` reads the stored object and prepares it as a write would
   (`prepare`, the same schema code that indexed it), and writes nothing. The terms equal the ones
   indexing wrote, positions included (A1, `tests/test_more_like_this.cc`).
2. `engine::Document::terms` (src/engine/document.h) lists a built document's terms in arrival
   order; the key is not a term. The census's sorted listing is built on it.
3. `engine::Shard::term_statistics` (src/engine/shard.h) reads prospect's own statistics over one
   snapshot (`prospect::snapshot_term_statistics`, `snapshot_statistics`): df, cf and the document
   count, deleted documents included until a merge drops them, which is what the relevance weights
   read. `DatabaseHandler::get_term_statistics` sums them over an index's shards.
4. `mlt::document_terms` (src/more_like_this.h) joins both, by field then term; `mlt::to_info` is
   INFO's form.
5. `_more_like_this` (the query DSL): `mlt::parse_more_like_this` reads Elasticsearch's
   parameters with the DSL's leading underscore (`_like`, `_unlike`, `_fields`,
   `_max_query_terms` 25, `_min_term_freq` 2, `_min_doc_freq` 5, `_max_doc_freq`,
   `_min_word_length`, `_max_word_length`, `_minimum_should_match`, `_include` false). Liked ids
   are rebuilt; liked texts are analyzed by `DatabaseHandler::analyze` through each of `_fields`.
   `mlt::select_terms` keeps Lucene's MoreLikeThis order: tf summed over everything liked, times
   the classic idf `1 + ln((N + 1) / (df + 1))`, the best `_max_query_terms`, unliked terms
   skipped. The query is their OR, without the liked documents unless `_include`.
6. QueryDSL reads the DSL synchronously, so `DatabaseHandler::get_mset` resolves every
   `_more_like_this` node first (`mlt::resolve`, tasks) and holds the answers in an
   `mlt::Resolved::Scope` while `QueryDSL::get_query` runs; QueryDSL finds each by its node.
7. `?nearest` and `?fuzzy` (`mlt::similar_query`): the query's top `n_rset` hits are liked, their
   terms filtered to `field` (a field's prefix) and `type` (its type character), and the best
   min(`n_eset`, `n_term`) selected as above with no frequency floors, but skipping terms in more
   than `mlt::EXPANSION_MAX_DOC_FREQ_SHARE` (half) of the index's documents (Lucene's `maxDocFreqPct`; the
   idf floors at 1, so such a term wins on its summed frequency and matches half the index);
   `_more_like_this` keeps Elasticsearch's unbounded `max_doc_freq`. `?nearest` searches with
   their OR; `?fuzzy` ORs them with the query, or with `?nearest`'s OR when both are given (each
   expanded from the query's own top hits, as alpha.10's Xapian search did).

## Bounds

`mlt::MAX_DOCUMENT_TERMS` and `mlt::MAX_QUERY_TERMS` (65536 each, Elasticsearch's
`index.max_terms_count`) cap the terms one `_more_like_this`, `?nearest` or `?fuzzy` likes, and
`_max_query_terms`, `n_eset`, `n_term` and `n_rset`: past them a 400. The liked terms are merged as
each document is read (`Liked` in src/more_like_this.cc): summed per (field, term), without
positions, and counted once however many documents hold them. The 400 comes the moment the
distinct terms pass the cap, before the next document is read, so a request never holds more than
the cap's terms. A `_fields`, `nearest.field` or `fuzzy.field` that no document has (not in the
schema, and not under a namespace) is a 400.

## Differences

- `_minimum_should_match` takes Elasticsearch's integer, percentage and conditional forms
  (default "30%"; "3<90%", "2<-25% 9<-3"); `mlt::minimum_should_match` computes m, and
  `mlt::or_query` takes it. Until the engine's OR of at least m clauses lands
  (prospect-min-should-match) the OR matches any one.
- A schema with a script runs it again on the stored object; a script that is not idempotent
  gives other terms than indexing wrote.

## Against the Xapian-only release

Top-10 overlap of `?nearest` and `?fuzzy` with the final Xapian-only release (`origin/xapiand` at
Xapiand:cfc2a5b80, run as a binary), on the docs' sample corpus (`accounts.ndjson`, 1000 documents,
`RESTORE /bank/` on both, default shards). A query is
`SEARCH /bank/?q=accountNumber:N&MODE&MODE.field=personality&limit=10`; overlap@10 is |A and B| / 10
over the hits' `_id`. The sources are the docs' example account (121931) and 60 documents sampled
with a fixed seed, in both modes, plus variants of settings on 20 of the sample; 284 queries, every one
answered 200 on both. The script is `harness/mlt_overlap.py`.

Before the common-term bound (job 261130-152043-ea2f36) and after it (job 261130-154425-dea851, at
Xapiand:a8c5fbaab; per-query rows in each log):

| Set (both modes) | Queries | Mean before / after | Median before / after | Min |
|---|---|---|---|---|
| All | 284 | 0.343 / 0.359 | 0.3 / 0.3 | 0.1 / 0.1 |
| `field=personality`, defaults (n_rset 5, n_term 10) | 122 | 0.258 / 0.277 | 0.2 / 0.3 | 0.1 / 0.1 |
| no `field` (every field) | 40 | 0.450 / 0.450 | 0.5 / 0.5 | 0.1 / 0.1 |
| `n_term=1` | 40 | 0.417 / 0.417 | 0.35 / 0.35 | 0.1 / 0.1 |
| `n_rset=1` | 40 | 0.245 / 0.255 | 0.2 / 0.2 | 0.1 / 0.1 |
| `n_rset=1`, `n_term=3` | 40 | 0.510 / 0.550 | 0.5 / 0.6 | 0.1 / 0.1 |

The bound moves the overlap by 0.016 overall and does not close the gap: 2 of 284 answers agree on all
ten hits, and the first hit (the source account itself) is the same in 281 of 284.

What the bound changed is the size of the matched sets (`?nearest`, `field=personality`, the `total`
of each answer; the release's is an estimate in multiples of 10 at `limit=10`):

| Set (`?nearest`) | Ours before / after (median matches) | Release |
|---|---|---|
| defaults, 61 sources | 939 / 520 | 300 |
| `n_rset=1`, 20 sources | 1000 / 526 | 300 |
| `n_rset=1`, `n_term=3`, 20 sources | 503 / 60 | 60 |
| `n_term=1`, 20 sources | 3.5 / 3.5 | 21 |

For account 780 (source 441735), `n_term=3` matched 519 documents before and 10 after (the release:
30); `n_term=10` matches 134 after (the release: 200; job 261130-160931-4d77d7). At the defaults the
matched set is still larger than the release's (520 against 300): terms just under half the index are
still taken, and the release's terms are rarer.

What still differs, measured (the Xapian side by its answers only):

1. Which terms are taken. Ours takes Lucene's classic tf x idf with tf summed over the `n_rset` hits;
   the release's matches grow by about 25 documents per term (29, 50, 75, 133 and 293 at `n_term` 1,
   2, 3, 5 and 10 for account 780): every term it takes is moderately rare. Across five sources and
   `n_term` 1, 2, 3, 5, 10 the two servers' matched sets were never equal.
2. How the same terms are ranked is not measured: the matched sets differ first (point 1), so any
   difference between this engine's weights and the release's is mixed into it.
3. `total` is exact here. The release's `total` with `limit=10` is an estimate (multiples of 10: 100,
   200, 300); with `limit=1000` it equals the matches.
4. Without `field` (every field) the overlap is 0.45 and does not move with the bound; the cause is
   not examined. Neither side was given field weights.

The causes in 1 are inferred from the matches and the terms' document frequencies (INFO), not from the
release's code.
