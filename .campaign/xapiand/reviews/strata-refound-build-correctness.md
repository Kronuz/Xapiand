# strata-refound-build review: correctness

Commit: strata:ca78f4b1
Verdict: CHANGES
Date: 2026-12-08

APPROVE: lands as is, at this commit's code, with no blocking finding. CHANGES: lands once each
blocking finding's fix and its test pass the suite at the fixed commit; with only nits, an APPROVE.
REJECT: the approach is wrong; the quest is re-planned.

Scope: strata `git diff 7c6f95e2..ca78f4b1` (merge base with main): refound.hh, refound_marker.hh,
group.hh, refound_test.cc, world.hh, refound_mutants.py, bench/refound, the docs. Reviewer session
was a subagent, not a session titled `xapiand · reviewer strata-refound-build correctness`.

## Evidence I relied on

- build-test 261208-042057-c646c3 at ca78f4b1: green, but `group_refound_crash_plain` exits 77
  there and ctest reports it skipped, so it proves nothing about plain mode (F2).
- Cases 261208-042114-d45190 (60 cases ok), the full sweep 261208-042114-570f29 (16
  configurations, 100-101 cuts each) and the split index cuts 261208-042115-815033 (4 ok): read
  from their logs.
- The ten mutants 261208-042232-e069d7 to 261208-042237-2e1153: each exits 1 on a FAIL line from
  a check, not on a build error (exit 127 is the harness's build failure). Logs read:
  identity-kept (old-copy (b): "0 frames refused, 720 admitted"), found-empty ("the target
  reopens: bundle truncated"), marker-on-released ("the marker's bundle covers the placed write"),
  voters-unchecked and target-unchecked (no refusal, disks not byte-equal), close-index-unflushed
  ("index older than the journal" on split index cuts 11-16).
- The journal-pinned plain sweep 261208-052351-120e20 (journal 8ffd0ea, seeds 1-41, 820 cases,
  0 FAIL, 0 BLOCKED): read from its log.
- CI run 48058703743 at ca78f4b1: every row green, linux-asan-ubsan and linux-tsan included.
- A5: APFS 261208-042119-7c7630, -042119-6f70d6, -042120-7aed37, -042120-2ebe88 and ext4 build
  261208-042116-b6a851 with runs -042116-1a1fdc, -042117-c17358, -042117-949c1e, -042118-9ae318:
  all exclusive, all at ca78f4b1, run one after another with no overlap (job states), the ext4
  rows building the slot's HEAD inside the VM (`git archive HEAD`).

## What I checked myself

Scripts in `.scratch/xapiand/review-strata-refound-build-correctness/` (home checkout):

- P1 261208-064846-2f70e3, `plain_mutants.py build-review-asan gate ...`: one ASan+UBSan (-O1)
  build at ca78f4b1 (journal a2f10bf), `crash plain` (seed 1, all 20 configurations) unmutated
  and with each plain mutant. Baseline: 0 FAIL, 56 BLOCKED, exit 77, no sanitizer report.
  close-unbarriered 30 FAIL + 62 BLOCKED; close-flush-early 16 FAIL + 60 BLOCKED;
  marker-unsynced 30 FAIL + 44 BLOCKED; close-index-unflushed 16 FAIL + 56 BLOCKED;
  unlink-unbarriered 0 FAIL + 56 BLOCKED, exit 77 (the probe fails on that row: F1, F2).
- P2 261208-064848-74baec, `plain_mutants.py build-review-jro kill ...` at ca78f4b1 with journal
  8ffd0ea (`--ref`), Release: baseline 0 FAIL 0 BLOCKED exit 0; close-unbarriered 24 FAIL,
  close-flush-early 16, marker-unsynced 30, close-index-unflushed 16 (all exit 1, 0 BLOCKED);
  unlink-unbarriered 0 FAIL, exit 0: it survives. The probe fails on that row.
- P3 261208-070022-351548, `unlink_flush.sh`: journal 8ffd0ea copied with both
  `if (founding) { io_->flush_device(); }` lines removed from host.h. Control (strata as is):
  20 cases ok. unlink-unbarriered on top: 20 cases ok, exit 0. The probe fails: the sweep does
  not see the flush before the unlink even when nothing else flushes the found.
- Read: the gate (refound_test.cc:615-632, 1135-1136; CMakeLists.txt SKIP_RETURN_CODE), the
  marker codec and write (refound_marker.hh), `refound`/`refound_finish`/R (refound.hh), the
  open's rules and the flushes (group.hh diff), crash_run and the sweep loop (refound_test.cc
  540-706), `records`, `refused`, the bench and vm.sh, journal 8ffd0ea host.h:355-370, 560-590
  and turn_driver.h:295-310, 515-530, strata main's placement/repair.hh and root.hh:311.

Answers to the lead's questions:

1. The gate matches only `plain && power` restarts whose open failed with an id `lost` in the
   host table or "artifact" in the error, and exits 77 only when `failures == 0`; any FAIL exits 1
   (refound_test.cc:1136). But this quest's own defects print the same signature: P1's
   close-unbarriered adds 6 BLOCKED cuts the baseline lacks ("unsupported artifact format",
   `marker 0`, split journal cuts 23 and 27), close-flush-early 4. Each tested defect also
   printed FAIL lines, so none hid whole, yet a defect whose every symptom is a torn artifact or
   table would exit 77. Harmless only once the gate is gone (F2).
2. Values, yes: restarts compare digests to a replay oracle (`serving_new`, refound_test.cc:505-520),
   refusals compare every file's bytes on each disk (`refused`, :298-311), `records` checks the
   base, the write's (index, term) and learners' digests. Mutants fail their claimed checks (logs
   above). The four plain mutants have no evidence job at this head; P2 kills three of them at
   journal 8ffd0ea, and the fourth survives (F1).
3. The order holds on one and two devices for every step the sweep reaches: journal flush
   before the close's strata commit and index flush after it (group.hh sync_and_commit), the
   marker ordered, renamed, directory synced and index-flushed before `Driver::leave`
   (refound_marker.hh:141-158, refound.hh:96-97), the journal flushed after the found and before
   the unlink (group.hh open). The last one is not proven by any test (F1), and the index-device
   flush after the close skips a close whose checkpoint is not fresh (N3).
4. A5 measures at ca78f4b1 under exclusive holds, 4 x 250 per arm per platform. Two caveats
   (F3): "device flushes" counts different calls per platform, and the batched arm does not batch
   the re-found's flushes. The landing head (journal pin bump) changes the close's commit, so A5
   is measured again there.
5. strata's re-found writes no root record: refound.hh touches only the marker and the host table
   (`Driver::leave`, `create_from_capture`). With distinct ids it does change the group id under
   which a shard's data lives (target.id != old id), and always the configuration identity, so
   the shard's id in the *new* root differs from the old root's. F7's refusal (no group-id change
   in `replace_namespace`) does not touch this quest. It must still allow Xapiand's carry (M3):
   the joining root records the shard under the reserved target id (D4) as a new reservation,
   not a `replace_namespace` of the old record. If M3 instead edits an existing record to the
   target ids, F7's fix must accept a group-id change that matches a committed reservation, and
   only that.

