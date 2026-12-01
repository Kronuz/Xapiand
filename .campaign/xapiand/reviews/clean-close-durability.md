# clean-close review: durability

Commit: Xapiand:9245b659a
Verdict: CHANGES
Date: 2026-12-01

APPROVE: lands as is, at this commit's code, with no blocking finding. CHANGES: lands once each
blocking finding's fix and its test pass the suite at the fixed commit; with only nits, an APPROVE.
REJECT: the approach is wrong; the quest is re-planned.

Design review: nothing is implemented. The ruling is on docs/mechanisms/clean-close.md at
Xapiand:9245b659a. Its sources are read at the pins: strata 7a4284c4c, journal fc5c59b49 (the
worktree's `.deps`, matching CMakeLists.txt:762-763), and consensus at 901b677 (the commit the
note cites; Xapiand's effective consensus is strata's pin 6e1122cc6, whose worker.h close_store is
the same). The home checkout's `.deps` are stale (strata 397c02d5, journal 5bbeedc, no consensus)
and were not used.

## Evidence I relied on

- Timing jobs 261201-074811-e85666, -074814-c701ec, -074817-029df5 and -074819-ea4a66 at
  Xapiand:95db7a20d. I read their records and logs. Each ran both runs to a graceful-stop line.
  Each job ended `timeout`, exit 124, because quiet hit its CPU speed limit (60%); the command
  itself exited 0. The "quiet" jobs also ran beside 7 and 11 light holds, not only the busy one.
  They show shape, as the note says, and nothing more.
- Probe jobs 261201-072553-927204 (release) and 261201-073018-11acac (ASan+UBSan). Both exited 0.
  I accepted them for the per-close sync counts (4 index syncs and a bundle per reopened clean
  close; 0 for a committed one).
- consensus's own test test/driver_close_test.cc:676-725 at 901b677. A record after the
  checkpoint leaves the group "released, not closed into the table" and evicted.

## What I checked myself

- `.scratch/clean-close-review/check-ballot-close.sh` in this worktree. It reruns the source facts
  behind F1 against the pins and prints PASS or FAIL for each line. All 10 lines PASS.
- Q1, the predicate. Chunk bytes, staging files, upload volumes and freed volumes are file effects
  of applied entries (shard_group.cc:244-265), so `applied_ > published_` covers them. Schema,
  metadata and ID_HIGH come from Command entries. ack=none answers once the entry is placed, after
  its persist (shard.cc:590-595). Such a write is durable in the log. A clean close then releases
  the group instead of closing it into the table (worker.h:690-693), and recovery replays it.
  Nothing a recovery needs is lost by skipping the checkpoint. The real problem is the ballot (F1).
- Q2, the lazy NoOp. `lone_voter()` (core.h:759-762) excludes a membership that is still leaving,
  because the leaving member must vote (membership.h:106) and so voter_count ≥ 2. A leader commits
  only current-term entries. So `log_term(commit) < term` with no earlier-term entry above commit
  holds exactly when commit == last at election and nothing has committed since. Clause (2) is
  therefore condition (1) restated without a flag. The D4/TimeoutNow case and a crash with
  commit < last both take the NoOp. Reopening from a closed record matches the replayed hard
  state, provided the ballot batch stays in the log (F1). I found no stale read and no lost
  acknowledged write. The one stuck state is F1's.
- Q3: F2. The open-time NoOp costs only groups that hold an open chunked command, so it does not
  bring back the general cost.
- Q4: on a crash between a deferred close and `commit_closes()`, the table is open and the log is
  not forgotten. The open replays the log, which is safe. The transitions around the staged state
  are undefined: F3.
- Q5: (e)'s arithmetic checks against the job logs. The rebase range is 24.8-32.7 s and the
  Σclose/8 spans are within 1 s. But "plus one table commit" assumes a table record that F1 rules
  out without a new bundle.

## Findings

