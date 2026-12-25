# consensus-make-before-break: journal

State: design ready at consensus:6fb4bbf
Quest: .campaign/xapiand/quests/consensus-make-before-break.md (the lead's; never edit it)

Keep this current and commit it with the work, so a fresh contributor can continue. `campaign
status` reads State and the first step under Next. State is one of: working, waiting on jobs <ids>,
ready for review, fixing <findings>, blocked on <who>: <what>.

## Doing

One entry (a `-` bullet) per step, newest last; the live part of this journal (State, Next, Evidence,
open findings) stays under about 150 lines: `campaign journal <id> --trim` moves old entries out.

- 2026-12-25 design: docs/mechanisms/rpc-lane.md "Rotation: make-before-break" (D1-D7, lifecycle,
  failure rows, checks, Q1-Q2), host-transport.md "A lane's links", host-connection.md rule 2, at
  consensus:6fb4bbf (pushed). Switch rule: a drained Bulk link stops counting at both ends (this
  end's Drain or the peer's), new calls go to the replacement once its hellos complete; groups'
  frames switch at the old link's end, a group frame read on a replacement waits for it.
- Building ahead (step 2): Links supersede + D3 wait; HostTransport tables per link, group link and
  later links; rotate_test A1-A3 cases and mutants.

## Next

1. Build Links (supersede, retired links per slot, D3 wait in adopt, wins without read-out) and
   HostTransport (current/retired tables, group link + later links with waiting frames).
2. rotate_test held-caller, held-server, groups; mutants queue-behind-drain, close-old-at-new,
   groups-follow-new; update calls C2 and the old rotate mutants.
3. Commit, push, submit A1-A3 jobs with --for and --fails-without.

## Blocked on

Nothing blocking. Design review (lens design) on consensus:6fb4bbf. Open for the lead: Q1 (re-place
a Drain-raced call; recommend no), Q2 (Control make-before-break needs a wire signal; recommend no).
The peer acts on the existing Drain (D1): no hello or wire change, so not stopped for the owner.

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

- R1: the peer's signal is the existing Drain frame (D1); no hello or wire change, so not the owner's.
- R2: Control stays close-then-redial (D5); Q2 to the lead.
- R3: D7 race calls end not_processed as today; A1's test asks them once more and counts them (Q1).
- R4: A1's p99 bound adds the host's measured lag, as rpc_host_test's timing cases do.
