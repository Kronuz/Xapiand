# msgpack-zone-decode review: correctness

Commit: msgpack:8611958
Verdict: CHANGES
Date: 2026-12-14

APPROVE: lands as is, at this commit's code, with no blocking finding. CHANGES: lands once each
blocking finding's fix and its test pass the suite at the fixed commit; with only nits, an APPROVE.
REJECT: the approach is wrong; the quest is re-planned.

## Evidence I relied on

- msgpack:8611958 differs from msgpack:32385e1 only in docs/perf/zone-decode.md (`git diff --stat 32385e1 8611958`),
  so the round 2 jobs at 32385e1 stand for the code: build-test 261209-071620-f4831e (16/16), ASan+UBSan
  261209-071631-9e268c (12/12), json fuzz 261209-071633-54ac23 (2,815,959 runs, oracle Document::Parse plus
  test/frozen_dom.h, code, offset and type for type), corpus identity in 261209-071708-661ffb and 261209-071709-e5b1b7
  (0 of 250,000 differ), mutants o1-o5, typing and depth (261209-0536xx), and pack-recurses 261209-071629-68bbf1 (exit 8,
  as it must).
- Parse flags: json_unpacker uses `kParseDefaultFlags`, which is the build's RAPIDJSON_PARSE_DEFAULT_FLAGS
  (CMakeLists.txt:44, comments, trailing commas, NaN/Inf). The fuzz oracle's `doc.Parse` reads the same macro, so the
  relaxed grammar is covered. In Xapiand both Reader instantiations see one macro per translation unit, so the two paths
  agree there too.

## What I checked myself

Read: msgpack_class.h, msgpack_ctor.h, msgpack_serialize.h, msgpack_init.h, msgpack_modify.h (put, insert, erase),
xchange/rapidjson.hpp, test/zone_decode_test.cc, fuzz/json_fuzz.cc, test/frozen_dom.h, and Xapiand's call sites at its
pin (src/database/utils.cc json_load and json_depth, every `MsgPack::unserialize` caller).

Probes, in `.scratch/xapiand/review-msgpack-zone-decode/` (probe.cc, CMakeLists.txt, run.sh FLAVOR). The jobs are
261214-023645-7452e0 (debug), 261214-023646-6433bd (asan) and 261214-023648-b54ac2 (tsan). All three were **still
queued** when this review was written: the queue ran behind exclusive and strict holds for about 1.5 h. Their scenarios
are alias_root_erase, alias_two_views_erase, alias_two_views_set, alias_stale_capacity, batch_random_edits (one view per
root in a shared zone, against an owned twin), json_edges (numbers including -0, the int32/uint32/int64/uint64
boundaries and 2^64, NaN/Inf, duplicate keys, \u0000, lone surrogates, invalid UTF-8, BOM, embedded NUL; text path, DOM
adaptor and MsgPack(Document) compared type for type with frozen_dom, also under Xapiand's flags with
kParseFullPrecisionFlag), view_growth, and threads_make_values (TSan). Rerun them with `campaign job rerun` or
`run.sh debug|asan|tsan` from a msgpack checkout.

## Findings

