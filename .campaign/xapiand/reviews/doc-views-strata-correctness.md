# doc-views-strata review: correctness

Commit: 159c2ff6
Verdict: APPROVE
Date: 2026-12-24

## Evidence I relied on

- A1 261224-160932-679bf5 (ASan whole_records_keep_their_bytes) and its fails-without
  261224-160936-5831b5 at strata:15e7b6d6. The mutant makes `keep_whole` return the caller's
  document, which reverts the copy into `buffer::kept`.
- A2 261224-160942-a44485 and its fails-without 261224-160946-7f8d4a at strata:feb14272. The mutant
  decodes a chunk run from a temporary.
- A3 261224-160950-773e94 and its fails-without 261224-160955-fc8548 at strata:9c0f671b. The mutant
  uses a fresh transaction on every attempt.
- Suite 261224-164531-bb7a05, ASan fuzz on all five targets 261224-173037-9ff6e6, TSan on the group
  tests 261224-175612-c6ba46, and the bench builds 261224-161018-a297c6.
- GitHub CI run 51675772138 at strata:159c2ff6 (headSha checked). linux-asan-ubsan, linux-tsan 1/2
  and 2/2, both linux gcc and clang builds, linux-arm64, freebsd and macos-arm64 passed the whole
  suite. macos-x86_64 was cancelled, which is why the tool reports this CI run as cancelled.
- The tests compare values, not counts. A1 compares the flush builder's stored bytes and marks
  (`seen`) against the expected map, and compares the digests. A2 compares the digest, the metadata
  and `contents()`. A3 compares the encoded transaction of every retried entry.

## What I checked myself

Scripts are in strata-wt/xapiand/doc-views-strata/.scratch/xapiand/review-doc-views-strata/.
`probe.sh` and `probe_reject.sh` build the probe in a tree of their own under $JOB_OUT, so the
slot's build directories are not touched.

