# indexing-restructure review: correctness

Commit: Xapiand:50042cf2256a
Verdict: CHANGES
Date: 2026-12-14

APPROVE: lands as is, at this commit's code, with no blocking finding. CHANGES: lands once each
blocking finding's fix and its test pass the suite at the fixed commit; with only nits, an APPROVE.
REJECT: the approach is wrong; the quest is re-planned.

Scope: phase 1 (step 1, 1b, 1c, 1e, 1g; 1d and 1f reverted) and D203 O1's schema side, against the merge base
Xapiand:dce2688f0. Not a subagent session of its own (launched as a subagent; no `claude -n` title).

## Evidence I relied on

- Identity 261214-153851-73f2c6 (at e51139226, code-identical to the head): edges, C-logs, C-wiki match the
  goldens; plan walk 199,999 / 49,999; record test 9 checks. Digests cover the engine document's bytes, terms
  (wdf, positions) and record bytes: values, not counts.
- Mutants, each killed for the right reason: uncompleted 1e721f (coverage counters,
  test_indexing_restructure.cc:395-396), wrong-prefix 40a637 (digests, :428), float-as-integer 0e8542 (test_node.cc:3597,
  the D92 table by value), version-stored-general 1e0291 and version-stored-plan 6df6ae
  (test_indexing_restructure_version.cc:97/103/108, key lists).
- Cumulative A/B 261214-142439-e45b1f: Schema::index 0.375 (C-logs) and 0.705 (C-wiki), A/A 1.000 / 1.009,
  matching the row in docs/perf/indexing-restructure.md:29. Base arm is 6b89126fb (src-identical to the merge base).
- GitHub CI run 49409366784 at Xapiand:dd335cc64 (the head differs only in goldens, perf rows and journal).

Not relied on: suite 261214-153859-7ecf89 (see F2).

## What I checked myself

- Read the whole src diff: plan.{h,cc}, index.cc, value.cc, walk.h, schema.h, serialize_exact.{h,cc}.
- `exact_unchanged` (src/serialize_exact.h:38) is the one identity predicate: Serialize::exact
  (serialize_exact.cc:186) and exact_number (:146) take their identity cases from it; the two callers that
  pre-check it (value.cc:250, index.cc:298) only skip a copy. Case by case equal to the base's switch.
- Plan walk vs general walk by reading: same root specification (no reserved key besides scalar `_id` reaches
  the plan), `complete_specification` does not read the item for a concrete field (types.cc:79-127), partial
  index updates overwrite every field they touch (specification.cc:1309), null stores and indexes nothing in both
  (index.cc index_object NIL), `_version` walked for terms in both, stored in neither.
- Lifetimes (Q2): `planned_` points into the caller's `object` and the local `plan`, both alive to plan_walk; the
  general walk already held `fields` pointers into `object` across the same awaits. `MsgPack::unserialize` copies
  into its own zone (msgpack.h Body unpack_tag, no reference function), so the thread_local `out` buffer is not
  aliased. `mut_schema` is a deep copy that never carries the root's plan (Body copy does not copy `_data`); the
  snapshot is never rewritten. 1e's `value` binds `item` or a local optional, never a temporary. No issue found.
