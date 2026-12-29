# A routed write: its lifecycle from the receiving node to the answer

> Status: routing's third fix round (2026-12-08), written before its fixes. Lines cite Xapiand:f73f21cb2. How
> routing works: docs/mechanisms/shard-groups.md, "Where the HTTP side routes"; the ready point per term:
> docs/mechanisms/journal-durability.md; the replica list's entry states: [start-store.md](start-store.md).

## What went wrong (jobs 261208-060545-20c590 and its probes)

Probe 261208-062727-4800e6 (diagnostics on a scratch commit, every node's log kept) shows two causes:

1. **The coordinator's founder never campaigned.** Node1 opened its replica at the create; the group had no leader,
   so its open owed the ready point. Each relayed write refused there marked the endpoint stale (`refuse_unready`),
   and the catalog closed and reopened the group for the next one: 15 opens in 12 s, each in term 0 with no leader.
   A reopen restarts the election timer (1-2 s) and the writes came about 1 s apart (Retry-After 1), so node1 never
   sent a frame for the group, and its voters' wakes never ran. The group elected only once reads opened node2
   and node3 (the wake works: each wake line is followed by that node's votes).
2. **The elected leader refused its own writes.** Node2 led at term 1 but had opened as a follower: its ready point
   was owed, and every write refused `not_leader` naming node2 itself (`role 2 term 1 leader 2`). `route_write`
   stops at a hint it already tried, so every write at node4 and node5 answered 503.

Round 63 (probe 261208-070000-78d118, diagnostics on a scratch commit) found what held the leader-stop phase's
writes past the client's 10 s: every creating write runs the create's coordinator at R and again at T, and the
coordinator waited for every founder, retrying the stopped one until its 10 s deadline (R 10.8 s, then T 10.0 s).
A node in no group with the stopped one (node5) never heard it gone and forwarded a read to it for the forward's
30 s deadline. The tables below carry both fixes.

The leader-stop phase showed a third: a forward to a stopped node waits for the forward's 30 s deadline (node4:
"Request took too long ~50008ms"), since `ShardMap::up` answers every node up. A fourth sits behind it: shard
groups rest (`quiesce`) but no node-gone detector is wired, so a follower at rest under a stopped leader never
elects (quiescence.md: "a host enables quiesce only with a detector").

## The hops

```
client -> R (receiving node): view -> resolve -> routed_elsewhere -> Node::route
   in place: R serves it (leads as last heard, lone voter, or a read at a holder)
   else route_write: target T = hint (if reachable), else first replica up and reachable
      T == R: LocalWrites::serve in process      T != R: forward_write (RpcWritePeers)
T: serve_forward_write -> HttpRelay::serve -> the view (relayed: never routed again)
   -> pin (a founded replica's first open creates it) -> ensure_ready -> propose -> answer
R: the answer, or the failure's row below
```

## Lifecycle of one write

| Hop | State | Event | Does | Next |
|---|---|---|---|---|
| R | received | the view resolves | endpoints from the record (shard map, cached), or the coordinator's create | resolved |
| R, T | resolving a creating write | the index not in `placed_` (a root command on its own record, or a whole drop, forgets it: path invalidation, schema-record.md) | the record read; founds only by the create's coordinator (join-leave.md, the coordinator's table); it goes on once every shard has a quorum of `ok`, so a gone voter never holds it for the found's 10 s deadline (join-leave.md, step 3) | resolved |
| R | resolved | more than one shard, a stream body, node-local, or relayed | serves it here (R-P1's 503 for a multi-shard write at a non-voter) | answered |
| R | resolved | R leads as last heard, is the lone voter, or a read at a holder | serves it here, as T does below | answered |
| R | resolved | otherwise | `route_write`: target = hint when reachable, else the first replica up and reachable | sent |
| R | sent | T is R | `LocalWrites::serve` in process | at T |
| R | sent | T is another node | `forward_write`, hops + 1, the attempt's deadline | at T |
| T | at T | hops past `max_attempts` | refuses `bad_request` | answered |
| T | at T | the relay runs the view | pin: a live or founded-pending replica opens (a founded one is created by its first open); a joiner's pending one does not | pinned |
| R, T | resolved | the view reads the schema | the root's record, cached by its stamp (schema-record.md); a field-adding write replaces the record's attributes at the root's leader, never this node's replica | resolved |
| T | pinned | the write, this replica leading at T' = ready term | proposes | served |
| T | pinned | the write, leading at T' != ready term (or none ran) | the ready point under the turn (barrier, aborts, the id counter raised to the log's), ready at T'; proposes | served |
| T | pinned | the write, not leading | `NotLeader` naming the leader it knows (0: none); the endpoint stays open (no reopen: its election timer keeps running) | refused |
| T | pinned | the group refuses the proposal NotLeader (lost the lead after the check) | `NotLeader` naming the leader it knows | refused |
| T | pinned | no quorum, busy, log full | 503 with Retry-After as an answer (not a failure) | served |
| T | served | | the answer's status, headers, body | answered at R |
| R | answered at R | an answer from T | the client gets it; the hint learns T; T heard | done |
| R | refused | `not_leader` with hint L, L untried | the hint learns L; T heard; next target L | sent (at most `max_attempts`) |
| R | refused | `not_leader` with hint L already tried | 503 with Retry-After (an election in progress) | done |
| R | refused | `not_leader` with no hint | the hint forgotten; T heard; next: the next untried replica up and reachable, else 503 | sent or done |
| R | refused | never ran (expired, not connected, not processed, overloaded) | the hint forgotten; next untried replica up and reachable | sent or done |
| R | refused | `unknown_group` or `unavailable` | the hint forgotten; 503 with Retry-After | done |
| R | refused | `aborted`: the connection to T ended with the call queued on it (T may have read it and proposed) | 504, unknown outcome; never sent again | done |
| R | refused | `timed_out` or `cancelled` after T accepted the call | 504, unknown outcome; never sent again | done |
| R | refused | another definite failure | its HTTP status | done |
| R | sent | `max_attempts` reached | 503 with Retry-After | done |

