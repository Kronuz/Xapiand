# consensus-make-before-break: journal

State: ready for review at 9093b493aa01aa1711da33f27f4e79b75975088a (lead 2026-12-25: design and correctness accepted; jobs a799fd, ae348b, 4cb5de passed; waits only on CI run 51839690765, its macOS x86_64 job rerun after the runner lost communication)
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

- 2026-12-25 round 2 CHANGES (F7, F8; F3 open), second fix round on the class "a call fails
  because of a rotation". Lifecycle table first (rpc-lane.md "A call at each event",
  consensus:01965fe): six call states x five events, each cell with file:line. Two cells ended a
  re-placeable call not_processed: a streamed Call above the peer's Drain (F7) and an unsent call
  whose link ends (link loss). Fixed: consensus:438c178 (F7: `retained` keeps every Call's chunk,
  hand-back carries `total`), consensus:d9f0fe7 (Lane::close hands back unsent calls; Placed keeps
  a fetch's `again`, closing N1; ended_under's `closing` branch removed). F8 consensus:47a3f3a,
  F3 consensus:e2f9c1c (groups-window), docs consensus:ed94b96.

- 2026-12-25 correctness review CHANGES (C1 blocking; C2-C6 not). C1 fixed at consensus:9093b49
  (rule D8, rpc-lane.md): a call's second hand-back by a peer's Drain that read none of this end's
  Calls (Drain id 0) ends not_processed. rpc::Lane marks such a hand-back (`Requeued::unread`),
  `Placed::unread` remembers the first. Test rpc_host_test peer-shutdown: not_processed in 8-9 ms,
  2 links, requeued 1 (3/3 local). Mutant peer-drain-unbounded consensus:35c4293: timed_out at
  3000 ms, 713 links, FAILED (local). Targeted local run: 34 tests pass (rpc, rpc_host
  calls/hold/idle-race/shutdown/peer-shutdown/fetch/stop-drain/bulk-loops, rotate_*, groups
  rotate-*, graceful).

## Next

1. Read the round-5 jobs at consensus:9093b49 (A1 A2 a799fd, A3 ae348b, mutant peer-drain-unbounded
   4cb5de, prefix 261225-1355) and GitHub CI; fill Evidence from `campaign brief`.
2. The lead re-checks C1 (`campaign accept ... --confirm C1=<suite job>`).

## Review findings (correctness, round 5)

- C1 fixed (above). Class "a hand-back is placed again only where it can run"; sites: the peer's
  Drain (bounded by D8, peer-shutdown), this end's drain (does not repeat: this end never drains
  its own replacement except by a second rotation, D6; rotate held-*/calls), a link's end (each
  redial spaced by `redial` after a failed or lost dial; closed-requeued, fetch-waiting).
- C4 second half taken: a hand-back with no Placed entry ends not_processed instead of dropping
  its done (unreachable by reading; no test can reach it).
- Follow-up, not taken: C2 (dial in requeued's pending branch: pump inside a Lane callback would
  re-enter feed; needs a posted pump and a race test), C3 (name or charge `retained`'s bound),
  C4 first half (key the lookup by table and handle), C5 (carry `extended` across a hand-back:
  Requeued, Pending and Lane::call change), C6 (await_superseded's own handshake period), N5
  (fetch table first row).

## Round 3 findings

- F7 fixed: rpc_test raced-requeued (streamed half handed back, chunk byte-equal, total 1000);
  rotate peer-calls: 4 x 1 MiB streamed echoes ok, byte-equal, requeued 20 of 20. Mutant
  raced-streamed-requeued: rpc and peer-calls FAIL locally.
- Link loss (sweep): rpc_test closed-requeued; rpc_host fetch-waiting now asked again 1,
  requeued 1. Mutant closed-requeued: both FAIL locally (second fetch try_again).
- F8 fixed: rotate-held hook holds node 3's pre-rotate Bulk connections until its replacement is
  established (count taken before the reload) + 200 ms, cap 2 s; 10/10 pass (replacement up at
  5-16 ms, released 205-223 ms); groups-follow-new 3/3 FAIL (refused 2-3, a frame lost).
- F3 added: rotate groups-window: two 4 MiB windows read (512 frames) with host 2's group loop
  held, overrun 0, 521 delivered in order; mutant arriving-kept FAIL (overrun 17).
- Class "a call fails because of a rotation", sites (each with its test): this end's drain
  (uncalled-requeued), peer's Drain inline (raced-requeued), peer's Drain streamed
  (raced-streamed-requeued), link loss unsent (closed-requeued). Remaining not_processed: host
  drain() (cannot: no link is taken; rpc_host drain-mid-send), Lane::call on a draining table
  (unreachable from the transport; rpc drain). Not in the class, named: a Call still in the
  table's queue at link loss ends connection_aborted (the table cannot tell unsent from written).
- Class "A3 evidence models the old design" (F8): the only hook keyed to the old redial hello was
  rotate-held; rotate_test hooks were written for this design.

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
| A1 | 261225-131225-7f1431 (rpc, rpc_host fetch, rotate calls, peer-calls, drain-by, held-caller, held-server); fails-without queue-behind-drain consensus:6791562 261225-122125-515fef, raced-streamed-requeued 261225-131231-b5e2ec, closed-requeued 261225-131235-20a9a4, uncalled-requeued 261225-131238-3a32e4, raced-requeued 261225-131241-8976c7 |
| A2 | 261225-131225-7f1431; fails-without close-old-at-new consensus:4a5a16b 261225-122129-041740 |
| A3 | 261225-131228-440d7d (rotate groups-sender, -receiver, -window, groups_test rotate-* x3); fails-without arriving-kept 261225-131244-499766, groups-follow-new (groups-*, rotate-held) 261225-131247-beb2bb |
| A4 | [artifact] docs/mechanisms/rpc-lane.md "Rotation: make-before-break" (lifecycle, "A call at each event", failure rows, checks), host-transport.md "A lane's links", host-connection.md rule 2, at consensus:ed94b96 |
| A5 | [ci] GitHub CI at consensus:ed94b96 (macos-arm64, linux-asan-ubsan, linux-tsan), running |

Examined, at consensus:3ed15e4: 261225-122114-8f2008 (A3) failed, rotate-held 3 of 5 (F8, fixed
at consensus:47a3f3a); the reviewer's 261225-123506-c0ab2f (rotate-held x4) failed 2 of 4, the
same cause. Superseded fails-without at 3ed15e4 whose code changed: 162c80, ab77f4.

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
- R5: withdrawn (F7): its premise was false; every Call's chunk is retained, moved, not copied.
- R6: a host's own drain() ends handed-back calls not_processed (it takes no new call), stop()
  and remove_node not_connected.
- R7: link loss hands back a call whose Call never queued, like a drain (one rule: no byte left,
  the transport places it again); a fetch's uncalled call is placed again, not asked again, so
  fetch-waiting counts asked again 1, requeued 1. Its mutant fetch-waiting-not-asked-again is
  replaced by closed-requeued (rpc_mutants.py).
- R9 (C1): the bound counts only a peer's Drain naming no Call (id 0), not every peer hand-back,
  so stream-both's crossed old link then moved replacement still re-places; two links at most at
  a draining peer (the first empty Drain cannot be told from a moved replacement's without a wire
  change).
- R8: F8's hold is bounded at 2 s, under the 3 s snapshot_timeout, and keyed to connections
  handshaken before the arming, not to a hello.
