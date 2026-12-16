# strata-parallel-ingest review: correctness

Commit: strata:0d74c26293c1
Verdict: CHANGES
Date: 2026-12-14

APPROVE: lands as is, at this commit's code, with no blocking finding. CHANGES: lands once each
blocking finding's fix and its test pass the suite at the fixed commit; with only nits, an APPROVE.
REJECT: the approach is wrong; the quest is re-planned.

Subject: quest/xapiand/strata-parallel-ingest at strata:0d74c262 against its merge base with strata
main (strata:4fdfaa23): freeze, build and install off JC, ending in phase 3's sealed commit. Crash
ordering, refound and roll-cut are the durability lens's and are not covered here.

## Findings

| ID | Blocking | Kind | Finding | Evidence | Fix |
|---|---|---|---|---|---|
| C1 | yes | gap | **The group's build wait is reached by no test.** `rotate()` answers `wait` only when the front build runs on a worker. In a group, JC then parks its chore item: `step::build_wait`, `build_parked_` set under `mu_` only if `builds_finished` has not moved since `note_builds()`, and `build_done()` on the builder's thread clears it and kicks. The group tests run builds on `held_builds_executor`, whose builds never run on a worker: the writer claims each one, so `rotate()` never answers `wait` there. `xapiand_binding` is index-level and asserts `waits == 0`. So the park, the count re-read and the kick have no test, no mutant and no TSan run. A lost wakeup here hangs the group's JC under byte-bound ingest, which is the D4 path Xapiand takes in production. By reading the protocol is right: both sides take `mu_`, and a kick that finds `running_` set is caught by the drain loop's own `build_parked_` check. But no run shows it. | group.hh:894-911, :963-967, :1029-1031; test/group/group_catalog_borrow.hh:17-49; parallel_ingest_test.cc:740-795 | A group case on a gated executor: a worker holds the front build running while the group ingests past 2L, so the entry parks on `build_wait`; the build is then released and the entry applies, checked by value. Run it once with the release landing between the rotate's answer and the park (a hook in the gated group) and once after the park. Add it to the TSan job. Mutants: `build_done()` leaves `build_parked_` set (hangs, exit 3), and the park skips the count re-read (the interleaved case hangs). |
| C2 | yes | gap | **TSan sees only the document build, without seals.** The TSan job runs `parallel_ingest_test` and `flush_memory_test`. Their only real-thread case, `threaded`, uses a kv layout, never seals, and reads on the writer's thread. Three things are unchecked. (1) The inverting build: `flush_active` runs `b.inv->buf.flush(...)` over the frozen inverter on a worker while JC applies into the next one. That is prospect's layout, and Xapiand's ingest path. The journal lists "TSan in prospect" as owed (Next 5), and no job runs it. (2) `seal`, `settle_seal` and `commit_sealed` while workers build the sealed buffers and later ones. (3) A reader thread on published views while builds and installs run. `threaded` also does not report how many builds ran on a worker beside an apply, so its reach is unknown. | TSan 261214-145815-97cf5f at strata:705d774a (passed; the code under test is unchanged to 0d74c262 apart from 6bca446f's rename); 261214-180002-a4caef pending; parallel_ingest_test.cc:692-731; index_flush.hh:475-516; journal Next 5 | Extend `threaded`: seal at random entries and complete a few later on the work pool; add a reader thread that searches the published view; report the number of worker builds that overlapped an apply (reported, never failing). Then a TSan run of prospect's ingest tests at this strata head with builds on a work pool (prospect_integration.sh with a TSan build), for the inverting path. |
| C3 | yes | gap | **Rule 7 has no reader case, and rules 6 and 7 have no mutant.** The design's proof plan names `supersede_frozen` (the D2 case: B1's build held, B2 frozen replacing B1's keys, a search between the two installs). The test file has no such case. The design re-check took it as present. Identity's reads (`ix.get`) use the writer's live state, not a published view, so "a search sees exactly one copy" (rule 7, `build_cut_view`) is unchecked. The journal says so: "a rule 7 reader case needs an inverting layout, still owed". Rule 6's gate (`if (!wait && !seals_.empty()) return;`) can be deleted and no test fails, because no test finishes a merge between a seal and its complete. | index_publish.hh:109-137; index_commit.hh:29-48; index_merge.hh:255; design proof plan "`supersede_frozen` [D2]"; journal Next -4 "Not done here" | `supersede_frozen` on an inverting layout (prospect's, via prospect_integration, or a strata test layout): a seal and its complete between B1's and B2's installs, with a search on the published view returning one copy per key, by value. Rule 6: a merge that finishes between a seal and its complete, then the complete and the next commit equal the serial run. Mutants: the cut view replaced by `build_view()` for inverting layouts (rule 7), and the rule 6 gate removed. |
| C4 | yes | defect | **An allocation failure inside `install_built` leaves a half install, and the retry crashes.** Probe 261214-181425-ce879e fails every allocation point of a bare `commit()` over held frozen buffers that carry deferred deletes (rule 1). Points 1-121 throw unfenced and retry to the twin. At N=124 the retry dies with SIGSEGV (exit 139). Probe 261214-183927-2fe741 gives the backtraces. The failing allocation is the `landings` hash table's rehash in `landing()`, called from `install_built()` for a deferred delete, inside `flush()` inside `commit()`. By then `install_built` has subtracted `frozen_bytes_`, released the reservation, tracked the files and moved each `j.out[k]` into `segs_`. `guarded()` passes `bad_alloc` through unfenced, and the buffer is still at the front of `frozen_`. The retry's `flush()` runs `install_built` on it again and dereferences a moved-from `j.out[k]` (the crash frame is under `flush`). The same window also covers `deleted_since_.push_back`, the bit clone, the seals' `s.segs.insert` and the rename's `pending_keys`. The group fences on any throw from a chore item (group.hh:948-958), so a group's rotate is safe. A bare `commit()` or `refresh()` on an index with builds is not (the catalog's commit hook, any host). This is introduced: the deferred and landing path is new, and apply_atomic's `commit` sweep runs inline, with no deferred deletes, and passes. | probes 261214-181425-ce879e (sweep, failed 139 at N=124) and 261214-183927-2fe741 (backtraces at N=122-124); index_flush.hh:366-440, :443-472; index_apply.hh:173-183 | Make `install_built` all or nothing. Do every allocation first: build `landings`, reserve `segs_`, `deleted_since_` and each pending seal's `segs`, clone the shared bits and rebuild `pending_keys` into a temporary. Then mutate with no-throw steps. The alternative is to fence on any throw after its first change. Test: the probe's sweep as an apply_atomic durable case ("commit over held builds with deferred deletes", with and without a pending seal). Each point retries to the twin or fences. It fails without the fix (SIGSEGV at N=124). |
| N1 | no | gap | **Q1: the refresh is the right serial reference, but the design text it cites was written in the same commit.** At a covered seal the parallel run freezes at the seal's entry and writes one edit, at the bare commit. The serial run's equivalent is a flush there with no edit, then the commit. ingest_identity already compares refresh-then-commit with main byte for byte (180 streams, 261214-145746-f893a3). So the chain par = serial = main holds, and identity is not weakened. A covered seal writing an edit is caught by `files_hash(par.fs) == hb` and by the `stale-seal-written` mutant. A wrong split point would differ at the bare commit. But the reviewed design (strata:5e3e950d) did not specify the serial model at a covered seal: 705d774a added that sentence and cited it in its own commit message. One host-visible consequence is unnamed: a group checkpoint covered by a catalog commit writes no edit at its own entry, where today's group writes one. That changes manifest history and generation counts, not content. | parallel_ingest_test.cc:372-397; design :489-490 at 705d774a vs 5e3e950d; f893a3 log | Have the design lens confirm the added sentence. Name the covered checkpoint's missing edit in "What a host can observe". |
| N2 | no | nit | A sealed complete is compared as a subset (`same_at_seal`): every serial file byte for byte and no extra manifest. Extra segment or spill files on the parallel side pass until the next full commit, which catches only those still present. | parallel_ingest_test.cc:309-322 | Compare the parallel side's extra names against the outputs of the builds frozen after the seal. |
| N3 | no | nit | A run stops at its first explained difference (b6d40b4d), but verdict and read `CHECK`s do not stop it, and the 30-failure cap still counts across all 48 runs. Thirty failing runs still end the test before `post_seal_writes` and the cases after it. | parallel_ingest_test.cc:355-361, :797-806 | Run the later cases first, or count identity failures separately. |
| N4 | no | gap | Identity compares reads only for keyed runs. Keyless deletes and replaces of a frozen copy (rule 1, kept out of `segments()` by `frozen_copy`, index_read.hh:18) have no read check by value. | parallel_ingest_test.cc:367-370 | Compare `get` by docid in keyless runs. |
| N5 | no | gap | Seal-table rows with no mutant: `attributes_owed_` and the pins (reset only if unchanged since the seal), `deletes_dirty` (cleared only where the sealed dead count matches), and `unsynced` (reset on sealed segments only). D1's fix promised one mutant per sealed field. Attributes change only at `join` (index_turns.hh:125), and pins only in the one-item form, so neither can change between a group seal and its complete. `unsynced` is the durability lens's. | index_commit.hh:334-351 | Add mutants for `deletes_dirty` and `unsynced` (reset on every segment). Name the other two unreachable in the seal table. |

