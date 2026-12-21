# query-floor-wiki: journal

State: working (A1 profile p1, job 261221-130004-163c61)
Quest: .campaign/xapiand/quests/query-floor-wiki.md (the lead's; never edit it)

Keep this current and commit it with the work, so a fresh contributor can continue. `campaign
status` reads State and the first step under Next. State is one of: working, waiting on jobs <ids>,
ready for review, fixing <findings>, blocked on <who>: <what>.

## Doing

One entry (a `-` bullet) per step, newest last; the live part of this journal (State, Next, Evidence,
open findings) stays under about 150 lines: `campaign journal <id> --trim` moves old entries out.

- Setup: scratch `/Users/kronuz/code/Kronuz/Xapiand/.scratch/xapiand/query-floor-wiki` ($W): bin/ holds S-444ba0a3d
  (fix 2), S-b8ba49455 (the bump) and X, copied from query-floor's scratch; q/ holds C-wiki's term+and (80) and phrase
  (26) subsets of `wiki.kept.jsonl`. `profwiki.sh OUT QUERIES ROLE BIN [RUNS]` loads C-wiki 50k and samples the server
  25 s over RUNS passes (speed-floor's driver Xapiand:37f4fec42, harness Xapiand:ec4e6d937, refs SF and CH, port 18997);
  `profpair.sh OUTDIR QUERIES NAME=ROLE:BIN ...` runs several arms in one job.
- Master's src/, CMakeLists.txt and cmake/ equal the bump's (Xapiand:b8ba49455; master differs in tests only), so the
  bump binary is current master's code.
- The bump arm holds more than the pins: Xapiand:3ecd513b2 merged master (src: `_boost`, sort `icase`, id ranges in
  search_views.cc, cluster naming; url_parser def41f8 -> fcf2dc3) beside prospect eef601d -> 4e676ab, termdict
  d7f5954 -> 3f13708, automata a289a07.
- p1 (261221-130004-163c61, strict): `sample` of term+and on base, new and X.

## Next

1. Read p1's profiles: diff the query thread's self time base vs new; name the function and repository (A1).
2. Request-path shares S vs X per class (A2).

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
