# A relayed write at an absent record

Question (delete-race-whole review F4): can a relayed write (`creates=false`) that races an index's delete or a
holder's leave save the index's settings locally with no placement, and what single change makes it write nothing?

## Answer

Yes, and the race is not needed. A relay whose resolve reads the record absent saves the index's settings here, then
is refused.

1. `resolve_index_endpoints` (src/server/search_views.cc:3047-3049) forces `creates=false` for a relay that names a
   group: its sender placed the index.
2. `pass_gates` (search_views.cc:2991-2999) reads the record before the gate; an absent record, like an untombstoned
   one, passes. A delete that tombstones the index after this read reads absent from then on (shard_map.cc:734).
3. `XapiandManager::resolve_index_endpoints_impl` (src/manager.cc:1848, master's lines) reads the shards again: absent (or closed, in
   a closed cluster of one) gives `recorded` empty. With `creates` false there is no place and no follow, so the
   resolve falls to `index_settings_resolver->resolve_index_endpoints(endpoint, writable, ...)` (manager.cc:1893),
   whose writable `resolve_index_settings` places the shards on this node and calls `save_settings`
   (index_resolver_lru.cc:719-726).
4. Only then does `relayed_shard` (search_views.cc:3065) refuse the relay, 503: the settings document stays.

The delete-race form is one route to step 3: the relay reads the record live in `pass_gates`, the delete tombstones
it or the last holder's leave erases it, and the resolve reads absent. A relay that arrives after the record is gone
reaches the same state with no race, which is what the probe exercises.

## Evidence

