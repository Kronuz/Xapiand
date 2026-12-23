# strata-pin-leave-rows review: correctness

Commit: 2909252ee528
Verdict: CHANGES
Date: 2026-12-22

APPROVE: lands as is, at this commit's code, with no blocking finding. CHANGES: lands once each
blocking finding's fix and its test pass the suite at the fixed commit; with only nits, an APPROVE.
REJECT: the approach is wrong; the quest is re-planned. APPROVE pending J1 J2: an APPROVE once the
named jobs pass (a fails-without job by failing); the tool settles it, CHANGES naming a job that does
not pass, and reads it pending until then. A job still running is never a gap, nor a CHANGES. A
re-check after an APPROVE covers the diff since that APPROVE's commit; a new class outside the diff is
a new quest or a hunt row, not a CHANGES.

## Evidence I relied on

- 261222-085831-e83f40: suite 246/246 at 0a62eaaa6 (RelWithDebInfo, ASSERTS=ON). The only change since
  is docs (journal-durability.md). It includes cluster_root_close_held_learner (79 s),
  cluster_root_close_in_flight, cluster_server_close_home_late and test_pool. These are enough for the
  build, for the two edited tests passing, and for the close-deadline home-step branch.
- held_learner at master, 261222-081733-12d956 (exit 75 in about 6 s, 3 of 3), and at the new pin (exit 0
  in 1.1-1.2 s): this attributes the behavior change to strata:f7b035b4.
- test_loop_yield, 01b004 and 649edf (3/3 at both sides): this one is a flake, not a pin regression. It is a hunt row.
- CI at Xapiand:29341d7e4 (the same code as the head) was still in progress when I wrote this. CI is the lead's landing check.

## What I checked myself

Scripts are under `.scratch/xapiand/review-strata-pin-leave-rows-correctness/` in the home checkout.

- **Probe 261222-091643-2b882a** (`probe-idle-reopen.sh`, `add_probe.py`; it passed). It adds a test_pool
  case: an aborted upload, then the covering commit, which leaves 1 volume (`is_modified` false). The volume
  is still there after the pool's finish/join. A reopen by a new pool on the same host removes it (0 volumes),
  and doc 1 reads back. The case runs with the two edited neighbours, which also pass.
- **Q1, strata:74963c89.** `unlink_through` now caps at `journal_flushed_`, which only a head-moving
  `commit_at` advances (strata group.hh). A retired set file goes at the next head-moving checkpoint, or at
  the next open, whose `files_.recover` removes what the bundle omits. The probe shows the open path
  through Xapiand's pool.
  - Xapiand's `commit_group` (shard.cc:660-676) and the catalog chore (:576) only need "a checkpoint covers
    the free", and they do not spin. `CHECK_FALSE(is_modified())` asserts exactly that, so the test_pool
    edit holds the Xapiand contract.
  - Its middle `CHECK_EQ(before + 1)` pins strata's current timing. That is acceptable as documentation,
    but it is not a Xapiand contract.
  - Restore and replication install only the files the bundle names, so a retired volume is never copied.
    Index delete removes the whole tree (pool.cc:1635).
  - The disk bound per idle index is one checkpoint's retired set files. They stay until the next write,
    or until a reopen after the catalog's idle close (10 min default). A closed index that is never reopened
    keeps them.
- **Q2, strata:f7b035b4.** A closing group's checkpoint answers Busy, and close() closes the row
  uncovered. The log stays, and the reopen replays it.
  - Acknowledged writes are in the journal's log, so they survive. strata's group_close_mode_test busy
    checks the replay by value (digest equals a replay).
  - In Xapiand, a commit racing a stop now gets Busy translated into an error (shard_group.cc:867-893 →
    `rethrow_failure`). It does not record coverage falsely: `freed_covered_` is set only after the checkpoint returns.
  - held_learner's new A1 assertion tests speed and the exit code only. Its A2 (`after == tokens`) reads at
    the root leader after the restart, so it shows quorum retention, not node1's own replay (see N3).
  - RootRecords::close (membership_root.cc:1369-1433) has three deadline exits: `changing_` (:1391), the
    home step (:1409) and the group's close itself (:1418), plus the inflight wait (:1427).
    cluster_server_close_home_late covers :1409 only. :1418 lost its only test (F1).
- **Q3, command_bound.** `ROOT_COMMAND{64 KiB}` is one constant for both `limits.command_bytes`
  (membership_root.cc:534) and `create_namespace`'s bound (:732). strata refuses `invalid` when
  `path.size() > max_leave_path(bound)` = `min(max_path, bytes - leave_overhead)`. At 64 KiB that is
  `max_path`, so `valid_path` (checked first, :729) already decides, and the bound never refuses a create
  today. The refusal surfaces as Outcome::failed → nullopt. No `delete_namespace` or `retire_leaves` call
  is left in src/cluster.
