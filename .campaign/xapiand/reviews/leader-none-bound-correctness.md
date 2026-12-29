# leader-none-bound review: correctness

Commit: 67c234cc668781f23f8ecede8356ed7d6b37b709
Verdict: APPROVE
Date: 2026-12-22

APPROVE: lands as is, at this commit's code, with no blocking finding. CHANGES: lands once each
blocking finding's fix and its test pass the suite at the fixed commit; with only nits, an APPROVE.
REJECT: the approach is wrong; the quest is re-planned. A re-check after an APPROVE covers the diff
since that APPROVE's commit; a new class outside the diff is a new quest or a hunt row, not a CHANGES.

Code reviewed: c2071d5ff (fix a9b173abd); 67c234cc6 and 48a288293 change only the journal.

## Evidence I relied on

- 261222-011957-8dd8e6 (build-test at c2071d5ff): full suite 243/243, including every
  cluster_node_* (leaders_crossed, restart_window), cluster_server_join/joincap and the
  cluster_process_* join, rejoin, leave and admission cases: no regression in joins or redirects.
- 261222-011922-721c86: cluster_node_leader_none passes at the fix.
- 261222-011928-e8d8c9 (mutant 322899745, exit 8): fails exactly at test_node.cc:347
  `CHECK(a && a->leader == 0)`, 5 of 5 probes, and nowhere else (5 of 15 checks failed).
- 261222-011933-0b9bea: leader_none 20/20 beside 8 busy loops.

## What I checked myself

By reading c2071d5ff; no probe jobs (nothing left that a run would settle better).

1. Who reads the answer's leader. `KeepaliveAnswer::leader` is consumed only by
   `Membership::answered` (membership_node.cc:629). Joins (joins.cc:79, :186), the shard map
   (node.cc:263, :265) and the server's member list (server.cc:219, :311) read `leader()`, i.e.
   `leader_`, which the fix does not change. So only peer keepalive answers can differ.
2. A leader that has not answered anyone names itself: `leading()` is first (:132). A root
   replica names its replica's leader before the heard check (:132), so leaders_crossed's root3
   path is unchanged. A member that keepalives its leader every tick (:492) is heard on the first
   answer (:650-651); only a leader held by redirect, replica adoption without an answer (:485) or
   a node's own step-down window answers 0, which is the ruling (option 1, master's order kept).
3. leader_heard_ lifecycle. Every write of `leader_` is in set_leader (:701; callers :438, :479,
   :485, :649, :657, :712); no other assignment in src (grep). set_leader clears the flag on every
   change (:702) and is a no-op on the same leader, so a redirect naming the already-heard leader
   keeps it heard (correct: still that leader's own evidence) and a redirect naming an unheard one
   leaves it unheard. Set only at :651 when `answer.leader == from`, after set_leader, in the same
   loop-0 task. Step-down: an answer from the leader naming none or another clears it (:657 / :649);
   this node stepping down: its `leader_` was set by its own tick (:438, flag cleared), so it names
   none at once. Restart: production makes one Membership per Node (node.cc:175, start :366), the
   flag starts false (membership_node.h:239). A term change where the same leader is re-elected keeps
   the flag: correct, it answered as leader.
4. Threading. Every read and write of `leader_heard_` runs on loops_[0]: serve's handler posts
   (:126, post :102), the keepalive callback posts (:619), tick runs on ticker_ (loops_.at(0), :96),
   hurry and missed run from posted tasks. No torn pair: set_leader and the set at :651 are one task.
5. Test determinism. Node 3's stop() clears `*alive_`, so its posted handler never runs and node
   2's keepalive to 3 waits out its deadline; 3 never answers, so the fix's answer at :347 is 0 on
   every path (leader_ is 3 unheard, or 0 after a miss). Only the mutant's failure is timing-based
   (it needs node 2 to hold 3 when asked), and it failed 5 of 5. The final check (:352) is
   deterministic: node 2 reaches leader 1 only through node 1's own answer (node 2 has no root).
   The mutant restores master's serve() expression byte for byte (diff c2071d5ff..322899745 is
   one line, :132); the remaining flag writes are inert there.
6. Bound. `leader_change = retried_exchange = 3 * interval + dial` = 2.5 s (hosts.h:314, :316).
   My derivation of the first wait (:337): a member heard 1 at most until its next tick (<= 1
   interval, an answer racing `lead(0)`), the other member's next tick after that (<= 1 interval),
   each with a keepalive and one hurried ask within their deadlines; nothing re-seeds 1 once no
   member holds it heard. Worst case with full deadlines 4 intervals = 2 s, inside 2.5 s.

## Findings

| ID | Blocking | Kind | Introduced | Finding | Evidence | Fix | Class | Regression |
|---|---|---|---|---|---|---|---|---|
| N1 | no | nit | this branch | The journal's A1 derivation lists two ticks and two deadlines (4 intervals, 2 s at full deadlines) but sums them as "3 intervals worst case before the deadlines"; the conclusion (inside 2.5 s, bound kept) holds. | journal "The fix and the bound"; hosts.h:316 | Restate as "2 ticks + 2 deadlines = 2 s" | bound derivation | "" |
| N2 | no | nit | this branch | A seed or member holding the leader only by redirect now answers a fresh joiner 0, which moves to the next member or seed (membership_node.cc:660-663) instead of following; the window is the holder's own hurried ask (:653, :727), so the cost is at most a tick. Suite green incl. joins (8dd8e6). | membership_node.cc:132, :660 | None needed; keep | answer on own evidence | "" |

## Not run

- TSan: 261222-025459-e0d897 was queued at review time and is not relied on; the threading claim
  above rests on reading (item 4).
- CI (A3) at the landed commit.
- The docs/mechanisms/cluster-membership.md rows (:55, :56, :73) are deferred to the lead after
  root-close-deadline lands, per the quest's Decision; not reviewed as landed text.
