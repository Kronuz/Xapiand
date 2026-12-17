# memory-floor: journal

State: waiting on jobs 261216-230644-f179cb (lead, 2026-12-17: the gate reruns at 40bcd1e22; 70a250, 630c9b and da9769 failed on three different master flakes (cluster_process_three, cold_lagging, test_loop_yield :855; hunt rows, flake-hunt quest) with this quest's code equal to master). A2's C-wiki row and A3 split to memory-floor-wiki; A1 lands when the gate passes.
Quest: .campaign/xapiand/quests/memory-floor.md (the lead's; never edit it)

Keep this current and commit it with the work, so a fresh contributor can continue. `campaign
status` reads State and the first step under Next. State is one of: working, waiting on jobs <ids>,
ready for review, fixing <findings>, blocked on <who>: <what>.

## Doing

Summary (detail in memory-floor-history.md):
- A1 done: the peak is the start's spike, every document of a request prepared at once (docs/perf/memory-floor.md).
- Round 1: c1 (StrataDocument without fixed reserves) and c2 (Document's field table flat) measured and landed as an
  increment at Xapiand:255eab750: peak 29% smaller on C-logs, 16% on C-wiki. A/A bands: C-logs peak 5%, docs/s 1.5%;
  C-wiki peak 12%, docs/s 3.5%.
- Round 2 at master after cluster: S/X 0.76 C-logs, 1.17 C-wiki. Probes, three losers in a row: msgpack lazy zone
  512 B (spike becomes a plateau), lazy 8 KiB (equals the pin), c3 DocTerm 24 B (below).
- c3 read (2026-12-16): A/B base 5127a1d38 vs c3, 261216-193152-9204f2 (C-logs, 7 rounds) peak 1.002, docs/s 1.003;
  261216-193154-d23e66 (C-wiki, 8 rounds) peak 0.980 (lower in 5 of 8 pairs, inside the 12% band), docs/s 0.976
  (lower in 7 of 8 pairs). No memory gain past noise and a likely loss: reverted at Xapiand:e04be9437 (both c3
  commits), master merged at b29d0d363. The branch's net diff against master is docs and journal only. Doc section
  "A document's term at 24 bytes: reverted" and "What is left".
- Stop rule reached (third loser in a row). C-wiki's residual is indexing-restructure phase 4's (quest Decisions).

## Next

1. Read verify build-test 261216-203900-70a250 (A1 early landing; docs only, the quest's "May land early").
2. After indexing-restructure phase 4 lands: merge master, measure S vs X on both corpora again (`sx.sh`), and
   snapshot C-wiki's spike if it still misses; that is A2's remaining row.
3. A3 (speed-floor's driver, strict) once A2's fixes are final: the lead's call when.
4. Linux cgroup memory.peak (Open 2) not measured.

## Blocked on

A2 on C-wiki (S/X 1.17 at master, 87bb4e) waits on indexing-restructure phase 4, per the lead's ruling in the quest's
Decisions (2026-12-16, option a): it bounds the documents prepared at once, the only lever left the size of the miss.
Nothing in this file set is left to try: three probes in a row lost (lazy 512 B zone 8c4783, lazy 8 KiB zone
451232 / 5c39e9, c3 9204f2 / d23e66).

## Evidence

Jobs prove criteria by their tags (`--for A1`); paste `campaign brief`'s generated table here.
Write the rows of [artifact], [decision] and [manual] criteria (a `path`, a decision id, who
checked what). A row cites only what proves its criterion: every job it names passed at the code,
or is a fails-without result that still holds; a proof job still running stays in its row, where
`land` waits for it. Name the other jobs you examined, failures included, below the table (`campaign brief`
lists failed jobs no journal names), and answer each message by its id (msg-N).

| Criterion | Evidence |
|---|---|
| A1 | [artifact] `docs/perf/memory-floor.md`; gate build-test 261216-203900-70a250 (pending) ("The peak", "What the spike holds", "What the start's spike holds now"; measurement jobs listed in it and below) |
| A2 | open: C-logs meets the target (S/X 0.76, c1+c2 landed at 255eab750); C-wiki S/X 1.17 waits on indexing-restructure phase 4 (quest Decisions). c3 measured and reverted; `docs/perf/memory-floor.md` (A2 sections) |
| A3 | not started (after A2) |

Measurement jobs (they ran at the commits the doc names, not this head, and prove no criterion by tag): A1 S/X
rows 261216-130305-407011, 261216-130335-87bb4e, snapshots 261216-130337-cacc01, 261216-130338-f6cab4; Dec 8
footprint rows 261208-153956-0e3494, 261208-153958-55a5da, 261208-161141-1b020f, 261208-161143-6becd3,
261208-161145-c57bb2, 261208-161147-0eeb56, site snapshots 261208-161853-d6231c, 261208-161856-65b737. A2 c1/c2:
row 261208-212522-3b5ded, A/A 261208-182610-fa9282, 261208-182611-5f1032, fails-without 261208-215352-3c0baf,
261208-215354-fd5465, build-test 261208-215356-49ad0f (landed with 255eab750). c3: A/B 261216-193152-9204f2,
261216-193154-d23e66 (passed, read above: reverted); fails-without 261216-163527-6e555f and build-test
261216-163533-e0efef (c3's, moot after the revert); 261216-163554-de3fd1, 261216-163559-2aa1d3 and their reruns
261216-174613-d9939e, 261216-174617-afec94 failed before measuring (run.sh's JOB_REF_CH unbound; the lead
resubmitted with --ref CH). Probes: 261216-134937-8c4783, 261216-145503-451232, 261216-145506-5c39e9,
261216-145451-afc1d1 (build); 261216-142322-385174 (build timeout), 261216-131532-8f6016, 261216-131537-519a6f,
261216-134939-10cd95 (exit 125, stamp).

Other jobs: smoke 261208-152819-16f40c (full MallocStackLogging, cancelled: too slow), 261208-152635-004c29 and
261208-152649-b2860a (cancelled, script fixes), 261208-153954-4cded3 (failed: port held by the cancelled full-MSL
smoke's server, killed by hand; capture.py now has a watchdog), 261208-155035-36ee9d (lite smoke, passed),
261208-152829-eaadbc, -152834-203bec, -152839-13f08e, -152844-d740df (cancelled with that smoke), -g builds
261208-152512-a1d465 (done, unused) and 261208-152516-51c24f (cancelled: symbols suffice).

msg-2 (lead, ruling a): done. c3's evidence read (9204f2, d23e66) and c3 reverted on it (e04be9437); the residual
is left to indexing-restructure phase 4 in Blocked on and the perf note. A3 not run now: this branch's code equals
master (c1 + c2 landed at 255eab750, c3 reverted), so A3 today is speed-floor's matrix at master, and phase 4 changes
the code it would measure; it runs with A2's C-wiki row after phase 4 (Ruling 6).

## Result

A1: the peak's attribution, `docs/perf/memory-floor.md`. A2 so far: c1 + c2 (landed at Xapiand:255eab750) cut the
footprint peak 29% on C-logs and 16% on C-wiki (3b5ded); at master S/X is 0.76 on C-logs and 1.17 on C-wiki
(407011, 87bb4e). c3 (DocTerm 24 B) earned nothing measurable (peak 1.002 / 0.980, docs/s 1.003 / 0.976; 9204f2,
d23e66) and is reverted. Open: C-wiki's 17%, indexing-restructure phase 4's; A3; Linux memory.peak.

## Rulings I made

1. Attribution by `MallocStackLogging=lite` snapshots with the server stopped, not full logging's high-water
   mark: full logging slowed S's requests to 15 s and changed what the load holds at once.
2. Footprint read from `proc_pid_rusage` (phys_footprint and its lifetime max) at 20-100 Hz and `vmmap`'s peak:
   the same number `footprint` reports, checked against it on a 200 MB test process.
3. Lines cited by reading the source at the measured commits from symbolized frames (Release without debug
   info); each named function has one definition. The -g builds were not needed.
4. Scripts stay in the home's `.scratch/xapiand/memory-floor/` (outside the file set); the doc names them.
5. c3 reverted on the numbers: a 2% peak change inside a 12% band with a consistent 2.4% docs/s loss (7 of 8
   pairs) does not earn a layout change; both its commits go, the article bound with them (it holds only at 24 B).
6. A3 waits for phase 4: run once on the code A2 ends with, not twice (memory-floor adds no code over master now).
