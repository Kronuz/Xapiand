# blob-get-after-relaunch: journal

State: blocked on lead: widen the file set to src/database/shard_group.cc (the fix's one function; Blocked on)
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
- Probe: scratch build (~/.scratch/xapiand/blob-get-after-relaunch/, master 28684dc + completion c4d6fab with
  validate_file printing the stat and a backtrace, strata b0e267e with activate printing each rename).
  1. tests/test_blob_replaced.cc on it: 20000 reads beside 8378 renames of ia.vol-1 over app.vol-1, 1287 refused
     (6.4%), 0 wrong bytes; all 1287 stats `isreg=1 uid=501 euid=501 nlink=0 mode=600`; backtrace
     validate_file <- PosixIO::open_file <- open_existing_read_only <- read_stored. So the condition is nlink != 1,
     as 0: the inode the rename took the name from.
  2. Gate kill9 seeds 1 and 14 on the probe binary (harness at cluster-gate ce1627ff9): both passed (the window is
     two syscalls wide), and logged 4 activations, each `replace ia.vol-1 over app.vol-1`, each on a relaunched
     node 3.2, 4.2, 4.4 and 5.0 s after its launch (seed 1 node1 launches 3 and 4; seed 14 node3 launches 3 and 5),
     the window F10's 500s fell in (4.7 s and 4.1 s after the heal, and b0-b2's reads 200 around them).
- A4: no campaign named completion exists; Detent's quests change completion, so the finding went to Detent's lead:
  msg-1770 (ask: on an existing-name open, st_nlink == 0 reopens, or throws std::system_error ENOENT).
- Class (one line): an open by name that a concurrent rename over that name can meet refuses the old inode. Sites
  in Xapiand: (1) read_stored (shard_group.cc:196) vs install activation's replace, the F10 path; (2) read_file
  (shard_group.cc:737, the group marker) vs write_file's replace (shard_group.cc:763, from pool.cc:1370, 1675,
  1823: found, drop, start repair; rare, same cause). strata's own file_set opens run on the group's chore, the
  same chore as activate, so they do not race it.

## Next

1. Once the set covers shard_group.cc: one helper there opens an existing name read-only and reopens (at most 4
   opens) on completion's refusal that is not a std::system_error; read_stored and read_file use it. A test per
   site in tests/test_blob_replaced.cc (the marker's beside write_file). Mutant: the helper opens once.
2. Evidence round: A2 (test_blob_replaced) plus --fails-without at the mutant; A3 gate kill9 seeds 1 and 14 via
   `--ref GATE=/Users/kronuz/code/Kronuz/Xapiand@<cluster-gate head>`.
3. When completion fixes open_file and the pins move, the helper goes (A4).

## Blocked on

The lead: the fix is in src/database/shard_group.cc, outside the set (src/database/blob* matches no file).
Options:
1. Widen the set to src/database/shard_group.cc (recommended): read_stored and read_file are the two Xapiand sites
   of the class; one helper, no header change, no other file.
2. Move the volume read to a new src/database/blob_volume.{h,cc}: still edits shard_group.{h,cc} and shard.cc to
   call it, so it needs a wider set anyway, and splits one mechanism over two files.
3. Only wait for completion's fix (msg-1770) and the completion -> journal -> strata -> Xapiand pin chain: slower,
   and A4 asks for the Xapiand side meanwhile.

## Evidence

Jobs prove criteria by their tags (`--for A1`); paste `campaign brief`'s generated table here.
Write the rows of [artifact], [decision] and [manual] criteria (a `path`, a decision id, who
checked what). A row cites only what proves its criterion: every job it names passed at the code,
or is a fails-without result that still holds; a proof job still running stays in its row, where
`land` waits for it. Name the other jobs you examined, failures included, below the table (`campaign brief`
lists failed jobs no journal names), and answer each message by its id (msg-N).

| Criterion | Evidence |
|---|---|
| A1 | [artifact] journal Doing (session 1: cause, probe numbers, file:line) and docs/mechanisms/blob-volume-reads.md |
| A2 | pending: the fix (Blocked on) |
| A3 | pending: the fix |
| A4 | msg-1770 to Detent's lead (completion); Xapiand's bounded reopen pending the set |
| A5 | pending |

## Result

<When the round's jobs pass: what changed, its measured effect with numbers and the jobs behind them,
and what it leaves open. Results and how it works go in the docs of the repository it changed
(docs/perf/, docs/mechanisms/, a library's own); name them here. `campaign map` shows this.>

## Rulings I made

- The quest's `campaign message completion:` has no target (no campaign named completion on this machine or its
  peers); completion's changes run in Detent's campaign, so msg-1770 went to `detent:`.
- The probe builds used a scratch FETCHCONTENT_BASE_DIR (the shared .deps subbuilds are Unix Makefiles, refused
  under -G Ninja); probe patches live only there.
