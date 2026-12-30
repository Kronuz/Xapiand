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

## Re-check (fix round 1, 610c7a8c8)

Commit: 610c7a8c8
Verdict: APPROVE
Date: 2026-12-23

Scope: `git diff 15ff91abc 610c7a8c8` (shard_map.cc/.h, test_cluster_node.cc, journal) and each mutant
against 610c7a8c8. The jobs' commits, 650fb1411 and 7ddcc375c, differ from 610c7a8c8 only in the journal.
All eight jobs were still queued when I wrote this, so nothing here rests on their results. The lead
checks them before accepting: 24b358 and 822a3c must pass, and fc5a95, 456442 and 65dd9b must fail with
FAIL lines that name what each mutant removes.

What I checked, by reading:

1. Q1, the test. root_write_handoff now has a second side, `far` (test_cluster_node.cc:2219). It is the
   node that is not leaving, and the test waits until its copy names the leaving node as leader
   (:2220). Each side has one stamped replacer and one creator. Both go through that node's own
   `ShardMap` (:2243, :2265). `far` does not lead, so `lookup_from` sends its asks with `ask` to the
   leaving node's `serve` (shard_map.cc:337-343).
   - Every answer is checked by value. A replace must show the writer's own attributes, a version past
     the read stamp, and the side's group. A create must return one shard in a group that neither h nor
     g has. Any unknown or other answer fails the run.
   - `CHECK_GT(served, 0u)` (:2317) shows that the leaving node's `serve` reached the branch in that run.
   - `served_unplaced_` is a relaxed `std::atomic` with one `fetch_add` (shard_map.cc:420), read only by
     the accessor (shard_map.h:156). The test is its only reader. It takes no lock and controls no
     branch, so there is no race and no change in behavior on any thread.
2. Q2, the mutants.
   - m4 (597b755c3) removes only the four lines of serve's not_leader answer. It keeps the counter.
     An unplaced answer falls through to `!a`, which is `unavailable` (shard_map.cc:426). `again_after`
     does not retry a write on `unavailable` (shard_map.cc:273-282), so `far` counts an unknown. The
     counter still runs under m4, so the mutant fails on that unknown and not on the coverage check.
   - m1 (a39d57ba1) changes one line, the leader branch's `unplaced ||` (shard_map.cc:328). `serve`
     is untouched.
   - m3 (42ad1ec84) changes the two read-back sites to `index_at(path, false)` (membership_root.cc:790,
     884). A failed write already read at the leader (`decided` false), so m3 reverts exactly the
     read-from-own-records fix.
   - All three are tagged `fails_without` and the command is unchanged. m4's spec says "A1 ... (F1)".

| ID | Status | Blocking | Kind | Introduced | Where | Probe | Class | Regression |
|---|---|---|---|---|---|---|---|---|
| F1 | closed | no | gap | this branch | test_cluster_node.cc:2219-2317; shard_map.cc:419-424 | fc5a95 (m4), 24b358 (head), pending | unplaced is retried on every path | |
| N1 | closed | no | gap | this branch | membership_root.cc:790, 884 | 456442 (m3), pending | decided answer read where decided | |
| N5 | new | no | nit | this branch | test_cluster_node.cc:2317 | none | | 1 |

- F1 is closed once fc5a95 fails and 24b358 passes. Both sites in the class now have a test and a
  mutant of their own: the leader branch has m1 (65dd9b) and `serve` has m4 (fc5a95).
- N1 is closed once 456442 fails.
- N5: `CHECK_GT(served, 0u)` is a timing-dependent coverage check that fails the run. review.md says
  such a check reports what it reached and never fails. It also makes each passing run show that the
  branch ran. The options, for the owner: keep it, or print the count and rely on m4 for the proof. If
  24b358 shows a run that fails only on this check, that is a flake, not a defect.
- Note: the comment on `served_unplaced_` says the home loop counts it. The answer callback may run on
  the root's thread. I did not trace it, and the atomic makes it race-free either way.

Not run: no probes; reading settled Q1-Q3. The results of 24b358, fc5a95, 456442, 65dd9b, 822a3c (TSan),
0aa6e6 (verify), d4e6e4 (A2) and 6e5a55 (A3) were all queued at writing. I ran as a subagent, not as a
session titled `xapiand · reviewer root-write-not-leader correctness`.

