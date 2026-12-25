# engine-stage-split: journal

State: ready for review at a72f070c32edf6122ce9dad107b480058314eda2
Quest: .campaign/xapiand/quests/engine-stage-split.md (the lead's; never edit it)

Keep this current and commit it with the work, so a fresh contributor can continue. `campaign
status` reads State and the first step under Next. State is one of: working, waiting on jobs <ids>,
ready for review, fixing <findings>, blocked on <who>: <what>.

## Doing

One entry (a `-` bullet) per step, newest last; the live part of this journal (State, Next, Evidence,
open findings) stays under about 150 lines: `campaign journal <id> --trim` moves old entries out.

- Probe r1. Branch probe/engine-stage-split-stamps (Xapiand:d9e287304, local; worktree at
  .scratch/xapiand/engine-stage-split/probe-src) = master 03bea35cf + query-fixed-cost's stamps (cherry-pick of
  992171d02) + engine stamps (src/engine/search.cc, src/engine/strata/{search,shard}.cc) and a qfc_probe.h with a
  ns clock (CLOCK_UPTIME_RAW on CLOCK_MONOTONIC's timeline) and XAPIAND_QFC_POINTS. prospect stamps are
  probe/prospect.patch (searcher.hh, shards.hh, applied at the pin 4e676ab); X's are probe/x-engine.patch.
  Scripts in .scratch/xapiand/engine-stage-split/: esp_build.sh, esp_stamp.sh, esprun.py, threadcpu.py.
- Jobs: builds 261224-205239-f3ad1a (s, sp), 261224-205240-6854ac (xp); load 261224-205331-4f52eb (light);
  strict passes 261224-205414-be6e9b (ab -> r1ab), 261224-205415-41cda8 (cd -> r1cd). Arms: s, sa (A/A), spo
  (probe off), spe (M_ENG/M_SRCH only), sq (qfc points), sp (all), x, xp; per-thread CPU per block in every arm.
- 261224-205333-52ec7a and 261224-205334-255b4f are the same passes queued before a mask fix (spe named 62-63,
  M_PREP/M_PIN, instead of 64-65); the script they run is the fixed one, so their result is the same as their
  replacements'. My prompt says never cancel jobs: lead, cancel them if they have not run.
- Profile p1 261224-205823-2efc1c (strict, after the load, the qfw load 261224-205821-ce6520 and the S/SP build):
  `sample` 6 s per class on spo and x (p1/prof-*.txt), then thread passes s,qfw / qfw,s (p1/{s,qfw}-{a,b}.json).
- Ended the run while the jobs queue (an exclusive queue ahead; over 40 minutes).
- r1 and p1 read (all done exit 0). Every class's parts sum to its engine p50 within 1.6% (sp), 1.0% (xp); the
  median query's parts (means over its own p40-p60 draws) within 1.0%. S's engine stage is at or below X's at the
  p50 (spe 46-53 us against xp 59-65), where query-fixed-cost's r1 read S at 90-154: that run's S also burned 2x X's
  CPU (the hunt row). master's S (0.128-0.307 ms) is below query-floor-wiki's S-83c4af6df (0.151-0.353) in p1, so
  no regression between them. query-fixed-cost's S loads to 235 MB where both others load to 191 MB.
- Probe c1 261224-221548-4c822b (strict, cited before any head move): esp_cpu.sh runs query-fixed-cost's S
  (Xapiand:639b81c20) and master's S each on its own load and on the other's, per-thread CPU: binary or data.
- c1 done exit 0: the 2x is the load. On Q's load (Xapiand:639b81c20) either binary runs `Xapiand:W14` at 0.13-0.48
  ms per request and the reactor up to 0.18 ms more; on master's load Q runs like master. Q's load has no root
  record segment and eight merged-away segment files left. Note written: docs/perf/engine-stage-split.md.
- Scripts moved to docs/perf/engine-stage-split/ (as-run hashes in .scratch/.../as-run.sha256). espread.py: the
  median query's parts are means over its p40-p60 draws (additive), gaps per part, per-pass p50s; espprof_read.py
  --parts: the sampled engine stage by part.

- Round 2 (2026-12-25, after retired-segments-linger landed at Xapiand:a76f40a1dbcb): merged origin/master
  (Xapiand:9c88228d0); esp_stamp.sh:51 passes RUNS to espread.py; esp_guard.sh (sourced by esp_stamp, esp_prof,
  esp_cpu) loads S with the server's stop 10 s late (retired-segments-linger's stopdelay.py), retries until
  loadstate.sh passes (3 loads at most), and refuses any S arm whose load is dirty; after the passes it records the
  load's state again. Probe branch merged master: probe Xapiand:a98229c01 (stamps on master 0b6f29289), built as SP.
  Local mechanics test (S-b4ead948b, stop 10 s late): first load clean, 186 MB, head seg-1, 10, 11, 12; the old r1
  load reads dirty (seg-10.sx, seg-13.sx left, seg-10 never committed).
