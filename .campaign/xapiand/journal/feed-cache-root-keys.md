# feed-cache-root-keys: journal

State: waiting on jobs 261221-224603-b207c6 261221-224606-296a06 261221-224608-2f6987 261221-224612-84a066 261221-224614-b97ad8 261221-224618-37a193 261221-231333-dff4c5 261221-231336-1d857e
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
| A1 | 261221-224603-b207c6 (fails-without at c11ddf24b, test only), 261221-224606-296a06 (fails-without, mutant feed-cache-replay), 261221-224612-84a066 (the test passes at the fix), 261221-224618-37a193 (suite, build-test); A1b's cases are in the same test |
| A2 | 261221-224614-b97ad8 (identity test, C-logs, C-wiki, edges against the base goldens) |
| A3 | 261221-231333-dff4c5 (strict A/B, 5 rounds, base c11ddf24b vs head c01892134 binaries), A/A 261221-231336-1d857e (base vs a copy of base) |

Also queued: 261221-224608-2f6987 (fails-without, mutant memo-under-root-key against the new test; backs the
mechanism note's accept-set row 4). Bench binaries: .scratch/xapiand/feed-cache-root-keys/bin/{base,head,base2}
in the home (sha1 324c504e base, 07f134f0 head), Release builds of xapiand_test_indexing_restructure.

## Result

<pending>

## Rulings I made

- The class (one line): a cached fed specification is served or filled only under an entry specification that no
  document key changed, at the root or any ancestor object. Sites: the index walk's root keys, its objects' own
  keys, the update and write walks (they share `dispatch_process_properties` and `dispatch_write_properties`).
