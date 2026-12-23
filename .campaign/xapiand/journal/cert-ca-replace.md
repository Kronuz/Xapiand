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
- Design revision 1 (answers review round 1, CHANGES at d0d04c164): note revision 2 closes D1-D6, folds Q1-Q7, answers N1-N10. No code, no jobs; claims by reading, file:line cited.

## Next

1. The lead re-runs the design review of docs/design/ca-replace.md revision 2 (lens `design`).
2. After it passes: the lead opens the consensus quest (note section "Consensus quest", proposed id consensus-rotate); then the renewal-rate measurement and kill-point model (first steps 2); then D2-D13 here.

## Blocked on

Nothing for this round. Open for the owner, each with the default the note takes: Q8 (N9, persist then load), Q9 (N1, derived step). The lead: open the consensus quest (lands first) and widen this quest's file set to the note's list.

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

## Review round 1 (design, CHANGES at d0d04c164): answers

| Finding | How it closed (docs/design/ca-replace.md, revision 2) |
|---|---|
| D1 | D1: `trusting` waits for every non-retired member, down included, until `ca_since` + 10 min; "A member behind at a deadline" table names each outcome; test A2 `blip` (W 0 by switch) with mutant "guard on up nodes" |
| D2 | D9 uses the rpc lane's Drain (rpc.h:462-470, :851-868; host_transport.h:1146-1148, :1477-1481); "Consensus quest": `reload(tls, Reload{rotate, drain_by, applied})`, Bulk start_drain without loop.draining, Control graceful close, handshakes in flight rotated by count; bound drain_deadline 5 s default, Xapiand 30 s (write_route.cc:540); criteria C1-C10 |
| D3 | D8: one Renewal invariant (step resigning/settled and leaf not under signer => due in [0, W), at once when settled), replacing per-event rows; test A2 `late-save` with mutant "arm at R" |
| D4 | D7: bundle source order applied directory, else saved ca.pem (+ token's CA at an exchange), else the offer; test A3 `cold` with mutant "bundle from joined.ca" |
| D5 | D11 `cluster ca --local` (loaded state); every cluster test's pair check (j's leaf issuer pin in i's bundle, every ordered pair of up nodes, 100 ms) and Links `unverified` 0 before settle |
| D6 | "Renewal rate at the root leader": N 1k/10k/100k, K 8-64, Linux and macOS under quiet strict; W = max(10 s, members x 2 / r100k); prepare_admit scan (membership_root.cc:196-208) and the index rule; `resigning` deadline from last progress |
| Q1-Q7 | folded: D9, D12, D1, D2 + landing order, D11, measurement, D13 ("Owner rulings") |
| N1-N10 | "Notes": N4 `ca.key` erased before the first ca.pem rewrite (D5); N10 A3 `partition-K3`/`-K5`; N1 derived step (Q9); N9 kept (Q8) |

## Result

Design round: docs/design/ca-replace.md revision 2 (D1-D13, the Renewal invariant, the renewal-rate measurement plan, the consensus quest brief, kill points, failure rows, tests, file set, Q8-Q9). No measurement made.

## Rulings I made

- Four steps (settled, trusting, resigning, settled) instead of M8's five: trust before signing makes A1 hold by construction (D1).
- Per-node progress from keepalives (trusts, signed), not recorded in the root (D1, D4).
- PEM everywhere in Xapiand (record, directory, ca.pem); DER only in consensus's offer (D2, D3, D5).
- The down-node rejoin runs inside the Renewal at start, not in resolve_identity (D10).
- File set widens beyond the quest's current globs (see the design's file set): the lead sets it.
- The record's step is derived from the CAs and keys (N1), not a byte; the directory still carries it explicitly since keys never leave the root. Owner may overrule (Q9).
- Rotation's drain bound raised to 30 s for Xapiand (write deadlines grow 1 s/MiB, write_route.cc:540); consensus's default stays drain_deadline 5 s.
- The rotating drain frees the link's slot at Drain (make-before-break), so queued calls wait one dial, not the slowest started call.
- The consensus quest also carries D6 (join over a pin set): one pin bump. The lead may split it.
- Session: a subagent of the lead, not a session titled `xapiand · contributor cert-ca-replace`.