- O1 readers of `_version` (Q3): grep of VERSION_FIELD_NAME / DB_SLOT_VERSION, each site read (F1, F3, F4).
- Probes submitted, still queued at writing (owner of the lead's instruction: write from what I have):
  261214-154911-091d47 (base vs head differential over ~150 plan-eligible edge documents: every scalar type,
  D92 numbers from JSON and MessagePack incl. float32/NaN/inf, dates in every form, nulls, ids, reserved, unknown,
  repeated and empty keys; diffs key, terms, values, record, schema changes and error text) and
  261214-154912-2ba014 (the same at the head under ASan+UBSan). Scripts:
  `.scratch/xapiand/review-indexing-restructure-correctness/{probe.cc,diff_walks.sh}`. Their results are not
  part of this verdict; a failure in either is blocking until root-caused (F7).

## Findings

| ID | Blocking | Kind | Finding | Evidence | Fix |
|---|---|---|---|---|---|
| F1 | yes | defect | The suite is red at the head: test_restore_stream's DUMP answers lose `_version` (O1 without item 1), in plain, ASan and TSan ctest. | CI 49409366784 at dd335cc64: test_restore_stream.cc:476 `got.dump == expected.dump` (expected e.g. tests/test_restore_stream.cc:485 `{"_id":"a","n":1,"_version":1}`); dd335cc64..head touches no src or that test | Land O1's schema side only with item 1 (dump/export inject `_version`), or hold e6471ddd0 back until then; test_restore_stream green is the test |
| F2 | yes | gap | The `build-test` check ran zero tests: it configures without `-DBUILD_TESTS=ON`, so ctest prints "No tests were found!!!" and exits 0. The head has no local suite evidence (and it would have caught F1). Likely campaign-wide for quests using this check. | job 261214-153859-7ecf89 log tail; `campaign get indexing-restructure` check line | Add `-DBUILD_TESTS=ON` to the check (the lead's config), rerun at the fixed head |
| F3 | yes | defect | `load_replicas` reads a shard's version only from the record's `_version`, with no slot fallback; under O1 every shard settings record lacks it, so `shard.version` stays UNKNOWN_REVISION and `save_shards` writes unconditionally: the replica list's optimistic-concurrency check is silently lost. The design's O1 premise ("internal readers already fall back", indexing-pipeline.md:409-410) misses this reader, and item 1 does not cover it. | index_resolver_lru.cc:278-285 (no fallback; compare :328-340), :47 default UNKNOWN_REVISION, :206 update with shard.version, handler.cc:329-333 adds the expected version only when known | Fall back to DB_SLOT_VERSION as at :336 (load_replicas needs the document or its version); a test that loads a shard record without `_version` and gets the slot's version, failing without |
| F4 | yes | gap | Two more reads lose `_version` under O1 and are not in item 1's list: a Lua script's old document (handler.cc:440-451, `current_data.get_obj()` with no injection) and a JSON patch's base object (handler.cc:1215-1221; a `test` op on `/_version` now fails). Restores behavior O1's premise promised, so not a narrowing. | file:line above | Inject `_version` from `data.version` in both, or have the owner rule them out explicitly; a test each |
| F5 | yes | gap | 1b, 1c and 1g have no mutant (A2: a mutant per mechanism). The edges take the plan walk on 3 documents, none with a repeated stored key, an ignored field, a non-canonical uuid or a non-epoch date, so e.g. dropping plan_covers' repeated-key rejection (plan.cc:226-233) or uuid from `stored_differs` (plan.cc:79) would likely survive. 1g's "no behavior to mutate" is wrong: dropping date from `stored_differs` changes stored bytes (C-logs epochs). | tests/test_indexing_restructure_mutants.sh:12-30 (five mutants, none in plan_covers, the packing, or stored_differs); job 73f2c6 "edges: plan walk 3" | Plan-eligible edge documents for these cases in the edges fixture; mutants `repeat-stored-key`, `uuid-stored-raw`, `date-stored-raw` with `--fails-without` |
| F6 | no | gap | The `plan && mut_schema` fallback (index.cc:309-314) has no test, and looks unreachable: a plan exists only when `_id` has a concrete type, so the id switch never writes the schema. Show it with a run or delete it (one mechanism). | index.cc:309-314, plan.cc:178 | Test or remove |
| F7 | no | gap | Probes done. Differential 091d47: base and head agree on all 151 documents emitted (137 through the plan walk at the head; every scalar type, D92 numbers from JSON and MessagePack incl. float32/NaN/inf, every date form, nulls, ids, reserved/unknown/repeated/empty keys; key, terms, values, record bytes, schema changes, error text); no head record carries `_version`. ASan/UBSan 2ba014: 155 documents, no ASan report; the only report is UBSan `division by zero` at index.cc:227 (`seq % n_shards`), the keyword-id document without `_id` under the probe's DatabaseHandler with no endpoints. Same line at the base (index.cc:210 there), and every real handler has endpoints: root-caused to the probe, not the change. Both arms stopped there, so the last keyword-id documents are uncompared. | jobs 261214-154911-091d47, 261214-154912-2ba014 (out/head.err) | None for this quest; give the probe placement an endpoint if it is rerun |
| N1 | no | nit | On the plan path `specification` keeps the previous document's state after Schema::index (index.cc:121-123); nothing reads it today (the Lua guard is `!plan &&`). | index.cc:121-123 | None needed; mention if a later step reads it |
| N2 | no | nit | tests/test_indexing_restructure_arms.sh:12 makes its scratch dir under `${TMPDIR:-/tmp}`. | file:line | Use the build dir or `.scratch/` |

## Answers to the lead's questions

1. Identity: no input I could find produces different terms, values, records, schema changes or errors beyond
   `_version` (and its key position when an input names it): by reading, and by the differential probe 091d47 over
   137 plan-walk edge documents (F7). The fixture's missing cases still need mutants (F5).
   `exact_unchanged` has one implementation and its callers agree.
2. Lifetimes: no view outlives its owner or crosses a schema rewrite: by reading, and no ASan report over 155
   probe documents, 137+ through the plan walk (F7).
3. O1: GET and search hits inject `_version` from the slot (search_views.cc:1936-1941, :2097-2101); schemas_lru
   and index settings fall back to the slot. Lost: HTTP DUMP and CLI `--dump` (`_dump_document`,
   handler.cc:929-958; F1 shows it), shard replica versions (F3), Lua old document and patch base (F4). Restore
   never kept a dumped `_version` (the base stamps a new one), so restore is unchanged; replication carries the
   slot. Landing O1 without item 1 breaks test_restore_stream and every dump consumer; F3 and F4 break even with
   item 1.
4. Proof: the identity test checks values (full document bytes, terms with wdf/positions, record bytes); the
   record test checks key lists only; float-as-integer checks values. Claims without a mutant: 1b, 1c, 1g (F5).

## Not run

- The last keyword-id documents of the probes (both stopped at the probe's zero-endpoint placement, F7).
- Lua scripts (not exercised; F4 is by reading).
- A live multi-node run of F3 (by reading; the chain is cited line by line).
- CI at the head (run 49421464829 in progress); performance rows beyond the cumulative one.

## Re-check at Xapiand:9ecb60222

Commit: 9ecb60222b01
Verdict: CHANGES
Date: 2026-12-21

Scope: the quest's whole src diff against its merge base (master Xapiand:d067cf4a6, 10 files): the fold (one walk,
`IndexPlan` as its per-field memo, Xapiand:ce3e13430), e1 (Xapiand:3ec543447), e2 (Xapiand:5d6b0355d),
`exact_unchanged`, F3's slot fallback and the zero-shard refusal. `git diff ce3e13430^..68ceabce3 -- src/` also holds
master's cluster merges (handler.cc, cluster/*, query_dsl.cc and others); none is the quest's. The code is
Xapiand:68ceabce3; 9ecb60222 adds the journal only. Not a session of its own (launched as a subagent).

### Evidence I relied on

- Identity 261217-103703-abdb21 (at 5c2da09bad49, src-equal to the head): edges 67, C-logs 200,000, C-wiki 50,000 against
  goldens r11 recorded at the base (arms d8062d). It is a base-against-folded-head differential, but its edges send
  only 12 documents through the memo whole (128 memo fields), and the corpora are flat (7 and 5 root scalars each).
- Mutants killed for the right reason, each test or mutated line unchanged since: field-order dcdb4c, root-spc-unfed
  fe8fbe, memo-stored-raw 00087e, wrong-prefix 7dfd78 (identity :490), uncompleted 5efbeb (:455-456), float-as-integer
  7be331 (test_node.cc:4243), replicas-record-only 358bfa (replicas.cc:59, :60, :65), loop-serial 602516
  (test_loop_yield.cc:745).
- Build-test 261217-100550-83d00e: 240/240 at ec25eba7a. CI 50121848465 at ec25eba7a green on all six rows.
  `git diff ec25eba7a 68ceabce3 -- src CMakeLists.txt` is empty. CI 50855952491 at 68ceabce3 was in progress at writing.

### What I checked myself

Read: plan.{h,cc}, index.cc, value.cc, walk.h, schema.h, serialize_exact.{h,cc}, index_resolver_lru.{cc,h} against
master; index_subproperties, index_object, index_item_value, complete_specification, dispatch_process_*,
get_partial_paths, MsgPack's copy and data slot (.deps msgpack.h:854, :3470).

- Memo validity, by reading: the memo is read only at the snapshot's root (`parent_properties == schema.get()`), with
  no schema written (`mut_schema`), for a plain scalar, under a root specification equal to the plan's (memo_ is set
  only when `fields.size() == object.size()`: no root key was processed). Its emission equals the walk's: build_plan
  feeds each field from `root_spc` with `restart_specification` and `feed_subproperties` as index_subproperties does;
  complete_specification reads no item for a concrete field (types.cc:83-127); `emit` = a copy updated by one
  partial index specification equals the walk's cumulative `update` (specification.cc:1320-1327 overwrites all five
  fields). Store, duplicate error text and null handling match index_subproperties and index_object NIL.
