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

## Re-check (Commit: 3e05b761f)

Verdict: CHANGES

The scope was `git diff 9245b659a..3e05b761f -- docs/mechanisms/clean-close.md`, checked against
F1-F3 at the same pins. Nothing was built.

| ID | Status | Reason |
|---|---|---|
| F1 | partly closed, blocking | Option 1 is sound where the note states it. The table record is the checkpoint's own manifest. That manifest is aligned, so it passes `restore_checkpoint`'s `sequence == base_sequence` check (journal.h:634) and its artifact binding (journal.h:488, 665-666). The entry's base moves to the last record's sequence, and the log forgets the ballot batches through it. Gap: the recovery merge is stated only for "a group recovered from its table record". A reopen from the table restages `entry->manifest` as the group's first checkpoint record (journal.h:609-610). Once that record is in the log, the next recovery takes the log path (journal.h:617-621), not the table path (journal.h:604-612). Crash case: reopen in a new process, the restaged record becomes durable, then kill -9 before the T+1 ballot persists. If the merge runs only on the table path, recovery takes the bundle's T-1 and the election reuses T. msg-490 rules that term reuse unsound. |
| F2 | closed | The check runs once the group leads at E, after `caught_up`, with `chunked_term(id) < E`. It covers the kill -9 mid-upload case. A same-process reopen keeps the closed term, so a live upload survives (core.h:342, 752). The fallback is a no-op Command at E, which retires the commands too, because `effects` retires before its kind check (shard_group.cc:247-258). See N4 for where the hook lives. |
| F3 | closed | (c) is now limited to Stop 3 after `finish()`, and sweep evictions keep their per-close commit (catalog.hh:844-860). The five staged-window cases are defined. A staged entry stays open and resident, so a slot commit writes it open and `.at()` finds it. A hold withdraws its staged record. Park skips staged groups. `commit_closes()` takes only the records still staged, so no `forget` reaches a reopened group. A failed commit leaves the entries in doubt and the log unforgotten. |

Q2, where a table record and a log hard state disagree:

- Record T, bundle T-1 (the close over a ballot). The merge takes T. That holds on the table path
  and fails on the log path after a reopen: F1's open part.
- Log above the record (after a reopen, a T+1 ballot follows the restaged record). Batch replay
  raises the term, and `validate_hard` accepts it because the term only grows (storage.h:286-292).
  No ambiguity.
- Equal terms. Votes cannot differ within a term (storage.h:291). The record's `durable_` commit
  equals the base, and the bundle's commit is no higher than it. No ambiguity.
- A crash between the table commit and the forget. The table is closed, so recovery takes the
  table path, and the log records at or below the entry's base are retired. Equal hard state. Safe.

Q2, a journal close that accepts superseded hard-state batches. The journal cannot inspect batch
bytes, so the guard is consensus's. `closed_state()` (core.h:329-333) requires base == applied ==
commit and no persist in flight. The new rule adds base == last. Together these mean consensus's
durable state is exactly the bundle plus `durable_`. Even a batch that once carried a log mutation
since truncated holds nothing a recovery needs. So superseding is safe under that guard, and the
note's extra "no log mutation" condition is redundant but harmless.

| ID | Blocking | Kind | Finding | Evidence | Fix |
|---|---|---|---|---|---|
| F1-r | yes | gap | The merge of hard states covers only the table path. A table reopen restages the manifest into the log, and a crash before the next ballot then recovers through the log path. | journal.h:604-612, 609-610, 617-621; note (b) "Recovery", (d) "After the table record" | Say that recovery merges the hard state carried by any checkpoint record's manifest, on the log path as well as the table path. Add a (d) row: reopened from the table in a new process, the restaged record durable, kill -9 before the T+1 ballot, and the open recovers T. Test: that sequence, with a mutant that merges only on the table path and so elects T again. |
| N4 | no | nit | The note puts the RoleChanged sink at shard_group.cc:83. The empty sink is strata's (group.hh:83, `operator()(GroupId, RoleChanged) const {}`). F2's check therefore needs strata to forward role changes, or Xapiand to read `driver().state()` after open. The strata file list names neither. | strata group.hh:83; shard_group.cc:75-90 | Add the forward to strata's file list, or name the polling alternative. |

## Second re-check (Commit: fb31d5454)

Verdict: APPROVE