- 261224-194633-a87993 (TSan, the slot's build-tsan): `write_buffer_test
  whole_records_keep_their_bytes` (two flush threads read kept-backed whole records),
  `standalone_turn_log_test views`, and all of `write_buffer_reads_test`. It passed with no TSan
  report.
- `probe_live_whole.cc`: three live-reader threads read whole records (1100 to 5000 bytes, past a
  lane chunk) and inline ones. Meanwhile the writer applies documents whose bytes are spoiled and
  freed after every apply. Every fifth transaction is rejected beside the readers, so the rejected
  whole records stay in `kept`. Flushes run with `flush_threads = 2` and `flush_min_docs = 4`
  (15 refreshes plus flushes inside apply). Each value read must rebuild exactly from its own header.
  - Passed under TSan (261224-195008-95aa42): 54226 reads, 0 wrong, 0 missing.
  - Passed under ASan (261224-195032-4fa4a7): 45681 reads, 0 wrong.
  - Fails at the A1 mutant strata:15e7b6d6 (261224-194638-76d0cb): heap-use-after-free in
    `freeze` → `newest` at index_flush.hh:100. So the probe does see the borrowing mechanism.
  - Jobs 261224-194634-8ecbdd and 261224-194636-e3828d failed because my probe did not compile
    (`keys` was ambiguous with `strata::keys`). That was fixed and the probe resubmitted; these two
    say nothing about the branch.
- `probe_reject_whole.cc` (ASan, no readers, 261224-194744-d7431b): a rejected transaction's whole
  records are cut and `kept` is truncated to the mark (index_apply.hh:242). The next transaction
  reuses those bytes. Every accepted key is read back after every apply and after each flush.
  Result: 400 accepted, 200 rejected, 0 mismatches.

Code read for questions 1-3. For each borrower, this is what keeps its source alive.

- **Whole record.** Its `document` lies in the lane, with views into `buffer::kept`
  (index_apply.hh:340-351). `kept` is a member of `buffer` (index.hh:2122), so it has exactly the
  lane's lifetime: `wb_` and `frozen_` hold the buffer by shared_ptr, and readers keep the buffer
  alive. Only the active buffer's writer takes from `kept`. A frozen buffer's `kept` is never
  written, so the flush threads (index_flush.hh:613-627) only read it.
  - `take` never moves a block. It may reallocate only the `blocks_` vector, which readers never
    touch (reader.hh:488-507).
  - Rollback truncates `kept` only when no reader could be reading (`!(pub_ && live_reads())`,
    index_apply.hh:239-243). The probes above cover both branches.
- **Inline record.** `materialize()` returns views into the lane (index.hh:2025-2031). Its only
  caller, the digest (index_read.hh:66), uses them inside the call. Every public read returns a copy
  (`get` → `std::optional<std::string>`).
- **Inverter.** `pending_docs_` views the transaction (index.hh:1965-1968). It is used and cleared
  inside `apply`: `invert_pending` (index_buffer.hh:288-312) or `abandon` (index_apply.hh:137),
  and `freeze` asserts it is empty (index_flush.hh:92). Copying what the inverter keeps is the
  inverter's job: strata's test inverter does copy (whole_records.hh:37). prospect's does not yet,
  per the journal's Q3, and that is doc-views-prospect's to fix.
- **Group `tx_`.** Only the chore touches it: `apply_entry` is called only from `range_work::run`
  (group.hh:768). When the chore stops, `tx_` is moved out under `mu_` (group.hh:1063) and freed as a
  chore-frame local, which never touches the group. The index keeps no view of `tx_` after
  `apply` returns, on any verdict:
  - A stage-1 throw goes through `abandon`.
  - `flush_owed`, `drain_owed` and `map_owed` return before stage 1.
  - Each retry runs `tx_.clear()` and refills from the unchanged `state_` (group.hh:1138-1140).
- **placement::root.** Its `decoded_` (root.hh:81) outlives the views until the next entry's
  `transaction`. That call comes after `tx_.clear()`, and only from the one chore.
  - A corrupt command leaves `decoded_` stale. The operation it builds then has an empty key and no
    view.
- **Replay.** A batch's commands are views into `r.payload` of the caller's records vector. A chunk
  run's views point into `whole`, which lives until the end of that loop iteration
  (index_turns.hh:181-195). `decode` clears `t` before filling it, so stale views are never read.
- **Moved-from `view_storage`.** It has its marks reset and holds no blocks (reader.hh:471-485).
  `tx_` is replaced by a fresh `{}`, never left moved-from.
- **Meta.** `undo_step::key` and `meta_` copy the key and value (index_apply.hh:450-463).

## Findings

| ID | Blocking | Kind | Introduced | Finding | Evidence | Fix | Class | Regression |
|---|---|---|---|---|---|---|---|---|
| N1 | no | nit | this branch | `fills.one` ("every fill is the group's one transaction") cannot fail: `&t` is always `&tx_`, a member whose address survives `std::exchange(tx_, {})` and the A3 mutant's `tx_ = transaction{}` alike. A3 is caught by `refill_news` instead. | test/group/build_wait_test.cc :417 | Drop the check, or check something a mutant can change | test checks values | "" |
| N2 | no | nit | this branch | The kv helpers' `kept()` arena lives for the whole process. Suite tests built on it can no longer catch a buffer that keeps a caller's view; only A1 and A2 (`lent`) and these probes can. | test/kv_test.hh:43-49, test/prospect_parallel_ingest.cc:58-63 | None needed; worth noting in document-views.md's Tests section | borrowing rule coverage | "" |
| N3 | no | nit | this branch | An idle root group still holds its last decoded command (`decoded_`), and `decode_command` allocates on every entry. There is one root group per cluster, so this is bounded. | include/strata/placement/root.hh:51,81 | Optional: clear `decoded_` when the hook answers, or accept as is | idle footprint | "" |
| N4 | no | nit | this branch | Two gaps in the buffer's charge. The open block's untaken tail is never charged: up to 16 KiB for each buffer that holds a whole record (ruled R4). And if `keep_whole` throws after `kept.copy` while live readers are present, the copied bytes stay in `kept` and are never added to `b.bytes`. That needs a bad_alloc, so it is negligible. | index_apply.hh:302,333,342; rollback 239-243 | None | buffer charge | "" |
| N5 | no | gap | this branch | A4's prospect-built bench and tests do not build in this quest, as the journal says: bench/eager_open, test/group/ingest_bench, test/prospect_parallel_ingest. I read their diffs and found no view that outlives its source. Their build proof falls to doc-views-prospect. | journal "Next"; diffs read | Proven at the joint pin bump (Decisions, landing order) | A4 build coverage | "" |

## Not run

- macos-x86_64 CI (cancelled in run 51675772138).
- prospect layouts: their inverter and codec hooks belong to doc-views-prospect.
- Xapiand's RootApp (one instance per membership struct, membership_root.cc:599), which S5 adopts.
- No TSan run of the group with an index using `flush_threads = 2`: build_wait uses
  document_layout. CI's TSan suite passed the group tests at this commit.