| ID | Blocking | Kind | Finding | Evidence | Fix |
|---|---|---|---|---|---|
| F1 | yes | defect | A lazily elected group cannot close into the table. The ballot is a journal batch after the bundle's checkpoint record. The bundle carries the hard state, and strata's close skips the checkpoint. So `close_store` sees `frontier.sequence != base_sequence` and releases the group instead of closing it. It then never parks, because park needs one live checkpoint record. Each new-process open adds another ballot record, retention forwards those records indefinitely, and the host keeps the group's open entry and evicted positions in memory. That is per idle group, across millions of groups. No data is lost. But three claims fail: (b) says `close_store` and `Host::park` "work unchanged", (d) has an "After the table record" row, and (e) adds "plus one table commit". The skipped-checkpoint runs show the same outcome: "the journal's close then refuses". | `check-ballot-close.sh`. consensus@901b677: core.h:1594 `persist(StorageBatch{hard_, nullopt})`, storage.h:121-123, worker.h:556, checkpoint.h:97, worker.h:690-693. journal@fc5c59b49: journal.h:359, 373-378; turn_log.h:536-537, 591-596; host.h:385-386. driver_close_test.cc:688. | The design must say how the ballot reaches the table. The options are below the table. Tests: a lone-voter group opened in a new process and only read closes with `status == closed`, and the next pass parks it. A1's test asserts the table state, not only zero commits and syncs. Reopening it in a new process recovers the ballot's term. |
| F2 | yes | gap | The stale-chunked-command check is placed "at the open" and compares against "the group's current term". A chunked id carries the term the leader saw. After a kill -9 mid-upload, the recovered hard term equals the chunk's term, so the check passes before Start. The lazy election then moves to term+1 and nothing asks for the NoOp. That is the common interrupted-upload case, and its staging file and upload volume stay until a first write. This is the leak the note calls unacceptable. | shard.cc:597-602, shard_group.h:301 (the id takes the loop's term); shard_group.cc:249, 451; core.h:752-757 (the election runs after Start). | Run the check once the group leads, against the elected term. Equivalently, in a new process treat every recovered open chunked command as stale unless a matching closed record resumes its term. Test: kill -9 during a chunked upload in a lazily elected term, reopen, read only, close. The staging file and the upload volume must be gone. |
| F3 | yes | gap | (c) leaves the staged window undefined. Five cases are open: <ul><li>a `reopen_group` of a group whose close record is staged</li><li>`park` of that group, which is released and evicted</li><li>another transition's commit of the same slot, which writes every resident entry</li><li>`commit_closes()` running `forget` on a group that has reopened. That fails the group's `durable()` waiters with `group_closed` and erases `opened_`.</li><li>an entry already filed and erased when the batch commits (`.at()`)</li></ul>Sweep closes are posted chores, so "once per pass" does not bound a window in which a key can reopen. | host.h:531-537, 545-553, 581-593, 676-694, 720-735; catalog.hh:844-860. | Define each transition. A reopen commits or withdraws the group's staged record first. Park skips staged groups. `commit_closes()` takes only groups still staged. Or limit (c) to Stop 3 after `finish()` and keep per-close commits for sweep evictions. Test: deferred close, reopen, an acknowledged write, `commit_closes()`, kill -9. The write must recover, and no waiter may fail with `group_closed`. |
| N1 | no | nit | "17× faster" (36.2 → 2.1 s) compares single runs under uncontrolled load. All carry quiet's invalid flag, and the two busy runs differ 3.3× from each other (33.2 vs 10.2 s Σclose/8). | Job logs above. | State the range as shape, and let A3 give the number. |
| N2 | no | nit | Xapiand gets consensus through strata's pin (strata CMakeLists.txt:37, 6e1122cc6), which is 9 core.h commits behind the cited 901b677. The list of strata files to change omits that pin bump. | `git -C consensus log 6e1122cc6..901b677 -- include/consensus/core.h` | Add strata's consensus pin to the file list, and say what the bump brings in. |
| N3 | no | nit | (a)'s table credits a placed ack=none write to "commit > published_". A placed but uncommitted entry is not covered by either term. What keeps it is its persisted log record together with the release path. | shard.cc:590-595; worker.h:690-693. | Say so in the row. |

Options for F1, none of them chosen here:

1. The table record carries consensus's closed hard state beside the manifest, and recovery takes
   the later hard state. This needs a journal record change and a consensus recovery change. The
   cost stays at one table record per close.
2. A lone voter defers persisting its ballot to its first batch, as a reopen's term record does
   (core.h:342). Detent must show that reusing a term after a crash is safe when that term wrote
   no entries.
3. Accept released groups. (e) and the footprint then add their records, retention forwarding
   and resident entries, and A1 says so.
4. A rebase, already dropped on cost in (e).

## Not run

- No build and no consensus, strata or journal test was run. F1 rests on source reading at the
  pins plus consensus's existing test. Rerun the check with `WT=... CREV=... check-ballot-close.sh`.
- No crash model was run as a job. Nothing is implemented, and the crash points reviewed are (d)'s.
- Learner reads on a lazy leader and the D3 `removal()` path were checked only far enough to rule
  out a lone voter with a leaving member.
- I did not verify that the note's cited job numbers inside the PROBE log lines match its tables
  beyond the graceful-stop lines and the Σclose/8 spans.
