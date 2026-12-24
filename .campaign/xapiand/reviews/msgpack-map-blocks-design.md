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
