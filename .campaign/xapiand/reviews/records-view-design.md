# records-view review: design

Commit: 24a550982
Verdict: CHANGES
Date: 2026-12-21

The design is right to build. One text fix is needed first: the lifecycle table must cover every
event that moves a record or the applied state. Every other finding is non-blocking, or is a hunt
row on main.

## Evidence I relied on

No jobs. A1 is an [artifact] criterion, and the quest has no evidence jobs yet. I read the code at
Xapiand 24a550982 (equal to ac882fcf5 in src/), strata 85c64fb and consensus f6bc278 (Xapiand's
pins, CMakeLists.txt:764-765), and generation-cache at its main (89a8195).

## What I checked myself

The pinned strata group.hh, consensus core.h, driver.h and types.h are extracted under
`.scratch/xapiand/review-records-view-design/` so the cited lines can be rechecked. No probe ran,
because reading settled each question. Answers to the lead's questions:

1. Staleness.
   - On a closed cluster of one the view is linearizable. The single voter applies a command, its
     `advance` erases (group.hh:928, then applied at :930), and only then is the writer answered
     (:931). A fill whose read precedes the apply is refused by the generation the apply moves.
     After the DELETE's 204 no read or write passes `pass_gates` on that node, which is what
     one-delete D2 needs.
   - In an open cluster the fence is per node, at every node except the leader, as it is today
     (F4).
   - The schema tolerates staleness: a save is conditioned on its stamp
     (membership_root.cc:801-825), and an index recreated under a new schema has new groups and a
     new incarnation.
   - Reads that must be linearizable stay root reads: `read` (D7), and found's `read_index` and
     `record_index`, which are blocking lookups that never touch the cache (shard_map.cc:630-658,
     pool.cc:1075). The design should name the last two as unchanged.
2. Invalidation. The table misses `adopt_damaged`, the answers of writes, and `read`'s fills (F1).
   D6's clear on losing the lead overlaps an existing whole drop (F5).
3. Mechanism. generation-cache fits, and nothing in the catalog is simpler (ctrie is compile-time,
   epoch is a clock).
   - Cost of a hit: two read-modify-writes on the lock word plus the shared_ptr's increment and
     decrement. The README measures 72.9-125 ns a hit at 4 threads, against 76-91 µs a request
     removed.
   - Reclamation is safe because `Kept` is immutable. A reader drops its reference outside the
     lock. Only the view's own erase or clear can free the last reference inside the lock (F7).
   - The scope of the generation is the open choice (F2).
4. Scope. This is the smallest buildable step.
   - The CMakeLists.txt change is a new FetchContent dependency, not a pin bump: Xapiand does not
     use generation-cache today.
   - tests/cluster/test_cluster_node.cc is needed because test_shard_map.cc's root is a lone voter.
   - Running the library quest first is right.

The length (about 2,400 words) hides one decision: the generation's scope is a single clause in D2
(F2).

## Findings

