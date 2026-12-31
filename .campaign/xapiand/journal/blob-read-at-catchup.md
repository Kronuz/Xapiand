# blob-read-at-catchup: journal

State: waiting on quest install-activation-reads (strata; the lead's ruling 2026-12-31): its landing and a strata pin bump, then the evidence round
Quest: .campaign/xapiand/quests/blob-read-at-catchup.md (the lead's; never edit it)

Keep this current and commit it with the work, so a fresh contributor can continue. `campaign
status` reads State and the first step under Next. State is one of: working, waiting on jobs <ids>,
ready for review, fixing <findings>, blocked on <who>: <what>.

## Doing

One entry (a `-` bullet) per step, newest last; the live part of this journal (State, Next, Evidence,
open findings) stays under about 150 lines: `campaign journal <id> --trim` moves old entries out.

- A1: locate the write/publication race behind "ends before its locator's size" (shard_group.cc read_stored, shard.cc read path).
- A1 finding (by reading; the test below shows it). Path: the restart's replay at a replica that does not lead.
  The race is not between apply's write and its own index write: on every apply (leader, follower, install)
  strata::group's apply_entry runs the entry's file effects (pwrite of the volume bytes) before its strata write,
  in one chore item (strata b0d2321f include/strata/group/group.hh:1124-1150), so a live apply orders them.
  The race is at recovery (replication-group.md "Recovery" steps 1-4, strata b0d2321f docs/mechanisms/replication-group.md:143-153):
  1. Strata opens at its durable head P_H, which can be past the last bundle's P_b (a strata commit whose bundle
     did not publish: a refused or unwritten checkpoint publish before the kill).
  2. The file set is truncated to the bundle's lengths at P_b (file_set.hh:132, via group.hh:1691): the volume
     bytes of entries (P_b, P_H] are cut, while strata's documents in (P_b, P_H], with locators into them, are
     visible at once.
  3. The replay re-runs those entries' effects as Core delivers them; `readable()` (group.hh:539, readable_at_ =
     P_H at group.hh:1701) is false until applied reaches P_H.
  Xapiand never consults `readable()` (grep: no use in src/). At a replica that does not lead, the open's ready
  point raises NotLeader and the open returns and serves (src/database/shard.cc:664-667) while the replay is below
  P_H, and a prefix read's blob read goes straight to the volume: Shard::storage_get_stored (shard.cc:2412-2419)
  -> ShardEndpoint::storage_read_blocking (shard.cc:1530-1540) -> read_stored EOF (shard_group.cc:200). The
  leader's open waits in catch_up (read index past P_H), and read=linearizable waits in caught_up
  (shard.cc:1628): neither sees it. 76 ms later the follower's replay passed the entry: 200.
  The cause is in Xapiand (the host ignores the library's documented gate), not in strata.
- A2 code at Xapiand:2f0bd9120: `readable(ShardGroup&, deadline, cancel)` (shard_group.cc, after caught_up) polls
  group.readable(); Shard::storage_get_stored (shard.cc:2418) awaits it before the volume read. Test
  tests/test_blob_visibility.cc: phase 1 in a child (3 blobs, checkpoint, 3 blobs, strata commit past the bundle,
  SIGKILL); phase 2 the marker's member set to 2 (a non-voter: no leader, replay stays at P_b), each blob read must
  answer not_available after its 200 ms bound, never "ends before"; phase 3 member 1 again, every blob byte-equal.
  Job scripts in ~/.scratch/xapiand/blob-read-at-catchup/ (test_job.sh, mutant_job.sh, build_host.sh, a3_repro.sh).
  Probe 261230-152823-cce61d (compile + run at 2f0bd9120).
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

## Next

1. The lead's ruling below. Then the fix, and the evidence round at its head (A2 live test, lone voter, fails-without
   at a no-gate mutant of that head; A3 kill9 1-6; A4 TSan; A5 CI). The round was not queued at 16f4feeec: A3 fails
   there (probe 261230-210139-5b60e5), and either fix moves the head.

## Blocked on

Lead: where A3's second path (an install's activation, above) is fixed. The outcome's rule, bytes visible before
the index entry that names them, is broken inside strata's activate(); Xapiand's readable() gate cannot see it.
1. strata (recommended, the cause): install.hh activate() replaces the staged set files before ix.install, and
   group-install.md "Activation" steps 1-2 swap. A reader in between sees the old index over the image's files, which
   extend the replica's own byte for byte (one log's deterministic placement; the replica is behind the image). A
   crash repeat already tolerates it: staged_damage treats a missing staged set file as moved (required = false), and
   activate skips it. A strata quest (its crash tests), then a pin bump that this quest lands with.
2. Xapiand only, this file set: Shard::storage_get_stored reads a short record once more on the group's chore
   (task::schedule_on{group.chore()}, after the activation's chore item), and a record still short answers 500.
   Error path only, no hot-path cost, but a retry that covers the library's order rather than fixing it.
Open either way: a reader holding the replica's old locator into a volume the image omits, which adopt's
files_.recover removes after the install, gets no such file. Not seen in the probes; I would leave it to strata's
quest under option 1.

## Evidence

Jobs prove criteria by their tags (`--for A1`); paste `campaign brief`'s generated table here.
Write the rows of [artifact], [decision] and [manual] criteria (a `path`, a decision id, who
checked what). A row cites only what proves its criterion: every job it names passed at the code,
or is a fails-without result that still holds; a proof job still running stays in its row, where
`land` waits for it. Name the other jobs you examined, failures included, below the table (`campaign brief`
lists failed jobs no journal names), and answer each message by its id (msg-N).

| Criterion | Evidence |
|---|---|
| A1 | Doing: the read (shard.cc open's NotLeader return, before readable()); shown live by probe 261230-184326-bf68b6 (mutant: 2144 500s, P_H 39 > P_b 7) |
| A2 | 261230-185453-87b21e (live test at 88dc5e52a), 261230-185456-a05885 (in-process lone voter), 261230-185501-625869 (fails-without, mutant 6430908bf) |
| A3 | 261230-185513-ea9492 (kill9 seeds 1-6; host build 261230-185510-3de5ad) |
| A4 | 261230-185526-2ba7ff (TSan 25x in-process + test_pool blob cases); live 5x5: 261230-185530-e2126d, 261230-185534-ac6e8b, 261230-185538-bda9ad, 261230-185542-057c23, 261230-185546-c11fe6 (TSan build 261230-185522-3e355d) |
| A5 | [ci] quest branch pushed at the round's head |

Examined, not evidence: probes 261230-210128-992e8f (live test at 5d0e05ff3, passed), 261230-210139-5b60e5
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