`max_attempts` is 2 (D8: one forward with a fresh hint, at most two with a stale one).

**What R knows of an aborted forward.** A write is applied only once its entry commits in T's group. R learns that
it never will from T's refusal (`not_leader`, `unavailable`, `unknown_group`: T did not propose) or from a call
that never reached T (`expired`, `not_connected`, `not_processed`, `overloaded`): those answer 503 with Retry-After
or try the next replica. An `aborted` call reached the connection and T stopped answering; nothing T sent can say
it did not propose (a "not proposed" message lost with the connection looks the same), so R answers 504. In
`cluster_process_ready_term` (job 261208-131745-842b7b) all four 504s are this row: each went to the SIGSTOPped
leader, which held it unread until the transport's node-pair detector ended the connection. None applied: the ids
issued are 1 to 9, one per 201, so no 504 took one. Answering those 503
needs the outcome from the group, not from T: a routed write's id kept with its entry, and the next leader, after
its ready point, answering whether that id applied (an entry absent from its log then never commits). That is a
new mechanism, open for the lead (the journal, round 68).

## The founded replica, the election and the ready point

| State at T | Event | Does |
|---|---|---|
| pending (found), no index | a voter's frame (wake), a read or a relayed write opens it | creates the index, opens the group with the founding voters; `put live` |
| pending (join), no index | a frame, a read or a write | not opened: its index is its leader's install |
| open, no leader | the election timer fires | pre-vote, then vote, to the founding voters; a stored closed voter wakes on the frame |
| open, follower or candidate | a write | refused `not_leader` (hint or none); nothing reopens |
| open, leader at T' | the first write in T' | the ready point (journal-durability.md's table); then every write in T' proposes |
| open, follower at rest | its leader's node gone (the transport's node-pair detector) | `LeaderGone`: elects within its timeout |

## Reachability

A node the transport reports gone (its Control connection ended) is unreachable to R's router until R hears from
it again (any answer from it, including a refusal). `route_write` never picks an unreachable node first and never
tries one as an untried replica; a redirect naming it is still followed (its leader said so). Without it a forward
to a stopped leader waits for the attempt's deadline.

