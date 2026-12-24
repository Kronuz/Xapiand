# msgpack-map-blocks review: design

Commit: 3d557ce
Verdict: CHANGES
Date: 2026-12-23

Scope: fix round 1's lifecycle table (docs/mechanisms/map-blocks.md at msgpack:3d557ce, "Ownership" and
"Lifecycle of a slot"), checked against the round-0 code at msgpack:8028b62 and the journal's Next step 1,
before the code is built.

## Evidence I relied on

- The correctness review (reviews/msgpack-map-blocks-correctness.md) and its probes for F1 and F2: the move-back
  and swap leaks, and both churn loops (probe_count.cc:102-153). Those loops hold their child with `std::move`
  (a moved-out handle), so the new rows apply to them directly.
- No job runs at 3d557ce: it changes only docs. I ran no probe. Each finding below is a path through the table's
  rows, cited by `file:line` at 8028b62, with the test its fix must add.

## What I checked myself

- I walked every event in question 1 through the table: move out, move back, a move into a sibling entry, a move
  deeper into its own tree, copies of a moved-out handle, swap, erase, clear, the parent destroyed first, the
  chain destroyed first with handles out, and a failed allocation in the noexcept move.
  - These close: move back, swap (in either erase order, and across blocks), erase, copies (a copy is deep; a
    `shared_ptr` copy shares the deleter), the chain destroyed first (a deleter holds its block, and orphaning
    stops cross-block counts), and the noexcept fallback.
  - D1 to D3 are the events that do not close.
- F2's two churn loops, walked against the new rows:
  - Held at erase: the parent's slot has `away` 0 and is freed; the held child's chain dies with its handle.
  - Lent: `_deinitialize` drops the index, and the child's link to the anchor survives.
  - Both stay bounded. F1's move-back and swap rows leave no owning handle in a block.
- Xapiand's src, for questions 3 to 5:
  - Moves out of map entries or array elements: none. I grepped `std::move` of `[..]`, `.at(`, `.value()`, `*it`
    and `.key()`, and every `auto&`/`MsgPack&` bound to an entry and later moved. The matches are locals or other
    types (query_dsl.cc:161, aggregations.cc:451, search_host.cc).
  - `std::swap` of MsgPack entries: none.
  - Shared trees are `lock()`ed (filled) before they are shared: schema.cc:154, :483; schemas_lru.cc:242-261.

## Findings