- Round 2 jobs at Xapiand:6aa45b3cc: builds 261225-080941-d6d377 (s, sp), 261225-080942-9627ec (xp); clean loads
  261225-080955-6fdf06 (S head + X, r2load), 261225-080956-5d1d22 (query-floor-wiki's S, r2qfwload); strict r2ab
  261225-080957-d6939d, r2cd 261225-080958-a4cccf (A1); p2 261225-081000-8d0041, c2 261225-081001-4049ef (A2).
- Round 2 read: load clean (182 MB, head seg-10, 18-21: five segments), still clean after both strict jobs; ab, cd, c2
  exit 0. The qfw load failed its guard 3 of 3: S-83c4af6df's meta index (`.xapiand/indexes/strata`) leaves seg-2.sx
  and an uncommitted seg-5 at every load, its wiki index clean (seg-4, 10-15); p2 skipped. Scoped the comparison
  binary's guard to `data/wiki` (the full state printed); resubmit the qfw load and p2.
- Round 3 at Xapiand:411535b40, every job with `--inputs` (the scripts, retired-segments-linger's, harness/latency;
  the builds also src, CMake), so the note's commit keeps them: builds 261225-084934-31a3a2 (s, sp),
  261225-084935-a45e89 (xp); clean loads 261225-084936-f6d1c0 (r3load), 261225-084937-5956da (r3qfwload); strict
  r3ab 261225-084938-5f5670, r3cd 261225-084939-1cf642, p3 261225-084941-9cf780, c3 261225-084942-1f2ea9.
- Round 3 read (all exit 0): load clean on its first try (186,460 KiB, head seg-10, 18-21) and after both strict
  jobs; the qfw load clean on its wiki index (seg-4, 10-15; meta index seg-2.sx, seg-5 as before). The note's
  "Split" and "Quests" rewritten from r3, r2 the repeat; F7 ruling under Rulings.

## Next

1. Review (lead). Nothing queued; nothing running.

## Blocked on

Nothing for this quest. For the lead to rule (outside this quest's scope):
1. Which residuals set the quests' first criteria (the note's "The named quests' first criteria" states all three
   sets). The clean load does not reproduce the recomputed set as a whole (Rulings, 2026-12-25): it holds on
   and/count, phrase/count and phrase/search at the median of four estimates, not on and/search (41-46 against
   14-19). Recommendation: the clean-load set (and/count none, and/search 41-46, phrase/count 28-33, phrase/search
   38-43) for the walls, but the engine quests' first criteria from what the engine can give: on phrase and
   and/search the residual (28-46 us) exceeds S's engine lead plus A-C's predicted cut (7-20 us), so the rest of the
   0.8x gap belongs to a quest on the request path outside the engine, which none of D231's names is.
2. query-fixed-cost's S arms (r1, r2) ran on a dirty load (c3 reproduces it: Q's load as the speed jobs load is the
   eleven-segment head with seg-10 left), so its S stage table carries the redone merge; a rerun on a guarded load is
   that quest's call (its State already waits on loadstate).
3. Change B (Xapiand builds the query once per request) has no named quest.

## Evidence

