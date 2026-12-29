# The root's scan and pending leaves (D7, D8): lifecycle and owners

> Status: DESIGN CHECK (B56, round 44), before any code. It splits D7 and D8 of
> [shard-group-host.md](../shard-group-host.md) into what this quest builds and what strata
> owns, and gives the lifecycle each new record and the scan follow. Lines cite Xapiand:041011326
> and strata at the pinned a16bd14.

## What the code allows

1. **Pending leaves cannot be root rows written from Xapiand.** The root accepts only strata's
   keys: `decode_command` refuses a put its key's decoder does not accept and an erase of
   anything but a node, load or namespace key (`strata/placement/records.hh:442-463`). A pending
   leave row `(node, group)` is a new record kind in strata, like Q2. The alternative in this set,
   the node record's `attributes`, puts every pending leave of a node into the record the
   membership refresh reads every 250 ms (`membership_root.cc:105`): a node down through a large
   delete would carry them all on every refresh. Not chosen.
2. **No group `drop` entry exists yet.** strata's group has no drop; a shard group's entries are
   Xapiand's (`shard_group.cc`). The drop entry is ours; its answer's membership at its index is
   Q2 (strata).
3. **Start cannot list its live markers without a walk.** The marker is the only record of a
   replica's path (D3), the host's rows name groups, not paths, and the closed records
   (`pool.cc:921`) live in memory only. S5 (a live marker no record names) and S3 (keeps) need
   that list: D6's start store, which B50 moved to step 5 with its measured cost (R76). Tombstones
   are listed already: their drop notes (R84).

## The split

| Piece | Owner | Needs |
|---|---|---|
| Leave rows: tag `V` + node (8 B BE) + group (8 B BE), value: format, kind (`dropped`, `removed`), member incarnation, path | strata (new quest with Q2) | nothing |
| `delete_namespace` that writes a leave row per member of a given membership, in the same command; `ack_leave(node, group)` erases one; `retire` erases a node's rows (bounded per command) | strata | the leave rows |
| A range read of a node's leave rows, bounded per page | strata (`view`) | the leave rows |
| The group's `drop` entry, applied as tombstone first (D7) | this quest | Q2 for its membership |
| The three-outcome root read: present, absent at a named root index, unknown (R1), replacing `ShardMap::record`'s `nullopt` fold (`shard_map.cc:266-300`) | this quest, now | nothing |
| The scan: `scan(node, paths)` at the root leader, one `read_applied`, answers `{index, records of paths, leaves of node}` or unknown; placement RPC op | this quest | leave rows for its leaves half |
| The reconcile: D8's table as one function of (marker, answer) to an action, run at start and at a root epoch move (one scan in flight, coalesced to the latest epoch) | this quest, now (tested against a scan stand-in) | the scan to run for real |
| The start list of live markers | step 5 (D6's start store, R76) | its cost measured |

## Lifecycle: a pending leave row (root)

| From | Event | Root does | To |
|---|---|---|---|
| absent | the index's delete, after the group's `drop` committed | one command: erases `P`+path, puts `V`(m, G) for every member m of the drop's membership (learners included) | pending |
| absent | a removal commits in G (D5) | puts `V`(m, G) kind `removed` | pending |
| pending | the member acks (it finished its leave steps) | erases `V`(m, G), conditional on its version | absent |
| pending | node m retires (M6) | erases m's rows | absent |
| pending | an ack for a row not there | nothing; answers done | absent |

## Lifecycle: the scan (one per node)

| From | Event | Node does | To |
|---|---|---|---|
| idle | start, or a root epoch move | sends one scan (start: the marker paths it knows; epoch: leaves only) | in flight |
| in flight | another epoch move | remembers the latest epoch | in flight, coalesced |
| in flight | answer at root index i | runs the reconcile per marker (D8's table); a coalesced epoch past i scans again | idle or in flight |
| in flight | unknown (no leader, deadline, corrupt record) | nothing on disk; retries at the next epoch move or a backoff | idle |

## Lifecycle: a replica's note (local), extended

R84's note goes at the end of the local steps today. Under D8 it stays as long as the tombstone,
because it is how a start finds the tombstone without a walk:

| From | Event | Node does | To |
|---|---|---|---|
| none | a drop or a leave starts | note (path), synced | noted |
| noted | the steps end (move, rows, files) | ack to the root (D7), then waits for a scan | tombstoned, noted |
| tombstoned, noted | an answer naming G in no record and no leave row | removes the marker, the empty directories, then the note | none |
| tombstoned, noted | unknown, or an answer still naming G | nothing | unchanged |

## What each test proves (adds to the design's Tests)

| Test | Proves | Mutant |
|---|---|---|
| T9a: the reconcile's table, each row with each answer (unknown, present, absent) | unknown changes nothing; tombstone removed only when unnamed | unknown read as absent; tombstone removed while a leave row names it |
| T9b: start with the root leaderless, then with a leader | tombstones stay, then go | the same, end to end |
| T4 (rf 3 half) | a member down through the delete leaves at its next start from its leave row and acks | leave rows from the record, not the drop's membership |

## Questions for the lead

- **Q3. The strata quest.** Leave rows (key, commands, range read) join Q2's strata quest, so
  one strata pin carries both. Default: yes.
- **Q4. The start list (S3, S5).** Waits for step 5's start store. Until then, start reconciles
  tombstones (from notes) and leave rows (keyed by node) and nothing live. Default: yes.
- **Q5. What builds now.** The three-outcome read and the reconcile function with T9a and its
  mutants, against a scan stand-in; the drop entry and the scan's wiring wait for the strata
  pin. Default: yes.