A node linked to N on no Control lane (in no group with it) hears no such report: membership reports it instead.
A keepalive miss is the report, not R's own standing: the miss already forgot L and asked the next member, which
names the new root leader within a keepalive or two, so R's standing may never leave up (and, when it does, names no
leader). Job 261208-131733-04d132 shows it: node5, in no group with the stopped node1, logged no standing change
for 23 s while the root elected again, and both its reads of doc2 ended at the forward's 30 s deadline ("Request
took too long! ~30002ms"). Row: `cluster_server_reachable`.

Every miss marks, not only the leader's: a node stopping slowly refuses a probe's `ping` while it shuts down,
which clears its mark, and R's next keepalive to it goes out with the leader already forgotten (job
261216-003532-fdcf0a: nodes 2 and 3 kept node1 reachable past 3 s).

A mark heals by itself: R's probe asks every marked node `ping` each `probe` interval (1 s), its deadline the
interval, at most one ask per node in flight. An answer or a refusal clears the mark; anything else (not connected,
timed out, aborted) keeps it until the next tick. So a mark outlives N's return by at most two intervals, whatever
ended it (a restart, a link dropped while N ran on) and whoever R is, and F4's fast fail (distributed-search.md,
"Failures") holds only while the probes miss. A down N costs one dial per marked node per interval at R.

| Event at R | Reachable set | Probe |
|---|---|---|
| the transport reports node N gone | N unreachable (marked) | N joins the next tick's asks |
| R leads the root and its liveness table moves N to suspect or down | N unreachable (marked) | as above |
| R's keepalive to any node N misses (its deadline, one interval, passed with no answer): the root leader L, or a member asked once the miss forgot L | N unreachable (marked) | as above |
| an answer or a refusal from N to a routed write, R's liveness table moves N to up, or N answers R's keepalive as the root leader | N reachable (mark cleared) | N leaves the asks |
| the probe tick, N marked, no ask to N in flight | unchanged | `ping` to N, deadline one interval |
| that ping answered, or refused with a status | N reachable (mark cleared) | done |
| that ping fails without reaching N's service | unchanged (N stays marked) | asked again at the next tick |
| R stops | unchanged | the timer cancelled; late answers are dropped |
| N never reported gone | reachable | never asked |

Rows: `cluster_server_reachable` (a root leader stopped and back), `cluster_process_restarted` (a root leader
holding shards killed and restarted: the bystander, neither leading the root nor routing to it, counts every
document within the bound), `cluster_process_paused` (the same leader stopped with SIGSTOP and resumed, no restart:
the same counts). Mutant `probe-unheard` (the ping's answer never clears the mark) fails both process rows.

## Class sweep (round 62)

Every place that decides whether a replica opens, and every place that turns `not_leader` into a client answer,
checked against the tables above. The journal (round 62) records the verdicts.

## The cluster delete: a committed intent

> Status: round 78, written before its code, for the correctness re-check's R1 and R2
> (`.campaign/xapiand/reviews/cluster-correctness.md`, "Re-check"). Lines cite Xapiand:c18aa7f1b.

The delete at c18aa7f1b is a synchronous all-nodes operation under a lock: the coordinator holds its remove gate
(`index_delete.cc:539`) while it relays a DELETE to each holder in turn (`drop_elsewhere`, `:353-392`), and only
then erases the record. A holder that does not answer leaves the nodes asked before it already emptied, with the
record kept and a 503 (R1); a write holds its own node's gate while relayed to the coordinator, whose gate waits for
the relayed DELETEs, which wait for those writes (R2). The fix changes the model: the delete commits by one root
write, and every holder drops its replicas afterwards, on its own, holding only its own gate.

**The tombstone.** The index's record stays at the root, its attributes replaced (strata's compare-and-set at the
stamp read, `replace_attributes`) by a tombstone: byte `0xc1`, which no MsgPack value starts with, then the holders
that have not acknowledged, 8 bytes each, big-endian (`src/cluster/tombstone.h`). The holders are every member of
every shard of the record. The delete's incarnation is the record's stamp (version and first group): an ack is a
compare-and-set at the stamp it read, so it never lands on a record made after. The record names the groups, so a
holder knows which replicas are the deleted ones.

