# msgpack-map-pool: journal

State: waiting on jobs 261224-205304-50ed30 261224-205307-a02b97 261224-205309-233030 261224-205311-310d3e 261224-205314-21cd2a 261224-205317-d40194 261224-205319-52b847
Quest: .campaign/xapiand/quests/msgpack-map-pool.md (the lead's; never edit it)

Code: Kronuz/msgpack, worktree /Users/kronuz/code/Kronuz/msgpack-wt/xapiand/msgpack-map-pool, branch
quest/xapiand/msgpack-map-pool (pushed), head msgpack:c3a7b36. Scratch (mutant maker `mutants.py`, local
logs) in its .scratch/xapiand/msgpack-map-pool/.

## Doing

- T1 round 1 done at msgpack:ca31314 (4 commits on main 38e58a0):
  6f010cc the pool (candidate 4da816d's msgpack_class.h/msgpack_init.h, one commit, no test/bakeoff/);
  b3f9698 D2.3, a scalar-born root has no zone; 054979a tests (alloc_test from 4da816d plus scalar and
  live-count cases; new test/map_pool_test.cc); ca31314 docs (docs/mechanisms/map-pool.md,
  ARCHITECTURE.md, CHANGELOG.md).
- Local (quiet light): Release suite green except the expected alloc change (fixed), map_pool_test green
  under ASan+UBSan and TSan; mutants pool-no-lock (TSan data race) and release-ignores-live (ASan
  heap-use-after-free) fail locally.
- Round 1 jobs at ca31314: all passed or failed as intended (mutants: main-headers and scalar-zone fail
  msgpack_alloc's counts, release-ignores-live heap-use-after-free, hold-never-released "1 allocations not
  freed", buckets-shrink "1000 refills: 4 allocations kept", pool-no-lock TSan data race). Counted load
  261224-202818-1d83a0: 135.75 / 295.87 per document (bar 136.41 / 305.46), but request path (total less
  merges) 124.97 / 216.40 against 124.93 / 216.43: no zone removed. Cause, by atos on the job's binary:
  2 per C-logs document were `Body<msgpack::object&>` making a zone for undefined, because
  `is_inline` compared the ext pointer with this unit's `::undefined` and the linker had merged that
  literal into another string's tail (so MsgPack()/MAP() from other units missed). Fixed at c3a7b36: by
  bytes, re-pointed at the static marker; tests in alloc_test and map_pool_test; mutant
  undefined-by-address. The other per-document zones are values born with storage: a deep copy
  (`Body<MsgPack const&>`, 1 per document) and the request's `MsgPack(rapidjson::Document)` (1).

## Next

1. When the c3a7b36 jobs end: fill Evidence and Result (A5 per-document counts against 136.41 / 305.46,
   job 261224-194344-8604d6; zones per document by site), set State ready for review.

## Blocked on

Nothing. For the lead: AGENTS.md's file map (outside this quest's file set) needs two lines,
`test/map_pool_test.cc` (ctest msgpack_map_pool) and `docs/mechanisms/map-pool.md`. Detent's lead is to be
told before landing (contract msgpack:map-pool).

## Evidence

Mutant branches (pushed, one edit each on ca31314, made by `mutants.py`): `mutant/msgpack-map-pool/`
main-headers (9b0c9e8: main's four headers), scalar-zone (81712f6), release-ignores-live (5a56dc3),
hold-never-released (26f857e), buckets-shrink (0353f09: d742bf3's unconditional rehash), pool-no-lock (5b5fd39)
on ca31314; undefined-by-address (7ecb070) on c3a7b36.

| Criterion | Evidence |
|---|---|
| A1 | 261224-205304-50ed30 (msgpack_alloc at head); suite 261224-205319-52b847; fails-without 261224-202724-bb258b (main's headers: "first == 1"), 261224-202728-2fb49c (scalar makes its zone: the puts count), 261224-205307-a02b97 (undefined by marker address) |
| A2 | 261224-205309-233030 (full suite, ASan+UBSan); fails-without 261224-202734-cadaa5 (release ignores _live: heap-use-after-free) |
| A3 | 261224-205304-50ed30 (balanced cases, 1,000 refills); fails-without 261224-202738-2755cb (hold never released), 261224-202742-16054f (buckets shrink: 4 kept) |
| A4 | 261224-205311-310d3e (full suite, TSan); 261224-205309-233030 (by-value cases under ASan); fails-without 261224-202748-b01c38 (pool without lock: TSan data race) |
| A5 | 261224-205317-d40194 (Xapiand counted load, MP=c3a7b36); 261224-205309-233030, 261224-205311-310d3e (suites); 261224-205314-21cd2a (fuzz 3 min each, benchmarks quick, compare.py); docs `docs/mechanisms/map-pool.md`, `ARCHITECTURE.md` (ownership table, grow-only rule) [artifact] |

Examined, superseded by c3a7b36 (passed at ca31314): 261224-202721-198c81, 261224-202731-da84ec,
261224-202745-a36ce8, 261224-202802-04b3bf, 261224-202818-1d83a0 (counts above); 261224-202759-861eb7
(fuzz/bench at ca31314, queued, superseded by 21cd2a).

## Result

<pending the jobs>

## Rulings I made

- R1 The candidate's headers land as one commit (its 12 bake-off steps are history on
  quest/xapiand/msgpack-map-blocks-b-grow-only); its alloc_test cases land with the tests commit, renamed
  from "blocks" to "pool chunks".
- R2 D2.3's "scalar" includes undefined: `MsgPack()`, `MAP()` and `ARRAY()` start as the undefined marker,
  which `_init_undefined` already points at static storage (msgpack_types.h), so it needs no zone either.
  Found by its bytes (ext type 0, one zero byte) and re-pointed at the static marker (c3a7b36); round 1's
  address check missed across units. Strings, bins and other exts keep their zone. A user ext of type 0
  with one zero byte reads as undefined already (get_type), so treating it as the marker changes nothing.
- R3 One mechanism for every written object: `Body::make_object()` (scalars inline, else into `zone()`,
  which makes the zone lazily) replaces each `msgpack::object(v, *_zone)` in ctor/modify, and `zone()` each
  `_zone->allocate_align` in the reserve paths and the key copy. A node's zone is never empty (its parent
  has storage).
- R4 "Fails at d742bf3" (A3's refill) is proven at a mutant of the head that restores d742bf3's
  unconditional rehash: d742bf3 itself lacks D2.3 and fails head's alloc_test earlier, at the put count.
- R5 A1's "fails at main" uses main's four headers under head's tests (main-headers); a second mutant
  (scalar-zone) isolates D2.3's count, since main fails on the map counts first.
- R6 The puts case counts the map's zone: with D2.3 `MAP()` has none, so the first put makes it (one
  operator new), and k puts are 1 + ceil(log2(k / 8 + 1)) operator news; the total is main's.
- R7 A4 has a mutant too (pool-no-lock): the release-on-another-thread test proves the lock, not only
  that the happy path is clean.