The scope was `git diff 3e05b761f..fb31d5454 -- docs/mechanisms/clean-close.md`, checked against
F1-r and N4.

| ID | Status | Reason |
|---|---|---|
| F1-r | closed | (b)'s recovery bullet puts the closed hard state in the manifest. Recovery from any checkpoint record that carries one takes the later hard state, and that includes the record a table reopen restages into the log (journal.h:609-610, 617-621). (d) adds the row for a kill after the reopen and before the next ballot. The test list adds that sequence, with a mutant that merges only from the table. A later strata checkpoint writes its own bundle, which already holds the current hard state, so it needs no carried field. With F2 and F3 closed in the first re-check, F1 is closed. |
| N4 | closed | The sink is now cited as strata's (group.hh:83). Strata's file list adds forwarding RoleChanged to a host callback on the group, and gives why polling `driver().state()` would race the election that runs at a Tick after Start (core.h:752-757). |

No blocking finding remains. N1-N3 were handled in fix round 1.

## Third re-check (Commit: 16cec668f)

Verdict: APPROVE

The scope was `git diff fb31d5454..16cec668f -- docs/mechanisms/clean-close.md`, checked against
consensus b2c59c5, journal dbd0dc4 and strata 7c6f95e2's close(mode). strata 7c6f95e2 pins
consensus f6bc278 and journal a2f10bf (strata CMakeLists.txt), so I read those too: they are what
Xapiand gets with the strata bump. Nothing was built and no probe was run. No line of the diff
raised a specific suspicion that a job could settle.

| ID | Status | Reason |
|---|---|---|
| F1-r | holds | consensus b2c59c5 worker.h:218 merges `selected.closed` in the restore callback, which the journal runs for the table and for the record a table reopen restages (journal dbd0dc4 journal.h:605-607; its clean-close.md "every path a record takes"). Consensus has the test: driver_close_test `lazy_kill_after_reopen`, with the mutant `closed-table-only`. At f6bc278 a created group's bare frontier takes its own branch (worker.h `bare(frontier) && !frontier.closed.empty()`). That branch does not tell the table from the log, so the restaged record merges as well. `lazy_created_reopen` and the mutant `closed-founding-ignored` cover it. |
| F2 | holds | `Driver::append_noop` (b2c59c5 driver.h:431) rejects `Current` once the term has its entry (core.h:1184). `effects` retires before its kind check (shard_group.cc:247-258), so the NoOp retires the stale commands. strata 7c6f95e2 still drops RoleChanged (group.hh:87, not :83), so the forward stays strata work, as the note says. The open's existing `abort_open` (shard.cc:297, shard_group.cc:761-770) proposes at the open. Before the lazy election a proposal fails and is swallowed, so the RoleChanged hook is still needed. If the proposal is placed, the hook gets `Current`. |
| F3 | holds | journal dbd0dc4 host.h has every cited rule: :241 hold withdraws, :382 park skips, :316-317 stage or supersede, :326 `commit_closes` takes only resident, open, not-in-doubt and unsealed records, :167 and :355 lose and delete withdraw. host.h is unchanged in substance at a2f10bf, where the edits only add founding bookkeeping. |
| Close paths | reach the mode | strata 7c6f95e2 `close(mode)` and `close_blocking(mode)` (group.hh:382, 424) pass the mode to consensus f6bc278's `Driver::close(id, mode)`. That reaches `store_.close(closed, mode)`, and joined closes take `now` if any of them asks. Xapiand closes a group on three paths. `close_payload` → `ShardEndpoint::close_group` (shard.cc:368-376) is the one the note makes deferred while the pool finishes. `refuse_opened_group` (shard.cc:356) and strata's own open teardown (shard.cc:272, `open_blocking()`) close `now`, which costs a commit and loses nothing. A delete after a staged close withdraws the record (rule 5). A close left staged when `~ShardGroups` drops the Host leaves the table open and the log whole, so the open replays it. |

