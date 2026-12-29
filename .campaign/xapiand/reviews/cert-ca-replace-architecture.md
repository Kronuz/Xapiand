# cert-ca-replace review: architecture

Commit: Xapiand:947cf8e0e (the quest head; its code is Xapiand:10f7e8548)
Verdict: delete the void-and-rerun rule (`one_retry`, both void branches, `retry-rule`): each stall case runs only the generations its parameters name, its measured streams are sent once and a record-read 503 fails them (attributed to request-deadline's A9, narrowed to land in parallel), and slow-stream's client retry goes through master's `resent`, so D18's case total holds as written
Date: 2026-12-27

A fresh agent on the strongest model writes this when a converge item opens again after a decision.
It reads the whole history: the quest file, every review round, the journal, the rulings and their
design checks. The lead's next `campaign converge` cites this file's commit.

Read: the quest file with D236 (PLAN.md), every round of `cert-ca-replace-design.md` through "Re-check
(round 11, D236, Xapiand:10f7e8548)", the 2026-12-25 architecture review this file replaces, the
journal and its history file at Xapiand:947cf8e0e, `git log master..947cf8e0e` (66 commits), and
`test_ca_replace.py` at 10f7e8548 (the head changes only the journal). Also master's `resent` and its
rule (tests/cluster/test_cluster_process.py:3079, docs/dev/flakes.md:262-276), the
cluster-test-resend and request-deadline quests, run 52089115010's saved log, and every kept output
of this quest's jobs since 2026-12-25 10:00. No job ran. Every site below is a return or a total in
the harness's own code, and D18's run is CI 52089115010. The one open number, the A9 rate per
measured stream, would take about a hundred runs to sharpen, so it comes from the job store. This is
a subagent of the lead, not a session of its own.

## 1. The blocking rows

The last rounds' blocking rows, one line per round, counted by cause:

| Round | Introduced by the previous fix | Same class, new site | New | Proof gap | Already on main |
|---|---|---|---|---|---|
| 1, design (Xapiand:d0d04c164, CHANGES) | 0 | 0 | 4 (D1 to D4) | 2 (D5, D6) | 0 |
| 2, re-check (Xapiand:8203997c6, CHANGES) | 2 (D7, D8) | 0 | 0 | 0 | 0 |
| 3, converge round (Xapiand:bc2f7d31d, APPROVE) | 0 | 0 | 0 | 0 | 0 |
| 4, F2 the cut cell (Xapiand:c058c0b9a, CHANGES) | 0 | 1 (D9) | 0 | 0 | 0 |
| 5, F4 the narrowing write (Xapiand:6620153dc, CHANGES) | 3 (D10, D11, D13) | 1 (D12) | 0 | 0 | 0 |
| 6, the settle clause (Xapiand:514dbff43, probe, no review) | 0 | 0 | 0 | 0 | 1 (F4 cause 2) |
| 7, attribution (Xapiand:211152cb9, probes, no review) | 0 | 0 | 1 (unit `cut`'s stale expiry) | 0 | 1 (F4 cause 2) |
| 8, the merged-head decider (Xapiand:c3587e0c9, code d5dc0c700, CHANGES) | 0 | 0 | 1 (D14: break-before-make's queued calls, D7's priced trade, measured once F4's causes were gone) | 1 (D15, closed as D14's) | 0 |
| 9, the resend rule (Xapiand:0cb089d42, CHANGES) | 1 (D16: round 9's resend, d40379329) | 0 | 0 | 1 (D17: the `drain_by` boundary the 12-25 architecture review argued, refuted by probe 7a1a70) | 0 |
| 10, round 11 under D236 (Xapiand:10f7e8548, CHANGES) | 1 (D18: round 10's void, 016921c78, which round 11 extended to slow-stream's retry) | 0 | 0 | 0 | 0 |

There are four blocking rows since the 12-25 architecture review. D14 and D17 were the product's:
make-before-break closed D14 (consensus 9093b49, Xapiand:8fe3d75e1), and the owner's D236 closed
D17. D16 and D18 are the harness's. Each was introduced by the previous round's fix to one rule, the
retry on the record read's 503, and they are one class (section 2). The product code has had no
blocking row since D17. The settle clause, the cut cell, the bundle and `read_ca_file` passed round
11, and each of their mutants failed on its own rows.

The 12-25 review's conclusions that still hold:

- F4 cause 1 is closed by the settle clause (Xapiand:514dbff43). Round 11 left it unchanged, its four
  driver mutants fail, and `unverified` was 0 across every recorded settle at the quest's code.
- F4 cause 2 was master's, closed by log-full-turn.
- N16 stands as D236 narrows it: `rotate_aborted` above 0 fails rotate-stall, and slow-stream asserts
  the one abort D236 accepts.
- Its "make-before-break: not opened" is superseded: D14 opened it, and it landed.

## 2. The invariant the current shape cannot hold

An oracle can count only the runs of a unit that contains it, and the void-and-rerun rule moves the
unit's edge. Whichever unit the rule retries, the oracles one unit up count runs they were not written
for.

1. **Round 9 retried the stream** (d40379329). The generation's oracles took the resent answer: its
   window, load set and bound (test_ca_replace.py:1401, :1403, :1409 at 0cb089d42), and "lands across
   the rotation" (:1372). So a stream that crossed no rotation passed: D16.
2. **Round 10 retried the generation** (016921c78), and round 11 put slow-stream's client retry
   inside it (journal Rulings :97). D16 closes inside the unit. But the case's oracles now count every
   generation the rule ran, and a voided generation skips its own checks. These are the class's sites
   at 10f7e8548: every case-wide total, bound or count that a voided or rerun generation reaches.

| # | Site (test_ca_replace.py unless named) | What a voided or rerun generation does to it | Today |
|---|---|---|---|
| 1 | :1549-1555, `rotate_aborted` at every node against `want` (:1551), fixed by the case's parameters | slow-stream: a generation voided at :1464 has already counted its abort (:1453-1457), so the receiver reads 2 against 1 | breaks: D18, CI 52089115010 (`node1: 2`) |
| 2 | :1443 and :1470 return before :1471-1506 | the voided generation's replacement ran in full, with a stream across its rotation (F4's shape), but only `settles` is checked (:1438-1439, :1465-1466). Not checked: `rotated` (:1476-1481), one CA after settle (:1490-1495), `unverified` 0 across settle (:1496-1500), the window bound (:1501-1506). A settle cut shows only in the next generation's "before" check (:1388-1392), through the cumulative counter (consensus 9093b49 links.h:50, :162), credited to the wrong generation. A node left with two CAs is superseded by the rerun's replacement and never seen | masks |
| 3 | :1508, `outside`: every load call outside this generation's own span, since setup | the voided generation's window and stream count as the rerun's "outside", as rotate-stall's other generation and slow-stream's 40 s retry do | perturbs a reported number (the perf note's outside p50 and p99); no gate |
| 4 | :1544-1548, `load.failures` over the case, voided generations included (Rulings :99) | each generation's expectation is 0, so the sum is right | holds |
| 5 | tests/cluster/CMakeLists.txt:156, `TIMEOUT 400` | each void adds a replacement. slow-stream ran 205.6 s on CI with one (52089115010); rotate-stall's two counted generations ran 119.5 s. rotate-stall's worst case, one void per end (:1541, :1543), is unmeasured | holds by margin |
| 6 | :1293-1296 (`stall_setup`), `led` and `sender`, fixed once | every generation, the rerun included, rotates `led` as the receiver, and site 1's `want` names it. A rerun adds a replacement (45 to 90 s on CI), time in which /stall/'s leader can move (N34, d6b746) | exposure |
| 7 | :1328-1348, stall-control's `one_retry(stream)` | the retried unit is the stream, and each oracle is inside it or zero-sum (site 4) | holds, but a control that resends hides the rate of the failure it is there to show |
| 8 | :1561-1610, `retry-rule` | tests `one_retry` on a fake server, unit by unit. It has no row for an oracle outside the unit, so sites 1 to 3 had no test | gap |

   The rule's only firing on record is D18 itself. slow-stream's client retry (:1459-1461) is paced
   over 40 s and starts about 80 s after its re-cache (:1410), with a settle in between. It met a
   record-read 503 at its post-body read: node2 at 11:42:18.8, `Response-Time: 39.97`, after node1's
   standing blip at 11:41:48.
3. **The next move would not end it.** D18's proposed fix (expected aborts per generation, plus a
   retry-rule row) closes site 1 alone. Sites 2, 3, 5 and 6 stay, and the next harness review walks
   the same mechanism. Only the case contains every oracle, and rerunning a whole case to absorb a
   product defect is what master's resend rule declines (section 3).