- Probe, tests/cluster/test_cluster_parity_parts.cc `stale_relays_create_nothing`: a relay naming group 4242 at an
  index no record holds now also checks `GET /.xapiand/indexes/pr` answers 404. At the probe commit
  (explore/xapiand/relay-gate-record:a3e46e68c, master's code): job 261225-100150-e7ed85 failed as expected: `FAIL test_cluster_parity_parts.cc:241: CHECK(call("GET",
  "/.xapiand/indexes/pr") == 404)`, once per relayed path (2 of 67 checks).
- First fix, explore/xapiand/relay-gate-record:140f58902, inferred the relay from `creates=false`. The parity job
  261225-100151-83ed7f passed, but the full suite at it (261225-102856-d52969, explore head 3ce8578a9) failed 6 of 292:
  - Five are that fix. test_clean_close_status, test_loop_yield, test_memory_floor_restore and test_stopword_search
    abort on the uncaught `engine::Error` busy, and test_node fails its cases with `threw engine::Error busy: Index
    'stale_count' has no record here: a write that does not create it writes nothing` (and five more indexes). Each
    test resolves an index writable with the default `creates=false` in a clustered pool whose root has no record
    (tests/test_node.cc:513, test_clean_close_status.cc:108, test_stopword_search.cc:133,
    test_memory_floor_restore.cc:123, test_loop_yield.cc:774 and :1394), the shape the callers below share.
  - cluster_process_admission is a flake: its one failed check is `the hot copy exits 4.48 s after it began
    admitting, within 3 s`, a timing bound of the admission path, which the resolve never runs. The hunt log records
    the same bound as load-sensitive (hunt.md, "cluster A11 copy-exit margin": 2.62-2.69 s against 3 s, 7 of 20 under
    load).
- The fix replaces it (below). Jobs: see "Jobs at the fix".

## The change

explore/xapiand/relay-gate-record:f8705784c reverts 140f58902; :215bde9d7 is the fix. The view's relay path
(src/server/search_views.cc, `resolve_index_endpoints`) already computes "this request is a relay naming a group" to
force `creates=false`; it now keeps that as `relayed` and passes it to `XapiandManager::resolve_index_endpoints`, a new
last parameter, default false. `resolve_index_endpoints_impl` refuses `relayed && writable && recorded.empty()` with
`busy` (the 503 `relayed_shard` answers a stale relay), next to the other refusals, before `checked_settings`, the place,
the follow and the local resolve. docs/mechanisms/index-delete.md, "Refusals before the place", has its row.

The rule is in one place: only the relay path sets the bit, so no other writable resolve changes. Reads are left out on
purpose: a relayed read at an absent record writes nothing and is refused by `relayed_shard` as before, so its answer
does not change. `relayed_shard` stays the refusal for a present record that lacks the relay's group.

Every relay that names a group reaches the per-path resolve: relays with a group come from `relay_shard`
(search_views.cc, for the document views, `fan_view` and restore) and `write_route`, all to views that pass `recorded`,
so the view's `creates || recorded != nullptr` branch runs. A holder asked to leave (index_delete.cc, the relayed
DELETE) names no group.

The invariant: a relayed write writes this node's settings only by following the root's record.

## Writable callers of `resolve_index_endpoints`

| Caller | `writable` | `creates` | What it resolves |
|---|---|---|---|
| src/server/search_views.cc `resolve_index_endpoints` (view, per path) | `query_field.writable \|\| creates` | the view's, false for a relay | write_document, update_document, delete_document, write_database, commit_database, restore_database: true; write_metadata (writable): false; relays: false with `relayed` |
| src/database/wide_search.cc:117 `resolve` | the view's `query_field.writable` | false | the view's other branch (no `recorded`, not creating): search, count, delete_database |
| src/server/search_views.cc:1721 (metadata of `.xapiand/indexes`) | `query_field.writable` | false | node-local `.xapiand/indexes` |
| src/manager.cc:1783 `follow_record_impl` | true | false | node-local `.xapiand/indexes` |
| src/index_resolver_lru.cc:183 `save_shards`, :231 `save_settings`, :331 `load_settings` | true | false | node-local `.xapiand/indexes` |
| src/database/index_delete.cc:551 `drop_rest` | true | false | node-local `.xapiand/indexes` |
| src/database/schemas_lru.cc:185 (a schema save) | true | true | the schema's index |
| src/database/handler.cc:1149 | true | true | a batch's index |
| tests: test_node.cc:513, :649, :2083; test_clean_close_status.cc:108; test_stopword_search.cc:133; test_memory_floor_restore.cc:123; test_loop_yield.cc:774, :1394 | true | false | test indexes, clustered pool with no record |
| tests: test_query_floor_count.cc:317, test_more_like_this.cc:128 | true | true | test indexes |

Readable callers (writable false): manager.cc:215, main.cc:743, index_delete.cc:766, schemas_lru.cc:127,
lua/processor.cc:537, test_node.cc:2523 and :2547.

A neighbour this change leaves alone: write_metadata_view (writable, `creates=false`) at an index the root lacks takes the
local writable resolve, which can save settings with no place, like the relay did. It is a client request, not a relay;
whether a metadata write at an unrecorded index should create, refuse or save locally is the next reader's question.

## The neighbouring row (F3)

"A create coordinated by a node holding no replica saves settings there" is the same class, another site: there the
record is present and `follow_record_impl` (manager.cc:1890) saves the record's counts on any node that resolves a
write, holder or not, so the delete's tombstone (`holders_of`, index_delete.cc:744) never names that node. This
change does not cover it. Its fix is either following the record only on a node the record names, or naming the
coordinator among the tombstone's holders; either needs its own proof that a non-holder coordinator routes without
local settings.

## Plan

The lead lands the branch on master after a green full suite at the fix (src/manager.cc, src/manager.h,
src/server/search_views.cc, tests/cluster/test_cluster_parity_parts.cc, docs/mechanisms/index-delete.md).

## Jobs at the fix

- Without the fix, at the revert explore/xapiand/relay-gate-record:f8705784c: job 261225-114035-895d46, the parity_parts
  binary; expected to fail with the FAIL line at test_cluster_parity_parts.cc:241.
- The full suite at explore/xapiand/relay-gate-record:787917ad2 (the fix and this note): job 261225-114037-ae0548. It
  carries cluster_parity_parts (the fix's pass) and the six tests the first fix failed. Pending.