| ID | Blocking | Kind | Finding | Evidence | Fix |
|---|---|---|---|---|---|
| N5 | no | gap | The revision matches b2c59c5, but it is stale against the strata pin Xapiand will take. (b)'s "What the landed form leaves" items 1 and 2 have landed: consensus 05f7843 and ba2ab65 (in f6bc278) carry the mode, and a created group closes over its founding record. strata 04e9d330 adds `close(mode)`. The note still says the mode reaches neither and the created group is released. The same staleness is in (b)'s cost paragraph, (d)'s created row, (e)'s "released, (b) item 2", the Status line, the Files list (consensus "still to change", strata's `close(Close mode)`, strata pins "deb12f7 / 9c7e31cd") and RFTHARD1 (now RFTHARD2, 40 bytes). The durability outcome is the note's option 1, so A1's assertions hold as written. | consensus `git log b2c59c5..f6bc278`; strata 7c6f95e2 CMakeLists.txt journal/consensus pins, docs/mechanisms/group-close.md; driver_close_test `lazy_created_close` at f6bc278 | Rewrite (b)'s items as landed (consensus f6bc278, strata 7c6f95e2). Xapiand's pin moves to strata ≥ 7c6f95e2. strata's remaining work is the RoleChanged forward and the (a) fast path. |
| N6 | no | gap | RFTHARD2 carries a CRC of the group's fixed configuration. Recovery refuses a closed record under another configuration with "stored fixed configuration does not match" (f6bc278 storage.h `decode_closed_hard`). That applies to checkpointed groups closed over a ballot too, not only to created ones. Xapiand's configuration is constant today (`lone_voter_options`: local 1, voters {1}, 'X'/'G'; shard_group.cc:524-538), so nothing breaks. If the `cluster` quest changes the local id or the identities for existing indexes, every group closed this way refuses to open. | f6bc278 storage.h; shard_group.cc:524-538 | Say in (b) that the record binds the fixed configuration. Flag it to `cluster` as a format constraint. |
| N7 | no | nit | Threading of `commit_closes()`. The note runs it on ShardGroups' running loop, before `~ShardGroups` stops it. journal's doc says "after its loops stop, on a thread that owns them (`adopt_loop`)" (journal clean-close.md:56-57; host.h:323-324). strata's `group_close_mode_test` calls it on the running loop (`on_loop`) and passes. Either form owns the loop's table. | as cited | Name the form chosen. Ask journal to state both forms, or call `adopt_loop` after `loop_thread_.end()` in `~ShardGroups`. |

F1-r, F2 and F3 hold on the landed APIs, and every Xapiand close path either reaches the mode or
closes `now` safely. N5 should be fixed in the note before T1 builds on it. It does not block on
durability.

## Fourth re-check (Commit: 7a88800e2): code review

Commit: Xapiand:7a88800e2
Verdict: APPROVE

Scope: T1's diff against cluster's merge (`git diff 3fa467bb2 7a88800e2`): src/cluster/groups.{h,cc}, src/database/pool.h,
src/database/shard.cc, src/manager.cc, tests/test_pool.cc and tests/test_clean_close_mutant.sh, read against the pins
journal a2f10bf (host.h), strata 7c6f95e2 (group.hh) and consensus f6bc278 in the worktree's `.deps`. The code is
unchanged from 7a88800e2 to the branch head d365d2409 (journal-only commits), so the jobs at 91c6c73c5 and the
mutant at 65ee857e9 (7a88800e2's code with one line changed) count.

### Evidence I relied on

- 261207-134859-47097e at 7a88800e2: test_pool, test_shard_group, test_index_delete, test_replica_list and test_node pass.
- 261207-142525-33761d (91c6c73c5): the four clean-close cases pass. I read the log: each A2 kind ran staged and
  host stopped.
- 261207-142529-df6732 (65ee857e9, `close_group` always `Close::now`): fails as required, on `CHECK_FALSE(w.journal)`
  and `host.stop() == 2u / N` (test_pool.cc:3560, 3573, 3585, 3611, 3612, 3624, 3625).
- 261207-142532-2dfa52 (91c6c73c5, strata's close loop skipped): fails as required, on `published == 1` in all ten
  A2 cases and the warm-up (test_pool.cc:3709, 3733).

### What I checked myself

Scripts are in `.scratch/xapiand/review-clean-close-durability/` in the home checkout.

- P1 `p1_always_deferred.sh`, job 261207-143257-3c848c: `close_group` always passes `Close::deferred`. The mutant is
  killed. test_index_delete fails 55 checks in 7 cases, because a drop's `finish_dropped` deletes only a group whose
  table status is closed (groups.cc:566). test_pool and test_shard_group pass. So the `finishing()` branch is
  load-bearing and tested. See N13 for what it shows.
- P2 `p2_many_first_close_mutations.sh`, job 261207-143641-2c6faf: on its first close, test_many (16 shards written,
  16 created and never written, one host) gives `syncs=0 mutations=0`. The check passes when added.
- Q1, the close paths. The only close a finishing pool makes is the catalog's `close_payload` → `close_group`
  (pool.cc:785, shard.cc:416). `refuse_opened_group` keeps `Close::now` (shard.cc:395), and a finishing pool opens
  nothing (pool.cc:1733). `finished_` is stored before the catalog's shutdown starts (pool.cc:1873, then `join` →
  `begin_shutdown`), so every Stop 3 close stages. A sweep close that runs after `finish()` also stages, and Stop 4
  commits it.
- Q1, Stop 4. `Groups::stop` waits for `turns_done && driver_done` on every loop and only then adopts each loop and
  calls `commit_closes` (groups.cc:415-431). Those flags are atomic stores at the end of each task, so the loops' last
  table calls happen before the commit. No turn or Driver runs during it. Strata's close leaves its chore idle, and the
  pool, and with it every group, is reset first (manager.cc:1411-1416).
- Q1, when Stop 4 runs. It runs only when Stop 3's `join` returned true. An abandoned stop calls `_Exit` before Stop 4
  (manager.cc:1392-1399), so no close runs during the commit.
- Q1, double closes. A second close of a group returns at once (strata's `torn_down`). A re-staged record replaces the
  earlier one (host.h:320), and a close made now withdraws a staged one (host.h:321).
- Q1, skipped records. `commit_closes` drops a staged record when its entry is no longer open, is in doubt, or the log
  moved past it (host.h:336-337). That group stays open in the table and its log replays, so skipping is safe.
- Q2, crash and power cut. A clean close writes nothing; A1 checks the index's syncs and mutations on faultfs and the
  journal byte for byte. A kill or a power cut before Stop 4 leaves the table open and the log not forgotten, which is
  (d)'s first row. During the commit, each group's entry is open or closed, both whole states, and the forget runs only
  after `commit` returns (host.h:477-500). A failed `commit_closes` leaves its groups in doubt. The manager then logs a
  warning and exits, and the next open replays the log. For a dirty close, its bundle is durable before the close
  returns, and the staged record only moves the table commit later. A2 runs kill -9 before and after the host's stop
  and checks values.
- Q3, reopen after a staged close. In production a reopen comes only from a new process, which sees the table closed
  (committed) or open (not committed), never a half state. In-process reopens are refused by the finishing pin path
  (pool.cc:1733), and a cluster wake goes through the same pin (pool.cc:856). On a shared host, a hold withdraws the
  staged record (host.h:241). test 4 covers the outcome; see N8.
- Q4, values not counts. A1 checks zero syncs and mutations, byte-equal journal trees, the staged count from
  `stop()`, and the document read back. A2 checks the read-back documents, the counts after deletes and the metadata
  value. Both fails-without jobs fail. A2's fails on the bundle check only; see N9.

### Findings

| ID | Blocking | Kind | Finding | Evidence | Fix |
|---|---|---|---|---|---|
| N8 | no | gap | test 4 (`test_a_reopen_after_a_staged_close_keeps_its_write`) cannot fail on the staged-window rule it names. Its only `commit_closes` comes after a second deferred close, which re-stages the record (`insert_or_assign`). The `closed_again=false` run never commits. So neither the withdrawal (host.h:241) nor the sequence guard (host.h:337) is reached. In Xapiand, `Groups::stop` with a reopened group is ruled out by stop's precondition, and journal's host tests own the rule. | test_pool.cc:3769-3810; host.h:241, 320, 337 | Call it an outcome check in its comment, or drop "(review F3)". |
| N9 | no | nit | A2's read-back checks do not depend on the predicate. With every group clean (2dfa52), every reopened value still passed and only `published == 1` failed, because the log replays the write. So the bundle check is what proves "commits on close", and the log is what proves "nothing lost". | job 261207-142532-2dfa52 log | Say so in (a)'s last paragraph or in the test comment. |
| N10 | no | gap | The ack_none case runs as an add. Nothing holds its entry committed and unapplied at the close, so the predicate's second term (commit ≤ published_) never gets a state of its own. | test_pool.cc:3657-3662 | Optional: hold the apply (a step hook) across `finish()`, or name the case "an ack=none write". |
| N11 | no | nit | test_many's first close does not check index mutations. P2 shows 0. | test_pool.cc:3609-3611; job 261207-143641-2c6faf | Add `CHECK_EQ(w.mutations, 0u)`. |
| N12 | no | nit | Stop 4's catch also takes `Groups::stop`'s "a loop's Driver did not stop" throw (groups.cc:417-418). It logs that throw as "staged closes did not commit", and the loops are never joined. `~Groups` then returns at once and the joinable threads terminate the process. Before T1 the destructor threw, so the outcome is the same; only the message is wrong. | manager.cc:1416-1424; groups.cc:403-418 | Separate the two, or let the stuck-Driver throw end the process as before. |
| N13 | no | gap | A drop whose close runs in a finishing pool stages that close. `finish_dropped` then sees the group still open (groups.cc:566), keeps its files and warns, and Stop 4 closes the group, so the next start finishes the drop (pool.cc:1370-1373). No data is at risk. On the manager path, drops (HTTP requests and start-time intents) drain at Stops 1-2 or the stop abandons, so Stop 3 does not reach this. P1 shows the coupling. | job 261207-143257-3c848c; pool.cc:1366-1380 | Name it in (c), or have `finish_dropped` use `Close::now`. |
| N14 | no | nit | A1 counts index syncs on faultfs but compares the journal byte for byte only, so a journal sync without a write would pass. | test_pool.cc:3537-3545 | Optional: put the journal on faultfs too, or note it. |

No blocking finding.

### Not run

- No power-cut (faultfs) model of Stop 4's table commit. Its atomicity per group is journal a2f10bf's, read and not run
  here. A2's crash checks are kill -9 only.
- No mutant of journal's withdrawal or sequence guard (N8 is argued from host.h).
- A3 (t10 timings, jobs 261207-142625-ebf329 and the strict parts) is not this lens and was still queued.
- No TSan or multi-loop run of `Groups::stop`. Production and every test use one loop (manager.cc:381).
- consensus's recovery of hard state T after a table close is consensus's (third re-check). I did not rerun it.

## Re-check at Xapiand:4581f347a

Commit: Xapiand:4581f347a
Verdict: APPROVE pending 261217-040503-a02171 261217-040655-270888 261217-040658-bb4304 261217-040505-f8a269 261217-040508-3881bc
Date: 2026-12-17

Scope: the diff since the accepted 7a88800e2. The quest's net diff against the master it merged is
`git diff 64cfeb1e5 4581f347a`. Its source delta since 7a88800e2 is only msg-10's fix, Xapiand:e013363a1 in
src/manager.cc: run()'s catches join on the main thread through `join_with_status`, and the Stop 3
`throw SystemExit(-sig)` is gone. Comparing the quest's source diff at 7a88800e2 (against cluster 3fa467bb2) with
the one at the head (against 64cfeb1e5) shows no other line. The changes listed for groups.{h,cc}, pool.h, shard.cc,
test_pool.cc and the t10 and stop scripts came from master's merges:

- groups.cc: `leader_gone` and BlockingAllowed. `Groups::stop` (groups.cc:417-470) is byte-identical to the
  reviewed version.
- pool.cc: the delete path now finishes a begun drop detached. The finishing pin still opens nothing new
  (pool.cc:2054-2064). `finish()` still stores `finished_` before `join` begins the shutdown (pool.cc:2194, 2205).
- The strata pin moved 7c6f95e2 → 85c64fba. Its three commits touch placement and root records only, so the clean
  predicate and `close(mode)` are unchanged. journal a2f10bf and consensus f6bc278 are unchanged.

### Evidence I relied on

- The fourth re-check's jobs, for the code that did not change: 47097e, 33761d, df6732, 2dfa52, and my P1/P2.
- The head's round, all queued at this writing, which the verdict is pending on: A1/A2 plain 261217-040503-a02171
  (whole build) and 261217-040655-270888; A2's fails-without 261217-040658-bb4304; msg-10's exit test 261217-040505-f8a269
  and its fails-without at the mutant Xapiand:513e7787c, 261217-040508-3881bc. I read the mutant: it reverts only the two
  catches (`git diff 4581f347a 513e7787c -- src`).
- CI at 4581f347a (run 50048633808, queued). Its TSan unit tests are msg-10's check and a landing gate.

### What I checked myself

No probe was run. Reading settled each question below, and the jobs that would show the rest are queued.

- Q1, a clean shard skipped wrongly. Nothing on that path changed. The mode is decided only at shard.cc:496 and
  committed only at groups.cc:438-446, and the predicate is strata's, unchanged at 85c64fba. F1-F3 and Q1-Q4 of the
  fourth re-check hold.
- Q2, an exception in run() or join().
  - `join_with_status` runs inside the catch handler. If its `join()` throws, the exception leaves run(), and
    main's atexit join re-enters (D2 in the design review).
  - What decides durability is where the join stops. Every non-abandoned join resets `database_pool`
    (manager.cc:1656), so a later join returns at once (1491).
  - An abandoned join `_Exit`s before Stop 4 (1637-1643). Its staged records stay uncommitted, the table entries
    stay open and the log replays. That is the (d) row the A2 kill -9 cases check.
  - A failed `commit_closes` is caught and logged (1667-1672) after the loops are torn down, and its groups
    replay. The control tasks the drains resume catch their own exceptions (control_plane.h:89-92), so a task's
    failure does not escape `run_control`.
  - No path commits a table record for a shard whose bundle is not durable: the bundle is synced inside the close,
    before the record is staged.
- Q3, the removed Stop 3 throw. On master, a status stop threw out of Stop 3 after its first 10 ms slice. The
  atexit handler then re-ran the join, threw again and `_Exit`ed, so Stop 3's closes were abandoned and Stop 4 never
  ran. Nothing was lost then, because the logs replayed. Now a status stop waits for Stop 3 like a graceful stop does,
  until the deadline or a second signal, and Stop 4 commits the staged closes. That is strictly more durable work
  before the exit, and an abandoned status stop still exits 75 having closed nothing it could lose. One side effect
  is the exit status, not durability: a status raised during a normal stop's join is no longer read (design D1).
- Q4, every close before main returns, and no coroutine after the thread-locals are destroyed.
  - Normal stop: run() joins (1135), then server() resets the manager on the main thread (main.cc:844).
  - Status stop: `join_with_status` joins before run() throws (1099-1101). main returns the status. Then
    `cleanup_manager`'s join returns at 1491 and `_Exit(-sig)` skips the static destructors (main.cc:940-943). So no
    coroutine resumes after the thread-locals are destroyed.
  - The one exception: a signal that lands between the end of Stop 3's wait and the exit overwrites `atom_sig`
    (manager.cc:731), and `_manager`'s static destructor then runs `~XapiandManager` in msg-10's order. Its join is
    a no-op and the scheduler's roots were already destroyed (1602-1603), so by reading it destroys frames but
    resumes none. Not run under TSan (design D2, a hunt row).
  - dump and restore join explicitly (main.cc:873-880, 911-918).
- Q5, a signal mid-join. A SIGTERM or SIGINT increments `shutdown_signals`. `insisted()` then ends Stop 1's wait
  (1551-1553) or Stop 3's (1619), and the process `_Exit`s 75 before Stop 4, which loses nothing, as in Q2. On the
  status path, `join_with_status` captured the status before the join (1095), so an overwrite by the signal does not
  change the status run() throws. A signal during Stop 4 is not polled. The table commit is one bounded commit, and
  the signal only overwrites `atom_sig` (Q4's exception). The signal reader is cancelled at the join's start (1525),
  so a mid-join signal runs no handler code on the loop.

### Findings

| ID | Blocking | Kind | Introduced | Finding | Evidence | Fix | Class | Regression |
|---|---|---|---|---|---|---|---|---|
| N12 | no | nit | this branch | Holds unchanged. "a loop's Driver did not stop" (groups.cc:430-432) throws after `stopped_` is set and before any teardown. Stop 4 logs it as "staged closes did not commit", the loops are not joined, and `~Groups` returns at once. No data is at stake: the records replay. | groups.cc:417-432; manager.cc:1667-1672 | As in the fourth re-check. | Stop 4's failure handling | "" |
| N13 | no | gap | this branch | Holds. With master's detached drop finish (ef06dedf2), a drop that finishes after `finish()` stages its close. `finish_dropped` keeps the moved files and warns (pool.cc:1608-1618), Stop 4 closes the group, and the next start finishes the drop (pool.cc:1512). Only disk is held, until the next start. | pool.cc:1576-1618, 1512 | As in the fourth re-check: name it in (c), or have a drop close with `Close::now`. | a drop's close in a finishing pool | "" |
| N15 | no | gap | this branch | A status raised during a normal stop's join no longer reaches the exit code. The join closes everything first, so no data is at stake; this is an exit-status matter only. | design review D1 | See design D1. | a status stop ends with its status | msg-10 (e013363a1) |

N8-N11 and N14 hold as written, since the code they cite did not change. No finding blocks.

### Not run

- No TSan or ASan run of the exit order. CI's TSan unit tests at 4581f347a are queued, and the exit test's jobs are
  plain builds.
- No power-cut (faultfs) model of Stop 4's commit, as in the fourth re-check.
- The A3 t10 jobs at the head are not this lens.

## Re-check at Xapiand:df421a27e

Commit: Xapiand:df421a27e
Verdict: APPROVE pending 261217-052059-22660a 261217-052114-1e5975 261217-052127-6a0a40 261217-052130-336ad9 261217-052136-0b4b86 261217-052139-4cf7dc 261217-052142-3edaa0
Date: 2026-12-17

Scope: the diff since 4581f347a (24c0e926d, df421a27e). Its source changes are only src/manager.cc (store_sig,
run()'s one exit, the admission rule) and src/main.cc (ManagerScope, cleanup_manager, sig_handler). The close path,
which is shard.cc's mode, `Groups::stop` and the pool's finish, did not change, and neither did the pins. F1-F3 and
Q1-Q4 of the fourth re-check, and N8-N14, hold as written.

### Evidence I relied on

- The round-3 jobs at the code df421a27e, all queued. The verdict is pending on them.
  - A1 and A2: plain 22660a, which builds the whole tree, and A2's fails-without 1e5975. They replace the cancelled
    a02171 and bb4304 that the last verdict was pending on.
  - The exit test: 6a0a40, and its D2 fails-without 0b4b86.
  - The status test: 336ad9, and its fails-without 4cf7dc and 3edaa0.
- CI 50062442070 at the pushed head is in progress, and it is a landing gate. Its TSan unit tests include the status
  test.

### What I checked myself

I ran no probe; reading settled each question.

- **A status raised mid-join.** It is stored before anything else happens and read after the join (manager.cc:1150,
  1155). The join it lands in runs its whole course: Stop 3's closes to the deadline, then Stop 4's table commit. A
  status no longer shortens a stop. N15 is closed.
- **A signal over a status.** A later SIGUSR1/SIGINFO, SIGTERM or status leaves the held status in place
  (store_sig). A second SIGINT or SIGTERM during the join is an insistence. It abandons Stop 1 or Stop 3 and the
  process `_Exit`s 75 before Stop 4 (1648-1654). That loses nothing: a staged close's record stays uncommitted, the
  table entry stays open, and the log replays. That is (d)'s row, which A2's kill -9 cases check. The exit code
  there is 75 rather than the held status (design D4).
- **dump and restore teardown.** ManagerScope now holds both, and it destroys the static itself. Before this change
  they reset only a local copy (main.cc at 4581f347a), so the static lived until exit.
  - Success path: each still joins explicitly before its fd closes (887, 920), so restore's writes close and Stop 4
    commits before the command returns.
  - Failure path: `db_handler` unwinds first, then the catch closes the fd and rethrows. ManagerScope's join then
    closes what was opened, as the old catch did.
  - A restore cut short leaves the documents it acknowledged in the journal, as before.
- **An exception in ManagerScope's destructor.** None escapes. A throw from the join is caught and logged
  (main.cc:828-833). `reset()` then runs `~XapiandManager`, whose own join and its exceptions are caught (577-590).
  - A join that threw partway is run again from the top. Its Stop 3 then still closes, and acknowledged writes are
    in the journal either way.
  - What is lost is the held status (design D5), not data.
- **No coroutine after the thread-locals are destroyed.** Every path that returns through main destroys the manager
  inside server(), dump or restore, on the main thread. cleanup_manager does not join and only `_Exit`s a live
  manager, so neither atexit nor `_manager`'s static destructor resumes a task. That covers the late-signal case
  from the last round, the old D2: a signal can no longer turn the exit into a static destruction, because the
  static is already null. The one exit() left mid-run is sig_handler's (main.cc:244, 260). It runs only when the
  manager is gone or deinited, so its join has already ended (design D6, master's).
- **A retired node's data.** `erase_retired` now also runs after a status stop's join (1151-1154). It runs only
  after a join that completed: an abandoned join `_Exit`s before it, and a join that throws skips it. So nothing it
  erases is still open. Erasing is what retirement means, whatever the exit status.
- **Stopped before admission.** No group opens before admission (server.cc:296-305: "groups open only once
  admitted"). The join that follows closes nothing of an index. Stop 4 commits an empty table, and the term case
  checks that Stops 2-4 are logged once each.

### Findings

| ID | Blocking | Kind | Introduced | Finding | Evidence | Fix | Class | Regression |
|---|---|---|---|---|---|---|---|---|
| N12 | no | nit | this branch | Holds unchanged. | groups.cc:417-432 | As before. | Stop 4's failure handling | "" |
| N13 | no | gap | this branch | Holds unchanged. | pool.cc:1576-1618, 1512 | As before. | a drop's close in a finishing pool | "" |
| N15 | no | gap | this branch | Closed. A status raised during a normal stop's join is the exit (design D1 closed). The join it lands in closes everything first. | manager.cc:1147-1157; status test 336ad9, 4cf7dc | - | a status stop ends with its status | msg-10 (e013363a1) |

No finding blocks. On this lens, design D4-D6 are exit-status matters only. In each, every close either completes
or is left to the journal's replay.

### Not run

- No local TSan or ASan run of the exit order. CI's TSan unit tests at the pushed head are the gate.
- No power-cut (faultfs) model of Stop 4's commit, as in the earlier rounds.
- A3's t10 jobs at the head are not this lens.

## Confirmation at Xapiand:fdf5f0215

Commit: Xapiand:fdf5f0215
Verdict: APPROVE
Date: 2026-12-17

Every job the last verdict was pending on has ended as expected. I read each record's exit file and log under
~/.scratch/campaign/jobs/<id>/a1. The passing jobs ran at b66b808cf, whose diff from df421a27e is the journal alone.
1e5975 ran tests/test_clean_close_mutant.sh at the same commit: it builds a patched copy of the pinned strata
("MUTANT: every group is clean") and does not touch .deps. Each source mutant is one commit whose parent is
df421a27e.

| Job | Commit | Expected | Seen |
|---|---|---|---|
| 261217-052059-22660a | b66b808cf | A1/A2's four test_pool cases pass | exit 0; ok for each of the four (18, 41, 49 and 6 checks) |
| 261217-052114-1e5975 | b66b808cf + strata mutant | A2 fails | exit 1; FAIL at test_pool.cc:4156 (`dirty_close(...)`) and at :4180 (`published == 1`) for all ten kind/stop cases; "11 of 49 checks FAILED" |
| 261217-052127-6a0a40 | b66b808cf | the exit test passes | exit 0; ok for port (69), term (0), name (78), dump (70) |
| 261217-052130-336ad9 | b66b808cf | the status test passes | exit 0; "OK: 10 checks passed" |
| 261217-052136-0b4b86 | 319f3a7aa (clean-close-d2) | the manager is alive at exit | exit 1; "FAIL: port/name/dump: the manager is alive at exit" |
| 261217-052139-4cf7dc | 94307623c (clean-close-d1-exit) | the status is lost | exit 1; FAIL test_clean_close_status.cc:139 |
| 261217-052142-3edaa0 | 2079bd1b8 (clean-close-store) | the status is replaced | exit 1; FAIL at :127, :129 and :139 |

The diff from df421a27e to fdf5f0215 does not touch the close path or the exit order. src, docs, tests/test_pool.cc,
the mutant script and the exit and status tests are byte-identical. The only changes outside the journal are A3's
t10 harness prints (tests/test_clean_close_t10.sh) and the async allowlist's src/main.cc row, which goes from 25 to
26 for cleanup_manager's at-exit stderr note (main.cc:943). That is a lint count, not behavior. CI run 50075628456 at
fdf5f0215 is green in all six jobs (ASan+UBSan, TSan and their unit runs included). N15 stays closed, and N8-N14 hold
as written. No new finding.
