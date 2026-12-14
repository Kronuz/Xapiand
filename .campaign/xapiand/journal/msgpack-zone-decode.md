# msgpack-zone-decode: journal

State: blocked on lead: design check of the lifecycle table (docs/mechanisms/zone-decode.md at msgpack:d26cc5e)
Quest: .campaign/xapiand/quests/msgpack-zone-decode.md (the lead's; never edit it)

Keep this current and commit it with the work, so a fresh contributor can continue. `campaign
status` reads State and the first step under Next. State is one of: working, waiting on jobs <ids>,
ready for review, fixing <findings>, blocked on <who>: <what>.

## Doing

Round 3: correctness review CHANGES (F1-F3 blocking, one cause: values over a shared zone were mutable and
aliased). Design written first, at msgpack:d26cc5e (docs/mechanisms/zone-decode.md: The model, Ownership rules
O1-O7, Lifecycle of a value, of a batch zone, first-write cost). Reviewer's probes 261214-023645-7452e0 (debug),
-023646-6433bd (ASan), -023648-b54ac2 (TSan) were still queued when the design was written.

Design: a value over a caller's zone is a view, read-only; the first write through any node copies the whole
tree into a zone of the value's own (O3's deep copy), repoints every body reachable through the indexes, and the
value is owned from then on (O6). A map index meeting a repeated key folds it in the tree, so on a view that is a
write and copies first (O7; found while designing: `_init_map` rewrites the tree on a read). The root header is a
body member (`Body::_root`), owned or view, so making a value writes nothing into the zone (O2). Each body
carries its kind (children inherit it); a body the copy does not reach (moved out of its index) has its write
refused. `unserialize(bytes)` is owned; `unserialize(bytes, zone)` and `MsgPack(zone, root)` are views.

Class (F1-F3 share it): every transition that writes the tree or the zone through a view. Members: `_assignment`
(incl. key rename), put/insert/push_back/erase/clear/update (msgpack_modify.h, each behind its `_const` check),
`_reserve_*` (msgpack_init.h:369/390/415), `_init_map`'s repeated-key fold (msgpack_init.h:60-70), making a value
(header). One test per transition planned.

## Next

1. On the lead's design pass: implement in msgpack_class.h (Body::_root, kind, detach/repoint), msgpack_ctor.h,
   msgpack_init.h, msgpack_modify.h, msgpack_serialize.h (unserialize overloads); tests: zone_decode_test
   (two views over one root with the review's alias_stale_capacity sequence; erase and set while a root is kept;
   repeated key; a held child node writes the copy; one test per transition of the class), zone_alloc_test (a view:
   1 allocation, zone's next byte unchanged; first-write cost), new zone_threads_test (TSan, N threads each a view
   over its own root); mutants o2-header-in-zone, o6-write-in-place, o7-fold-in-place in test/zone_mutants.py.
2. Rerun: build-test, ASan+UBSan, fuzz, the 7 old mutants whose code moves, A2's strict A/B; reviewer's probes.
3. F5 into the callers list; F6 (constrain object_with_zone<GenericValue> to UTF8) in the same round.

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
