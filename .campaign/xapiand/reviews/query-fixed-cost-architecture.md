# query-fixed-cost review: architecture

Commit: Xapiand:c0f3fcb6e9e7
Verdict: rule, with no code change: revert the reload loop and the corpus split; hold each load's stop 60 s through the landed stopdelay.py (engine-stage-split's load_clean) so its merges commit, gate on loadstate.sh unchanged, and time every arm on a clone checked again after its stop, C-wiki gating A2; every building job builds in its own command with no `--after`; the suite runs once with 60 minutes; A3's table splits to a quest on master
Date: 2026-12-26

A fresh agent on the strongest model writes this when a converge item opens again after a decision.
It reads the whole history: the quest file, every review round, the journal, the rulings and their
design checks. The lead's next `campaign converge` cites this file's commit.

Read: the quest file with its Decisions; the three rounds of `query-fixed-cost-design.md`; the journal and its
history at Xapiand:c0f3fcb6e; the branch's 43 commits; `docs/design/query-fixed-cost.md` and
`docs/perf/query-fixed-cost.md` on the branch; hunt rows 821 and 822; the job records and logs of every job the
rounds name; the harness in `~/.scratch/xapiand/query-fixed-cost/` (stamp4.sh, settle.py, submit-r4c.sh); and three
landed records the rounds do not cite: `docs/perf/retired-segments-linger.md`, `docs/perf/engine-stage-split.md`
with `docs/perf/engine-stage-split/esp_guard.sh`, and the quests merges-settle-at-stop, loads-settle-merges
(dropped) and closing-benchmark (A16).

Probes, with master's binary S-3f22590d2 (sha256 d5e3d99e) loading and the head's S-e0a942c58 beside it. Scripts
and logs are in `.scratch/xapiand/architect-query-fixed-cost/` (`.purpose` kept). They ran under `quiet light`
(hold `qfc-architect`), not as jobs: the two jobs submitted for them, 261226-075637-078f6b and
261226-080138-19fd0a, sat at places 36 and 38 of the light queue behind another campaign's strict jobs. Those two
are still queued and will repeat the first two scripts.

1. `heldstop-q.sh` (`direct.log`): four loads through `stopdelay.py` with the stop 30 s late. All four pass
   loadstate.sh, exit 0, with no uncommitted id: C-wiki 181.8 MB twice (head seg-10, 18, 19), C-logs 207.4 MB
   twice.
2. `settlefix-q.sh` (`direct.log`), in the same hold with the same binary and no hold on the stop: both loads
   dirty (C-wiki 209.1 MB with seg-18.sx, C-logs 211.6 MB with seg-37.sx). Each was then opened with one read:
   - The merge's file is written in the first second or two (502-572 ms of CPU in the first 5 s on C-wiki,
     259-312 ms on C-logs). The server then idles at 11-19 ms of CPU per 5 s.
   - The merge's commit lands 40 s after the open: four runs of four, both corpora, both binaries.
   - A graceful stop 11 s after the open, ten seconds after the file stopped growing, leaves the finished merge
     unpublished with its file: two runs of two.
3. `fixedpoint-q.sh` (`direct2.log`): two more held loads, both clean (six of six in all), each cloned and opened
   for 60 s with one read, by the head's binary and by master's. In all four opens no file in a strata directory
   changes, the server uses 149-187 ms of CPU over the 60 s (23-28 ms in the first 5 s, against 259-572 ms when
   a merge runs), and the clone passes loadstate.sh afterwards with the load's generation and head (C-wiki 19:
   seg-10, 18, 19; C-logs 36: seg-28, 37, 38).

## 1. The blocking rows

One line per round. "Already on main" here means outside the branch: master's harness and engine, the job tool,
the host.