**Who drives it.** No node waits on its own gate while it waits on another node: the coordinator takes no gate; a
holder takes its own remove gate for its local drop only, and acks with no gate held.

| State (root) | What every node answers | Writes | A create of the path |
|---|---|---|---|
| live | the index | served | answers the record (as today) |
| tombstoned (holders H) | a read: as solo for a deleted index (not found: `:count` 0, a document 404); a pattern skips it | nudge H and wait for their answers (5 s each at most); still tombstoned: 503 | refused at the root (`create_index` answers none) |
| gone (no record) | as solo for a deleted index | create the index again | founds new groups |
| re-created | the new index | served | answers the new record |

| From | Event | Root does | Nodes do | To |
|---|---|---|---|---|
| live | DELETE at C: C reads the record at the root and replaces its attributes at that stamp with the tombstone of all its holders | commits (the delete's commit point) | C answers 204 once each holder it nudged answered or 5 s passed (below) | tombstoned (H) |
| live | that replace is not answered (no root leader, deadline) | nothing, or the tombstone (unknown) | C answers 503: nothing dropped anywhere; a retry finds the index or its tombstone | live, or tombstoned |
| live | that replace conflicts (another delete or a schema change won) | nothing | C reads again: live, it replaces again; tombstoned, it nudges H and answers 404 | as found |
| tombstoned (H) | C, after its commit: each holder in H nudged at once (a relayed DELETE, served as the holder's leave), C's own leave inline | nothing | each nudged holder leaves (below) | tombstoned (H') |
| tombstoned (H) | holder h leaves: reads the record at the root; it is tombstoned and names h | nothing | h takes its own remove gate, writes a leave intent, drops each replica of the record's groups it holds, deletes its settings documents, forgets its caches, removes the intent, releases the gate | tombstoned (H), h dropped |
| tombstoned (H), h dropped | h acks: replaces the tombstone at its stamp with H less h | commits | a conflict: h reads again and acks again while the tombstone names it | tombstoned (H less h) |
| tombstoned (empty) | the last ack | h's ack is the record's erase: its empty tombstone replaces nothing, the record goes at the stamp h read (`prepare_erase_at`) | nothing | gone |
| tombstoned (H) | h is down | nothing | h's replicas stay on its disk; h leaves at its next start (below) | tombstoned (H) |
| tombstoned (H) | h starts | answers h the paths whose tombstone names h (`tombstones` placement op) | h leaves each, retried each second for 30 s while the root does not answer, never past the server's stop | tombstoned (H less h) |
| tombstoned (H) | a request at node n meets it (pass_gates) | nothing | n in H: n leaves (detached); a write: nudges H, waits for gone | unchanged, or less n |
| tombstoned (H) | h crashes during its leave | nothing | its leave intent finishes the local steps at start, never touching the record (N4), then the start's `tombstones` acks | tombstoned (H less h) |
| gone | a create or a write of the path | records new groups | founds them | re-created |

**Every step's key (round 80, R5 and R6).** The class: a delete step that acts by path, or by a holder set other than
the tombstone's at its stamp, can act on a record or replica made after the delete. Every step names its key:

| Step | Acts on | Keyed by |
|---|---|---|
| commit | the record | replace at the stamp read (version and first group) |
| a holder's drop | its replicas, settings documents, caches | under its own remove gate, the record read again at the root: dropped only while the tombstone at that stamp names this node (no erase can land then, so the path is not re-created), and only a replica whose group the record names |
| ack | the tombstone | replace at the stamp read, the holders less this node |
| erase | the record | the last ack: a tombstone with no holders is never stored, its replace at the stamp read is the erase (the root's `replace_attributes`) |
| a second leave at one node | nothing | the gate orders it after the first; its read finds the tombstone without it, or no tombstone: it drops nothing |
| reconcile at start | each tombstone naming the node | a leave, keyed as above |
| a recovered `leave.` intent | its replicas | the groups the intent recorded with its keys |
| node remove / retire | every tombstone naming the node | the retire's own root command strips the node from each and erases each it empties: no tombstone names a retired node |
| re-create | the path | the root refuses it while a tombstone is there; once erased, new groups (group ids never reused) |
| a delete that reads no record (N9) | none | answers 404 and touches nothing: no second read, no drop, no intent (no record, no stamp, no step) |
| the root read itself (N13) | per its state | `Server::read` answers one of four: present and absent (as above); unknown (no leader, no answer, or no node runs: starting, being replaced, stopped) answers 503 before any step, coordinator or relayed: no gate, no drop, no intent; closed (a cluster of one with its port closed, named by the server, never inferred from no answer) runs the node's own delete by path with an `index.` intent |

| From | Event | Root does | Nodes do | To |
|---|---|---|---|---|
| tombstoned (H), h in H | `node remove h` (h down) or `--force` | in the retire's command: each tombstone naming h replaced by H less h; an emptied one erased | nothing | tombstoned (H less h), or gone |
| tombstoned (H), h dropped and acked or erased | a second leave at h (relayed DELETE, `met`, a write's `gone`, reconcile) | nothing | takes h's gate after the first, reads: not named, drops nothing | unchanged |
| gone, then re-created | a stale leave at h read the old tombstone before | its ack or erase at the old stamp conflicts | nothing dropped: its drop ran under the gate while the old tombstone named h | re-created |

**What the 204 means.** The delete is committed: no node serves the index again, a refused write never lands in
it, and its replicas go as each holder leaves. With every holder up, the 204 follows their drops and the record's
erase, so a write right after it creates the index anew. A holder down holds the path's tombstone until it starts:
until then a create of the path answers 503 naming it.

**A recovered intent defers to the root (N4).** A holder's leave writes a `leave.` intent; the legacy delete
(a cluster of one whose port is closed, a node-local index) keeps its `index.` intent. A start finishes a `leave.`
intent's local steps only, never as coordinator, and the record is the root's: the start's `tombstones` read acks
it. An `index.` intent belongs to a node that is its own root, and finishes as before.

**Limits.** A node partitioned through the delete, never restarted and never asked about the
index, leaves when a request at it or a write anywhere meets the tombstone. A stale record cached at a node that is
no holder routes a write to a dropped group, which refuses it (the replica's open reads the tombstone as no record).

**Tests.** `cluster_parity` delete, rows `down` (a holder killed, DELETE answers 204 within 10 s, every live node
answers the deleted index at once, and the killed node's directory goes once it starts again), `refused` (two of
three nodes down: 503 within 10 s, and every document reads back once they return), `twice` (two DELETEs at once:
204 and 404 within 10 s, the index gone everywhere) and `writers` (a DELETE while every node writes: 204 within
10 s, no pre-delete document returns, every write acked after the 204 reads back everywhere). Mutants:
`drop-before-commit` (C runs its own leave before the tombstone commits) fails `refused`; `gate-across-ask` (C
holds its remove gate across the nudges) fails `writers` and `twice`. Every step's key: `cluster_parity` delete `removed` (a holder
killed, the DELETE answers 204, `node remove` retires it, and a create and a write of the path land within 15 s);
test_index_delete_node `test_a_stale_leave_keeps_a_recreated_index` (two leaves at the last holder paused at their
acks; the first erases, a write re-creates the index, the second's ack conflicts and the new record and document
stay); test_index_delete `test_a_keyed_drop_leaves_another_group` and `test_a_leave_intent_keeps_its_groups`. The root
read's states: test_index_delete_node `test_a_delete_after_the_cluster_stop_touches_nothing` (an open node's DELETE
after `cluster_server->stop()` answers 503, the shard files stay with no intent, and the documents read after a
restart); mutant `unavailable-as-own` (no running node answers closed) fails it.
Mutants: `no-ack-on-remove` (the retire strips no tombstone) fails `removed`; `by-path` (the last leave erases by
path, and a drop takes any group at the key) fails the stale leave and the keyed drop.
