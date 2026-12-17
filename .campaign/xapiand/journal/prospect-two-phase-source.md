# prospect-two-phase-source: journal

State: ready for review
Quest: .campaign/xapiand/quests/prospect-two-phase-source.md (the lead's; never edit it)

Keep this current and commit it with the work, so a fresh contributor can continue. `campaign
status` reads State and the first step under Next. State is one of: working, waiting on jobs <ids>,
ready for review, fixing <findings>, blocked on <who>: <what>.

## Doing

One entry (a `-` bullet) per step, newest last; the live part of this journal (State, Next, Evidence,
open findings) stays under about 150 lines: `campaign journal <id> --trim` moves old entries out.

- Step 1 (code + A1 test), in the prospect worktree: `source_scorer` two-phase (operators.hh) with one cost
  choice in `approx_advance`: the lead's mean step (EMA over ~16 candidates, each step capped at 32) below
  `dense_step` (4) scans the column to the next accepted value (the column leads), else returns the next present
  ordinal untested and `matches()` tests it (the lead leads). test/two_phase_source_test.cc keeps today's scorer
  verbatim (`scan_source`) and compares both. Scratch: /Users/kronuz/code/Kronuz/Xapiand/.scratch/xapiand/prospect-two-phase-source
  (`build.sh PROSPECT BUILD` builds Xapiand at query-floor's head dd0279736, archived in xapiand-src, with
  query-floor's deps and automata a289a07 for prospect main).
- Code at prospect:3de2f67; two_phase_source_test passes locally (2448 queries compared, 1193 with matches; sparse
  lead tests 97 values for df 97 where the scan tested 19,561). operators_test ok. Mutant branch
  quest/xapiand/prospect-two-phase-source-mutant (prospect:5a6f521, matches() always true; never land).
- Xapiand at query-floor's head does not build against prospect main with Xapiand's termdict pin d7f5954
  (fielddict.hh:502 needs termdict 3f13708's cursor::seek(from, visit)). A cmake -D override
  (FETCHCONTENT_SOURCE_DIR_TERMDICT, no Xapiand file edit) supplies 3f13708 for every arm; all three build.
- Calibration c1 (one strict round, S only, 40 term_range queries x search/count, scratch `calib/c1`, never
  evidence): test-only (probe) and the hybrid both cut narrow-range queries 3-10x (302/404/206 at 900-3600 s:
  2.3-4.1 ms -> 0.3-0.5 ms count). But the unbounded scan under a dense estimate lost on `304` narrow ranges
  (#29 count 0.80 test-only vs 2.78 hybrid): bursts of 304 inside the rejected stretch flip the estimate to
  dense and one scan then reads to the range. Fix prospect:7fbc1d4: the scan ahead tests at most 64 values,
  then hands back the next present ordinal untested. Wide `status:200` cells move +-15% between arms in one
  round (noise).
- Calibration c2 (3 strict rounds, scratch `calib/c2.md`): per-query medians, sums over the 40 queries: scan
  (main) search 205 ms / count 126 ms; test-only 181/106; step 4 budget 16 167/98; step 4 budget 64 168/96
  (chosen: prospect:7fbc1d4); unbounded 180/109; step 12 budget 64 174/105. Budget 64 fixes 304 narrow
  (#29 count 3.59 main, 2.84 unbounded, 0.85 b64). Surviving loss, every two-phase arm alike: wide
  `status:200` counts (#1 13.1 -> 17.5 ms, #4 13.3 -> 15.5, #33 14.5 -> 16.3), every candidate accepted, so
  the cost is the two-phase protocol per candidate, not which phase leads. c3 (running, scratch): the same
  with a conjunction that keeps its two-phase children apart (search.hh, outside the file set; a finding only).
- Round 1 jobs: A1 test 261216-215643-073807, mutant prospect:04a2670 261216-215646-e41b00 (--fails-without),
  gate 261216-215649-4dd529. A2: builds 261216-215707-548d28 (BASE eef601d), -215708-c7c1eb (MAIN e512c5d),
  -215710-a32197 (PROSPECT 7fbc1d4), each Xapiand dd0279736 with termdict 3f13708 and automata a289a07
  (`a2-build.sh`); rounds 1-5 261216-215733-efd306 (with --check), -215735-13525a, -215738-5238c7,
  -215741-379bf1, -215744-25203b (`a2-round.sh K`: three S arms each against X, rotating; outputs in
  scratch `a2/<arm>/logs`). Pushed.
- c3 (3 strict rounds, scratch `calib/c3.md`: scan, b64, b64 with a conjunction that confirms only its two-phase
  children): b64c sums 170/99 against b64's 182/104, and the wide `status:200` cells scatter both ways (#4 count
  15.8 b64 vs 16.9 b64c, #33 18.6 vs 14.9): no clear win, so no search.hh follow-up is proposed from it. The
  wide cells move 0-17% between scan and b64 across c2/c3 rounds; A2's five rounds with the A/A decide.
- A1 passed: test 261216-215643-073807 (2448 queries compared, 0 failures), mutant 261216-215646-e41b00 fails
  on FAIL lines (two_phase_source_test.cc:231, 241, 248, 254, 256). Gate 261216-215649-4dd529 passed. A2 build
  BASE 261216-215707-548d28 passed; MAIN and PROSPECT builds and the five rounds were still queued at 23:25,
  over 40 minutes away, so this run ended there.
- A2 round 1 failed whole: all five rounds ended 125 "slot moved" before running (the script builds wrote `.`,
  vouching nothing, and the A1 test 261216-215643-073807 at other code ran since). Relaid (lead's ruling): three
  vouched builds in the slot, each `cmake -S ref-XAPIAND -B build-a2-<arm> -C a2-deps.cmake ... && cmake --build
  build-a2-<arm>` (query-floor's deps in scratch `a2-deps.cmake`, prospect/automata/termdict from `$PWD/ref-*`):
  261217-001051-5fdd93 (base eef601d), -001052-690571 (main e512c5d), -001053-8bc3f4 (head 7fbc1d4). Rounds
  `a2-round.sh K BASE=build-a2-base/bin/xapiand ...` (reads only those directories), after all three:
  261217-001102-ebb7e8 (K=1, CHECK=1), -001104-602a3f, -001107-5fbb84, -001109-8112fa, -001112-f9bb36. Submit
  nothing else in this slot until they end: the first job after a build strips its FetchContent overrides from
  build-a2-*'s caches, which writes those directories.
- Build 261217-001051-5fdd93 passed in 11 min; its stamp line reads `builds=build-a2-base`, so the layout vouches.
  The other two builds and the five rounds were queued at 00:30, over 40 minutes away: this run ended there.
- A2 analyzed (no code change): `a2-compare.py` (classes) and two scratch scripts in `a2-analysis/` (per-query
  and per-group geometric means per round, X's A/A in the same queries). term_range p50 head/e512c5d count
  0.223 (0.184-0.226), search 0.420 (0.360-0.450); head S/X 0.313 (0.266-0.343), 0.606 (0.570-0.782). Narrow
  302/404/206 counts 0.17-0.20x. Remaining loss: wide ranges whose candidates all match, counts 1.10 (1.02-1.22)
  for status:200 6-24 h and 1.08 (1.05-1.15) for range_time 6-24 h (a date range is FILTER of the source with
  its accuracy terms, so it is a conjunction too); X A/A there 1.00-1.02. The check (round 1): all three arms'
  120 counts and aggregations equal X's. Note at prospect:4e676ab, pushed.

## Next

1. Review (State ready for review at prospect:4e676ab); `campaign verify prospect-two-phase-source` queued.
2. Never land the mutant branch quest/xapiand/prospect-two-phase-source-mutant (prospect:04a2670).

## Blocked on

- msg-1146 (to the lead): the file set names test/CMakeLists.txt, which prospect lacks; tests register in the
  root CMakeLists.txt. Default taken: 3 lines added there (two_phase_source_test), nothing else; widen the set to
  CMakeLists.txt or rule otherwise.

## Evidence

Jobs prove criteria by their tags (`--for A1`); paste `campaign brief`'s generated table here.
Write the rows of [artifact], [decision] and [manual] criteria (a `path`, a decision id, who
checked what). A row cites only what proves its criterion: every job it names passed at the code,
or is a fails-without result that still holds; a proof job still running stays in its row, where
`land` waits for it. Name the other jobs you examined, failures included, below the table (`campaign brief`
lists failed jobs no journal names), and answer each message by its id (msg-N).

| Criterion | Evidence |
|---|---|
| A1 | 261216-215643-073807; fails without: 261216-215646-e41b00 (mutant prospect:04a2670); gate 261216-215649-4dd529 |
| A2 | 261217-001102-ebb7e8, 261217-001104-602a3f, 261217-001107-5fbb84, 261217-001109-8112fa, 261217-001112-f9bb36 (builds 261217-001051-5fdd93, 261217-001052-690571, 261217-001053-8bc3f4): term_range p50 head S/X count 0.313, search 0.606 (below X every round); no class beyond its A/A against eef601d; wide status:200 count loss 1.10 stated |
| A3 | prospect docs/perf/two-phase-source.md (prospect:4e676ab) and its docs/perf/README.md row: "Counts are 8-10% slower, and slower in every round: `status:200` under 6-24 h ... and `range_time` under 6-24 h (19 queries, 1.08x)" |

Examined, not evidence: rounds 261216-215733-efd306, 261216-215735-13525a, 261216-215738-5238c7,
261216-215741-379bf1, 261216-215744-25203b failed 125 "slot moved" (layout, above); builds 261216-215707-548d28,
261216-215708-c7c1eb, 261216-215710-a32197 passed but vouch nothing.

## Result

prospect's `source_scorer` iterates in two phases under a conjunction (prospect:3de2f67, 7fbc1d4). In Xapiand on
C-logs (A2 jobs above): term_range p50 count 0.223x and search 0.420x of prospect main, 0.313x/0.606x of Xapian's;
narrow ranges under rare terms 7-11x faster per query. Open: wide ranges whose candidates all match pay 8-10% on
count (status:200 and range_time 6-24 h), no cost choice removed it in calibration. Note: prospect
docs/perf/two-phase-source.md "Results" and "The remaining loss", row in docs/perf/README.md.

## Rulings I made

- Cost choice: the lead's smoothed step (EMA 1/16, steps capped at 32, start sparse) against dense_step 4
  ordinals, and a scan ahead bounded at 64 values. Picked from c2: budget 16 and 64 tie (sums 167/98 and
  168/96 ms), step 12 is slightly worse (174/105), unbounded loses on 304 bursts (109 count sum).
- Under a sparse lead approx_next still scans (next()): when the source leads, the others are at least as dense
  as the column, and a scan reads the column sequentially.
- A2 arms share every dependency but prospect: termdict 3f13708 (prospect main's pin; Xapiand's d7f5954 lacks
  cursor::seek(from, visit), so Xapiand at dd0279736 does not build against prospect main otherwise) and
  automata a289a07, through FETCHCONTENT_SOURCE_DIR_* (no Xapiand file edited); the other deps are query-floor's
  scratch `deps/`. The eef601d arm thus differs from Xapiand's shipped build only in termdict.
- One strict job per round with three arms (strict jobs cap at 10 minutes), X beside each arm for the A/A.
- Test registration: 3 lines in the root CMakeLists.txt (msg-1146 asks the lead to widen the set).
- The test compares conjunction fresh copies with fresh copies: a conjunction's fresh() rebuilds its children in
  cost order, so its sum order (and the last bits of a score) can differ from the original's, for both scorers.
