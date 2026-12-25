# consensus-make-before-break: journal

State: waiting on jobs 261225-122111-68db6a 261225-122114-8f2008 261225-122125-515fef 261225-122129-041740 261225-122133-8763fd 261225-122136-162c80 261225-122140-ab77f4 (design ready at consensus:3ed15e4; CI running at it)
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
- 2026-12-25 design review CHANGES (Xapiand:3a64221de), lead's ruling in the quest's Decisions.
  F1, F2 fixed by D7: rpc::Lane hands back (`Requeued`) calls a drain proves unprocessed: unqueued
  own calls at this end's drain, inline Calls above the peer's Drain id (request kept in
  `retained` until the peer's first frame or a covering Drain); HostTransport::requeued places them
  on `current` or `pending` under the same RpcCall. F3: per-link receive bound documented
  (host-transport.md); F5: D3 waits only for hellos begun after the held link was made (fixes the
  stream-both crossed-dial failure the wait caused); F6: the lag term dropped, A1 compares against
  a 64 MiB stream outside the rotation. F4 class below.
- Found on the way: rotate replacement dials eagerly only for a rotation (an idle drain or the
  peer's Drain dials only if something waits: rpc_host_test shutdown's drains==1); four mutant
  texts stale (drain-ignored, remove-table-late, remove-keeps-frames by this branch;
  fetch-deadline-io-error already stale on main), fixed; rotate-early-redial and
  wins-while-reading removed (the behavior they seeded is now the design).

## Next

1. Read the jobs and CI at consensus:3ed15e4; fill Evidence from `campaign brief`.
2. Fold in the design re-review's findings, if any.

## F4: one link per lane assumed (class)

Invariant: every per-link callback and lookup is keyed by its Link, never by node alone. Sites,
each with its rule and the test that reaches it:
- `ended()` later link ending first: erases its Later, closes its table (rotate drain-by, groups-*).
- `on_drained` feeds its own link (`drained_out(k, link)`): held-caller (replacement's calls go on).
- `rpc_lane`/`lane_of`/`handle_of`: table by link, call by its Placed{on, handle}: calls, held-*.
- `rpc_ready` feeds every link of the lane (`feed_all`): held-*.
- `drain_by` tick (`expire_rpc`): per retired table: drain-by (rotate_aborted 2).
- `lane_idle`: only `current` with no retired: rpc_host_test hold, idle-race.
- `ended_under`: `peer.closing` set by close_table: rpc_host_test fetch-* cases.
- `waiting`: pending/holds, unchanged: rotate redial.

## Blocked on

Nothing blocking. Q1 settled by the lead's ruling (D7). Open for the lead: Q2 (Control
make-before-break needs a wire signal; recommend no). No hello or wire change (D1).

## Evidence

Jobs prove criteria by their tags (`--for A1`); paste `campaign brief`'s generated table here.
Write the rows of [artifact], [decision] and [manual] criteria (a `path`, a decision id, who
checked what). A row cites only what proves its criterion: every job it names passed at the code,
or is a fails-without result that still holds; a proof job still running stays in its row, where
`land` waits for it. Name the other jobs you examined, failures included, below the table (`campaign brief`
lists failed jobs no journal names), and answer each message by its id (msg-N).

| Criterion | Evidence |
|---|---|
| A1 | 261225-122111-68db6a (rpc, rotate calls, peer-calls, drain-by, held-caller, held-server); fails-without queue-behind-drain consensus:6791562 261225-122125-515fef, uncalled-requeued consensus:8ce1066 261225-122136-162c80, raced-requeued consensus:370b242 261225-122140-ab77f4 |
| A2 | 261225-122111-68db6a; fails-without close-old-at-new consensus:4a5a16b 261225-122129-041740 |
| A3 | 261225-122114-8f2008 (rotate groups-sender, groups-receiver, groups_test rotate-*); fails-without groups-follow-new consensus:7d752c7 261225-122133-8763fd |
| A4 | [artifact] docs/mechanisms/rpc-lane.md "Rotation: make-before-break" (lifecycle, failure rows, checks), host-transport.md "A lane's links", host-connection.md rule 2, at consensus:3ed15e4 |
| A5 | [ci] GitHub CI at consensus:3ed15e4 (macos-arm64, linux-asan-ubsan, linux-tsan), running |

Local, under quiet light, before the jobs: 44 transport tests pass (rotate, rpc, links,
groups rotate-*, rpc_host, graceful, bulk loops); each of the five mutants fails its case.
held-caller p99 6.8-7.6 ms during the rotation against 41-44 ms outside it (the outside stream
shares the echoes' link), held-server 8.3-9.1 ms against 43-59 ms; not_processed 0 at both hosts.

## Result

<When the round's jobs pass: what changed, its measured effect with numbers and the jobs behind them,
and what it leaves open. Results and how it works go in the docs of the repository it changed
(docs/perf/, docs/mechanisms/, a library's own); name them here. `campaign map` shows this.>

## Rulings I made

- R1: the peer's signal is the existing Drain frame (D1); no hello or wire change, so not the owner's.
- R2: Control stays close-then-redial (D5); Q2 to the lead.
- R3: superseded by the lead's ruling (D7): no call a drain proves unprocessed ends not_processed;
  A1 counts every not_processed as a failure.
- R4: withdrawn (F6): A1's bound is twice the p99 outside the rotation, with the same 64 MiB stream.
- R5: a streamed request above the peer's Drain id still ends not_processed (its sent chunks are
  not kept); only inline requests are retained, moved, not copied.
- R6: a host's own drain() ends handed-back calls not_processed (it takes no new call), stop()
  not_connected.
