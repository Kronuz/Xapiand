# The root's pin and name index

The root leader finds a node by its certificate key's pin and by its name with one key read each,
O(log N) in the node records, instead of scanning every record. Every renewal and join runs that
lookup (`prepare_admit`), so a CA replacement renewing N nodes costs O(N log N) at the leader, not
O(N²). Code: `src/cluster/membership_root.cc` (`pin_alias`, `name_alias`, `index_into`,
`node_into`). Measured: `docs/perf/root-admit-rate.md`.

## The keys

The index is strata placement aliases (`A` + bytes → a node id; strata's
`docs/mechanisms/placement-root.md`), in the root's own strata index beside the node records:

| Alias | Names | Held for |
|---|---|---|
| `p` + the pin's 32 bytes | the node whose certificate key has that pin (M5) | every node, a retired one too |
| `n` + the name, ASCII lowercase | the node of that name | every node not retired |

A node's name is its own in the cluster without case, and a retired node's name is free for a new
node; a retired node's pin keeps its alias, so a retired identity never joins again (M6).

## The identity with the records

The aliases equal the ones rebuilt from the node records: for each node record, `p` + its pin, and,
unless it is retired, `n` + its lowercase name, each naming that node, and nothing else. Each alias
names one node, so two records never share a pin, nor two unretired records a name.

Every command that writes a node record writes its aliases in the same command, through
`node_into`, which writes the directory, the record and `index_into`'s alias writes:

| Command | Its record change | Its aliases |
|---|---|---|
| `prepare_record` (a node recorded) | a new node at its id, or its name, addresses or pin | put the new pin's and name's, erase the old ones |
| `prepare_admit` (a join) | a new node at the directory's next id | put its pin's and name's |
| `admit_boot` (M7) | the record's attributes | none change |
| `prepare_retired` (retire, remove) | state `retired` | erase its name's |
| strata's `drain` (leave) | state `leaving` | none change: strata's `update_node`, which writes no alias |

`index_into` refuses a change whose pin, or whose name while unretired, another node's alias holds
(`version_conflict`), and one whose alias passes strata's key limit (`invalid`); a refused command
writes nothing. So a node recorded under another node's pin or name keeps its record as it was, and
a joiner under a taken name hears `name`, as before the index.

The aliases are root records like any other: a checkpoint holds them, a journal replay rewrites
them, and an installed snapshot carries them, so a recovered root holds the index its records call
for. `tests/cluster/test_root_pin_index.cc` checks each command's aliases by value (`commands`) and
a seeded random sequence against the rebuild after every command, commit, reopen and replay
(`model`).

## Lookups

`prepare_admit` reads the pin's alias, then that node's record: a retired node refuses `retired`, an
unretired one answers itself. A pin alias whose node record lacks that pin is corrupt
(`corrupt_record`). Without one, it reads the name's alias: present, the joiner hears `name`.

The scans left read every record by design: `collect` (the copy a refresh reads), strata's
`view::active` (the active nodes `usable_without` counts at a leave or removal) and `nodes_of`
(repair's liveness). A renewal runs none of them: `RootRecords::admit` refreshes only after an
admission that applied a write, and a renewal writes nothing. A join applies its node record, so
its refresh runs `collect` once and, at the leader, the repair pass that follows runs `nodes_of`
once; both are coalesced, one in flight at a time. `RootRecords::Replica::scans` counts them, and
`test_root_pin_index renewals` checks 0 per renewal and 2 per join.

## Format

Aliases are part of the root's records, open until the first release (D30). A root written before
the index holds no aliases, and its nodes' renewals would then be read as new joins; no released
cluster has one, so the index has no backfill.
