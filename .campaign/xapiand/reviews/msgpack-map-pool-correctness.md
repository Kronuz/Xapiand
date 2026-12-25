# msgpack-map-pool review: correctness

Commit: msgpack:c3a7b36
Verdict: APPROVE
Date: 2026-12-24

APPROVE: lands as is, at this commit's code, with no blocking finding. CHANGES: lands once each
blocking finding's fix and its test pass the suite at the fixed commit; with only nits, an APPROVE.
REJECT: the approach is wrong; the quest is re-planned. APPROVE pending J1 J2: an APPROVE once the
named jobs pass (a fails-without job by failing); the tool settles it, CHANGES naming a job that does
not pass, and reads it pending until then. A job still running is never a gap, nor a CHANGES. A
re-check after an APPROVE covers the diff since that APPROVE's commit; a new class outside the diff is
a new quest or a hunt row, not a CHANGES.

## Evidence I relied on

All at msgpack:c3a7b36 unless named, all terminal and passed (fails-without ones by failing):

- A1: 261224-205304-50ed30 (msgpack_alloc), suite 261224-205319-52b847; fails-without 261224-202724-bb258b
  (main's four headers), 261224-202728-2fb49c (scalar-zone), 261224-205307-a02b97 (undefined-by-address).
- A2: 261224-205309-233030 (suite under ASan+UBSan); fails-without 261224-202734-cadaa5 (release ignores `_live`).
- A3: 50ed30 (`balanced` cases, 1,000 refills); fails-without 261224-202738-2755cb (hold never released),
  261224-202742-16054f (buckets shrink).
- A4: 261224-205311-310d3e (suite under TSan); fails-without 261224-202748-b01c38 (pool without lock).
- A5: 261224-205317-d40194: its log reads `per_doc 133.49` (C-logs, 200,000 docs) and `per_doc 303.43`
  (C-wiki, 50,000 docs), under the 136.41 / 305.46 bar; 261224-205314-21cd2a (fuzz, benchmarks).
- GitHub CI on quest/xapiand/msgpack-map-pool at c3a7b36: success (all five platforms of cpp-libraries'
  cmake.yml: Linux gcc/clang x86_64, Linux arm64 gcc, macOS arm64 and x86_64, with libstdc++ assertions and
  libc++ extensive hardening).

Each mutant branch reverts what it says, one edit each (`git diff` of mutant/msgpack-map-pool/*~1..*):
scalar-zone `_zone()` to `make_shared<zone>()`; release-ignores-live `dead = true`; hold-never-released drops
`pool->release()`; buckets-shrink `if (buckets != 0)`; pool-no-lock empties `lock()`; undefined-by-address
compares `ext.ptr == ::undefined`. The count tests assert exact values (`first == 1`, `grown == 1 +
chained_chunks(k)`, `news(...) == 0` / `== 2`, a scalar `count == 1`), and the lifetime tests check by value
(`check_value`, `serialize()` against wire packed by msgpack-c alone).

## What I checked myself

Read: the full diff 38e58a0..c3a7b36 (msgpack_class.h Pool / PoolAllocator / PoolIndex / Body, msgpack_init.h,
msgpack_ctor.h, msgpack_modify.h), the tests, docs/mechanisms/map-pool.md, ARCHITECTURE.md.

1. Ownership (Q1). Every pooled allocation is one `_live` count (`Pool::allocate` msgpack_class.h:656-689,
   `deallocate` :693-711); the table's hold is `_held`, given back in `~PoolIndex` (:759-768) only after the moved
   table has destroyed every entry, node and bucket array. A moved-out key or value keeps its control block
   (`allocate_shared` with the pool's allocator, msgpack_init.h:69-79), so the pool's count; its `_zone` keeps the
   zone; its `_parent` is weak. Clear, scalar reassignment (`_deinitialize`, `_clear`), the repeated-key fold
   (msgpack_init.h:104) and `_update_array` (:193) only `map.clear()`: nodes go to the free lists, the pool and its
   bucket array stay. The pool's table is installed once, only while the map has no pool and is empty
   (msgpack_init.h:47-57, an `assert`); nothing swaps, copy-assigns or moves a table between bodies (grep:
   the only `extract`/`insert` pair is `_commit_copy`, msgpack_init.h:628-639, within one map, so one
   allocator). Copies are deep into a new zone and index lazily into a new pool. Self-assignment, a map into its
   own child, a child into its map and a map moved into another map's value all go through `_assignment`, which
   builds the object (`make_object`) before `_deinitialize` frees anything and never reads `v` after: the
   probe below runs each against main.
2. D2.3 (Q2). Every storage write goes through `Body::zone()` or `make_object()`: grep of `allocate`,
   `via.*.ptr =` and `_zone` in the headers leaves only the three `_reserve_*` (msgpack_init.h:445, 469, 497), the
   key copy (msgpack_modify.h:357), the object builders (ctor.h:126, modify.h:360, 377, 421, 435, 504, 517) and the
   node constructors, which take a parent's zone that exists because the parent has entries. `update`,
   `push_back`, `operator[]`, `_append` and `insert` reach storage only through those. Undefined by its bytes
   (msgpack_class.h:882-895): an ext of type 0 with the one data byte 0 is exactly the marker's bytes, and
   `get_type()` already reads any type-0 ext as UNDEFINED, so re-pointing such a value at the static marker
   changes no value; no path writes ext data in place.
3. Grow-only (Q3). The only rehash is guarded by `buckets > bucket_count()` (msgpack_init.h:63); clear and erase
   keep the array (libc++ and libstdc++ both); iteration is by offset into the kv array (`Iterator::_off`), so
   order is independent of buckets.
4. Concurrency (Q4). `_live`, `_held`, the bump pointer and free lists are touched only under the
   `atomic_flag` lock (acquire/release); `destroy()` runs after unlock once `_live == 0 && !_held`, when no
   other holder can exist (allocations come only from the map, which holds it). Sibling parts index into their
   own pools, so no new shared object between them.

Probe jobs 261224-222745-f8c55c (all three probes) and 261224-223306-ca432d (the refill probe again, fixed),
scripts in msgpack's worktree
`/Users/kronuz/code/Kronuz/msgpack-wt/xapiand/msgpack-map-pool/.scratch/xapiand/review-msgpack-map-pool/`
(`run.sh build`, `run.sh run`; head at c3a7b36, main at 38e58a0 through `--ref MAIN`):

- `ops_probe.cc`: 300 seeds x 120 random operations (put of scalars, strings, maps, arrays and undefined;
  erase; nested put and erase; push_back; `operator[]`; clear; scalar then map; deep copy; `update`; key rename
  through an iterator; a map into its own child; a child into its map; self-assignment; a view written after a
  search; re-decode; a map moved into another's value; grow-then-erase), printing type, size, serialized bytes'
  hash and iteration order after each; then every value moved out, the map dropped, each part compared with its
  bytes before the move, changed, and released in random order. Run at the head under ASan+UBSan and in Release,
  and at main; the three outputs must be identical.
- `refill_probe.cc` (Release, counted `operator new`): one long-lived map shrunk by erase to one key and refilled
  to 64 / 128 alternately, cleared and refilled 100 / 7, and given a scalar then a 40-key map, 1,000 cycles each
  after warm-up: no `operator new` in the cycles, none live after the map, values and order checked each cycle.
- `pool_stress.cc` (TSan): a 256-key map whose every other value is moved out to four threads that read and
  release them while the map's thread reassigns and re-searches the map eight times, so the pool allocates while
  the parts free into it (A4's test overlaps only the map's drop with the releases); values checked throughout.

Results (f8c55c's log): the ops differential's three outputs are identical (42,958 lines each: head under
ASan+UBSan, head Release, main), so values, sizes, iteration order and errors match main on every path above,
with no sanitizer report; `pool stress OK` under TSan, no report; refill: erase-then-refill and clear-then-refill
0 `operator new` in 1,000 cycles and 0 live after the map. Its "scalar then map" case failed (`1001 operator
news ... [248 bytes x1000]`), root-caused to the probe: the case built a `MsgPack::MAP()` temporary each cycle,
a body of its own (one `make_shared<Body>`, freed at once), plus one node of the probe's own size histogram. The
case now assigns one empty map made before the cycles; ca432d: all three cases 0 `operator new` in 1,000
cycles and 0 live after the map, `refill probe OK`.

## Findings

| ID | Blocking | Kind | Introduced | Finding | Evidence | Fix | Class | Regression |
|---|---|---|---|---|---|---|---|---|
| N1 | no | nit | this branch | Free-list reuse inside a live pool hides a consumer's dangling `MsgPack&` (into an erased or cleared entry) from ASan: the node is reused, not freed, so ASan sees no use-after-free where main's heap nodes were reported. | msgpack_class.h:693-705 | Optional: poison free-list entries and unused chunk tails under `__has_feature(address_sanitizer)` (`ASAN_POISON_MEMORY_REGION`), unpoison on allocate. | sanitizer coverage | "" |
| N2 | no | nit | this branch | `deallocate` keeps six size slots; a seventh distinct single-object size would never be reused, so churn of it grows the pool without bound. Two sizes reach the pool today (the body's control block and the hash node). | msgpack_class.h:589, 698-705 | Optional: a `static_assert` or a debug `assert` that a free found its slot. | bounded pool memory | "" |
| N3 | no | nit | this branch | The spin lock spins without a pause or yield; harmless uncontended, wasteful if a part is released while its map's thread is allocating. | msgpack_class.h:605-607 | Optional: a pause instruction in the loop. | | "" |
| N4 | no | defect | main | `_update_map` and `_erase` dereference an entry's bodies without the null check `_plan_copy`, `_commit_copy` and `_own_entries` make: after a value (or key) is moved out of a map, a put that grows the map's entries (`_reserve_map` then `_update_map(0)`) or an erase of that key dereferences null. Hunt candidate, not this quest. | msgpack_init.h:141-143, msgpack_modify.h:166-167 (main's code, unchanged here) | Hunt row: skip null bodies, with a test moving a value out and then growing and erasing. | moved-out parts in a live map | "" |

## Not run

Xapiand's own suites at the new pin (the pin moves at landing; suite it on a branch first). Allocation-failure
injection inside `Pool::allocate` during `_init_map` (the catch path erases what it indexed; read, not run).
MSVC (not in CI). Detent's use of msgpack (the lead tells its lead before landing).
