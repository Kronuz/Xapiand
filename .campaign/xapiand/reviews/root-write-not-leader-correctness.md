# root-write-not-leader review: correctness

Commit: 15ff91abc
Verdict: CHANGES
Date: 2026-12-23

The boundary holds by reading: every source of `unplaced` happens before any placement, and the
read-back reads records that already hold the decided entry. One blocking gap: `serve`'s unplaced
branch, A1's remote half, has no test that fails without it.

## Evidence I relied on

- 261223-062631-c4bf68 (root_write_handoff x10 at f1f567103, code = 15ff91abc): passed, 0 of 10
  runs failed. Each run had 3-4 replaced, 4-5 created, 0 unknown, 0 other.
- 261223-034253-0b1247 (unfixed, ada5fea38): 5 of 5 FAIL at test_cluster_node.cc:2279, 2-64
  unknowns a run. 261223-041754-dcb933 (7e4c99d58: Option R without the read-back fix, same
  test_cluster_node.cc as 15ff91abc): 4 of 8 failed on "create unknown"/"replace unknown". 261223-051207-4aaea6
  (15ff91abc): 0 of 8 failed. Read together, these show that each of the two fixes is needed for root_write_handoff
  at the leaving node.
- Still pending, and not relied on: 947120 (m1), 2c0213 and 43efd0 (placed_boundary plain and m2),
  a55369 (A3), a266e7 (TSan) and 699cdc (verify).

## What I checked myself

All of it by reading, at strata:be39b21b and consensus:bc89f1a (Xapiand's pins). I ran no probe:
reading settled every question.

1. Boundary (Q1). `unplaced` has two sources.
   - First source: `placed(0, no reply)` (membership_root.cc:714). It is reached only through
     strata's writer `unready` (a read refused NotReady or Busy) or `deposed` (a read or propose
     refused NotLeader) with `placements == 0` (strata group/submit.hh:60-93). `++placements`
     follows only a propose that returned. Before that point, nothing of this request reached the
     log.
   - Second source: the `cs::rejected` catch (membership_root.cc:716-719). `cs::rejected` comes
     only from Core's `Reject` action (consensus driver.h:1136-1138). For a proposal, Core rejects
     only before placement: at `handle(Propose)` (core.h:1236-1245), at `take_staged`'s per-proposal
     refusal (core.h:835-836) or at `drop_staged` (core.h:853-857). Once placed, the proposal's
     `ProposalPlaced` is deferred to the persist, whatever the role becomes (core.h:843, 918-925).
     After placement a write ends only as `superseded`, `compacted`, `closed`, `fenced` or
     `replica_damaged`. None of these is `cs::rejected`, so each falls to `run`'s fallback, which
     is unknown (membership_root.cc:1386).
   - Resubmits. A rejection on a resubmit iteration (create is `chosen`, so `leader_chose`) follows
     only placements decided as conflicts at apply, which wrote nothing. Calling it unplaced there
     is safe.
   - Conclusion: no placed entry is reported unplaced.
2. Read-back (Q2). `ack::quorum` returns only after this replica has applied the placement
   (strata group.hh:386-401). A prepare refusal ran on this replica past its read index. So `own()`,
   which runs later on the same chore (membership_root.cc:748-760), reads records at or past the
   decided entry. Its role does not matter.
   - A replica deposed in between still holds its own applied state.
   - Close waits for `inflight` (membership_root.cc:1334, 1501), so the index outlives the read.
   - An applied write whose read fails answers unknown, never unplaced (membership_root.cc:886).
   - A failed (placed) write still reads at the leader (membership_root.cc:884).
3. Retry (Q3).
   - Both paths go through `again` (shard_map.cc:343-358): the deadline check, the same timer and
     the backoff from 100 ms doubling to 1 s that reads use. Nothing blocks the loop.
   - A retry happens only after an unplaced answer, and an unplaced write placed nothing, so a
     stamped replace cannot meet its own apply.
   - A create's retry cannot make two records: `create_namespace` refuses an existing path, and
     that create answers the record the path has.
   - `expired` (rpc.h:95) means not sent, so the remote path's existing retry list is not a
     timeout.
