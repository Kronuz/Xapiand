# msgpack-map-blocks review: correctness

Commit: msgpack:8028b621dedac394b14cead32be4272f7e18bec0
Verdict: CHANGES
Date: 2026-12-23

## Evidence I relied on

- A1 at 8028b62: 261223-160319-73fb91 (msgpack_alloc + msgpack_lifetime, Release) and 261223-160355-dc9bf5
  (msgpack_lifetime, ASan+UBSan) passed. Fails-without jobs all ended failing, as they must: base code
  261223-160323-2cdda6 (`alloc_test.cc:196: CHECK failed: first == 1`), owning-link 261223-160326-08cc87
  (`alloc_test.cc:138: CHECK failed: after == before`), parent-alias 261223-160330-3aa4f9
  (`alloc_test.cc:271: CHECK failed: inner.find("b") == inner.end()`), move-owns 261223-160353-986d30 (ASan
  heap-use-after-free). held 261223-160334-b25c50 and lent 261223-160338-9840e3 fail with a Release SegFault,
  not a CHECK line (N1).
- A2: full ctest 261223-160401-d6f380 passed. The fuzz job 261223-160358-f2aa80 and CI linux-asan-ubsan were
  still running when I wrote this. The verdict does not wait on them.
- The tests check values as well as counts: `at(...).u64()`, `serialize() == wire`, `find` hits and misses,
  kept keys and children read back, next to the `news()` and `balanced()` counts.

## What I checked myself

Scripts in `/Users/kronuz/code/Kronuz/Xapiand/.scratch/xapiand/review-msgpack-map-blocks-correctness/`.
`build.sh` builds each probe against the branch worktree and against `git archive main`
(msgpack:38e58a0), then runs both. Outputs are in the worktree's `.scratch/review-correctness/{branch,main}/`.
I ran them under local `quiet light` holds, not campaign jobs.

- `probe_lifetime.cc`, ASan+UBSan with asserts live. The branch passes every case below, and main gives
  the same results:
  1. Copying a map, and a value taken out of a map, after the original is gone.
  2. Moving a value and a key handle out, then dropping the map and reading, writing and renaming them.
  3. Erasing a nested map while its child and grandchild are held, putting the key again, then 40 puts and
     20 erases that reuse and grow the block, then using the held child after the map is gone.
  4. A `MsgPack&`, an iterator and a key reference held across 1,000 puts, and a nested reference held
     across 300 puts into its own map.
  5. `clear()` and assignment of a map whose bodies are held outside, and the lent path (`m2["a"] = 5`
     while a child is held, then erase and put again).
  6. Self-assignment: `m = m`, `m = std::move(m)`, `m["a"] = m["a"]`, `m = m["a"]`,
     `m2 = std::move(m2["a"]["x"])` and `m3["a"]["x"] = m3`.
  7. A key renamed through the iterator.
  8. `update`, `replace`, `emplace` and `erase(iterator)` with a held child, and `path()`.
  9. A view's first write after a nested search, and a view written after an entry was moved out.
  10. A move back into the empty place, and `std::swap` of two entries.
- `probe_count.cc`, counting global `operator new` with no sanitizer. Allocations equal frees on the
  branch for: move out, erase, put again; a key moved out and renamed; assignments within one tree; and a
  map's churn after its last use. It fails on F1 and F2, below.
- `probe_diff.cc`, a differential oracle. It runs 40 seeds × 400 random operations (put scalar or map,
  erase, find, nested put, rename, re-decode, iterate) and traces the serialized bytes as hex, `hash()`,
  the iteration order and the find and erase results. The 7,766-line traces of the branch and main are
  identical, so the wire format, ordering and find and erase semantics are unchanged.
- `probe_diff time` (rough, under a light hold). n=20k and n=160k:

  | Tree | grow | find×4 | erase from the back | 16-key churn |
  |---|---|---|---|---|
  | branch | 0.016 s, 0.18 s | 0.013 s, 0.15 s | 0.004 s, 0.047 s | 0.009 s, 0.070 s |
  | main | 0.027 s, 0.36 s | 0.013 s, 0.19 s | 0.010 s, 0.117 s | 0.018 s, 0.142 s |

  Every column grows about linearly with n, so no path became quadratic. `find` walks the chain in `locate()`
  (msgpack_class.h:937), which is O(log k) blocks per probe. That is measurable only in theory here.
- `probe_initlist.cc`: a minimal attempt to reproduce N3 (passes on the branch).

## Findings

