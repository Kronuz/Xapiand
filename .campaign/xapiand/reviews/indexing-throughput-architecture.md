# indexing-throughput review: architecture

Commit: Xapiand:3d6626a7f7838ab9913947dbc6c72f823604a6d6
Verdict: split A6 into its own quest measured on main (the landing against its first parent); land A4 and A5 at Xapiand:d3ba2eb3a's code once fix round 1's jobs pass and C2 is attributed; no shape defect, the rounds are process-caused
Date: 2026-12-23

A fresh agent on the strongest model writes this when a converge item opens again after a decision.
It reads the whole history: the quest file, every review round, the journal, the rulings and their
design checks. The lead's next `campaign converge` cites this file's commit.

Read: the quest file and its Decisions, the journal, both reviews (design APPROVE and correctness CHANGES at
Xapiand:f86ba3cdb), `campaign status`, the 55 commits of `origin/master..HEAD`, the job records of all 12 evidence
rounds (grouped as the tool groups them, `status.rounds`), the 11 CI runs of the branch and the log of run
51409928867, and the code at shard.cc:1510-1530 and :1793-1802, pool.cc:361-404 and :1882-1891, strata's owner.hh.
No probe jobs: every claim below cites a job record, a CI run or a `file:line`.

## 1. The blocking rows

The review rounds (one per lens; no class has a second round):

