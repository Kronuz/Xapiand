# feed-cache-root-keys: A document's root reserved keys apply to every field it holds and never leak into later documents

Risk: normal. The lead writes this quest; contributors read it and never edit it. Its machine state
(status, branch, checks, reviews) is in `state.json`: `campaign status feed-cache-root-keys`.

## Outcome

A root reserved key that changes an inherited flag (`_store`, `_index`, `_weight`, ...) applies to every field of its document, whether or not the schema's feed cache already holds the field, and never changes how a later document is indexed. Today `feed_subproperties` replays a field's whole cached specification (src/database/schema/walk.h:226-235), so such a key applies only to fields the cache had not yet seen and then poisons the cache for later documents (indexing-restructure finding F-FC, its journal at Xapiand:e9dc044d7).

## Acceptance criteria

Three to five, at outcome level: `- A1 <criterion>: <the test that shows it>`. An untagged one
needs a job tagged `--for A1` passing at the landed code, often the suite; tag one `[artifact]`
(a committed `path`), `[decision]` (a PLAN.md Decisions id), `[manual]` (checked by hand) or `[ci]`
(CI green at the landed commit) when no job can show it.

- A1 A document `{"_store": false, name, age, body}` after documents that cached name and age stores none of the three, and the plain document after it stores all three, in either order of arrival: a test in tests/test_feed_cache*.cc run by the suite, with a mutant (the cache replaying the whole specification again) failing it on a FAIL line.
- A1b The first document after a schema change carries a root `_store: false`: it stores none of its fields that already exist in the schema (the plan build fills the feed cache for every existing root field before the root keys are processed, index.cc:129-131, plan.cc:126-129; indexing-restructure design re-check H2): a test case beside A1's, with A1's mutant killing it.
- A2 Documents without root reserved keys index byte-identically to the base: indexing-restructure's identity test (C-logs, C-wiki, edges) at this quest's head.
- A3 No indexing class slower than base beyond the A/A's spread (strict, 5 rounds, C-logs and C-wiki `Schema::index` CPU per document).

## Contracts

None. User-visible: documents with root reserved keys index the same regardless of what came before them (a bug fix: today's behavior depends on arrival order).

## Decisions

- Lead, 2026-12-17: option (a) of F-FC: the feed cache serves a field only while its parent's specification is the snapshot's own (no processed reserved key); otherwise the field is fed fresh. Starts after indexing-restructure lands (it holds the schema walk).

## May land early

The test alone (expected to fail until the fix) does not land early; None.

## Tasks

None: one contributor (implementation, strong, high).