- **Q4, strata 85c64fb..be39b21b (168 commits) and journal a2f10bf..811d0ce (38).** I read the commits
  that touch an API, a format, close, durability or concurrency.
  - Segment format 0x8000000D → 0x8000000E (30d373e5), the version window and `strata::unsupported`
    (ed3a9318, acb80a42), bundle v2 (4545f12d) and the root fencing on an unknown command (ed3a9318) are
    format changes. They are open until release. Xapiand's mapping of `unsupported` is compat-xapiand's (its N5).
  - Parallel ingest builds off the writer (d556ffd5, 7f44a505, 1f727499). Xapiand's executor already maps
    `ChoreClass::flush` (pool.cc:119, 179). The suite passes, but test_loop_yield runs 1.6 times slower (N6).
  - 330339dc (releases never move the head) and the journal's record-order and delete flushes are
    strata/journal-internal durability fixes. Xapiand consumes none of their APIs.

## Findings

| ID | Blocking | Kind | Introduced | Finding | Evidence | Fix | Class | Regression |
|---|---|---|---|---|---|---|---|---|
| F1 | yes | gap | this branch | The third deadline exit of RootRecords::close, where the group's own close is not done by the deadline, has no test any more. Before, held_learner reached it (exit 75, `ROOT_CLOSE_LEFT`). At the new pin that close returns at once, and close_home_late reaches only the home-step exit. That branch leaves the group on its loop, unclosed, with the journal holding everything, and the stop exits 75. That durability path is now unproven. | membership_root.cc:1415-1418; test_cluster_node.cc:1898-1915 (close_home_late holds `s.home` only); test_root_close.py:77-81 | A `close_loop_late` case beside close_home_late in tests/cluster/test_cluster_node.cc. It holds the group's loop with a posted blocking step past a short deadline. Check that close answers false, and false again at a second call, and that the group is whole on its loop once released. Add a fails-without mutant: :1416-1418 waits with `done.wait()` instead. | close deadline covered at every exit | |
| F2 | yes | defect | this branch | The mechanism docs and the root-close test's own docstrings still describe the close before f7b035b4: "closes at a checkpoint covering everything committed", Busy "waits for that flight's answer", a flight not answering → exit 75, citing test_root_close.py, which now asserts the opposite. in_flight claims "the close waits for the install's answer, which the transport carries through it". At the new pin the close never waits, so in_flight passes whether or not the transport carries that answer. Its exit-75 retry branch keeps the old premise. | docs/mechanisms/cluster-membership.md:106; docs/mechanisms/shard-groups.md:55-57; tests/cluster/test_root_close.py:12-13, :110-117 (docstring), :140 | Restate it in all of these places: a closing group's checkpoint answers Busy, the row closes uncovered and the reopen replays the log. The deadline still bounds the home step and the group's close (F1's test). Restate what in_flight now proves (exit 0 within 15 s with a flight in flight), or fold it into held_learner. Add the two docs to the file set, as journal-durability.md was. | docs follow the pinned close | |
| N1 | no | nit | this branch | shard.cc:363 ("the next commit's checkpoint unlinks the freed file") and :577 are stale. The volume goes at the next write's checkpoint or at the reopen. The test name `..._at_the_next_commit` is also stale. | shard.cc:363, 577; test_pool.cc:3301 | Reword them. | | |
| N2 | no | gap | this branch | The reopen bound for an idle shard's retired volume is only shown by this review's probe. | probe 261222-091643-2b882a | Keep it as a test_pool case (add_probe.py has the text). | | |
| N3 | no | gap | main | held_learner's A2 reads tokens at the leader, so a lost local replay on node1 would be repaired by the quorum unseen. strata's busy test covers the replay by value. | test_root_close.py:97-101 | Optional: read node1's own root before node3 resumes. | | |
| N4 | no | nit | this branch | membership_root.cc:1417's comment ("the next leader installs the learner") names the held-flight case, which no longer reaches it. | membership_root.cc:1417 | Reword it with F1. | | |
| N5 | no | gap | main | `strata::unsupported` (runtime_error) falls to `errc::internal` in rethrow_translated. That is compat-xapiand's N5. | engine/strata/shard.cc:125 | compat-xapiand. | | |
| N6 | no | nit | this branch | test_loop_yield takes 29-30 s at the new pin against 16-20 s at master (649edf vs 01b004). That is a throughput signal under parallel ingest, worth a measurement, not a correctness finding. | jobs 01b004, 649edf | Hunt row (already open for the flake). | | |

## Not run

- No TSan or ASan run at the new pin: those are CI's, still in progress at 29341d7e4.
- No crash model for 74963c89 on Xapiand's side. strata's retire-unflushed mutant and retire-cut cover it.
- I did not measure the disk the one-checkpoint delay holds under a sustained merge or delete load.
- F1's branch was not reached by a run at the new pin. Its test is the fix.
