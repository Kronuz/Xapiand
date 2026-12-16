# strata-parallel-ingest review: durability

Commit: strata:0d74c26293c13e3573aaacb36325c98893e3cd6a
Verdict: CHANGES
Date: 2026-12-14

APPROVE: lands as is, at this commit's code, with no blocking finding. CHANGES: lands once each
blocking finding's fix and its test pass the suite at the fixed commit; with only nits, an APPROVE.
REJECT: the approach is wrong; the quest is re-planned.

| ID | Blocking | Kind | Finding |
|---|---|---|---|
| DU1 | yes | gap | The sealed commit's durable step keeps a post-seal segment unsynced (index_commit.hh:336-338, sealed segments only), so the next edit syncs that segment's file before naming it. No test kills the mutant that resets every segment's `unsynced` there, though the design's proof plan lists it. Probe 261214-180954-e5cd99 shows the defect is real: a post-seal buffer built and installed before item 2, then the sealed commit, the next commit and a power cut that loses unsynced bytes. Under the mutant the reopen fails at all 4 seeds ("file size differs from the manifest: seg-3.sx"); at the head the probe passes. Under the same mutant, parallel_ingest_test, every `group_refound_builds_*` case (rule-table, held-cut, checkpoint-cut, close-cut, running-cut, release-cut, roll-cut) and `group_crash_lone_voter_builds` all pass. |
| DU2 | yes | gap | The design's A3 cases are not written: `crash_after_sealed_edit` (the journal says so, Next -4) and `build_enospc`'s crash points inside the removal and the retry. No test in the quest calls `crash()` (parallel_ingest_test.cc has none). The lone voter on the builds path reuses the serial script unchanged, and DU1 shows it never reaches an installed post-seal segment at a crash. |
| DU6 | yes | gap | Refound's `close-flush-early` mutant (the journal flushed once at the close's start, not before each checkpoint's commit) survives `crash plain` on the builds path at the head (round 9 half 261214-180002-b75dfb, "SURVIVES: close-flush-early"). It also survived in round 8 (261214-145802-a57c29) and at strata:75fb1900 (261214-091015-3a6ee6). The journal never mentions it, and the round 9 batch expected every mutant to be killed. A failing probe, not yet root-caused. Open probes: 261214-185958-b1b09a (head) and 261214-190000-cc422f (main 4fdfaa23) run the mutant on `crash plain`, `close-cut 16` and `checkpoint-cut 16`, serial and builds. If it survives serially at main, it is pre-existing and goes to the hunt list with its own case. If it survives only on the builds path, the builds path moved the in-flight write out of the close's checkpoints, and `crash plain` needs a builds-path case that places it there. |
| DU3 | no | gap | roll-cut reaches the reclaim-order state only through faultfs's name coin. On the serial path, 3 of 32 seeds at two disks, end 2, kill both mutants (261214-180004-efd580, 261214-180006-1fb135). On the builds path only seed 30 does (261214-180002-b75dfb: both killed). That is one seed of margin. A fixed `name_pick::removals` (keep removals, drop other unordered namespace ops; the mirror of `additions`, faultlab filesystem.h:542) as a fifth end would reach the state at every seed and cut point. That is faultlab's change, not this quest's. |
| DU4 | no | nit | group-close.md rows 15-18 still cite main's lines (index_commit.hh:28, :273-277, :308, :323): on the branch, reclaim is :44, the rollover's point, rename and directory sync are :384-388, and append_edit's point and sync are :419 and :434. Row 16's test column names `mid-cut`, `release-cut`; the killing case is `roll-cut`. The file is outside the quest's set: the lead's. |
| DU5 | no | nit | No case asserts that recovery reclaims a crashed build's orphan segments (the design's "the directory after recovery equals the serial run's"). The mechanism is main's and holds by reading (below); its absence costs space, not correctness. |

## Answers

**Q1, the crash model across item 2's sealed commit.** Reopening gives the old head or the new
one, never a mix. Item 2 runs `sync_and_commit(b, sealed)` (group.hh:1360-1386). It does the
following, in order:

1. `files_.sync(b.files)`.
2. `commit_at` settles the journal's device when the head moves (group.hh:1393-1396): a barrier on
   one device, a device flush on two in plain mode, nothing in full mode.
3. `commit_sealed` -> `commit_files`. An edit orders the sealed segments' files and the directory
   (`order_files_and_directory`, index_commit.hh:419), writes the record, then calls `sync_data`
   (:434). `sync_data` is a barrier on plain macOS and durable elsewhere. A rollover writes
   `log-<g>.tmp` unsynced, places one point over it and the segment files (:384), then renames and
   syncs the directory (:386-388). On plain macOS that sync orders nothing, so
   `head_ordered_ = false` (:390).
