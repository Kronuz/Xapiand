# strata-pin-leave-rows: journal

State: working
Quest: .campaign/xapiand/quests/strata-pin-leave-rows.md (the lead's; never edit it)

Keep this current and commit it with the work, so a fresh contributor can continue. `campaign
status` reads State and the first step under Next. State is one of: working, waiting on jobs <ids>,
ready for review, fixing <findings>, blocked on <who>: <what>.

## Doing

- Pins moved (Xapiand:de759f536): strata be39b21b (main, after faf9d1ba: leave rows 5429984e,
  compressors 4de3c20), consensus 008482d (the quest's Decision), journal 9e507b4, completion
  c4d6fab, reactor f377566, faultlab b07c702 (all consensus 008482d's pins), task 477a7d3 (unchanged:
  every one of them pins it). `create_namespace` takes `ROOT_COMMAND`, the root group's
  `command_bytes` (64 KiB), one constant for both. Local build of the cluster targets running.

## Next

1. Build passes: `campaign verify --for A1` at the pin commit.
2. A2, A3, A4: blocked on the lead (below).

## Blocked on

The lead: A2, A3 and A4 cannot be met inside the file set, and A2 needs an at_drop source the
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
| A1 | <pending: verify after the local build> |
| A2 | blocked (above) |
| A3 | blocked (above) |
| A4 | blocked (above) |

## Result

<pending>

## Rulings I made

- strata at be39b21b, main's head, not faf9d1ba: the one commit between is strata's CI (TSan in
  two shards), no source change.
- consensus at 008482d, not main's e2f9550: e2f9550 adds the founding API (7f580f5), which is
  consensus-founding-adopt's. **For consensus-founding-adopt:** consensus 008482d and e2f9550 pin
  the same journal (9e507b4), completion (c4d6fab), reactor (f377566), faultlab (b07c702) and task
  (477a7d3), so that quest moves consensus alone. strata main's own journal pin (811d0ce) is older;
  Xapiand's 9e507b4 wins as its declaration comes first.
- Xapiand's varint (4dd60a8, older than strata's efed272) and prospect's task (53a6799) stay as
  they were: neither moved between strata 85c64fb and be39b21b.
- docs/mechanisms/clean-close.md still names consensus f6bc278 and journal a2f10bf as the commits
  its parts landed in: history, true as written, and outside the file set.
