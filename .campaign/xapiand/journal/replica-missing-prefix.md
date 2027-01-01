# replica-missing-prefix: journal

State: working
Quest: .campaign/xapiand/quests/replica-missing-prefix.md (the lead's; never edit it)

Keep this current and commit it with the work, so a fresh contributor can continue. `campaign
status` reads State and the first step under Next. State is one of: working, evidence
round at <sha>, waiting on jobs <ids>, ready for review, fixing <findings>, blocked on <who>: <what>.

## Doing

One entry (a `-` bullet) per step, newest last; the live part of this journal (State, Next, Evidence,
open findings) stays under about 150 lines: `campaign journal <id> --trim` moves old entries out.

- A1 (cause). Repro 270101-104111-2733e9 (frozen, 18 rounds beside 4 busy loops, at d9e8aa55f): round 5 of 18
  FAILED, missing [0, 1], the CI shape exactly (94.4 s). Failed root kept at
  ~/.scratch/xapiand/replica-missing-prefix/stop_quorum_frozen.wn9xgc22-105435.
- What its files show: node3/kept/strata/seg-1.sx is byte-identical to node1's (cmp) and holds d0-d19; node3's
  manifest-2 is an install's (node1 and node2 hold manifest-1). node3's seg-1.sx is written 10:54:32 and manifest-2
  10:54:34, but node3's third life was Ready at 10:53:31.24. So node3's replica held no document of kept for ~61 s
  after Ready: the reads of d0 and d1 (30 s each, `landed` retries only 2xx/503) met an empty replica and answered
  404; the install landed at ~10:54:31, and d2-d19 read fine after it. No gap: an empty replica answering reads.
- node3's kept closes with "at most 0 bytes" in all three lives, passing rounds too: it never applies a command
  from the log (it stops before the writes reach it), it only installs. Passing round 4: install in the second
  life (frozen stop), "2 entries applied". Failing round: nothing in the second life, the install ~60 s into the
  third (consensus Timing::snapshot_timeout = 60000, include/consensus/types.h:116).
- Probe 270101-110219-fcd31f (queued): the same run with every /kept/ read at node3 and node{1,2,3}/kept's files
  timestamped (probe.py in the scratch dir), to place the install's start and the 60 s.
- Probe 270101-110219-fcd31f: 18 of 18 passed, but the timestamps show the class in passing rounds: in 4 of the 9
  rounds summarized, node3's first GET /kept/d0 after its restart answered 404 and turned 200 0.03-1.1 s later, at
  the install's rename (ip, is.manifest-1, is.seg-1.sx staged, then manifest-2 and seg-1.sx). `landed` retries a
  404 for 30 s, so the test fails only when the install comes later than 30 s. Rounds 18/18 cleaned by
  keep_failed.py; the summary is in this entry only.
- Probe again 270101-112801-fbaf61 (forced), for a failing round's timeline.

## Next

1. <step>

## Blocked on

<What, and who decides. "Nothing" when nothing.>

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
