# retired-segments-linger: journal

State: working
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

## Next

1. Probe jobs: w14.sh with sample on the 224 MB copy (dirty = seg-10 kept, clean = none); reproduce.sh delays 0,10.
2. Read the cause at file:line; write docs/perf/retired-segments-linger.md; queue evidence once.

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
