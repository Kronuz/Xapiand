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
