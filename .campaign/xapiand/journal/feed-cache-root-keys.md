# feed-cache-root-keys: journal

State: working
Quest: .campaign/xapiand/quests/feed-cache-root-keys.md (the lead's; never edit it)

## Doing

- Round 1: tests/test_feed_cache_root_keys.cc (A1 both orders, A1b, and the class sweep: an object's own
  `_store`, a root `_index`) written first; show it fails at the base, then the fix (option (a)).

## Next

1. Commit the test, queue its fails-without job at that commit (`--for A1,A1b`).
2. The fix: a `document_keys` specification flag set where a document's reserved keys are consumed
   (dispatch.h `dispatch_process_properties`, `dispatch_write_properties`); `feed_subproperties` neither serves
   nor fills the cache under it.
3. Evidence: suite, identity test (A2), the `feed-cache-replay` mutant, A3 strict A/B with an A/A.

## Blocked on

Nothing yet.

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
