# indexing-allocations: journal

State: ready for review
Quest: .campaign/xapiand/quests/indexing-allocations.md (the lead's; never edit it)

Keep this current and commit it with the work, so a fresh contributor can continue. `campaign
status` reads State and the first step under Next. State is one of: working, waiting on jobs <ids>,
ready for review, fixing <findings>, blocked on <who>: <what>.

## Doing

One entry (a `-` bullet) per step, newest last; the live part of this journal (State, Next, Evidence,
open findings) stays under about 150 lines: `campaign journal <id> --trim` moves old entries out.

- Design step (strong, high): docs/design/indexing-allocations.md. Full by-layer count at the A3 baseline
  (Xapiand:fda5726eb) queued as job 261223-142415-3b03b8 (probe, .scratch/xapiand/indexing-allocations/:
  counts_all.sh, sites_all.py classify every count_interpose site, not the top 60).
- Job 261223-142415-3b03b8 done: 306.3 / 438.5 per document (merges vary by run: 28.6 vs 14.2 on C-logs); layers in
  the design's table (reclassified on the job's binary with the fixed layer order). Design written: class = every
  layer owns a per-document copy (node per element, grown from empty, copy at hand-off); mechanism = four scopes
  (batch region, thread scratch, entry views, write buffer) and flat structures; steps S0-S6 reach about 29 / 46.

## Next

1. Design review (lens `design`) of docs/design/indexing-allocations.md; then the lead files the msgpack (S1) and
   prospect/strata (S4, S6) quests and the Xapiand steps (S2, S3, S5) after indexing-throughput lands.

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
| A3 | not yet: the design step proves nothing; A3's counting job runs at the landed head (design, "Proof of A3") |

## Rulings I made

- The layer table uses job 261223-142415-3b03b8 (every site) beside the base run 261223-114700-822810 (top 60);
  merges are counted in A3 as written, raised as Q3.

## Result

<When the round's jobs pass: what changed, its measured effect with numbers and the jobs behind them,
and what it leaves open. Results and how it works go in the docs of the repository it changed
(docs/perf/, docs/mechanisms/, a library's own); name them here. `campaign map` shows this.>

## Rulings I made

<Decisions inside the quest's scope, so the reviewer can check them.>