- Lifetimes, by reading: `memo_` points into the plan, which the local `plan` shared_ptr and the snapshot's slot keep
  alive; it is reset on entry, after index_fields and in the catch, and index_memo is reachable only through
  Schema::index. `by_name` views are built after the last push_back. `nil_version` is a static const NIL only copied
  from. The snapshot's slot is atomic (msgpack.h:3470-3477) and a MsgPack copy builds a fresh body, so a written
  schema never carries a stale plan (msgpack.h:854). No ASan run: no lifetime was in doubt.
- e1: `stored_form` equals master's switch for every type (normalize_uuid(MsgPack) returns non-strings as given,
  utils.cc:151-156). `exact_unchanged` equals the identity cases master's exact_number and Serialize::exact had.
- Probes, scripts `.scratch/xapiand/review-indexing-restructure-correctness/{probe2.cc,recheck.sh}`:
  - Differential base d067cf4a6 against the head, 209 documents on 11 schemas (every scalar type, D92 numbers, nested
    keys equal to root fields, arrays and casts on planned fields, new fields before and after planned ones, dotted
    keys, root reserved keys, persisted root `_store`/`_recurse`/`_strict`/`_index`/`_language`, a uuid `_id`, geo,
    `array/keyword`, nulls, duplicates), 187 of them through the memo: 261221-120247-f9a00f. Four documents differ,
    all in the stored record's keys, all after a root reserved key on a feed cache (R1). Earlier runs 54c820 and
    801eb5 stopped on two master crashes (N1, and the zero-shard division at the base).
  - Memo-guard mutants against the probe and the identity test: guard-root (no root check) killed by the probe (4
    documents, e.g. `{"_id":170,"k":"a","o":{"k":5}}` gives "Format invalid for keyword type: 5"), survived by the
    identity test (3295aa, "OK: 19 checks passed"): G1. guard-written survived both (3295aa): N2. scalar-any and
    null-unstored killed by both (e99d69, identity :490).
  - shards-unchecked at the head (its test changed one line since 624e54): killed, SIGFPE (f64a83).

