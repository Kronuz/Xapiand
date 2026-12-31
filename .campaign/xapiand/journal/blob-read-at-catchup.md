# blob-read-at-catchup: journal

State: waiting on jobs 261231-013744-bda99d 261231-013745-ad9b4e 261231-013833-ab4a60 261231-013755-c5cfe9 261231-013756-cfaff6 261231-013820-884d30 261231-013821-39974a 261231-013822-eb2b3b 261231-013823-17b65f 261231-013824-6152ba 261231-013825-c6fc62 261231-013825-6d7345 (evidence round at db97aa3ba, run at 4f28efd5d)
Quest: .campaign/xapiand/quests/blob-read-at-catchup.md (the lead's; never edit it)

Keep this current and commit it with the work, so a fresh contributor can continue. `campaign
status` reads State and the first step under Next. State is one of: working, waiting on jobs <ids>,
ready for review, fixing <findings>, blocked on <who>: <what>.

## Doing

One entry (a `-` bullet) per step, newest last; the live part of this journal (State, Next, Evidence,
open findings) stays under about 150 lines: `campaign journal <id> --trim` moves old entries out.

- Probes of the test (all at the fix, so the case that needs a non-leader cannot be built yet):
  1. 261230-152823-cce61d (2f0bd9120): compiles; marker rewritten to member 2 refused by write_marker (a founder's
     voters must name it).
  2. 261230-173508-6934d1 (3e5a9a18d): marker as a joiner (member 2, no voters): consensus refuses the reopen,
     "checkpoint fixed configuration mismatch" (consensus checkpoint.h:92: the bundle binds local and voters).
  3. 261230-181111-8c231c (bf0f93ae5): a membership change adding an absent voter before the kill: rejected (a new
     member joins as a learner, consensus membership.h:131; its promotion needs its progress at the commit index,
     core_membership.h:170). The lone-voter case passed: P_b 4, P_H 7 after the kill, the reopen's ready point
     replays to 7 before it serves, all six blobs byte-equal. So phase 1 makes P_H > P_b as intended, and a lone
     voter is safe by its catch_up.
  A replica that does not lead needs a second, real member of its group: consensus offers no one-process way.
- A2 live test (lead's ruling, option 1) at Xapiand:431988d6d: tests/test_blob_visibility_http.py, three nodes, one
  shard at three copies. The follower's close publishes a bundle (4 blobs); restarted with XAPIAND_COMMIT_PAST_BUNDLE
  (shard.cc commit_group: strata committed at the applied head on the group's chore, no bundle, the measure cut), 40
  blobs of 256 KiB make it owe a checkpoint, which commits strata past the bundle; SIGKILL; restarted with
  XAPIAND_GROUP_APPLY_DELAY_US=400000, four readers GET every blob from it. The reopen notes P_H/P_b when it serves
  below P_H (shard.cc open, NotLeader return). Mutant ref: branch mutant/blob-read-at-catchup-no-gate (2745ffb6f),
  the 3 gate lines removed. Probes: 261230-184319-c0e5f2 (head), 261230-184326-bf68b6 (mutant, A1 shown).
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

## Next

1. The evidence round at db97aa3ba (ids in Evidence): A2 live test, lone voter, fails-without at the no-gate mutant
   05e3dddd1 (also A1: the 500 at P_H > P_b); A3 kill9 1-6; A4 TSan; A5 CI. Then the correctness review.

## Blocked on

Lead: CMakeLists.txt in the set after footprint-residue lands (the strata pin bump db97aa3ba is on this branch).

## Evidence

Jobs prove criteria by their tags (`--for A1`); paste `campaign brief`'s generated table here.
Write the rows of [artifact], [decision] and [manual] criteria (a `path`, a decision id, who
checked what). A row cites only what proves its criterion: every job it names passed at the code,
or is a fails-without result that still holds; a proof job still running stays in its row, where
`land` waits for it. Name the other jobs you examined, failures included, below the table (`campaign brief`
lists failed jobs no journal names), and answer each message by its id (msg-N).

| Criterion | Evidence |
|---|---|
| A1 | 261231-013833-ab4a60 (fails-without at the no-gate mutant 05e3dddd1: the 500 at a follower with P_H > P_b); the read named in Doing (shard.cc open's NotLeader return, before readable()) |
| A2 | 261231-013744-bda99d (live test), 261231-013745-ad9b4e (in-process lone voter), 261231-013833-ab4a60 (fails-without, mutant 05e3dddd1) |
| A3 | 261231-013756-cfaff6 (kill9 seeds 1-6, GATE 3e5d9b74e; host build 261231-013755-c5cfe9) |
| A4 | 261231-013821-39974a (TSan 25x in-process + test_pool blob cases); live 5x5: 261231-013822-eb2b3b, 261231-013823-17b65f, 261231-013824-6152ba, 261231-013825-c6fc62, 261231-013825-6d7345 (TSan build 261231-013820-884d30) |
| A5 | [ci] quest branch pushed at 4f28efd5d |

Examined, not evidence: the round at 88dc5e52a/a7e185224 (its rows were 261230-185453-87b21e, 261230-185456-a05885, 261230-185501-625869, 261230-185513-ea9492, 261230-185526-2ba7ff and the live TSan sets, superseded by this round); probes 261230-210128-992e8f (live test at 5d0e05ff3, passed), 261230-210139-5b60e5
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

