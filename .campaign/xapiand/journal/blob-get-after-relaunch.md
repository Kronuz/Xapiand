# blob-get-after-relaunch: journal

State: working
Quest: .campaign/xapiand/quests/blob-get-after-relaunch.md (the lead's; never edit it)

Keep this current and commit it with the work, so a fresh contributor can continue. `campaign
status` reads State and the first step under Next. State is one of: working, evidence
round at <sha>, waiting on jobs <ids>, ready for review, fixing <findings>, blocked on <who>: <what>.

## Doing

One entry (a `-` bullet) per step, newest last; the live part of this journal (State, Next, Evidence,
open findings) stays under about 150 lines: `campaign journal <id> --trim` moves old entries out.

- Session 1 (2026-12-31): root cause from the gate logs and code. Both failures (seed 1 job 261231-182745-c52dbd node1
  at t=53.58, launch 5, 4.7 s after its relaunch; seed 14 job 261231-182751-37fc5f node2 at t=57.22, launch 3, 4.1 s
  after) are one read among 200s before and after on the same node, the same volume `app.vol-1` (the only one:
  VOLUME_BYTES is 32 GiB). The GET opens the volume by name on every read (src/database/shard_group.cc:196
  `read_stored`, via shard.cc:1585 `storage_read_blocking`, shard.cc:2496 `storage_get_stored`); completion's
  `open_file` (posix.h:467-485 at completion c4d6fab) does openat, then `validate_file` (posix_support.h:101-106)
  fstats the fd. No link() runs anywhere (Xapiand src, strata b0e267e, consensus 1f288fc, journal 9e507b4, prospect
  00012a9: no IO::link caller), uid and mode are fixed (0600 by fchmod), so the failing condition is nlink == 0: the
  name left the inode between openat and fstat. The only step that moves an `app.*` name while the node serves reads
  is an install's activation: strata include/strata/group/install.hh:673 `dir.replace("ia.vol-1", "app.vol-1")`
  (renameat over the replica's own volume), run when the relaunched replica is behind the leader's checkpoint
  (group.hh:2130 `activate_image`). Recovery's removals (file_set.hh:141) run at open before reads and spare named
  volumes; `unlink_retired` never retires a named volume.
- Probe: scratch build (~/.scratch/xapiand/blob-get-after-relaunch/) with completion's validate_file printing the
  stat and a backtrace; tests/test_blob_replaced.cc reproduces the rename race at read_stored.

## Next

1. Probe numbers: run tests/test_blob_replaced.cc on the probe build (stat at the failure), then gate kill9 seeds 1
   and 14 with the probe binary.
2. Fix: read_stored reopens when the open meets the inode a rename took the name from (needs
   src/database/shard_group.cc: Blocked on), and completion's message (A4).

## Blocked on

Nothing yet (see Next 2).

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

<Decisions inside the quest's scope, so the reviewer can check them.>
