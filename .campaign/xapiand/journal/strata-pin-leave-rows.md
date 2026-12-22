# strata-pin-leave-rows: journal

State: waiting on jobs 261222-134322-958caf (review F1: close_loop_late at bb2eb35f4), 261222-134323-4f5283 (its mutant f4c4443ad, must fail) and the suite (lead, after root-leave3-tsan landed)
Quest: .campaign/xapiand/quests/strata-pin-leave-rows.md (the lead's; never edit it)

Keep this current and commit it with the work, so a fresh contributor can continue. `campaign
status` reads State and the first step under Next. State is one of: working, waiting on jobs <ids>,
ready for review, fixing <findings>, blocked on <who>: <what>.

## Doing

- Pins moved (Xapiand:de759f536): strata be39b21b, consensus 008482d with its journal 9e507b4,
  completion c4d6fab, reactor f377566, faultlab b07c702. `create_namespace` takes `ROOT_COMMAND`,
  the root group's `command_bytes` (64 KiB), one constant for both.
- Local full build at that set (`ninja -k 0`): one compile error only, src/cluster/groups.cc:285:
  consensus:775a356 makes the transport's `FetchReader` answer `optional<FetchFile>`; the reader
  returns `optional<string>`. The fix is `cs::transport::in_memory(...)` on the serve's bytes, in a
  file outside the set.
- Repinned (Xapiand:860448105) to strata be39b21b's own set: consensus f6bc278 (unchanged),
  journal 811d0ce, completion 9289796, faultlab 1704d84; reactor 886131b and task 477a7d3 unchanged.
  This is the prompt's "what that strata commit builds with". Full build clean (438 steps); targeted
  tests pass locally: cluster_server_{root,root_leave3,placement,paths,placed}, test_index_delete*,
  cluster_route_attributes_deadline (9/9).
- test_pool (Xapiand:4d7a876ee): the journal's "second idle commit unlinks" was wrong. Probe:
  two `checkpoint(*group)` calls at the unchanged position leave the volume (1, before 0): strata's
  `checkpoint_work` makes no fresh bundle at `b.position <= published_`, and `journal_settled_`
  moves only when a commit moves the head (`commit_at` -> `settle_journal`). What unlinks it is the
  next head-moving checkpoint: the next write's commit. So shard.cc/shard.h stay as they are (an
  idle commit_group could not unlink, only spin), and both cases check the volume stays after the
  covering commit and goes after one more write and commit. Local: 4 volume cases, 34 checks pass.
- cluster_root_close_held_learner (Xapiand:6261fbd5c): diagnosis 2 holds. 8bd6fe alone did not
  refute it: at master 523bdead0 the lead's 261222-081733-12d956 exits 75 in about 6 s, 3 of 3, so
  8bd6fe's master failure is a rare flake. At the new pin every run exits 0 in 1.1-1.2 s with no
  left-close line: suites c26eba and 853f56, probe 261222-082600-fe7089 (its runner stops at the
  first failed round, so 1 round), and 2 local rounds with the edit (both pass). Edit 2 applied as
  written: `code == 0 and took < 5.0`, ROOT_CLOSE_LEFT `not in`, docstrings cite f7b035b4;
  in_flight's literal 75 is now EX_TEMPFAIL, the constant's one use.
