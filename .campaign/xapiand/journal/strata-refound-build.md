# strata-refound-build: journal

State: waiting on jobs 261208-195232-95bc9c (A3, A4), A5 261208-195309-71ded1 261208-195311-402304 261208-195320-269ab9 261208-195322-158fa5 261208-195325-98aff5 (all at strata:3d4700ae); the correctness review is accepted on master
Quest: .campaign/xapiand/quests/strata-refound-build.md (the lead's; never edit it)

Keep this current and commit it with the work, so a fresh contributor can continue. `campaign
status` reads State and the first step under Next. State is one of: working, waiting on jobs <ids>,
ready for review, fixing <findings>, blocked on <who>: <what>.

## Pin prefix

Linux churn failure (2026-12-07, CI 47789024843 at strata:86a6fd0a, all three Linux rows; macOS
passes): `churn cycle 13 ... 512 B`, checked `0 0 0 0 0 512 -512 0`. Cause: journal dbd0dc4
turn_log.h:473, `std::deque<std::unique_ptr<File>> spares_`, the turn log's spare-segment pool (one
spare here, `spare_segments = 1`). Every segment rotation pops its front (turn_log.h:431-432,
`begin_segment`) and `reclaim` pushes the recycled segment back (turn_log.h:401-404), so the pool's
one element walks the deque. libstdc++'s node is 512 B (64 slots of 8 B), allocated by the push
that fills a node's last slot and freed by the pop that leaves it: when a run ends with the spare
in slot 63 the deque holds two nodes, and the next run's first rotation frees one. libc++ keeps a
spare block, so macOS never sees it (its 4,104 B step is settling cycle 3, unchecked). Local probe
(quiet light, pushes = segments_prepared + segments_recycled, pops = pushes - spares): at the end of
churn cycle 13 pops = 1,407, 1,407 mod 64 = 63 with one spare, the only checked cycle in that
state; the other checked cycles end at 21, 41, 1, 20, 44, 16, 36. This is not pending work: no call drains
it, it recurs every 64 rotations, and no TurnLog call rotates a segment (public: append, stage,
fitting, completed, prepare, stats). Stopped with options under Blocked on; nothing committed on
the pins branch, nothing pushed, no job queued.

Footprint fix round (2026-12-06), pins tip strata:a851295b, pushed, merged into the quest branch
(strata:d436a1fe): option 1 and the churn check (Findings, "Fresh ids", "window split"). Local
(quiet light, ctest's way, syncs issued in the first run): `footprint: ok`; settles in 2 runs
(+131,536 B, -9,216 B), measured run +0 B; first run: idle group own -898 B, closed own 1,703 B,
descriptors 1.02; churn 8 + 8 cycles of 128 fresh ids, settling past-index growth 9,216 0 0 4,104
0 0 0 0 B, checked 0 B in all 8. Leak mutant (a `std::set` node per destroyed id in `~group`):
churn cycles 8-15 each +2,560 B past the index, FAIL; the same-id measured run still +0 B, so the
churn is what sees a keyed leak. Jobs: build-test 261206-233910-732e0b, mutant probe
261206-233929-ff719d (passes when the footprint fails in the churn).

Branch quest/xapiand/strata-refound-build-pins from main strata:f833f5ef: strata:7b702687 the four
pins, strata:a1501e98 the PosixIO migration, strata:dada5300 reopen_damaged, strata:daa10de8 the
first warm-up, strata:dd7421c2 the group warm-up and view-table sweep (not pushed, not merged into
the quest branch yet). Not landable: group_footprint still fails at the tip.
- At strata:daa10de8 (probe 261202-071834-c35b27): ours 480 B, closed row -225 B. Cause 1, found
  and fixed in strata:dd7421c2: journal's view table (Host::group_io) keeps dead ranges (56 B
  multimap node, 112 B make_shared Range) until it doubles since its last sweep (sweep floor 64);
  the warm-up's 128 dead ranges were swept by the bare rows' opens, inside the rows' window, so the
  rows read -225 B and "ours" +480. Fix: warm a power of two at or past the peak (threshold equals
  the warm count), then a sentinel row whose open sweeps them all; 56 and 112 B now balance and the
  closed row reads +111 B.
- Left (local runs, 64 groups): ours 152 B, closed and destroyed +263 B. Owner (TRACE=72): 71
  TurnLog map nodes (72 B, `TurnLog::Nodes<map<seq, Live>>::put`, never-shrunk `spare`) in the
  groups' window against -64 in the rows'; warming with 128 groups instead of rows changes
  nothing (same 856 B retained per warmed group). A 2x warm of rows (256) cut it to 62 B, left
  by one 4096 B deque block of `TurnLog::reclaim` (reclaimed segment files) in the groups' window.
  Both are journal's turn-log capacity, not strata's; the warm-up does not yet reach their peak,
  and the -64 in the rows' window says some of those nodes are freed, so `spare` is not the only
  owner. Next: count TurnLog live records per phase (or ask Detent how Nodes and reclaim are
  bounded) before choosing the warm-up; the zero bound stays.
The obsolete build-test at strata:daa10de8 (261202-071828-6d434c) was cancelled.
- The lead's ruling (warm-up cycles until one adds no bytes, at most 8) at strata:cae2f8cf on the
  pins branch (not merged, not pushed, no build-test: it fails locally). COUNT fresh-id groups per
  cycle never settle (8 cycles: 54032, then about 1,000 B per cycle of 64 closed ids). Reopening
  the same groups, as many as the run's peak (64 rows + 64 groups), settles in 2 cycles (131040,
  -9216 B), but the measurement still fails, ours 624 B, closed row -225 B: the last cycle's 64
  dead view ranges are swept by the bare rows' opens (56 and 112 B, -64 in the rows' window, the
  view-table finding above), and 192 TurnLog map nodes (72 B) land in the groups' window.
  Options for the lead: (a) the cycle is the run's own sequence (rows then groups), measured on
  the settled cycle, so every sweep and pool falls where it fell before; (b) the ruling's cycle plus
  a sentinel row after it to sweep the dead ranges (the view-table fix), and TurnLog's nodes to
  Detent's journal-turnlog-shrink. Recommend (a): it needs no knowledge of journal's thresholds.

## Doing

Full sweep failure, 2026-12-08: `crash seed=1-41 full` 261208-104955-ac319b at 418c8bb6, 656
cases, 3,133 FAIL lines, all "the acknowledged write survives" (crash_run's first-restart check,
full mode, quorum rows only). Read from its log:
- Every failure is in the 15 seeds whose first re-found is NOT refused (3, 8, 11, 16, 19, 21-25,
  30, 36, 37, 39, 41: about 208 FAILs each); every such seed fails, and no seed that refuses then
  re-founds again (416 cases) fails. The cuts that fail are early, in the close (two disks:
  journal cuts 5-20 and index cuts 1-10; one disk: index cuts about 1-20), kill and power alike.
- No earlier full sweep ever ran those seeds. Round 0's full sweep (570f29) was seed 1 only.
  Round 1's seeds 1-16 job (da5b50) never ran (failed 127 on quoting). 8ffd0ea's 820/820 was the
  plain sweep, which skips this check (`!c.plain && acked`).
- Of round 2's four changes, two cannot reach this check: the after-run cuts run only in uncut
  runs, and the kill rows' later cut runs after the check. The found-path flush runs only past
  a marker, after these cuts. That leaves the journal pin, or a failure that was always there.
