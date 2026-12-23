# cert-ca-replace: journal

State: ready for review
Quest: .campaign/xapiand/quests/cert-ca-replace.md (the lead's; never edit it)

Keep this current and commit it with the work, so a fresh contributor can continue. `campaign
status` reads State and the first step under Next. State is one of: working, waiting on jobs <ids>,
ready for review, fixing <findings>, blocked on <who>: <what>.

## Doing

One entry (a `-` bullet) per step, newest last; the live part of this journal (State, Next, Evidence,
open findings) stays under about 150 lines: `campaign journal <id> --trim` moves old entries out.

- Design round (assignment: design, lens `design`): docs/design/ca-replace.md, read at Xapiand f07f19a5c, consensus bc89f1a, reactor 886131b. No code, no jobs.

## Next

1. The lead runs the design review of docs/design/ca-replace.md; fold its findings by id.
2. After it passes: consensus D6 and D9 on a consensus branch, then the measurement and model (first steps 2), then D2-D13 here.

## Blocked on

Nothing for this round. Q1-Q7 in docs/design/ca-replace.md are the owner's, each with a recommended answer; Q1 (consensus drain contract) also touches consensus's shared-library owners.

## Evidence

Jobs prove criteria by their tags (`--for A1`); paste `campaign brief`'s generated table here.
Write the rows of [artifact], [decision] and [manual] criteria (a `path`, a decision id, who
checked what). A row cites only what proves its criterion: every job it names passed at the code,
or is a fails-without result that still holds; a proof job still running stays in its row, where
`land` waits for it. Name the other jobs you examined, failures included, below the table (`campaign brief`
lists failed jobs no journal names), and answer each message by its id (msg-N).

| Criterion | Evidence |
|---|---|
| A1 | <no evidence yet: design round> |
| A2 | <no evidence yet: design round> |
| A3 | <no evidence yet: design round> |
| A4 | <docs/mechanisms/ca-replace.md, written with the code> |

## Result

Design round: docs/design/ca-replace.md (D1-D13, kill-point table, failure rows, tests, file set, Q1-Q7). No measurement made.

## Rulings I made

- Four steps (settled, trusting, resigning, settled) instead of M8's five: trust before signing makes A1 hold by construction (D1).
- Per-node progress from keepalives (trusts, signed), not recorded in the root (D1, D4).
- PEM everywhere in Xapiand (record, directory, ca.pem); DER only in consensus's offer (D2, D3, D5).
- The down-node rejoin runs inside the Renewal at start, not in resolve_identity (D10).
- File set widens beyond the quest's current globs (see the design's file set): the lead sets it.
- Session: a subagent of the lead, not a session titled `xapiand · contributor cert-ca-replace`.
