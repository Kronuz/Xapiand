# retired-segments-linger: journal

State: waiting on jobs 261225-015826-e85d1d 261225-015827-f6a2d6
Quest: .campaign/xapiand/quests/retired-segments-linger.md (the lead's; never edit it)

Keep this current and commit it with the work, so a fresh contributor can continue. `campaign
status` reads State and the first step under Next. State is one of: working, waiting on jobs <ids>,
ready for review, fixing <findings>, blocked on <who>: <what>.

## Doing

One entry (a `-` bullet) per step, newest last; the live part of this journal (State, Next, Evidence,
open findings) stays under about 150 lines: `campaign journal <id> --trim` moves old entries out.

- Manifest of the 224 MB copy (manifest_dump, strata's own read_log at the pin 153f0d02): the head (generation 12)
  names seg-1..9, 11, 12, all eleven flushed segments; seg-10.sx (41 MB, the merge of 1..9) and seg-13.sx (39 MB,
  written 23:19 by a later query run on that directory) are named by no generation. The leftovers are merge OUTPUTS
  never committed, not merged-away inputs. Same pattern in query-fixed-cost's work-qfc load (seg-10) and in
  memory-floor-wiki's head loads (seg-26, seg-18).
- Path read: harness settle_merges returns at once for xapiand (segments() is None), then os.sync and SIGTERM; a merge
  scheduled at seg-9's flush either (a) is still running at the stop: run_merge's cancel removes its file (182 MB),
  or (b) finished after the last commit: publish_merges never ran again, close() -> end_merges() drops the done job
  and its file (224 MB). Open reclaims orphans only at retain(), owed until a commit/reclaim/drain.
- Tools: docs/perf/retired-segments-linger/{manifest_dump.cc, loadstate.sh, reproduce.sh, stopdelay.py, w14.sh,
  w14read.py} (+ esprun.py, threadcpu.py, latstamp.c copied from engine-stage-split). Pinned sources and a deps dir
  of symlinks in .scratch/xapiand/retired-segments-linger/{src,deps}.
- Probe 261224-233846-a06044 (w14 on the 224 MB copy, seg-10 kept vs removed): the W thread (W15/W11) burns the same
  CPU per request in both arms (floor 0.148/0.146, and/search 0.427/0.468 ms): the leftover FILE is not W's work.
  seg-10 survives a read-only run (open never reclaims it). The sample missed (server gone after RUNS=10).
- Probe 261224-233847-f64ab6 (reproduce.sh, 10 loads per delay): stop delay 0 -> 10/10 in the 224 MB state (head
  1..9,11,12; seg-10 left; ~229 MB); delay 10 s -> 0/10 (head 3,10,11,12; ~186 MB). The 182 MB state is the merged,
  committed one; the race is the merge's end against the harness's immediate SIGTERM.
- Guard: loadstate also flags a segment id above a live one that no generation named (a merge never committed, the
  cancelled-at-stop case with no file). Draft docs/perf/retired-segments-linger.md (Cause written).
- Probe 261224-234245-604efb (RUNS=100, arms dirty/stripped/merged): the W thread runs only in the first 1.2 s of
  the blocks (0.71-0.78 s CPU in all) in dirty AND stripped, none in merged: one merge of the 11-segment head
  (seg-13 left after the run), spread over the requests by block accounting. After it, reads still pay 11 segments
  (phrase/count reactor 0.210 vs 0.139 ms) since a read-only run never publishes it.
- Evidence round: build-test 261224-234859-722b2a passed; A1 plain delay 0 gave 5/10, so a probe build was added
  (03bea35cf + XAPIAND_PROBE_DEBOUNCE_MS): 10/10 at debounce 60 s, delay 10 s. A2 strict: W only on the eleven-segment
  head, 0.40-0.50 s per pass = the pass's wall.
- Probe 261224-234741-07a12f (sample from listen): W13 stack = work_pool_executor -> schedule lambda -> run_merge
  -> merge_layout -> prospect::inverted_plugin::merge. W14 and Fix sections written.

## Next

1. A2 and its sample rerun on the forced load (a1p d10-1), since the plain run's d0-1 came out merged. Before that,
   the round's evidence reran at the head (probe_build.sh and the patch joined the scripts after the first run):
   A1 261225-005808-f3838e, probe reproducer 261225-005811-b09629, A2 strict 261225-005813-049c09, sample
   261225-005815-762b63, build-test 261225-005819-43c3ad. When they pass, State "ready for review"; the note cites
   the first run's ids and numbers, the rerun's go in the Evidence table.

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
| A1 | docs/perf/retired-segments-linger.md "Cause" (file:line); probe-build reproducer 261225-005811-b09629 (debounce 60 s, delay 10 s: first run 261225-005042-596f92 10/10), plain S 261225-005808-f3838e (delay 0 8/10, delay 10 s 0/10; first run 261224-234912-08b3cb: delay 0 5/10, delay 10 s 0/10) |
| A2 | docs/perf/retired-segments-linger.md "W14": strict 261225-015826-e85d1d on the probe reproducer's forced load (first run 261224-234913-cea605: worker 0.40-0.50 s per pass on the eleven-segment head, none merged), stack sample 261225-015827-f6a2d6 (first 261224-234741-07a12f) |
| A3 | docs/perf/retired-segments-linger.md "Fix": quest merges-settle-at-stop, criteria, open reclaims old directories (yes) |
| A4 | docs/perf/retired-segments-linger/loadstate.sh (+ manifest_dump.cc); exit 1 on every 224 MB load and 0 on every merged one, in 261225-005808-f3838e and 261225-005811-b09629 |

Other jobs examined: 261225-005813-049c09 and 261225-005815-762b63 (A2 and sample at the head on the plain run's
first delay-0 load, which the race made a merged one: three merged arms, an A/A, 0.114-0.454 ms each, no worker;
kept in .scratch/.../a2-aa); probes at earlier commits: 261224-233846-a06044 (first w14 run: stripped costs as dirty; sample
missed), 261224-233847-f64ab6 (reproducer: delay 0 10/10, delay 10 s 0/10), 261224-234245-604efb (three arms, RUNS=100).

## Result

docs/perf/retired-segments-linger.md. The 224 MB state is a merge (seg-1,2,4..9 -> seg-10) that finished after the
last commit and before the harness's immediate SIGTERM: the stop drops the autocommit that would commit it
(src/manager.cc:1596-1601), the shutdown close commits only applied writes (strata catalog_transitions.hh:505-517)
and close()'s end_merges drops the finished job without reclaiming its file (index_merge.hh:410-417). The head keeps
the eleven sources. W14 is that merge rerun after each reopen (never committed by a read-only run), not per-request
work and not the leftover file's. Fix: quest merges-settle-at-stop (strata close/open, harness settle).

## Rulings I made

- The guard also flags a segment id above a live one that no generation named (a merge that never committed), so a
  merge cancelled at the stop (no file left, same slow head) is not read as clean; ids below every live one are
  builds/merges between commits and are not flagged.
- loadstate decodes with strata's own reader (compiled per strata checkout), not a second decoder of the format.
- A1's forcing reproducer is a probe build widening the autocommit race (all four debounce timings from an env),
  since the plain binary's rate moved from 10/10 to 5/10 with the host's load.
- A2's clean arm is the same binary's delay-10 s load (the merge committed), plus a stripped arm (the dirty load
  without its leftover) to separate the file from the head.
