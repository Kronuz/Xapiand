# feed-cache-root-keys: journal

State: ready for review
Quest: .campaign/xapiand/quests/feed-cache-root-keys.md (the lead's; never edit it)

## Doing

- Round 1 done at c01892134 (fix), jobs all passed; journal commits after fa594d771 not pushed (a push would
  cancel the branch's CI run).

## Next

1. Review (lead).

## Blocked on

Lead, file set and criteria (no step stops on them):
1. The fix needs files outside the quest's set: src/database/schema.h (the flag), src/database/schema/specification.cc
   (its default), src/database/schema/dispatch.h (where it is set), and the notes docs/mechanisms/indexing-pipeline.md,
   docs/design/indexing-pipeline.md. walk.h alone cannot tell a document-changed parent specification from the
   schema's own without comparing whole specifications per field. Recommendation: extend the set to these five.
2. `--for A1b` is refused: the tool parses no criterion A1b from the quest file (it lists A1-A3). A1b's cases
   (test_root_store_first_after_schema_change, test_root_store_first_feed_on_snapshot) run in A1's jobs.

## Evidence

| Criterion | Evidence |
|---|---|
| A1 | 261221-224606-296a06 (fails-without: mutant feed-cache-replay, the fix's guard dropped: 8 of 68 checks FAIL, the same 8 as at c11ddf24b without the fix), 261221-224612-84a066 (the test passes at the fix, 68 checks), 261221-224618-37a193 (suite build-test at fa594d771: 243 of 243); A1b's cases are in the same test |
| A2 | 261221-224614-b97ad8 (identity test, C-logs 200,000 and C-wiki 50,000 documents and the edges against the base goldens: 109 checks pass, goldens unchanged) |
| A3 | 261221-231333-dff4c5 (strict A/B, 5 rounds: Schema::index CPU per document B/A 1.004 C-logs, 1.014 C-wiki), A/A 261221-231336-1d857e (base vs a copy of base: 0.975 C-logs, 0.968 C-wiki); both within the A/A's 2.5-3.2% spread |

Also examined: 261221-224608-2f6987 (fails-without: mutant memo-under-root-key fails the new test, 12 of 68;
backs accept-set row 4 in docs/mechanisms/indexing-pipeline.md). 261221-224603-b207c6 (the test at c11ddf24b,
no fix) was cancelled by the tool as stale once fa594d771 changed walk.h; 296a06 stands in for it, with the same
8 failing checks I saw locally at c11ddf24b. Bench binaries: .scratch/xapiand/feed-cache-root-keys/bin/{base,head,base2}
in the home (sha1 324c504e base, 07f134f0 head), Release builds of xapiand_test_indexing_restructure.

## Result

A reserved key a document applies to an object (root or nested: `_store`, `_index`, ...) now reaches every field
below it and never reaches later documents. `specification.flags.document_keys` is set by
`dispatch_process_properties`/`dispatch_write_properties` (dispatch.h) when some key of the object did not
become a field; `feed_subproperties` (walk.h) neither serves nor fills the feed cache under it. At master the
test showed three defects: cached root fields ignored `_store: false` and `_index: "none"`; an object's cached
children under its own `_store: false` landed in the root record (`a`, `n` stored at the top level); a cold
nested feed under a root `_store: false` stopped later documents storing `o.a`. Cost: within the A/A spread
(A3). How it works: docs/mechanisms/indexing-pipeline.md (feed cache paragraph, accept-set row 4 now killed);
docs/design/indexing-pipeline.md's identity exception reworded. Open: index.cc's memo test
`fields.size() == object.size()` now says what `!specification.flags.document_keys` says at the root; one could
replace the other (index.cc is outside this set).

## Rulings I made

- The class (one line): a cached fed specification is served or filled only under an entry specification that no
  document key changed, at the root or any ancestor object. Sites: the index walk's root keys, its objects' own
  keys, the update and write walks (they share `dispatch_process_properties` and `dispatch_write_properties`).
- R1's fc-cold (a root `_store: false` as the first feed on a snapshot, then plain `i`, `k`) already stores `i`
  and `k` at master: the plan memo serves plannable root fields from fresh feeds, masking the cache. The cold
  case that still failed at master is below the root, where no memo serves (test_root_store_first_feed_of_object);
  fc-cold stays in the test as a value check.
- Written keys (dispatch_write_properties) mark the specification too: a write walk then feeds below fresh and
  caches nothing, conservative where the written key is already the new schema's own.
