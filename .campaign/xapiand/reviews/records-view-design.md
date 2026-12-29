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

## Re-check (revision 2)

Commit: 121ac67ae
Verdict: APPROVE
Date: 2026-12-21

F1 is closed: each of its three events has a row, a writer, a bump and a bound, and the two new
tests each kill a mutant no other mechanism hides. The decisions on F2, F3 and F7 are right, and
F5, F6 and F8 are closed. Three notes, none blocking.

### Evidence I relied on

No jobs: A1 is an [artifact] criterion. I read the diff 24a550982..121ac67ae of
docs/design/records-view.md, and the code at Xapiand ac882fcf5, strata 85c64fb (group.hh, extracted
in `.scratch/xapiand/review-records-view-design/`, now with shard_map.cc beside it) and
generation-cache 89a8195.

### What I checked

1. F1 (a), turning damaged.
   - A damaged replica applies nothing above the checkpoint. The earlier Not run is settled by
     reading. `drain` pops every non-install item while `damaged_` is set (group.hh:856).
     `refuse_damaged` acknowledges a delivered range unapplied (:1787-1795). Only a reinstall's
     activation moves the state again, through `adopt`, then `decode` (:1327), and D4 clears there.
     So D5's "it applies nothing" is right, and the keepalive is a damaged follower's only signal.
   - The 250 ms bound holds at a damaged leader, and it is in fact held twice.
     `read_applied` throws at once (:340). A read already waiting is answered by `fail_waiters`
     through `refused_` (:1738-1756, checked in `applied_waiter`, :989-1003). `read` then sets
     `s.leader = 0` (membership_root.cc:647-649), so `take` sees the lead move from self to 0 (D6)
     and clears in the same refresh as the damaged flag. The worst case is one 250 ms period plus
     a `driver().read` already in flight.
   - A damaged leader acknowledges no write it has not applied. `answer_waiter` runs after the
     apply (group.hh:929-931), and `enter_damaged` fails every waiter (:1782). The clear's window
     therefore serves nothing an acknowledged write replaced.
   - `view_damaged` is deterministic. A marker written before the install starts is read at
     :1317. A learner holds no lead, so D6 does not clear and no keepalive names the path: only
     `take`'s damaged clear can empty the view, and M10 dies.
2. F1 (b), a write's answer. `create` (shard_map.cc:589-590) and `replace_attributes` (:536-548)
   are the shard map's only writes that keep or forget. An erase that moves the path's stripe
   refuses every fill whose lookup preceded it. A fill begun after the answer asks the leader,
   which applied the write before answering. `view_write_answer`'s M11 (the answer inserts at an
   unmoved generation) lets the held fill overwrite, so the test kills it.
3. F1 (c), `read`. It is folded into the miss row. Its answers follow main's `read`
   (shard_map.cc:562-570): present inserts, absent erases, unknown keeps nothing.
4. The whole lifecycle table, re-walked under the fix rule. Every state now has a way out, and
   every event that moves this node's applied state or a role names a clear:
   - an apply (D4);
   - an install (`decode`);
   - `adopt_damaged` and `become_damaged` (the new row);
   - a lead gain or loss (`take`, `drop`);
   - a close.

   A fenced replica is not a gap. It applies nothing (`drain` takes its queue), and a fenced
   leader's `read_applied` fails through `refused_`, so D6 clears.
5. F2. Per-stripe generations fit generation-cache's single lock. `get_with_generation` returns
   both generations under the shared hold, and `try_insert` compares both under the exclusive
   hold. The Limits line, an erase refusing 1/64 of the fills in flight, is the real cost.
6. F3. The rejected version guard is rightly rejected. `replace_attributes` is conditioned on the
   stamp because "a delete and re-create at the same version" exists (membership_root.h:213-214),
   so a version cannot order two records of one path. The write erase closes the 204 case.
   Arrival order between two fills with no write in between is bounded by D5, as stated.
