# prospect-merge-positions review: correctness

Commit: prospect:de44b6611e06900397ea9f93739e370f1550ab64
Verdict: APPROVE
Date: 2026-12-25

The quest branch head is now prospect:00012a9, a docs-only commit on top of de44b66
(docs/mechanisms/document-views.md now points at merge-positions.md). Its code is the same as
de44b66's.

## Evidence I relied on

- 261225-140404-f7880a (head, Release): `digest` 149,644 bytes, fnv1a abf5d2d36808143c (the
  pin taken at prospect:4e676ab, before the flat buffer); `reuse` 20,184 bytes, 6a7b33e3561fbcb5;
  `counted`; `terms` +48 allocations for 55,729 input terms.
- 261225-140407-aa384a (proof aa7fe5d = parent 0113374 plus only test/merge_positions_test.cc,
  single parent, checked with `git diff --stat`): the same two digests. The bytes are unchanged
  (A2).
- 261225-140401-0896d7 (same proof commit): `terms` +51,616, which fails the bound. The bound is
  load-bearing (A1).
- 261225-140413-235399 (mutant b99922e, whose only change reads count + 1 past a posting's
  (offset, count)): `digest` and `reuse` both fail. 261225-140417-eb0523 (mutant 536bdaa, whose
  only change is that `open` keeps `decoded_block_`): `reuse` fails while `digest` passes. I
  checked both mutants with `git diff de44b66 <mutant>`; each has the single change described (A3).
- 261225-140410-b357c9: the merge_positions, merge, background_merge, multi_phrase,
  phrase_expansion, postings and segment tests pass under ASan+UBSan at de44b66.
- 261225-140423-755e2a: build-test passes, 64 of 64 tests.

## What I checked myself

1. **Buffer lifetime and growth** (merge.hh:70-110). `positions` and `postings` are cleared at the
   start of every term (merge.hh:70-71). A posting keeps `at` (an offset) and `count`, never a
   pointer. `append` (reader.hh:1627-1634) resizes the buffer first and only then takes
   `out.data() + at`, so the positions of a posting that grows the buffer go to the new storage.
   The spans `subspan(p.at, p.count)` are read only after every append for the term and after
   the sort. `tp.positions` holds copied deltas. ASan job b357c9 covers this path.
2. **`open` resets every state member** (reader.hh:1571-1606). The cursors and caches are reset:
   `tail_p_`, `count_tail_`, `tail_values_`, `decoded_counts_`, `decoded_block_`,
   `decoded_offset_`, `none_` and `seg_`. These members are reassigned on every with-positions
   open: `end_`, `blocks_`, `tail_`, `full_blocks_`, `blocks_bytes_` and `max_count_`.
   `count_blocks_` and `count_blocks_bytes_` are assigned only when `!counts_are_wdf`, and are
   read only then.
   - The contributor's reset sweep had no mutant for `none_`, so I ran one: probe
     **261225-143417-ca0668**, script
     `.scratch/xapiand/review-prospect-merge-positions-correctness/mutant-none-reset.sh`. It
     drops `none_ = false;` from `open`, then runs the full ctest in a fresh checkout. The suite
     kills it: `merge` fails at merge_test.cc:117 (`merged == direct`; seed 13: merged 10,460
     bytes, direct 10,468), and also at :149, :174 and :200. merge_test's oracle (merge bytes
     equal a direct flush, more than 3 sources, deletes, every 7th posting with no positions)
     covers the switch from a term with no positions to one with positions inside one input.
   - The constructor now calls `open` on members that already hold their default values. Every
     other caller still builds one reader per use, so its behavior is unchanged.
3. **Callers of `positions_reader`.** I grepped include/, test/, Xapiand src/ and strata.
   - Only merge.hh calls `open`.
   - The query paths construct their own readers and never reopen them: search.hh:1368,
     operators.hh:429, and `records` at reader.hh:1768 and :1822.
   - Their `read(it)` span contract (valid until the next read) is untouched, and the merge
     uses only `append`, which keeps no view of the buffer.
   - Xapiand src and strata have no direct callers.
   - Readers outlive no segment: `in[s]` lives for the whole merge, and a reader that holds an
     old term's pointers for input s is reopened before it is used again.
4. **Edge inputs.**
   - A term with no positions: the `none_` path, killed by merge_test as shown in item 2.
   - A term whose postings are all deleted: the reader is opened and the term is skipped
     (`postings.empty()`, merge.hh:84). The deletes in `digest` and `reuse` exercise it.
   - A term in one input only: the `c<docid>` terms in `reuse`, and the rare terms in `terms`.
   - Many inputs: merge_test merges more than 3 sources against the direct-flush oracle.
5. **Is the A1 bound per term?** Yes. The `terms` cell bounds positions' extra allocations below
   one per 64 input terms; the parent's 0.93 per term fails it. With about 1.08 postings per
   term, a per-posting allocation would also fail. `counted` separately bounds the whole merge's
   allocations below one per 20 postings when there are four times the postings.
6. **Can the digests catch a reorder?** Yes. The `digest` pin predates the flat buffer, and its
   corpus has positions on most postings, wdf up to 300 (full blocks) and deletes. The
   past-count mutant moves both digests. merge_test's oracle also compares the merged bytes
   byte for byte against a fresh flush, including a shuffled merge order.

## Findings

| ID | Blocking | Kind | Introduced | Finding | Evidence | Fix | Class | Regression |
|---|---|---|---|---|---|---|---|---|
| N1 | no | nit | this branch | Only merge_test catches the `none_` reset. The contributor's sweep and merge_positions_test's `reuse` cell (block_segment has no term without positions) do not cover it. A term without positions in `block_segment` would put it under the quest's own test. | probe 261225-143417-ca0668; test/merge_positions_test.cc:67-90 | optional | reader reopen resets every cache | "" |
| N2 | no | nit | this branch | The merge's readers, one `std::optional<positions_reader>` per input, each hold counts_buf_ and block_buf_ inline, about 1 KiB plus the tails. They live for the whole merge and are not charged to `m.memory`, so their size grows with fan-in. Before this change one reader at a time was on the stack. The cost is small at realistic fan-in. | include/prospect/merge.hh:52; reader.hh:1794-1798 | none needed; or charge `in.size() * sizeof(positions_reader)` | merge memory accounting | "" |

## Not run

- TSan and the Linux, FreeBSD and arm64 platforms belong to CI. The A4 [ci] run 51840645826 at
  de44b66 was still running when I started, and I did not verify it.
- No mutants for `end_`, `blocks_`, `tail_`, `full_blocks_`, `blocks_bytes_`, `max_count_` or
  `count_blocks_`: I argued from reading that every with-positions open reassigns them, or that
  they are read only where they are assigned.
- No measurement in Xapiand of the indexing-allocations S6 numbers. That needs Xapiand's pin
  bump to the landed commit.