## Answers to the lead's questions

1. **Byte identity.** The refresh is the right reference and does not weaken identity (N1). The
   proof plan states it only since 705d774a itself (N1). Plain commits, bare commits over a seal
   and the last commit are compared whole. Sealed completes are compared as a subset (N2). A run
   stops at its first explained difference (N3).
2. **Concurrency.** By reading, the kv path is sound. A build reads only its buffer, its plan and
   `build_env`. The posted work holds the buffer and the job by `shared_ptr`, so `fb->job.reset()`
   at the install is safe. Installs publish nothing. A published view holds its buffers and
   segments. A seal takes its segments as shares, so post-seal deletes clone. `take()` hands a
   frozen buffer's segments to each seal at or after its freeze, with exactly the deferred deletes
   tagged at or below the seal's number. A reader cannot see a partial install, because no
   publication happens inside one. The unproven parts are the group's park (C1), the inverting
   build, seals under threads (C2), and rule 7's cut for readers (C3).
3. **Failure paths.** install()'s metadata (208bb6d3) was the only sealed field restored by
   replacement. The other wholesale replacements are install()'s `segs_`, `fields_` and
   `deleted_since_`. Its `commit_files()` bumps `edits_`, so any pending seal goes stale (rule 5)
   and writes nothing. `fields_` is read by length, and `segs_` by fresh ids. apply's rollback
   restores `meta_since_` tags (`prev_tag`). The retry paths are not all covered at every N:
   apply_atomic sweeps `commit` (inline) and `install`, not an install of held builds with
   deferred deletes, renames or a pending seal. The probe of that path crashes on retry (C4). `commit_sealed`'s catch, which puts the seal
   back, is not reachable from the group, because the group fences on `out.failed`.
4. **The rename.** No other public name is hidden. I checked each new member and nested type of
   `basic_index` against its public nested types (`checkout`, `segment_list`, `snapshot`,
   `reading`, `view`, `reader_handle` and the rest). Neither Xapiand nor prospect derives from
   `basic_index`, so a private member there hides nothing for hosts.
5. **Proof.** The tests check values: verdicts, docids, versions, reads, and file bytes per
   commit. 29 mutants cover rules 1-5, the seal table's main fields, failed builds and close. Rules
   6 and 7 (C3) and the group's park (C1) have none. TSan covers the kv build without seals (C2).

## Evidence I relied on

- 261214-145746-f893a3 (targeted, strata:705d774a, passed): parallel_ingest, ingest_identity,
  digest_streams vs 4fdfaa23 (80 and 180 streams), apply_atomic, group_refound_builds_*. The
  product code from 705d774a to 0d74c262 changes only by 6bca446f's rename. The rest is test,
  script and the refound case.
- 261214-145815-97cf5f (TSan, strata:705d774a, passed), for the kv path only (C2).
- 261214-145829-6d0a7a (gate, strata:705d774a, failed on `snapshot`), the cause of 6bca446f.
- Pending at the head when I wrote this: gate 261214-175957-2fe8c1 (running), targeted
  261214-180001-4c9f30, TSan 261214-180002-a4caef, prospect 261214-180001-db14f7 and the 29
  mutants. I did not read their results. The lead reads them before accepting.

