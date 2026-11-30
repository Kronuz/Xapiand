# more-like-this: journal

State: waiting on jobs 261130-094142-adbb7d 261130-094145-ec1b13 261130-094148-2d731f 261130-094151-0d89ed 261130-094154-bd4be0 261130-094158-e10d3c 261130-094201-bdc519 (and CI at the pushed head)
Quest: .campaign/xapiand/quests/more-like-this.md (the lead's; never edit it)

Keep this current and commit it with the work, so a fresh contributor can continue. `campaign
status` reads State and the first step under Next. State is one of: working, waiting on jobs <ids>,
ready for review, fixing <findings>, blocked on <who>: <what>.

## Doing

Round 2 done at Xapiand:7f3d753f7: minimum_should_match in ES's forms behind `mlt::or_query`
(Xapiand:a49e62d71), allowlist row 25 to 26 after checking the claim (Xapiand:a33e1b658), docs E2E for
INFO's terms, ?nearest and ?fuzzy, changelog and upgrade note (Xapiand:7f3d753f7). Local: select 424
checks, more_like_this 531, `async_check.sh --strict` clean (276 hits, unclassified 0).

## Next

1. Read the remaining mutant jobs; a survivor gets a test.
2. When prospect-min-should-match lands: `or_query` passes `minimum` to the engine's OR (one line),
   and test_more_like_this_dsl checks the "30%" default filters.

## Survey

- Recompute: `DatabaseHandler::prepare(document_id, ver, obj, data)` (src/database/handler.h:179)
  builds the `engine::Document` from a stored object without writing; it is indexing's own path.
- Enumerate a built document's terms: only `Document::Native::census_terms`, compiled under
  `ENGINE_CENSUS` only, without field names or positions. `StrataDocument` has everything
  (`fields()`, `terms()`, `positions_of()`) but only `src/engine/strata/**` may name it.
- Statistics: prospect already has them: `prospect::snapshot_term_statistics(segs, field, term)`
  gives `{df, cf}`, `gather_statistics(segs, names)` batches them with `snapshot_statistics`
  (doc_count, total_length) (prospect/include/prospect/searcher.hh:135-197). The engine seam
  (`engine::Shard`, src/engine/shard.h) does not expose them; `stats()` has doc_count only. No
  prospect quest is needed.
- alpha.10: `?nearest` defaults n_rset 5; `nearest.n_rset|n_eset|n_term|field|type` and the same
  for `fuzzy` (src/database/handler.cc:2451-2525 at v1.0.0-alpha.10).
- INFO is `info_view` in src/server/search_views.cc:1277 (there is no src/server/info_views.*);
  it calls `DatabaseHandler::get_document_info` (handler.h:313), outside the set too.

## Blocked on

Nothing. The quest lands after prospect-min-should-match (lead, msg-2).

## Messages

- msg-1 (lead: file set widened, build Document::terms and Shard::term_statistics, no CHECK_ALL
  fallback): done at Xapiand:3485e5a3f (seam) and Xapiand:dd8dc3cbb (mechanism, A1-A5); no fallback.

- msg-2 (lead: msm full ES forms behind one call, allowlist bump after checking, docs under site/):
  done at Xapiand:a49e62d71, a33e1b658 (get_term_statistics: lock_shard and engine_for_read as
  find_docid_term, no turn; in-memory dictionary reads, no I/O), 7f3d753f7.

## Evidence

| Criterion | Evidence |
|---|---|
| A1 | ci:Build + unit + smoke (pending at the head); mutants killed: no-positions 261130-094132-f096d5, keep-version 261130-094135-176732; queued: first-shard-df 261130-094154-bd4be0, no-cf 261130-094158-e10d3c |
| A2 | handler test test_info_terms; mutant no-info-terms 261130-094201-bdc519; docs E2E: info-api.md "the terms with their frequencies" (ci:Functional E2E, pending) |
| A3 | ci:Build + unit + smoke (test_more_like_this_select brute force, test_more_like_this_dsl); msm forms test_minimum_should_match; mutants killed: idf 261130-094138-4d6a22; queued: no-unlike 261130-094142-adbb7d, always-include 261130-094151-0d89ed |
| A4 | handler test test_nearest_and_fuzzy; mutant fuzzy-is-nearest 261130-094148-2d731f; docs E2E: search-api.md "Similar documents" (ci:Functional E2E, pending) |
| A5 | caps: test_document_cap, DSL and nearest caps; mutant no-cap 261130-094145-ec1b13; async_check --strict clean locally at Xapiand:a33e1b658 |
| A6 | docs/mechanisms/more-like-this.md; site/src/content/docs/changelog.md (Unreleased, Added) |

## Result

None yet.

## Rulings I made

- The DSL hook without `src/query_dsl.h`: the handler resolves every `_more_like_this` node first
  (tasks) and QueryDSL reads each by its node from an `mlt::Resolved::Scope` on its thread while
  `get_query` runs (src/more_like_this.h). A member on QueryDSL would be more explicit; it needs
  query_dsl.h in the set.
- DSL parameter names take the DSL's leading underscore (`_like`, `_fields`, ...); a liked
  document is `{"_id": ...}`; a liked text needs `_fields`.
- Caps: `MAX_DOCUMENT_TERMS` and `MAX_QUERY_TERMS` are 65536, Elasticsearch's
  `index.max_terms_count` (the largest of the peers'); past them a 400.
- INFO's term list uses Elasticsearch's `_termvectors` names: `terms.<field>.<term>` with
  `term_freq`, `doc_freq`, `ttf`, `positions`; the field is the engine field's name.
- Statistics count deleted documents until a merge drops them, as prospect's scoring does, so the
  weights equal what the search weighs.
- ?nearest/?fuzzy take the best min(n_eset, n_term) terms by Lucene's classic tf-idf over the top
  n_rset hits (the elite set picked n_term of the n_eset best); both at once is a 400.
- A schema script runs again when a stored document is rebuilt (as PATCH does); a script that is
  not idempotent gives other terms. Listed in the mechanism note.