Probes, light, no `--for`, `crash seed=3 full two kill distinct quorum journal` (fails at cuts 5-20
at 418c8bb6):
- 261208-115207-c694f0 at ca78f4b1 (round 0: journal a2f10bf, found-path flush kept);
- 261208-115137-1f4e00 at 418c8bb6 with journal a2f10bf (FETCHCONTENT_SOURCE_DIR_JOURNAL, `--ref`);
- 261208-115148-b05c25 at 418c8bb6 as is (the control).
(261208-115130-a05325 was cancelled by b05c25's identical command; c694f0 replaces it.)
Reading: c694f0 fails means it predates this round, so neither the pin nor the flush caused it.
c694f0 passes and 1f4e00 fails points at round 1's strata changes. Both pass and b05c25 fails
points at the pin. Only kill rows fail with nothing lost on a kill, which says the restart's
`applied()` sits below an acknowledged write, so check that first: whether the check reads
`applied()` before the old group's open replays the log (the test's model), or the write's
record really is missing (a loss).

Result: all three probes fail the same, 16 FAILs at journal cuts 5-20, so the failure predates
this round (not the pin, the flush or the new cuts). Diagnostic 261208-122435-54e99d (scratch
branch diag/refound-acked, strata:ffc2d6d9, not pushed): at each failing cut the write was placed
at 6@1 with a verdict, the restart serves the old group (status stored, no marker) with applied 5
= recovered 5, the node's log holds 6@1 "P|w|in flight", and after `w.settle(false)` applied is 6.
So the test's model is wrong, not a loss: the old group opens at strata's head and applies the
log's tail as it settles, and the check read `applied()` at the open. Seeds that refuse first
passed only because their reopen and settle put the write under the re-found's checkpoint. Fixed
at strata:3d4700ae: the check runs after the old group settles, and at the open for the target
(its base holds the write). Iteration probe on the 15 seeds: 261208-123005-a640bb.

