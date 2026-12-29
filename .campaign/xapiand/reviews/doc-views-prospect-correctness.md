# doc-views-prospect review: correctness

Commit: 89fa94c
Verdict: CHANGES
Date: 2026-12-24

## Evidence I relied on

- A1: 261224-224500-fcfec5 (macOS ASan+UBSan: document_views, counted_apply, merge_positions) and
  261224-224505-f3f006 (Release). Fails-without: hooks-in-place 261224-224519-63f7db, which fails on
  the test's own check that the caller's encoding is unchanged, and key-view 261224-224522-53a192
  (see N2). `campaign status` reports all four mutants as stale at 89fa94c because the fixtures
  changed. They must be resubmitted at the fixed head.
- A2: 261224-224507-690127, with decode-copies-terms 261224-224526-782add as its fails-without.
- A3: 261224-224510-1fb78d at the head, and base digest 261224-224533-5040ad at
  proof/doc-views-prospect/base-digest (prospect:dac374e). That job runs other code by design: it
  is the base plus the test. Fails-without: per-posting-positions 261224-224529-2a3269.
- A4: suite 261224-224535-ce0838 (Release, macOS) and TSan 261224-224502-d7d8ee. The TSan job built
  only document_views, background_merge and merge, not counted_apply or merge_positions.
- GitHub CI run 51726547320 at 89fa94cfc59f (headSha checked) is red. linux-asan-ubsan fails 2 of
  65 tests and linux-tsan fails to build. freebsd, both macOS jobs, both linux-x86_64 builds and
  linux-arm64-gcc are green. The journal's "CI ASan suite on the pushed branch" therefore does not
  hold at this head.

## What I checked myself

Scratch directory: prospect-wt/xapiand/doc-views-prospect/.scratch/xapiand/review-doc-views-prospect/.
It holds `ci-failed.log` (the failed steps of CI run 51726547320) and `gold/` (the base and head
fixtures, extracted to compare them byte by byte). I ran no probe job: the CI run already shows
each defect.

1. **Lifetimes.** Nothing prospect keeps outlives apply, apart from the defect in F1.
   - Inverting path, one flush thread. strata's `pending_docs_` is used and cleared inside apply:
     strata index_buffer.hh:288-315 and index_apply.hh:137, as strata's review already showed.
   - `inverting_buffer::add` (inverter.hh:25-39) feeds `tuple_buffer::add`, which copies what it keeps:
     - texts into its arena (tuple_buffer.hh:266);
     - terms (:297) and positions (:299);
     - the key (:306) and the stored record (:309).
   - `keep_values` appends the value bytes to `value_bytes_` (inverter.hh:101-105).
   - `terms_in_` and `texts_in_` keep dangling views until the next add, but only `clear()` touches
     them.
   - Whole-record path, more than one flush thread. `push_record` copies the document's views
     (strata index_apply.hh:313), runs the hooks (:314-320), then `keep_whole` encodes the copy and
     decodes it into `buffer::kept` (:323, :338-351). All of this happens synchronously, before
     `push_record` returns.
   - `records()` copies positions into a vector (reader.hh:1784). The codec's
     `encode_part`/`decode_part` produce views of strata's encoding only.
   - `document_views_test` covers both paths with batches of 1 to 3 operations, rejected
     transactions, refreshes, commits and force_merge. It poisons and frees each transaction.
2. **The hooks' scratch.** The order is correct today. `headers()` (reader.hh:555-563) copies the
   headers on the first hook and reuses them on the second, and strata calls `buffered` then
   `resolve` on one part, back to back.
   - The hooks are called only from `push_record` (strata index_apply.hh:315, :318; grep over
     strata:159c2ff6). They call no user code, and nothing in `push_record` suspends.
   - So a hook cannot run during another hook, two indexes on one thread run one after the other,
     and no coroutine can move threads between the copy and the encode.
   - An exception thrown after the hooks leaves stale headers in the scratch. The next `assign`
     overwrites them without reading them.
   - Size: the scratch grows to the widest document's field count and never shrinks (N3).
3. **The merge's positions buffer.**
   - The buffer is cleared per term (merge.hh:68) and keeps its capacity across terms and inputs.
   - Each posting's (at, count) is taken before `append` (merge.hh:77-79), and the postings are read
     back through `subspan` after the sort (:101). Indices stay valid when the buffer grows.
   - `append` (reader.hh:1613) checks the count against `max_count_` and the stream limit in
     `locate` (:1650) before it resizes, so a corrupt count throws rather than allocating.
   - Postings with more positions than the buffer holds just grow it. The memory charge counts both
     capacities (merge.hh:85).
   - Identity with base: `cmp -l` of all 11 `.sx` goldens shows differences only at bytes 8 and
     12-15, the strata prefix's version and its CRC. That includes the merge outputs merge-two,
     merge-deletes and values-merge.
   - `fixtures` passes on linux-asan-ubsan, so the head's merges reproduce those bytes. This
     confirms 5040ad independently.
4. **The C17 fixtures check.**
   - A byte change without any bump is still caught: every normal run compares each golden byte for
     byte (fixtures_test.cc:34-47).
   - A segments bump already licensed any `.sx` change before this branch, by design.
   - The new clause (fixtures_test.cc:380-381) also licenses any change to the files family whenever
     the segments version moves. That widens the gap (N1).
   - This re-pin is clean. manifest-log.bin differs only at bytes 129-132 (its CRC) and 161 and 166
     (the segments version, 0x8D to 0x8E).