## What I checked myself

- By reading at strata:0d74c262: index_flush.hh (freeze, apply_pending, run_build, await_build,
  settle_builds, drop_builds, install_built, landing), index_commit.hh (seal_state_at, seal,
  commit_sealed, edit_now, state_now, commit_files' durable step), index_checkpoint.hh install,
  index_apply.hh rollback and remove_copy, index_publish.hh build_cut_view, group.hh's chore
  loop, park, kick, checkpoint items and fence on throw; the identity test and ingest_identity.
- Probe 261214-181425-ce879e (the same as the cancelled, unstarted 261214-181027-f7b0e5,
  resubmitted at priority 2), failed with 139: `.scratch/xapiand/review-strata-parallel-ingest-correctness/`
  `install_alloc_probe.cc`, run by `run_install_alloc_probe.sh`. The script builds the probe into
  the job's checkout on its own slot. An allocation fails at every point of a bare `commit()` over
  held frozen buffers with deferred deletes and pending renames, and in a second pass with a
  pending seal. Unfenced, the retry must equal the twin: digest, reads and reopen. The first pass
  crashed at N=124, so the sealed pass never ran.
- Probe 261214-183927-2fe741 (`run_install_alloc_probe_at.sh`, `PROBE_POINTS` default 124 122 123)
  printed the backtraces of the failing allocation and of the retry's crash (C4). Rerun both on a
  fix: the sweep must pass, and the sealed pass must run.

## Not run

- The inverting path: I did not build or run prospect.
- The group's park (C1): reviewed by reading only.
- Crash ordering, refound and roll-cut (the durability lens).
- Session: launched as a subagent of the lead, not its own titled session.

## Re-check

Commit: strata:3e1fd3c2408f
Verdict: APPROVE
Date: 2026-12-15

Subject: round 10, strata:0d74c262..3e1fd3c2 (c44b906b C4, adfec3bd N1, a8256404 prospect build,
755da92d seeds, e8353cc9 tests and C5, 3e1fd3c2 the state table). Every blocking finding of the
first review closes, and the C5 fix is right on every path that drops builds. The diff has no new
defect. The confirming probe 261215-020558-95b8be passed (below).

| ID | Blocking | Kind | Finding | Evidence | Fix |
|---|---|---|---|---|---|
| C1 | closed | gap | **The group's build wait now has a test, two mutants and a TSan run.** `group_build_wait` runs a lone voter whose builds go to one worker thread. The worker's first build blocks in its create, so `rotate()` answers wait and the item parks. Each case checks every write accepted and every key's last write at its version, by value. kick-lost kills after-park (3 of 22 accepted, close hangs) and checkpoint. park-no-reread kills before-park (3 of 22) and leaves after-park passing, so each case reaches its own half of the protocol. The hook does not change production behavior. It is under `#ifdef STRATA_GROUP_TEST_HOOKS`, which only `group_build_wait_test` defines. `strata::group` is an INTERFACE (header-only) library, so no other TU compiles `drain()` with or without it. The builder bumps `finished` before it calls the notifier (index_flush.hh:241-243), which is the order the park's re-read needs. | build_wait_test.cc; group.hh:43-46, :967-974; CMakeLists.txt:244-250; kick-lost 261214-222709-e49e13, park-no-reread 261214-222716-f69aa3 (FAIL lines); TSan 261214-222259-d98388 (all three cases, no report) | - |
| C2 | closed | gap | **Seals under threads and the inverting build are under TSan.** `threaded_sealed` (kv, 3 pool workers) seals at random entries and completes them 0-5 entries later while workers build. A reader thread reads published views. Each sealed and plain commit holds the serial commit's files. Per seed it reports 13-17 sealed commits and 228-233 of 273-293 worker builds beside an apply, all under TSan with no report. On prospect's inverting layout, `threaded` adds seals and a reader that searches views (no key twice, every value written). It runs plain (039e81) and under TSan (5a9679, 84-89 worker builds, 84-88 beside an apply, no report). | parallel_ingest_test.cc:1028-1144; prospect_parallel_ingest.cc; 261214-222259-d98388, 261214-222306-039e81, 261214-222309-5a9679 | - |
| C3 | closed | gap | **Rules 6 and 7 are tested by value and killed by mutants.** In `supersede_frozen`, B1 is frozen, the seal is taken, and B2 replaces B1's keys while a worker holds it. The sealed commit's published view holds each key once with B1's value, and after B2's install once with B2's. rule7-live-view (`build_view()` for the cut) fails it with 0 copies of K0-K3. In `merge_between_seal_and_complete`, a merge finishes inside the window. Its output is not live in the window, is live at the seal's finish, and the sealed and next commits equal a twin whose merge finishes after the complete. The window adds new keys only, so the merge's sources survive, and the test checks the output id is live. rule6-gate-off fails it on three checks. | prospect_parallel_ingest.cc:312-363; parallel_ingest_test.cc:888-983; 261214-222312-37745f, 261214-222723-aa3751 (FAIL lines) | - |
| C4 | closed | defect | **`install_built` is all or nothing.** Every allocation comes first, on locals and reserved capacity: the landings map built aside, the per-segment bits, the seals' taken entries, `since`, the renames, the new `pending_keys`, the ledger's nodes, and `reserve` on `segs_`, `deleted_since_` and each covered seal's `segs`. Every step after it is no-throw: `adopt` splices `std::map` nodes, `sealed_segment` moves are static_assert'ed noexcept, `index_ranges()` and `settle()` are noexcept. `settle_storage()` can still throw, but only after the install is complete, so a retry does not re-install. The apply_atomic durable case "commit over held builds" (with and without a pending seal) is killed by install-unreserved and landings-partial. | index_flush.hh:376-480; index_ledger.hh:24-33; 261214-222437-6ae57a, 261214-222453-8e5f1e; targeted 261214-222256-a9e4c3 | My sweep, rerun at the head in 261215-020558-95b8be, passed. Without a seal: 568 points, 519 retried to the twin, 34 fenced, 15 absorbed. With a seal pending: 575 points, 526 retried, 34 fenced, 15 absorbed. 0 failures (it crashed at N=124 at 0d74c262). |
| C5 | closed | defect | **close() over a queued build: right on every path that drops builds.** `drop_builds()` runs from (1) close: end_merges, then end_builds, then clear_buffer, twice; (2) the destructor: end_merges, once; (3) a checkpoint install: `clear_buffer` inside `guarded`, once, with the build group alive. A build it claims now ends `failed` and is notified, so a second drop sees it not running and does not wait. A running build is still awaited, and a built one's files are removed. Posted work that runs later, after a close or a checkpoint install, has its claim refused, still bumps `finished` and notifies, so a parked chore cannot miss it. Nothing reads the dropped job's error: `frozen_` is cleared right after on every path. On the path the lead named: an error close and a close with a pending seal go through the same close() with no branch, and a group checkpoint drains or settles its builds before the index closes. The quest's `close_with_queued_builds` is killed by drop-keeps-claim (hangs, exit 3). The state table's close column holds every state. | index_flush.hh:342-370; index_open.hh:63-66, :86-96; index_buffer.hh:343-353; index_checkpoint.hh:79; 261214-222730-6bf964 | Confirming probe 261215-020558-95b8be passed. It covers close over a seal with two queued builds, close with a failed (ENOSPC) build at the front, the destructor without close, and the posted work run after the close. Each returns and reopens to the last commit by value. |
| N6 | no | nit | `drop_builds()` sets the error text "a segment build dropped at close" on the checkpoint-install path too, where nothing reads it. | index_flush.hh:354; index_checkpoint.hh:79 | Name it for both callers, or leave it. |
| N7 | no | gap | The state table names close but not the other two callers of `drop_builds`: the destructor's single drop, and a checkpoint install with the build group alive, whose later posted work is refused, counted and notified. The `built` row's install cell does not say that the install is all or nothing (C4). | docs/mechanisms/parallel-ingest.md:27-32 | One line each. |
| N8 | no | gap | The kv reader in `threaded_sealed` checks only that each value read was written for its key. It would not catch a key read twice or a value read out of order. prospect's reader checks "no key twice", and supersede_frozen checks exactly one copy, so this only limits what the kv case alone shows. | parallel_ingest_test.cc:1062-1080 | - |

### Evidence

All at strata:3e1fd3c2: gate 261214-222254-58b58d, targeted 261214-222256-a9e4c3, TSan
261214-222259-d98388, prospect integration 261214-222302-7fe79e, the inverting layout
261214-222306-039e81 and its TSan run 261214-222309-5a9679, and rule7-live-view
261214-222312-37745f. All 37 round-10 mutant jobs, plus rule7-live-view, have a `FAIL: mutant`
line in their logs. The refound half 1-17 (261214-222316-c9bd5c) fails on close-flush-early. That
is DU6, which belongs to the durability lens and is not counted here.

Probe 261215-020558-95b8be (`run_recheck_probes.sh` under
`.scratch/xapiand/review-strata-parallel-ingest-correctness/`, slot xapiand-spi-review-correctness)
passed in 153 s. It ran `close_paths_probe.cc` (C5's other paths: all four cases ok) and reran
`install_alloc_probe.cc` (C4's sweep, both passes: 0 failures).

Session: launched as a subagent of the lead, not its own titled session.

## Second re-check

Commit: strata:1f727499ffce
Verdict: APPROVE
Date: 2026-12-15

Subject: round 11 only, strata:3e1fd3c2..1f727499. This round fixes the owner_break aborts in CI
49478745457 (17 tests), which the campaign's Release jobs compile out. All three fixes address
the cause; none silences the check. Narrowing `~open_segment`'s check to records that are not
`build_owned` is sound, because a build's records have exactly one holder until the install's
no-throw part. The class sweep over the branch's whole diff found no other owner-only site that a
worker reaches. Neither fix changes what close or freeze puts on disk. **The proof is still
pending:** at writing, every round-11 job is queued (TSan is running) and CI 49544637803 is in
progress, with about 60 minutes left judging by the last run. This APPROVE holds only if all of
them pass and each mutant job logs a `FAIL: mutant` line. If any of them fails, it is blocking.
`campaign status` already gates landing on these jobs and on CI.

| ID | Blocking | Kind | Finding | Evidence | Fix |
|---|---|---|---|---|---|
| R1 | closed | defect | **Seals dropped off the lease: the fix addresses the cause.** `sealed_segment` holds a `shared_ptr<open_segment>` and a `deleted_bits` share of the live words. The share count is a plain word, so it is owner-only (deleted_bits.hh:89). `seals_` was a member, so it was destroyed after `~basic_index`'s `lease_scope` ended. The destructor and close() now clear it inside the lease, before `segs_`. After close() nothing reads `seals_` again: `commit_sealed` calls `live()` first, which throws on `fenced_` (index_apply.hh:167), and `sealed()` has no callers. The other members that hold records are already cleared under the lease: `pending_` by end_merges (index_merge.hh:415-416), and built jobs' `out` by drop_builds. | index_open.hh:63-80, :88-99; index.hh:3090-3095, :3127; index_commit.hh:96-106 | seals-off-lease **261215-045350-5425f1** (pending) |
| R2 | closed | defect | **freeze() all or nothing: right for every count a retry depends on.** Before the "nothing throws" line, freeze only allocates: the job, `frozen_` capacity, `newest`, and capacity for `ids` and `identities`. After it, freeze takes the freeze number, `next_segment`, the identities, the frozen bytes and the reservation. A throw anywhere earlier takes no id, no number and no reservation. In `apply_pending`, the push to `deleted_since_` now follows the bit, into reserved capacity, so no entry exists without its bit. A partial `apply_pending` that is retried is idempotent: the segment path is guarded by `deleted.test`, and duplicate `deferred` entries carry the same tag and are guarded by `bits.test` at install (index_flush.hh:420-425). The retry tags with the same `freezes_ + 1` that merge's `apply_pending` uses. | index_flush.hh:84-121, :125-150 | freeze-unreserved **261215-045343-3cbf62** (pending); apply_atomic's reservation check in `durable_attempt` |
| R3 | closed | defect | **`build_owned` is sound. The hand-off:** (1) A record is created with the flag set in `streamed_segment` (index_flush.hh:20-21), only inside `run_build`, by the thread that won `claim()` (a CAS from queued to running, acq_rel). (2) While the job is `running`, only that thread touches `j.out`: the owner waits in `await_build` or drop_builds, or answers `wait` in settle_builds. (3) On failure, `run_build` clears `j.out` on the building thread *before* its release store of `failed` (index_flush.hh:178-187), so nobody else ever sees those records. (4) On success, the release store of `built` hands `j.out` to the owner. The owner reads it only after an acquire that sees `built`: in `install_built` and in drop_builds (index_flush.hh:372-377). (5) Before its no-throw part, the install shares only into locals (`st`, `taken`), which unwind on the owner. In the no-throw loop it clears the flag *before* `segs_.insert`, and before the seal entries move into `seals_` (index_flush.hh:467-482). `j.out` has no other reader (all of its uses are in index_flush.hh). Only the record's own check is skipped. Its `deleted` member still runs the checked `drop` (deleted_bits.hh:89), so a share taken by mistake would still be caught. | index.hh:1817, :1826-1829, :2149; index_flush.hh:170-188, :240-249, :372-377, :396-482 | build-owned-off **261215-045345-845ed9** (pending); apply_atomic `worker_build_sweep` |
| R4 | closed | gap | **The class: every owner-only and owner-checked site in 4fdfaa23..1f727499 that a worker can reach.** The owner-only leaves are `deleted_bits::share` (deleted_bits.hh:46), `deleted_bits::drop` of a shared word (:89) and `~open_segment` (index.hh:1827). The owner_break sites are catalog_table.hh:208/210, catalog_transitions.hh:693, index_apply.hh:165 and index_open.hh:71. The diff adds one kind of worker work: the build closure (`start_build`, index_flush.hh:243-249). It runs `run_build`, then `flush_active` or `flush_documents`, then `streamed_segment`; `flush_documents`' per-run `std::thread`s run only writers, sinks and charges. Neither path calls `share()`. The only deleted_bits a build drops are its own records' fresh words, whose count is 1. The only `~open_segment` it can reach is on its own records (R3). When the closure releases the job or buffer on the worker, `out` is either empty or still build-owned (drop_builds empties a built `out` on the owner, and `buffer` holds no other record). The other changed files reach owner-checked sites only under `writer_scope` (settle_builds, seal, commit_sealed, merge, close) or the destructor's lease. The group's chores reach the index through rotate, settle_seal and drain_builds, and all three take `writer_scope`. | grep at 1f727499 (owner.hh callers); index_flush.hh:243-249, :516-676; index_merge.hh:410-417 | Shown by a run only when the assert-on job **261215-045337-291f10** and CI 49544637803 pass (both pending) |
| R5 | closed | gap | **Durability of both fixes: no on-disk change.** Clearing `seals_` first only frees memory sooner. `~open_segment` does no file I/O: it deletes its body and closes `unsynced` (index.hh:1826-1829). close() had already written all it writes by `leave()`, and a pending seal could not be completed after close anyway (R1). Before freeze's commit point, the only I/O is `await_log()` in `apply_pending`, which waits for the journal and is idempotent. No file is created before the build, and ids are now taken after the commit point, so a throw consumes no id that a file could carry. | index_open.hh:86-99; index_flush.hh:84-121, :127-128 | - |
| N1 | no | nit | The "All or nothing" comment in freeze and the mechanism note overstate what is restored: "every count as it was". A throw after `apply_pending` keeps its effects: bits, `dead`, `deleted_since_` and `deferred` entries, the pending list cleared, and `freeze_owed_ = false`. All of these are harmless. The deletes carry the next freeze's tag, which is what merge already does. A lost `freeze_owed_` is set again by the next apply's `flush_owed` answer (index_apply.hh:58). | index_flush.hh:86, :93-94; docs/mechanisms/parallel-ingest.md | Say "no id, freeze number or reservation taken; the deletes applied so far carry the freeze to come". |
| N2 | no | gap | `worker_build_sweep` runs only the kv (documents) layout. A build on prospect's inverting layout (`flush_active`) that fails on a worker is not swept. That path goes through the same `streamed_segment` and the same catch, so the risk is low. | apply_atomic_test.cc:478-514 | Optional: the same sweep in prospect_parallel_ingest. |
| N3 | no | nit | close()'s `seals_.clear()` has no fails-without test. seals-off-lease removes only the destructor's clear, which is the one that fixes the off-lease drop. close()'s clear only frees the memory sooner. | index_open.hh:95; parallel_ingest_mutants.py | - |
| N4 | no | nit | The lead's brief pairs the mutant names with the wrong job ids. The jobs' own specs give: freeze-unreserved = 045343-3cbf62, build-owned-off = 045345-845ed9, open-scan-off = 045348-e59c87, seals-off-lease = 045350-5425f1 (on the assert-on build-assert, after 045337). | `campaign job show` | Read each FAIL line against its own name. |

### Evidence

Read: the round-11 diff, the journal's round 11 (Next -9), the mutant scripts' diff, and the
owner-check grep at 1f727499.

Pending at writing, all at strata:1f727499:

1. Gate 261215-045328-d20868 (Release build-test): queued.
2. Targeted 261215-045330-df87a9: queued. It includes apply_atomic's worker sweep and the reservation check.
3. TSan 261215-045332-b2e59f: running.
4. Prospect integration 261215-045334-a8f6cb: queued.
5. Refound half 1 and 17 (261215-045335-07d192, close-flush-early on checkpoint-cut 16): queued.
6. Assert-on run 261215-045337-291f10 (Debug -O1, CI 49478745457's failing tests plus the parallel-ingest tests): queued.
7. Mutants 045343, 045345, 045348 and 045350, each tagged fails-without: queued. Each needs a `FAIL: mutant` line.
8. CI 49544637803 on Kronuz/strata: in progress. Every row runs with asserts on, so it is the run-level proof of R4 across the whole suite.

None of these were due within 40 minutes, so I submitted no probe of my own. Every question the
lead raised is settled by the code, except the run-level proof, which the jobs above carry.

### Not run

Nothing of mine. I did not rerun or rebuild any of the pending jobs.

Session: launched as a subagent of the lead, not its own titled session.

## Round 12 re-check

Commit: strata:d62264631e5c (code; diff from strata:1f727499) and strata:06f90d83c0f4 (bench)
Verdict: CHANGES
Date: 2026-12-15

Lens: concurrency and liveness of the off-chore seal wait (D206/D207) and the image-install void
(D209). Durability is the other reviewer's.

### Findings

| ID | Blocking | Kind | Finding | Evidence | Fix | Class | Regression |
|---|---|---|---|---|---|---|---|
| L1 | yes | defect | **The seal wait's wake posts a coroutine handle to the checkpoint caller's scheduler from the builder's thread, and the A5 bench stalls or crashes on it.** `build_done` runs on whichever thread ended the build and calls `sealing->home.post(sealing->handle)`, where `home` is `task::current()` at the suspend: the caller's scheduler, the loop's in the bench (group.hh:910-918, :928-930). The task library allows a cross-thread entry only through `post_call` (its inbox). `inline_scheduler::post` is a bare `deque::push_back` (task drivers.hh, the bench's pin). The A5 bench drives loop and chore on `inline_scheduler`s with a real WorkPool. My repro ran the 06f90d83 B binary 24 times at 200k C-logs docs: 2 runs stalled (main idle in `pump`, the worker parked: a lost wake) and 1 died with SIGBUS (a corrupted deque). The lead's A5 rows show the same: 4312db (e7ba2206) printed a-r1 in 0.8 s and no B row in 9.5 min, and 4fe5ba (06f90d83) printed 9 rows and then stalled at b-r1 with 4 workers until its 10-minute deadline. Each A5 job runs 40 B runs, so the A5 rows at this head cannot finish. The probable root cause is the cross-thread `post`, but no run isolates it yet. `kick()`'s `task::spawn(chore_, ...)` from the builder thread has the same shape. It predates this round and fired rarely before D206; now every checkpoint's wake crosses threads. The TSan job passes because group_build_wait drives loop and chore on `blocking_scheduler`s, whose post is thread-safe. | probes **261215-103509-fbf757** (2 stalls + 1 bus error in 24 runs; samples in its out/), 261215-102141-fcbab1 (short runs pass); A5 261215-085645-4312db, 261215-094938-4fe5ba (both at their deadlines); group.hh:910-930 | Wake through the scheduler's cross-thread entry, `post_call` with a resume hop, or state and enforce that a checkpoint's caller scheduler and `chore_` accept a post from any thread. Then make the bench honor whichever you choose, with no harness workaround that hides it. Fails-without test: group_build_wait (or a new mode) with the checkpoint's caller on an `inline_scheduler` that the test thread drives and the builds on a real worker thread, under TSan. It reports the race at this head and is clean after the fix. A5 then reruns. | wakes cross threads safely | round 12 (D206's off-chore wait) |
| L2 | yes | defect | **A seal whose item 2 never runs is never erased: after damage plus a reinstall, rule 6 holds back non-wait merge publication until close.** While item 2 waits off the chore (a whole build) or sits queued, ranges apply. A range that meets damaged bytes calls `become_damaged`, and the drain then refuses every non-install item, item 2 included (group.hh:974-980, :2082-2088). The checkpoint throws `replica_damaged`, and the seal stays in `seals_`. The repair's image install (activate_image -> adopt -> `install()`) marks it void (index_checkpoint.hh:80-86), and adopt clears the damage (group.hh:1612-1619). Nothing ever calls `commit_sealed(e)` for it, so `seals_` stays non-empty. `publish_merges(false, …)` returns at rule 6's gate (index_merge.hh:255) for commit, flush, check_in, the sealed finish and `maybe_merge`'s background merges. Finished merges pile up unpublished, their sources stay busy, and segment count and disk grow under ingest until the index closes. The lifecycle table's damage cell says "as fence", but a fence is terminal and the host then closes the index (`seals_.clear()`), while damage recovers in place. The orphan predates this round: since phase 3, damage between item 1 and item 2 has left a seal pending. D206 widens the window from one queue position to one build, and D209's void does not erase it. | group.hh:974-980, :2082-2088, :1581-1619; index_checkpoint.hh:80-86; index_commit.hh:96-110; index_merge.hh:255; mechanisms/parallel-ingest.md (table, damage column, and "its own group test is not written"). Probe **261215-101326-5a8eb2** (orphan_seal_probe: install over a pending seal with no commit_sealed, then a merge and 3 commits; control with item 2's commit_sealed) is still **queued**. | Erase every pending seal at the install, and have item 2 treat a missing seal as void (`seal_void` answers true when no seal has that number). That is one rule, and it needs no per-seal state. Or drop the seal on item 2's refusal. Tests: the probe's index-level case as a test (a merge finishes and publishes at a later commit after an install over an orphaned seal). The table's damage cell, with a group case: damage while item 2 waits, then the repair installs, then a merge publishes. | every pending seal ends | "" (widened in round 12) |
| L3 | no | gap | `drop_builds` firing the notifier (journal ruling 2, the D209 install path) has no mutant. In `group_install_bundle_test seal`, the replica's seal builds are held queued, so the install's `drop_builds` is probably the only wake, but no run shows it. | index_flush.hh:369; probe 5a8eb2 (the drop-no-notify half) **queued** | If 5a8eb2's mutant half fails the seal test, add it to parallel_ingest_mutants.py as is. If it passes, this becomes blocking. | wakes reach the wait | "" |
| L4 | no | gap | **Bench: the rule-4 claim count is a proxy.** `main_seg_files` counts `seg-` creates on the main thread, which is JC in the bench. That counts files, not claims, and it includes the one-item form, which a lone voter never reaches. This is good enough for N1. The A/A spread and B/A come from summ.py, which lives under ~/.scratch and not in strata, so the perf doc's numbers cannot be rerun from the repository. | ingest_bench.cc counting_io; journal -14 "summ.py (scratch)" | Commit summ.py next to ingest_bench.sh. | - | "" |

### Answers

1. **Lost wakeups and races.** Inside the group the handshake has no lost wakeup. `run_build` stores the state (release) before `ended()`. `ended()` takes `sig->mu`, then `build_done` takes `mu_` and swaps out `seal_waiter_`. `await_suspend` reads the handles' states under `mu_` before it registers (group.hh:910-930). `checkpoint_held` is the only setter, and it runs under `checkpoints_` (callers group.hh:433 and :455), so the one slot is enough. The awaiter lives in the frame until the one waker posts it. RN2's orders are safe: item 2 and a range's rotate both install through `install_ready` in freeze order, and an image install runs on the chore, so item 2 sees the void either way. The lock order is always `sig->mu` -> `mu_`. `drain()` runs items without `mu_`, so `ended()` on JC (rule 4, a synchronous caller) and `drop_builds` inside the install's chore item take `mu_` freely. `kick()` sees `running_` and returns. The install never touches `checkpoints_`, and close takes it behind the waiting checkpoint. I found no deadlock. Fence and close are as the table says. Damage is not (L2). The wake's delivery across threads is L1.
2. **The sweep.** The claims at d6226463 are index_flush.hh:223 (`await_build`: synchronous callers and the one-item form's `commit()`/`checkpoint()` pin), :252 (the worker's task), :338 (`settle_builds`: rule 4 via rotate, the one-item form via drain_builds, item 2's `through=e`), and :360 (`drop_builds`, to cancel only). Resume's retry stores `running` directly (:316-321). Item 2's loop at :338 can find a seal build queued only if it was re-queued after the wait. The only re-queue is `await_build`'s retry, which claims it on the same thread at once. So item 2 never claims, and item2-claims (13f739: "the checkpoint waits for its seal's build") kills its absence. The group reaches the index only through rotate (group.hh:1080), drain_builds (:1307), settle_seal (:1332), `ix_->commit()` (:1435) and install.hh's `ix.checkpoint()`/`install()`. I found no other claim.
3. **No executor.** The fix is right and masks no lifetime bug. Without `build_group_`, `start_build` posts nothing (index_flush.hh:249), so no other thread ever ends a queued build. Taking handles left the wait unending, `checkpoints_` held, and close hung. With no handles, item 2 claims and runs the seal's builds on JC, which is the serial path. The handles are `shared_ptr<const build_job>`, so they cannot dangle. `build_group_` is reset only in `end_builds`, under close. There is no mutant, but group_footprint and group_lone_voter are its fails-without (journal). That is a local observation, not a job.
4. **The bench** reports B/A (docs_per_s), worker busy, cp_p50/p99 (call to answer), log_full and main_seg_files (N1's proxy, L4). Read from the rows that landed before 4fe5ba's deadline (macOS C-logs 200k):
   - B/A: 1.77 and 1.59 with 1 worker (A/A spread 0.3%), and 1.58 and 1.55 with 2 workers (A/A spread 19%).
   - Workers busy 47-58%. Workers built 70-83% of the segments: main_seg_files 4-12 of 24-40, against 68 of 68 in A.
   - Checkpoint p50 17-23 ms (A 11-13). Checkpoint p99 46-72 ms (A 14-16): 3-5 times A's. This is D207's cost, and it is measured.
   - log_full 0.
   - B takes 20-28 checkpoints to A's 68, because one checkpoint is in flight at a time.
   That job is invalid by its deadline, so these numbers are not the A5 result.
5. **Proof.**
   - Mutants killed: item2-claims 13f739 ("the checkpoint waits for its seal's build"), wait-any-build 58dfc8 ("[later-first]: a write past item 1 answers"), wait-cancels ba792b ("[cancel]: … strata::group: cancelled"), item2-commits-void 9435a4 ("[seal, seed 77]: … consensus call rejected (reason 6)"). The first three ran at e7ba2206, whose wait code d6226463 does not change.
   - notifier-in-task has no result: db049f was cancelled and 68382d is queued.
   - TSan: 759f5d (e7ba2206; all 8 group_build_wait modes, no report) and 3b7772 (06f90d83; adds group_install_bundle seal, 3 seeds, no report). Both drive thread-safe schedulers (L1).
   - A5 rows: 4fe5ba timed out (above). 567af1, c12f46, cd5279, 1990f6, d74e6d, 225b66 and aa2d5f had not run when I stopped, and L1 makes them likely to stall.
   - Pending: probe 5a8eb2 (L2, L3); the 62 mutant reruns at 06f90d83; gate 17c7b4, verify 92ea19, prospect 80b1f8 and refound e16337 (running when I stopped); CI 49607266599 (queued; the last three heads' CI runs were cancelled).

### Evidence I relied on

Mutant jobs 13f739, 58dfc8, ba792b, 9435a4 (FAIL lines read). TSan 759f5d and 3b7772 (logs read, 0 reports). Targeted a15ffc (exit 0). A5 4312db and 4fe5ba (logs read).

### What I checked myself

Under `.scratch/xapiand/review-strata-parallel-ingest-correctness/r12/` (rerun the same way):
- `run_bench_hang_probe2.sh` (fbf757): 24 B runs, sampled on a stall. It uses binaries copied to `r12/bin/`: B at 06f90d83 from the A5 `mac/b` build, and A and B at e7ba2206.
- `run_bench_hang_probe.sh` (fcbab1): short runs, all pass.
- `run_r12_probes.sh` with `orphan_seal_probe.cc` (5a8eb2, queued): L2's index-level consequence, then L3's drop-no-notify mutant on `group_install_bundle_test seal`.
- File reads at d6226463 for questions 1-3.

### Not run

Durability of the void and of the crash cuts (the other lens). The Linux VM rows. Any TSan build of the bench. A run that isolates L1's cause, such as the bench with the wake through `post_call`: L1's fix test settles it. Probe 5a8eb2's result.

Session: launched as a subagent of the lead, not its own titled session.

## Round 14 re-check

Commit: strata:0bb64589
Verdict: APPROVE
Date: 2026-12-15

Diffed against strata:d62264631e5c (code: ef5509e5's 9304143b and d068446c, then 0bb64589). One
reviewer for both lenses; the durability file carries DU11.

| ID | Blocking | Kind | Finding | Evidence | Fix | Class | Regression |
|---|---|---|---|---|---|---|---|
| L1 | no | closed | The builder thread's two entries now cross through the scheduler's inbox: `build_done` wakes the seal waiter with `strata::wake` (group.hh:920) and `kick()` starts the drain with `strata::spawn_from_any` (group.hh:910); `wake` uses `post_call` where the scheduler has it (executor.hh:26-28). The class sweep: the index's build notifier (group.hh:249) is the only way a builder thread enters the group, and it reaches only these two. The catalog's delivery (catalog_pin.hh:155) and an image fetch's `done` (install.hh:266) take the same path. Every other `home.post` in group.hh runs on the chore or the loop. A5 at this head finishes every row with exit 0 (C-logs 200k, 40 B runs in 97 s, 261215-145750-b8e6f6; the Linux VM rows too), where 4fe5ba stalled. | Confirming: **261215-145640-2d43ba** (wake-posts: TSan data race at scheduler.hh:127 under `inline_scheduler`, "FAIL: mutant wake-posts"), 261215-145045-5e814c (kick-spawns, same race), 261215-145641-296a40 (deliver-posts), 261215-145051-b170b6 (kick-two-hops), 261215-145049-8215cb (spawn-two-hops); clean TSan 261215-145028-73cebd and 261215-145042-4c9a2c (group_build_wait inline, all 7 modes; spawn_from_any ok; 0 reports) | - | wakes cross threads safely | round 12 |
| L2 | no | closed | `install()` erases every pending seal (index_checkpoint.hh:82), and item 2 reads a missing seal as ended (`seal_void`, index_flush.hh:706-708; group.hh:1328-1331). Freeze numbers only grow (`freezes_`, index_flush.hh:114, index_commit.hh:82; no reset at the install), and a new seal needs `checkpoints_`, which the old checkpoint holds until its item 2 ends. So "no seal at e" cannot be mistaken for a later seal. `commit_sealed`'s only caller is item 2's `sync_and_commit` (group.hh:1432). | Confirming: **261215-145644-6bbfbe** (install-leaves-seal-group: "FAIL [seal-damage, seed 77]: the repair's install ends the refused item 2's seal: 1 pending"), 261215-145642-0c8beb (install-leaves-seal: crash install-orphan, "3 checks failed"); 261215-145536-092489 (item2-commits-void) and 261215-145646-de6ed8 (drop-no-notify, which was L3) kill on the seal test; seal-damage and install-orphan pass in targeted 261215-145025-07b737 and verify 261215-145026-c1be16 | - | every pending seal ends | round 12 |
| L5 | no | gap | `drop-keeps-claim` no longer applies (261215-145632-05d4d5: "does not hold its text once"), and has not since 0928fa8b put `built_->ended()` between `notify_all()` and `} else {`. Its invariant is still guarded. My probe applies the same mutation with the current text, leaving the dropped build `running`, and parallel_ingest_test kills it: "FAIL: close_with_queued_builds: close() waits forever on a build it dropped". group_install_bundle_test seal also kills it; flush_memory_test does not. | probe **261215-184313-aee2d6** (`.scratch/xapiand/review-strata-parallel-ingest-r14/run_dkc.sh`, `drop_keeps_claim_r14.py`); parallel_ingest_mutants.py:106 | Retext the entry to remove the `store`/`notify_all` pair and keep `built_->ended()`, as the probe does. Its FAIL line is then the mutant's. | a mutant per invariant | 0928fa8b |
| L6 | no | gap | `wake` falls back to `s.post(h)` for a heavy reference (executor.hh:27), which posts to `post_heavy`. For `asio_scheduler` that is cross-thread safe only on an io_context executor (task_asio.hh:55-57). For `inline_scheduler`, `post_heavy` is `post_demoted`, a bare deque push. Strata never enters a heavy scope, so only a host that calls `checkpoint()` from one can reach it. | executor.hh:27; task 477a7d3 task_asio.hh:55-57, scheduler.hh:133-136 | Note only. If a host ever checkpoints from a heavy scope on a non-io_context executor, wake through `post_call` and re-enter heavy in the callback. | wakes cross threads safely | "" |

### Answers

1. **L1, L2 closed** at the lines above. DU11 is in the durability file, and the same lines close it.
2. **spawn_from_any is sound.**
   - Roots: `waking::roots()` returns the chore's list, so `task::spawn` links the drain there before it posts (task coroutine.hh:248-257). A closed list destroys the drain unrun, as the old `task::spawn(chore_, …)` did.
   - Lifetime: `spawn` uses `w` only inside the call. The detached promise stores no scheduler, and `wake`'s callback is captureless, taking only the frame's address. On a foreign thread, `kick()` touches no group state after the post. The builder runs under `build_signal::mu` (`ended()`), and tear_down's `clear(built_)` takes that lock (group.hh:811), so the group cannot be destroyed under it. Lock order is `sig->mu` -> `mu_`, released before `post_call`'s leaf `inbox_mutex_`.
   - Shutdown: `running_` is set under `mu_` before the spawn. `tear_down` leaves the queue to a running drain and waits on `chore_idle()`, which needs `!running_` (group.hh:800-809). So the drain is posted before teardown can pass. After close, `kick()` returns at `queue_.empty()`. A `post_call` to a closed asio scheduler is dropped like the old post, and the root list destroys the frame.
   - No lost or double drain: `running_` is single-flight. Only `kick` sets it and only `drain` clears it, each under `mu_` together with the queue check. The parked cases are pinned by kick-lost 261215-145629-d55657 and park-no-reread 261215-145630-41189f.
   - One hop: on the driving thread, `inline_scheduler::post_call` appends to `ready_` like `post`. `asio_scheduler` posts both the same way. spawn-two-hops and kick-two-hops pin this.
3. **drop-keeps-claim**: the invariant is guarded by parallel_ingest_test's `close_with_queued_builds` (probe aee2d6). The repository's mutant entry is stale (L5).

### Not run

The A5 numbers themselves (performance, not this lens). No new TSan build: TSan 73cebd and 4c9a2c, and the three L1 mutants under TSan, settle it.

Session: launched as a subagent of the lead, not its own titled session.
