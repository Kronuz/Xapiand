# feed-cache-root-keys review: correctness

Commit: c01892134
Verdict: APPROVE
Date: 2026-12-21

## Evidence I relied on

All at fa594d771 / 1bd9eacd9 (journal-only commits after c01892134; `git diff c01892134 fa594d771` touches only the
journal):

- A1: 261221-224612-84a066 (test_feed_cache_root_keys at the fix, 68 checks pass); 261221-224618-37a193 (suite,
  243 of 243, RelWithDebInfo with asserts on).
- A1 fails-without: 261221-224606-296a06 (mutant feed-cache-replay, the guard at walk.h:229 dropped): 8 of 68 FAIL,
  the first at test_feed_cache_root_keys.cc:124 `CHECK(!doc.stores("name"))`, a cached root field stored under a
  root `_store: false`. That is the defect the quest names, so the test fails for the right reason. It also fails
  the nested cold case (lines 205, 207: `o.a` not stored by the plain documents after a cold root `_store: false`)
  and the nested object case (191, 192).
- 261221-224608-2f6987 (mutant memo-under-root-key): 12 of 68 FAIL, A1b's line 160 among them.
- A2: 261221-224614-b97ad8 (identity test, C-logs 200,000, C-wiki 50,000 and the edges, 109 checks, goldens
  unchanged in the diff).
- A3: 261221-231333-dff4c5 (Schema::index CPU per document, B/A 1.004 C-logs, 1.014 C-wiki) against the A/A
  261221-231336-1d857e (0.975, 0.968). Within the A/A's spread, and `planned` is 199,999 / 49,999 in both arms, so
  the memo still serves ordinary documents.

## What I checked myself

Code: for an object with no reserved key, both dispatch loops (dispatch.h:84-102, 114-135) emplace every key, so
`fields.size() - before == object.size()` holds and the flag stays clear. Ordinary documents keep the cache, which
the code shows and A3 corroborates. Every reserved key a handler applies, `_dynamic`, `_strict` and the detection
keys included (dispatch.h:717-721), and `_namespace`, `_value` and `_recurse`, leaves one key short and sets the
flag, with no list of keys to maintain. The flag is reset at every walk entry (index.cc:118/122/132/134,
update.cc:96/583; plan.cc:105 builds `root_spc` from `default_spc`). It is inherited because
`restart_specification` leaves it alone, and it reaches siblings only through the parent: index_new_object
restores `spc_start` after each field (index.cc:597-637). A cached specification is filled only under a clear flag,
so a cache hit (walk.h:236) never clears a set one. `flags` is only ever copied whole by the copy and move
constructors (specification.cc:934, 955). add_field's object path (properties.cc:110, index.cc:501/558) calls
dispatch_write_all_properties directly and sets no flag. That is safe because inheritable keys are written into
the new field's schema node (write_store, write_index and the rest), so they become the schema's own.

Probes: `.scratch/xapiand/review-feed-cache-root-keys/probe.sh VARIANT...` with `test_review_fcrk_probe.cc`
(copied into tests/ by the script):

- 261222-003505-0dfa9a (head, guard-dropped): at the head the probe passes 32 checks. Its cases are a root
  `_store: false` over a two-level cached `o.p.a`, an array of objects `arr[].a` and a dotted `o.a`, a nested
  `_index: "none"`, an object's `_store: false` beside a sibling object in either order, and a root `_strict: true`
  that refuses its own document's new untyped field and not the next document's. With the guard dropped, the
  two-level, array, dotted and nested-index cases FAIL (probe lines 113, 146, 158, 179), so they exercise the cache
  and the fix covers them. The sibling and `_strict` cases pass with or without the guard.
- 261222-003506-2b10e0 (plan-fills, plan-fills-guard-dropped): with the plan build filling the feed cache before
  the root keys (the H2 shape A1b names, plan.cc:132 `false` to `true`), both tests still pass. With the guard
  dropped as well, A1b's line 160 FAILs, so the guard defends H2 as well as the memo conjunct.
- 261222-003507-908dd2 (write-flag-dropped): dropping the flag in dispatch_write_properties leaves both tests
  passing (F1).

## Findings

| ID | Blocking | Kind | Introduced | Finding | Evidence | Fix | Class | Regression |
|---|---|---|---|---|---|---|---|---|
| F1 | no | gap | this branch | No test kills the flag set in dispatch_write_properties (dispatch.h:948-955). On these inputs it is conservative: written keys become the schema's own. | 261222-003507-908dd2 | Keep it with a test that kills it, or drop it, since write walks write their keys into the schema. Lead's call. | cached spec served only under the schema's own | "" |
| F2 | no | nit | this branch | A1b's mutant at master's plan (plan.cc:132 feeds with `cached=false`) is memo-under-root-key, not A1's feed-cache-replay as the quest text says; A1's guard kills A1b only in the H2 shape. | 261221-224608-2f6987, 261222-003506-2b10e0 | None needed: both mechanisms that defend A1b are killed by the test. | cached spec served only under the schema's own | "" |
| F3 | no | nit | this branch | Two expressions of one condition: index.cc:139 `fields.size() == object.size()` and `!specification.flags.document_keys` at the root (the journal's Open). | index.cc:139, dispatch.h:151 | Use the flag in index.cc if the file set extends to it. | one mechanism | "" |
| F4 | no | gap | main | On a schema with no properties, a first document's root `_store: false` is written into the schema, and the plain document after it stores neither `a` nor `o.b`. A root key does change later documents here, through the schema write rather than the feed cache. | 261222-003505-0dfa9a (probe_write_path_new_schema, informational) | Owner's call, user-visible: keep it (the first document defines a new schema, today's behavior), or keep a document's root reserved keys per-document on a new schema too. Hunt candidate. | document keys reach later documents | "" |

## Not run

The full suite with the probe file added (the probe is not part of the suite). Sanitizers and other platforms are
CI's. `_namespace`, `_value` and `_recurse` documents over cached fields were checked by code reading only. The
update and write schema walks (update.cc) under the flag were not probed beyond code reading: the flag only stops
caching there. Lua `_script` builds were not checked.

Notes: the fix needs files outside the quest's set (schema.h, specification.cc, dispatch.h and the two docs; the
journal's Blocked item 1), which is the lead's call. specification.cc:1046 `to_obj` does not print `document_keys`
(debug output only).
