# msgpack-zone-decode: journal

State: ready for review (F7, F8 at msgpack:38e58a0)
Quest: .campaign/xapiand/quests/msgpack-zone-decode.md (the lead's; never edit it)

Keep this current and commit it with the work, so a fresh contributor can continue. `campaign
status` reads State and the first step under Next. State is one of: working, waiting on jobs <ids>,
ready for review, fixing <findings>, blocked on <who>: <what>.

## Doing

Round 3 code at msgpack:1a7ce33, design approved by the lead with two changes (msg: O6 moves only this value's
bodies; O7 never writes or copies on a read). O7 as built: a repeated key on a view folds in entries of the
value's own and its ancestors' entries move there too (path copy of entry arrays, only on repeated keys), so
`serialize`/`to_string`/`hash` of a view equal the owned value's; the shared tree is never written (R9).
Found while building: `hash()` made temporary bodies outside the index, which a fold could not repoint; it now
hashes the index (XOR, order-free; same value).

Class swept (writes through a view): `_assignment` (+ key rename), `_initializer`, `_erase` x3, `_clear`,
`_append`, `_put` x3, `_emplace`, `_insert`, `update`, `reserve`, `+= -= *= /=` (number and string) each call
`_writable()`; `_init_<type>` x10, `_deinitialize`, `_reserve_*` x3 refuse a view (throw), so a missed path is
loud. Test per path: `test_write_paths` (25), plus two views of one root, held nodes, repeated keys, threads.

## Next

1. Review (correctness lens re-checks F7, F8) once these pass, at msgpack:38e58a0 (pushed) unless named. Probe
   261214-122547-58c0ab passed (Release zone tests + ASan zone_decode); 261214-122453-a303ac failed only on the
   first-write bound (7 with the hold's finalizer array; raised at 38e58a0).
   Pending: build-test 261214-122833-f85c02 (A1); TSan zone_(threads|decode) 261214-122846-0432f7; ASan+UBSan
   ctest 261214-122917-661037; fuzz 261214-122917-d51bfa; C-logs A/B 261214-122917-f47d58 (A2/A4: the hold costs
   nothing on the read path); mutants at 38e58a0 (`--fails-without`): o1 261214-122848-8607fe, o2 -122850-473da4,
   o3 -122852-f7e687, o4 -122853-f98daf, o5 -122855-86259c, typing -122857-b98bf1, depth -122859-69b903, o6
   -122900-703452, o7 -122902-b6ed90, f8-null-walk -122904-10fd9a, pack-recurses -122906-abc390; under TSan o2
   -122908-8cbe66, o4 -122910-e8772a, o7 -122911-bbf0e3; f7-source-dropped under ASan -122913-4d8e49. Reviewer's
   r3 probes (slot zone-decode-review-r3): debug 261214-122919-422a3a, asan 261214-122920-0ab8a5 (view_outlives_zone
   expected to fail by design, R13).
2. Hunt note (F9, non-blocking, pre-existing): a view's first write deep-copies recursively
   (`object_with_zone<msgpack::object>`, msgpack/object.hpp:315); a ~100,000-deep tree from msgpack bytes
   overflows the stack there, as O3's copy and `pack` do; JSON is capped by `json_unpacker(max_depth)`. Noted in
   docs/mechanisms/zone-decode.md; a depth-bounded copy would fix all three.
3. Hunt note (F8's class, pre-existing on owned values): `_update_map` and `_update_array` (msgpack_init.h)
   also dereference index bodies; a child moved out of an owned value's map or array and then an insert or
   erase that shifts entries would hit the null body. Not reached by the review's sequences; not fixed here.

## Callers and migration

Only Xapiand depends on Kronuz/msgpack (CMake grep of every Kronuz repository; Detent and the libraries do not).
No call site breaks: `unserialize` keeps its signatures (the zone is a defaulted last parameter), `MsgPack(Document)`
keeps its meaning (same objects, through the handler), Body is private. Sites that move to the zone path, in
Xapiand's own commits (indexing-restructure phase 4, cluster's files; not edited here):

- src/server/search_views.cc:3090, 3115 (`Request::append`, STREAM_NDJSON): `rapidjson::Document` per line +
  `objects.emplace_back(rdoc)` -> one `json_unpacker` per request, one batch zone, roots kept; `MsgPack(zone, root)`
  where a body is needed. The json_load depth pre-scan becomes `json_unpacker(MAX_JSON_DEPTH)`.
- src/server/search_views.cc:2979 (`decode`, NDJSON), 2986 (JSON), 3004 (form), 3560: `json_load` + `MsgPack(rdoc)`
  -> `json_unpacker` into the value's zone; error text from the same `ParseResult` (code, offset).
- src/database/utils.cc:263 `msgpack_load`: `MsgPack(msgpack::unpack(...).get())` copies the unpacker's zone ->
  `msgpack::unpack(*zone, ..., limits)` + `MsgPack(zone, root)` (no copy).
- src/database/utils.cc:275 `to_json`, src/serialize_exact.cc:135, src/lua/processor.cc:445, YAML (2992, 3563):
  keep a DOM; unchanged (the adaptor gives the same objects).
- `MsgPack::unserialize` callers (data.cc:631, shard.cc:250/299, schemas_lru.cc:250/517, handler.cc:931/3560,
  search_views.cc:1175/1183/1936/2088, processor.cc:780, aggregations.cc:449-450): unchanged; may pass a zone.
- F5 (review): json_load's depth pre-scan refuses with ClientError "nested too deeply" before parsing;
  `json_unpacker(MAX_JSON_DEPTH)` refuses with kParseErrorTermination at the bracket: phase 4 maps Termination to
  the depth error to keep the message.
- Tests with `json_load` + `MsgPack(doc)` helpers (tests/test_serialize_validation_*.cc, test_node.cc,
  test_coverage_*.cc, test_loop_yield.cc, test_endpoint_uuid.cc, test_restore_stream.cc, test_geo_correctness.cc,
  test_text.cc): unchanged.

## Blocked on

Nothing.

## Messages

- Review (correctness, CHANGES, F1-F6) and the lead's round 3 direction: design at msgpack:d26cc5e, code after
  the design check (Doing, Next).

- msg-1 (lead: file set now the repository's real layout): taken; the code is committed at msgpack:be670d6.
- msg-2 (lead: pk.pack(MsgPack) packs nothing): reproduced by reading, fixed at msgpack:32385e1. pack<MsgPack>
  called `o << v`, i.e. pack<MsgPack> again (an infinite recursion with no side effects, which the optimizer
  drops: nothing packed). It now packs the value's `msgpack::object` (`serialize()`'s bytes). Test
  `test_pack_writes_serialize` (test/zone_decode_test.cc): packer::pack, msgpack::pack and a packed
  `std::vector<MsgPack>` equal `serialize()` for an owned value, a zone view and a member of each; mutant
  pack-recurses restores `o << v`. Sweep of every adaptor in msgpack_class.h and xchange/: no other
  self-recursion (`pack<GenericDocument>` and `object_with_zone<GenericDocument>` forward to `GenericValue`, a
  different type; convert/object/object_with_zone<MsgPack> build from `msgpack::object`). Xapiand:c7df11189's
  workaround (`pk.pack(msgpack::object(value))`) can return to `pk.pack(value)` once the pin moves.

- Lead (round 3 evidence, o4 survived): o4's test used a small value that fits a static zone's first chunk, so
  nothing stayed live. Fixed in msgpack:932fcd0: zone_alloc_test frees a second value past a chunk and checks
  every block it took goes and the first stays intact; zone_threads_test unserializes with the default zone on
  eight threads (a shared zone is a TSan race). Class: the default-zone rule (O4) has one entry point
  (`unserialize` without a zone); both tests cover it. o4 rerun plain and under TSan; docs filled (A4).

- Lead (re-check CHANGES, F7, F8, F9): F7 fixed by (a) (R11), F8 by skipping null bodies in the view's walks
  (R12), at msgpack:3696eb9 with tests test_sole_holder_first_write and test_moved_out_children and mutants
  f7-source-dropped and f8-null-walk; docs/mechanisms/zone-decode.md's O6, lifecycle and batch tables updated, and
  a depth line (F9). F9 is a hunt note (Next 2).

## Evidence

| Criterion | Evidence |
|---|---|
| A1 | build-test 261214-072656-b7cf9a passed at msgpack:0b22e88 (17/17); at 932fcd0 (O4 tests) 261214-100030-7da63b pending |
| A2 | strict A/B with write paths at 0b22e88: C-logs 261214-072659-15b654 (12.011 -> 0.042 allocations/doc, 286x; view 1.042, 11.5x), C-wiki 261214-072704-ed2de5 (14.321 -> 0.153, 93.6x; view 1.153, 12.4x); one digest per corpus, one written digest, 0 of 250,000 differ. First write: +24.0 / +18.0 allocations, +5.5 / +4.3 us per document over after+view; after+write 1.3x / 1.5x fewer allocations than before+write, 1.03x faster. Reruns at 932fcd0: 261214-100044-574080, 261214-100045-ac4573 |
| A3 | at 0b22e88: ASan+UBSan ctest 261214-072708-25fc1b passed; json fuzz 600 s 261214-072711-e7d77f passed. Mutants (`--fails-without`, at 0b22e88's mutant commits), each failing: o1 261214-072721-6ddb67 (zone_decode_test.cc:206 !watch.expired()), o2 -072725-4d9d62 (zone_alloc_test.cc:132 after == before + 1), o3 -072728-599594 (zone_decode_test.cc:256), o5 -072734-828c40 (zone_alloc_test.cc:113 small_count == 0), typing -072737-437c83, depth -072740-934eb8 (zone_decode_test.cc:184), o6 -072742-660404 (zone_decode segfaults: the shared tree written in place), o7 -072745-fc30f6 (zone_decode_test.cc:471 bytes(root) == root_bytes), pack-recurses -072748-312aea (zone_decode_test.cc:306). o4 survived 261214-072731-3c86f9 (exit 0): new tests at 932fcd0, mutant 776b71c pending (Next). Reruns at 932fcd0 and TSan jobs: Next |
| A4 | [artifact] docs/perf/zone-decode.md (msgpack:e013b05), from strict jobs 261214-072659-15b654 and 261214-072704-ed2de5: C-logs 2,721.9 -> 375.2 ns/doc (7.25x), C-wiki 4,824.8 -> 2,510.0 (1.92x); write paths and rounds 1-2 cited for the spread |

## Result

Kronuz/msgpack at e013b05 (quest branch, pushed; code at 932fcd0, round 3: views read-only, first write copies, reads never write). Every MsgPack is a tree in a zone it shares (root header in the
zone, `_base` gone); `MsgPack(zone, root)`; `unserialize(..., zone = own)`; `json_unpacker` (SAX into a zone,
reused, depth limit) and the DOM adaptor through one `zone_handler`. Strict A/B against b7fc78c on speed-floor's
corpora: decode 286x / 94x fewer allocations per document, 5.7-6.4x / 2.0-2.2x faster, identical objects (one digest,
0 of 250,000 documents differ from the frozen DOM conversion). `MsgPack(Document)` unchanged in allocations
(12.011) and within its runs' spread in time. Docs: docs/mechanisms/zone-decode.md, docs/perf/zone-decode.md.
Open: Xapiand's migration (callers list above, phase 4); the integer typing finding (msg-792).

## Rulings I made

- R1. (superseded by round 3's design: views read-only, header in the body) Every value is a view: the root's header lives in the zone, `_base` removed. One shape for owned and
  borrowed values; saves an allocation per value (unserialize 4, was 5).
- R2. The view takes `const msgpack::object& root` by value-copy of the 24-byte header into the zone, not a
  reference: the caller keeps roots by value (a batch's vector) and never places them.
- R3. (superseded by round 3: views are read-only, copy on first write) Views are writable; the zone has one writer at a time (as a MsgPack tree always had). Read-only views were
  the alternative; rejected as a new flag and rule where the existing one covers it (O3: copy to edit elsewhere).
- R4. Integers keep the DOM conversion's typing (a JSON 5 is NEGATIVE_INTEGER): identity is the criterion. The
  canonical typing (5 is POSITIVE_INTEGER, as MessagePack input gives) is a user-visible change for Xapiand's
  type detection: not mine; reported to the lead as a finding.
- R5. The DOM adaptor runs through `Accept()` and the same handler (one builder). It costs the handler's stack
  (allocations grow by doubling) where the recursive copy had none; it is off the hot path (YAML, to_json users).
- R6. test/frozen_msgpack.h's `pack<MsgPackOld>` has the same `o << v`; left as is: it is the frozen reference
  copy and nothing packs a MsgPackOld.
- R7. msgpack_zone_decode_corpus joins the operator-new tests' sanitizer guard (one rule for every binary that
  replaces operator new); the zone identity under ASan stays covered by msgpack_zone_decode and the json fuzz.
- R8. Copy on write copies the whole tree, not the reached path: the tree's objects point into each other's
  arrays, so a path copy rewrites every ancestor too; the whole copy is O3's existing deep copy, one zone, paid
  once per value, and documents are small (0.5 KB records).
- R9. O7's fold copies the entry arrays along the path to the root (not the trees under them): a fold only in
  the map's own entries would leave the parent's tree pointing at the unfolded map, so the view's serialize
  would differ from an owned value's. Costs two allocations per container on the path, only for repeated keys.
- R10. F6 (DOM adaptor templated on Encoding with a char handler) left as is: only UTF-8 is used, and a
  non-UTF-8 DOM failing to compile is louder than the old byte copy.
- R11. F7's fix (a) holds the shared zone in the copy's zone (`zone::allocate<shared_ptr<zone>>`, freed by its
  finalizer), not in a root-body member: it lives exactly as long as the value's bodies, costs nothing until a
  first write, and adds no 16 bytes to every node's body on the read path.
- R12. F8: a null entry's position is found by its key's bytes (`_entry_pos`), checked in `_plan_copy` before
  any commit, so `_commit_copy` stays noexcept. The class: every walk of an index's child bodies. The view's
  three (`_plan_copy`, `_commit_copy`, `_own_entries`) skip nulls, each tested in test_moved_out_children (the
  fold, the root's write, the children's refused writes); the owned walks `_update_map`/`_update_array` are
  pre-existing (Next 3).
- R13. The r3 probe view_outlives_zone expects the shared zone freed at the first write; fix (a) keeps it until
  the value drops, so that one check fails by design. The rule's test is test_sole_holder_first_write.
