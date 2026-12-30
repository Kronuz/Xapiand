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

## Re-review (the block model, msgpack:6939e30)

Commit: 6939e30
Verdict: CHANGES
Date: 2026-12-23

A fresh, independent reviewer read the block model as now built: docs/mechanisms/map-blocks.md's 11 rules,
msgpack_class.h's `Index`, `Block`, `Away`, `_leave`, `_store` and `_place_in`, and the ctor, init and modify
diffs against main (msgpack:38e58a0).

### Evidence I relied on

- 261223-215514-50171d (msgpack_alloc + msgpack_lifetime at 6939e30, passed). The rule paths in
  test/map_ownership.h check values and counts, and the churn loops check `at1k == at4k`.
- 261223-215630-215997 (the suite at 6939e30, passed).
- 261223-215525-902e41 (mutant own-place-owns). It died on a CHECK line, alloc_test.cc:156
  `after == before`. A count is the right observable for a leak rule.
- The other mutants (-215529 to -215616), fuzz -215622-6db240, compare -215626-8e7f57, -215518 and -215521
  were still queued. I did not need them: the verdict rests on R1.

### What I checked myself

The scripts are in `/Users/kronuz/code/Kronuz/Xapiand/.scratch/xapiand/review-msgpack-map-blocks-correctness-r2/`.
`run.sh` builds `probe_r2.cc` under ASan+UBSan with asserts live, against the head and main, and compares
them. `one.sh CASE` reruns one case. `reduce.sh SEED STEPS` shrinks a failing model seed. Job
261223-221845-543e38 queues `run.sh` at 6939e30 with 200 seeds. The results below are from local `quiet light`
runs at the same tree.

- **Escape cases.** In each one, a store into an emptied place inside the source chain's tree takes rule 4's
  linking `Away`. A move that does not hold the source chain then takes the place's subtree out, the source map
  goes, and the probe reads through the part. Main passes all three. The head fails all three:
  1. `nested_escape`. The place is in a sibling's nested map, and the part is moved out of that nested map,
     so it holds only the nested chain. It reads a destroyed body: `std::out_of_range` from `Index::at`. ASan
     cannot see this, because the link's `weak_ptr<Block>` keeps the block's storage allocated after the
     block's destructor has run.
  2. `root_escape`. The place is in a body of its own that was stored into the map, and that body is moved
     out again. ASan reports heap-use-after-free.
  3. `array_escape`. The place is in an array element's map, and the element is moved out (rule 7: it
     leaves without a trace). It fails with `std::out_of_range`.
- **Random model** (`probe_r2 model SEED`). Each seed runs 120 steps over a 3-level map and a pool of parts:
  swaps, move out and replace, scalar assignment (an index drops), erase, put, rename, deep copy, and pool
  drops. At the end the root is dropped and every part is read. Main is not a usable oracle here: it ends 58
  of 60 seeds by its own stale-object reads. So the signal is the head's sanitizer output. Of 60 seeds, the
  head completes 51 and fails 9:
  - Seed 16 fails with UBSan "invalid vptr" inside `_place_in`'s walk (msgpack_class.h:1335 ← :1380 ←
    `_store` :1306), which reads a destroyed handle. `reduce.sh 16 23` shrinks it to 9 steps:
    1. `swap(/c/e, /c/d/x)`
    2. `/a = 3`
    3. `swap(/b/y/y, /c/e)`
    4. `erase /c/d/x`
    5. `put` into `/b`
    6. `swap(/b/a, /c/d)`. Here `/c/d` takes a link to `/b/a`'s body. `_place_in` judged `/c/d` inside b's
       tree because b's slot `a` holds c's chain (:1337). But c's chain has an owner of its own, the root.
    7. `/b = 17`. b's chain goes, and the link dangles.
    8. Move `/b` out.
    9. A store into `/c/d` walks the dangling link.
  - Seeds 19, 21, 22, 49 and 60 fail the same way (out_of_range, invalid vptr, or a SEGV). I attribute them to
    R1 until the model passes at the fix's head.
  - Seeds 3, 42 and 57 are N2's stack overflow (main's): `reduce.sh 57 13` gives 5 steps. A key renamed
    through an iterator, at a place holding a stored body, renames that body's original key (`value._key`)
    to one that exists there.
- **Round-1 closure (F1, F2).** The previous reviewer's `build.sh`, rerun at the head:
  - probe_count: move back, swap and key-renamed paths all at 0 live allocations.
  - Lent, plain and held-at-erase churn: flat at 4,856 B after 1k, 10k and 30k iterations, against main's
    1,264 B. Bounded, by slot reuse and rule 9's reclaim.
  - probe_lifetime: same results as main in every case. Both fail `rename_existing` (N2) and `repeated` at
    line 268.
  - probe_diff: the 7,766-line trace is identical to main's.

  F1 and F2 are closed.

### The named questions

