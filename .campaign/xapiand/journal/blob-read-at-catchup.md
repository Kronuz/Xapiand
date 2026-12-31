# blob-read-at-catchup: journal

State: waiting on jobs 261231-065348-b12e06 261231-065351-c7c5a1 261231-065355-720e1e 261231-065406-d0b3bf 261231-065409-0230dd 261231-065412-7f4235 261231-065415-0ed906 261231-065419-bf3d1a 261231-065422-c42b62 261231-065425-d62d01 261231-065428-7335fe 261231-065431-438496 (evidence round at 165a8564d, run at b67e24890, --inputs src/**,CMakeLists.txt,cmake/**,tests/**)
Quest: .campaign/xapiand/quests/blob-read-at-catchup.md (the lead's; never edit it)

Keep this current and commit it with the work, so a fresh contributor can continue. `campaign
status` reads State and the first step under Next. State is one of: working, waiting on jobs <ids>,
ready for review, fixing <findings>, blocked on <who>: <what>.

## Doing

One entry (a `-` bullet) per step, newest last; the live part of this journal (State, Next, Evidence,
open findings) stays under about 150 lines: `campaign journal <id> --trim` moves old entries out.

- A1 shown live (probe 261230-184326-bf68b6, the no-gate mutant at 431988d6d): node2 committed strata at P_H 39 past
  its bundle's P_b 7, SIGKILL; reopened "at P_b 7 with strata's head P_H 39"; 8543 reads at it: 5071 200 byte-equal,
  1328 404 (past P_H, not yet replayed), 2144 500; its log: "unhandled exception in GET /blobs/a28: A stored blob's
  record ends before its locator's size". With the gate (probe 261230-184319-c0e5f2 at 431988d6d): same P_H 39 >
  P_b 7, 1302 reads: 1298 200 byte-equal, 4 503 (each reader's first read, past its 8 s bound), no 500. A blob GET's
  500 has no body, so the test fails on any 500 and on that log line (263a2577f).
- test_blob_visibility.cc trimmed to the lone voter's case (3f5d8f09b): the non-leader case could not be built in one
  process (probe 261230-181111-8c231c failed its 14 checks there: the reopen led and was readable); its child now
  takes the same switch as the live test.
- Round at 263a2577f failed: the live test (A2 261230-185453-87b21e; CI 52874500452 under ASan) never reached its
  forced state ("commits strata past its bundle within 60 s" FAIL), and the fails-without 261230-185501-625869 failed
  at the same check, so it proved nothing. Cause (from the nodes' logs): the switched follower's restart left its
  index unopened or behind while the leader wrote the 40 blobs in under a second; the leader owed at 32 entries, its
  checkpoint compacted its log past the follower, the follower installed the leader's checkpoint, and an install
  counts nothing in the follower's measure (shard_group.cc LogMeasure::counted runs on apply only), so it never
  owed: CI's follower node1 closed with "0 bytes and 0 entries applied past its last checkpoint", the local one with
  10. Fix 5d0e05ff3 (test only): the follower reads its bundle's blobs back after the switched restart, and each
  AFTER blob before the next is written, so it applies every entry from the leader's log; the check still waits on
  the P_H/P_b log line. Probe 261230-210128-992e8f.
- Merged origin/master (d8e445045, turn-deadline-under-load) at 675a07085: shard.cc merged without conflict.
- A3 261230-185513-ea9492 FAILED at the fix (88dc5e52a): kill9 seeds 1 and 2 answered 500 "ends before its locator's
  size" (node1 at 50.5 s, node2 at 52.1 s), each 2-3 s after that node's restart, and neither logged the "serves
  while it replays" notice: readable() held. A second path. Hypothesis (by reading strata b0d2321f): an install's
  activation at a restarted follower behind the leader's base, install.hh activate() (:660-700, group-install.md
  "Activation" steps 1-2): strata installs the image's index (ix.install, its documents visible) BEFORE each staged
  set file replaces the replica's own volume; readable() stays true throughout (adopt sets readable_at_ after). A
  read between them finds the image's locator and reads the replica's older, shorter volume. Probe (one hypothesis):
  local branch probe/blob-read-at-catchup-install-diag (d2243ed41) logs installs()/applied()/readable() at each short
  read and retries it 200 ms later; host build 261230-210131-e355df, kill9 seeds 1-6 261230-210139-5b60e5.
- Probe 261230-210128-992e8f (live test at 5d0e05ff3, merged head): passed; node2 committed strata at P_H 39 past P_b 7,
  reopened below it, 1923 reads: 1919 200 byte-equal, 4 503, no 500. The old round's TSan set 261230-185546-c11fe6
  failed the same forced-state check in its round 2 (rounds 1 of it, and sets 1-4, passed): the same flake.
- A3's second path shown (probe 261230-210139-5b60e5 at d2243ed41, kill9 seeds 1-6): 2 short reads (seed 1 node1, seed
  5 node2), each logged "installs 0 -> 0 (installed_at 0) -> 1 after 200 ms; applied 2230 -> 2230 -> 2753; readable
  true; retry 200" (and 1870 -> 2435). The read ran inside an install's activation at a follower behind the leader's
  base: strata b0d2321f include/strata/group/install.hh activate() installs the image's index (ix.install, :671) before
  the staged set files replace the replica's own (:691); adopt (group.hh:1676-1701) counts the install and moves
  applied only after both, and readable() holds true across it. The read found the image's locator and read the
  replica's older, shorter volume 1; 200 ms later the files were the image's.
- Strata quest install-activation-reads landed at strata:b0e267e7f99d (activate() renames the staged set files
  before ix.install, strata docs/mechanisms/install-activation.md). Merged origin/master at c48abbebe (only
  tests/cluster/test_ca_replace.py); pinned strata at b0e267e7 in db97aa3ba (header-compatible: applied_at gained
  a defaulted token, no Xapiand caller). Mutant 05e3dddd1 (local branch mutant/blob-read-at-catchup-no-gate): the
  gate's 3 lines removed atop db97aa3ba.
- Round at db97aa3ba (run at 4f28efd5d) passed but A4's TSan set 3, 261231-013824-6152ba: node2's reopen logged no
  "serves while it replays" and no read answered 503 (123862 reads: 123615 200 equal, 247 404): the replay outran
  the open's return, so no read met it. The lead asked for a deterministic window. 924bceb29: XAPIAND_GROUP_APPLY_HOLD
  =SECONDS (shard_group.cc hold_apply) holds the first write with blobs a group applies, on its chore, until a stored
  blob's read meets the replica not readable (blob_read_arrives, called in Shard::storage_get_stored before the gate,
  so the no-gate mutant keeps it), at most SECONDS; then the 400 ms delay keeps the replay past a read's 8 s bound.
  The live test arms it (60 s) on the last restart and checks the hold ended by a read ("resumes: a stored blob's read
  met"). Mutant e1e931166 (the gate's 3 lines atop 924bceb29). Probes: 261231-042803-d1ecc1 (head), 261231-042805-489484
  (mutant), 261231-042806-5089ce (TSan, 2 rounds).
- Probes passed as intended: head 261231-042803-d1ecc1 (P_H 39 > P_b 7, served below it, the hold ended by a read,
  1420 reads: 1416 200 equal, 4 503); mutant 261231-042805-489484 failed only "no read answers 500" (4966 of 16526,
  545 logged "ends before"); TSan 261231-042806-5089ce 2 of 2 rounds (4 503 each, no 500).
- Round at 924bceb29: A2 b09e17 a09948, fails-without e8ac23, A3 8485d1, A4 25519a, TSan live sets 93c38e 43f892 passed;
  sets a4c49b (round 2), 233d47 (round 3), c34e06 (round 1) failed alike: no SERVES notice, hold ran its 60 s, 0 503.
  Not the readers: they read node2 directly after it listens, ~1000 reads/s, answered there (local probe, instrumented
  copy of the test: first reads 200 byte-equal in 0.3 s, Operation-Time 0.109 s; a32+ 404). The reopen had nothing to
  replay: node2 published a bundle at P_H before its SIGKILL. Evidence (local run2 round 2, kept dirs): node2's
  g0000000000000001 artifacts ...40/...41 written at 06:11:19.713-.769, 50 ms after "commits strata at 39 past its last
  bundle at 7" (.663); ...41 is an RFTBCKP2 record naming index 0x27 = 39; seg-37.sx (a merge's output) at .617. A passing
  round (ho76lkt8) writes no g1 artifact then. Each failed round's node2 closes with 8-9 entries past its last
  checkpoint (40..47), its hold on entry 40 (a32, the leader's), readable all along. Cause: settle_merges (shard.cc,
  its owed branch) checkpoints when a merge's output is unsynced past the last bundle, and XAPIAND_COMMIT_PAST_BUNDLE
  covered only commit_group. Fix 165a8564d (switch only): under it settle_merges commits strata alone and logs "commits
  a merge's output at H past its last bundle at B". Class (one line): under the switch no follower path publishes a
  bundle. Sites: commit_group (covered), settle_merges (fixed), checkpoint_in_turn and propose_entry's LogFull and
  pressure checkpoints (a leader's proposals only; the switched node never leads in the test, checked by "does not
  lead"), the group's close (a SIGKILL skips it). Local reproduction before the fix: 2 failures in 3 rounds (run1 r1,
  run2 r2).

- Local TSan iteration at 165a8564d (build in .scratch, xapiand only): 12 of 12 live rounds passed (2 sets of 6 run
  side by side), each "serves while it replays to strata's durable head 39 from its bundle at 7", the hold ended by a
  read, 4 503 and no 500. The settle site fired in 2 of the 12 ("commits a merge's output at 39 past its last bundle at
  7", 4.7 ms after the owed commit in one), and both reopens still served below P_H: the path that failed 3 of 25
  rounds at 924bceb29 now keeps the forced state. Mutant for the fails-without: mutant/blob-read-at-catchup-no-gate-r2
  (cc9a91d8f, the gate's 3 lines removed atop 165a8564d; never pushed).

## Next

1. The evidence round at 165a8564d (ids in State). Then the correctness review.

## Blocked on

None (CMakeLists.txt is in the set since footprint-residue landed). Master moved again (4 files, CMakeLists.txt among
them) after the round was queued: not merged, since CMakeLists.txt is one of the round's inputs; the lead decides
whether a merge waits for the round.

## Evidence

Jobs prove criteria by their tags (`--for A1`); paste `campaign brief`'s generated table here.
Write the rows of [artifact], [decision] and [manual] criteria (a `path`, a decision id, who
checked what). A row cites only what proves its criterion: every job it names passed at the code,
or is a fails-without result that still holds; a proof job still running stays in its row, where
`land` waits for it. Name the other jobs you examined, failures included, below the table (`campaign brief`
lists failed jobs no journal names), and answer each message by its id (msg-N).

| Criterion | Evidence |
|---|---|
| A1 | 261231-065355-720e1e (fails-without at the no-gate mutant cc9a91d8f: the 500 at a follower with P_H > P_b); the read named in Doing (shard.cc open's NotLeader return, before readable()) |
| A2 | 261231-065348-b12e06 (live test, the replay held for a read), 261231-065351-c7c5a1 (in-process lone voter), 261231-065355-720e1e (fails-without, mutant cc9a91d8f) |
| A3 | 261231-065409-0230dd (kill9 seeds 1-6, GATE 3e5d9b74e; host build 261231-065406-d0b3bf) |
| A4 | 261231-065415-0ed906 (TSan 25x in-process + test_pool blob cases); live 5x5: 261231-065419-bf3d1a, 261231-065422-c42b62, 261231-065425-d62d01, 261231-065428-7335fe, 261231-065431-438496 (TSan build 261231-065412-7f4235) |
| A5 | [ci] quest branch pushed at b67e24890's successor |

Examined, not evidence: the round at 924bceb29 (261231-045606-b09e17, 261231-045610-a09948, 261231-045614-e8ac23, 261231-045617-8a18ba, 261231-045621-8485d1, 261231-045623-28aedc, 261231-045627-25519a, 261231-045630-93c38e, 261231-045633-43f892 passed; 261231-045636-a4c49b, 261231-045639-233d47, 261231-045643-c34e06 failed: the settle site's bundle, Doing), superseded by this round; the round at db97aa3ba (261231-013744-bda99d, 261231-013745-ad9b4e, 261231-013833-ab4a60, 261231-013756-cfaff6, 261231-013821-39974a and the sets eb2b3b 17b65f c6fc62 6d7345 passed; 261231-013824-6152ba failed, the window missed); probes 261231-042803-d1ecc1, 261231-042805-489484, 261231-042806-5089ce; the round at 88dc5e52a/a7e185224 (its rows were 261230-185453-87b21e, 261230-185456-a05885, 261230-185501-625869, 261230-185513-ea9492, 261230-185526-2ba7ff and the live TSan sets, superseded by this round); probes 261230-210128-992e8f (live test at 5d0e05ff3, passed), 261230-210139-5b60e5
(A3 diagnostic at d2243ed41, its 4 short-read lines), 261230-210131-e355df (its build); the failed round at 88dc5e52a:
261230-185453-87b21e, 261230-185501-625869 (both the forced-state check), 261230-185513-ea9492 (A3, 6 short reads),
261230-185546-c11fe6 (TSan set 5, the forced-state check); probes 261230-184319-c0e5f2 (fix, passed), 261230-184326-bf68b6 (mutant, failed as
expected); 261230-152823-cce61d, 261230-173508-6934d1, 261230-181111-8c231c (the one-process non-leader attempts).

## Result

<When the round's jobs pass: what changed, its measured effect with numbers and the jobs behind them,
and what it leaves open. Results and how it works go in the docs of the repository it changed
(docs/perf/, docs/mechanisms/, a library's own); name them here. `campaign map` shows this.>

## Rulings I made

- R1 The gate is at the blob read (Shard::storage_get_stored), not every read: strata's documents in (P_b, P_H]
  are committed and consistent; only their file-set bytes wait for the replay. One site: storage_read_blocking's
  only caller.
- R2 The wait polls readable() each 1 ms (engine::sleep_for, the host's timer) until the request's bound, then
  not_available (503): strata::group exposes readable() and no waiter, and only a reopen's replay holds it false.
  An event (a waiter woken by the apply) would be a new state machine for a window of milliseconds after a restart.
  A damaged replica raises its damage (corrupt, 500) at once.
- R3 The short-record 500 stays (the lead's decision): read_stored is unchanged.
- R4 XAPIAND_COMMIT_PAST_BUNDLE (shard.cc commit_group) commits strata at the applied head on the group's chore
  (index_chores, between entries, as settle_merges does) and publishes no bundle; it cuts the measure, else the owed
  checkpoint's autocommit would re-fire at once forever (A4's end with owes() still true). Boolean, every checkpoint a
  commit takes: a follower checkpoints only when owed, so only the 10 MiB index trips it.
- R5 The follower's close publishes the bundle the test starts from (P_b past the volume's first records), so the cut
  is a short volume, as F1's, not a missing one.
- R6 A replica that does not lead and opens below strata's head logs P_H and P_b (shard.cc open, its NotLeader
  return): read right after open_blocking, before the open lists the index, so no checkpoint moves them.
- R7 The mutant ref is a local branch, mutant/blob-read-at-catchup-no-gate (the gate's 3 lines removed atop the
  head); never pushed.
- R8 No local build this round: since the passing probe 261230-210128-992e8f the code changed only by the strata
  pin (header-compatible) and a master test file; the round's jobs build incrementally in the quest's slot.
- R10 XAPIAND_COMMIT_PAST_BUNDLE covers settle_merges's owed checkpoint too (165a8564d): the switch's contract is that no
  checkpoint a follower takes publishes a bundle; settle commits strata alone and leaves the measure, so the owed
  checkpoint still fires and logs the line the test waits on. Test-only switch, inert when unset.
- R9 The window is a handshake, not a longer sleep: the replay's hold ends when a blob read arrives at the
  unreadable replica (in-process: the hold and the read share the process), bounded by the test's 60 s. Holding the
  chore is safe for the reads: the volume read runs on the index's own chores, not the group's.

## Rulings (lead)

- 2026-12-30, A2's test vehicle: option 1, a live 3-process test (tests/test_blob_visibility_http.py) that kills a
  follower with P_H > P_b, restarts it with a slow replay and sends prefix GETs to it. The switch that forces
  P_H > P_b follows the existing env hooks in src/database/shard.cc (XAPIAND_OWED_CHECKPOINT_FAILS_ONCE,
  XAPIAND_OWED_PIN_EMPTY_ONCE, src/engine/strata/shard.cc's XAPIAND_STRATA_CRASH): one getenv, read once, inert
  when unset, named for what it does. Keep the lone-voter in-process case.
- 2026-12-31, A3's second path (Blocked on): option 1, fixed in strata at its root, quest install-activation-reads
  (high risk, durability review). No retry on Xapiand's side. This quest consumes it by a strata pin bump after it
  lands; push the branch now (the test fix 5d0e05ff3 and the master merge) so CI runs; the evidence round waits for
  the pin.

