# blob-get-after-relaunch: journal

State: waiting on jobs (evidence round at d7243013c, the master merge bringing torn-founding; ids follow) 270101-075341-bbcec9 270101-075342-ca760b 270101-075342-8317ba 270101-075342-b293f1 270101-075343-536a1e 270101-075343-5b7561 270101-075343-2ecbd4, CI at the pushed head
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

- Session 2 (2027-01-01): merged master (Xapiand:bab58867c; no pin moved). Per the lead's decision: completion pin
  c4d6fab -> 40da064 (CMakeLists.txt:755; c4d6fab..40da064 adds the moved-name reopen and IO::syncs_need_device_flush,
  a virtual defaulting to true; the one Xapiand IO wrapper, tests/test_shard_group.cc:333 ReadBoundIO, keeps the
  default, and no pinned library calls it). read_stored (shard_group.cc:194) maps the open's std::system_error
  ENOENT to engine::Error(errc::not_available): catch_http_errors answers 503, on_error adds Retry-After 1; no reopen
  in Xapiand. read_file unchanged (ENOENT keeps meaning no marker; completion's reopen covers its rename).
  tests/test_blob_replaced.cc: the race (0 refused required, retryable counted), the seam bound (17 opens -> 503;
  16 moves -> the bytes), missing volume -> 503 and a second link -> 500 (other answers unchanged), the marker race.
  docs/mechanisms/blob-volume-reads.md rewritten as the current mechanism.
- Local iteration (quiet light, macOS, scratch build at 40da064): 20000 reads under 1585 renames: 0 refused, 0
  retryable, 0 wrong; 20000 marker reads under 1322 rewrites: 0 refused, 0 none; 15 checks pass. Mapping reverted:
  3 FAILs (the seam read is not not_available, and the moved and the missing volume answer 500, not 503).
  Mutant commit Xapiand:aee13a7e1 (branch mutant/blob-get-after-relaunch/no-mapping, local): head minus the mapping.
- One-copy rule: Xapiand's pin is the newest (pins_check A3 passes on Xapiand's side); stale completion pins in the
  libraries, each older than 40da064: journal 9e507b4 and faultlab b07c702 at c4d6fab (their mains at 202429c),
  consensus 1f288fc at c4d6fab, strata b0e267e and prospect 00012a9 at 9289796. None needs a bump for the build (the
  one declared copy wins); the lead decides whether they move (message below).

