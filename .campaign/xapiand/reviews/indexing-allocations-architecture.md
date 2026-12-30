# indexing-allocations review: architecture

Commit: Xapiand:11f82afd4651ed7169406d63fc7295f9adc57f33
Verdict: rule, no split: not a loop (the six rounds are S3 to S6 and S1's pin, and no fix has moved a break since design re-check 5); land the S6 head once the design's Proof of A3 runs as a pass/fail job there (median of three loads at most 59.0 / 91.1, peak RSS beside master's), CI's async_check is green and the seal kills mutant b9ed5cc08; S7 and its 55 / 83 trigger leave the quest; A3 stays at 5x and moves to its own quest only if that median misses 91.1
Date: 2026-12-25

A fresh agent on the strongest model writes this when a converge item opens again after a decision.
It reads the whole history: the quest file, every review round, the journal, the rulings and their
design checks. The lead's next `campaign converge` cites this file's commit.

Read: the quest file and its Decisions; PLAN.md D223 and D227; both review files and their git history (design
5adfca766 to d0b1d608d, correctness 56315ac7f); the journal and its history on the branch; `git log master..HEAD`
(74 commits, 20 of them touching code or tests); docs/design/indexing-allocations.md (Steps, Build order, The remainder, Proof
of A3) and docs/perf/indexing-allocations.md at the head; `campaign status` and `brief`; the records of the quest's 99
jobs and the logs of 561b50, 0d4eba, 8d1ff0, 5b47bc and d29f39; the branch's CI runs and the failed logs of 51597494879,
51649372766, 51662089733, 51677541109, 51703889671, 51767260554 and 51839557561; the msgpack-map-pool and
prospect-merge-positions journals and prospect's 0113374..00012a9 diff. No probe jobs, no builds (the lead's scope):
every claim cites a job record, a CI run or a `file:line`.

## 1. The blocking rows

Review rounds, blocking rows only, counted by cause:

| Round | Introduced by the previous fix | Same class, new site | New | Proof gap | Already on main |
|---|---|---|---|---|---|
| design 1, Xapiand:77707c6b8 (text) | 0 | 0 | 4: B1 the region's scope, B2 a msgpack block owning itself, B3 strata's owned copies, B4 `Fields` across a `co_await` | 0 | 0 |
| re-check 1, a0cd82315 | 1: B5, revision 1's `held_bytes` charge misses block tails and stragglers | 0 | 0 | 0 | 0 |
| re-check 2, 549c15e9a | 1: B6, revision 2's "outside the region only" leaves the inline path uncharged | 0 | 0 | 0 | 0 |
| re-check 3, 03517404c | 1: B7, revision 2's split leaves the term and the wrapper uncharged | 0 | 0 | 1: B6's test (the cell re-check 2 proposed reads the account it checks) | 0 |
| re-check 4, 08557247e (after the V5 ruling) | 1: B8, revision 3's seal rests on a five-site list; the sweep finds sixteen | 0 | 0 | 0 | 0 |
| re-check 5, 7d4eb2b6c | APPROVE | | | | |
| design check of the 12-24 ruling, 6d781160e | 0 | 1: B2, `objs` before `region` in `apply_pending` (N12's order at S3's new site) | 0 | 1: B1, S3's stage proofs unbuilt | 0 |
| S1 re-check under D227, 2015f52d2 | 0 | 0 | 1: B1, the new candidate's shrinking rehash strands bucket arrays | 0 | 0 |
| correctness 1, fae438529 | 0 | 0 | 0 | 2: B1, A3 at 3.08x / 3.64x with S1's pin and S6 not built; B2, no stored-blob seal run | 0 |
| this review, 11f82afd4 (records only) | 0 | 1: the seal cannot see an in-place write (job 5b47bc, section 2) | 1: CI red on `async_check` since Xapiand:0987d03f7 | 1: A3's count cannot fail (section 2) | 0 |

By cause: the four rows a previous fix introduced are all in the design text's pending account (re-checks 1 to 4).
The V5 ruling (one charging rule and the class table) ended that loop at re-check 5, and the identity test holds it
(mutants 5cbe16, 457731 and c84b78 fail it). Since then no row came from a fix: first findings, one same-class site and
proof gaps.

The converge item counts evidence rounds. The six since the 2026-12-24 12:05 decision, by what made each a round:

| Round | Ready commit | Step (design Build order) | Production code it changed | Count after, C-logs / C-wiki | Jobs |
|---|---|---|---|---|---|
| 1 | ed9f131d1 | S3 finished: the charge's identity, the peak, the count cell, `error_bytes`, the move; the check's B2 | handler.{h,cc} (de12a2285): B2's two-line reorder, `Admitted::fail` | 176.96 / 306.29 (460cb3, the S1 reviewer's, same code) | 130323..130409 passed; mutants 8b42aa, 5cbe16, 457731, c84b78 fail |
| 2 | e50349d85 | S5: `DocField::name` and `DocValue::bytes` as pmr strings (S3's ruling) | strata/document.{h,cc}, values.h (1c0fcfde9) | 174.25 / 336.63 (8d1ff0) | 040128..040157 passed but the count 99625d (no `--ref CH`, rerun as 8d1ff0); mutant 8e12ca fails |
| 3 | 24a056c1c | S5: strata b0d2321f and prospect 0113374, the apply from the log form (D4's Xapiand half) | shard_group, strata/shard, strata/document (4c8410f50, f2f255263); consensus back to bc89f1a (661c87eb5, msg-1474) | 95.83 / 124.95 (0d4eba) | 123659..123724 passed; mutants 6d3260, 52dbb6 fail |
| 4 | 59d2f6a69 | S5: D3.3, L1.5's seal, N20, N21 (moved from S3 by ruling) | shard.cc, engine/shard.h, strata/document.cc, handler (908c7f7bc); the seal test's ids (30a02beca, 096faf984) | not counted (518999 cancelled) | 6c81eb, 456278 passed; mutant 18204b fails; mutant 5b47bc does not |
| 5 | 4d7bd81ee | S1's Xapiand half (msgpack c3a7b36) and correctness B2's test | CMakeLists.txt and the region test only | 47.72 / 94.44 (561b50) | 135216..135511 passed; mutant 24eace fails |
| 6 | 1a081b14c | S6: prospect 00012a9 | CMakeLists.txt only | pending (b99835 queued) | e9435e, d29f39 passed; 565371, 2dbf0e, b99835 pending |

No round re-fixed an earlier round's code except round 1's reorder, a same-class site with its fails-without, and no
later row came from it. The lead's reading holds: a planned sequence closing one gap. Corrections from the record:

1. At round 5 C-wiki is 3.4 over its bar, less than the merges row moves between two loads at the same strata and
   prospect pins: 15.26 per article at 0d4eba, 21.80 at 561b50 (the reader-per-term site alone 6.23 against 11.10).
   At the older pins the same row read 58.95, 79.77 and 91.07 (460cb3, 98ea5b, 8d1ff0). One load cannot say A3 is
   short or met.
2. The recount b99835 is queued, not running, behind 565371 and 2dbf0e. d29f39 passed (109 checks, both corpora).
3. A fails-without at the head failed and nobody read it: 5b47bc (section 2). The journal's S5b row still lists it
   as pending.
4. No completed CI run on the branch has been green since Xapiand:03517404c (design text, 12-23). Tests did not
   compile on Linux from b7cbe018b to 344e887a1 (the counted test and test_engine_document). Then
   `async_check --strict` failed in five runs, 0987d03f7 to 4d7bd81ee: handler.cc:3067, :3119, :3130 and :3145
   unclassified, harness/async_allowlist.tsv:5 allowing 25 `lock_shard` hits where 24 remain. The run at 1a081b14c
   has the same handler.cc.
5. The quest's 12-25 Decision runs S7 above 55 / 83; the journal's Next 2 says no S7 while C-wiki is above 91.1.
   They disagree.

## 2. The invariant the current shape cannot hold

None in the code since re-check 5. Two invariants the proof cannot hold today:

1. **A3 holds at the head.** Its only measure is counts_all.sh. It runs one counted load per corpus
   (`.scratch/xapiand/indexing-allocations/counts_all.sh:14-15`, `--runs 4x1000`), prints the layer table (:18) and
   exits 0 at any count. Its jobs (561b50, b99835) carry no `--for A3`, but the journal row names them, so `land`
   takes their exit 0 as A3's evidence passing. The design's own proof (docs/design/indexing-allocations.md:549-562: three loads, the
   median, merges apart, peak RSS beside master's, the regions' peak) was ruled in at the first design review (quest
   Decisions, 12-23: "A3's proof adds peak-memory rows") and never built. So every round ends with a printed count
   read by hand, and only the next planned step moves it.
2. **The apply never writes a pended document (D3.3).** The seal is an allocation tripwire: `assert(!sealed_)` in
   `Region::do_allocate` (src/database/handler.cc:3103), set at the swap (:3649). A write that fits the string's
   capacity allocates nothing. Finalise's record is the raw record compressed (src/database/shard.cc:293-296;
   data.cc:142-146; `compress_zstd` runs once per document in 561b50's count), so mutant b9ed5cc08's write-back
   (`const_cast<Document&>(doc).set_data(*p.record)`, src/engine/strata/shard.cc:655, then `data_.assign` at
   src/engine/strata/document.cc:509-512) fits. Job 5b47bc ends "region_seal_one: ... apply growth 0 / OK: 8791
   checks passed", state failed ("the test passed without the fix"). The stored checks cannot see it either: the log
   form comes from `prepared.record`. The fix round met the same equivalence for `stage_blobs`' placed record and
   re-shaped that mutant to skip the region (journal, "Rulings I made"). Root cause by reading the mutant and the
   assert; the guard's fails-without below is its run. The rule holds in the code today, but its test kills only
   writes that grow, so a regression passes it whenever the record written back is no longer than the one in place.

## 3. The design that ends it

The converge questions. The class is this quest's: A3, D3.3 and the Region's locks. An existing mechanism holds each
invariant once completed: the design's Proof of A3, and `Region::seal`. Reverting costs: no change since re-check 5
introduced a defect, and reverting S1's or S6's pins gives back 38.05 / 28.07 and about 11 per article.

Deletion first:

1. **S7 leaves this quest,** with its 55 / 83 trigger (design :492, :501, :545-546; the quest's 12-25 Decision).
   Measured at 561b50 its rows are 4.2 / 4.6 per document, not 8.4 / 9.0: the asio post is 0.20 / 0.66 (design 4.6 /
   5.0), `take`'s frames and lambdas 3.98 / 3.98. The trigger hedged a projected margin against three uncertainties
   (design :537-543). At the head the base run and S0 are history, the bar is an absolute count, and the third,
   timing, is what the median handles. Its task half is a Kronuz/task change, a quest of its own in any case.
2. **No revert.**
3. **counts_all.sh stops being A3's evidence.**

What replaces them, both existing mechanisms completed:

1. **The A3 job** is the design's Proof of A3 as written: three counted loads per corpus at the head, the median of
   the totals, the request path and the merges as their own rows, peak RSS (`/usr/bin/time -l`; the S1 reviewer's
   `.scratch/xapiand/review-indexing-allocations-s1/rss_load.sh`) beside master's. It exits 1 when a median is above
   59.0 / 91.1 or RSS is above master's plus 2 × (P + R + `width` × B) per open indexer. Tagged `--for A3`. Its
   fails-without is the same job at Xapiand:59d2f6a69, S5b's head before S1's and S6's pins (S5a's head counted
   95.83 / 124.95, msgpack's tree alone 50.14 per C-logs document, which S1 removes); not at 4d7bd81ee, whose
   C-wiki median may fall either side of the bar.
2. **The seal sees writes.** A Debug-only seal on each pended document, set at the swap beside `region->seal()`
   (handler.cc:3649), asserted by every mutator of `engine::Document` and `StrataDocument`. Release is unchanged. The
   test is the existing seal runs in Debug; fails-without at b9ed5cc08, which must abort, and the fix round's
   original B2 write (the placed record set on the document) as a second mutant. The other option, the lead's to
   rule: D3.3 claims only "no growth after the swap", the finalise mutant leaves the design's list, and a seal run
   whose records do not compress makes the write-back grow so today's assert fires. The guard is the smaller rule:
   one check that matches D3.3's text at every site of its table, whatever the data.
3. **CI green.** harness/async_allowlist.tsv classifies the Region's four lock sections (a lease's refill, the shared
   span, the release: O(1) pointer work, no I/O) and lowers :5's count to 24. The file is outside the set, so it is
   the lead's (journal, Blocked on), as routine as a5c7fb7f9, c492145e7 and 2760c2fb1.

## 4. What lands now and what splits

Lands: the S6 head (Xapiand:7e7eb1639's code: S2, S3, S5, S1's and S6's pins), when:

1. S6's jobs end green: 565371 and 2dbf0e (d29f39 passed).
2. The A3 job passes there and fails at 59d2f6a69. From 561b50's rows, S6 should leave about 47.6 / 83.3 per
   document (81.7 on C-wiki at 0d4eba's merge timing) against 59.0 / 91.1. That is a projection; the job decides.
3. The seal's guard passes, with its fails-without at b9ed5cc08 (or the lead's restatement and its growing mutant).
4. CI is green at the head.
5. Correctness is accepted: B1 confirmed by the A3 job, B2 by the head's region runs (565371, 2dbf0e) with 24eace's
   fails-without, which stands while the test and the code its mutant changes are unchanged (S6 changed only
   CMakeLists.txt).
6. A design-lens APPROVE of the ruling that records this, scoped to items 2 and 3: the tool's gate after `--ruling`,
   and what resets the counter.

Splits:

- S7 goes. Its Xapiand half and the remainder below are efficiency work, not A3: hunt rows, or quests if the owner
  wants them. The task half only if a count shows the post above about 1 per document.
- If the A3 job's C-wiki median is above 91.1 at the S6 head: `--split` A3 whole into a new quest with the bar
  unchanged (5x on both corpora; C-logs is met at 6.19x) and milestone first-release per D223, and the lead brings
  the numbers to the owner (the quest's 12-25 Decision). This quest then lands its code on its tests. The new quest
  starts from the largest C-wiki rows below. A3's bar is not lowered.

What remains is not one mechanism's. It is the design's own remainder (design :523-547: 53.5 / 81.5 after S6), outside
its four scopes, and the head is within 1.5 per document of it. By layer at 561b50:

| Layer | C-logs | C-wiki | Largest sites (C-logs / C-wiki where both) | Owner, if pursued |
|---|---|---|---|---|
| merges (background) | 3.62 | 21.80 | `positions_reader::tail_value` 0.14 / 11.10 (S6 removes it), `competitive` 0.6 / 3.5, `merge_plan`'s hash 1.8 / 1.8, `tuple_buffer::push_to` 0.4 / 1.5 | prospect, strata: per-merge buffers |
| msgpack tree | 12.09 | 17.09 | zones of values born with storage 6 / 8 (the request's decode, a deep copy), `str()` copies 1 / 3.9, one pool chunk per indexed map 2 / 2 | Xapiand and msgpack: a request-scoped zone, views for `str()` |
| schema walk | 7.53 | 14.81 | `take`'s frames and lambdas 4 / 4, `take`'s id copies 0 / 5, `Schema::index`'s frames 2 / 2, a hash node 1 / 1 | Xapiand: frames kept across batches (S7's half), id views |
| http, json, reactor | 8.31 | 11.15 | rapidjson's strings and values 4 / 6.3, `Request::append` 3, rapidjson's pool chunk 1, the asio post 0.2 / 0.7 | Xapiand: one rapidjson pool per request |
| other | 6.29 | 9.67 | deque blocks 2, chore `std::function`s 2, the reader's bytes and command 1 / 2, `compress_zstd`'s context 1 | Xapiand, compressors |
| journal, consensus, endpoint | 2.26 | 7.40 | `write_document`'s copies and frame 2 / 3, `do_replace_term` 0 / 3, `restore_slice` 0 / 1 | Xapiand: views at the hand-off |
| record, strata index, StrataDocument, apply, terms | 7.60 | 12.52 | `finalise_write` 3, `finish_prepared`'s copy 1, `Shard::prepare`'s strings 0 / 2, the write buffer's chunks 0.2 / 1.4, `serialize_into` and `group` 2 | Xapiand |
| **All** | **47.72** | **94.44** | | |

By mechanism: about 20 / 28 per document are the request's decode (rapidjson and its MsgPack tree), 9 / 9 per-document
frames and closures, 8 / 25 copies at hand-offs, the merges (about 3.5 / 10.7 after S6), and 6 / 10 amortized buffers.
Each would be a new mechanism in its own layer, and A3 needs none of them if the median holds.

## 5. Process causes

| Cause | Record | The change that stops it |
|---|---|---|
| The quest's one criterion has no job that can fail | counts_all.sh:14-18; 561b50 and b99835 untagged; the ruled Proof of A3 unbuilt for two days | A criterion that is a number gets its pass/fail job at the first step that measures it, with a fails-without at the parent |
| The 12-24 ruling never got its design-lens APPROVE | ruling at 12:05; its check (c2479a501) ended CHANGES on B1 and B2, fixed at de12a2285 with passing jobs, never re-checked; the lens was then accepted by confirming the S1 re-check's B1 (a73d39d18, job 8604d6), which satisfies `land` and resets nothing | Re-check a ruling to APPROVE once its check's fixes pass, before the next step. For campaign-v3, through the lead: accept-by-confirm satisfies the gate while the counter keeps counting planned steps |
| Red CI carried across rounds | no green completed run since 03517404c; `async_check` red in five runs on a file outside the set, raised to the lead 25 hours after the first red run (journal, 1a081b14c); the correctness review ran with CI red; indexing-throughput's architecture review found the same gate red five runs | A quest that adds a lock carries its allowlist row in the same commit (the file in its set), and no step or review starts at a red head |
| A failed fails-without unread, a mutant re-shaped | 5b47bc failed at 13:31 and is still "pending" in the journal; the fix round re-shaped the B2 mutant by a contributor ruling for the same equivalence | The journal's Evidence comes from `campaign brief` every round; an equivalent mutant goes to the lead as a finding |
| Five design text rounds (before the 12-24 decision) | re-checks 1 to 4 each found the previous revision's break; re-check 2's proposed test could not fail | The skill's rule (one text fix round, then probes as jobs) already covers it; V5 ended it |

Notes, non-blocking:

- The design review's round 1 reads `Verdict: APPROVE` since 466feb469 (re-check 5's commit); it was CHANGES.
- docs/perf/indexing-allocations.md has no row for 561b50 or S6's count; the journal's Next 1 names it.
- A3 is counted on macOS x86_64 only (count_interpose). libstdc++'s 15-byte SSO against libc++'s 22 would raise
  Linux's string rows. A Linux count is not in A3 as written: the owner's call.