| ID | Blocking | Kind | Introduced | Finding | Evidence | Fix | Class | Regression |
|---|---|---|---|---|---|---|---|---|
| D1 | yes | defect | this branch | The table has no row for a map's index dropped while one of its blocks is still held. The drop can be the map body destroyed, `clear`, `_deinitialize` or `drop_children`, while a moved-out handle holds the block. The slots that stay keep `_parent` links that are aliases of the dropped map's home block. A moved-out descendant's ancestry walk then locks them to the destroyed map body, or to the body that reuses its slot. The note's invariant ("reached only through the parent's index or through a moved-out handle", below the Ownership table) misses one way in: the parent chain of a moved-out grandchild. Round 0 closed this by keeping the map's slot (`_lent`, `Index::held()`, msgpack_class.h:762-773, :832-836), and the round deletes both. Path, on a view `R{m:{s:1, c:{g:{k:1}}}}`: 1. `hs = std::move(R["m"]["s"])` holds M's block. 2. `hg = std::move(R["m"]["c"]["g"])` links g to c's anchor. 3. `R.erase("m")` frees m (its `away` is 0). M's block stays, with c LIVE in it. 4. A write through `hg` walks k, then g, then c (its anchor is alive), then c's `_parent`, an alias of R's block. That lock gives the destroyed M. On main, c's link expires and the walk throws `const_error` without touching anything. | `_writable` msgpack_init.h:609; `_own_entries` :508-512 reads `b._obj` of the destroyed map, which after the erase points into R's shifted kv array, and copies `via.map.size` entries from it; ctor.h:133 | When a chain loses its index while a block of it is held (the round-0 `held()` test): reset the `_parent` of every non-FREE slot's key and value to empty, and destroy the LIVE slots with `away` 0. A held part then keeps only itself, as on main. It needs no allocation in the destructor. Test (ASan, plus `balanced()`): the path above, before and after `R["n"] = 1` reuses the slot. The write must throw `const_error` as on main, and the bodies beside `hs` must be freed when m goes. | parent links expire with the parent | round 1 |
| D2 | yes | defect | this branch | The "deeper place" row has two holes, and each leads to an owning handle inside the block it owns: F1's cycle, never freed. (a) The row is defined by the source body's subtree (journal Next 1: "subtree scan of the source's tree"). A place inside a sibling's subtree is owned by the source's block, but it falls under "outside its tree", so the store owns: `m["a"]["y"]["z"] = std::move(m["a"]["x"])` after z's handle was moved out. The deleter then holds a's block, a's block holds y, y holds z's block, and z holds the deleter. (b) An array place may hold an unowned alias (the row says "a deeper map or array"). A vector's growth, `insert` or `emplace` then moves its elements with `MsgPack(MsgPack&&)`, which by the first *new* row turns the alias into a moved-out control block that holds the source block, inside the source's own tree. The note itself says "a vector's growth moves elements too". | doc rows "a handle moved into an empty place inside the source's own tree" and "move into a place outside its tree: as a move out"; msgpack_init.h:138 (`array.emplace`); msgpack_ctor.h:175-178 | Classify a store into an empty place by ownership: it is inside when the source's block, or a block after it in the chain, transitively owns the place. Inside a map place, an unowned alias. Inside an array place, never an alias: a copy, or growth that relocates elements without the move constructor. Option for map places: count in place of the pin, through a control block whose deleter holds a `weak_ptr` to the source block (a lock that fails skips the count). R7's reason for the pin is then met. A sibling-subtree store frees when z goes, as on main, and the move constructor turns that handle into a strong one on a move out. Tests, as `balanced()`: a store into a sibling's subtree; a store into an array place followed by 100 `push_back`s. | in-block links own nothing (F1's) | round 1 |
| D3 | yes | defect | this branch | Erase releases only "its handles that point into other slots". A slot's own body stored in another place of that same slot counts on the slot's own `away`, so it is never released. For example, the key moved out and back into the slot's empty value place: `auto k = std::move(*m.find("a")); auto v = std::move(m.at("a")); m.at("a") = std::move(k); v = {}; m.erase("a");` leaves `away` 1. The slot is KEPT until the block goes, and a long-lived map's put, this, erase loop grows without bound: F2's class. | doc Lifecycle table, LIVE x erase, and the event row "a slot holding a handle into another slot is erased or destroyed" | On erase, release every handle that is not in its own place, this slot's included, before testing `away`. Name a slot's own places explicitly: the entry's key handle, its value handle, and the value body's `_key`. Test: the loop above, with live bytes after 1k equal to live bytes after 4k. | KEPT slot lifecycle (F2's) | round 1 |
| D4 | yes | gap | this branch | The thread rule narrows msgpack's contract. A part taken out of a value is a value of its own (ARCHITECTURE.md:27; test_a_part_outlives_the_value), and values are "read and released on others [threads]" (lifetime_test.cc:305). Under the table, releasing a part runs its deleter: a plain `away` decrement and, for a KEPT slot, a push onto the chain's free list. That runs on the releasing thread while the source tree's thread emplaces or erases, so it can corrupt the free list and put two entries in one slot. On main a part's release touches only atomic reference counts. For Xapiand the rule holds today: it moves no part out of a map, and its shared trees are locked first. | doc "Handles of one tree are used from one thread at a time: `away` is a plain count"; Xapiand grep above | Options: 1. Keep the contract. Make `away` atomic, and have the deleter not touch the free list: at 0 on a KEPT slot it pushes the slot onto an atomic list that the owner drains in `emplace`/`reserve`. Test: TSan, a part released on a second thread while the first thread churns the map. 2. Narrow the contract, as an owner decision in PLAN.md: a part moved out of a map is released on its tree's thread, written in ARCHITECTURE.md and the README. | thread contract | round 1 |
| N1 | no | nit | this branch | Question 4, cost. Moves out of maps cost 0 per Xapiand document (no call site). An array that lives in a block costs one anchor, which for arrays nets to main's count: main made the array's `Body` with its own `make_shared`. A3's 4 / 3 prediction (design S1 counts only map indexes) rises by the indexed arrays per document. A cheaper shape with the same safety: keep round 0's alias link and make the anchor lazily, on the array's first growth (in `_put`/`_init_array`, which may throw) or on an element's move out (noexcept; on failure, pin the array's slot). Read-only arrays then cost 0. | doc Ownership row for `_parent`; msgpack_init.h:132 | Optional; A3 reports the anchor count either way (Decision R6) | cost | "" |
| N2 | no | nit | this branch | R7's residual: a body stored inside its own subtree holds its own count, so its slot stays until its block goes, pinned or counted. On main that is a `shared_ptr` cycle that leaks forever, so the documented limit is strictly better than main. Xapiand has no call site. | Limits, second bullet | Keep it as the one limit, scoped to the self-subtree case once D2 is fixed | R7 | "" |
| N3 | no | nit | this branch | A LIVE slot whose moved-out handle is dropped keeps that body's whole subtree until the entry is erased. Main frees it when the handle goes. This is bounded per entry. | Lifecycle table, LIVE x "the last outside handle goes" | Optional: drop the body's children when `away` reaches 0 on a LIVE slot whose place is empty | retention | "" |
| N4 | no | nit | this branch | The Ownership preamble narrates the round ("Fix round 1 ... changes the rows marked *new*; the code at msgpack:8028b62 still has the round-0 rows"). Docs describe the present, so drop the markers when the code lands. | doc lines 24-25 | Docs commit with the code | docs | "" |

## Answers

1. Completeness. Every listed event has a row except an index dropped while one of its blocks is held (D1). Two
   rows leave a cycle (D2), and one row is unbounded (D3).
2. F1 and F2. The table closes both, including both churn loops. D2 and D3 are new paths of the same two classes.
3. R7. The pin can be avoided for every case but one. R7's reason, a count released after the source block is
   gone, is met by a deleter that holds a `weak_ptr` to the block (D2's option), and that also bounds the
   sibling-subtree stores. What no bounded rule removes without scanning a subtree at erase is a body stored
   inside its own subtree: it holds its own count, so its slot stays until the block goes, whether pinned or
   counted. Main leaks that case forever, so keeping it as the one documented limit is right (N2). It cannot occur
   in Xapiand today: the target must be an empty place, only a move out of an entry or element makes one, and
   Xapiand's src has none.
4. Cost: N1. Both costs are 0 per document for moves out. Anchors cost one per indexed array, which matches main
   for arrays and is above S1's map-only prediction. A lazy anchor makes read-only arrays free.
5. Threads: true for Xapiand (no parts moved out, shared schemas locked first). It is not true of msgpack's
   documented contract (D4).

## Not run

- No executable model or probe job. The next round's required probes are the fails-without tests named under
  D1-D4, plus the correctness review's probe_count.cc and probe_lifetime.cc against the built code. The re-review
  covers the whole slot lifecycle (FREE, LIVE, KEPT, reclaim, orphan, index drop), not only the diff.
- The number of arrays per C-logs / C-wiki document (N1's A3 delta) is not counted.
- The noexcept fallback was checked on paper only (the slot and the parent's slot pinned, one per failure).

## Design check of the holds-only ruling (msgpack:07c5c6f)

Commit: 07c5c6f
Verdict: CHANGES
Date: 2026-12-23

Scope: the lead's converge ruling (quest file, Decisions: remove rule 4's linking `Away`, every `Away` holds), as
built at msgpack:07c5c6f: `_leave`, `_store`, `_owned_by` (msgpack_class.h:1265-1372), rules 4-5 and the Limits of
docs/mechanisms/map-blocks.md, the tests in test/map_ownership.h and test/map_blocks/mutants.py. Whole diff read
(`origin/main...07c5c6f`), fix diff `6939e30..07c5c6f`.

### Evidence I relied on

- None of the quest's jobs at 07c5c6f had run: A1 261223-230656-33f1b0, -230700-d15af1, -230704-094a3a,
  fails-without -230710-bf04ae, suite -230844-127ee9, fuzz -230824-c702d7, cost -230431-923c21 and the mutant
  jobs were all queued. I relied on none of them; CI was running.
- The correctness re-review's R1 model and escape cases (reviews/msgpack-map-blocks-correctness.md) as the starting
  point for my model.

### What I checked myself

Probes under `.scratch/xapiand/review-msgpack-map-blocks-design-r3/` in the home checkout: `run.sh` (probe_d.cc,
built for head 07c5c6f, h0 6939e30 and main 38e58a0 under ASan+UBSan, plus -O2 head/main for costs; 200 seeds) and
`run_e.sh` (probe_e.cc). Run locally under `quiet light` (log `run1.log` there; outputs in the msgpack worktree's
`.scratch/review-design-r3/`). Rerun at a fix head with `JOB_SRC=<checkout> run.sh OUT 200`.

1. **Last-owner stores** (`root_last`, `held_last`, `element_last`). A body stored into an emptied place of its own
   tree, the place's old value dropped first, so the stored handle is the only owner of the place's tree. Head:
   heap-use-after-free at msgpack_ctor.h:254 (`_const_body = _body.get()`), the place freed by `~Body` from :253,
   in all three. h0 and main: `x.y = 2`, PASS (both keep a cycle: a leak, no crash).
2. **Copy semantics** (`copy_values`, `ref_follow`). `std::swap(m.a.x, m.a.y)` then `std::swap(m.a, m.b)`: head
   reads `b = {x:1, y:2}`, h0 and main read `{x:2, y:1}`. A `MsgPack&` into `m.a` taken before
   `m.b = std::move(m.a)` (a sibling's emptied place): a write of 7 through it reads `m.b.x = 1` on head, 7 on h0
   and main.
3. **Cost** (-O2, one run each, local and unisolated, so the orders of magnitude matter, not the digits):
   - `std::swap` of two sibling entries: 10 / 1,000 / 10,000 keys each, head 7 allocations and 7.8 us / 175 us /
     3.4 ms, main 0 allocations and 2.8 us / 0.5 us / 1.4 us.
   - Reversing an array of 1,000 indexed 100-key maps by `std::swap`: head 11,000 allocations, 8.06 ms. Main 0
     allocations, 16 us. Array elements are bodies of their own, so this is `_owned_by`'s walk of each stored
     subtree, which h0 skipped (`if (!b || !b->_home) return b;`).
4. **Cycle model** (`model SEED`): R1's model plus cycle-closing stores. These are an ancestor stored into its
   descendant's emptied place, `std::swap` of an ancestor with its descendant, the root stored into its own tree,
   a pool part stored into its own tree, a tree part stored into a pool part, and swaps between the tree and pool
   parts. After the root goes, each part is read through its handles, and the live `operator new` count must
   return to its baseline. Results:
   - `keep` mode (the place's old value pooled): 74 of 200 seeds clean.
   - `last` mode (the old value dropped half the time): 4 of 200 clean.
   - Every clean seed ends with 0 live allocations, and none of the 400 runs fails on a leak alone.
   - 317 failures are heap-use-after-free, all at msgpack_ctor.h:254: 291 in root-into-own-tree, 18 pool part into
     its own tree, 6 ancestor into descendant, 1 `std::swap(ancestor, descendant)`, plus 1 SEGV in a memmove under
     `put`.
   - 5 are UBSan at msgpack_modify.h:378, a put over a stored body's key. That is N6 (main's; the journal's hunt
     row).
   - Main: 0 clean, 37 leak only, 163 crash by its own stale reads.
5. **Other non-owning pointers** (question 1), read against the code:
   - `Away` now has only `hold` (msgpack_class.h:976-985).
   - `_store` makes a use-count-0 alias only for the handle's own place (:1295-1297).
   - `_leave`'s catch alias holds the head.
   - `Away::block` and `_home` are raw, but the head they hold keeps them alive through `next`.
   - `_parent` is weak, and the anchor owns nothing.
   - The reclaim list holds slot numbers, pushed at `away` 0.
   - A held part whose `_obj` is in a view parent's own entries (O7) reads correctly after the parent goes, on
     head and main (`run_e.sh`: `held b.x = 1`, no ASan report).
   - I found no dangling non-owning pointer beyond H1.

### Findings

| ID | Blocking | Kind | Introduced | Finding | Evidence | Fix | Class | Regression |
|---|---|---|---|---|---|---|---|---|
| H1 | yes | defect | this branch | `_store` copies when the stored body owns the place, then releases the body (msgpack_ctor.h:253). When that body was the place's last owner, the release frees the place itself. `operator=` then writes `_const_body` into freed memory (:254), and every reference to the place dangles. Reached by a body of its own (a root, an array element, a stored part) or a held part whose chain has no other owner, stored into an emptied place of its own tree, and by `std::swap` of such a body with its descendant. h0 and main keep a cycle there (a leak), never a use-after-free. | probe_d `root_last`, `held_last`, `element_last` (ASan heap-use-after-free at msgpack_ctor.h:254; h0 and main PASS); model: 317 of 322 failing runs at that line; msgpack_class.h:1299-1303; the test "a root stored into its own subtree" (test/map_ownership.h:193) passes only because `hx` holds the block | A design call for the lead. Options: 1. Where the place lives only through `b`, store `b` (main's cycle, h0's rule 5 as the documented limit). 2. Keep `b`'s tree alive past the store some other bounded way. Either way, `operator=` must not touch `this` after a release that can free it. Tests (balanced, ASan): the three probe cases, and `std::swap` of a root with its child. Probe: `run.sh` model clean in both modes for 200 seeds, 0 live allocations. | a store makes no cycle and frees nothing it stores into | this round (07c5c6f) |
| H2 | yes | defect | this branch | The copy changes values on paths where main has no cycle. It copies the source's bytes (`make_shared<Body>(*b->_obj)`, msgpack_class.h:1300), and a block body "owns its whole chain" (:1332-1336), so every store into a sibling's emptied place copies (`std::swap` of two entries included). It loses what handles read in the source (stores into its emptied places), and later writes through references into the source no longer reach the place. Main and h0 keep the body itself. The doc's Limits call this a limit, but it diverges from main where main is correct, so it is not a narrowing the owner chose. | probe_d `copy_values` (head `{x:1,y:2}`, main and h0 `{x:2,y:1}`), `ref_follow` (head 1, main and h0 7); the in-suite model (test/map_ownership.h:410-501) reads only `serialize()`, which does not see handle stores, and has no prefix swaps or ancestor stores, so it cannot see this | Options: 1. A copy that reads through the handles (each stored body copied as reads see it), with references into the source documented. 2. Copy only where a hold would really cycle (the place reached through `b`'s count), and hold sibling stores. 3. An owner decision in PLAN.md that keeps it as a limit. Test: `copy_values` and `ref_follow` checked against main's values, and the suite model reading through handles. | a store keeps the value reads see | this round (07c5c6f) |
| H3 | no | gap | this branch | Cost: a store now costs a walk of everything the stored body owns, and a deep copy where it owns the place. A sibling swap of 10,000-key entries costs 3.4 ms and 7 allocations, against main's 1.4 us and 0. Reversing 1,000 indexed maps costs 8.06 ms and 11,000 allocations, against 16 us and 0: the walk of bodies of their own is new this round. This is off Xapiand's path (earlier rounds' greps: no moves out of entries or elements), and A3's rows do not see it. | probe_d `swap_cost`, `reverse_cost` (-O2, local) | Report it beside the ruling's 1.5x rows; consider skipping the walk when `b` is a body of its own with `use_count()` above 1 and no handles out, or bound it | store cost | this round |
| H5 | yes | gap | this branch | Model seed 44 (`keep` mode) ends in a SEGV inside `serialize`'s pack (a memmove), right after a `put` at `/c` (op4) whose key may already exist at a place holding a stored body. Not root-caused. It looks like N6 (main's put over a stored body's key writes `kv[_pos]` of another map), but main cannot attribute it: main crashes first in 163 of 200 seeds. | probe_d `model 44`, log `head/model_keep_44.log` | Rerun the seed at the fix head with op4 drawing fresh keys, as the suite model does. If it still fails, root-cause it; if it passes, it is N6's row. | unattributed probe failure | "" |
| H4 | no | nit | this branch | The rule table names a test "churn of a long-lived map" (rule 9), but the suite's names are "churn, a child held at its entry's erase" and the two beside it (test/map_ownership.h:112). Rule 4's and 5's tests have no last-owner case (H1). | docs/mechanisms/map-blocks.md:59; test/map_ownership.h:112, :193 | Name the tests as the suite does, and add H1's cases to rule 4's row | docs | "" |

### Answers

1. **No alias that owns nothing.** Yes: every `Away` holds, and the only use-count-0 alias left is a handle in its
   own place (msgpack_class.h:1295-1297). I found no other non-owning pointer, index or position into another
   chain's block that a move, erase, swap or growth leaves dangling (checked item 5 above).
2. **No cycle.** As a walk of ownership edges, `_owned_by` is complete: `_key`, elements, a body's chain, every
   non-FREE slot's bodies and handles, and each held chain. It also catches a cycle closed later by a store or a
   `std::swap`, because the second store walks through the first hold (the model's two-chain stores and swaps).
   No clean seed leaks. But the mechanism that avoids the cycle, a copy followed by a release, frees the place when
   the source was its last owner (H1). Only 78 of 400 model runs got past it, so the model's coverage of the rest
   is partial until H1 is fixed.
3. **The copy.** It does not keep main's semantics: values lost and writes through references cut (H2). Positions
   are main's (`_pos` copied, N6 still main's). Its cost is O(size of the stored tree) per store, unbounded against
   main's O(1) (H3), and off Xapiand's path.
4. **Table, tests and mutants.** The new mutants match their sites and their rules (`inside-holds`,
   `walk-skips-holds`, `root-skips-walk`, `inside-links`). Whether each dies on a CHECK line is in the queued mutant
   jobs, which had not run. The table misses H1's case, and the suite model cannot see H2 (H4).

### Not run

- The quest's evidence jobs (all queued): A1, ASan, TSan, fails-without, suite, fuzz, cost and the 14 mutants. The
  next round reads each mutant's log for a CHECK line.
- The cycle model past H1: at the fix head, `run.sh` must have 200 of 200 seeds clean in both `keep` and `last`
  modes, with 0 live allocations.
- No isolated (strict) timing. H3's numbers come from one local run each.
- Seed 44's SEGV is not reduced (H5).
- Converge: H1 and H2 are holes in the new store mechanism, not in "in-block links own nothing", which the ruling
  ended. The ownership mechanism has now had a fifth CHANGES, so under V5 this goes to the owner.
