# blob-read-at-catchup: journal history

Doing entries trimmed from the journal, oldest first.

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