| ID | Blocking | Kind | Introduced | Finding | Evidence | Fix | Class | Regression |
|---|---|---|---|---|---|---|---|---|
| F1 | yes | gap | this branch | The lifecycle table (A1) misses three events, and D4's "decode is the path that moves state with no advance" is wrong. (a) `adopt` returns early into `adopt_damaged` when a staged file fails its check. That path resets the state and moves the applied position with no `advance` and no `decode`, and it is reached at runtime from an install's activation. The view then keeps entries across the skipped range, held only by D5's keepalive. (b) The answers of writes insert entries with no row: a create's keep at version 0, which is the table's own "held from a create" state, and `replace_attributes`' keep or forget. (c) D7 says `read` "fills and empties the view", but no row shows it. | group.hh:1307-1327 (early returns at :1315, :1317, :1325), :1344-1350, :1683; shard_map.cc:544-548, :565-570, :589-590; records-view.md:52-60, :92-105 | Add a row for each, with its writer thread, the bump and the bound. For (a), either clear the view when the refresh sees `group->damaged()`, or state the bound as D5's keepalive, with a test: an install whose staged check fails holds no entry past the next keepalive, with a mutant. For (b), state whether a write's answer inserts or erases (see F3). | view lifecycle completeness | "" |
| F2 | no | gap | this branch | D2's "`erase` always moves the generation" is the view's widest decision, and it sits in one clause. Every absent answer takes the exclusive lock and refuses every fill in flight on every path, and so does every namespace apply. Limits says requests on absent indexes "hop each time", so a stream of 404s or sustained creates (the many-indexes workload) can stop the view from filling. Limits:163 says this happens "as `generation_` does today", which is not so: today `forget` moves the generation only when the path was cached, and non-leaders move it once per keepalive tick. A4's workload (present indexes, no writes) cannot see the effect. | shard_map.cc:143, :162-170; records-view.md:33-37, :95, :163 | In the library quest, add per-stripe generations: `erase` moves its key's stripe, and `try_insert` checks both the global and the stripe generation. Alternatively, state the limit truthfully, count refused inserts, and add an A4 row that mixes in absent indexes. | invalidation precision | "" |
| F3 | no | defect | main | `try_insert` is `insert_or_assign`, as `keep` is today, so two answers at one generation land in arrival order. The failure: a node whose replica has not applied a write takes an older fill's answer after the write's own answer, and the older one overwrites. That node is a non-replica coordinator until its keepalive, or a follower until its apply. The DELETE's coordinator can then serve the pre-tombstone record after answering 204. A closed node is safe, because the apply moves the generation between the two answers. | generation_cache.hh:298-302; shard_map.cc:173-189, :544-545 | Guard on `Kept.version`: an insert never replaces a held entry with a higher version (`try_insert` with a predicate, in the same library change). Alternatively, a write's answer erases its path instead of inserting. | read-your-writes at the coordinator | "" |
| F4 | no | gap | main | In an open cluster, `pass_gates`' tombstone fence is per node. One-delete's M1 loss stays open at any node that has not yet applied or heard the tombstone, for up to 250 + 500 ms: a failed leave keeps a replica, that replica takes an acknowledged write, and the leave's resume drops it. The design extends the window to a deposed leader, which today answers unknown (`leads()` → `read_applied`'s quorum probe). It answers as followers already do, so the class is not new. | one-delete.md:41-50; shard_map.cc:307-308; group.hh:341; records-view.md:117-120 | Hunt row: decide whether the fence must hold in an open cluster. The owner's options: keep it per node, as today; or make `pass_gates` read the root when the view's entry predates the last keepalive. | delete fence linearizability | "" |
| F5 | no | nit | this branch | D6's clear on losing the lead overlaps an existing whole drop. `Membership::tick` already sends `Whole::lead` once `root_->leader()` leaves self, and it reads the very snapshot `take()` sets. | membership_node.cc:467-476; membership_root.cc:1105-1110; records-view.md:64-70, :101-102 | Keep one. The `take()` clear also catches a gain and a loss between two membership ticks (`liveness_` never set), so it can replace `Whole::lead` for the view; say so. | one mechanism | "" |
| F6 | no | nit | this branch | The text of the role windows is wrong in two places. Today a new leader serves hits from its cache until the refresh, so it does not "answer nothing". A deposed leader's window is the 500 ms `election_max` plus one 250 ms refresh, about 750 ms, not about 500. | shard_map.cc:469-474; core.h:1569-1573; membership_root.cc:530; records-view.md:113-120 | Correct the two sentences. | role-change windows | "" |
| F7 | no | gap | this branch | D9's clear at the bound is silent, and `clear()` destroys up to 65,536 records inside the exclusive lock. That stalls every reader and the chore's apply. Today an LRU evicts one entry at a time at non-leaders. | generation_cache.hh:309-313; shard_map.cc:185-188; records-view.md:79-81, :161 | Count the clear as a `drops_` reason (/:metrics). Swap the entries out under the lock and destroy them after it. Q1 (a) stands with the counter. | bound visibility | "" |
| F8 | no | nit | this branch | Keys are client-chosen index paths, and `std::hash<std::string>` is unseeded (generation-cache README, "Not for: crafted keys"), so a crafted set of colliding names degrades the linear-probing table that every request thread shares. D1 also does not say that `placed_` keeps its home-loop and `!leads()` guard (shard_map.cc:745). | generation-cache README; shard_map.cc:745-748 | Use a seeded hash for the key. Add one line to D1 about `placed_`. | hashing; scope wording | "" |

## Not run

- Probes: none ran. I did not measure how often fills are refused under a mix of absent indexes or
  creates (F2's suggested A4 row).
- Consensus's follower-side `read()` and ReadIndex internals beyond `read_applied`.
- Whether every strata root command's `writes` names every namespace key it changes: I relied on
  the keepalive ring already using the same list (membership_root.cc:448-453).
- root-close-deadline's rewrite of `RootRecords::close` (D8).
- Whether a damaged replica keeps applying the entries above `b.position` (F1 a).