| ID | Blocking | Kind | Finding | Evidence | Fix |
|---|---|---|---|---|---|
| F1 | yes | defect | Two values over one root (zone_decode_test.cc:202-203 makes two) share one tree but keep separate indexes and capacities. Suppose b grows a nested node, then a replaces that node with a smaller one. b's `_capacity` is stale, so b's next insert skips the reallocation and writes past the node's zone allocation, into whatever the zone holds next (another document of the batch). Before this quest two root bodies could never share a tree: `unserialize` and `MsgPack(object)` always copied. | msgpack_init.h:385 (`_capacity <= rsize` only), msgpack_modify.h:345-346 (`_reserve_map` then writes `ptr[size]`), msgpack_modify.h:366-372 (`_assignment`/overwrite update only the writer's body). Probe alias_stale_capacity in 261214-023645-7452e0 / -6433bd (queued, not yet run) | Make it unreachable or safe. Options: (a) rule O6 "one value per root" with a test, plus a way to make a second one fail (e.g. the batch hands out each root once); (b) views over one root share one root Body, so one index exists; (c) a value writing to a node it does not own copies it first. A fails-without test: alias_stale_capacity's sequence, checking that the other document is unchanged. |
| F2 | yes | defect | The batch's kept roots are not a stable snapshot. An edit through a value rewrites the shared tree under the root partly: an erase memmoves the shared kv array while only the value's own header shrinks, so the kept root (and any later `MsgPack(zone, root)`) reads a mix such as `{"b":2,"c":3,"c":3}`. This is the same class as F1. The design keeps roots by value (R2, "the roots kept"). | msgpack_modify.h:169 and :218 (in-place memmove), msgpack_class.h:591 (only the root header is copied). Probes alias_root_erase, alias_two_views_erase, alias_two_views_set (queued) | Document that a root is spent once a value over it is written (and test that), or adopt (b)/(c) from F1. Test: erase through a value, then the kept root must read as decoded or as the value, never a mix. |
| F3 | yes | gap | Making a value writes the zone: `Body(zone, root)` allocates the 24-byte header with `_zone->allocate_align` (msgpack_class.h:591). The threading rule (mechanisms note, "Ownership rules": a batch hands documents to threads that "only read them there") does not count this as a write, and the lifecycle table lists "make a value over a root" as only +1 reference. Workers that each make `MsgPack(zone, roots[i])` race on the zone allocator. That is the natural shape of indexing-restructure phase 2. | msgpack_class.h:591; docs/mechanisms/zone-decode.md lifecycle table; probe threads_make_values under TSan in 261214-023648-b54ac2 (queued, not yet run) | Either keep the root header in the Body (a member object, no zone write, which also removes F4's growth), or state in the rule and table that making a value is a zone write that needs the zone's single writer. With the first, the TSan probe is the fails-without test. |
| F4 | no | gap | Each `MsgPack(zone, root)` adds 24 bytes to the zone that stay until the zone goes, so a long-lived zone with values made repeatedly grows without bound. Edits behave as on an owned zone (msgpack_modify.h unchanged): scalar overwrites are free, string and container growth leave the old storage. In a shared zone that storage is retained for the whole batch, and one long-lived value pins every document's memory. | msgpack_class.h:591; probe view_growth (queued) | Say so in the mechanisms note (a batch zone is short-lived; copy, per O3, what outlives it). F3's option (a) removes the per-value growth. |
| F5 | no | nit | Xapiand migration note: json_load's depth pre-scan (Xapiand src/database/utils.cc:159-191) counts brackets lexically, including those inside comments, and refuses before parsing with ClientError "nested too deeply". `json_unpacker(MAX_JSON_DEPTH)` refuses with kParseErrorTermination at the bracket, after any earlier syntax error. The threshold is the same (201 refused). Phase 4 must map Termination to the depth error to keep the message. | utils.cc:190; xchange/rapidjson.hpp StartObject/StartArray | Note it in the journal's callers list. |
| F6 | no | nit | `object_with_zone<GenericValue<Encoding, Allocator>>` is templated on Encoding, but zone_handler has `Ch = char`, so a non-UTF-8 DOM no longer compiles where it once (wrongly) copied bytes. Only UTF-8 is used. | xchange/rapidjson.hpp zone_handler | Constrain the specialization to UTF8, or leave it. |

Answered without a finding:

1. `pack<MsgPack>` now packs `*v._const_body->_obj` (msgpack_class.h:686), which is the call `serialize()` makes (`msgpack::pack(&buf, *_const_body->_obj)`, msgpack_serialize.h:56). It writes the same bytes for every type by construction.
2. The JSON handler: typing by value matches frozen_dom's flag-based typing, because rapidjson sets the flags by value range. Duplicate keys are kept as the DOM keeps them. Strings are copied by length (NUL kept). Invalid UTF-8 is accepted alike (no validation flag). The DOM adaptor runs with no depth limit, as before. The fuzz oracle covers all of this; json_edges adds the explicit boundary list (queued).
3. API: only private members changed (`Body::_base`, `Body::unpack_tag`, Body constructors; Body is private, msgpack_class.h:44). `unserialize` keeps every call shape through defaulted zones. No Xapiand source names the removed members (grep of src/ and tests/). The only pre-existing workaround is `pk.pack(msgpack::object(...))`, which still compiles.
4. Lifetime across copy, move, assignment and drop: copy and assignment deep-copy into the destination's zone (msgpack_ctor.h:172, :259; object_with_zone<MsgPack>). Moves carry the body and its zone reference. Every body holds the zone, so no value outlives it (O1 is tested and has a mutant). The hazards are F1-F3, not a use-after-free.

## Not run

- All three probe jobs (261214-023645-7452e0, 261214-023646-6433bd, 261214-023648-b54ac2) were queued at handback. F1-F3 rest on the code at the cited lines. Their probes must run, and each one that fails stays blocking until its fix's test passes. If alias_stale_capacity passes, F1 must be re-examined before it is dropped.
- No Xapiand build against msgpack:8611958. The API answer rests on the grep and on the change being private plus defaulted parameters.
- No platform other than this macOS host. Sanitizer and Linux results are CI's.

## Re-check

Commit: msgpack:932fcd0
Verdict: CHANGES
Date: 2026-12-14

Scope: msgpack:8611958..msgpack:e013b05 (code head msgpack:932fcd0; msgpack:e013b05 adds docs/perf only). Round 3
implements views (O2, O6, O7 in docs/mechanisms/zone-decode.md).

Evidence I relied on: my round-2 probes pass at the head (debug 261214-100045-70444a, asan 261214-100045-81220e,
tsan 261214-100045-3252e3) and fail at 8611958; build-test 261214-100248-66fb12; the ASan+UBSan and fuzz jobs
(261214-100044-5d5188, 261214-100044-a019be); TSan zone tests 261214-121154-835a53 (261214-120535-e26a74 failed on a
slot move without running and is superseded); the mutants o1-o7, typing, depth and pack-recurses; the A/B jobs.

Probes this round: `.scratch/xapiand/review-msgpack-zone-decode/r3/` (probe3.cc, CMakeLists.txt, `run.sh debug|asan`),
jobs 261214-121848-6493ed (debug) and 261214-121850-414467 (asan, ASan+UBSan). Each scenario is its own process.

Answers:

1. F1-F3 are closed in code (rows below). Every write path calls `_writable()` before it touches the tree, and the
   helpers it reaches refuse a view, so a missed path fails loudly instead of writing the shared tree.
2. Paths the earlier probes did not reach. These pass, with values compared against an owned twin, the root's bytes
   and another view (debug and asan):
   - copy and assignment of a folded view, and of a node of it (copy_of_folded_view);
   - moving a view with a node held across the move (move_view_then_write);
   - a nested node's first write after a fold, at depth 3 and under an array parent, which is the array branch of
     `_own_entries` that the tests do not write after (fold_deep_then_sibling_write, fold_in_array_then_write);
   - renaming a key of a folded map (fold_then_rename_key);
   - a view that outlives the caller's zone handle: the zone stays, and the first write releases it
     (view_outlives_zone);
   - JSON at depth 200, the deepest node writing first (depth_json_limit).

   Two of these paths fail: F7 (the view holds its zone's last reference) and F8 (a child moved out of its parent).
   Depth over msgpack bytes is F9.
3. The tests check values, not only crashes. zone_decode_test compares `to_string()` and `serialize()` against an
   owned twin on 25 write paths, and checks the root's, another view's and the next document's bytes. O7 also
   compares `hash()`, and zone_threads_test compares each thread's reads with the owned value. The o6 mutant's
   segfault (261214-072742-660404) is adequate. It is F1's own overflow, reached by test_two_views_one_root, which
   runs first. Where the overflow does not fault, the same test's `bytes(root) == root_bytes` CHECK fails by value,
   and so do test_write_paths' 25 root checks, because the mutant writes the root's entries in place.

| ID | Blocking | Kind | Finding |
|---|---|---|---|
| F1 | no | defect | Closed. A view's first write copies its own tree (`_writable`, msgpack_init.h:586-608) before every write path: msgpack_modify.h:132, 157, 198, 248, 289, 319, 345, 403, 460, 486 and 726; msgpack_ctor.h:103 and 125; msgpack_arithmetic.h:77-261; msgpack_convert.h:99. `_deinitialize`, `_init_*` and `_reserve_*` throw on a view (msgpack_init.h:193-455), so two values never share a writable tree or a stale `_capacity`. alias_stale_capacity passes at the head and fails at 8611958. test_two_views_one_root is the fails-without test (o6). |
| F2 | no | defect | Closed. Writes land in the value's own zone (F1), and a fold during a read uses entries of the value's own (msgpack_init.h:62-70, `_own_entries` :482). Kept roots read as decoded: alias_root_erase, alias_two_views_erase and alias_two_views_set pass at the head, and test_write_paths checks the root's bytes on every path. |
| F3 | no | gap | Closed. The root header is a member of the body (msgpack_class.h:585, `_obj(&_root)` :614). Making a view writes nothing to the zone: threads_make_values passes under TSan (261214-100045-3252e3), zone_threads_test covers it, and the o2 mutant is killed. |
| F4 | no | gap | Closed. No per-value header goes into the zone (F3), and edits go to the value's own zone, so a batch zone no longer keeps a view's edit garbage. |
| F5 | no | nit | Unchanged: Xapiand phase 4 maps kParseErrorTermination to the "nested too deeply" error. |
| F6 | no | nit | Unchanged: `object_with_zone<GenericValue<Encoding,...>>` with a UTF-8-only handler. |
| F7 | yes | defect | Use-after-free at a view's first write when the view holds the last reference to its zone. The note's "held by views only" state is exactly this. `_writable` repoints every body's `_zone` to the copy, and its `source` handle (msgpack_init.h:601) dies at return, which frees the shared zone. The write then reads its argument from freed memory. `view["copy"] = view["orig"].str_view()` fails in `_assignment` (msgpack_ctor.h:126, after `_writable` at :125). `view.put(view.at("name").str_view(), 7)` fails in `_put`'s `map.find(key)` (msgpack_modify.h:351, after :345). A `str_view()` read before the write and used after it dangles too. All three are ASan heap-use-after-free in 261214-121850-414467 (sole_holder_assign_strview, sole_holder_put_key, sole_holder_read_then_write). They pass silently in debug, and on an owned value nothing read is freed by a write. Fix options: (a) the root body keeps the source zone until the value dies, which restores owned-value pointer stability; the lifecycle table's "-1 shared zone reference" becomes "kept until the value drops". (b) Keep the source alive only for the writing call, and document that a first write invalidates every pointer read from a view. (b) fixes the first two scenarios, not the third. I recommend (a). Test: the three scenarios in zone_decode_test, run under its ASan job. |
| F8 | yes | defect | The documented refusal for a child moved out of its parent's index ("its write is refused (`msgpack::const_error`)", mechanisms note, after the lifecycle table) is a null dereference. `MsgPack c = std::move(view["m"])` leaves a null body in the parent's index. `_plan_copy` dereferences it (msgpack_init.h:547; `_commit_copy` :575 likewise), so `c["x"] = 2` crashes (moved_child_write: exit 139 in debug, UBSan null reference in asan). A write through the root after the move crashes too (moved_child_root_write_view), while the same sequence on an owned value succeeds (moved_child_root_write_owned). The orphaned case, with the root dropped, is refused as documented (moved_child_root_dropped passes). Fix: skip null bodies in `_plan_copy` and `_commit_copy`, so that the moved-out child reaches the refusal at msgpack_init.h:605 and the root's write matches the owned twin. Another option is to state that moving a node out of its parent is unsupported for both kinds; that narrows behavior and is the owner's call. Test: moved_child_write expects `const_error`, and moved_child_root_write_view matches the owned twin. |
| F9 | no | gap | Depth: a view's first write deep-copies with recursion per level (`object_with_zone<msgpack::object>`, msgpack/object.hpp:315). msgpack bytes have no depth limit, so a 100,000-deep array overflows the stack at the view's first write, while the owned value's write succeeds (depth_msgpack_bytes, ASan stack-overflow in 261214-121850-414467; 10,000 deep passes). This is not new: `pack<msgpack::object>` and the O3 copy recurse the same way, and before this quest `unserialize` copied at decode. JSON is capped by `json_unpacker(max_depth)`, and depth_json_limit passes at 200. Worth a line in the note. |

Not run: TSan on the new probes (none is concurrent); Linux and other platforms (CI); a Xapiand build against
msgpack:932fcd0. I did not check whether the o6 mutant job (at msgpack:bb16647) still counts at the head; that is the
tool's call.