4. Answer types (Q4).
   - `AttributesAnswer::Outcome::unplaced` and `CreateAnswer::unplaced` are consumed only in
     `ShardMap::answer` (shard_map.cc:208-238). It turns them into `(nullopt, true)`.
   - `ShardMap::replace_attributes` (shard_map.cc:536-555) builds only unknown, applied or
     conflict. So server.cc:590-594, index_delete.cc:672-754 and manager.cc:176 never see
     unplaced.
   - The test callers (test_shard_map.cc:148, test_cluster_parity_placement.cc:98,
     test_cluster_node.cc:736) take `.record`.
5. Tests (Q5).
   - root_write_handoff checks values: the attributes are the writer's own, the version is past the
     read stamp and the group is h's; a create's record has one shard in a new group; there are no
     unknowns and no conflicts.
   - placed_boundary checks the function's whole small domain that matters.
   - m1 (ebe1d33b6) reverts both shard_map sites. m2 (d20f37f78) turns `placed` into "every write
     that did not apply is unplaced". Their jobs are pending.

## Findings

| ID | Blocking | Kind | Introduced | Finding | Evidence | Fix | Class | Regression |
|---|---|---|---|---|---|---|---|---|
| F1 | yes | gap | this branch | `serve`'s unplaced branch (shard_map.cc:419-424), which answers `not_leader` instead of `unavailable`, is half of A1's fix but has no test that fails without it. root_write_handoff writes only through the leaving node's own map (test_cluster_node.cc:2217), so every ask takes the leader branch (shard_map.cc:328). No remote coordinator asks the lagging node, so the branch is never reached. m1 reverts both sites, and the leader branch alone fails the test. A mutant that reverts only `serve` would pass the suite. Remote coordinators are the common cluster case (any node takes the HTTP write); without this branch they would still get N1's unknown. | Reading: test_cluster_node.cc:2217, shard_map.cc:419 | Add to root_write_handoff a writer on a node that is not leaving, whose copy still names the leaving node during the window. Count the asks its `serve` answers unplaced, so a run shows it reached the branch. Add a serve-only mutant job (`--for A1 --fails-without`) that fails it. | unplaced is retried on every path | |
| N1 | no | gap | this branch | The read-back fix (15ff91abc) has no tagged fails-without job. dcb933 is in substance one (the head without it, with the same test, failing 4 of 8), but `campaign` does not count it. | dcb933 log | Tag an m3 mutant (`index_at(path, false)` at both sites) `--for A1 --fails-without`, or have the lead accept dcb933 as one. | decided answer read where decided | |
| N2 | no | gap | this branch | The second unplaced site, the `cs::rejected` catch (membership_root.cc:716-719), is outside `placed()` and has no test. A catch widened to `std::exception` would report `closed` or `superseded` placed writes as unplaced, and every test would still pass. It is correct today, by reading (see Q1). | Reading | Optional: route the catch through `placed(0, false, false)`, or add a comment naming the consensus invariant. The lead's A2 ruling covers the evidence. | unplaced only when nothing placed | |
| N3 | no | nit | this branch | Some Core refusals are deterministic: TooLarge, DuplicateRequest, and LogFull after the checkpoint retry. They now map to unplaced and are retried to the deadline. The answer is still unknown or 503, as before, but it comes late. Busy (load, not role) is also served as `not_leader`. | membership_root.cc:718, shard_map.cc:419 | Optional: keep unplaced for NotLeader, NotReady and Busy only. | | |
| N4 | no | nit | main | An applied create whose read-back fails answers no record, which callers read as "did not commit" (membership_root.cc:792). This predates the branch; create has no distinct unknown. | Reading | None needed for this quest. | | |

## Not run

- No probes. Everything above is from reading.
- A serve-only mutant run (F1's fix adds it).
- Results of 947120 (m1), 2c0213/43efd0 (A2), a55369 (A3), a266e7 (TSan) and 699cdc (verify):
  pending at writing. The re-review must see them pass, and m1 and m2 fail with FAIL lines.
- Scope: membership_root.*, tests/cluster/CMakeLists.txt and test_cluster_parity_placement.cc:98
  are outside the file set. The lead's ruling covers the first two. The last needs adding.
- Session note: I ran as a subagent, not as a session titled `xapiand · reviewer
  root-write-not-leader correctness`.
