# blob-read-at-catchup: journal

State: working: A1, the race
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

## Next

1. Read probe 261230-152823-cce61d; fix compile/test; then the evidence round: A2 test + fails-without (mutant_job.sh), A4 TSan 25x, A3 kill9 seeds 1-6, push for A5.

## Blocked on

Nothing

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
