# query-fixed-cost: journal

State: waiting on jobs 261224-193614-609c6b 261224-193615-fb99ff 261224-193624-3bf0e1 261224-193625-6f1c97
Quest: .campaign/xapiand/quests/query-fixed-cost.md (the lead's; never edit it)

Keep this current and commit it with the work, so a fresh contributor can continue. `campaign
status` reads State and the first step under Next. State is one of: working, waiting on jobs <ids>,
ready for review, fixing <findings>, blocked on <who>: <what>.

## Doing

One entry (a `-` bullet) per step, newest last; the live part of this journal (State, Next, Evidence,
open findings) stays under about 150 lines: `campaign journal <id> --trim` moves old entries out.

- T1 r1 (2026-12-24): the stage probe. Stamps (CLOCK_MONOTONIC, a mapped array, `XAPIAND_QFC_STAMPS`) at every stage
  boundary of the reply's path, in S and in X alike, joined with latstamp's per-request start (latclient plus the
  start's ns). S's points: probe branch `probe/query-fixed-cost-stamps` at Xapiand:992171d02 (src/qfc_probe.h,
  search_views.cc, handler.cc) plus `probe/http_lib-S.patch` (http_lib's connection loop); X's: `probe/x-probe.patch`
  over v1.0.0-alpha.11 (Xapiand:cfc2a5b80) and its http_lib. Scripts in `.scratch/xapiand/query-fixed-cost/`:
  `qfc_build.sh` (s, sp, xp), `stamp.sh` (load, four arms s/sp/x/xp in four rotated passes), `stamprun.py`,
  `stampread.py`, `latstamp.c`.
- r1 jobs: builds 261224-193614-609c6b (S at 639b81c20), 261224-193615-fb99ff (XP), 261224-193624-3bf0e1 (SP);
  strict stage probe 261224-193625-6f1c97 -> `.scratch/xapiand/query-fixed-cost/r1/stamp/table.md`.

## Next

1. Read r1's stamp job (`stampread.py r1/stamp --gaps`), then write docs/design/query-fixed-cost.md.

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