7. F7. Destroying after release is a swap of `hash_entries`' slots (generation_cache.hh:216,
   :309-313). A count of the bound's clear is enough for Q1 (a).
8. F5. D6 is now the view's one role clear, and `Whole::lead` stays only for `placed_` and the
   epoch. Closed.
9. F6. Both windows are corrected. A new leader serves hits until its refresh
   (shard_map.cc:469-474), and the deposed leader's window is about 750 ms. Closed.
10. F8. `hash_entries` XORs its seed into `std::hash`'s output before mixing
    (generation_cache.hh:148), so a full collision of an unseeded string hash survives every
    seed. XXH64 under a per-process seed removes that collision. xxhash.c is compiled
    (CMakeLists.txt:979, :1057). D1 now states the `placed_` guard. Closed.

### Findings

| ID | Blocking | Kind | Introduced | Finding | Evidence | Fix | Class | Regression |
|---|---|---|---|---|---|---|---|---|
| F1 | no | gap | this branch | Closed by D3, D4's F1 (a) and the table's three rows, with `view_damaged` (M10) and `view_write_answer` (M11). | records-view.md D3, D4, D7, table; group.hh:340, :856, :1315-1350, :1683, :1738-1795 | none | view lifecycle completeness | "" |
| F2 | no | gap | this branch | Decided: per-stripe generations in the library quest, with Limits truthful. No generation-cache quest file exists yet (`.campaign/xapiand/quests/`), so Q2's library quest is the lead's to write. | records-view.md D2, Q2 | Lead: open the library quest. | invalidation precision | "" |
| F3 | no | defect | main | Decided correctly: the write erase closes it. The version guard is refused on a real repeat of a version. | membership_root.h:213-214; shard_map.cc:536-548, :589-590 | none | read-your-writes at the coordinator | "" |
| F5 | no | nit | this branch | Closed. | records-view.md D6 | none | one mechanism | "" |
| F6 | no | nit | this branch | Closed. | records-view.md, "The hard case" | none | role-change windows | "" |
| F7 | no | gap | this branch | Decided correctly. Note: `drops_` is indexed by `rpc::RootChange::Whole`, a field of `KeepaliveAnswer` on the wire (rpc_methods.h:152-155). A `bound` reason should be a metric label outside that enum, or the design should state that it never goes on the wire, to keep "no wire change". | shard_map.h:143-150; rpc_methods.h:151-159 | One line in D9. | bound visibility | "" |
| F8 | no | nit | this branch | Closed. | generation_cache.hh:148; CMakeLists.txt:979, :1057 | none | hashing; scope wording | "" |
| F9 | no | gap | main | D3's write erase covers the shard map's `create` and `replace_attributes`, but two other creates bypass the view: placement's (shard_map.cc:787) and found's `read_index` (:633). A fill of a tombstoned record still in flight across a delete's erase and a re-create through placement can land after the create at a non-replica coordinator. That node then serves the old tombstone, and a write answers "deleted" until the keepalive (D5, about 750 ms). Main has the same race. | shard_map.cc:633, :742-790 | Either erase the path at placement's create answer as well, so one rule covers every write, or name the window in Limits. | read-your-writes at the coordinator | "" |

### Not run

