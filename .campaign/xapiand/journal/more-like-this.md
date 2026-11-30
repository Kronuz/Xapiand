# more-like-this: journal

State: waiting on jobs 261130-094132-f096d5 261130-094135-176732 261130-094138-4d6a22 261130-094142-adbb7d 261130-094145-ec1b13 261130-094148-2d731f 261130-094151-0d89ed 261130-094154-bd4be0 261130-094158-e10d3c 261130-094201-bdc519
Quest: .campaign/xapiand/quests/more-like-this.md (the lead's; never edit it)

Keep this current and commit it with the work, so a fresh contributor can continue. `campaign
status` reads State and the first step under Next. State is one of: working, waiting on jobs <ids>,
ready for review, fixing <findings>, blocked on <who>: <what>.

## Doing

Round 1 code done and pushed at Xapiand:dd8dc3cbb: seam (Xapiand:3485e5a3f), `src/more_like_this.*`,
handler read path (`rebuild_document`, `analyze`, `get_term_statistics`, INFO terms, `get_mset`
hook), `_more_like_this` in the DSL, `?nearest`/`?fuzzy` in search and count. Local runs (quiet
light, build/run.sh): test_more_like_this 530 checks, test_more_like_this_select 406,
test_engine_term_statistics 12, test_engine_document 7737, all pass. CI (verify) runs the suite on
the push; ten mutant jobs queued (`tests/test_more_like_this_mutants.sh`, exit 0 = killed).

## Next

1. Read the mutant jobs; a survivor gets a test (keep-version may be equivalent: `_version` may
   not be indexed).
2. After rulings on Blocked on 2-4: A2/A4 docs E2E examples, upgrade note, A6 changelog; the async
   allowlist row.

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

1. A3's `minimum_should_match` (Elasticsearch's default "30%"): neither `engine::Query` nor prospect
   has an OR that requires a count of its subqueries (prospect/include/prospect/*.hh has no
   min-should-match; `Op` has no such operator), and a host rewrite is exponential. Needed in
   prospect, then the seam: `Query::combine(Op::OR, subqueries, parameter)` reading `parameter` as
   the minimum count of matching subqueries (0 or 1: a plain OR), compiled to prospect's
   disjunction with a minimum. Options: (a) a prospect quest for it, then A3 takes the parameter
   (recommended: Elasticsearch's default needs it); (b) A3 lands without it, refusing any
   `minimum_should_match` other than 1 with a 400, and the default is a plain OR. Until a ruling
   I build A3 as (b) so the rest proceeds.
2. `harness/async_check.sh --strict` (A5) fails at Xapiand:dd8dc3cbb on one row:
   `harness/async_allowlist.tsv:5` allows 25 `lock_shard` hits in src/database/handler.cc and
   `get_term_statistics` adds the 26th (a read-path pin, the row's own reason). harness/** is not in
   the set. Options: (a) add the row to the set and bump it to 26 (recommended); (b) fold
   `get_term_statistics` and `get_database_info` into one shard loop, a larger handler diff beside
   master-rows-after-jrw.
3. File set: the docs moved to `site/src/content/docs/**` (D176 site move); the set still names
   `docs/src/content/docs/**`. A2 and A4's E2E examples (reference-guide/documents/info-api.md,
   the search parameters page), the upgrade note (upgrade.md:85) and A6's changelog are all there.

## Messages

- msg-1 (lead: file set widened, build Document::terms and Shard::term_statistics, no CHECK_ALL
  fallback): done at Xapiand:3485e5a3f (seam) and Xapiand:dd8dc3cbb (mechanism, A1-A5); no fallback.

## Evidence

| Criterion | Evidence |
|---|---|
| A1 | ci:Build + unit + smoke at Xapiand:dd8dc3cbb (pending); mutants no-positions 261130-094132-f096d5, keep-version 261130-094135-176732, first-shard-df 261130-094154-bd4be0, no-cf 261130-094158-e10d3c |
| A2 | handler test test_info_terms; mutant no-info-terms 261130-094201-bdc519; docs E2E blocked (Blocked on 3) |
| A3 | ci:Build + unit + smoke (test_more_like_this_select brute force, test_more_like_this_dsl); mutants idf 261130-094138-4d6a22, no-unlike 261130-094142-adbb7d, always-include 261130-094151-0d89ed |
| A4 | handler test test_nearest_and_fuzzy; mutant fuzzy-is-nearest 261130-094148-2d731f; docs E2E blocked (Blocked on 3) |
| A5 | caps: test_document_cap, DSL and nearest caps; mutant no-cap 261130-094145-ec1b13; async_check --strict blocked (Blocked on 2) |
| A6 | docs/mechanisms/more-like-this.md (draft); changelog blocked (Blocked on 3) |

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