### Findings

| ID | Blocking | Kind | Introduced | Finding | Evidence | Fix | Class | Regression |
|---|---|---|---|---|---|---|---|---|
| G1 | yes | gap | this branch | The memo's root-only condition has no test: removing `parent_properties != schema.get()` (plan.cc:179) sends nested keys equal to a planned root field through the root's entry, and the identity test still passes. No edge has a nested key equal to a planned root field. | job 261221-114641-3295aa (guard-root: probe killed, identity "OK: 19 checks passed") | An edge whose nested key equals a planned root field of another type (probe2.cc typed 170, 171), golden from the base; a `memo-below-root` mutant in tests/test_indexing_restructure_mutants.sh with `--fails-without` | A mutant per mechanism (A2): the memo's validity conditions (F5's class, H1) | "" (since the fold, ce3e13430) |
| R1 | no | defect | main | The head's records differ from the base's after a document with a root reserved key, on a cold feed cache: build_plan feeds every root field first, so which cached specifications carry a document's root `_store: false` changes (typed 180 stores `i` at the head, not at the base; typed 189, after it, loses `i` at the base, not at the head; fc-warm 2-3 differ in `_version`). Root cause is F-FC on master: cold, a `_store: false` document makes the next plain document store nothing in both arms (fc-cold 2: `record {}`); warm, both arms ignore it alike. The corpora identity of A2 holds; "byte for byte" does not on these inputs. | job 261221-120247-f9a00f (walks.diff; fc-cold and fc-warm cases equal or differing as stated) | feed-cache-root-keys: take these documents as its fails-without (fc-cold 2 must store `i` and `k`); state the cold-cache exception in the identity claim (docs/design/indexing-pipeline.md, Proof) until it lands | Feed cache replays a specification fed under a document's root keys (F-FC, H2) | "" |
| N1 | no | defect | main | A scalar for an object-typed field (`{"o":"scalar into object"}`, `o` an object) hits `assert(... != FieldType::object)` in index_item in both arms, aborting the process where asserts are live. Hunt candidate. | job 261221-113349-54c820 (base.err value.cc:223, head.err value.cc:224) | Throw a ClientError before index_item; a test | Walk type checks | "" |
| N2 | no | nit | this branch | The `mut_schema` condition in index_memo looks equivalent: no mid-document write changes a planned root field's specification; dropping it changed no document in the probe (writes before and after planned fields, dotted keys) nor the identity test. Keep it as a stated guard or delete it. | job 261221-114641-3295aa (guard-written survived both) | None required | Memo validity | "" |
| N3 | no | gap | this branch | CI 50855952491 at the merged head 68ceabce3 was in progress at writing; its src equals ec25eba7a's (CI 50121848465 green). | `gh run view 50855952491` | Read it green before accepting | Proof at the landing head | "" |