4. The finish: `retain` marks newly queued files unordered while the head is unordered
   (index_checkpoint.hh:147). `reclaim_files` places `order_reclaim`'s point before the first
   removal (index_storage.hh:131-148).
5. `settle(files_.io())` on the index's device.

The builds create their files unsynced on any thread. The ledger first learns of them at install
(index_flush.hh:391), and the seal names only installed segments (`commit_sealed` refuses an
uninstalled one, index_commit.hh:101). So no head names an unordered file, and a cut leaves at
most orphans. Every ordering point is main's, at the one commit site both forms share. Its
settles are proven on the sealed form itself, not only on the shared site:
261214-181111-7a28a8's sealed-only mutants are both killed (see Q5).

**Q2, rollover.** The ordering is enforced in code, not only tested. `roll_over` sets
`head_ordered_ = false` after the rename. `retain` then clears `reclaim_ordered_` for anything it
queues, and `reclaim_files` and the posted deletes both go through `order_reclaim` first. This
code is main's; round 9 added the case, not the order. roll-cut's reach is in DU3. Other
removals:

- `write_unsynced`'s ENOSPC removal, `discard_outputs` and `clear_attempt` (freeze-time ids above
  every named one).
- `drop_builds` at close (built, never installed).
- open's `.tmp` sweep and `clear_uncreated`.

All of these remove files no durable head names, so none needs a point. No remove-after-rename is
left unordered.

**Q3, failed builds and installs.** An install is memory plus ledger tracking, so a crash
mid-install leaves built, unnamed files. A retry removes its names and syncs the directory, then
creates exclusively. A crash in either step leaves only orphans. Open sets
`next_segment = max(head, max_on_disk + 1)` (index_open.hh:351), so no later freeze collides with
an orphan. Round 8's metadata fix: install lists every key that differs from the head
(index_checkpoint.hh:96-101). That makes the seal copy `meta_`, so the forced rollover writes the
source's map (index_commit.hh:274); with no key differing, the head's map is already the
source's. A seal still pending at an install goes stale (`edits_` moved) and writes nothing. The
durable metadata is never the old head's.

**Q4, recovery.** Open tracks every name it scans. Orphans of builds in flight sit below
`inherited_below_`, so retention's gate makes the opened head ordered before removing them (row
19), then reclaims them. The build queue is memory only; entries above the head replay from the
journal and rebuild it. Not asserted by a case (DU5).

**Q5, a mutant per ordering point.**

- Journal settle before the sealed commit: the sealed-only mutant `commit_at(sealed ? 0 : ...)` is
  killed by `crash plain`, `checkpoint-cut 16` and `close-cut 16`, with builds and without
  (261214-181111-7a28a8).
- Index settle after the sealed commit: the sealed-only mutant is killed by
  `crash seed=1 plain two power split index`, `checkpoint-cut 16` and `close-cut 16`, both paths.
- Reclaim after a rollover: `reclaim-unordered` and `queue-unordered` are killed by roll-cut 32 on
  both paths (builds: seed 30 only, DU3).
- Main's other mutants are killed on the builds path, except `close-flush-early` (DU6):
  261214-180002-b75dfb, 16 of 17.
- Half 2, 261214-180002-9c2eb3, was still queued when I wrote this. In round 8 it killed all 16
  mutants (261214-145805-802bf4).
- The point that orders a post-seal segment's file ahead of the next edit that names it has no
  killing case: DU1.

## Evidence I relied on

- 261214-180004-efd580, 261214-180006-1fb135 (serial, roll-cut 32): both mutants killed, seeds 9,
  10, 16, two disks, end 2.
- Round 8 halves 261214-145802-a57c29 and 261214-145805-802bf4 at strata:705d774a, under
  STRATA_GROUP_BUILDS=1. Every mutant is killed except reclaim/queue-unordered at mid-cut 4, which
  round 9 moved to roll-cut. Read for the mechanism only: they ran other code.
- Probes 261214-150210-1b066a and 261214-173003-cd99ea (the contributor's): roll-cut 4 does not
  kill either mutant on either path; 32 seeds do on the serial path.

## What I checked myself

Scripts are in `.scratch/xapiand/review-strata-parallel-ingest-durability/` in the home
checkout:

- `unsynced_mutant.sh` with `probe_unsynced.cc` (job 261214-180954-e5cd99): DU1. The probe passes
  at the head and fails under the mutant. The quest's suite passes under the mutant. The probe's
  case is the test DU1's fix should add, with the mutant `unsynced-reset-all` in
  parallel_ingest_mutants.py.
- `sealed_site_mutants.sh` (job 261214-181111-7a28a8): two sealed-only settle mutants, both killed
  on both paths (Q5).
- By reading: `commit_files`, `roll_over`, `append_edit`, `finish_commit`, `retain`,
  `order_reclaim`, `reclaim_files`, `recover`, `install`, and the freeze, build, install and retry
  paths (index_flush.hh), at strata:0d74c262.

## Not run

- Pending at writing: DU6's probes 261214-185958-b1b09a and 261214-190000-cc422f (script
  `close_flush_early.sh`), half 2 261214-180002-9c2eb3, the gate 261214-175957-2fe8c1 and the 29
  parallel-ingest mutants. Stopped at the lead's word, past 260k tokens.