| ID | Blocking | Kind | Introduced | Finding | Evidence | Fix | Class | Regression |
|---|---|---|---|---|---|---|---|---|
| F1 | yes | defect | this branch | Moving a handle back into the empty entry it left (`m.at("a") = std::move(h)`), or `std::swap(m.at("b"), m.at("c"))`, stores an owning alias of the block inside that block. The resulting cycle never frees the block, and the block pins every sibling body and the document's zone. On main both paths free everything and give the same values. The `operator=(MsgPack&&)` `!_body` branch (msgpack_ctor.h:252-254) calls `_owning()`, which returns an owning alias, and stores it into a handle that lives in the block. docs/mechanisms/map-blocks.md "Limits" documents the cycle, but it is a leak that main does not have. | probe_count.cc "move out then back in" and "std::swap of two entries": branch `live allocations after = 3`, main `0`. Values are identical on both (lifetime_swap_round_trip.log). | A handle stored into a slot of block X never owns X. For example, when `this` lies in the source's `_home` slots, store the unowned alias. The test is an alloc_test `balanced()` case for the move back in and for the swap. | in-block links own nothing | "" |
| F2 | yes | defect | this branch | KEPT slots are never reclaimed, so a long-lived map grows without bound under churn. Main stays at a constant size. There are two ways in. (a) Held at erase: a child is held when its entry is erased and released afterwards. The slot and its value's whole index stay until the map's block goes, about 4.8 KB per iteration. (b) The `_lent` flag is sticky (msgpack_class.h:762-773, read at :836). A value that once dropped its index while a child was held stays KEPT on every later erase, even after the child is gone and nothing outside holds anything. The design (D2, "a dropped map frees its block") and the quest outcome ("behavior unchanged") do not allow this. R4 names the cost but not that the growth is unbounded. | probe_count.cc live bytes, branch vs main. Held-at-erase churn after 1k / 30k iterations: 4,820,344 / 145,479,848 vs 1,264 / 1,264. Lent churn after 1k / 10k / 30k: 540,344 / 8,543,608 / 17,079,848 vs 1,264. Plain churn without a held child stays flat on the branch, so slot reuse works when nothing is held. | Options: 1. Reclaim. Make the held predicate re-evaluable: `_lent` records what was lent (for example weak references to the dropped blocks or elements) instead of a sticky bit, and KEPT slots whose `held()` has become false go back to the free list before `reserve` chains a new block. Moved-out entry handles still need a per-slot signal. The test is both churn loops staying bounded (bytes after 1k equal to bytes after 30k). 2. Keep the growth as a documented limit. That needs a recorded owner decision naming why long-lived maps (Xapiand's schema properties, for example) cannot hit it. | KEPT slot lifecycle | "" |
| N1 | no | gap | this branch | The held and lent mutants fail by a Release SegFault from use of a destroyed body inside a live block. ASan cannot see that: the block's memory stays allocated. Nothing fails on a CHECK line, so another allocator or compiler could let the mutant pass. | 261223-160334-b25c50 and 261223-160338-9840e3 logs: `***Exception: SegFault` with no CHECK line | Have test_a_held_key_renamed_after_its_map_is_erased also check a value through the held child's parent link: write through the child, then check the root's `serialize()` or the kept parent's value. The mutant then fails on a CHECK line. | proof strength | "" |
| N2 | no | defect | main | Renaming a key through the iterator to a key that already exists (`*m.find("b") = "c"`) recurses until the stack overflows, on main and on the branch alike. `pit->second = std::move(it->second)` (msgpack_ctor.h:146) move-assigns the key handle, which renames `pit`'s key back through `_assignment`. This is a hunt candidate. | probe_lifetime `rename_existing`: ASan stack-overflow on both trees | (hunt) | key rename | "" |
| N3 | no | defect | main | In a random sequence, an initializer-list assignment onto an existing entry (`m[k] = { {"n", ..}, {"s", k} }`) dereferences a null kv array at msgpack_modify.h:355, through `_initializer_map` (msgpack_ctor.h:97), on main and on the branch. Both traces stopped at the same operation. The minimal probe_initlist.cc does not reproduce it, so the trigger state is still unknown. This is a hunt candidate. | The first build.sh run with probe_diff.cc's case 2 as the initializer list above: both trees exit 139 at line 71 of the trace, and the ASan stack is `_put` ← `_initializer_map` ← `operator=(initializer_list)` | (hunt) | map reserve state | "" |
| N4 | no | nit | this branch | The ARCHITECTURE.md, AGENTS.md and CHANGELOG.md text still says every child shares its parent through a `shared_ptr`. The journal already raises this with the lead. | journal "Blocked on" | Docs commit before landing | docs | "" |

## Not run

- The fuzz corpus job 261223-160358-f2aa80 and CI linux-asan-ubsan were running when I wrote this. Their
  results are A2's.
- TSan and concurrent use. `held()` reads `use_count()`, which is approximate under concurrency. I did not
  check whether Xapiand shares one MsgPack across threads while one thread erases.
- A3 (Xapiand's counted indexing after the pin moves).
- I grepped Xapiand's src for moves out of map entries and std::swap of entries (F1's paths) and found no
  call site. This does not reduce F1's severity.
- Next round's required probes: probe_count.cc (F1 and both F2 loops bounded), and probe_lifetime.cc re-run
  against the fix for F2(a), because reclaiming KEPT slots touches the held/lent safety rule. That review covers
  the whole slot lifecycle (FREE, LIVE, KEPT, reclaim), not only the diff.
