# engine-stage-split: journal

State: waiting on jobs 261224-221548-4c822b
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
- Scripts moved to docs/perf/engine-stage-split/ (as-run hashes in .scratch/.../as-run.sha256). espread.py: the
  median query's parts are means over its p40-p60 draws (additive), gaps per part, per-pass p50s; espprof_read.py
  --parts: the sampled engine stage by part.

## Next

1. When c1 ends: `python3 docs/perf/engine-stage-split/espread.py 10 .scratch/xapiand/engine-stage-split/c1` (the job
   prints it too); the thread table names the thread that burns the extra CPU, if one does.
2. docs/perf/engine-stage-split.md: "Split" (A1) and "Quests" (A2), then State ready for review, push.

Scripts (all in .scratch/xapiand/engine-stage-split/): esp_build.sh (s, sp, xp builds), esp_stamp.sh (load | loadS |
passes ab/cd), esprun.py (one arm's pass, per-thread CPU), threadcpu.py, espread.py (the split), esp_prof.sh and
esp_prof.py (`sample` per class on spo and x; thread passes s/qfw), espprof_read.py (profile split by repository),
probe/ (prospect.patch, x-engine.patch, x-probe.patch, http_lib-S.patch, qfc_probe.h), latstamp.c (query-fixed-cost's).

## Blocked on

Nothing.

## Evidence

Jobs prove criteria by their tags (`--for A1`); paste `campaign brief`'s generated table here.
Write the rows of [artifact], [decision] and [manual] criteria (a `path`, a decision id, who
checked what). A row cites only what proves its criterion: every job it names passed at the code,
or is a fails-without result that still holds; a proof job still running stays in its row, where
`land` waits for it. Name the other jobs you examined, failures included, below the table (`campaign brief`
lists failed jobs no journal names), and answer each message by its id (msg-N).

| Criterion | Evidence |
|---|---|
| A1 | `docs/perf/engine-stage-split.md` "Split" (in progress): r1 strict 261224-205414-be6e9b, 261224-205415-41cda8; builds 261224-205239-f3ad1a, 261224-205240-6854ac; load 261224-205331-4f52eb |
| A2 | `docs/perf/engine-stage-split.md` "Quests" (in progress): profile 261224-205823-2efc1c (qfw load 261224-205821-ce6520); CPU probe c1 261224-221548-4c822b (pending) |

## Result

<When the round's jobs pass: what changed, its measured effect with numbers and the jobs behind them,
and what it leaves open. Results and how it works go in the docs of the repository it changed
(docs/perf/, docs/mechanisms/, a library's own); name them here. `campaign map` shows this.>

## Rulings I made

<Decisions inside the quest's scope, so the reviewer can check them.>