- Probes: none ran, because reading settled every question.
- I did not measure the refused-fill rate under absent indexes (F2's A4 row), nor how long
  `driver().read` takes at a damaged or fenced leader (the extra bound in item 1).
- I did not read root-close-deadline's `close` (D8).

## Re-check (converge ruling)

Commit: ddd3015b75616c145bc659266a65394d6853eef9
Verdict: APPROVE
Date: 2026-12-22

Scope: the one question `campaign converge` raised. Are the six evidence rounds one defect class that
the view's design (docs/design/records-view.md rev 2) does not end, or the lead's three-way split:
(1) loaded-suite flakes that also fail before this branch, (2) one leader-branch read gap fixed at
records-view:3ffe48408, (3) G1's tests, added at records-view:ddd3015b7?

Ruling on the ruling: the conclusion is right. No mechanism of the view recurs across the rounds, and
the design stands. One part of the split is imprecise. delete_writers' 503 is not a plain load
flake. It is the write-side sibling of gap (2): a root ask meets a replica that refuses during the
window where the copy's `leads()` lags the replica's role (or the leader stalls), and the ask is
answered unknown once. That class exists on main (Introduced main), and this branch neither adds it
nor widens it. Reads are now closed on both branches, and writes remain open. It is a hunt row
(row 755 already says so), not a converge class against this quest.

### Evidence I relied on

- Job logs, read directly (no new runs needed to attribute them):
  - 261222-225659-0d1457 (records-view:a7e05f1c5). The delete_writers DELETE at node2 answers 503
    in 1.7 s at index_delete.cc:752 (`replace_attributes` unknown). Its root read at :730 had
    already answered present. Node1, the root leader, logs `this node (1) up -> suspect -> down` at
    33541.163, 251 ms before the 503 at 33541.414. The pre-delete documents are still there
    afterwards, so nothing was decided.
  - 261217-101231-cb65fe (query-floor d74f662ca, in master, no view). The same 503 at
    index_delete.cc:752, also with a node1 self-suspect earlier in the run.
  - 261214-211540-940d7b (cluster a6a28c525, in master, no view). A 503 in 5.5 s, "the leave's
    ack", index_delete.cc:675: the same `replace_attributes` unknown, at the leave instead of the
    delete.
- Counts over every job log since 2026-12-01, from
  `.scratch/xapiand/review-records-view-design/count_writers.py`. Results are classed by whether the
  job's commit contains the view (records-view:cc67bd085) and the retry (records-view:3ffe48408).
  - delete_writers:
    - Pre-view: 98 passed, 3 failed. One failure is 96eb3e, a TSan run where every process test
      failed, so 2 failures are real.
    - At view commits: 3 passed, 1 failed (0d1457).
  - leader_down:
    - Pre-view: 95 passed, 1 failed (the same TSan run, 96eb3e).
    - At view commits before the retry: 1 passed, 1 failed (c17166).
    - At view commits after the retry: 2 passed, 0 failed.
- 261222-225655-4ef3a3 (m8-leader-read-once): done. Reading the G1 mutant jobs and the head suite
  is the lead's job under the ruling, not this review's.

### What I checked myself

- **Fast unknowns.** I traced every path that can answer a root write unknown quickly. The DELETE's
  bound is 10 s, and the ask timeout is 2 s (shard_map.cc:369). A 1.7 s or 0.4 s unknown is
  therefore an answered refusal, not a deadline. Candidates:
  - `expired`, `not_connected`, `not_processed`, `overloaded` and `not_leader` are all retried by
    `again_after` (shard_map.cc:260-283).
  - That leaves two:
    - The serving leader's `Status::unavailable` (shard_map.cc:415), sent when `leads()` holds but
      the root answered nothing.
    - `aborted`: the connection ended mid-call.
  - The logs cannot tell these two apart, and both are on main. In the first case, the leader's
    `RootRecords` answers unknown when `index_at` is unknown after the submit
    (membership_root.cc:852-854), or when the submit failed with the stamp unmoved
    (membership_root.cc:861). `submit` folds a refused proposal (`cs::rejected`, not proposed)
    into the same `Outcome::failed` as an unapplied reply (membership_root.cc:710-714).
- **What the branch changed on this path.** In `git -C <worktree> diff master...HEAD`, the write
  ask is unchanged. The only addition is `lookup_until`'s wrapper (shard_map.cc:297-302), which
  erases the path from the view when a write answers and does not change the outcome. Master's
  leader branch answers once for every op (master shard_map.cc:307-309). The branch's leader branch
  retries reads only (shard_map.cc:316-330: `again_after(op, nullopt)` is false for create and
  attributes). `serve` is unchanged.
- **Siblings by op at a coordinator whose lead just moved:**
  - Reads (`record`, `stamped`, `shards`, `read`, `tombstones`) retry to the deadline on both
    branches now. They are closed by 3ffe48408 and `root_read_handoff`.
  - `paths` always answers.
  - `create` (shard_map.cc:755-759): the root's `create_index` answers a no-record reply, never
    nullopt, and the caller reports `Placement::Outcome::unknown`. A refused create at the lag
    therefore fails the create once, with the same shape as `attributes`.
  - `attributes` is the open site; see N1.
- **The design's role-change section** (records-view.md:128-135) and the lifecycle table
  (records-view.md:121) describe what the view answers through a role change. They do not describe
  the ask. Gap (2) was the read ask during the `leads()` lag, so the view was not a cause. The fix
  belonged to this quest because the quest owns the read path (Decision msg-1351). The write ask is
  outside its file set's purpose, and no view state takes part in it.

### Findings

| ID | Blocking | Kind | Introduced | Finding | Evidence | Fix | Class | Regression |
|---|---|---|---|---|---|---|---|---|
| N1 | no | defect | main | The write sibling of gap (2). A stamp-conditioned root write (tombstone, ack, schema, create) refused while the copy's `leads()` lags the replica, or while the leader stalls, answers unknown once. A read in the same window now retries. Write sites: shard_map.cc:323 (leader branch, writes not retried); shard_map.cc:415 (`serve` sends every root non-answer as `unavailable`, which `again_after` does not retry for writes, while `not_leader` would be retried); membership_root.cc:710-714 and :852-861 (a proposal refused before proposing is not told apart from an unknown outcome). It surfaces as delete_writers' 503 at index_delete.cc:752 (cb65fe, 0d1457) and :675 (940d7b). | Job logs 261217-101231-cb65fe, 261214-211540-940d7b, 261222-225659-0d1457; `count_writers.py` | Hunt row (refines row 755). Either `serve` answers `not_leader` when its replica does not lead, or the root's write answer reports "not proposed" separately from "unknown", so the asker retries. A `replace_attributes` at a stamp is safe to ask again: a retry after an applied first try conflicts and reads again. Test: `root_read_handoff`'s fixture with `replace_attributes` through the handoff, no unknown. | a root ask during the lead's lag answers unknown once | "" |
| N2 | no | gap | this branch | The ruling's (1) lists delete_writers as a load rerun. It shares (2)'s mechanism on the write side and is on main (N1). Neither the landing nor the view's design changes. Only the ruling text and the hunt row should say "the write side of (2), main". | This review, N1 | Reword when the ruling is next touched; no code. | ruling attribution | "" |
| N3 | no | gap | this branch | leader_down's "same at master" rests on code identity (master shard_map.cc:307-309) and on m8 at the branch, not on a run at master. The record shows 0 real failures in 95 pre-view runs against 1 in 2 at view commits before the retry. The retry closes the gap at the head either way, and `root_read_handoff` fails without it (4ef3a3). Whether the view made the window likelier is unmeasured, and it no longer matters for landing. | `count_writers.py` output | None required; note it if leader_down appears again at the head. | a root ask during the lead's lag answers unknown once | "" |
| N4 | no | nit | this branch | delete_writers' rate cannot be told apart by this branch: 1 of 4 at view commits against 2 of 100 before. Seeing at least one failure in 4 runs at the base rate has a probability of about 0.08. By mechanism the view only lowers root load (writers' PUTs hit the view), and it does not touch the write ask's outcome. | `count_writers.py`; shard_map.cc:297-302 | None. | none | "" |

### Not run

- No build and no new jobs. A deterministic write-side handoff test (N1's test) would prove the
  sibling by a run at master and at the head equally. It is a hunt item, not this quest's.
- Whether 0d1457's fast unknown was `unavailable` (shard_map.cc:415) or `aborted`: no rpc log
  records it. Both are on main and both are covered by N1's fix.
- I did not read the G1 mutant jobs or the head suite (the lead's, per the ruling), A4's table,
  A3's TSan, or CI.
- Notes: this reviewer ran as a subagent, not as its own titled session.
