# duplicate-boot-clock review: correctness

Commit: ac40073207ac96f23432fd9477ca131575ab5573
Verdict: APPROVE
Date: 2026-12-24

APPROVE: lands as is, at this commit's code, with no blocking finding. CHANGES: lands once each
blocking finding's fix and its test pass the suite at the fixed commit; with only nits, an APPROVE.
REJECT: the approach is wrong; the quest is re-planned. APPROVE pending J1 J2: an APPROVE once the
named jobs pass (a fails-without job by failing); the tool settles it, CHANGES naming a job that does
not pass, and reads it pending until then. A job still running is never a gap, nor a CHANGES. A
re-check after an APPROVE covers the diff since that APPROVE's commit; a new class outside the diff is
a new quest or a hunt row, not a CHANGES.

## Evidence I relied on

- 261223-195514-4b566e: cluster_membership_* pass at ac4007320 (A1, A2).
- 261223-195522-d008a7 (base clock, fba86fedf) fails 6 checks, test_membership.cc:419-422, 432, 441;
  261223-195527-91aed0 (`election != 0` mutant, 88231a666) fails 8, :422, 423, 432, 436, 441, 443,
  455 x2. Both fail on assertion lines, not on the build (A1, A2 fails-without).
- 261223-195536-6ba547 at ac4007320: the full suite 274 of 274 at -j4, beside cluster_process_three
  and cluster_cert_renewal_process_crash 10 of 10 each (A3). cluster_process_admission is in that
  suite, so the in-process hot copy (one root, no re-election) exits `duplicate` within 3 s
  (tests/cluster/test_cluster_process.py:1354).
- 261223-195545-72f503 (build-test at ac4007320) is invalid, not failed: it hit its 30-minute
  deadline inside the build (ninja 577/728). Its rerun 261224-022654-a63dd7 at b5b4aa14a (journal-only
  diff from ac4007320) was running when I wrote this; `land` waits for it as the build-test check.

## What I checked myself

Scripts in /Users/kronuz/code/Kronuz/Xapiand/.scratch/xapiand/review-duplicate-boot-clock-correctness/
(`run.sh`, `model.cc`). I ran them once under quiet light against the worktree at b5b4aa14a (src and
tests the same as ac4007320), then queued them as job 261224-023804-a276bc at ac4007320 (still queued
when I wrote this; rerun with the same command).

1. Model check (Q1), `model.cc`: the real `DuplicateClock` and `LivenessTable` over 16,905 answer
   sequences, each run as a supervisor's restart (original last heard at -0.2 s) and as a hot copy
   (original heard every 500 ms), at the fix and on a frozen copy of the base clock. The sequences
   vary: hello refusals with no election named up to h, a gap, keepalive answers naming the election;
   the same leader re-elected, another leader, or a flap (E8 then E10); a stale answer naming the
   previous election; a late hello refusal after the keepalives start, or just after the re-election.
   - Fix: 0 restarts refused outside the documented residual (an unnamed answer under an election the
     clock never saw named; docs/mechanisms/membership-admission.md "Not covered"). 450 refused inside
     it, all with the hellos spanning the re-election. 0 hot copies late (an answer at or past 2.5 s
     after the last first-answer of a new leader or election that did not end it). 0 hot copies still
     unrefused at 10 s.
   - Base: 1,425 restarts refused outside the residual (the defect this quest fixes) and 1,145 inside
     it.
   - The clock cannot admit anything: the leader's `LivenessTable::duplicate` decides admission
     (src/cluster/membership_node.cc:208, :345), and `ends` only decides when a refused boot gives up.
     A restart always moves `since` later, so extra restarts can delay a hot copy's exit but never
     admit it.
2. Mutants on the `ends` condition (src/cluster/membership_admission.cc:98), each run under test_retry
   and the model:
   - never (`by != from` alone): KILLED, 10 checks (:419-422, 432, 436, 441, 443, 453, 454); model
     shows 3,515 DEFECTs.
   - provisional-only (`election != 0 && window == 0`): KILLED, 4 (:436, 443, 453, 454); model shows
     1,127 DEFECTs.
   - unnamed-too (`by != from || election != window`): KILLED, 4 (:422, 423, 455 x2); model shows
     1,319 late hot copies and 40 that are never refused.
   - no-by (`election != 0 && election != window`): SURVIVED (N1).
   - newer-only (`election > window`): SURVIVED (N2).
