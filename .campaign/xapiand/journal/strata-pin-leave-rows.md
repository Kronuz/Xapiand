# strata-pin-leave-rows: journal

State: waiting on jobs 261222-071547-c26eba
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

## Next

1. `campaign verify --for A1` at Xapiand:860448105; push the branch for CI.
2. A2, A3, A4, and the consensus 008482d move: blocked on the lead (below).

## Blocked on

The lead, two things.

**Consensus 008482d.** The quest's Decision moves consensus to 008482d here; it needs
src/cluster/groups.cc (the `FetchFile` reader, one line, above), outside the set. The branch now pins
strata's own consensus f6bc278 and journal 811d0ce, which build and pass. Options: (1) add
src/cluster/groups.cc to the set and move to 008482d here (one more build and suite); (2) land as
is and let consensus-founding-adopt take consensus 008482d or e2f9550 with the groups.cc fix
(cert-renewal then waits for that quest). Recommendation: (2), it lands the pin now.

**A2-A4.** They A2, A3 and A4 cannot be met inside the file set, and A2 needs an at_drop source the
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
| A1 | suite 261222-071547-c26eba (running, at Xapiand:860448105) |
| A2 | blocked (above) |
| A3 | blocked (above) |
| A4 | blocked (above) |

## Result

<pending>

## Rulings I made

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
