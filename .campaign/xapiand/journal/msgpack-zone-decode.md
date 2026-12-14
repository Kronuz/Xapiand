# msgpack-zone-decode: journal

State: waiting on jobs 261214-072656-b7cf9a 261214-072659-15b654 261214-072704-ed2de5 261214-072708-25fc1b 261214-072711-e7d77f (and the mutants and review probes under Next)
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

1. Round 3 evidence at msgpack:0b22e88 (code 1a7ce33 plus the corpus harness's write paths). Probes passed at
   1a7ce33: Release build + ctest 261214-025234-a7ca41, TSan zone_threads + zone_decode 261214-025234-caca15.
   Harness probe 261214-072245-bcf269 (build + builtin + C-logs 1 round). Mutants regenerated at 0b22e88
   (`test/zone_mutants.py`): o1 8f620f5, o2 8fff701, o3 8a6be0f, o4 063e893, o5 d3d4430, typing bc1a1db, depth
   b08f9ca, o6 bb16647, o7 01969fc, pack-recurses 6834ff3.
   Pending at 0b22e88 (pushed): build-test 261214-072656-b7cf9a (A1); strict A/B with write paths C-logs
   261214-072659-15b654, C-wiki 261214-072704-ed2de5 (A2, A4); ASan+UBSan ctest 261214-072708-25fc1b; json fuzz
   600 s 261214-072711-e7d77f (A3); the A/B, sanitizer and fuzz jobs carry `--inputs` over code paths, so a
   docs-only commit keeps them.
   Mutants, `--fails-without`, ctest zone_(decode|alloc): o1 261214-072721-6ddb67, o2 -072725-4d9d62, o3
   -072728-599594, o4 -072731-3c86f9, o5 -072734-828c40, typing -072737-437c83, depth -072740-934eb8, o6
   -072742-660404, o7 -072745-fc30f6, pack-recurses -072748-312aea; under TSan zone_(threads|decode): o2
   261214-072751-267760, o7 -072754-2ee4cf.
   Reviewer's probes (run.sh): at the head debug 261214-072800-415350, asan -072802-104d2b, tsan -072804-336167
   (must pass); at the reviewed msgpack:8611958 debug 261214-072805-a97677, asan -072807-ef1fb7, tsan
   -072809-e588a8 (must fail: F1-F3 on record).
   As of 08:05: the C-logs A/B built (the write-path harness compiles against both checkouts) and waits for its
   strict slot; everything else queued behind the shared queue.
2. When they finish: read the A/B logs (`campaign job log`): after/after+view allocations near 286x / 94x of
   before, the write rows' "written digests: one" and "a view's first write: +N allocations/doc, +T ns/doc";
   zone_alloc's printed first-write count is in build-test's log. Fill docs/perf/zone-decode.md (Results table
   with the write rows, first-write cost, jobs at 0b22e88), commit, push; Evidence table with every id above;
   each mutant's failing CHECK from its log; State ready for review (correctness lens re-checks F1-F3).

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

## Evidence

| Criterion | Evidence |
|---|---|
| A1 | round 2 at msgpack:32385e1: build-test 261209-071620-f4831e passed, 16/16 (incl. the pack test); mutant pack-recurses 261209-071629-68bbf1 failed as it must, in test_pack_writes_serialize (zone_decode_test.cc:304: the self-recursion is UB, and clang drops the loop's serialize too). Round 1 at 499b960: 261209-053650-c0582e passed, 16/16 |
| A2 | at 32385e1, strict: 261209-071708-661ffb (C-logs, 12.011 -> 0.042 allocations/doc, 286x), 261209-071709-e5b1b7 (C-wiki, 14.321 -> 0.153, 94x); one digest, 0 of 250,000 differ. Round 1 at 499b960 gave the same counts (261209-053713-146c3f, 261209-053714-fc5c81). Per-node test: msgpack_zone_alloc in build-test 261209-071620-f4831e; mutant o5 261209-053701-c2de06 (failed as it must) |
| A3 | at 32385e1: ASan+UBSan ctest 261209-071631-9e268c passed, 12/12 (the corpus A/B now off under ASan, R7); json fuzz 600 s 261209-071633-54ac23 passed (2,815,959 runs, 0 crashes). Round 1 at 499b960: ASan+UBSan 261209-053727-669fa4 passed 13/13; fuzz 261209-053728-519307 passed (2,603,981 runs, 0 crashes). Mutants, each failed on its own CHECK: o1 261209-053655-fadb08, o2 261209-053656-aa6d6d, o3 261209-053658-f3c00d, o4 261209-053659-1a3417, o5 261209-053701-c2de06, typing 261209-053702-01f4e9, depth 261209-053703-79321b |
| A4 | [artifact] docs/perf/zone-decode.md (msgpack:8611958), from strict jobs 261209-071708-661ffb and 261209-071709-e5b1b7: C-logs 2,359.9 -> 369.7 ns/doc (6.38x), C-wiki 5,126.2 -> 2,511.0 (2.04x); round 1's 5.72x and 2.18x cited for the spread |

## Result

Kronuz/msgpack at 8611958 (quest branch, pushed; code at 32385e1). Every MsgPack is a tree in a zone it shares (root header in the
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
