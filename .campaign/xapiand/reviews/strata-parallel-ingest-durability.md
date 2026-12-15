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