| Criterion | Evidence |
|---|---|
| A1 | [artifact] `docs/perf/engine-stage-split.md` "Split" on a clean load: S's parts within 1.1% of its p50 and 0.3% of the median query in every class; X's within 1.5% but and/search at the p50 (-3.9%, its band mean below a sparse p50; median query -0.1%); A/A (s/sa, spe/sq, halves, the r2 repeat) and the probe's cost by stage. Jobs at Xapiand:411535b40, all exit 0: builds 261225-084934-31a3a2 (S, SP), 261225-084935-a45e89 (XP); load 261225-084936-f6d1c0 (loadstate clean, before and after); strict 261225-084938-5f5670 (passes a, b), 261225-084939-1cf642 (c, d) |
| A2 | [artifact] `docs/perf/engine-stage-split.md` "Quests": changes A-C with predicted cuts, the clean-load residuals (four estimates) against the recomputed and F7's, the quests' first criteria in the three sets, the hunt row's per-thread split (clean: S 0.65-1.01x X's CPU, no worker; dirty: one worker 0.13-0.51 ms per request). Jobs at Xapiand:411535b40, all exit 0: qfw load 261225-084937-5956da; profile 261225-084941-9cf780; CPU probe 261225-084942-1f2ea9 |

Other jobs: round 2 at Xapiand:6aa45b3cc (261225-080941-d6d377, -080942-9627ec, -080955-6fdf06, -080957-d6939d,
-080958-a4cccf, -081001-4049ef exit 0; -080956-5d1d22 failed its guard, -081000-8d0041 skipped): the run-to-run
repeat the note cites. Round 1's (dirty-load reruns at b4ead948bc4c) are superseded. No
messages listed.

## Result

docs/perf/engine-stage-split.md, scripts in docs/perf/engine-stage-split/ (esp_guard.sh: every S arm on a load
loadstate.sh passes). On a clean load (five segments) S's engine stage is below X's at the p50 (spe 47.0/56.0/52.0/
53.1 us against xp 57.0/69.6/61.2/64.6) and far below at the p99; 64-65% of it is build and term lookups, per
segment. Changes: A prospect impacts only when pruning (9.5-10.4 us on counts, 0-12 on searches), B Xapiand build
once per request (4.1-9.3), C one-entry `find_term` decode (1.6-3.0). The hunt row's 2x CPU is a dirty load's
redone merge (c3), not code: clean, S is 0.65-1.01x X's CPU and 0.86-1.07x query-floor-wiki's S.

## Rulings I made

- The median query's parts are means over its own p40-p60 draws (they add up; medians of parts do not); the p99's
  parts are the means of the requests at or above the p99.
- Targets read against spe (only `M_ENG`/`M_SRCH` stamped) for S and xp for X; F7's larger residual taken.
- Predicted cut = the stamped part times the share of its sampled frames the change removes (ranges where the
  share depends on the query).
- One strict round beyond r1/p1, c1, for A2's CPU split (binary against load); no extra round for the sums (all
  within 2%).
- esp_build.sh reads the probe patches beside it after the move; the readers were formatted (ruff) with identical
  output.
- 2026-12-25, the lead's conditional ruling on F7's recomputed set: the clean load does not reproduce it as a
  whole. Residual = S wall p50 - 0.8 x X wall p50 - (10..15) + (X engine - S engine), estimated four times (r3 and
  r2, S's wall from s and from sa): median and/count none (-7.2..-2.2; recomputed 0-4: holds), and/search 41-46
  (14-19: does not), phrase/count 28-33 (29-34: holds), phrase/search 38-43 (39-44: holds). The wall's A/A (1-22 us
  in one job, 33 in r2's and/search) is as large as the bands, so one run does not resolve them. Per the ruling the
  note states what the clean load shows: the criteria table gives the clean-load set first, the recomputed and F7's
  beside it; which rules is the lead's (Blocked on 1).
- The clean S load: the stop 10 s late (stopdelay.py), not the speed jobs' own stop, since merges-settle-at-stop is
  not pinned yet; it gives the merged head the fix gives. S-83c4af6df's load is guarded on its wiki index only: that
  binary leaves its meta index's merge uncommitted at every load (3 of 3), a 2-document index no query reads.
- Round 3 reran every job with `--inputs` after the guard's scoping changed esp_stamp.sh, so the note's commits keep
  them counting; round 2 stays as the repeat.