- test_loop_yield, failed once in suite 853f56: :858 (parallel RESTORE items differ from serial:
  object 31, a new numeric id taking the least used shard, gets 132 vs 133) and :862 (totals).
  Attribution, `ctest -R '^test_loop_yield$' --repeat until-fail:3`: master d003e5f46
  261222-083638-01b004 passes 3 of 3 (16-20 s a run); the head be59a8baf 261222-085121-649edf
  passes 3 of 3 (29-30 s a run; 8251dc was cancelled by a head move). Not deterministic at the new
  pin, so no strata commit to name and no message sent: a flake under the suite's load, its ids
  hanging on when a buffer flushes (the test's own comment). Candidate if it recurs: strata's
  parallel ingest (d556ffd5, e79f2888: builds off the writer), which moves that timing; the run is
  also 1.6x slower at the new pin. The file is outside the set: the lead's (Blocked on).
- Merged master (Xapiand:92ccbd124).

## Next

1. Targeted job 261222-093941-5048ae (test_pool, cluster_root_close_*, cluster_server_root*, close_home_late, closed_unbind) at Xapiand:1be3f95fa's code; then the lead's re-check.

## Blocked on

- F1: patch ready, needs tests/cluster/test_cluster_node.cc (and tests/cluster/CMakeLists.txt) after
  root-leave3-tsan lands. `.scratch/strata-pin-leave-rows/close-loop-late.patch` adds
  `close_loop_late` (the group's loop held by a blocking step past a 200 ms deadline: close answers
  false in 200 ms, false again, records fds unchanged once the loop runs the close);
  `close-loop-late-mutant.patch` makes :1416 wait with `done.wait()`. Run locally with the patch
  applied (not committed): the case passes (close answered 0 in 200 ms, fds 1 and 1); with the
  mutant it FAILs (close answered 1 in 2017 ms, fds -1 after, 3 FAIL lines). Its jobs: the case,
  and the case with `--fails-without` at the mutant, once the file is in the set.

## Fix round 1 (review strata-pin-leave-rows-correctness at 2909252ee)

- F2 (Xapiand:1be3f95fa), class "docs follow the pinned close": every place that described the
  close before f7b035b4. Sites, each checked: docs/mechanisms/cluster-membership.md:106 (close row:
  Busy ends the checkpoints, uncovered row, reopen replays; the deadline bounds the home step and
  the group's close, close_home_late cited), docs/mechanisms/shard-groups.md:55-57,
  membership_root.cc's Group::close comment (:575-577, also stale) and :1417 (N4),
  test_root_close.py module docstring and in_flight's docstring. in_flight's exit-75 retry branch
  is dropped: a left close is now a failure, not a slow answer; it checks exit 0 within 15 s and no
  left-close line, and now proves the learner's late answer to a closing group neither holds nor
  breaks the stop. EX_TEMPFAIL went with it (no use left). Value tests per site: held_learner and
  in_flight (both assert the new close), F1's case for the deadline exit (blocked above).
  Local: in_flight 1 round passes (exit 0 in 1.1 s).
- N1: shard.cc:363 and :577 comments restated; the test is now
  `test_an_aborted_upload_frees_its_volume_at_the_next_writes_checkpoint` (journal-durability.md
  follows).
- N2: the reviewer's probe kept as `test_an_idle_shards_retired_volume_goes_at_its_reopen`
  (also checks the pool's close keeps the volume). Local: 5 volume cases, 44 checks pass.
- N3, N5, N6: not this round (optional, compat-xapiand's, hunt row).

## Evidence

| Criterion | Evidence |
|---|---|
| A1 | 261222-085831-e83f40 passed, 246 of 246 (at b2b3a4032b9d; docs-only journal-durability.md since). CI at Xapiand:29341d7e4 running. Earlier: 853f56 (test_pool passes; held_learner before its edit; test_loop_yield flake, 01b004 and 649edf pass 3 of 3), c26eba (2 of 246) |

## Result

<pending>

## Rulings I made

- test_pool follows strata 74963c89 in the tests only: an idle shard keeps an aborted upload's
  volume until its next head-moving checkpoint (strata's "no flush added"). Forcing it sooner needs
  a journal flush strata deliberately omits; commit_group re-checkpointing could not do it.
- strata at be39b21b, main's head, not faf9d1ba: the one commit between is strata's CI (TSan in
  two shards), no source change.
- consensus and journal at strata be39b21b's own pins (f6bc278, 811d0ce), as the prompt says,
  not the quest's 008482d: that one needs groups.cc (Blocked on). **For consensus-founding-adopt:**
  consensus 008482d and e2f9550 pin the same journal (9e507b4), completion (c4d6fab), reactor
  (f377566), faultlab (b07c702) and task (477a7d3). strata main's journal pin, 811d0ce, is not
  9e507b4 (an ancestor of it), so that quest moves journal, completion, faultlab and reactor with
  consensus, and fixes groups.cc's `FetchFile` reader (consensus:775a356); the full build at that
  set showed no other compile error.
- Xapiand's varint (4dd60a8, older than strata's efed272) and prospect's task (53a6799) stay as
  they were: neither moved between strata 85c64fb and be39b21b.
- docs/mechanisms/clean-close.md still names consensus f6bc278 and journal a2f10bf as the commits
  its parts landed in: history, true as written, and outside the file set.