| Round | Introduced by the previous fix | Same class, new site | New | Proof gap | Already on main |
|---|---|---|---|---|---|
| design 1 (Xapiand:89e1a60a6) | 0 | 0 | 2 (F1, F3) | 4 (F2, F4, F5, F6) | 0 |
| design 2 (Xapiand:9287980cd) | 1 (F7, r2's Reachability sentence) | 0 | 0 | 0 | 0 |
| evidence r3 (Xapiand:b52842584 to 82ab8870e) | 0 | 0 | 1 (the delete seam's test hook raced a delete's steps) | 0 | 2 (load, slot) |
| evidence r4 (Xapiand:ef286820f, 4b14c36dd) | 0 | 2 (load, slot) | 1 (async allowlist rows, CI) | 0 | 2 (suite bound, a CI runner) |
| evidence r4b (Xapiand:6180052fc) | 0 | 2 (load, slot) | 0 | 0 | 0 |
| ruling check (Xapiand:6180052fc) | 4 (C1-C4, the ruling's own text) | 0 | 0 | 0 | 0 |

By owner of the cause, over the evidence rounds:

| Cause | Rows | Jobs |
|---|---|---|
| The quest's code | 2, both fixed with a passing job | TSan 261225-000526-ae60fb and 261225-002124-c0776d (exit 134: the test seam in index_delete.h; fixed at Xapiand:82ab8870e, 261225-005146-ede92c passes); CI's async_check at Xapiand:7eb86c3de (classified at Xapiand:32ac762d0) |
| The quest's scripts | 2, fixed the same hour | r2's 261224-205018-4b5613, -205019-6724ac, -205021-3d2643 (an argument bug) and 261224-205404-11cdfa (the `took` mask) |
| The load's state | 5 measurement jobs lost, 13 loads | r3 261224-221107-36efdb and -221108-5fc4d6 (void); r4 261226-002017-294cbf (exit 3) and -002014-3ee809 (skipped); r4b 261226-070426-cd48af and -070428-396160 (exit 3, 10 of 10 loads). r1's and r2's own loads were in the same state, unnoticed (below) |
| The job slot | 7 exits 125, 1 skip, 14 results not counted | TSan 261224-221134-54a972, 261224-225437-538778, 261224-235810-868941, 261226-002027-dbffbc, 261226-043010-c15cc3, 261226-073322-f4799b; the probe build 261226-001920-5a7b35, with 261226-002014-3ee809 skipped behind it; r3's eight and r4's six identity results marked raced |
| The host | 3 timeouts, 1 CI runner | suites 261226-002033-00b862, -010238-44c144, -021555-87c86b at their 30-minute bound (the pass, 261226-032734-bc0cc4, took 23); CI run 51908207384 |
| The engine and Xapiand's stop | shares the load rows | hunt row 822: the stop leaves a finished merge unpublished with its file (probe 2). With that fixed a stop after the merge's second would end clean; a stop inside it would not (section 2) |

No review finding and no failed job since Xapiand:82ab8870e names the six changes. The rows that kept the loop
running are the load's state and the slot; the ruling check's four rows are the ruling's text.

Two readings of the records that the rounds missed:

1. The TSan exits are not a race with other-code jobs (C3's reading). Each TSan job was submitted `--after` the
   Release test job, which builds `build-qfc`, while its own command builds `build-tsan`, and each ended 125 with
   "the slot holds no stamp of it" without running: six of six over two days. The sixth, 261226-073322-f4799b,
   ended during this review, at 08:10:58: it was the next job in the slot after its dependency
   261226-073321-032970 (ended 08:01:39), nothing ran between them, and its log reports the slot stamped by 032970
   one line before the refusal. The three TSan runs that executed had no `--after`. TSan has never run on changes
   5 and 6.
2. A1's artifact was measured on the dirty load. `docs/perf/retired-segments-linger.md:29` names this quest's load
   (seg-10 left), and `docs/perf/engine-stage-split.md:18-22, 152-153, 242-258` (landed, on this branch since the
   merge Xapiand:b2ed679ab) reads r1 as that state: on a clean load S's engine stage is 47-56 us against X's
   57-70 at the p50, and S's CPU is 0.65-1.01x X's. The branch's design still says "S's engine stage is 1.63x X's
   ... 2.02x" (`docs/design/query-fixed-cost.md:14-15`) and "twice X's CPU" (`:235`); the quest file's Outcome and
   D231 carry the same numbers.

## 2. The invariant the current shape cannot hold

Every timed arm reads a load at the engine's fixed point (a head no pending merge would change, and no file
outside it), and the harness can produce that load on demand. Today the load's stop lands at an arbitrary point
of the last merge, so the state is a race the guard can only refuse.

- The harness never waits: `System.settle_merges` polls `segments()`, which is None for Xapiand, and returns at
  once (harness/systems.py:486-501 at Xapiand:ec4e6d9375da, the `CH` every job pins); then SIGTERM.
- The merge is a second of work; what the stop races is its commit. The commit rides the autocommit
  (`settle_merges`, src/database/shard.cc:2440), which landed 40 s after the merge in probe 2 and is scheduled on
  a debounce that the stop ends ("the debounce stopped ... the close checkpoints what applied",
  src/database/shard.cc:546-548). Probe 2's stop left the finished merge unpublished with its file: that is hunt
  row 822, and it is merges-settle-at-stop's A1 case reached through Xapiand's stop, not A3's running merge, as
  `docs/perf/query-fixed-cost.md:186-187` reads it.
- Fixing that defect narrows the race and does not end it. A merge still running at the stop is cancelled by
  design (A3: "the stop does not wait for merges"), the head keeps its sources, and every open runs it again;
  `stripped` costs what `dirty` costs (`docs/perf/retired-segments-linger.md:101`). The first ruling's "until
  strata's fix is pinned" would still leave loads the guard refuses.
- The cost of that state is 5 to 12 times the cut under measurement: on one binary, and/count reads 257 us dirty
  against 136 merged, phrase/count 230 against 150 (probe 261224-234245-604efb), where changes 1-5 cut 10-15 us.
- Each fix moved the break. stamp3.sh (Xapiand:bc1ddfe5e) refuses the dirty load, so r4 ended exit 3. stamp4.sh's
  loop (`stamp4.sh:41-56`) reloads up to five times without touching the stop, and the race's odds follow the
  host: all 11 loads under `exclusive` were dirty (8.5-9.0 s each), 2 of 4 C-wiki loads under `light`. A quieter
  host loses more often, so the level the measurement needs is the one that never gets a clean load. The first
  ruling moved the gate to C-logs, which has the same race (261226-074039-cd29f3: seg-37.sx), and would have
  published C-wiki rows carrying the rerun merge.
- The restatement's reopen-settle reaches a committed head (H2, 261226-073322-dc22d8, and probe 2: C-wiki seg-1,
  10, 21; C-logs seg-28, 41; no file), but only after the first stop has thrown a merge away. Ids 18 and 20 (37
  and 40 on C-logs) stay uncommitted for good, so loadstate.sh answers exit 1 forever and its reading has to
  change. Of its two wait conditions only "no file outside the committed generation" is a signal: "no merge runs"
  is true 39 s before the commit.

Two smaller invariants, each one line: a job's inputs are built by the job (the slot rows), and a bound is twice
the last pass (the suite rows).

## 3. The design that ends it

Deletion first. Nothing in `src/` or `tests/` changes.

1. Delete stamp4.sh's reload loop, `--dirty-ok`, submit-r4c.sh's C-logs gate with its stated C-wiki rows, and
   settle.py as an evidence step. Cost: none; no job passed on any of them.
2. Use the mechanism master already has. engine-stage-split's `load_clean`
   (`docs/perf/engine-stage-split/esp_guard.sh:14-29`) loads through retired-segments-linger's `stopdelay.py`,
   which passes the harness's SIGTERM on late, so the load's merges commit before the first stop. loadstate.sh,
   unchanged, exit 0, is the only gate: no uncommitted id exists, so nothing about its reading is restated. At
   most three loads; none clean fails the job with no run. Record: 0 of 10 dirty at a 10 s hold, twice, against
   10 and 5 of 10 at none (`docs/perf/retired-segments-linger.md:69-71`); engine-stage-split's load was clean at
   the first try and passed the guard again after both strict jobs; and at master's pins, on a quiet host, six of
   six held loads are clean beside two of two dirty without the hold (probes 1 to 3).
3. The hold is 60 s (`ESP_STOPDELAY=60`), a bound and not a tuned value: the commit lands 40 s after a merge
   starts (probe 2), a merge can start at the SIGTERM itself, and the harness kills the wrapper 120 s after its
   SIGTERM (harness/systems.py:398-409 at Xapiand:ec4e6d9375da), which would orphan the server. `load_clean`
   passes 10, measured at strata 153f0d02; 30 held six of six here. No new script is needed. Do not replace
   the seconds by "the directory holds still": probe 2's settle step waited for names and sizes to hold 10 s and
   released the stop 29 s before the commit, on both corpora. If no load passes in three tries, the lead decides
   again; the reopen-settle is then the alternative, with loadstate's reading restated (no file outside the head;
   uncommitted ids listed beside the row).
