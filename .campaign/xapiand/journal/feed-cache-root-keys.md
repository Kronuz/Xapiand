# feed-cache-root-keys: journal

State: ready for review
Quest: .campaign/xapiand/quests/feed-cache-root-keys.md (the lead's; never edit it)

## Doing

- Round 1 code done at c01892134: test (c11ddf24b), fix, docs. Local: test 8 of 68 checks fail at c11ddf24b
  (no fix), 68 pass with it; identity test passes at the fix (109 checks, goldens unchanged); the
  memo-under-root-key mutant fails the new test (12 checks). Evidence queued as jobs (below).

## Next

1. Read the jobs; A3 bench binaries: .scratch/xapiand/feed-cache-root-keys/bin/{base,head} in the home.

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
| A1 | <pending> |
| A2 | <pending> |
| A3 | <pending> |

## Result

<pending>

## Rulings I made

- The class (one line): a cached fed specification is served or filled only under an entry specification that no
  document key changed, at the root or any ancestor object. Sites: the index walk's root keys, its objects' own
  keys, the update and write walks (they share `dispatch_process_properties` and `dispatch_write_properties`).
