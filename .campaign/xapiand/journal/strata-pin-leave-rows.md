# strata-pin-leave-rows: journal

State: waiting on jobs 261222-085831-e83f40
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

1. The A1 suite at Xapiand:6261fbd5c's code (test_pool and held_learner follow strata 74963c89
   and f7b035b4); test_loop_yield may flake (Doing).
2. A2, A3, A4 and the consensus 008482d move: blocked on the lead (below, 3 and 4).

## Blocked on

The lead, three things (3, 4, and test_loop_yield's flake in Doing: outside the set). Answered and moved out: the two suite failures (lead's Decision
2026-12-22; see Doing).

One doc line outside the set: docs/mechanisms/journal-durability.md:395 says the aborted upload's
volume "is unlinked by it" (the covering checkpoint); it now goes at the next write's checkpoint.

**3. Consensus 008482d.** The quest's Decision moves consensus to 008482d here; it needs
src/cluster/groups.cc (the `FetchFile` reader, one line, above), outside the set. The branch now pins
strata's own consensus f6bc278 and journal 811d0ce, which build and pass. Options: (1) add
src/cluster/groups.cc to the set and move to 008482d here (one more build and suite); (2) land as
is and let consensus-founding-adopt take consensus 008482d or e2f9550 with the groups.cc fix
(cert-renewal then waits for that quest). Recommendation: (2), it lands the pin now.

**4. A2-A4.** They A2, A3 and A4 cannot be met inside the file set, and A2 needs an at_drop source the
quest does not name.

1. **No `delete_namespace` call is left in membership_root.cc.** one-delete (Xapiand:8cd01178b)
   removed `RootRecords::drop_index`; the only record erase is `prepare_erase_at`, the last
   holder's ack (its empty tombstone), at the root leader, after every holder dropped its replicas.
   The probe's ":740" was that removed call. Nothing at the root, or in the last holder, still holds
   each shard group's membership at that point: the record names nodes, not member incarnations
   (`sp::shard` has one group incarnation; rows need each member's), and the replicas are gone.
2. **Where at_drop can come from** (each needs files outside the set):
   - (a) D7 as designed (shard-group-host.md D7; strata's `entry::membership`, already at
     be39b21b): a `drop` entry through each shard group, whose apply records the membership in
     force; the delete carries those to the erase. Files: src/database/shard_group.*, pool.*,
     index_delete.cc, src/cluster/tombstone.h or server.*/shard_map.*. It is the cluster quest's
     step 4.
   - (b) The coordinator reads each group's committed membership (`members` RPC) after the
     tombstone commits and before it nudges the holders, and the tombstone's attributes carry them
     to the last ack's erase. Files: index_delete.cc, tombstone.h. Misses a member a repair adds
     between the read and the drops; every ack rewrites the larger attributes under the 64 KiB
     command bound.
   - (c) Rows from the record's members: refused by strata's D2 (its T4 mutant) and impossible
     without member incarnations.
3. **A3's "named error" and A2/A3's tests.** `RootRecords::create_index` answers
   `optional<namespace_record>`: a refused create (path past `max_leave_path`) and an unavailable
   root are both nullopt. A named refusal changes that answer, so its callers (server.*,
   shard_map.*) change. `tests/cluster/test_membership_root*` matches no file; a new test needs
   tests/cluster/CMakeLists.txt, and a 3-node delete lives in test_cluster_node.cc.

Recommendation: split. This quest lands the pin and `create_namespace`'s bound (A1); A2, A3's
delete half and A4 go to the cluster quest's step 4 with (a), whose file set they need. If the
rows must come sooner, (b) with its file set added here. A3's create half (the named refusal) needs
server.*, shard_map.* and tests/cluster/CMakeLists.txt added.

## Evidence

| Criterion | Evidence |
|---|---|
| A1 | suite 261222-085831-e83f40 at Xapiand:6261fbd5c's code (pending). Earlier: suite 261222-082535-853f56 at Xapiand:ba81e4023 failed: test_pool passes; held_learner (exit 0 in 1.2 s, probe fe7089) and test_loop_yield :858/:862 (object 31 gets _id 132 in parallel, 133 serial; attribution 01b004 at master d003e5f46, 8251dc at head). Earlier 261222-071547-c26eba failed 2 of 246 |
| A2 | blocked (above) |
| A3 | blocked (above) |
| A4 | blocked (above) |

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