1. **Is the table complete?** No. No rule covers the event "the subtree holding a linked place leaves the
   source chain's tree, or the place's chain has an owner outside it". The linking `Away` assumes that the
   place lives no longer than the source chain, but `_place_in` only checks that at store time (R1). Every
   other move, copy, erase, swap, rename, initializer-list assignment and self-store I tried hits a rule: the
   model's 51 clean seeds, and round 1's cases. An initializer list over a held map goes through
   `_deinitialize` → `drop_children`, which is rule 6.
2. **Do the tests check values, and do the mutants die on CHECK lines?** The tests check values: contents
   after each operation, plus counts and `balanced()`. Of the mutants, only own-place-owns has run, and it died
   on a CHECK line. The other 11 are queued. Rule 5 has neither a test nor a mutant, by the doc's own choice
   (a documented limit).
3. **The thread contract (D4).** It reads sound:
   - A part's release touches only `away` (`fetch_sub` acq_rel) and the `reclaim` push (a CAS release),
     which pairs with `_reclaim`'s acquire exchange.
   - `detach` writes the part's header (rule 10, and the doc lists that as a limit).
   - `clear`'s `_parent.reset()` of a kept slot writes a field that only writes through a part read.

   I did not run TSan. CI's TSan job is the evidence, and it was still running at 6939e30.
4. **Growth under churn.** Bounded, by slot reuse and reclaim: 4,856 B flat (main: 1,264 B), shown above.
5. **Does Xapiand's use match the contract?** Its MsgPack moves into maps are `obj[key] = std::move(x)` onto
   an existing handle. That is `_assignment`, a content copy, and never `_store`. Examples: handler.cc:767,
   search_views.cc:868 and rpc_methods.cc:347. I grepped Xapiand's src and found no move construction out of
   an entry and no `std::swap` of entries. R1 is unreachable from Xapiand today, which does not make it
   non-blocking.

### Findings

| ID | Blocking | Kind | Introduced | Finding | Evidence | Fix | Class | Regression |
|---|---|---|---|---|---|---|---|---|
| R1 | yes | defect | this branch | Rule 4's linking `Away` (msgpack_class.h:1322) can outlive the body it points to. `_place_in` (:1327-1385) decides at store time that the place is inside the source chain's tree, and it follows `away->hold` (:1337) into chains that have other owners. Later, a move that holds only a nested chain (`_leave`), an independent body stored into the map, or an array element (rule 7) takes the place out of the tree. Dropping a chain that the place's chain does not depend on has the same effect (seed 16). The source chain is then destroyed while the link still reads it. Main passes the same cases. | probe_r2 `nested_escape` (out_of_range on a destroyed body, invisible to ASan), `root_escape` (ASan heap-use-after-free), `array_escape` (out_of_range); model seed 16 (UBSan invalid vptr in `_place_in`, 9-step reduction above); seeds 19, 21, 22, 49 and 60; job 261223-221845-543e38 | This is a design call for the lead, inside F1's class, so it opens the converge item. Options: 1. Link only within the source's own chain's blocks (sibling entries of one map: F1's swap and move back), where the place's storage cannot leave the chain. Hold everywhere else. "A store into a sibling's subtree" then becomes a cycle that main does not have, which needs a ruling. 2. Keep the link, and have every move out of a subtree (`_leave` of a block body, an element, a stored body) turn the links inside it into holds. That needs a back-pointer or a walk on each move. 3. Hold the source chain from the place's chain head. Whichever is chosen, add the three escape cases and seed 16's sequence to test/map_ownership.h, checked for values; make probe_r2's model clean for 200 seeds under ASan+UBSan; and give rule 4's row and the Limits the event. | in-block links own nothing | F1's fix (rule 4's linking `Away`) |
| N5 | no | nit | this branch | After a swap across two maps, a growth of one map's entries makes the swapped-in handle read different objects than on main. `_update_map` (msgpack_init.h:111) repoints the slot's own body, which may now sit elsewhere; main repoints the handle in the place and leaves the other body on the old kv. The head is self-consistent and main reads stale, so this changes user-visible behavior and is the owner's call. | model seed 6, step 7: `took=5` on the head against `{"x":20,...}` on main | Options: keep it (recommended) and add a line to the doc's Limits, or match main. | handle and object agree | "" |
| N6 | no | defect | main | A rename through an iterator at a place that holds a stored body renames that body's original key, through `value._key`. When the new key exists there, it reaches N2's recursion. | seeds 3, 42 and 57; `reduce.sh 57 13`; round-1 `rename_existing` fails on both trees | (hunt; N2's row) | key rename | "" |

### Not run

- TSan (D4): CI's job, which was running at 6939e30.
- 11 of 12 mutants, fuzz, compare, and A3's jobs were queued. Next round: each mutant's log must name a CHECK
  line, and 261223-221845-543e38 (or its rerun at the fix) must have all 200 seeds clean on the head.
- I did not reduce seeds 19, 21, 22, 49 and 60 to root causes. They are R1's until the model passes at the
  fix's head. Any that still fail there are new blocking findings.