## Findings

| ID | Blocking | Kind | Finding | Evidence | Fix |
|---|---|---|---|---|---|
| F1 | yes | gap | The journal flush before the marker's unlink (design D3's last row) is not proven. `unlink-unbarriered`, one of A1's seven C1 mutants, survives the whole plain sweep at journal 8ffd0ea (P2), and still survives with journal's founding flushes removed (P3). Root cause: a cut lands only at one of the cut device's own mutations, and a cut past the device's last mutation ends the run as uncut (crash_run returns false, refound_test.cc:590-600, loop :684). The window this flush guards (the unlink on the index's disk, the found still in the journal drive's cache, power lost later) is never cut. Today journal's founding commit flushes the device itself (host.h:574, 583 at 8ffd0ea; 568, 576 at a2f10bf), so the code is safe, but A1's claim does not hold and the test cannot see the flush go. | P2 261208-064848-74baec, P3 261208-070022-351548; refound_test.cc:590-600, 684 | Add a cut after the run's end to each configuration (power off both disks, and split each one, once the target's open completes), with a restart checked as any cut. Its fails-without is unlink-unbarriered on P3's journal copy without the founding flush. Then either keep strata's flush as the contract's backstop and record unlink-unbarriered as equivalent under journal's founding flush (cite host.h), or drop it and lean on consensus:create-from-capture's durability promise (one device flush fewer per group, A5's open row). That is the lead's ruling; A1's text follows it. |
| F2 | yes | gap | A1's plain half has no evidence at the code that would land. At ca78f4b1, ctest skips `group_refound_crash_plain` (exit 77), and the plain mutants never ran as evidence. The gate also hides part of this quest's own defects (P1: close-unbarriered's split journal cuts 23 and 27 print BLOCKED "unsupported artifact format"). `refound_mutants.py` returns the case's exit code, so a gate exit 77 counts as "killed": at a2f10bf, unlink-unbarriered on `crash plain` exits 77 (P1), a vacuous kill. | P1 261208-064846-2f70e3; c646c3's ctest; refound_mutants.py:127-129; refound_test.cc:625-631 | Land only after the journal pin bump (journal-record-order) with the gate deleted (Next 2): `crash seed=1-41 plain` and the four plain mutants as A1 evidence at that head. Until then, have `refound_mutants.py` treat 77 as survived (127), so no plain mutant passes on a skip. |
| F3 | no | gap | A5's report needs two labels to be honest. (a) "device flushes" counts F_FULLFSYNC on APFS, which full mode issues for every file sync (27.35/group), but only `syncfs` on Linux (3.00/group), while each ext4 fsync/fdatasync (27.35/group) also flushes the drive's cache: the platforms' flush rows are not comparable as printed. (b) The batched arm runs each phase concurrently but does not batch the re-found's flushes (ext4: 750 syncfs in both arms; APFS 26.08 vs 27.35 F_FULLFSYNC per group), because each `refound` flushes its own devices: the design's "every marker, one flush" has no API. The numbers are also at journal a2f10bf; the pin bump orders the close's commit, so A5 reruns at the landing head. | bench/refound/refound_cost.cc:44-66; A5 logs (ext4 1a1fdc, APFS 7c7630) | Record A5 per platform with what each counter counts, say the batched arm shares turns but not strata's flushes, and cite runs at the landing head. |
| N1 | no | nit | The design's Lifecycle says "the open sweeps `rf.tmp`" (Marking row), but no code removes it: `write_marker` truncates and reuses it, `binding()` never looks. Harmless litter after a cut in Marking. | refound_marker.hh:145-150; group.hh `binding()` | Sweep it in `binding()`, or drop the sentence from the design. |
| N2 | no | gap | If `write_marker` fails after the rename (`sync_directory` or the index `flush_device` throws), `refound` throws with a visible marker that may not be durable. The forward path then runs (the open's rules fence the old group), and `Driver::leave` can become durable while a later cut loses the marker: no marker, no old group. Needs a flush error; no test injects one. | refound_marker.hh:155-157; refound.hh:96 | On an error after the rename, fence the host's directory until a flush succeeds, or remove the marker and sync before rethrowing; a faultfs flush-error case. |
| N3 | no | nit | `flush_around_commits` acts only through `sync_and_commit`. A close whose checkpoint is not fresh (`!made.fresh`, group.hh:1216) commits nothing, so strata's P_b commit, made by an earlier ordinary checkpoint, is first index-flushed at the marker. A split index cut before that refuses the old group (index older). That is the ordinary checkpoint's hazard (close-cut, strata-close-flush-both-devices), not the re-found's, and the sweep never takes this path: its write in flight makes the close's checkpoint fresh. | group.hh:1216, 1260-1280 | None here; note it in the mechanism doc beside close-cut. |

## Not run

- Seeds past 1 for my probes (P1-P3 ran `crash plain` at seed 1 only); TSan and other platforms
  (CI's, green at ca78f4b1).
- No after-the-run cut prototype: F1's root cause rests on P3 plus the code at
  refound_test.cc:590-600 and 684.
- The C2 old-copy and C3 learner cases beyond reading them and their mutant logs; the design
  model scripts (docs/design/refound/*.py), which earlier design reviews covered.
- A5's numbers against the cost model: I checked what they measure, not whether they are good.

## Round 2 (Commit: strata:3d4700ae)

Commit: strata:3d4700ae
Verdict: APPROVE
Date: 2026-12-08

Scope: the re-check of round 1's F1 and F2 at `git log ca78f4b1..3d4700ae` (journal pin 804b671,
the gate deleted, the cuts once the target serves and the kill rows' later power cut, the
found-path flush dropped, refound_mutants.py, group_close_mode_test's bound, the acked-write
check moved), and the lead's four questions. The merge of strata main (root records,
strata:941e2e7a) is outside this lens. Reviewer session was a subagent, not a session titled
`xapiand · reviewer strata-refound-build correctness`.

### Evidence I relied on (all at 3d4700ae, logs read)

- Full sweep 261208-144113-54dd15: `crash seed=1-41 full`, 656 cases ok, 0 FAIL; each power row
  without split takes its cuts once the target serves (2 on one disk), each kill row's restart
  that serves the target takes the later power cut inside crash_run.
- Plain sweep 261208-144115-cb0c49: `crash seed=1-41 plain`, 820 cases ok, exit 0, no gate.
- Cases 261208-144128-fb6119: 60 cases ok.
- build-test 261208-123753-6e9440: 153 of 153; `group_refound_crash_plain` Passed (8.29 s), not
  skipped; `group_close_mode_modes` Passed. No SKIP_RETURN_CODE on the re-found tests
  (CMakeLists.txt), no 77 or BLOCKED left in refound_test.cc or refound_mutants.py.
- Fifteen mutants 261208-134036-9f2600 to 261208-134040-c7ccc8: each exit 1 with FAIL lines from
  a check. The ones this round turns on: unlink-unbarriered 261208-134037-9dc7ee (8 FAIL,
  `crash plain kill`, two disks, seed 1, journal cuts 82-83, every id and ack row: "the journal
  holds no group under strata's durable head P_H = 7 ... [marker 0, ..., target status 0]");
  found-unflushed 261208-134037-651945 (4 FAIL, `crash plain after`, "a power cut once the
  target serves keeps the target", the journal's drive losing its cache); close-unbarriered
  261208-134036-9f2600 (25 FAIL), close-flush-early 261208-134037-0d838f (17), marker-unsynced
  261208-134037-450b79 (31), close-index-unflushed 261208-134036-a335f7 (17).

The journal's F1 and F2 answers cite 261208-123655-dd7456 (failed, exit 125), 261208-123658-87c2ab
and 261208-123715-4e9c86 (skipped) and round 1's 261208-0842xx jobs at 941e2e7a; the jobs above
are the ones that ran at 3d4700ae.

### What I checked myself

Scripts in `.scratch/xapiand/review-strata-refound-build-r2/` (home checkout); `rw_probe.py`
patches crash_run in the job's checkout: right after a restart opens, when the write in flight
was acknowledged at quorum and survives by contract (full mode, or a kill), it starts
`read_applied` returning `applied()` when it answers, runs the loop and the chore once, and
before the run's own acknowledged-write check requires the answer at or past the write's index.

- P4 v1 261208-182520-a33c7b, base, `crash seed=1-41 quorum` (both modes): 738 cases ok, 17,568
  reads started at a restart, every one answered at or past the write. In 1,398 of those
  restarts `readable()` was already true with `applied()` below the acknowledged write (N5).
- P4 v2 261208-194332-2d6d58, base, the read driven at once: 738 cases ok, 17,568 reads, 0 below.
- Liveness: `mutant` (read_applied without `applied_at`) 261208-194339-2afab8 and `unread`
  (without the Driver's read and `applied_at`) 261208-194336-9adaaa, seed 3: both pass (1,176
  reads), also v1's 261208-194014-1e700e. The probe holds even with both waits gone: the tail's
  ranges are queued on the chore by the time the open returns and the read's chore item runs
  behind them. So P4 shows the property and that it holds by the chore's order alone; it does not
  show the Driver read load-bearing in this world.
- Read: group.hh open (271-330) and read_applied (363-389); journal 804b671 sync-mode.md 40-53
  and group-lifetime.md 48-105; consensus f6bc278 DRIVER.md 182, 185; design refound.md 61, 86-96,
  112-119; group_close_mode_test.cc 370-418; refound_test.cc crash_run and cut_serving; the
  APFS A5 log 261208-084413-900323.

### Answers to the lead's questions

1. F1 and F2 are closed. F1: the after-run cuts and the kill rows' later cut reach the window
   (54dd15, cb0c49 pass with them), and both sides of the flush ruling now fail without what they
   test: unlink-unbarriered (the stored path's flush) 9dc7ee, found-unflushed (journal's found
   flushes) 651945. Confirm with `--confirm F1=261208-134037-9dc7ee` (651945 the found-path half).
   F2: the gate is gone and the plain half runs as evidence; confirm with `--confirm
   F2=261208-144115-cb0c49` (6e9440's ctest runs `group_refound_crash_plain`, and the four plain
   mutants 9f2600, 0d838f, 450b79, 9dc7ee are killed by FAIL lines, none by an exit code alone).
2. Yes, for every path. The promise is journal 804b671 docs/mechanisms/sync-mode.md:47-49
   ("`Store::found` flushes the device itself around its table commits and its publication's
   turn, in every mode, so a found is absent or whole after a power cut and durable on return"),
   with group-lifetime.md item 4 (the publication's turn flushes before its write, so every earlier
   turn, the old group's leave included, is durable first) and consensus DRIVER.md:182
   (`create_from_capture` returns once the capture's checkpoint record is durable). It covers
   `founded`: a found that returned in this process, including one run again after a kill
   (target `none` at the restart). It does not cover a found recovered after a kill (target
   `stored`, the found never returned), and that path keeps strata's flush (group.hh:314,
   `if (!founded)`): 9dc7ee kills exactly there (kill at journal cuts 82-83, the restart unlinks
   unflushed, the later cut loses the found with the marker gone). The kill rows' later cut is the
   journal's drive losing its cache with the index's kept (end 1), which is the side that matters
   for both flushes.
3. No finding. A linearizable read cannot be served below the acknowledged write after a
   restart: `read_applied` waits for the Driver's read (DRIVER.md:185: the read index confirmed
   and applied through it), then `applied_at`, then runs on the chore behind the tail's ranges
   (P4: 17,568 reads, 0 below). What a restart does serve early is a prefix read: `readable()`
   turns true at P_H, below the log's tail (P4 v1: 1,398 restarts); that is its documented
   meaning (replication-group.md item 4, sim_test's prefix reads), not a read-your-writes promise
   (N5).
4. An invariant. The bound is one table commit: a clean close made now's syncs (its one shard and
   the commit's directory syncs; the test checks that close leaves the directory alone, so its
   host syncs are the commit alone) plus one per further shard, each record touching at most one.
   At journal 804b671 it is tight (4 + 6 - 1 = 9 measured), so a second commit (3 more directory
   syncs) fails it, as does a commit per record (24, also the second conjunct). It holds at either
   journal without a constant to retune (N6).

### Status of the first review's findings

- F1: closed (above). F2: closed (above). F3: the labels are in docs/mechanisms/refound.md; the
  landing-head A5 rerun is half done: APFS 261208-084413-900323 to -084415-dd6f7d at 941e2e7a
  (bench unchanged to 3d4700ae), but the five ext4 jobs (261208-084410-80ab51, -084410-422398,
  -084411-b3ed09, -084411-af542a, -084412-13a305) are still queued, so A5 has no ext4 row at this
  head yet. Not blocking this lens; A5 stays pending until they run.
- N1, N3: done as recorded in the journal. N2: still open, unchanged (non-blocking).

### Findings

| ID | Blocking | Kind | Finding | Evidence | Fix |
|---|---|---|---|---|---|
| N4 | no | nit | The design's Founded row says it leaves by "journal flush", but a found that returned is not followed by strata's flush any more; only the restart from Founded (the stored path) flushes. Lines 61 and 118 say it right. | docs/design/refound.md:93; group.hh:314 | "journal flush on the stored path only (a restart)" in that cell. |
| N5 | no | gap | Right after a restart, `readable()` is true while `applied()` is below an acknowledged write (1,398 of 17,568 restarts): a reader gated on `readable()` (prefix reads) misses the write until the tail applies. That is the documented prefix meaning and no Xapiand caller uses it today, but the doc does not say it is not read-your-writes. | P4 v1 261208-182520-a33c7b; group.hh:466-469; replication-group.md:147 | One sentence in replication-group.md item 4: read-your-writes is `read_applied`'s; `readable()` gives a prefix. |
| N6 | no | nit | commit_closes' bound takes one commit's fixed cost from a clean close made now, so a per-commit cost that grows for both moves the bound with it; only the shape (one commit) is checked, not the cost. | group_close_mode_test.cc:404-415 | None needed for this quest; the cost belongs to journal's table-commit tests. |

### Not run

- Seeds past 41, other platforms and sanitizers (CI's; not checked at 3d4700ae here).
- A liveness mutant that makes the Driver read alone load-bearing: the chore's order already
  orders the read behind the tail in this world (P4's mutant and unread pass).
- The kill rows' later cut at ends 2 and 3; A5's ext4 rows (queued).