D18 is not an isolated oracle defect: it is D16's class one unit up, introduced by D16's fix. The
rule is the cause. Without it a case runs a fixed set of generations (rotate-stall 2, slow-stream 1).
Sites 1, 2, 4 and 5 are then right as written, site 8 has nothing to test, and sites 3 and 6 become
small nits of their own. rotate-stall's two counted generations still mix in `outside`, and N34 is
the shard leader moving under suite load.

## 3. The design that ends it

Delete the rule. Master already has the rule this harness reinvented. `resent`
(tests/cluster/test_cluster_process.py:3079) resends a client's request once, after a 503's
Retry-After. docs/dev/flakes.md:262-276 keeps a single send where a resend would mask a product
defect that has its own quest (N1): "the case fails until N1's own quest fixes it". cluster-test-resend
landed `resent` as "the rule the lead ruled for cert-ca-replace's stall tests", and planned to move
this harness onto it. Mapped onto that rule:

1. **Delete** these:
   - `record_retry` and `one_retry` (:1174-1198);
   - rotate-stall's `last` argument and both void branches (:1437-1443, :1464-1470);
   - `report["voided"]` (:1374);
   - the `one_retry` calls (:1348, :1541, :1543), which become direct calls;
   - the retry list in `retry_summary` (:1207-1217), which keeps writing the report;
   - `retry-rule` (:1561-1610), with its entries at :1636 and in tests/cluster/CMakeLists.txt:154;
   - the mutants no-unit-retry and no-unit-retry-r11;
   - the rule's text: the docstring (:36-39), docs/mechanisms/ca-replace.md:103-112 and :116-117,
     and docs/perf/ca-replace-rotation-stall.md:6-7.