5. **Document builders.**
   - `owned_document::view` (owned_document.hh:80-106) copies every byte and array into the
     transaction's storage. `view_storage::take<T>` value-initializes its arrays (strata
     reader.hh:146-151), so tool builders that set only some members get defaults.
   - Tools, read by eye: prospect_engine.cc's `fill_document`/`key_of` put all bytes in `t.storage`
     and clear it only after apply. parity_terms.cc and `fields_index` view `docs`, which outlives
     the batch.
   - Linux CI ASan passes 63 of 65 tests, including every changed builder except `fields`. `fields`
     stopped at its first apply (F1), so its later cases have not run under ASan yet.

## Findings

| ID | Blocking | Kind | Introduced | Where | Finding | Evidence | Fix | Class | Regression |
|---|---|---|---|---|---|---|---|---|---|
| F1 | yes | defect | this branch | include/prospect/tuple_buffer.hh:297 | `std::memcpy(at, in.term.data(), in.term.size())` is called with a null source for an empty term view. `view_storage::copy("")` returns `{}` (strata reader.hh:154-155), and so does a default `string_view`. The empty term is a valid term (reader.hh:205). This is UB: glibc declares memcpy nonnull. It was unreachable while `term_entry::term` was a `std::string`. | CI 51726547320, linux-asan-ubsan job 159905591844: `fields` fails with `tuple_buffer.hh:297:20: runtime error: null pointer passed as argument 2`, from fields_test.cc:100 `term("")` through `kept(d)`. | Guard the copy as the text copy at :266 already is (`if (!in.term.empty())`). Add a document_views or fields case with a default-constructed empty term; linux-asan-ubsan `fields` then serves as the fails-without. | views may carry null data | |
| F2 | yes | defect | this branch | test/count_new.hh:28-39 | The counting harness replaces plain and aligned `operator new`/`delete` but not the `std::nothrow_t` forms. libstdc++'s `get_temporary_buffer` (`std::stable_sort` in strata `section_sink::finish`) allocates with ASan's nothrow new and frees through the replaced `delete`, which calls `free`. macOS ASan does not detect alloc-dealloc mismatches by default, which is why fcfec5 passed. | CI job 159905591844: `merge_positions` fails with `AddressSanitizer: alloc-dealloc-mismatch (operator new vs free)`, merge_positions_test.cc:57 through section_io.hh:332. | Count allocations without replacing `operator new` under sanitizers (`__sanitizer_install_malloc_and_free_hooks`, per review.md's traps), or replace every form including nothrow. linux-asan-ubsan `merge_positions` is the fails-without. | allocation counting under sanitizers | |
| F3 | yes | defect | this branch | test/count_new.hh:28-39; CMakeLists.txt:115-120 | clang TSan links its runtime's `operator new`/`delete` whole, so the test's replacements are duplicate definitions and `counted_apply_test` fails to link. The linux-tsan build fails, so none of the TSan suite runs at this head. d7d8ee never built this target. | CI job 159905591877: `count_new.hh:28: multiple definition of operator new(unsigned long) ... libclang_rt.tsan_cxx`, then `ninja: build stopped`. | The same fix as F2 (malloc hooks under sanitizers), or leave the counted tests out of TSan builds. linux-tsan building and passing is the check. | allocation counting under sanitizers | |
| N1 | no | gap | this branch | test/fixtures_test.cc:380-381 | When the segments version moves, C17 now accepts any change to the files family (the manifest log), not only the version bytes and CRC the bump explains. A files-format change that lands with a strata pin bumping segments would pass C17 without a `files::pre_freeze` bump. This re-pin was clean (cmp in check 4). | file:line; `cmp -l` of base and head manifest-log.bin | Narrow the license: hash the manifest log with its segments-version bytes and CRC masked, or record that hash in pre_freeze.txt. | fixture bump discipline | |
| N2 | no | gap | this branch | job 261224-224522-53a192 | The key-view mutant ran in Release. There, a read of freed key bytes is UB, and the run happened to end in strata's `digest: key invariant` abort (exit 134). Whether such an abort happens depends on how the allocator reuses memory. The test's catch is designed to be ASan, as its header and A1 say. All four mutants run in Release. | `campaign job show` of 53a192, 63f7db: `-DCMAKE_BUILD_TYPE=Release` | When resubmitting the stale mutants, run them in the ASan build. ASan's heap-use-after-free report is then the catch for key-view. | fails-without strength | |
| N3 | no | nit | this branch | include/prospect/reader.hh:555-563 | The thread_local `scratch` never shrinks. It keeps the widest document's field count times about 72 bytes per applying thread for the thread's life, and its stale entries hold dangling views (never read). strata trims its `kept_encoding_` past 256 KiB (strata index_apply.hh:344). | file:line | Optional: trim past a bound, as strata does. | scratch bounds | |

## Not run

- No probe jobs. Each blocking finding comes from CI run 51726547320's logs.
- A key-view mutant under ASan (N2).
- fields_test's cases past line 100 under ASan. They are blocked by F1 and run once F1 is fixed.
- Fuzz replays under ASan.
- A logged index replaying decoded commands under poisoning. This is strata's side, covered by
  doc-views-strata.
- The tools (prospect_engine, parity_terms) were read, not run.