## Re-check (fix round 2, 78c845d4f)

Commit: 78c845d4f
Verdict: APPROVE
Date: 2026-12-23

Scope: `git diff 040d4b6c9 78c845d4f` (membership_root.cc create_index and replace_attributes, test
root_write_inflight, its ctest row, journal), plus the docs paragraph at 7e2ab3b0c (the jobs' commit; it differs
from 78c845d4f only in docs and journal; the branch head 8737e3105 adds nothing under src or tests). Each mutant was
diffed against 7e2ab3b0c. I read strata's writer and placement at strata:be39b21b (Xapiand's pin). I ran no probe:
the questions were settled by reading, together with the contributor's probes at 78c845d4f.

Evidence relied on: 261223-095241-e1f255 (root_write_inflight x5 at 78c845d4f): 0 of 5 failed. Each run printed
"12 applied, 84 conflicts, 0 unknown; 96 creates answered the record, 0 no record; 0 wrong". In
261223-093607-7d3b66 (78c845d4f), delete_twice failed 0 of 20 (at 610c7a8c8, b9f98f failed 8 of 20) and handoff
0 of 3. That job exited 1 only because its inflight half used a wrong binary path. Its log shows three
"FAIL: twice" lines, but they are stale: twice.log is appended and not cleared, and the lines match b9f98f's
byte for byte, timings included (N7). Every tagged job of this round (eac9cd running; a4c887, 9a95ee, 7652b3,
25a63a, 814a95, 46cdd0, 52e41e, 25dbb3, 4a8f5a, 34caa9, 71c797, b9045c queued) had no result at writing. This
verdict does not rest on them. The lead checks them before accepting (see Not run).

What I checked, by reading:

1. Q1. Which refusals are newly unplaced, and is a retry safe for each?
   - In `replace_attributes`, `Outcome::refused` comes only from a refusal at prepare (strata submit.hh:73). An
     apply-time conflict comes back `failed`: `placed(1, true, false)` is unknown (membership_root.cc:714). The
     writer never resubmits a replace, because `proposal(c, false)` makes the caller's condition the answer
     (strata root.hh:393). So a refused replace always has placements 0, and nothing of it was placed.
   - strata's `replace_attributes` refuses only for `invalid`, which the path check above it already rules out,
     or for a stamp mismatch (root.hh:385). The prepare reads the applied records plus this leader's pending
     writes. `own()` reads the same replica's applied records later, on the chore, at an equal or later applied
     index. Versions only grow, and an erase followed by a create gets a new version. So if the prepare refused
     against an applied record, the own read shows `moved`, and the answer is a conflict (:895). Only a refusal
     that rests on a pending write still reads the caller's stamp. That is exactly the set :900 now answers
     unplaced.
   - Writes that were decided are never retried. `applied` never reaches :900's unplaced: its `o != applied`
     term is false. A refusal against an applied record answers a conflict.
   - The second DELETE: it is refused against the first DELETE's pending tombstone, so it answers unplaced. After
     the backoff (100 ms; the commit took 4-5 ms), its prepare refuses against the applied tombstone. The answer
     is a conflict naming the tombstone, then index_delete re-reads and answers 404. If the erase came first, the
     conflict names no record, which also ends in 404.
   - A create racing a create: create is `chosen` and can resubmit. A resubmit runs only after an apply-time
     conflict, which wrote nothing. `exists` takes the last prepare's verdict (:784), so `!read.record && exists`
     (:796) means the refusal rested on a pending create. Once that create applies, the retry answers its
     record. If the record was erased in between, the retry creates the path afresh. Both are valid
     linearizations, and the caller had seen no answer yet.
   - A leader change between the refusal and the retry. The new leader prepares only past its ready point, which
     lies past its term's first entry. By then, every entry of the old leader's that can still commit is applied
     there, so the retry sees it. Any other entry can never commit. `pending` is filtered by term (submit.hh:120).
     A write still in the log at the same leader, whose propose threw (dropped at :88, so no longer pending), is
     caught by the retry's apply-time condition. For a create, the resubmit catches it.
   - The retry bound. Both paths go through `again`, which ends at the request's deadline (shard_map.cc:354).
     For `unrequested`, that deadline is 30 s. If the other write stays pending, for example with no quorum, the
     caller gets unknown or 503 at the deadline. That answer is honest, because the other write's outcome is
     itself unknown. Remote asks are retried too: `serve` answers not_leader with hint 0 when the copy names
     itself, and `again_after` retries not_leader. With a stale hint, there is one redirect and then the backoff.
   - Deterministic refusals now retried: `prepare_erase_at`'s "not a tombstone" refusal at the caller's stamp is
     the only one. No caller reaches it: index_delete refuses an empty-holder record before any write
     (index_delete.cc:745-747), and the leave acks only a tombstone's stamp. Nothing new joins N3.
   - A retried ask that was in fact sent: `timed_out` and `aborted` are never retried (shard_map.cc again_after;
     rpc.h:95-96). So a retry never meets its own earlier attempt in `pending`.
