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
   min(`n_eset`, `n_term`) selected as above with no frequency floors. `?nearest` searches with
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