4. One clean directory per job. Every arm runs on an APFS clone of it (stamp4.sh already does), and after each
   arm's stop its clone passes loadstate.sh with the load's generation and head. An arm that merged anything fails
   the job. This is the measurement's own fails-without: cd48af's loads fail it.
5. A2 gates on C-wiki: the stage deltas and the wall with its A/A. C-logs runs the same arms and is stated: its
   classes take 1.5-80 ms, so only the floor class can show a 10-15 us change (C2).
6. The readings are written into the ruling before the jobs run. A cut is proved when `pa - pb` for its stage
   exceeds `|pb2 - pb|` for that stage in the same job. For the wall, a rule of "after above before by more than
   the A/A difference" fires on about one cell in four between two identical builds, and A2 has ten cells
   (five classes at p50 and p99); decide per class
   on the four passes (the sign in all four, and the median difference above the A/A's largest), and repeat a
   flagged cell once in a new job before it counts. A change whose stage shows no cut is reverted with its mutant
   and identity job, or kept by a recorded weakening of A2; never by another round.
7. Every job of the quest that builds, TSan included, builds in its own command or `--build`, with no `--after`
   on a slot build; each measurement row names its binaries' sha256 (C3, C6).
8. The suite runs once, at the landing head, with 60 minutes (C4).

Is a clean clone sound for A/A and A/B? Yes, on these records, and item 4 checks it in every job.

- Every arm reads the same bytes, and no arm writes what another reads.
- A merged load starts no merge when opened: the worker is absent on the merged arm and present on the dirty and
  stripped ones (strict 261225-015826-e85d1d, probe 261224-234245-604efb), three merged arms read alike
  (261225-005813-049c09), and engine-stage-split's load passed the guard after its timed jobs. At master's pins
  probe 3 shows it directly: four opens of a clean load's clone, both binaries, both corpora, change no file in
  60 s, use 149-187 ms of CPU, and leave the load's generation and head.
- The arms differ by the binary alone. strata is b0d2321f at Xapiand:3f22590d2, e0a942c58 and both probe commits
  (qfc_build4.sh refuses any other pin), and the quest's diff touches no merge, stop or format, so the head
  binary reads master's load and schedules what master schedules.
- What remains is equal across arms and already handled: each clone starts cold, stamprun.py warms every query
  once, and the four rotated passes with the A/A arm carry order and thermal drift.

The lead's restatement, point by point:

| Point | Ruling | Why |
|---|---|---|
| (1) settle after the stop: one request, a wait until no merge runs and no file outside the committed generation remains, a graceful stop; loadstate records an uncommitted id with no file and refuses an unnamed file | amend | Hold the first stop instead: the same wait, in landed code. The reopen-settle is sound for timing once its wait reaches the commit (40 s; "no merge runs" alone releases it after one), but it throws one merge away, leaves ids the guard reports as exit 1 for good, and needs the guard's reading restated. "A still-named merged-away segment" is not something a manifest shows: the head names a segment or it does not. Keep "no clean load, no run" and "every arm reads a clone of that one directory"; add item 4. |
| (2) A2's wall check stays on C-wiki; no criterion changes | accept | With the stage deltas there too (item 5). |
| (3) every building job builds in its own command, no `--after`; rows name sha256 | accept | f4799b has already failed the old way; resubmit it without `--after`. |
| (4) the suite with 60 minutes | accept | Once, at the landing head. |
| the reading of A2's numbers | add | Item 6. |

The tests that prove it: the guard at exit 0 on the load; the per-arm guard (item 4); cd48af and 396160 as the
runs where the old shape fails; probes 1 and 2 as the pair, one binary and one host state, where the stop's hold
alone decides clean or dirty; probe 3 as the fixed point.

## 4. What lands now and what splits

Lands now, at the current code, once its evidence is in:

- The six changes as built, with tests/test_query_fixed_cost.cc, the six mutants, and the fourteen identity jobs
  at Xapiand:4b14c36dd (261226-070440-4111be has passed; thirteen are queued).
- A2's cut and wall on a clean C-wiki load (item 2 to 6): two exclusive jobs, C-logs' two beside them.
- A4: TSan at r4's code without `--after`, and the suite once with 60 minutes.
- The correctness review, which has not run. One site for it: change 5's `thread_local` map is read after a
  `co_await` and hands out a non-const `shared_ptr<Schema>` (src/database/handler.cc:418, 444-448); the TSan run
  that would cover it is the one the slot refused three times (dbffbc, c15cc3, f4799b).
- A1's artifact, corrected in docs only: the design's Answer, "S against X at the median", Reachability and Open
  cite engine-stage-split for the engine and the CPU, and the fixed-cost rows are restated from the stage-delta
  job's `pb` arm, which is master with stamps on a clean load. No extra job.

Remaining work is evidence and the correctness review. No record asks for a code change.

Splits:

- A3 becomes `query-fixed-cost-table`, measured on master after this landing, as query-floor-table was for
  query-floor-wiki; speed-floor waits on it as it waits now. Its gating C-logs cells cannot be moved by this
  branch (the fixed cost is 142-146 us of 60-80 ms, and the rounds spread 0.60-1.32 of X; F6), and five
  exclusive rounds with Linux rows would keep four quests' file sets held meanwhile. This is the lead's call
  (`campaign converge --split`). If A3 stays, it runs on the same clean-load harness, and a miss by spread is
  speed-floor's row, never a code round here: say so before the rounds run.
- Change 2's second condition and change 4's `Server::shards` skip were never built and need
  src/cluster/server.{h,cc}, which cert-ca-replace holds. They become a planned quest after cert-ca-replace
  lands, started only if the stage-delta job's `pa` arm still shows 2 us or more in the gates-and-records or the
  resolve stage; otherwise dropped, with a PLAN row. They are not part of this landing's criteria.
- The C-wiki rows do not split. C-wiki is where the cut shows: on a clean load its p50 walls are 139-342 us
  (engine-stage-split's `s` arm) against the 203-410 that r1 read at the band.
- loads-settle-merges comes back as a release-scope quest (it was folded into closing-benchmark A16, which is
  blocked until after the release). It moves the wait into `harness/systems.py`, one place for every driver, and
  the 60 s hold is deleted then. A16's text needs one correction: the head's segment count holds still for the
  40 s between a merge and its commit, and `settle_merges` returns after 5 s of stillness, so `segments()` must
  report what the engine knows (`merges_pending()` and `merge_output_unsynced()`, src/database/shard.cc:1040).
- Hunt row 822 gets its start from probe 2: the stop meets a finished merge, so the fix is the stop publishing it
  (the close that src/database/shard.cc:546-548 says checkpoints what applied), not the cancel path.

## 5. Process causes

| Cause | Evidence | Change that stops it |
|---|---|---|
| The diagnosed fix was parked behind the release | retired-segments-linger named the missing settle on 2026-12-24; loads-settle-merges was dropped into closing-benchmark A16 (D196: after release) while release-scope speed quests kept loading with that harness | A fix for a class that release-scope quests hit is release scope. Restore the quest (section 4). |
| A landed sibling's mechanism was not carried | engine-stage-split loaded through stopdelay.py and landed on 2026-12-25; this quest's r4 and r4b, a day later, built the guard with reloads and no hold | A quest file names the landed mechanism its measurements consume (Contracts); a hunt row's fix is cited in every open quest of its class when it lands. |
| A submission shape that had failed was submitted again | TSan `--after` the Release test: six exits 125 in six tries, the last after the ruling check had named it (C3) | A job that ended 125 is never resubmitted with the same `--after`. For campaign-v3 (msg-705): at submit, refuse `--after` a build that does not write the directory the job's command names, instead of ending 125 at run time. |
| A bound below the run's time | the suite check at 30 minutes, a pass at 23 | A check's bound is twice its last pass. |
| The ruling was written from the journal, not the records | C1 ("every C-wiki load"), C3 ("different --env"); the three converge questions were not answered, and the second is "does an existing mechanism hold the invariant" | Each clause of a ruling cites a job or a file:line, and the ruling answers the three questions in its text. |
| Design rounds ran on unchecked measurements, and the correction stayed in another quest's note | two design rounds and D231 read r1's dirty load; engine-stage-split corrected it; the quest file, A1's artifact and PLAN still carry 1.63x and 2.02x | A measurement artifact states its load's guard verdict in its first line (delta.md does since r4c). A landed note that overturns a decision's premise adds a PLAN row at its landing. |
| Evidence scripts moved out of the tree to protect a passed suite | r4b and r4c keep the harness in `~/.scratch`, tied to jobs by hash only | Commit the harness with the round's first commit, before the suite runs; the suite then runs once at the landing head (item 8). |

## Notes

- The session title is not `xapiand · architect query-fixed-cost`: this ran as a subagent of the lead's session.
- hunt row 822 says "12 of 12 loads at master ended this way" beside a clean master load in the same row; the
  count is 11 of 11 under `exclusive` and 2 of 4 C-wiki under `light`, 1 of 2 C-logs.
- Load and hold in the job's `--build` step (light), so the exclusive window holds only the passes.
- A C-logs load is 207.4 MB as loaded and 143.4 MB after its first open (probe 3, both binaries; C-wiki stays at
  181.8). Every arm's clone does that at its open, alike; the A/A arm is where it would show.
- Between 08:02 and 08:11 the worker started no job with 46 queued while another campaign's strict jobs waited
  for a quiet window. Submit the round's exclusive jobs once.

## Not run

- No timing, and nothing under `exclusive`. The probes ran under `light` on a host that was otherwise idle (the
  loads took 9-10 s, as the exclusive ones did), so the round's first job is the first held load under
  `exclusive`.
- The probes are logs in scratch, not job records; the two queued jobs will repeat probes 1 and 2 with ids.
- The hold at `load_clean`'s 10 s at master's pins. 30 s is what ran.
- Which timer makes the 40 s (the debounce's period was not read), and whether a load's own stop meets a
  finished or a running merge. The 40 s was measured at a reopen.
- The six changes' code, beyond the one site named for the correctness lens.
