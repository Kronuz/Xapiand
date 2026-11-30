# more-like-this: journal

State: blocked on lead: the file set lacks the engine seam (two calls), see Blocked on
Quest: .campaign/xapiand/quests/more-like-this.md (the lead's; never edit it)

Keep this current and commit it with the work, so a fresh contributor can continue. `campaign
status` reads State and the first step under Next. State is one of: working, waiting on jobs <ids>,
ready for review, fixing <findings>, blocked on <who>: <what>.

## Doing

Survey done at Xapiand:59db5d7f8 (master after journal-replaces-wal). No code yet: every step
needs a seam file outside the quest's file set.

## Next

1. Once the file set covers the seam below: add the two seam calls with their strata side and
   engine tests, then `src/more_like_this.*` (terms of a stored document via
   `DatabaseHandler::prepare` over the stored object, the code that indexed it) and the A1 tests
   across every field type (keyword, text, string, integer, positive, float, boolean, date,
   datetime, time, timedelta, uuid, geo, term with accuracy), checked against the shard's postings.
2. A2 INFO term list, A3 DSL `more_like_this`, A4 `?nearest`/`?fuzzy`, A5 caps, A6 docs.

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

The quest's file set holds none of the seam the mechanism needs; prospect has the statistics.
Needed, exact signatures:

```cpp
// src/engine/document.h: un-gated; replaces Native::census_terms (census uses it).
using TermSink = std::function<void(std::string_view field, std::string_view term,
                                    termcount wdf, std::span<const termpos> positions)>;
virtual void terms(const TermSink& sink) const = 0;                // Document::Native
void terms(const TermSink& sink) const { native_->terms(sink); }   // Document

// src/engine/shard.h: reads the published view, no turn, like find_key.
struct TermName { std::string_view field, term; };
struct TermStatistics { doccount df = 0; termcount cf = 0; };  // deleted documents included, as prospect counts
virtual task::task<std::vector<TermStatistics>> term_statistics(std::span<const TermName> terms) = 0;
```

The strata side goes in `src/engine/strata/{document,shard}.{h,cc}` over
`prospect::gather_statistics`; read-path wrappers in `src/database/shard.{h,cc}` and
`src/database/handler.{h,cc}` (df summed over an index's shards; `get_document_info` for INFO).
None of these touch `shard_group.*`, `pool.*` or handler's write path.

Options:

1. Widen the file set to `src/engine/document.h`, `src/engine/shard.h`,
   `src/engine/strata/document.*`, `src/engine/strata/shard.*`, `src/database/shard.*`,
   `src/database/handler.*` (read path only), `tests/test_engine_*` for the seam tests.
   Recommended: one mechanism, statistics read directly, as the quest's Contracts say.
2. Keep the set and count df by a term search at `check_at_least = CHECK_ALL` per term: no seam
   change, but O(df) per term, live documents only, a second notion of df beside scoring's, and
   it contradicts "reads prospect's term statistics". Not recommended.

## Evidence

| Criterion | Evidence |
|---|---|
| A1-A6 | none yet |

## Result

None yet.

## Rulings I made

- None yet.
