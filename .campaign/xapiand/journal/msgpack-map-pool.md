# msgpack-map-pool: journal

State: waiting on jobs 261224-202721-198c81 261224-202724-bb258b 261224-202728-2fb49c 261224-202731-da84ec 261224-202734-cadaa5 261224-202738-2755cb 261224-202742-16054f 261224-202745-a36ce8 261224-202748-b01c38 261224-202759-861eb7 261224-202802-04b3bf 261224-202818-1d83a0
Quest: .campaign/xapiand/quests/msgpack-map-pool.md (the lead's; never edit it)

Code: Kronuz/msgpack, worktree /Users/kronuz/code/Kronuz/msgpack-wt/xapiand/msgpack-map-pool, branch
quest/xapiand/msgpack-map-pool (pushed), head msgpack:ca31314. Scratch (mutant maker `mutants.py`, local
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

## Next

1. When the jobs end: fill Evidence and Result (A5 per-document counts against 136.41 / 305.46, job
   261224-194344-8604d6), set State ready for review.

## Blocked on

Nothing. For the lead: AGENTS.md's file map (outside this quest's file set) needs two lines,
`test/map_pool_test.cc` (ctest msgpack_map_pool) and `docs/mechanisms/map-pool.md`. Detent's lead is to be
told before landing (contract msgpack:map-pool).

## Evidence

Mutant branches (pushed, one edit each on ca31314, made by `mutants.py`): `mutant/msgpack-map-pool/`
main-headers (9b0c9e8: main's four headers), scalar-zone (81712f6), release-ignores-live (5a56dc3),
hold-never-released (26f857e), buckets-shrink (0353f09: d742bf3's unconditional rehash), pool-no-lock (5b5fd39).

| Criterion | Evidence |
|---|---|
| A1 | 261224-202721-198c81 (msgpack_alloc at head); fails-without 261224-202724-bb258b (main's headers), 261224-202728-2fb49c (scalar makes its zone); suite 261224-202802-04b3bf |
| A2 | 261224-202731-da84ec (full suite, ASan+UBSan); fails-without 261224-202734-cadaa5 (release ignores _live, ASan) |
| A3 | 261224-202721-198c81 (balanced cases, 1,000 refills); fails-without 261224-202738-2755cb (hold never released), 261224-202742-16054f (buckets shrink, d742bf3's rehash) |
| A4 | 261224-202745-a36ce8 (full suite, TSan); 261224-202731-da84ec (by-value cases under ASan); fails-without 261224-202748-b01c38 (pool without lock, TSan) |
| A5 | 261224-202818-1d83a0 (Xapiand counted load, C-logs/C-wiki, MP=ca31314); 261224-202731-da84ec, 261224-202745-a36ce8 (suites); 261224-202759-861eb7 (both fuzz targets 3 min each, benchmarks quick, compare.py); docs `docs/mechanisms/map-pool.md`, `ARCHITECTURE.md` (ownership table, grow-only rule) [artifact] |

## Result

<pending the jobs>

## Rulings I made

- R1 The candidate's headers land as one commit (its 12 bake-off steps are history on
  quest/xapiand/msgpack-map-blocks-b-grow-only); its alloc_test cases land with the tests commit, renamed
  from "blocks" to "pool chunks".
- R2 D2.3's "scalar" includes undefined: `MsgPack()`, `MAP()` and `ARRAY()` start as the undefined marker,
  which `_init_undefined` already points at static storage (msgpack_types.h), so it needs no zone either;
  the check is by the marker's address, and a miss only costs a zone. Strings, bins and exts keep their zone.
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
