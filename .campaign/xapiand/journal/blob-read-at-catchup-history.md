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

