# consensus-issuer-seconds: journal

State: ready for review (lead, 2026-12-17): A1 626141 passed (fails-without), A2 3f4828, A3 CI 50024674297 green at 008482d.
Quest: .campaign/xapiand/quests/consensus-issuer-seconds.md (the lead's; never edit it)

Keep this current and commit it with the work, so a fresh contributor can continue. `campaign
status` reads State and the first step under Next. State is one of: working, waiting on jobs <ids>,
ready for review, fixing <findings>, blocked on <who>: <what>.

## Doing

One entry (a `-` bullet) per step, newest last; the live part of this journal (State, Next, Evidence,
open findings) stays under about 150 lines: `campaign journal <id> --trim` moves old entries out.

- Quest changed (cert-renewal D1): backdate is min(1 h, valid/12). Code at consensus:af5b530 (supersedes f49d51f's 300 s cap; Issuer seconds + min(1 h, valid/12) backdate; admission_nodes_test `short` case, ctest consensus_transport_admission_nodes_short; mutant `backdate-300` = consensus:17a5aa1, restores the fixed 300 s). Local: short passes (30 s: notBefore 2 s back, renewal +19 s; 1 year: 3600 s back). Note: X509 times are whole seconds, so valid/12 of 30 s is 2 s (not 2.5 s); within the 'at most 2.5 s' bound. Overlap with detent:consensus-compat: none of its files edited by me; only admission_nodes_test.cc (main() case list, new case) and admission_join.h (Issuer) are shared territory. Lead: merge origin/main (consensus-compat) after it lands, rerun evidence at the merged head.

## Next

1. Wait for the A1/A2 jobs (`campaign wait`); the earlier jobs at f49d51f are superseded. After detent:consensus-compat lands on consensus main, merge origin/main and rerun A1/A2 at the merged head (lead's message).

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
| A1 | test 261217-031731-9a5b79 at 008482d; fails-without 261217-014950-626141 at mutant consensus:e75152c (backdate-300, on merged head 008482d); the same test at af5b530's mutant (261217-010459-88abd2) showed FAIL: 30 s notBefore 300 s back, renewal -80 s, year 300 s back |
| A2 | build-test 261217-010505-3f4828, reused by the tool at merged head 008482d (the merge touches none of its files; earlier: 261217-010505-3f4828 passed at af5b530) |
| A3 | CI 50024674297 green at consensus:008482d |

## Result

<When the round's jobs pass: what changed, its measured effect with numbers and the jobs behind them,
and what it leaves open. Results and how it works go in the docs of the repository it changed
(docs/perf/, docs/mechanisms/, a library's own); name them here. `campaign map` shows this.>

## Rulings I made

- CMakeLists.txt (outside the file set): one word, `short`, added to the admission_nodes ctest case list; the new test cannot run without it.
- detent:consensus-compat landed on main; merged origin/main at 008482d (clean, no conflicts), evidence rerun there.
- Test is a case of admission_nodes_test (`short`, one policy), not a new file: it needs the CA fixture and Loop/run helpers there.
- Backdate valid/12 is integer seconds (30 s -> 2 s), within the 2.5 s bound; below 12 s it is 0.
