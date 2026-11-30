# more-like-this: journal

State: waiting on jobs 261130-154421-d8691f (mutant no-common-bound), 261130-154425-dea851 (overlap rerun); then docs numbers, then ready for review. Done: ruling implemented at Xapiand:a8c5fbaab (local 547 + 442 checks); test_loop_yield 261130-151542-c60666 passed (879 checks, at 4f2b9059e)
Quest: .campaign/xapiand/quests/more-like-this.md (the lead's; never edit it)

Keep this current and commit it with the work, so a fresh contributor can continue. `campaign
status` reads State and the first step under Next. State is one of: working, waiting on jobs <ids>,
ready for review, fixing <findings>, blocked on <who>: <what>.

## Doing

Overlap@10 against the Xapian-only release (job 261130-152043-ea2f36; the first, 261130-150724-c56426,
failed because the script's readiness loop did not sleep on a non-200 answer while the old node was
starting; fixed and a local run showed both nodes start): mean 0.343, median 0.3, min 0.1 over 284
queries; defaults on `personality` 0.258 / 0.2 / 0.1. Written in docs/mechanisms/more-like-this.md
("Against the Xapian-only release"). The cause is term selection (classic idf floors at 1, so common
words with a high summed tf are taken; the release takes moderately rare terms).

Master merged (Xapiand:4f2b9059e, master-rows-after-jrw at e7c7bf85e). Overlap run: the script is
.scratch/xapiand/mlt-overlap/overlap.py (outside the file set: harness/ is not in it, uncommitted);
ours = this worktree's build/bin/xapiand at Xapiand:114f9e80b's code, theirs = `origin/xapiand` at
Xapiand:cfc2a5b80 built in ../xapian-only (cmake -G Ninja, RelWithDebInfo; it prints 1.0.0-alpha.10).

Lead's diff read, L1-L3 (Xapiand:114f9e80b). L1: `Liked` (src/more_like_this.cc) merges the liked
terms per (field, term) as each document is read, no positions, and refuses with the 400 the moment the
distinct terms pass the cap, in `_more_like_this` and in ?nearest/?fuzzy (which had no cap);
`more_like_this_query` and `similar_query` take the cap as a defaulted parameter (as
`document_terms` does), no knob in a production path. L2: a term counts once however many documents
hold it, and statistics are read once per distinct term (unliked terms read none). L3: `_fields`,
`nearest.field`, `fuzzy.field` refuse a path no document has through `field_prefix`; the earlier
`_fields` test (`prefix.field.empty()`) never failed, as every path has a prefix (the lead's belief
that `_fields` refused was not so), so both paths now use `schema_has`, a walk of the schema's
properties (a namespace accepts any name). Tests: `test_liked_terms_cap` (at the cap accepted, one
less refused for "distinct terms" before a later missing id is read, the same document three times
counts once, ?nearest and ?fuzzy at and under the cap), `test_similar_unknown_field` (nearest,
fuzzy, `_fields`); local 545 checks. Mutants (tests/test_more_like_this_mutants.sh): no-gather-cap
261130-145757-a40229 (A5), unknown-field-ok 261130-145801-b0132a (A4). Class swept: every path
that reads liked terms (DSL ids, DSL texts, unlike, ?nearest, ?fuzzy) goes through `Liked`.

Round 3 done at Xapiand:6512e5a2e (pushed). CI at cb0f4e7c9 failed the docs E2E (and the
sanitizer jobs' E2E) on 3 assertions, one cause: `docs_to_postman.py` builds the query with
`parse_qs` without `keep_blank_values`, so a bare `&nearest` or `&fuzzy` was dropped and CI searched
without them (the logged requests carry neither). The server was right for 1-2; for 3, alpha.10
(src/engine/xapian/search.cc at v1.0.0-alpha.10) composed both: nearest's elite set instead of the
query, OR fuzzy's, each from the query's own top hits, so the 400 was the bug. Fixed at
Xapiand:342541560: `mlt::Similar` holds both `Expansion`s, the examples write `nearest=true` and
`fuzzy=true`, the third example shows both together (200) and the 400 example is the n_eset cap.
msm conditional forms (lead's ask, msg-2) at the same commit. Local: select 442 checks,
more_like_this 534, docs E2E GREEN (`harness/run_all.sh e2e` at the build of 342541560).
Then (lead's message after round 3) the cause in the converter, at Xapiand:29915bc4d:
`docs_to_postman.py` reads each query part in order and sends a bare flag bare; the examples are
back to the bare `&nearest`/`&fuzzy` the docs teach. Its collection now sends 6 bare flags beyond
commit/volatile/echo (nearest, fuzzy, pretty); local docs E2E GREEN with it. CI's Functional E2E
decides the rest.

## Blocked on

Nothing.

## Decisions

- Lead's ruling, 2026-11-30 (on the overlap decision): option (b), framed as Lucene's maxDocFreqPct.
  The cause is that `idf` floors at 1, so the tf summed over n_rset hits picks terms in half the index
  (account 780 at n_term=3 matched 519 documents; the release's terms match about 25). `?nearest` and
  `?fuzzy` (`expansion_query`) skip terms whose df is above 50% of the index's documents, one constant
  `mlt::EXPANSION_MAX_DOC_FREQ_SHARE` in src/more_like_this.h; `_more_like_this` keeps Elasticsearch's
  defaults (max_doc_freq unbounded).

## Next

1. Review. CI at the pushed head (master merged at Xapiand:faa519462): the only reds expected are
   test_loop_yield's, both pre-existing:
   - :816/:820 (parallel vs serial RESTORE of new numeric ids): master fd6707395 under ASan failed
     1 of 10 (261130-133059-3dec46), this branch 0 of 10 (261130-133053-090d00); locally 1 of 20 on
     the branch's plain build. The lead's explorer owns it.
   - :703 chores ratio: a hunt row (Xapiand:c7dd15d3d), also on journal-replaces-wal's CI 2026-11-24.
2. When prospect-min-should-match lands: `or_query` passes `minimum` to the engine's OR.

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

Nothing. Lands after prospect-min-should-match and master-rows-after-jrw (merge master when it
lands; both change shard.cc).

## Messages

- msg-1 (lead: file set widened, build Document::terms and Shard::term_statistics, no CHECK_ALL
  fallback): done at Xapiand:3485e5a3f (seam) and Xapiand:dd8dc3cbb (mechanism, A1-A5); no fallback.

- msg-2 (lead: msm full ES forms behind one call, allowlist bump after checking, docs under site/):
  done at Xapiand:a49e62d71, a33e1b658 (get_term_statistics: lock_shard and engine_for_read as
  find_docid_term, no turn; in-memory dictionary reads, no I/O), 7f3d753f7. Conditional forms
  ("3<90%", "2<-25% 9<-3", spaces around '<') at Xapiand:342541560 instead of the 400, with
  test_minimum_should_match_conditions; a negative share that truncates to none now leaves all
  clauses ("-25%" of 3 is 3), as Elasticsearch's calculateMinShouldMatch. Mutants
  msm-bound-exclusive 261130-110335-51eb25, msm-negative-truncates 261130-110338-2b2b8f.

- Lead's message after round 3 (file set widened; fix docs_to_postman.py; bare examples): done at
  Xapiand:29915bc4d, see Doing; `=true` examples reverted.

- Lead's round-3 assignment (CI red on 3 docs assertions): answered under Doing; mutants read: all
  10 earlier ones killed (jobs 261130-094132-f096d5 ... 261130-094201-bdc519, at Xapiand:dd8dc3cbb and
  a33e1b658's code); fuzzy-is-nearest is rewritten for the new shape and queued again.

## Evidence

| Criterion | Evidence |
|---|---|
| A1 | ci:Build + unit + smoke at Xapiand:6512e5a2e (pending); mutants killed: no-positions 261130-094132-f096d5, keep-version 261130-094135-176732, first-shard-df 261130-094154-bd4be0, no-cf 261130-094158-e10d3c |
| A2 | handler test test_info_terms; mutant killed: no-info-terms 261130-094201-bdc519; docs E2E info-api.md "the terms with their frequencies" (ci:Functional E2E at 6512e5a2e, pending; local GREEN) |
| A3 | ci:Build + unit + smoke (test_more_like_this_select brute force, test_minimum_should_match(_conditions), test_more_like_this_dsl); mutants killed: idf 261130-094138-4d6a22, no-unlike 261130-094142-adbb7d, always-include 261130-094151-0d89ed; msm-bound-exclusive 261130-110335-51eb25, msm-negative-truncates 261130-110338-2b2b8f |
| A4 | (common-term bound: test_nearest_and_fuzzy, mutant no-common-bound 261130-154421-d8691f pending) handler test test_nearest_and_fuzzy (both together included); docs E2E search-api.md "Similar documents" (ci:Functional E2E at 6512e5a2e, pending; local GREEN); mutants killed: fuzzy-is-nearest 261130-110329-f577f2, no-nearest-with-fuzzy 261130-110332-2a3c70 (earlier fuzzy-is-nearest 261130-094148-2d731f killed on the old shape) |
| A5 | caps: test_document_cap, DSL and nearest caps, docs E2E n_eset past the cap; mutant killed: no-cap 261130-094145-ec1b13; async_check --strict clean locally at Xapiand:a33e1b658 |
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
  n_rset hits (the elite set picked n_term of the n_eset best); both at once compose as alpha.10's
  Xapian search did (round 3 replaced an earlier 400).
- The converter keeps an explicit empty value (`k=`) as an empty value, where parse_qs dropped it;
  only a part without `=` is a bare flag.
- A schema script runs again when a stored document is rebuilt (as PATCH does); a script that is
  not idempotent gives other terms. Listed in the mechanism note.