3. Values (Q2), derived from the scenarios rather than the code. In e78, the first E8 answer at
   2.8 s restarts the clock, and E8's window for a boot last heard at -0.2 s ends at 2.6 + 2.0 =
   4.6 s, where the offer comes. In e78early, E8 at 1.5 s restarts the clock and the offer comes at
   3.5 s. The hot copies end at 0.3 + 2.5, 1.5 + 2.5 and 0 + 2.5 s. Each matches the quest's outcome
   statement. The old `since == t0` check after the named answer becomes `since == t0 + 1000 ms &&
   window == 7`, with checks on both sides of the new end (`!ends` at 3499 ms named and unnamed,
   `ends` at 3500 ms): stronger than before, not weaker.
4. root-pin-index (Q4): `git diff master...quest/xapiand/root-pin-index` touches only
   src/cluster/membership_root.{h,cc}, tests and docs. Its behavior change (4713dacfb) is in the join
   path `RootRecords::admit(Join, ...)`, which now refreshes only after a write. This quest reads none
   of it. The node side reads the leader's `duplicate` answer, `election()`
   (src/cluster/membership_node.cc:835) and `from`. The leader computes them from `LivenessTable` and
   from `RootRecords::admission` / `admit(node, boot, number)` (M7, membership_root.cc:1573 on master),
   and root-pin-index leaves all of these unchanged. This quest assumes nothing that quest changes.

## Findings

| ID | Blocking | Kind | Introduced | Finding | Evidence | Fix | Class | Regression |
|---|---|---|---|---|---|---|---|---|
| N1 | no | gap | main | The `by != from` clause of `ends` is not pinned. With it removed, test_retry passes, yet the model refuses 165 more restarts. Each is a new leader whose first answers are hello refusals after a named start under the old leader, which violates the note's "started, another leader, starts again" row. The (3, 9) case at test_membership.cc:449-455 also changes the election, so it never isolates the leader change. The base test had the same gap. | run.sh no-by mutant: SURVIVED; model 615 vs 450 residual-class refusals; src/cluster/membership_admission.cc:98 | A test_retry step: `ends(1, 7, t0)`, then `ends(3, 0, t0+1900)`, then `since == t0+1900` | clock restarts per leader | "" |
| N2 | no | gap | main | `election != window` also restarts at an older election. A stale answer naming E7 after E8's first answer postpones a hot copy's exit by the gap, once per stale answer: model 3,573 sequences at the fix and 2,529 at the base, 2,031 under `election > window`. It never admits the copy. Getting there needs reordered replies from one leader, and I did not show that with a run. test_retry pins neither behavior: the newer-only mutant survives. | run.sh newer-only mutant: SURVIVED; model "LATE after a stale answer" | Lead's call: keep `!=` and pin it with a test, or use `>` (election ids from one leader are increasing, src/cluster/membership_node.cc:836) with a test; hunt candidate | hot-copy exit bound | "" |
| N3 | no | nit | this branch | Through a re-election, the outcome's "inside leader_changes' 3 s" has only unit-test evidence (test_membership.cc:442-443). leader_changes is unregistered (red, B29; test_cluster_process.py:23-25), so no in-process run times a hot copy across an election. | tests/cluster/CMakeLists.txt process list; test_cluster_process.py:1277 | None for this quest; B29's owner reads it when leader_changes is registered | hot-copy exit bound | "" |

## Not run

- leader_changes in process: it is unregistered (B29), so I did not run it.
- Reordered keepalive replies from one leader (N2's reachability): no transport probe.
- TSan and other platforms: those are CI's (A4).
- The queued probe job 261224-023804-a276bc and the build-test rerun 261224-022654-a63dd7 had not
  finished when I wrote this. The probe's local run on identical src and tests is the result quoted
  above.