- No Linux or FreeBSD runs; faultfs models macOS plain throughout the refound cases. No real-thread
  builds under faultfs: the group cases use writer-claimed builds.
- Byte identity and thread lifetimes: the correctness lens's.
- Session: launched as a subagent of the lead, not a titled session.

## Re-check

Commit: strata:3e1fd3c2408f4dedb7ebc8028bdca3fa67d221c2
Verdict: APPROVE
Date: 2026-12-15

Diffed against strata:0d74c262 (6 commits: c44b906b, adfec3bd, a8256404, 755da92d, e8353cc9,
3e1fd3c2).

| ID | Blocking | Kind | Finding |
|---|---|---|---|
| DU1 | closed | gap | `post_seal_unsynced` (parallel_ingest_crash_test) is the probe's case: 4 seeds, a cut that loses every unsynced byte and name. Mutant `unsynced-reset-all` killed, 261214-222500-c53d10: "FAIL: post_seal_unsynced: cut at 0, seed 1..4: file size differs from the manifest: seg-3.sx", "FAIL: mutant unsynced-reset-all: parallel_ingest_crash_test fails (killed)". |
| DU2 | closed | gap | `crash_after_sealed_edit` (21 cut points over the complete, the next commit and the close) and `build_enospc_crash` (26 cut points over the failed build's removal, its retry, the sealed commit and the next commit) are real power cuts: `power_off_after(at)`, then `crash(seed, policy)` with the coin and lose-unsynced policies, a reopen compared by value with the serial run's durable states, then a commit on the reopened index. Both pass in the gate 261214-222254-58b58d (180/180) and the targeted 261214-222256-a9e4c3. Mutant `sealed-files-unordered` killed, 261214-222507-cef715: FAIL lines in `post_seal_unsynced` ("missing file: seg-1.sx") and `crash_after_sealed_edit` (cuts 0-6, "missing file", "corrupt segment: header magic"). No mutant fails `build_enospc_crash` itself. RC2 below shows that it reaches the stale-name state and catches a broken scan. |
| DU6 | no | gap | Pre-existing, not this quest's. Main probe 261214-192251-0a2332 at strata:4fdfaa23: `close-flush-early` survives `crash plain` serially and with builds (rc=0). `close-cut 16` and `checkpoint-cut 16` kill it on both paths (rc=1), as at the head (261214-192249-cdc300, all six rows the same). Refound half 1 at the head (261214-222316-c9bd5c) fails on this mutant alone (log lines 22-23, "SURVIVES: close-flush-early"). The other 16 in it are killed, and half 2 (261214-222321-1574f9) passes. The kill is sound but is a schedule check, not an observed loss. The mutant does two things: `commit_at(0)` drops the journal settle at every checkpoint's commit, and it adds one device flush at the close's start. close-cut 16 fails it on "the close flushes each device 0 times: journal 1, index 0", and checkpoint-cut 16 on "the checkpoint flushes each device once: journal 0, index 1". Those assertions state the ordering point's rule directly. checkpoint-cut covers the steady-state checkpoints, which close-cut does not, so the mutant's case should name both, or checkpoint-cut 16 alone, which fails on both halves. Whether a power cut can observe the lost settle (`crash plain` with a write in flight during the checkpoints) is a hunt row for the lead. A3 needs half 1 rerun after the mutant's case changes in refound_mutants.py. |
| DU3 | no | gap | Unchanged: roll-cut reaches the reclaim-order state on the builds path at one seed (30). The refound half at the head kills both mutants on it again (c9bd5c: "roll cut, two disks, at index mutation 9, both by the coin, seed 30"). |
| DU4 | no | nit | Unchanged (group-close.md rows 15-18; the lead's file). |
| DU5 | no | nit | Narrowed. The commit after each reopen in parallel_ingest_crash_test now proves that a new segment does not collide with a file left by the cut. No case asserts that open reclaims the orphans. |
| RC1 | no | gap | The drop of `retry-removal-unsynced` and `failure-removal-unsynced` holds, shown by run in 261215-020750-d724a4 (script `dropped_removal_mutants.sh`). Setup: parallel_ingest_crash_test with two more crash policies (removals lost and creates kept, once by the epoch coin and once with every epoch whole and fresh sectors), on faultfs full (macOS), Linux (fsync/fdatasync) and plain macOS. At the head and under each mutant and both together, full and Linux give 0 FAIL lines across all 4 policies. Plain macOS fails alike at the head (120) and under every mutant (118-120), on "no index was committed here". That is a harness limit: a bare index never flushes the device in plain mode, and a plain directory sync is a no-op there, so the mutants equal the head by construction. Plain is covered by the group's refound cases, not this test. Why it holds: faultfs replays namespace ops in order with a coin per op, and a create onto a name whose removal was lost keeps the old inode (`try_emplace`). A lost removal therefore leaves only an orphan under the failed id. The edit naming the rebuilt segment sits behind `order_files_and_directory`, which stages the removal and the create, so no head names that id unless both survive. Open takes `max(m_.next_segment, max_segment + 1)` over segment, spill and scratch names (index_open.hh:329, :354); those are the only names a build writes (discard_outputs, index_flush.hh:186-190). |
| RC2 | no | gap | The open's scan is the drop's load-bearing leg, and the crash test kills its removal. Probe 261215-020901-c1e5fe (`open_scan_mutant.sh`) mutates next_segment to the manifest's alone. `build_enospc_crash` then fails 8 cuts on full and on Linux ("cut at 1, seed 1002: strata: durability failure: faultfs create: File exists", and cuts 12, 13, 15 and others). Cuts do leave a stale name at a later segment's id, and the scan alone keeps the next segment off it. Suggest adding it to parallel_ingest_mutants.py as `open-scan-off` with test `parallel_ingest_crash_test enospc`, so the case keeps a mutant of its own. |
| RC3 | no | nit | C5's `drop_builds` (index_flush.hh:348-376) leaves nothing named or unsynced. A build it claims never ran, so it has no files; it ends `failed` (index_closed) and notifies. A running build is awaited. A built one's files are removed best-effort with no directory sync, and close writes no edit (index_open.hh:83-110). What remains is orphans at ids at or above the durable head's next_segment, which the next open reclaims below `inherited_below_`. That holds for the destructor's path too (index_open.hh:63-66), where `frozen_` is already empty after a close. `close_with_queued_builds` kills `drop-keeps-claim` (261214-222730-6bf964: "FAIL: close_with_queued_builds: close() waits forever on a build it dropped"). If `clear_buffer` throws after the first drop, a later `await_build` treats the `failed` state as a retry (clear_attempt, then rebuild), so the index stays usable. No durability defect in the round's other changes: `install_built` all-or-nothing (c44b906b) and `file_ledger::adopt` change memory and the space count only, and the `unique_ptr`→`shared_ptr` change for `out` and the group test hook change no file I/O. |

### Evidence I relied on

- Gate 261214-222254-58b58d (180/180 tests), targeted 261214-222256-a9e4c3, refound halves
  261214-222316-c9bd5c (fails only on close-flush-early) and 261214-222321-1574f9 (passes).
- Mutant jobs, each with its FAIL line: 261214-222500-c53d10 (unsynced-reset-all),
  261214-222507-cef715 (sealed-files-unordered), 261214-222730-6bf964 (drop-keeps-claim).
- DU6: 261214-192251-0a2332 (main 4fdfaa23) and 261214-192249-cdc300 (strata:0d74c262).

### What I checked myself

Scripts are in `.scratch/xapiand/review-strata-parallel-ingest-durability/` in the home checkout:

- `dropped_removal_mutants.sh`, job 261215-020750-d724a4 (RC1). It runs the head and three
  mutants, each under four policies and three faultfs models.
- `open_scan_mutant.sh`, job 261215-020901-c1e5fe (RC2). The open-scan mutant is killed on full
  and on Linux.
- By reading at strata:3e1fd3c2: the build retry and failure paths (`run_build`,
  `discard_outputs`, `clear_attempt`, `await_build`, `build_failed`), `drop_builds`,
  `end_builds`, `clear_buffer`, `close` and the destructor, the open's name scan, and faultfs's
  replay (`apply`, `settle_directory`, `forced`) at faultlab 1704d84.

### Not run

- No real Linux or FreeBSD filesystems. faultfs's Linux model stands in for ext4 data=ordered
  (fsync and fdatasync persist; namespace ops replay in order with a coin per op, which is
  stricter than ext4's in-order journal).
- Plain macOS on a bare index is not a discriminating model in parallel_ingest_crash_test (RC1).
- Session: launched as a subagent of the lead, not a titled session.

## Second re-check (Commit: strata:1f727499)

Commit: strata:1f727499ffce50da155a25481efad6bf4b5900f4
Verdict: APPROVE
Date: 2026-12-15

Diffed against strata:3e1fd3c2 (include/strata/core/{index.hh, index_flush.hh, index_open.hh},
test/apply_atomic_test.cc, test/group/refound_mutants.py, test/parallel_ingest_mutants.py, and
docs/mechanisms/parallel-ingest.md). I checked the correctness lens's R5 by reading the code
myself. It holds: neither fix touches disk.

| ID | Blocking | Kind | Finding |
|---|---|---|---|
| DU7 | no | gap | Q1: `seals_.clear()` first changes no flush, name, sync or their order. close() writes everything it writes in `leave()` before any teardown (index_open.hh:92). `seals_` holds `sealed_segment{shared_ptr<open_segment>, deleted_bits, ...}` (index.hh:3090-3095), so clearing it only drops shares. The last share of a record runs `~open_segment`, which unmaps the body and closes `unsynced` (index.hh:1826-1829). That close is completion's `PosixFile` destructor, a bare `::close(fd)` (completion posix_file.h:133), with no sync and no removal. Nothing after the clear reads `seals_`: `drop_builds` removes built files through `j.files` (index_flush.hh:371-376), and `try_finish_close` does not touch seals. Before this round, close() left the seals alive until the destructor, which dropped them as a member after its lease ended. The only difference is when those fds close and on which thread. |
| DU8 | no | gap | Q2: freeze() creates, renames and syncs nothing before its commit point (index_flush.hh:84-121). The only I/O before it is `await_log()` in `apply_pending` (:130), which waits for journal entries already appended and is idempotent. Segment and spill files are made only by the build (`write_unsynced`/`create_exclusive`, :47, :644), after the freeze has returned. Ids are now taken after `// From here on nothing throws` (:115-118). A throw therefore consumes no id, and the retry's `create_exclusive` cannot meet a file of its own making under that id. Everything after the commit point cannot throw: `new_identity` is arithmetic (:62-70), pushes go into reserved vectors, and `frozen_.push_back` has its reservation (:95). A throw after `apply_pending` leaves the pending deletes applied, tagged `freezes_ + 1`, with `pending` cleared. That is the number the retry takes, and it is a memory state that the next commit writes like any other delete. A file named by no head still comes only from a build or a cut, as before. `open-scan-off` (new in parallel_ingest_mutants.py, RC2's suggestion) is killed, 261215-045348-e59c87: "FAIL: build_enospc_crash: cut at 1, seed 1002: strata: durability failure: faultfs create: File exists". The open's scan therefore still keeps new ids off a cut's leftovers. |
| DU9 | no | gap | Q3: a failed build's files are still reclaimed, and `build_owned` has no bearing on it. It only gates `detail::owner_only()` in `~open_segment` (index.hh:1827), a diagnostic counter or assert (owner.hh:59-62). `run_build`'s catch clears `j.out`, `j.files` and `j.charges`, then calls `discard_outputs`, which removes `segment_name(id)` and `spill_name(id)` for every id in `j.ids` (index_flush.hh:179-197). The removal goes by the freeze's ids, not by the records, so dropping the records on the worker loses no name. Every build record comes from `streamed_segment` (:20-21, callers :568 and :674), so every one is flagged. `install_built` clears the flag under the lease before the record joins `segs_` (:469). Mutant `build-owned-off` is killed, 261215-045345-845ed9, by apply_atomic's new worker sweep. The gate 261215-045328-d20868 and the targeted job 261215-045330-df87a9 (crash, `build_enospc_crash`, apply_atomic) pass at this commit. |
| DU6 | closed | gap | Q4: refound half 1 at strata:1f727499 (261215-045335-07d192, exit 0, 17 `KILLED`, 0 `SURVIVES`/`NOT RUN`) kills `close-flush-early` on `checkpoint-cut 16`. The kill has a FAIL line: "FAIL [close cut, two disk, settled, a write, checkpointed, deferred, seed 16]: the close flushes each device 0 times: journal 1, index 0", followed by "KILLED (1): close-flush-early". A3's rerun of half 1 after the mutant's case change is done. The power-cut observability of the lost settle stays a hunt row for the lead, as the re-check said. |
| DU10 | no | nit | The FAIL line printed for `close-flush-early` catches the mutant's added close-start flush, not its dropped per-checkpoint settle. The settle half's own assertion ("the checkpoint flushes each device once: journal 0, index 1") was shown on checkpoint-cut 16 in 261214-192249-cdc300. The new comment in refound_mutants.py:42-43 ("checkpoint-cut checks each checkpoint's settle") is true of the case but not of the line this run printed. If the lead wants that half pinned on its own, a `commit_at(0)`-only mutant would do it. |
| RC2 | closed | gap | `open-scan-off` is now in parallel_ingest_mutants.py with `parallel_ingest_crash_test enospc` and is killed (DU8). |

### Evidence I relied on

All at strata:1f727499, read from each job's spec, exit file and log:

- Gate 261215-045328-d20868 (exit 0), targeted 261215-045330-df87a9 (exit 0), and assert-on
  261215-045337-291f10 (exit 0).
- Refound half 1, 261215-045335-07d192 (exit 0, all 17 killed, each with a FAIL line).
- Mutants, each with its FAIL line: 261215-045343-3cbf62 (`freeze-unreserved`, exit 1),
  261215-045345-845ed9 (`build-owned-off`, exit 1), 261215-045348-e59c87 (`open-scan-off`,
  exit 1) and 261215-045350-5425f1 (`seals-off-lease`, assert-on, exit 250).

### What I checked myself

By reading at strata:1f727499:

- `close`, the destructor and `try_finish_close`, plus `seal`, `commit_sealed` and
  `sealed_segment`/`seal_state`.
- `freeze`, `apply_pending` and `new_identity`.
- `streamed_segment`, `run_build`, `discard_outputs`, `drop_builds` and `install_built`.
- The open's name scan and orphan removal (index_open.hh:317-399).
- completion's `PosixFile` destructor.

I submitted no probes.

### Not run

- Nothing new. The Not run list of the first re-check still holds.
- Session: launched as a subagent of the lead, not a titled session.

## Round 12 re-check

Commit: strata:d62264631e5c
Verdict: CHANGES
Date: 2026-12-15

Diffed against strata:1f727499 (11 commits through d6226463; 06f90d83 adds only the bench). Code
read at d6226463: group.hh (`checkpoint`, `checkpoint_held`, `checkpoint_work`, `complete_work`,
`seal_awaiter`, `seal_built`, `build_done`, `drain`, `refuse_damaged`, `activate_image`, `adopt`),
index_flush.hh (`run_build`, `start_build`, `drop_builds`, `group_access`), index_checkpoint.hh
(`install`), index_commit.hh (`seal`, `sealed`, `commit_sealed`, `commit_files`), index_merge.hh
(`publish_merges`).

| ID | Blocking | Kind | Finding | Evidence | Fix | Class | Regression |
|---|---|---|---|---|---|---|---|
| DU11 | yes | defect | A seal whose item 2 never runs is never ended. On a damaged replica `drain` pops item 2 and `refuse_damaged` aborts it with `replica_damaged` (group.hh:978-983, :2082-2089). The exception leaves `checkpoint_held` (group.hh:1377), and `checkpoint()` drops `checkpoints_` (group.hh:431-433) with the seal still in `seals_`, neither committed nor void. The repair's activation runs `install()` on the same index, which voids that seal in place (index_checkpoint.hh:81-86). Only `commit_sealed` erases a seal (index_commit.hh:105), and no item 2 for it is left to call it. From then on `seals_` is never empty, so every `publish_merges(false, ...)` returns at rule 6's gate (index_merge.hh:255). Those are all of the group path's calls: the finish (index_commit.hh:19, :47), the void and stale drop (:109), apply (index_apply.hh:191) and rotate (index_flush.hh:13). Merges that finish after the repair never publish for the life of the index. Their outputs stay on disk and their sources are never reclaimed, with search cost growing, which hits disk-full behavior. So Q1's "one seal pending at most" fails here (after the repair, `seals_` holds the void seal plus the next one), and Q4's "held until commit or void" fails too: damage lets go of the serializer with the seal neither committed nor void. The table's damage cells (waiting: "as fence"; queued: "`refuse_damaged`: `replica_damaged`") leave the seal out, and the doc says the damage cell has no group test. The stranding predates this round: at 1f727499 a live, stale seal was stranded the same way. The off-chore wait widens the window from one queue turn to a whole build. | Probe 261215-101113-480f0a (`stranded_seal.sh`, `probe_stranded_seal.cc`): at the index, a seal with no item 2, the image install, then 6 checkpoints with `maybe_merge()`. It fails at d6226463 (exit 1): "control (item 2 ran): seal still held 0, merges pending after the last checkpoint 0", "probe (item 2 refused, then the image install): seal still held 1, merges pending 6", "FAIL: stranded_seal: the voided seal stays in seals_ after later checkpoints", "FAIL: stranded_seal: finished merges never publish (rule 6 gate held by the void seal)". | One option: `install()` erases every pending seal (`seals_.clear()`), and item 2 reads "no seal at e" as void. `seal_void` becomes `!has_seal(e)`, `commit_sealed` is not called, and the `voided` flag and its branch in `commit_sealed` go. That gives one way for a seal to end with no item 2. A second option: `checkpoint_held` drops its own seal when item 2 is aborted, before rethrowing. Tests: the probe's case at the index (no seal held and merges publish after the install), and a group case where damage arrives during the off-chore wait, then the repair, then a checkpoint whose merge publishes. Each must fail without the fix. | A seal ends exactly once: committed, covered, or dropped | "" (since the two-item checkpoint; widened in round 12) |
| DU12 | no | gap | Q2: the void skip is exact. `install()` takes its copies' ids from `cur_.next_segment++` (index_checkpoint.hh:49), so they sit above every frozen buffer's ids. It writes and syncs them, then commits its rollover through `commit_files` (:111), which bumps `edits_` (index_commit.hh:352). Any seal taken before the install is therefore stale by rule 5 even without `voided`, and `commit_sealed` writes nothing either way (:106). `voided` adds the group-level skip (no `sync_and_commit` of the old capture and no publication of a bundle older than the image), which `item2-commits-void` pins: 261215-093924-9435a4, "FAIL [seal, seed 77]: the waiting checkpoint answers once the install voided its seal: consensus call rejected (reason 6)". After the install, a crash recovers the old head (the install's rollover not yet durable; group recovery then re-activates the stage), the image, or the image plus later commits. `crash_install_seal` asserts exactly that set (states resized to the pre-seal head, then the image, then image plus E1), so a reopen that read the seal's content would fail. Builds that `drop_builds` removes at the install are orphans below the copies' ids, which open reclaims. The redundancy of `voided` at the index is a nit if DU11's first option is taken. | index_checkpoint.hh:49, :81-86, :111; index_commit.hh:106, :352 | - | Newer image wins | "" |
| DU13 | no | gap | Q2, RT1's `drop_builds` cell: no waiter is stranded. Each end stores the state, then fires the notifier: `run_build` (index_flush.hh:179-193, `ended()` after `notify_all`, wherever it ran) and `drop_builds` for each build it claims and fails (:367-369). A running build is awaited, and its own `run_build` fires. A built one fired when it was built. `seal_awaiter::await_suspend` reads the handles' states under `mu_` before it parks (group.hh:930-935). `build_done` takes `mu_` to take the waiter (:912-918), so no end falls between the read and the park. `install()` runs `clear_buffer` before voiding (index_checkpoint.hh:79-86). The woken wait therefore pushes item 2 behind the running install item on the chore, and item 2 finds the seal void. Lock order is `build_signal::mu` then `mu_`; `on_built` and `clear` take only `build_signal::mu` (index_flush.hh:731-741). | as cited | - | No lost wakeup | "" |
| DU14 | no | gap | Q3: the crash cases cover each window. Seal posted with builds queued: past-seal cut 0 and install-seal waiting. Builds running: past-seal's cuts in the workers' writes (`par.ex.run_all()`). Builds done with the commit owed: past-seal's cuts in the applies that install them, `settle_seal` and `commit_sealed`. Void: install-seal waiting (18 cut points) and built (24), from the install through the next commit, under both crash policies. A build's own failure and retry remain `build_enospc_crash` (round 10). Not covered: a cut while a worker's build writes concurrently with the install's copies. The held executor runs builds only at `run_all`, so the cut model sees them in sequence. Both outcomes leave only orphans below the copies' ids, so this is a note. | parallel_ingest_crash_test.cc:276-417 | - | Crash at each window | "" |
| DU15 | no | gap | Q1, the other cells, read in code. Checkpoint-cut: `seal_state` is taken at P_b in item 1 (group.hh:1295-1297), and nothing between the items changes it except an install, which voids it. Freeze all or nothing: unchanged in this diff. build_owned until install: the void path drops the seal's built records in `drop_builds` (`j.out.clear()`, index_flush.hh:372-376) without installing them, and the flag only gates the owner diagnostic (DU9). Install hands segments only to seals at or after the buffer's freeze (index_flush.hh:412-416). After an install `frozen_` is empty, so a void seal never receives segments. One seal pending, every cell except damage (DU11): fence is terminal (`fenced_` is only ever set, group.hh:2022), and close takes `checkpoints_` before its teardown sets `closed_` (group.hh:449). | as cited | - | One seal pending | "" |
| DU16 | no | gap | Q4: a cancel reaches only the publication. The token's one use is `driver().checkpoint(..., token)` (group.hh:1398). `seal_built` and both `on_chore_step` calls take none, and `checkpoint()` holds `serial` across `checkpoint_held` (:431-433). `wait-cancels` was killed at e7ba2206 (261215-085626-ba792b: "FAIL [cancel]: the checkpoint waits off the chore: strata::group: cancelled"); its rerun at 06f90d83 (261215-095440-911594) is queued. Damage is the one way the serializer goes without a commit or a void: DU11. | as cited | - | One seal pending | "" |

### Q5, proof

- Mutants with FAIL lines, all at e7ba2206: `item2-claims` 261215-085620-13f739 ("FAIL [checkpoint]:
  the checkpoint waits for its seal's build"); `wait-any-build` 261215-085623-58dfc8 ("FAIL
  [later-first]: a later build's end wakes the wait with the seal not ended (23 writes)");
  `wait-cancels` 261215-085626-ba792b (above). At 06f90d83: `item2-commits-void`
  261215-093924-9435a4 (DU12).
- `notifier-in-task` has no FAIL line at any commit: 261215-085630-db049f was cancelled, and its
  rerun 261215-095444-68382d is queued.
- group.hh changed after e7ba2206, so the three e7ba2206 kills need their reruns at 06f90d83
  (56149c, 1f1175, 911594), all queued. Those reruns are titled "mutant -", and the journal lists
  them as `-=`. Check that each one's command still names its mutant before you rely on it.
- TSan 261215-093918-3b7772, targeted 261215-093913-a15ffc, verify 261215-094451-92ea19 and gate
  261215-094221-17c7b4 are all queued, with no result at writing. Assert-on 261215-094220-2bbb15
  passed at 06f90d83.
- Pending: the four above, refound 261215-094220-e16337, prospect 261215-094219-80b1f8, the 62
  queued round-12 mutant reruns, and the A5 rows. An exclusive A5 row held the
  host, with 74 jobs queued. This review's probe 261215-101113-480f0a ran afterwards and failed
  as DU11 says.

### Not run

- No group-level damage run: the DU11 probe is at the index (a seal with no item 2, then the
  install), which is the state refuse_damaged leaves.
- No real-thread interleaving of a worker's build with the install's copies (DU14).
- Session: launched as a subagent of the lead, not a titled session.

## Round 14 re-check

Commit: strata:0bb64589
Verdict: APPROVE
Date: 2026-12-15

Diffed against strata:d62264631e5c. One reviewer for both lenses; L1, L2 and `spawn_from_any` are
in the correctness file's Round 14 section.

| ID | Blocking | Kind | Finding | Evidence | Fix | Class | Regression |
|---|---|---|---|---|---|---|---|
| DU11 | no | closed | The seal stranded by a refused item 2 now ends at the repair's install. `install()` erases every pending seal (index_checkpoint.hh:82), and item 2 reads a missing seal as ended, so it commits and publishes nothing (index_flush.hh:706-708; group.hh:1328-1331). The `voided` flag and its branch in `commit_sealed` are gone (index.hh, index_commit.hh:100-110). After that, `seals_` empties at the install and rule 6's gate in `publish_merges` opens at the next commit. The missing-seal test is unambiguous: `freezes_` only grows (index_flush.hh:114, index_commit.hh:82), and no new seal is taken while the old checkpoint holds `checkpoints_`. DU12's newer-image-wins argument is unchanged: the install's rollover still bumps `edits_`, so an erased seal would have been stale by rule 5 anyway. | Confirming: **261215-145644-6bbfbe** (install-leaves-seal-group on `group_install_bundle_test seal-damage`: "FAIL [seal-damage, seed 77]: the repair's install ends the refused item 2's seal: 1 pending"; the test's group case covers damage during the off-chore wait, item 2 refused, the repair, and then merges publishing at a checkpoint, install_bundle_test.cc:286-340); 261215-145642-0c8beb (install-leaves-seal on crash `install-orphan`: "FAIL: parallel_ingest_crash: 3 checks failed"); both pass in targeted 261215-145025-07b737 and verify 261215-145026-c1be16 | - | A seal ends exactly once: committed, covered, or dropped | round 12 (since the two-item checkpoint) |
| DU17 | no | gap | `drop-keeps-claim` (C5: close's second drop waits on a build its first drop claimed) no longer applies its text (261215-145632-05d4d5). My retexted run still fails `close_with_queued_builds`, so the invariant is guarded. Only the entry is stale. It is the same item as the correctness file's L5. | probe **261215-184313-aee2d6**; parallel_ingest_mutants.py:106 | Retext the entry, as the probe does. | a mutant per invariant | 0928fa8b |

### Notes

- DU12-DU16 stand as written in round 12. The void path now has one way to end a seal (erasure at the install), as DU11's first option proposed.
- The crash window around the install is unchanged: `install-orphan` adds the index-level case, a seal with no item 2 and then the install, to the crash cuts DU14 listed.

### Not run

No new crash or TSan run: the jobs above at this head cover DU11.

Session: launched as a subagent of the lead, not its own titled session.
