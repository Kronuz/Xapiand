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
- Fix, explore/xapiand/relay-gate-record:140f58902: job 261225-100151-83ed7f passed: the parity_parts binary (67
  checks) and the multi-node parity cases `views`, `delete`, `delete_writers`, `delete_twice` (relays from live
  coordinators still served).

## The change

One refusal in `resolve_index_endpoints_impl`, before `checked_settings`, where every refusal of a writable resolve
already runs ("Refusals before the place"): a clustered write that does not create its index and reads no record
throws `busy`, the same 503 `relayed_shard` answers a stale relay. Every writable view passes `creates=true`; the only
clustered writable resolve with `creates=false` is a relay naming a group, so nothing else changes. Status codes are
unchanged: such relays were already refused, after the save.

The invariant: a clustered resolve writes this node's settings only by following the root's record, or by placing
the index as its create's coordinator.

## The neighbouring row (F3)

"A create coordinated by a node holding no replica saves settings there" is the same class, another site: there the
record is present and `follow_record_impl` (manager.cc:1890) saves the record's counts on any node that resolves a
write, holder or not, so the delete's tombstone (`holders_of`, index_delete.cc:744) never names that node. This
change does not cover it. Its fix is either following the record only on a node the record names, or naming the
coordinator among the tombstone's holders; either needs its own proof that a non-holder coordinator routes without
local settings.

## Plan

A quest in the files query-fixed-cost holds (src/manager.cc, tests/cluster/test_cluster_parity_parts.cc) takes the
two commits, adds a line to docs/mechanisms/index-delete.md "Refusals before the place", and carries the A2 pair
above as its evidence.