2. **Measured streams are sent once.** These are rotate-stall's streams, stall-control's, and
   slow-stream's first. A record-read 503 there fails the run, printing its text, Retry-After and
   cache drops. It is then attributed (to request-deadline's A9, or to the rotation) and waived, as
   1d95d1 was. A resend would change what the check proves (D16), and it would mask A9, which has its
   own quest and test.
3. **slow-stream's client retry goes through `tcp.resent`.** It is the client's request in D236
   ("its client retries"), and the case does not measure it. It starts after the old link was aborted
   at `drain_by` and after settle (on CI: settle at 11:41:34.8, the retry at 11:41:38.8), so it
   crosses no rotation. A second 503 fails, as `resent` already does.
4. **Keep `recache`** (:1304-1314). It is a write before each measured stream and reaches no oracle.
   It goes with A9's fix, as in test_replica_checkpoint.py.

The cost, measured:

- **The rule has rescued no run on record.** The job store's kept outputs since 2026-12-25 10:00 hold
  no resend. The record-read 503 shows in two jobs:
  - 606c5e, at consensus 2aa14c6: the rotation's own, since the root leader's ask queued on the
    draining link (D14);
  - 1d95d1: A9 in stall-control, before the rule existed.

  The rule's one firing, on CI, failed the case anyway (D18).
- **Measured streams fail on A9 at its rate until A9 lands.** That rate is 1 in the 30 measured 12 s
  streams whose result is on record since consensus 9093b49: 1d95d1's. Another 20 passed, with any
  retry unrecorded. A suite run has four such streams (stall-control's two and rotate-stall's two),
  so roughly one run in ten fails on A9; with one hit, the interval is wide. Each such job is waived
  naming A9, and master's CI shows the same rate after landing until A9 lands. slow-stream's first
  stream is not exposed: the abort at `drain_by` (about 31 s) comes before its body ends (40 s), and
  every first answer on record is the 504.
- **A root non-answer that a rotation causes now fails on its first occurrence.** Before, it passed
  if its rerun passed: per D16 (c) the 503 answers any root non-answer, and 606c5e's came from the
  rotation. Failing at once is what A1 asks.
- **Code:** one helper, two branches, one process case and two mutants leave, and one call to
  master's helper comes in.

The alternatives and their costs:

- D18's fix, the expected aborts per generation: site 1 closes, the rest stay (section 2, item 3).
- Keeping the rule for rotate-stall only: slow-stream runs one generation and D18 closes. Sites 2, 3,
  5 and 6 stay, and so does the masking, in the case where the rule has never fired.
- Rerunning the whole case once on a record-read 503: this is the only retried unit that contains
  every oracle. It still absorbs a defect that has its own quest, against master's rule. It also
  doubles a case on a hit, against the 400 s TIMEOUT: rotate-stall took 119.5 s on CI, and slow-stream
  takes about 120 s with one generation.

No new mechanism is needed. Existing ones hold the invariant:

- the job waive, with its attribution;
- master's `resent`, for a client's request;
- A9's own quest, for the cause.

The tests that prove it, at the new head:

1. `slow-stream` runs one generation. Its checks:
   - the stream answers 504 `aborted` at `drain_by`;
   - the blob is 404;
   - `rotate_aborted` ends at 1 at the receiver and 0 elsewhere (:1549-1555, exact with one
     generation);
   - the retry, through `resent`, lands and reads back by value.

   Mutant drain-by-long (Xapiand:1edbc4fb9, `drain_by` 120 s) must fail it with a settle cut instead
   (`0 -> 0` at the receiver, `unverified` 1 at node2), as a222cf did.
2. `rotate-stall` runs twice. Its checks:
   - each measured stream is sent once and lands across its rotation;
   - `rotate_aborted` is 0 everywhere, and `unverified` is 0 across each settle;
   - every node holds one CA after settle;
   - no load call is refused.

   Two mutants must fail it: stall-drain-5s (the 12 s stream aborted, as 890dcb did) and
   settle-on-reports (`unverified` above 0 across settle, as 15d350 did at round 9).
3. `stall-control`: both streams are sent once, both land, and no load call is refused. It is a
   control, so it has no mutant; its failures are the attribution data for rotate-stall's.
4. Master's `check_resent` (cluster_process_single, test_cluster_process.py:675) proves `resent`'s
   rule. No new test is needed.
5. D18's failure without the fix is CI 52089115010, at Xapiand:0af38bfe8 (code 10f7e8548). It needs
   A9 on the retry, so it cannot be a deterministic fails-without job. The fix is a deletion: at the
   new head, `grep -n "one_retry\|record_retry\|voided" tests/cluster/test_ca_replace.py` finds
   nothing, so `generations[0] += 1` runs once per rotating end.

## 4. What lands now and what splits

The product code at Xapiand:10f7e8548 lands unchanged: the bundle, the driver and its settle clause,
the cut cell, and `read_ca_file`. D16 and D17 are closed there, D18 is the test's, and round 11 left
only nits on the product (N32, N33).

In order, on the quest's branch:

1. **One commit:** section 3's deletion, the `resent` retry, and the three docs paragraphs. The new
   text: each measured stream is sent once, a record-read 503 fails the case and is attributed until
   A9 lands, and slow-stream's retry is the client's, through `resent`. If cheap, N34 goes in the same
   commit: find /stall/'s leader at each generation and stream, not once (:1293-1296). Site 3's nit
   goes with it: `outside` excludes every generation's span.
2. **Merge master.** Seven files changed since the branch's last merge.
3. **The evidence round at the new head.** The test file changes, so every criterion's process jobs
   and their mutants rerun as the tool names them. retry-rule and its mutant leave A1's row.
4. **CI terminal at the head before the re-check.** Round 11 did not examine run 52089115010's other
   two red jobs. ASan+UBSan hit its 2 h cap, and master's 52097737254 also ran past 2 h. E2E exited
   143 in its Build step. The lead attributes them.
5. **Review, then land.** The design lens re-checks the converge ruling's code, then the correctness
   review runs (it never has), then the quest lands.

What splits:

- **request-deadline's A9.** It waits on this quest: "files may overlap cert-ca-replace ... start
  once it lands". Its globs are `src/cluster/**` and `tests/cluster/**`. But A9's sites are
  shard_map.cc:143-146, search_views.cc:158-166 and schemas_lru.cc:398-400, and its test is
  test_replica_checkpoint.py. None of these is in this quest's file set or in master-rows-red's.
  Narrow A9 to them, as its own quest or as request-deadline's first task, so it lands in parallel
  and removes section 3's cost at its cause. Once both have landed, `recache` leaves
  test_ca_replace.py, as A9's criterion already takes it out of test_replica_checkpoint.py: a line in
  A9's quest.
- **CI's root-leader blip.** In run 52089115010, node1 went `up -> suspect -> down -> up` at
  11:41:48.28-.53, 13.5 s after settle and mid-retry. It is unattributed, and it becomes a hunt row
  if it recurs. Its control is the no-rotation stream at slow-stream's pace on Linux, run the same
  day: row 1 of the 12-25 review's process causes.
- **Nothing of A1 to A4 splits.** A2 to A4 are met at 10f7e8548, and a test-only change leaves them
  alone beyond rerunning their jobs at the new code.

## 5. Process causes

| Cause | Where it shows | The change that stops it |
|---|---|---|
| A ruling put a retry into a quest's oracle to absorb a product defect | The 12-25 review said: attribute A9, and re-cache. At round 9 the contributor wrote that a resend "changes what the gate accepts: the lead's call" (history :131), and the lead ruled one (d40379329). D16's reviewer offered "or fail the case" (design :736), and the rerun was chosen (016921c78). Round 11 extended it to slow-stream's retry (Rulings :97). D16 and D18 followed, one per extension. The 12-25 review's own change ("a ruling that changes what a gate accepts quotes the gate it changes") missed it, since the resend was ruled as a test helper | A quest's test retries only what master's rule allows (docs/dev/flakes.md:262-276): a client's request whose answer the case does not measure, through `resent`. A measured send never retries, and a defect with its own quest fails the case until that quest lands. A ruling that adds a retry or a rerun quotes that rule |
| The retry rule had no lifecycle table | Its states (counted, voided at the first answer, voided at the retry, rerun) were never laid against its oracles at three units: stream, generation and case. Round 11 closed D16 from inside the unit, and `retry-rule` tests only the unit, on a fake server. So CI found the case total first | A retry, void or rerun rule in a test gets the oracle × state table a product state machine gets. Its journal entry lists the oracles outside the retried unit as the class's sites, each with its test |
| The rule was built on one occurrence, with no rate | 1d95d1 is the only A9 503 on record in a measured 12 s stream. The rule's first firing came two days later and failed anyway | A ruling that absorbs a flake states its measured rate (kept outputs or a repeat job) and what it costs in review rounds |
| Ready for review at a red CI | Run 52089115010 (at 0af38bfe8, code 10f7e8548) failed slow-stream at 11:43:51Z. State `ready for review` was committed again at 12:19Z (947cf8e0e) without naming that failure, and round 11's one blocking row was that job | `ready for review` names CI's terminal result at its code. A red job is the contributor's next step, and the lead launches no re-check at a red head |
| The defect's own quest waits on the quest that works around it | request-deadline is held by this quest's file set (`campaign status`), though A9's sites lie outside that set | When a test works around a master defect, the lead narrows the defect's quest to the defect's sites that day, so the cause lands in parallel |
