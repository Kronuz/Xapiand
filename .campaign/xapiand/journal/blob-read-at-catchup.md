# blob-read-at-catchup: journal

State: working: A2's live test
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

## Next

1. The lead rules on Blocked on; then finish the test, and the evidence round: A2 test + fails-without (mutant_job.sh), A4 TSan 25x (tsan_job.sh), A3 kill9 seeds 1-6 (build_host.sh, a3_repro.sh), push for A5.

## Blocked on

The lead: which test vehicle proves A2. The fix (Xapiand:2f0bd9120) is done. The path it guards needs a replica
that does not lead, reopened with P_H > P_b. A test gets that state only with a second live member, and Xapiand's
tests have no in-process harness of replicated data shards (tests/cluster's Cluster runs the root only).

1. (Recommended) A live test, tests/test_blob_visibility_http.py: three processes (test_cluster_process.py's
   harness, test_replica_checkpoint.py's start), one shard at three copies, blobs at the leader. A follower is
   killed with P_H > P_b and restarted with XAPIAND_GROUP_APPLY_DELAY_US, so its replay is slow, while prefix GETs
   of each blob go to it: each must answer 200 byte-equal or 503, never the short-record 500. P_H > P_b at the
   kill needs a test switch in src/database/shard.cc (inside the file set), for example
   XAPIAND_COMMIT_PAST_BUNDLE: the follower commits strata after N entries past its last checkpoint, as
   PoolTestAccess::commit_past_bundle does. This drives the real path, and the call-site mutant FAILs. Cost: about a
   minute a run, so A4's 25x is a long TSan job.
2. An in-process test of the gate alone: a ShardGroup opened over a lone voter (no pool), its replay slowed with
   XAPIAND_GROUP_APPLY_DELAY_US, `::readable` then read_stored on each record past P_b. The fails-without mutant is a
   no-op gate. The call site in Shard::storage_get_stored is then proved only by A3's kill9 runs and review.
3. An in-process two-member harness for data shards (two cluster::Groups over consensus's transport, with TLS).
   This is the general tool, but it is a quest of its own.

## Evidence

Jobs prove criteria by their tags (`--for A1`); paste `campaign brief`'s generated table here.
Write the rows of [artifact], [decision] and [manual] criteria (a `path`, a decision id, who
checked what). A row cites only what proves its criterion: every job it names passed at the code,
or is a fails-without result that still holds; a proof job still running stays in its row, where
`land` waits for it. Name the other jobs you examined, failures included, below the table (`campaign brief`
lists failed jobs no journal names), and answer each message by its id (msg-N).

| Criterion | Evidence |
|---|---|
| <A1> | <from `campaign brief`> |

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

## Rulings (lead)

- 2026-12-30, A2's test vehicle: option 1, a live 3-process test (tests/test_blob_visibility_http.py) that kills a
  follower with P_H > P_b, restarts it with a slow replay and sends prefix GETs to it. The switch that forces
  P_H > P_b follows the existing env hooks in src/database/shard.cc (XAPIAND_OWED_CHECKPOINT_FAILS_ONCE,
  XAPIAND_OWED_PIN_EMPTY_ONCE, src/engine/strata/shard.cc's XAPIAND_STRATA_CRASH): one getenv, read once, inert
  when unset, named for what it does. Keep the lone-voter in-process case.