2. Q2. Fix round 1's property and Decision A2.
   - shard_map.cc is unchanged since 610c7a8c8. `serve`'s unplaced branch, `served_unplaced_` and
     root_write_handoff's `CHECK_GT(served, 0u)` stay. m1 (82c41d85b, job 46cdd0) and m4 (0ac188cd7, job 52e41e)
     are rebuilt on the new code, unchanged.
   - A2 is unchanged: `failed` sets `decided` false. It reads at the leader and answers unknown unless the record
     moved (:889-900, same as 610c7a8c8). An applied write whose read fails is still unknown. m2 is rebuilt
     (74e451947, job 4a8f5a) against placed_boundary.
3. Q3. The tests and mutants.
   - root_write_inflight checks values. Each round has exactly one applier. Every other replace is a conflict
     whose record carries the applier's attributes, a version past the read stamp, and the same group
     (test_cluster_node.cc:2387). All 8 creates answer one record. There are no unknowns and no missing records
     (:2414-2417). Writers on node 2 go through `serve`, so both sites are exercised.
   - m5 (82aa37397) restores unknown for a refusal still at the stamp (:900 with `&& !known`). That is exactly
     610c7a8c8's behavior. It should fail on "replace k at node N unknown", CHECK_EQ(unknown, 0) (:2414).
   - m6 (86ceada49) drops the `exists` arm. It should fail on "create k answered no record", CHECK_EQ(absent, 0)
     (:2415).
   - m3 (313fd95ff) is the same two lines on the moved code.
   - These are the expected FAIL lines. None of these jobs had run when I wrote this.

| ID | Blocking | Kind | Introduced | Finding (file:line) | Probe | Class | Regression |
|---|---|---|---|---|---|---|---|
| N6 | no | nit | this branch | Two comments describe unplaced only as "does not lead / not ready", but it now also covers a refusal against this leader's in-flight write: shard_map.cc:421 and membership_root.cc:694-695. Behavior is right; the comments are stale. | reading | unplaced only when nothing placed | 2 |
| N7 | no | nit | this branch | 7d3b66 appends to twice.log without clearing it, in a slot checkout it shares with b9f98f. Its log shows b9f98f's three FAIL lines under "0 of 20". The count comes from exit codes, so the result stands. 9a95ee clears the file first. | 7d3b66 log:8115-8118 vs b9f98f log | | |
| N8 | no | nit | this branch | If the other write stays pending (no quorum), a refused write is now retried until the request's deadline. It then answers unknown or 503, instead of answering at once. The answer is the same and honest, just later. | reading: shard_map.cc:354 | | 2 |

- N4 (main) still stands. A `failed` create answers no record, which reads as "did not commit", even though the
  write may commit at the next leader. This round only makes the race more visible.

Not run: no probes of my own. I did not build a forced leader change between the refusal and the retry; the
ready-point and apply-condition argument in Q1 rests on reading strata:be39b21b. The lead must see these
before accepting: eac9cd, a4c887, 9a95ee, 25dbb3, 34caa9, 71c797
(TSan; root_write_inflight is in its ctest set) and b9045c pass. 7652b3 (m5) must fail with "unknown" lines and
CHECK_EQ(unknown, 0). 25a63a (m6) must fail with "answered no record" and CHECK_EQ(absent, 0). 814a95 (m3), 46cdd0
(m1), 52e41e (m4) and 4a8f5a (m2) must fail with FAIL lines naming what each removes. Note: 814a95 is m3 but runs
root_write_handoff, as before. I ran as a subagent, not as a session titled `xapiand · reviewer
root-write-not-leader correctness`.
