# retired-segments-linger: journal

State: ready for review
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
- Probe 261224-234741-07a12f (sample from listen): W13 stack = work_pool_executor -> schedule lambda -> run_merge
  -> merge_layout -> prospect::inverted_plugin::merge. W14 and Fix sections written.

## Next

1. Evidence once: reproduce.sh --for A1 (light, OUT .scratch/.../a1); w14.sh dirty/stripped/merged on a1's kept
   loads --for A2 (strict, no sample, after A1's job); loadstate/manifest_dump compile is inside A1's job.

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
| <A1> | <from `campaign brief`> |

## Result

<When the round's jobs pass: what changed, its measured effect with numbers and the jobs behind them,
and what it leaves open. Results and how it works go in the docs of the repository it changed
(docs/perf/, docs/mechanisms/, a library's own); name them here. `campaign map` shows this.>

## Rulings I made

<Decisions inside the quest's scope, so the reviewer can check them.>