- Session 3 (2027-01-01, round 2, review F1 and F2 per the lead's ruling): completion pin 40da064 -> e6e2d9c
  (CMakeLists.txt:755; on completion main; 40da064..e6e2d9c gives the moved-name give-up ESTALE and keeps ENOENT for
  an absent or unlinked name, posix.h:518, docs/mechanisms/open-existing.md). read_stored (shard_group.cc:195-206)
  maps only ESTALE (std::error_condition(ESTALE, generic_category); std::errc has no ESTALE) to
  engine::Error(errc::not_available), 503 + Retry-After 1. ENOENT propagates as std::system_error to
  catch_http_errors' std::exception branch (src/server/http_utils.h:143-146): 500 with
  L_EXC("ERROR: Dispatching HTTP request") at LOG_CRIT, the answer before this quest. tests/test_blob_replaced.cc:
  the missing volume now checks ENOENT by value, the 500, and exactly one logged L_EXC line (a Logger handler);
  the seam case checks ESTALE -> not_available -> 503 after 17 opens. docs/mechanisms/blob-volume-reads.md updated.
- Class sweep (an errno the open's give-up shares with a missing name): Xapiand's other existing-name opens:
  read_file (shard_group.cc:751, marker: ENOENT = no marker, ESTALE now propagates as an error, no longer hidden
  as "no marker", which closes F3's nit), pool.cc:1584 (marker sync: ENOENT = dropped, anything else including
  ESTALE warns and keeps the entry pending; correct as is). No other open_existing caller in src/.
- F2: probe P1 270101-030911-cea661 (reviewer's, at completion c4d6fab) done, exit 0: 1145 of 20000 reads
  refused ("journal file requires exclusive ownership and a singly linked regular inode"), 1012 of 20000 marker
  reads refused; test FAILs at :142 and :265. The pin bump's fails-without reproduces.
- Local iteration (quiet light, macOS, scratch build at e6e2d9c): head 17 checks pass (20000 reads under 1501
  renames: 0 refused, 0 retryable, 0 wrong; markers 0/0/0). Mutants on de6fb547d (local branches):
  no-mapping Xapiand:71db040c1 (the ESTALE mapping removed) FAILs :205 (kind not not_available) and :207 (500, not
  503); enoent-mapped Xapiand:5890debf9 (ENOENT mapped too, the round-1 answer) FAILs :231 (ENOENT by value), :234
  (503, not 500) and :239 (no L_EXC line).
- Round 1 jobs at 2f13f196b/3203b466b (the lead's to cancel): 270101-025713-d99271 and 270101-025717-69f9c1 already
  cancelled; 270101-025727-1e6943 (Linux build), 270101-025731-8ec09a and 270101-025735-f6613e (VM kill9 seeds 1,
  14) passed at the 40da064 pin; 270101-025748-b8ce8a (host build) passed; 270101-025752-f51284 running and
  270101-025756-e6825c (host kill9 seeds 1, 14: seed 1 passed, seed 14 was running), superseded by this round's.

## Next

1. Read the round's jobs (State); a VM kill9 failure that is the harness's goes to the lead with its log, the host
   runs standing for F10's own platform.
2. The lead accepts the review (F1 fixed, F2 answered by P1); CI on the pushed branch (A5).
- msg-1712 to the lead: the libraries' stale completion pins (One-copy rule above).

## Blocked on

Nothing.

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
| A2 | 270101-075341-bbcec9 (test_blob_replaced at de6fb547d); 270101-045945-c5da37 (--fails-without at mutant Xapiand:71db040c1, no ESTALE mapping); 270101-045950-ab126a (--fails-without at mutant Xapiand:5890debf9, ENOENT mapped too, F1); the pin bump's fails-without is probe P1 270101-030911-cea661 (completion c4d6fab: 1145 of 20000 reads refused, test FAILs, exit 0) |
| A3 | kill9 seeds 1 and 14 on 3 VMs, Linux build 270101-075342-ca760b (JOBS=2): 270101-075342-8317ba, 270101-075342-b293f1; on host processes (F10's own run), host build 270101-075343-536a1e: 270101-075343-5b7561, 270101-075343-2ecbd4 |
| A4 | 270101-075341-bbcec9 (the mapping: a moved volume answers 503) and 270101-045950-ab126a (fails without: ENOENT mapped too); msg-1770 to Detent's lead; fix in completion (reopen completion:40da064, msg-1706; ESTALE give-up completion:e6e2d9c), pinned at e6e2d9c; Xapiand maps only ESTALE to 503 (shard_group.cc read_stored), ENOENT keeps its logged 500, no reopen of its own |
| A5 | [ci] pending: branch pushed at the round |

## Result

<When the round's jobs pass: what changed, its measured effect with numbers and the jobs behind them,
and what it leaves open. Results and how it works go in the docs of the repository it changed
(docs/perf/, docs/mechanisms/, a library's own); name them here. `campaign map` shows this.>

## Rulings I made

- The quest's `campaign message completion:` has no target (no campaign named completion on this machine or its
  peers); completion's changes run in Detent's campaign, so msg-1770 went to `detent:`.
- The probe builds used a scratch FETCHCONTENT_BASE_DIR (the shared .deps subbuilds are Unix Makefiles, refused
  under -G Ninja); probe patches live only there.
- ESTALE is matched as std::error_condition(ESTALE, generic_category): std::errc names no ESTALE, and completion
  throws it in generic_category (posix.h:518).
- The missing-volume 500's log is checked by a Logger handler counting LOG_CRIT "ERROR: Dispatching HTTP request"
  lines (catch_http_errors' L_EXC), added in that test only; the count must rise by exactly one.
- A second mutant (enoent-mapped) is F1's fails-without: it reverts only the F1 fix.
- errc::not_available over busy or reopen: "the shard exists but cannot serve now" is the state; storage_get_stored
  runs no retry ladder, so read_fate's retry_close never closes the shard for it.
- read_file (the marker) keeps ENOENT as "no marker" and lets ESTALE propagate: the marker is rewritten once per
  found, drop or repair (pool.cc:1370, 1675, 1823), never in a stream that outlasts 65.5 ms of reopens; the marker
  race test shows 0 none.
- The old-pin fails-without stays probe P1's row: a mutant at c4d6fab does not build the seam test
  (replace_opened is 40da064's), so a --fails-without there would fail on the build, not the race.
