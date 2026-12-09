# msgpack-zone-decode: journal

State: blocked on lead: file set (msg-789)
Quest: .campaign/xapiand/quests/msgpack-zone-decode.md (the lead's; never edit it)

Keep this current and commit it with the work, so a fresh contributor can continue. `campaign
status` reads State and the first step under Next. State is one of: working, waiting on jobs <ids>,
ready for review, fixing <findings>, blocked on <who>: <what>.

## Doing

Round 1 drafted in the code worktree (Kronuz/msgpack, quest/xapiand/msgpack-zone-decode). Committed: the
mechanism note and the tests (in the file set). Uncommitted, waiting on the file set (msg-789): msgpack_class.h,
msgpack_ctor.h, msgpack_init.h, msgpack_hash.h, msgpack_serialize.h, xchange/rapidjson.hpp, CMakeLists.txt, and
the test/alloc_test.cc expectation that goes with them (unserialize now 3 allocations under the frozen copy, was 2).

Design (docs/mechanisms/zone-decode.md): every MsgPack is (shared zone, object in it); a root's header lives in
the zone, so `Body::_base` (a make_shared object per root) is gone. One way to make a value from decoded objects:
`MsgPack(std::shared_ptr<msgpack::zone>, const msgpack::object& root)`. `unserialize(..., zone = make_shared<zone>())`
is that constructor over `msgpack::unpack(*zone, ...)`: the owned value is the default zone. JSON:
`msgpack_wrapper::zone_handler` (SAX -> zone) used by `json_unpacker` (text, reused Reader + stack, max_depth) and
by the DOM adaptor `object_with_zone<GenericValue>` (now `Accept()` into the same handler): one builder.

## Next

1. When the file set covers the root files: commit the code, build, run ctest + the new tests, fix.
2. Mutant branches, one per ownership rule O1-O5 (docs/mechanisms/zone-decode.md table), `--fails-without`.
3. Corpus job (A2, A4 numbers): test/zone_decode_corpus.cc at head and built against base b7fc78c
   (CMake option MSGPACK_BEFORE_DIR, --ref BASE=msgpack@b7fc78c) on speed-floor's C-logs (200,000) and C-wiki
   (50,000), `strict`; then docs/perf/zone-decode.md.
4. Fuzz target fuzz/json_fuzz.cc (unpacker vs frozen DOM conversion, depth, reuse), ASan+UBSan, Homebrew LLVM.
5. ASan+UBSan ctest build (A3).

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
- Tests with `json_load` + `MsgPack(doc)` helpers (tests/test_serialize_validation_*.cc, test_node.cc,
  test_coverage_*.cc, test_loop_yield.cc, test_endpoint_uuid.cc, test_restore_stream.cc, test_geo_correctness.cc,
  test_text.cc): unchanged.

## Blocked on

The lead: the quest's file set is include/**, src/**, test/**, docs/**, bench/**, but Kronuz/msgpack keeps its code
at the root (msgpack_*.h, xchange/, CMakeLists.txt, fuzz/, benchmarks/). msg-789 asks for
`msgpack_*.h,xchange/**,CMakeLists.txt,fuzz/**,benchmarks/**,README.md,CHANGELOG.md,test/**,docs/**`.

## Evidence

| Criterion | Evidence |
|---|---|
| A1 | <no evidence yet> |
| A2 | <no evidence yet> |
| A3 | <no evidence yet> |
| A4 | <no evidence yet> |

## Result

<pending>

## Rulings I made

- R1. Every value is a view: the root's header lives in the zone, `_base` removed. One shape for owned and
  borrowed values; saves an allocation per value (unserialize 4, was 5).
- R2. The view takes `const msgpack::object& root` by value-copy of the 24-byte header into the zone, not a
  reference: the caller keeps roots by value (a batch's vector) and never places them.
- R3. Views are writable; the zone has one writer at a time (as a MsgPack tree always had). Read-only views were
  the alternative; rejected as a new flag and rule where the existing one covers it (O3: copy to edit elsewhere).
- R4. Integers keep the DOM conversion's typing (a JSON 5 is NEGATIVE_INTEGER): identity is the criterion. The
  canonical typing (5 is POSITIVE_INTEGER, as MessagePack input gives) is a user-visible change for Xapiand's
  type detection: not mine; reported to the lead as a finding.
- R5. The DOM adaptor runs through `Accept()` and the same handler (one builder). It costs the handler's stack
  (allocations grow by doubling) where the recursive copy had none; it is off the hot path (YAML, to_json users).