Fix round 2, 2026-12-08 (msg-739: journal-record-order landed on journal main 804b671; its L7,
journal:08893ef, orders a killed process's last turn ahead of the open record). Commits (strata):
219acadb pins journal 804b671, deletes the gate (refound_test.cc's BLOCKED path and exit 77,
ctest's SKIP_RETURN_CODE, refound_mutants.py's skip, the docs), puts the kill-then-power cut in
every kill row (no `later` word: each kill restart that serves the target takes a power cut of the
journal's drive), runs the four plain mutants on the whole `crash plain` and `unlink-unbarriered` on
`crash plain kill`, and moves found-unflushed's journal.h edit to journal's `TurnOrder`; 941e2e7a
merges strata main (placement root records, disjoint). group.hh is untouched: the found-path flush
stays dropped, `group::close` and `flush_around_commits` unchanged. Pushed.

build-test 261208-084326-ec54b1 failed 1 of 153: `group_close_mode_modes`, "in one table commit:
host 9 syncs, 33 mutations ... one close made now: host 4 syncs". The expectation, not a gap: the
check held one `commit_closes` to records + 1 syncs, journal a2f10bf's table commit (`sync_files`
of the shards, one `sync_directory`). Journal c49ac00 ("Order every table commit") and 3a2b81c
("Sync the directory after every commit's ordering points") make `Host::commit` order the shards
and directory, order the directory after the renames, then sync it: three directory syncs per
commit, so a clean close made now costs 4 (1 shard + 3) and the batch of 6 records 9 (6 shards + 3),
still one table commit, fewer syncs than 6 closes (24). A close syncs more than before, not less.
Fixed at strata:418c8bb6 (test/group/group_close_mode_test.cc, in the file set via test/**): the
bound is a clean close made now's syncs plus one per further shard, and fewer than a close per
record, true at both journals (a2f10bf: 2 + 5 = 7 = records + 1). Detent's lead flagged the same
failure at journal 10168c3; the cause is journal's ordered table commit, no change to
`group::close` or `flush_around_commits`.

Chain (all at 941e2e7a, slot xapiand-strata-refound-build): build 261208-084138-c02201; `crash
seed=1-41 full` 261208-084145-bf72d9 (A1); `crash seed=1-41 plain` 261208-084152-99e636 (A1: split
journal and index cuts, the cuts once the target serves, the kill rows' later cut, no gate); cases
261208-084159-ae0369 (A2-A4); fifteen mutants after it, each `--fails-without`: close-unbarriered
eceb7b, close-index-unflushed 3e5d3d, close-flush-early 13afda, unlink-unbarriered b97983,
found-unflushed 070a43, marker-unsynced 8d4e7c, marker-unordered 0301c3, marker-after-delete
a1f976, unlink-before-found 570d65, id-only e4a95f (A1, all 261208-0842xx/0843xx); identity-kept
261208-084256-20353e (A2); found-empty 261208-084301-fc3736, marker-on-released
261208-084306-e0f369 (A3); voters-unchecked 261208-084312-8b0909, target-unchecked
261208-084317-ce1ba3 (A4). build-test 261208-084326-ec54b1 (verify, no `--after`: same slot).
A5 reruns at 941e2e7a (exclusive): ext4 build 261208-084410-80ab51, runs -084410-422398,
-084411-b3ed09, -084411-af542a, -084412-13a305; APFS -084413-900323, -084414-a12a75,
-084414-b39b18, -084415-dd6f7d.

Review findings (Xapiand:af1680774), answered by id; the confirming jobs are this round's:
- F1 (blocking): fixed. The cuts once the target serves (round 1) plus, now, the kill rows' later
  power cut reach the window the stored path's flush guards. Confirming (at 3d4700ae): `crash seed=1-41 full`
  261208-123655-dd7456 and `crash seed=1-41 plain` 261208-123658-87c2ab pass with them;
  unlink-unbarriered on `crash plain kill` 261208-123715-4e9c86 and found-unflushed on `crash
  plain after` 261208-123718-5210e5 must fail with a FAIL line.
- F2 (blocking): fixed. The gate is gone (no exit 77 anywhere, no SKIP_RETURN_CODE, no skip in
  refound_mutants.py): ctest's `group_refound_crash_plain` passes or fails. Confirming: build-test
  261208-123753-6e9440 (the plain sweep runs, not skipped), `crash seed=1-41 plain`
  261208-084152-99e636, and the four plain mutants on the whole `crash plain`: close-unbarriered
  261208-084209-eceb7b, close-flush-early 261208-084217-13afda, marker-unsynced
  261208-084231-8d4e7c, unlink-unbarriered 261208-084221-b97983.
- F3 (non-blocking): done in round 1 (docs/mechanisms/refound.md's bench paragraph, A5 row: what
  each counter counts per platform, batched shares turns not strata's flushes); A5 measured again
  at the landing head: 261208-084410-80ab51 to 261208-084415-dd6f7d.

Earlier, fix round 1:

Its Evidence rows and round 0's (superseded by round 2's, kept for their numbers; A5's counters
are what each platform's row counts):

* A1 (fix round 1, at strata:411c5956, pending): build 261208-073714-2e43e4; full sweep with the cuts once the target serves 261208-073716-020929; split index cuts plain seed 1 261208-073718-bb9c4f; cuts once the target serves, full and plain, seeds 1-16, 261208-073719-da5b50; build-test 261208-073729-e5106b. Fails without: found-unflushed 261208-073721-01b3ba (the after-run cut sees journal's found flushes go); close-unbarriered on `crash seed=1 plain two power distinct none split journal` 261208-073723-416d10 (the narrowed gate lets its torn-artifact cuts fail). Rerun at 411c5956 (the mutants script changed): marker-unordered 261208-073839-96b31a, close-index-unflushed 261208-073843-3c854f, marker-after-delete 261208-073848-a1e3b6, unlink-before-found 261208-073853-fa44f2, id-only 261208-073858-b1dcec. A2: cases 261208-073827-1b0c3d; identity-kept 261208-073903-2cd2eb. A3: 1b0c3d; found-empty 261208-073908-81d0cb, marker-on-released 261208-073912-7f32ef. A4: 1b0c3d; voters-unchecked 261208-073916-41a4ed, target-unchecked 261208-073921-705e69.
* A1 (round 0): at strata:ca78f4b1, all passed: sweep full 261208-042114-570f29, split index cuts plain seed 1 261208-042115-815033, build-test 261208-042057-c646c3 (crash_plain skipped: 56 BLOCKED, gate probe 261208-042137-03b0c0, exit 77, 0 FAIL). Fails without (each exit 1, a FAIL line from the test, 0 build errors): marker-unordered 261208-042232-e069d7 (30 FAIL, torn marker), close-index-unflushed 261208-042232-c3017d (16 FAIL, index older than the journal on split index cuts), marker-after-delete 261208-042233-0ab47c (30 FAIL, full two kill: holds no group), unlink-before-found 261208-042233-6dd0cc (30 FAIL, the uncut run does not serve the target; crash full kill), id-only 261208-042234-9aacf9 (4 FAIL, chained ids). Plain power rows: Blocked on (journal-record-order); at journal 8ffd0ea the head passes them all, 261208-052351-120e20 (seeds 1-41: 820 ok, 0 FAIL, 0 BLOCKED). The four plain mutants wait on the pin
* A2: 261208-042114-d45190 (cases, passed); fails without: identity-kept 261208-042235-29bf91 (exit 1, 6 FAIL: (a) the old copy's journal is not refused)
* A3: 261208-042114-d45190 (cases, passed); fails without: found-empty 261208-042235-4abd81 (exit 1, 2 FAIL: the target reopens on a truncated bundle), marker-on-released 261208-042236-c0f8c5 (exit 1, 10 FAIL: the marker's bundle misses the placed write)
* A4: 261208-042114-d45190 (cases incl. open-rules 2 and 3, passed); fails without: voters-unchecked 261208-042237-d27ec2 (exit 1, 8 FAIL: two voters, no refusal before IO), target-unchecked 261208-042237-2e1153 (exit 1, 8 FAIL: held target id, no refusal before IO)
* A5: Drive flushes per group, comparable across platforms (APFS: F_FULLFSYNC; ext4: fsync + fdatasync + syncfs, since each ext4 fsync and fdatasync flushes the drive's cache too): APFS re-found 27.35 serial, 26.08 batched, open 17.11 and 13.15; ext4 re-found 30.35 and 29.08, open 17.11 and 13.15. The batched arm runs each phase's groups at once and shares the journal's turns, not the re-found's flushes: each `refound` and each found flushes its own devices. At ca78f4b1 the open still flushed the journal before every unlink (dropped on the found path at 3a560844); A5 is measured again at the landing head (journal pin). Raw counters: strata:ca78f4b1, exclusive, full mode, 4 runs x 250 groups per arm (1,000 per arm), per group mean (range, sd). APFS (macOS host; syncs = fsync and barrier calls, flushes = F_FULLFSYNC) 261208-042119-7c7630, -042119-6f70d6, -042120-7aed37, -042120-2ebe88: re-found serial 463.2 ms (456.6-477.5, 9.7), 24.35 syncs, 27.35 flushes; batched 467.7 ms (415.2-550.7, 59.2), 24.06 syncs, 26.08 flushes; open serial 238.8 ms (201.4-279.8, 42.0), 10.11 syncs, 17.11 flushes; batched 158.5 ms (156.6-163.9, 3.6), 10.07 syncs, 13.15 flushes. ext4 (Linux VM, 8 vCPU, virtio cache=none; fsync 4 KiB median 1.02-1.18 ms; syncs = fsync and fdatasync, flushes = syncfs, so full-mode fsync's own cache flush is in syncs) build 261208-042116-b6a851, runs -042116-1a1fdc, -042117-c17358, -042117-949c1e, -042118-9ae318: re-found serial 27.8 ms (27.3-28.0, 0.3), 27.35 syncs, 3.00 flushes; batched 26.2 ms (25.8-26.6, 0.3), 26.08 syncs, 3.00 flushes; open serial 16.5 ms (15.8-17.8, 0.9), 12.11 syncs, 5.00 flushes; batched 11.9 ms (11.5-12.1, 0.3), 10.11 syncs, 3.04 flushes. Batching on APFS saves nothing on the re-found (one batched run at 550.7 ms) and 34% on the open; on ext4 6% and 28%. Counts are identical across the four runs of each filesystem
* A6: docs/mechanisms/refound.md (strata:cff9d804, strata:c7bf2221)

Fix round 1, 2026-12-08 (correctness review Xapiand:af1680774, CHANGES; lead's rulings in the
assignment). Commits (strata): 3a560844 the cuts once the target serves, the found-path flush
dropped, the narrowed gate, the mutants script; ad1d76f9 docs (mechanism note, design D3, bench);
adf86947 the kill-then-power cut behind `later`; 411c5956 refound_mutants.py takes a case.

Review findings, by id:
- F1 (blocking): fixed. Each power row without `split` now also cuts the power once the target
  serves (crash_run at k = after_run, cut_serving): the journal's drive loses every unsynced byte
  with the index's kept, the reverse, and both by the coin (one disk: that disk, and the coin);
  the restart must serve the target again. Flush ruling: journal documents a found durable on
  return (8ffd0ea and a2f10bf docs/mechanisms/sync-mode.md: "Store::found flushes the device
  itself ... a found is absent or whole after a power cut and durable on return"; group-lifetime.md
  item 4; consensus f6bc278 DRIVER.md: create_from_capture returns once the record is durable), so
  strata's flush before the unlink is gone on the found path (rule 3). It stays on the stored path
  (rule 4, a marker and the target stored): that found may be one a kill cut before it returned,
  its record recovered from the drive's cache, which no "durable on return" covers. Probe
  261208-071907-94ff33 at 3a560844: `crash full after` and `crash plain after` pass (0 FAIL);
  `found-unflushed` (journal's four found flushes removed from the build's journal source: the two
  founding table commits' and the publication turn's) is killed, 12 FAIL, all "cut once the target
  serves" (journal's drive loses its cache: "a power cut once the target serves keeps the target";
  both by the coin: "storage fenced outside worker"). P3's edit alone (host.h's two founding
  flushes, strata's found-path flush gone) passes `crash plain after`: the publication turn's
  flushes (journal.h `stage(..., founding_)`, turn_driver.h's flush after the barrier) still make
  the found durable on return, so P3's journal copy was not a found without flushes.
- F2 (blocking): `refound_mutants.py` reads exit 77 as "skipped by the gate, 0 failures
  (survives)" and returns 0 (3a560844). The gate now matches only journal-record-order's two
  signatures (restart_refused): the close's table commit torn under the marker (marker 1, both ids
  `lost`, "the journal holds no group under strata's durable head"), and no marker with the old
  group stored and "artifact metadata read made invalid progress". "unsupported artifact format"
  and "the turn log lost this group" (P1's close-unbarriered, split journal cuts 23 and 27) now
  fail. Probe 261208-073236-710122 at adf86947: `crash plain` exits 77 with 0 FAIL and the same
  56 gated cuts as ca78f4b1 (52 torn close, 4 empty artifact); `crash full` 0 FAIL.
  The plain half (gate deleted, `crash seed=1-41 plain`, the plain mutants) stays Blocked on.
- F3 (non-blocking): done in docs/mechanisms/refound.md (bench paragraph) and the A5 row below:
  drive flushes per platform (APFS: F_FULLFSYNC; ext4: fsync + fdatasync + syncfs), and the
  batched arm shares the journal's turns, not strata's flushes. A5 reruns at the landing head.
- N1: the design's Marking row no longer promises a sweep of `rf.tmp` (the next marker write
  truncates it); no code change.
- N2: not fixed. A flush error after the marker's rename needs a faultfs flush-error case and a
  fence or a removal; recorded as open in Next.
- N3: noted in docs/mechanisms/refound.md beside close-cut (strata-close-flush-both-devices).

New finding (adf86947): kill then power. A kill's restart that serves the target, then a power
cut of the journal's drive (cut_serving end 1), fails in both modes at journal a2f10bf (probe
94ff33, seed 1): full two disks journal cuts 72 and 75, one disk index cuts 91 and 94; plain also
24 and 36; the restart refuses with "the journal holds no group under strata's durable head" and
the target `lost` or `none`. A kill keeps bytes no sync reached; faultfs's `flush_device` settles
only synced (staged or pushed) bytes, and journal's recovery reads the kill's unsynced record as
durable and builds on it. The re-found is only where the sweep sees it. Moved behind the word
`later` (out of ctest). Attribution, probe 261208-073236-710122: with ca78f4b1's group.hh (the
flush before every unlink) `later` fails too: full mode the same 16 cuts (72, 75; 91, 94), plain
12 FAIL + 4 BLOCKED at 72, 75, 91, 94. At the head plain fails at 24, 72 (two disks) and 36, 91,
94 (one disk): cuts 24 and 36 fail only without the found-path flush, 75 only with it. Read: in
cut 24 a kill before the marker, then the Serving-old second re-found completes in the restarted
process and the later cut loses its unflushed tail (the target's turns after the found); the
journal then reads the target `lost`, damage where a torn tail should be. The found-path flush
masks that in this class; it does not fix the class (72/75/91/94 fail with it). Open, Blocked on.

Session 2026-12-08 (fresh contributor, triage of the strata:9748b770 round). Commits (strata):
32885ebf the bench's Linux sync seam, ca78f4b1 the plain sweep's gate (test, ctest, mechanism note).

Triage at strata:9748b770:
1. build-test 261207-103904-83bb73 (exit 8): one test, `group_refound_crash_plain` (crash plain,
   seed 1, 20 configurations). CI 47892324730's macOS arm64, macOS x86_64 and FreeBSD rows fail
   the same test with the same 30 FAIL lines (deterministic; the local log is a tail of them).
   Two classes, both the journal's, neither this quest's:
   - 26 "the journal holds no group under strata's durable head P_H = 7", all `[marker 1, old id
     status 3 incarnation 0, target status 3]`, all equal ids: two power equal (none, quorum)
     journal cuts 47-50 and index cut 19; two power equal split journal cuts 34, 35, 40, 46, 48,
     52; one power equal none index cuts 55-58. Status 3 is `GroupStatus::lost` with incarnation 0:
     the slot's table shard torn, the same id deleted and founded in it. Mechanism: journal's
     table commits (close, delete, found) rename `.pending` with no ordering point in plain mode,
     so the drive keeps the rename over lost bytes (journal:c49ac00's message: "a power cut after a
     close ... tore the shard and lost every group of its slot").
   - 4 "artifact metadata read made invalid progress", `[marker 0, old id status 1 incarnation 1]`:
     the split rows (only the journal's drive loses its cache), journal cut 25 of 77, both ids and
     ack levels. The marker is not yet written; the old group is stored and its reopen reads a
     checkpoint artifact whose header returns 0 bytes (journal artifact.h:415, `count == 0`): the
     record naming the artifact reached the platter, the artifact's bytes did not. strata writes no
     journal artifact (consensus's checkpoint stages them through journal's TurnDriver); the
     ordering is journal's (journal:08d2242 "Order a checkpoint publication's artifacts ahead of
     its record ... strata's sweep: 748").
   Proof that both are the journal's: Detent's job 261207-181251-321206 ran this exact strata
   commit (9748b770) with only journal moved to 8ffd0ea (`--ref`), `crash seed=1-41 plain`: "820
   cases: ok", 0 FAIL lines, 0 "holds no group" (read from its log). Same strata code, journal
   alone changed, every plain row passes, including the 30 above.
2. CI 47892324730: linux-asan-ubsan, linux-tsan, linux-x86_64-gcc, linux-x86_64-clang and
   linux-arm64-gcc never reached a test: `bench/refound/refound_cost.cc:81` called completion's
   Linux `replace_sync_calls` with two arguments (it takes fsync, fdatasync, writeback, syncfs).
   No sanitizer finding. This quest's (the bench is C6's, strata:c7bf2221); fixed at
   strata:32885ebf (fdatasync a sync, syncfs the device flush, the writeback hint uncounted).
   It also explains the ext4 build's hidden failure (Findings, "ext4 jobs"): the VM is Linux.
   No fails-without job can show it on this macOS host (the call compiles here); CI's five Linux
   rows at the new head and the ext4 VM build are its evidence.
3. A5: the queued ext4 jobs (261206-234008-804588 build, -234011-81fc3e, -234023-ca342b,
   -234025-685835, -234027-d120e7 runs) are at strata:7ab89b68, whose bench does not compile on
   Linux: invalid, so rerun at the head (the rerun cancels them). They sat queued ~1.5 days,
   exclusive and starved. The APFS four (261202-071937-4f5002, -071942-4fdb74, -071947-07a404,
   -071953-06310f) ran strata:7a820055, before strata:9748b770's extra index flush: rerun.
4. The gate (strata:ca78f4b1): a plain power cut whose restart meets the journal's own torn
   records (an id `lost` in the host table, or "artifact" in the open's error) prints `BLOCKED on
   journal-record-order [...]` with the same detail the FAIL line had and counts apart; the run
   exits 77 (ctest SKIP_RETURN_CODE: "skipped") only when those are its only failures, and 1 on
   any other. Narrow on purpose: "faultfs open: No such file" (the missing artifact, 704 of the
   41-seed sweep at a2f10bf, none at seed 1) still FAILs, since it cannot tell the journal's
   directory from the index's. The gate goes at the pin bump (Next 2).
5. Lead's question (gate probe 261208-042137-03b0c0: exit 77, 0 FAIL, but 56 BLOCKED, not 30).
   Cause: the 30 at strata:9748b770 were a print cap, not the failure count. world.hh's `check`
   prints only the first `failures_shown = 30` failures (a `seed=` sweep raises it); the BLOCKED
   lines print each. The run is the same: every configuration has the same writes and cuts at
   both commits (two disks 77 journal + 22 index, 101 cuts; one disk 99 index, 100 cuts), and
   ca78f4b1 changes only the test's reporting and the bench. In configuration order the first 30
   of the 56 are exactly the 30 FAIL lines CI printed at 9748b770 (two-disk 26, then one power
   equal none index 55-58); the other 26 (one power equal none index 59-69, one power equal quorum
   index 55-69) are the same signature (`marker 1`, id `lost`, incarnation 0) and were cut off by
   the cap at 9748b770 too. Detent's 261207-181251-321206 (strata:9748b770 + journal 8ffd0ea,
   seeds 1-41, cap raised) printed 0 FAIL, so they passed there.
   Probe at the head, as asked: 261208-052351-120e20, `crash seed=1-41 plain` at strata:ca78f4b1
   with journal 8ffd0ea (`--ref`): expect 820 cases ok, 0 FAIL, 0 BLOCKED, exit 0. Any FAIL or
   BLOCKED there is this quest's.

Session 2026-12-07 (after the reset). Commits (strata): 56346aa7 main merged (close mode; group.hh
auto-merged, the re-found's close keeps `Close::now`; 31 group ctests pass locally), fef3766d
close-cut and the seeded sweep, 7d5118b3 the marker's ordering point, 9748b770 the index flush
after the close's commits, split cuts, `points` (C3), docs.

msg-684 Decision (the marker's device flushes), measured locally (quiet light), `crash seed=1-41
plain power` (16 configs x 41 seeds), each failed restart annotated [marker, old id status, target
status]; scratch builds of journal 416c509 (Detent's delete fix) and of 416c509 with
`close_into_table`'s `commit(groups, Order::ordered)` (one line, "close-ordered"):

| journal | FAIL | "holds no group" (marker 0 / 1) | old group's open fails (artifact, missing file) |
|---|---|---|---|
| a2f10bf | 2,250 | 1,182 (412 / 770) | 1,068 |
| 416c509 | 1,532 | 464 (412 / 52) | 1,068 |
| 416c509 + ordered close | 748 | 0 | 748 |

1. The 'marker 0' refusals are journal's plain close, not the marker: status 3 incarnation 0 is a
   damaged table shard (`Host::commit` with `Order::none` renames `.pending` over bytes still in
   the drive's cache). `close-cut` reproduces it with no re-found: a plain close, then a power
   cut, leaves the group lost in 7/32 two-disk and 3/32 one-disk seeds at a2f10bf and at
   416c509; 0/64 when both devices are flushed after the close; 0/128 with the close ordered.
   One-disk cuts tear too, where the marker's flush already covers the journal's device: no flush
   at the marker reaches a cut inside the close. Ask (Blocked on): journal's close commit ordered.
2. One device suffices at the marker for the journal's side: after the marker the old group reads
   closed, or released when a cut lost the close record, and both go forward (Lifecycle, Marked).
3. But the index needs a flush earlier: each drive orders only its own cache. New `split` cuts
   (only the cut device loses its cache) on 416c509 + ordered close, seeds 1-41: 864 "index older
   than the journal" refusals without an index flush after the close's strata commit (the
   journal's close record forgot the log through P_b, the index lost P_b), 0 with it
   (strata:9748b770, `flush_around_commits`; mutant `close-index-unflushed`).
4. The 9 aborting seeds (hunt row) were strata's: `write_marker` synced `rf.tmp` and renamed it
   with no ordering point; a cut kept a torn `rf` and the boot's `read_marker` threw uncaught
   (seed 7, two power distinct, index cut 17). Fixed at strata:7d5118b3; `marker-cut` (64 seeds,
   576 cuts) none torn; mutant `marker-unordered` killed locally.
5. Left: 748 failures, all marker 0 with the old group stored: its reopen fails on a journal
   artifact. Named (faultfs patched in a scratch build to print the path): `faultfs open
   g0000000000000005-artifact-00000000000000010000000000000003: No such file` (seed 3, split
   journal cuts 21-28), and torn ones ("unsupported artifact format", "artifact metadata read made
   invalid progress"): the journal's own record names a checkpoint artifact whose file or bytes
   its drive lost. On split cuts only journal cuts fail (376), never index cuts. `close-cut` with
   a write before the close (no re-found) shows the same three messages, so it is the ordinary
   plain checkpoint's publication, journal-internal (Blocked on, ask 2).

Round evidence at strata:9748b770 (submitted 2026-12-07): plain 261207-103713-66fa28 (A2-A4: all
default cases), 261207-103719-6940c3 (A1 crash full), 261207-103725-c4732b (A1 split index cuts,
seed 1); mutants (fails-without) A1 marker-unordered 261207-103750-fd982e, close-index-unflushed
261207-103756-cc5824, marker-after-delete 261207-103802-10c179, unlink-before-found
261207-103808-6dec5b, id-only 261207-103813-371363; A2 identity-kept 261207-103820-112fb5; A3
found-empty 261207-103828-e4cd14, marker-on-released 261207-103839-9ff587; A4 voters-unchecked
261207-103847-0c7491, target-unchecked 261207-103855-926c47; verify build-test
261207-103904-83bb73 (group_refound_crash_plain fails there: Blocked on). Local before submit:
`group_refound_test` 60 cases ok (points: 31-32 events per run, 29-30 marked at once, 2 refused
then again, both ids, seeds 1-2), split index seed 1 4 cases ok, mutant marker-unordered killed.
Scratch data (sweep outputs, tally.sh, the journal clones and builds):
~/.scratch/xapiand/strata-refound-build (until 2026-12-14).

Earlier:

Footprint fix round done (Pin prefix, above); waiting on its jobs and on the lead's ruling on the
churn bound and the window split (Blocked on). A5: APFS measured (Evidence), ext4 rerunning after
the vm.sh fix (strata:7ab89b68).

Earlier: A2/A3 probe 261202-071857-a0efcc at strata:7a820055 failed; both causes were the test's, fixed at
strata:1718157e:
- `records` segfaulted (139): it took oracle's digest of the closed old group, whose file set the
  close lets go of (`file_set::close` sets `io_ = nullptr`, group.hh:771). The digest is now taken
  before the re-found, the bundle's as a replay through P_b. Then two of my own checks were wrong:
  the write after was placed after a restart (which elects again: (P_b + 2 or 3, T_b + 2^32 + 2 or
  3)); placed before it, it lands at (P_b + 2, T_b + 2^32 + 1) as the design says; and the restart's
  digest was read before recovery applied the write (now waited for). Locally: 8 cases ok.
- `old-copy` aborted (134) on `journal::Corruption: foreign host layout`: the world booted the copy
  (world id 101) with host identity 'N'+101, so journal refused node 1's host directory. That is
  not C2's refusal: a byte copy restored as node 1 opens its own host. The outsider now opens its
  node's host as that node; then (a) is refused at recovery ("checkpoint fixed configuration
  mismatch") and (b) runs 20 elections with 573 and 599 frames refused at hello, 0 admitted.
  Locally: 2 cases ok.


T2 part 3 (this session): the pin prefix (above); A3 `records` and A2 `old-copy` with mutants
`found-empty`, `marker-on-released`, `identity-kept` at strata:7a820055 (not yet built: the host
sat at load 54, so the first build is probe 261202-071857-a0efcc, slot strata-refound-a23); A5's
four APFS jobs queued (exclusive, 250 groups per arm, full mode, `--inputs` the bench and headers):
261202-071937-4f5002, 261202-071942-4fdb74, 261202-071947-07a404, 261202-071953-06310f. Untagged:
`--for A5` is held until State is ready for review; they are measurements and carry by inputs.

Round 1 (part 2):

T2 (design step 3) round 1 at strata:c7bf2221, pushed:
- strata:d7e4e353 Left, `refound_pending`, `refound_finish`; the marker's codec in refound_marker.hh.
- strata:f59bd586 the three device flushes (D3) and the open's rules 1-3 in group.hh.
- strata:cb7bc445 tests: C1 sweep (ctest `group_refound_crash_full`/`_plain`), chained ids,
  open-rules, old-open (its abort fixed, Findings); the seven C1 mutants.
- strata:cff9d804 docs/mechanisms/refound.md (A6).
- strata:fed2e8f9 the sweep made non-vacuous (Findings); plain mutants on a passing case.
- strata:c7bf2221 bench/refound/refound_cost.cc (C6).
- strata:c43ae091 reopen_damaged fixed after the pin move (msg from the lead; Findings).
Commits 1 and 2 each built `group_refound_test` in a scratch worktree (commit 2's build was cut
short when I removed that worktree; its headers equal HEAD's, which builds whole).

Local (quiet light, strata:c7bf2221 tree): the seven C1 mutants each killed (exit 1); `group_refound_test` 45 cases ok; `crash full` 16
configurations ok; `crash plain` 15 of 16 ok, `plain two power distinct` fails at journal cuts
53-74 (Blocked on); bench smoke, 8 groups, ok.

## Next

1. Wait for 261208-195232-95bc9c (A3, A4) and A5's ext4 build 261208-195309-71ded1 and runs
   261208-195311-402304, -195320-269ab9, -195322-158fa5, -195325-98aff5 (all at strata:3d4700ae); on
   a pass, nothing else changes in the Evidence table. The correctness review is accepted.
2. Delete the scratch branch diag/refound-acked (strata:ffc2d6d9, local only) once the round lands.
3. close-cut stays out of ctest (strata-close-flush-both-devices); hunt row "process-history
   dependence" not examined.

## Follow-ups

The review's non-blocking notes N4-N6 (strata-refound-build-correctness.md), recorded, not fixed:

- N4 (nit): docs/design/refound.md:93, the Founded row says "journal flush"; only the restart from
  Founded (the stored path) flushes. Wanted: "journal flush on the stored path only (a restart)".
- N5 (gap): after a restart `readable()` is true while `applied()` is below an acknowledged write;
  replication-group.md item 4 should say read-your-writes is `read_applied`'s and `readable()` gives
  a prefix.
- N6 (nit): group_close_mode_test.cc:404-415, commit_closes' bound checks one commit's shape, not its
  cost; the cost belongs to journal's table-commit tests.

## Findings

- Fresh ids (ruling c6fd29806, 2026-12-06): the owner of the ~16 B per destroyed id is journal's
  Host group-table index (journal dbd0dc4, include/journal/host.h), not strata. `Host::commit`
  (host.h:529) writes a slot's shard; a slot's first write inserts its root node into `nodes_[slot]`
  (host.h:578, an 8 B vector block) and pushes it on `orphans_[slot]` (host.h:562), whose `clear()`
  (host.h:566) keeps the 8 B capacity. GROUP_FOOTPRINT_TRACE=8 over two fresh cycles: 116 live 8 B
  blocks, 57 `vector::insert` and 59 `vector::push_back`, both under `Host::commit` from
  `Host::commit_transitions` in `TurnDriver::start`. Per fresh cycle the 8 B blocks are 2x the
  table slots its ids first write (`host_detail::slot`, host_table.h:102; 24 cycles of 64: 126 for
  64 slots, 122/62, 118/63 ... 92/49); nothing else grows.
  Bounded: `host_detail::slots` is 4096 (host_table.h:87), so at most 4096 x 16 B = 64 KiB per host.
  Past that, `nodes_` grows only when a slot's shard splits past `leaf_bytes` (4096 B of entries):
  8 B per on-disk shard file, an index of the table's files, which keep every closed or deleted
  group's entry by design (`filed`, host_table.h:240). Measured: 32 fresh cycles of 128 ids (4,096
  ids, local, nosync): every cycle's growth is exactly 16 B x slots first written, except two
  one-time pool steps (cycle 0: 128 TurnLog map nodes of 72 B, +9,216 B; cycle 3: one TurnLog
  reclaim deque block, +4,104 B). Past the slot index, 0 B per id.
- The measured run's window split (same ids, settled): the groups' window still reads +481 B per
  group past the closed row: 56 B view-table nodes, 112 B Ranges and 72 B TurnLog nodes, each +64
  in the groups' window and -64 in the rows' window. The journal frees them lazily, in the next
  run's rows window (the view table's sweep, the turn log's node pool): the run as a whole adds 0 B.
  So no window split can read 0 B for a destroyed group while the journal sweeps lazily; the zero
  is checked over the measured run (Rulings).
- ext4 jobs (A5): 261202-072859-ca173f (the build) and its four runs measured nothing. The VM's
  build failed ("ninja: build stopped: subcommand failed"), hidden by `| tail -1` with no
  pipefail, and each run's `refound_cost` was missing ("No such file or directory") yet exited 0:
  under `set -e` a failure inside an `&&` list does not stop the script, and the last command
  (`cd && rm -rf ~/rfrun`) succeeded. vm.sh fix prepared (errors printed, one command per line);
  the build's own error is unknown until it reruns.

- The old-open abort (process 66237, 3 h 17 min): a use after free in the test, not a throw in
  strata's shutdown. `old_open` handed the live target group to `open_refused`, which destroyed
  it (`x.p->g.reset()`) with its `drain()` still queued on the chore scheduler; `~group`'s
  contract (group.hh:230) allows destruction only after `close()`, a failed `open()`, or fenced
  and drained. The queued drain then ran on freed memory, `std::mutex::lock` on a null mutex
  threw, and `task::spawn`'s handler called `std::terminate` (lldb, breaking on every throw:
  `group::drain` at group.hh:875 with `__m=0x0`). At strata:2163bb2f's tree it aborts in the
  distinct-ids case under `world::step`; the earlier trace caught it under `world::shut`. Fix
  (strata:cb7bc445): the case closes the target before the old configuration's open replaces it.
  Without the fix `group_refound_test old-open` exits 134 (abort); with it, 4 cases pass, rule
  refusals named ("holds no group under strata's durable head", "fixed configuration mismatch").
- The C1 sweep as first written was vacuous: its uncut run's re-found was always refused (the
  write in flight lands past the close's checkpoint, D2's released case), so the cuts covered 2
  journal writes and 0 index writes, never the marker, Left, the found or the unlink. Fixed: on
  that refusal the run reopens the old group, settles it and re-founds again inside the cut
  window (as the host does); the uncut run must now serve the target, and the sweep checks the
  index is written. Per configuration: 75 journal and 20 index writes, 97 cuts (two disks); 95
  index writes, 96 cuts (one disk).
- A plain-mode power cut also lost the history before the re-found (the index's commit at 5 from
  `prepared`, or the old group itself at cut 0): the ordinary checkpoint's plain-mode hazard,
  pre-existing and outside the re-found. The sweep settles both devices before its cut window.
- Build-test 261202-045707-176f47 at strata:2163bb2f: 2 of 149 failed, both from the pin move.
  (1) reopen_damaged aborted, "faultfs: name must be a single component": not a path. journal
  dbd0dc4's turn log writes 512-byte sectors of 504 data bytes and an 8-byte trailer
  (turn_log_format.h:111), so the test's 600-byte commands are no longer contiguous (longest runs
  504/382/360 B); `find` returned no segment and `flip` passed "" to faultlab, which 0d1d33d
  rightly refuses (types.h:241). Fixed at strata:c43ae091 (first and last 64-byte pieces, both in
  the damaged block); locally the test passes, 0 failures. (2) group_footprint, "a destroyed
  group leaves nothing of ours: 359.875 B": live blocks by size and their stacks
  (GROUP_FOOTPRINT_TRACE) name the owners. Journal's TurnLog: two 6144 B vectors (`TurnLog::Copy`
  and `TurnLog::Note`, grown in `TurnLog::stage` from `TurnDriver::start`) and an 8192 B vector of
  `TurnLog::Live` map node handles (`TurnLog::Nodes::give`, from `TurnLog::note` in `completed`):
  host-wide pools sized to the peak live groups (64 rows + 64 groups) and kept after the groups
  are gone. Also two 1576 B rehashes: strata's loop member table (group::open) and consensus's
  Driver group table (Driver::open), growth at the peak count past the test's 16 B gone_slack.
  Net 23,032 B over 64 groups. Not ours, so no strata fix: Blocked on.
- journal:dbd0dc4 / completion:9ca83cc made `PosixIOOptions::flush_mode` required and moved
  the options before the mode (`PosixIO(dir, options, mode)`): the pin commit alone did not
  build (probe 261202-032529-3a4548, footprint_test.cc:199). The benches and tests that build
  a PosixIO migrate with the pins, in `FlushMode::full` (the old default synced files in full).

## Blocked on

Nothing. Resolved 2026-12-08 (full text at Xapiand:1785926d9): the kill-then-power loss and A1's
plain rows by journal-record-order on journal main 804b671 (pinned at strata:219acadb, gate
deleted); the found's plain power cut and journal-delete-power-atomic by the same journal; the pin
prefix by the lead's ruling Xapiand:329e6a870; strata-close-flush-both-devices is Detent's quest.

## Evidence

Jobs prove criteria by their tags (`--for A1`); paste `campaign brief`'s generated table here.
Write the rows of [artifact], [decision] and [manual] criteria (a `path`, a decision id, who
checked what). A row cites only what proves its criterion: every job it names passed at the code,
or is a fails-without result that still holds; a proof job still running stays in its row, where
`land` waits for it. Name the other jobs you examined, failures included, below the table (`campaign brief`
lists failed jobs no journal names), and answer each message by its id (msg-N).

| Criterion | Evidence |
|---|---|
| A1 | at strata:3d4700ae: build 261208-134024-c586c4; `crash seed=1-41 full` 261208-144113-54dd15 (656 cases ok, 0 FAIL); `crash seed=1-41 plain` 261208-144115-cb0c49 (820 cases ok, 0 FAIL); build-test 261208-123753-6e9440. Fails without (`--fails-without`, each log's FAIL line checked): close-unbarriered 261208-134036-9f2600, close-index-unflushed 261208-134036-a335f7, close-flush-early 261208-134037-0d838f, unlink-unbarriered 261208-134037-9dc7ee, found-unflushed 261208-134037-651945, marker-unsynced 261208-134037-450b79, marker-unordered 261208-134038-52c8e9, marker-after-delete 261208-134038-db77cc, unlink-before-found 261208-134038-46dc71, id-only 261208-134038-86c5c0 |
| A2 | at strata:3d4700ae: cases 261208-144128-fb6119 (60 cases ok, 0 FAIL); fails without: identity-kept 261208-134039-88721b |
| A3 | cases 261208-195232-95bc9c (rerun at strata:3d4700ae, queued; `land` waits for it); fails without: found-empty 261208-134039-6ea9ff, marker-on-released 261208-134039-c0fa48 |
| A4 | cases 261208-195232-95bc9c (rerun at strata:3d4700ae, queued; `land` waits for it); fails without: voters-unchecked 261208-134040-9c7a95, target-unchecked 261208-134040-c7ccc8 |
| A5 | ext4 at strata:3d4700ae (resubmitted at normal priority; the deferred copies starved 11 h), exclusive, 4 x 250 groups per arm: build 261208-195309-71ded1 (running), runs 261208-195311-402304, -195320-269ab9, -195322-158fa5, -195325-98aff5 (queued, after the build). APFS at strata:941e2e7a (3d4700ae changes none of A5's inputs: `git diff 941e2e7a 3d4700ae -- include bench CMakeLists.txt` is empty), runs 261208-084413-900323, -084414-a12a75, -084414-b39b18, -084415-dd6f7d (done, exit 0). Counters as in round 0's A5 row (Doing, fix round 1) |
| A6 | docs/mechanisms/refound.md (strata:cff9d804, strata:c7bf2221, strata:219acadb) |

Examined (round 2 at strata:3d4700ae): 261208-134025-b55905 (the C1 sweep, full) failed exit 125
without running: "slot moved" (261208-134036-9f2600 stamped the build slot after its build
261208-134024-c586c4, outside its chain); its fresh replacement is 261208-144113-54dd15, which
passed. 261208-134025-fd42f7 (the cases) skipped after it; replaced by 261208-144128-fb6119 (A2)
and 261208-195232-95bc9c (A3, A4). Failed review probes 261208-154604-f4d8e8 (Q3, read_applied at
a restart sees the acked write) and 261208-154609-25c61d (Q3 liveness, must fail without
applied_at) failed by design: the review's, answered in its file (N5). The first round-2 chain
(261208-123651-1e5656 build, -123655-dd7456, -123658-87c2ab sweeps, -123701-08272f cases,
-123705-7626c0 to -123750-ec8f27 mutants) is superseded by the ids above.

Examined (fix round 2): round 1's chain 261208-073714-2e43e4, -073716-020929, -073718-bb9c4f,
-073719-da5b50, -073721-01b3ba, -073723-416d10 never ran strata: each failed 127 in the Xapiand
repo, its flags passed as one quoted word (`'--quest strata-refound-build' ...`, zsh's unsplit
variable). Superseded by round 2's chain.

Examined (fix round 1): the review's probes failed as the review reports, each answered by its
finding: P1 261208-064846-2f70e3 (F2: unlink-unbarriered exit 77 under the old gate), P2
261208-064848-74baec and P3 261208-070022-351548 (F1: no cut after the run). Probes
261208-071907-94ff33 (at 3a560844) and 261208-073236-710122 (at adf86947): Doing.

Examined: 261202-065217-22393c (plain sweep at strata:c43ae091) failed, `crash plain one power
distinct` (Blocked on); its plain mutants 261202-065219-4cd190 (stopped), -065221-37a45e,
-065224-93146c, -065226-c4f283 superseded by the one-power-equal runs.

A5 ext4 at strata:4ef693d0, measured nothing though they exited 0 (Findings, "ext4 jobs"):
261202-072859-ca173f (build failed, hidden), 261202-072905-d96711, -072910-dbf9b9, -072916-c8b3bf,
-072922-ee3e71 (binary missing). Their fsync probe ran: VM 4 KiB fsync median 1.22-1.34 ms.
Mis-submitted and skipped (tool refused the 10-minute exclusive build, the runs had no build to
follow): 261206-233942-c061a5, -233944-df1622, -233946-1f1ce1, -233949-35cd9e.
A2/A3 probe 261202-102025-de48ad at strata:b5bd40ab passed (records 8 cases, old-copy 2 cases).

Build-test at strata:c43ae091: 261202-065248-bb635f (expected to fail group_refound_crash_plain
and group_footprint, both Blocked on).

## Result

<When the round's jobs pass: what changed, its measured effect with numbers and the jobs behind them,
and what it leaves open. Results and how it works go in the docs of the repository it changed
(docs/perf/, docs/mechanisms/, a library's own); name them here. `campaign map` shows this.>

## Messages

- msg-1 (footprint warm-up, Detent's pins): done in the footprint rounds (Pin prefix); the pins
  landed at strata:73b803e1 on journal a2f10bf.
- msg-2 (fresh-id growth owner and the churn bound): answered in Findings "Fresh ids" and ruled at
  Xapiand:c6fd29806 / the 2026-12-06 Decision; the churn check holds 16 B per new slot.
- msg-3 (journal a2f10bf, A1's plain rows next): main merged at strata:56346aa7; the plain rows run
  on a2f10bf and fail on journal's close and artifact ordering (Blocked on, Doing).
- msg-684 Decision (the marker's flushes): measured (Doing 1-5). One device suffices at the marker
  for the journal's side, given a close that keeps its shard whole; the index needs its flush
  earlier, after the close's strata commit (strata:9748b770); the aborts were strata's torn
  marker (strata:7d5118b3).

## Rulings I made

- Fix round 1: the found-path flush is dropped per the lead's ruling (journal documents a found
  durable on return); the stored-path flush stays (a found recovered after a kill never returned).
- The cuts once the target serves run only in power rows without `split` (the uncut run is the
  same in every kill, power and split row) with fixed crash policies (`lose`: no epoch, durable
  names, sizes and old sectors; `keep`: everything written) plus the seed's coin, as journal's
  `store_found_test` ends its cuts.
- The narrowed gate matches messages and statuses exactly (restart_refused), not cut numbers,
  so it holds over seeds; a kill's restart has no gate.
- Ruff's ISC004 in refound_mutants.py (identity-kept's implicit concatenation, pre-existing) fixed
  by parentheses; the file is not ruff-formatted (its table is hand-laid), as before.

- The plain sweep's gate (strata:ca78f4b1) is a ctest skip, not a removed row: every cut still
  runs and prints, and the gate classifies only the journal's own evidence (an id `lost`, an
  "artifact" error) under plain power cuts. A1 is not credited by it; the gate goes at the pin.
- The bench counts Linux's fdatasync as a file sync and syncfs as the device flush; the writeback
  hint (sync_file_range WRITE) is not a sync and keeps completion's default.
- build-test at the head is verified without `--for A1`: with the plain rows skipped it proves
  the suite, not A1.

- The index's flush after the close's strata commit (D3's new row) is inside the quest's "full
  device flushes in every mode"; design D3 and the mechanism note say it. No journal flush is
  added at the marker: no measured case needs it once the close keeps its shard whole.
- `close-cut` stays out of ctest while the pinned journal tears a plain close; `split` runs only
  plain, two devices, power. `seed=N[-M]` sweeps print and tally every failure.
- The marker's tmp file is an ordering point (`order_files_and_directory`, as strata's index
  commit), not a device flush: it needs order, not durability, before the rename.

- The settled run reopens its rows and groups over the same ids (`open_row` recovers a row that
  the host holds); only the first run creates them, so the open, idle and closed checks stay on
  it (a reopened index holds a second descriptor and about 2.5 KB more than a deferred-created
  one, which the bare indexes are). The settling runs, the measured run and the churn skip syncs.
- The destroyed bound is checked as the settled measured run's growth (0 B), not its window
  split (the journal's lazy sweep and node pool move about 481 B per group between windows);
  pending the lead's ruling (Blocked on, option (a)).
- The churn is the run itself over fresh ids (rows and groups in the run's shape, so its pools
  meet the run's peak), 8 settling cycles and 8 checked: 32 fresh cycles showed two one-time pool
  steps (cycles 0 and 3) and 0 B past the slot index in all others.
- The ext4 build job runs under `--long` (as before): the tool caps an exclusive job at 10 minutes.

- The pin prefix is a new branch from main with the pin commits cherry-picked and the warm-up on
  top, merged into the quest branch (no history rewritten); its jobs use their own slot so they do
  not queue behind the quest slot's round.
- group_footprint warms to the run's peak, min(COUNT, 256) rows + COUNT groups (2x COUNT at the
  default), with bare rows opened, written, closed and destroyed; the destroyed bound is 0 B.
- C2 (b) models the transport's hello in the world (`admits`, validate_hello on both ends'
  cluster and configuration identities), with the copy at node 1's address (`speaks_as`): the
  world has no transport of its own, and the design names the hello as what refuses the copy.
- C2 runs with equal ids: the world routes one group id, and equal ids are the case where the
  copy's frames reach the new group at all. C3's learners likewise run with equal ids.
- `marker-on-released` is killed by `released`, whose check "the marker's bundle covers the placed
  write" is the case the mutant breaks.

- R's identity check refuses a target whose configuration identity or journal identity equals
  the old group's; an equal cluster identity alone is not refused (the configuration identity
  binds the group in hello and Recovery).
- A lone voter: the Driver's membership is one Voter whose incarnation is the configuration's
  `local`, or, with no membership change made, the fixed voters are exactly `{local}`. The
  target: voters exactly `{local}`, and a founding membership, if any, one Voter at `local`.
- D4's held check counts the host's status (not `none`) and the loop's table.
- "Holds a stage" is a complete stage (`staged()`), the one the open's binding reads.
- A marker naming the same target does not refuse (the design refuses only another target).
- The marker is written on the loop after the close (blocking IO there, once per re-found), to
  the directory `refound` takes before the close: the close's teardown lets go of `files().io()`.
- The marker's magic and version are "STRF" and a 4-byte version; `encode(refound_marker)`
  beside the bundle's and pin's `encode`, `decode_marker` as the pin's `decode_pin`.
- C4's open-rule refusals (rule 2's identities, rule 3's H off the bundle) are T2's: they test
  the open's rules, which T2 builds.

- The old-open abort is fixed in the test, not in `~group`: the case broke `~group`'s documented
  contract (group.hh:230); the target now closes before the old configuration's open replaces it.
- C1's write in flight makes the first re-found refused by design (D2); the sweep then re-founds
  again inside the cut window, so the completing re-found runs with no write in flight. The
  in-flight write's ack levels are covered on the refused path and its reopen.
- The sweep settles both devices before its cut window: plain mode's loss of history written
  before the re-found is the ordinary checkpoint's, not a re-found crash point.
- The plain mutants (`close-unbarriered`, `close-flush-early`, `unlink-unbarriered`,
  `marker-unsynced`) run `crash plain two power equal` until the found's plain power cut is ruled
  (Blocked on): a case that fails without a mutant proves nothing with one.
- C6's bench (`bench/refound/refound_cost.cc`) has two arms: `serial` (one group's phase at a
  time) and `batched` (each phase for all groups at once, the turns and flushes shared); it
  counts file syncs and device flushes (F_FULLFSYNC) apart.
- Fix round 2: strata's faultlab pin stays 0d1d33d; journal 804b671 moves its own faultlab pin
  to 86f9ce0, test-only in journal (its fixture generator's fetch filed under test), and strata
  declares journal first. The four plain mutants run the whole `crash plain` (ctest's case) instead
  of one row; `later` is no longer a word: every kill row takes the later cut. Main merged with
  git (941e2e7a) so the evidence runs at the head that lands. A5 reruns queued with the chain (its
  inputs, include/** and the build files, changed: the pin and round 1's group.hh).
<Decisions inside the quest's scope, so the reviewer can check them.>

## Jobs that never started (tool)

- Model job (`python3 -I docs/design/refound/refound_model.py` at strata:fe19630e): 261202-000300-88a2a5,
  261202-001420-6428e6 (--fresh, runner lost), 261202-002126-6820fa (after the slot fix: the
  slot's gitfile still points at a pruned worktree, `.../strata/.git/worktrees/xapiand-strata-refound-build`).
  261202-002402-82b347 (after the second slot reset) passed. Locally under quiet light the model prints "all cases pass, every
  mutant dies" (iteration only, not evidence).