| Round | Introduced by the previous fix | Same class, new site | New | Proof gap | Already on main |
|---|---|---|---|---|---|
| design 1 (Xapiand:f86ba3cdb, APPROVE) | 0 | 0 | 0 | 0 | 0 |
| correctness 1 (Xapiand:f86ba3cdb, CHANGES) | 0 | 0 | 0 | 2: C1 (the term compare had no test that moves a term), C2 (one TSan abort, not attributed) | 0 blocking (C7, the unfenced window at the proposal, is main's) |

The converge item counts evidence rounds, so these are the six since the 12:43 decision (split A3), by what made
each one a round. None was made by a defect found in this branch's code:

| Round | Head | Jobs | What made it a round | Cause |
|---|---|---|---|---|
| 7 | Xapiand:5f37f5c1a, 15:21 | 4 | A5's proof after the lead's A5 ruling: the two-shard crash arm 9ded3f, TSan 0e8a1c, the one-child mutant 9c37f4 (killed); the suite 0bfcc8 failed only `cluster_parity_delete_writers` | New proof. The one failure is already on main (hunt.md:724, :757) |
| 8 | Xapiand:9ff44cdd4, 15:24 | 2 | The turn tests and TSan again, three minutes later: two journal commits moved the head; the code is Xapiand:2760c2fb1's in both rounds | Counting: same code, new commit |
| 9 | Xapiand:f86ba3cdb, 18:00 | 9 | A6's final table, first submission (macOS six jobs, the Linux builds), queued while the correctness review was still open | A6 measured at a head still under review: 7 cancelled at 18:19 by the fix commit, 1 skipped, 1 running |
| 10 | Xapiand:360528c5d, 18:04 | 10 | A6's Linux VM jobs; a round of its own only because the journal commit that recorded round 9's ids came between the two submissions | Counting: same code, new commit; all 10 cancelled at 18:19 |
| 11 | Xapiand:6e874cb67, 18:18 | 15 | Fix round 1: C1's fix and mutant 29ed59, C5's one call, 4 plain jobs, and 10 mutants resubmitted because the tool read them as lapsed (C6) | Proof gap (C1), plus 10 reruns of mutants already killed |
| 12 | Xapiand:fda5726eb, 18:22 | 1 | A6's Linux build B, submitted at the merge-base: the commit is main's, not a quest head | Counting: a base commit is not a round |

By cause: 1 new proof, 1 fix round for a test gap, 1 measurement cancelled by that fix, 3 that are the counter's
(same code under a new commit, or a base). Rounds 1 to 6, before the first decision, were the planned steps: T2,
T3, T4 (measured, reverted), S7, S7 again at its docs head, F1.

The lead's reading holds, with three corrections from the record:

1. A6's final table was cancelled once (18:19), not four times. Speed measurements were cancelled by head moves
   three times over the quest (T2's A/B at 23:55 and 23:56 on 12-22, the second by the journal commit that
   recorded their ids; A6's at 18:19), and T3's A/B once more by a harness failure (e5dd56, then a manual cancel).
2. Every CI run that finished from T3 to F1 was red: `async_check --strict` failed in five runs
   (Xapiand:199828b14 to Xapiand:6c9e8a348, about 13 hours), four others were cancelled by pushes, and one of the
   ten ended runs is green (51441597649 at Xapiand:f86ba3cdb). Rounds 2 to 6 ran at red heads, and C2's abort was
   seen in a run that was already red.
3. A6's Linux half is not a formality: this quest has no Linux number, and the last one on record is S at 0.645 of
   X on C-logs in the VM (quest Decisions, 2026-12-22). It can fail the 2x bar and open new steps.

## 2. The invariant the current shape cannot hold

None is shown: one review round per lens, one fix (Xapiand:d3ba2eb3a), no fix that moved a break. Two invariants
are worth naming because the next round would otherwise find them again:

1. A slice prepared in term T is proposed only in term T. The shape holds it by check-then-act, not by
   construction: `lead.term != entry.ready_term_` (shard.cc:1800) is read once, then every batch is proposed
   through `propose_entry(shard_group, entry, level, proposer)` (shard_group.cc:1003), which carries no term. C1's
   fix proves the compare runs; it cannot close the window after it. That window is main's and wider there (C7),
   so it blocks nothing here, but a second "leadership fenced per turn" finding would reopen this item by class.
2. No owner duty runs on an index once its close begins. Unknown, which is C2. What the record supports, as a
   hypothesis only: the abort is in an ack=none arm and nowhere else; an ack=none answer leaves its apply in
   flight for "the turn's next holder" (shard.cc:1129, :1818, :1851; waited at pool.cc:390), and the pool's
   shutdown goes to `catalog.shutdown()` without the turn or `caught_up()` (pool.cc:1882-1891, unchanged by this
   branch); whether strata's shutdown holds cover that apply is not read. Master has that state after every ack=none PUT
   (origin/master shard.cc:903); S7 gives it to RESTORE by dropping the closing checkpoint (search_views.cc), and
   the crash test is the first test to close a pool right after it. The CI log names no site: `owner_break`'s
   assert prints its expression, not `what`, and eight sites reach it.

## 3. The design that ends it

Nothing in the code is deleted or reverted: T4 is already reverted, and the four kept steps each have their own
before and after. What ends the loop is taking the one criterion that needs a head that stands still off the
branch whose head must move.

1. Split A6. Its table compares two commits of main, the landing and its first parent, which no fix or journal
   commit can move, so its exclusive jobs and VM builds are queued once. Cost, stated plainly: the steps land
   with macOS numbers only (S7 merged against X 3.445x on C-logs and 4.256x on C-wiki, jobs 384506 and 7ed86f),
   against the owner's rule that a speed claim is measured on Linux too. So the new quest starts at the landing,
   is in `first-release`, and a step that loses on Linux is reverted on main by its own commit (T2
   Xapiand:b0ed1f27c, T3 Xapiand:9bf6c55c5, S7 Xapiand:aa02789cc, F1 Xapiand:d5c831e67); the landing merges the
   branch, it does not squash it. indexing-throughput's docs claim the macOS rows and name the new quest for the
   rest. "Gate rows are measured on main" is the lead's framing, not a rule in the skill; the reason that carries
   the split is the immovable pair of commits.
2. C2 by a forced interleaving, not by waiting for a 1-in-N abort. The soak 8359e4 runs first; a stack names the
   site. With no repro, one test settles the hypothesis in section 2: hold the group's apply of an ack=none write
   (a seam at the proposer's apply) until `DatabasePool::join` has begun its shutdown, under TSan with
   `handle_abort=1`, run at this head and at origin/master with a PUT. Aborting on master makes C2 `Introduced
   main`: a hunt row with that test as its fails-without, and the arm kept. Passing both leaves C2 open; then the
   choice is the owner's, not the lead's: hold the landing, or record a decision that moves C2 to a quest owning
   the crash test's ack=none arm (`accept --deferred C2=DECISION`).
3. The term fence where it can hold: `propose_entry` takes the expected term and the log refuses a proposal in
   another. The slice's compare, its second leadership read and `seam_term_moves` then delete. That is C7's hunt
   row, in strata's group API and shard_group.cc, not this quest.

Tests that prove it: mutant 29ed59 fails `moved` (C1); round 11's turn tests b4cac7, TSan 62a55f, crash test
427521 and suite 079d39 pass; C2's stack or the forced-interleaving test; the new quest's table.

## 4. What lands now and what splits

Lands now, as A4 and A5, at Xapiand:d3ba2eb3a's code (T2, T3, S7, F1, the turn and crash tests, the design,
mechanism and perf docs), when:

1. Round 11's jobs end as section 3 lists, and CI 51471675348 is green.
2. Correctness is accepted with C1 confirmed by 29ed59 and 079d39.
3. C2 is attributed (section 3, item 2) or deferred by the owner's recorded decision.

Until then the head moves only for a C2 fix, and the journal is committed once, after the jobs end. C3 and C5 are
in Xapiand:d3ba2eb3a; C4, C6 and D1 to D5 are not commits on this branch.

Splits:

1. A6 to a new quest (suggested id `indexing-table`), with A6's text and: before is main at the landing's first
   parent, after is the landing commit; macOS and document-gate's VM with memory-floor-linux's job.sh; five
   rounds, exclusive, A/A beside each A/B; a Linux loss reverts its step on main; at least 2x X on both corpora,
   or the remaining limit with its profile. Files: docs/perf/indexing-restructure.md and the harness under
   `.scratch/indexing-throughput/`; no `src/`. The queued and running A6 jobs at the old heads (00f6b4, 18e6f0)
   are cancelled or kept as step evidence, never A6's rows. `campaign converge indexing-throughput --split
   indexing-table --criteria A6`: a split, so no design review waits on a ruling.
2. Hunt rows, each already named by a review or the journal: C7 (the term fence at the proposal), D1 (finalise
   in two places), D2 (K at most 4 and runs of 32 name no mechanism), S5 pipelining, the strata write-buffer
   budget, and `owner_break` printing `what` (one line in strata).
3. Already split: A3 to indexing-allocations.

## 5. Process causes

| Cause | What it cost | The change that stops it |
|---|---|---|
| The evidence counter groups by commit, not by code: a journal-only commit (rounds 8, 10) or a job at a base commit (round 12) is a round | 3 of the 6 rounds that opened this item | Tool (campaign-v3): count rounds by the reuse key's code tree (without `.campaign/`) and only at commits on the quest's branch |
| A step quest ("T2 onward: one step at a time, each with identity and a before/after") spends the budget of 6 by plan | The first item (rounds 1 to 6 were the six steps) and its decision, which named no class because there was none; the parent's 2026-12-15 item was the same | Set the budget when a step quest is planned (`--extend` with its decision), or have the tool not count a round whose jobs all passed and newly met a criterion |
| The final table was queued at a head still under review | 17 A6 jobs cancelled 15 minutes later by the first fix commit, behind a queue of 49 | Section 3, item 1; until the split is recorded, no A6 job before the last lens is accepted |
| The contributor commits the journal between submissions ("queued at...", "waiting on jobs") | T2's A/B cancelled by the commit that recorded its ids (23:56); rounds 8 and 10 | One journal commit per round, after the last submit; the tool should not cancel on a move that leaves the code key unchanged |
| Script-made mutants lapse when any file of the quest's set changes, and the set holds docs and `.scratch/indexing-throughput/**` | 10 killed mutants requeued in round 11 (C6), against "never rerun a passed mutant" | Mutants as commits (the head with the fix reverted), which hold until that code or its test changes; keep harness scripts and docs out of what lapses them |
| Red CI carried across steps | Five red runs and four cancelled before the first green; C2's abort surfaced inside a red run with no stack | A red row is fixed in the next commit, before the next step is built; a step's evidence is not queued at a red head |
| An abort that cannot be attributed from its log | C2: one sighting in 4 CI runs, 28 local runs without it, a soak cancelled once by a head move | `handle_abort=1` is now in the test's TSan defaults; `owner_break` prints `what`; a forced interleaving instead of repetition |
| "May land early" was never used | 55 commits and four steps behind one review and one landing | Not a change I rule: the owner's "whole features, checked at the end" stands against it. If kept, section 3's split is what keeps the end short |

Notes: I ran as a subagent, so the session-title rule does not apply. The first converge decision's text ("split
A3") and this one are both splits; neither needs a ruling, and neither finds a class.