Earlier findings, confirmed:

- F1, F4: O1 is reverted: the quest's diff against master touches no handler.* or search_views.cc, so DUMP, the Lua old
  document and the patch base keep `_version`; test_restore_stream passes in 83d00e.
- F2: 83d00e ran 240 tests ("100% tests passed out of 240").
- F3: settings_version (index_resolver_lru.cc:273-288) falls back to the version slot in both loads; replicas-record-only
  358bfa fails at replicas.cc:59/60/65 without it; files unchanged since 11fdece9d.
- F5: plan_covers and its repeated-key check are deleted with the fold; the memo's duplicate check gives the walk's
  error (probe typed 142, 143, 199 equal in both arms). memo-stored-raw 00087e, uncompleted 5efbeb and wrong-prefix
  7dfd78 kill their mutants at code unchanged since.
- F6: the fallback is gone with the fold. F7: the zero-shard refusal throws instead of dividing by zero; the
  shards test fails without it at the head (f64a83).

Answer to the lead: the identity job and the eight mutants cover the memo's stored forms, emission prefixes,
completion, field order, e2's root specification and scalars-only (scalar-any is killed by the identity test, e99d69).
They do not cover the root-only condition (G1), documents with root reserved keys or nested keys equal to root
fields (the edges have one planned document with a root reserved key, `_version`), or cold feed caches (R1).

### Not run

- ASan/UBSan and TSan locally (CI's rows at ec25eba7a; no lifetime in doubt by reading).
- Concurrent indexing against one snapshot (the plan's build race is an atomic slot replace, by reading).
- Lua scripts (usable plans exclude a root script; not exercised).
- The probe on Linux.
