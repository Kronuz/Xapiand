# consensus-make-before-break review: design

Commit: 6fb4bbf311fc725aeba1e052b575481a2d54abee
Verdict: CHANGES
Date: 2026-12-25

APPROVE: lands as is, at this commit's code, with no blocking finding. CHANGES: lands once each
blocking finding's fix and its test pass the suite at the fixed commit; with only nits, an APPROVE.
REJECT: the approach is wrong; the quest is re-planned.

## Evidence I relied on

None: the quest has no job at this head (`campaign status`: A1-A4 no row; CI running). The review
reads the design (`git diff origin/main..6fb4bbf`: rpc-lane.md "Rotation: make-before-break",
host-transport.md "A lane's links", host-connection.md rule 2) against the code at 6fb4bbf,
exported to `.scratch/xapiand/review-consensus-mbb-design/src` (the worktree carries uncommitted
implementation in host_transport.h and links.h; none of it was reviewed). Line numbers below are
at 6fb4bbf.

## What I checked myself

- Probe F1, `.scratch/xapiand/review-consensus-mbb-design/run_uncalled_at_drain.sh [consensus src]`
  (one TU over rpc.h; run under `quiet light` against the 6fb4bbf export; output in
  `out/f1-at-6fb4bbf.txt`): four full Call frames fill `queue_bytes`, a 16-byte call waits for
  room (not yet on the wire), `Lane::drain()` ends it `not_processed` at once. Prints
  `PROBE F1: ... yes (finding holds)`.
- The five named risks, by reading:
  1. Ordering. Groups are pinned to the lane's group link at the send side (`feed`/`put`,
     host_transport.h:1150-1215, today `lane.link`) and at the receive side (`arrived`,
     host_transport.h:1385, today's `lane.link != &link` refusal becomes D4's wait). The D4 argument
     holds for both close orders and for the `drain_by` abort: a sender moves its groups only
     after its old link ended (both close_notify, or a failure), and a receiver delivers a later
     link's group frames only after its own old link ended, which is after every frame the
     sender put there. Generations bump only at promotion, so no stale batch reaches a group loop.
     A call lives on one table for its life ("each call naming its table"); the only re-place is
     a fetch's one ask-again. No double send. Pinned: yes, at the two sites above.
  2. Switch point. New calls go to `current`, else `pending`; `current` is set at the
     replacement's hellos (open_rpc's hand-off, host_transport.h:1634-1660, minus its
     `close_rpc`). The one window where a call lands on a link that is closing is the peer's side
     before it reads the Drain (F2). The rotating side's own calls not yet on the wire at the
     drain fail (F1). A replacement that fails to dial: `pending` redials every `redial` to its
     deadlines, as today; no fallback (rule 10). Correct as written.
  3. Both ends rotating. Both supersede, so neither acceptor waits (D3) and rule 3 picks one
     dial. With skew, the replacement accepted before the later end's rotation moves at once and
     a third link follows; Since.rotation stamps the accept's start, so the third never moves. At
     most two replacements per rotation pair, no deadlock: D3's wait ends at the acceptor's own
     supersede. The not_processed race (F2) runs both ways in this case.
  4. Wire and peer. No hello field, frame or lane rule changes; the peer's acceptor behavior
     changes (D2, D3, D4), and the mixed-build row (break-before-make against an old peer)
     follows from links.h:509-518 at the old build. No owner decision is needed.
  5. Lifetime. `Links::run` owns the `shared_ptr<Link>` until its connection ends
     (links.h:560-571), `live_` keeps retired links in `stop()`'s reach, and the design names
     `remove` and `reload` for retired links. The raw `const Link *` and `&link` captures in
     HostTransport are the risk (F4). rpc::Lane wakes are guarded by `alive_` (rpc.h:669).

## Findings

| ID | Blocking | Kind | Introduced | Finding | Evidence | Fix | Class | Regression |
|---|---|---|---|---|---|---|---|---|
| F1 | yes | defect | this branch | The rotating end's own calls placed before the rotation that are not yet on the wire (waiting for `calling` credit, `outgoing` bytes, or room behind a stream's queued frames) end `not_processed` at the drain. The design keeps this and says only that "the old link keeps the calls it started". The design's A1 check then re-asks a `not_processed` call and passes. The quest's A1 says none refused. Under a 64 MiB stream the table's queue is four chunks (rpc.h:330), so a short echo placed just before the rotation is likely roomless. | Probe F1 (above); rpc.h:462-468 (`drain` runs `not_processed(~0)`), rpc.h:860-866 (`!c.called` ends), rpc.h:705-709 (roomless) | The drained table hands its uncalled own calls (request still in `out.pending`, no byte sent, so no copy and no double send) to `current`, or to `pending` with none. Say so in the lifecycle's "this end drains" cell. Test: in `held-caller`, an echo placed while the stream fills the queue, then a rotation, ends `ok` with no re-ask; A1 asserts zero `not_processed` among this end's calls. Mutant: end them `not_processed` (today's). | a call fails because of a rotation | |
| F2 | yes | gap | this branch | The peer-side Drain race (D7) is left open (Q1, recommended (a)). The A1 check re-asks it and passes. The window is the Drain's transit on the old link, which D3 itself bounds by its queue plus the socket buffers of a stream. During that window every call the peer places to the rotating host ends `not_processed`. Xapiand's keepalive does not retry: one failed keepalive runs `missed()`, which runs `set_leader(0)` and `hints_.gone(leader)`. That is a node judged gone for a rotation, against the outcome, and cert-ca-replace's A1 will check exactly that. "Rare" is argued, not measured. | rotate_test `peer-calls` C3 (today's count of these); membership_node.cc:602-622, 708-716; node.cc:214-220; rpc.h:794-795, 851-857 | Settle Q1 in the design with one of: (b) the transport re-places a peer-raced inline call on the replacement, keeping the call's inline request (moved into the call record, not copied) until the peer's first frame for it or a Drain id at or above it; (a) keep `not_processed`, make every short-deadline consumer (keepalive, root ask, forward) re-ask once, and name that cross-quest change; or (c) a lane-rule change, which is the owner's call. Whichever is chosen, A1 counts `not_processed` per host and asserts what the choice promises (0 for (b)), not a silent re-ask. | a call fails because of a rotation | |
| F3 | no | gap | this branch | The receive bound for frames waiting on a later link is ambiguous. "The receive bound are the group link's", while waiting frames are "counted against the receive bound". If one `arriving` table serves both links, a group holding a full window still arriving on the old link plus a fresh window on the replacement (credit resets there) passes `window` and aborts the link (`overrun`, host_transport.h:1398-1401). Promotion's "go through the receive path" could also count them twice. | host_transport.h:848, 1391-1405; rpc-lane.md D4; host-transport.md "A lane's links" | Say each later link keeps its own bound, moved (not re-counted) at promotion. Add an A3 case with one group's full data window on each link across the switch: `overrun` 0. | receive bound per link | |
| F4 | no | gap | this branch | Sites that assume one link per lane are not all listed in "First steps". `ended()` returns early when `lane.link != &link` (host_transport.h:1297), which would leave a later link's table and pointers dangling past its `Link`'s destruction. `on_drained` feeds `lane.link`, not its own link (1252-1256), which would stall a replacement's calls. `rpc_lane`/`lane_of` (1550-1560), `rpc_ready` (1866), the `drain_by` tick (1949-1953), `lane_idle` (1680-1681), `ended_under`'s `!lane` (1727-1733) and `waiting` (1127-1139) are the rest. | file:lines listed | List them in the journal as the class's sites, each with its rule and a test; key every callback by its link, not by node. | one link per lane assumed | |
| F5 | no | nit | this branch | D3 says crossed dials are "the only other hello that meets such a held link". A restarted peer whose old link is not yet dead, or whose boot check passes, also meets it. The wait is benign there (it accepts once the old link ends), but the sentence is wrong. | rpc-lane.md D3; links.h:521-532 | Name those cases, or drop "only". | D3 wait scope | |
| F6 | no | nit | this branch | The A1 bound "within twice the p99 before plus the host's lag" adds a term the quest's A1 lacks. | rpc-lane.md Checks; quest A1 | The lead accepts it in the quest file, or the check drops it. | criterion wording | |

## Not run

- No implementation exists at this commit, so nothing ran beyond the rpc.h probe for F1. F2's
  window was not measured. The fix round should report the A1 cases' `not_processed` counts per
  host, with the stream held at either end.
- I did not review the worktree's uncommitted host_transport.h, links.h or rotate_test.cc changes.
- Control's close-then-redial (D5) was read, not timed. It is today's behavior, and Raft
  resends.

## Round 2

Commit: 3ed15e4bd1ec7192c96bf4eb1a7aa34805d3370b
Verdict: CHANGES
Date: 2026-12-25

### Evidence I relied on

Jobs at consensus:3ed15e4 (logs under `~/.scratch/campaign/jobs/<id>/a1/log`): 261225-122111-68db6a
passed (rpc, rotate calls, peer-calls, drain-by, held-caller, held-server: A1, A2). Mutants
515fef (queue-behind-drain), 041740 (close-old-at-new), 8763fd (groups-follow-new), 162c80
(uncalled-requeued) and ab77f4 (raced-requeued) each failed their case (exit 8), as fails-without
results. 261225-122114-8f2008 (A3) FAILED: `groups_rotate-held` aborted (F8). CI at the head was
still running; not read.

### What I checked myself

- Probe R5, `.scratch/xapiand/review-consensus-make-before-break-design/run_streamed_raced.sh`
  (one TU over rpc.h, `quiet light`, output `out/r5-at-3ed15e4.txt`): a streamed Call (total
  1 MiB, first chunk 64 KiB) and an inline Call cross the peer's Drain. The caller sent 2 frames
  (the two Calls) and `sendable` is 0, so nothing beyond the Call's first chunk ever left. The
  inline call is handed back, the streamed one ends `not_processed`; the same streamed call
  unqueued at this end's own drain is handed back whole with its `total`. Prints `PROBE R5: ...
  yes (finding holds)` (F7).
- Probe F8, job 261225-123506-c0ab2f (`rotate_held_repeat.sh`, rotate-held four times at the
  head): failed 2 of 4, each failure `transfers timed out 1 ... reads held yes, hello settled no`;
  with 8f2008, 3 of 5.
- The five questions, by reading at 3ed15e4:
  1. F1/F2 for unary calls: closed. Every own call a drain proves unprocessed goes through
     `not_processed` (rpc.h:887-899): unqueued ones always have one pending chunk (a call sends
     nothing past its Call without credit), queued inline ones keep `retained` (rpc.h:792-793),
     reset only by a frame for that call (rpc.h:592) or a covering Drain (rpc.h:878-880), and a
     peer frame for a call implies its id is at or under the peer's Drain. `requeued`
     (host_transport.h:1816-1832) lands on `current` only if it is not draining, else `pending`;
     at both call sites the old table is already draining (start_drain retires first,
     host_transport.h:1850-1851; `rpc_arrived`'s receive sets `peer_drained_` before the hand
     back), so a call is never re-placed on its own drained table (rpc.h:393). The only unary
     `not_processed` left is this host's own `drain()` (R6, host_transport.h:1824, and `place`,
     1741-1744), which is not a rotation. Streamed calls: F7.
  2. R5: Xapiand streams on Bulk whenever a request passes one chunk: `Client::call` splits any
     stream over 64 KiB (src/cluster/rpc.cc:366-382), so a buffered forward with a body over about
     64 KiB (`RpcWritePeers::forward`, write_route.cc:479) and every `forward_stream` of an HTTP
     body stream (search_views.cc:1078-1080, write_route.cc:543) are streamed calls. One raced at
     the non-rotating node ends `not_processed`; `route_stream` answers it 503 with retry-after
     (write_route.cc:461-464), and `route_write` tries an untried replica, whose `not_leader`
     names the leader already tried, then 503 (write_route.cc:316-334). cert-ca-replace's
     `rotate-stall` would not see it: its load is small JSON writes (inline, test_ca_replace.py:248)
     and its 64 MiB stream starts before the rotation. Its A1 outcome ("writes ... never refused
     during it") does fail on it for a large write in the Drain's transit window. Not rare enough
     to accept: the window is the Drain's trip behind the old connection's queue and socket
     buffers, every rotation, every peer, and the reason given for it (sent chunks are not kept)
     does not hold (probe R5). F7.
  3. Q2: no short-deadline Xapiand call rides Control. `HostTransport::call` places every RPC on
     the Bulk lane (host_transport.h:618-624, `rpc_lane` only for Bulk, 2091), and Xapiand's
     keepalive (membership_node.cc:609), root asks (shard_map.cc:435, 1015) and forwards all go
     through `Client::call`. Control carries group frames only; its graceful close starts
     `confirm` (dead_after 5 s) and the redial clears it (host_transport.h:1396-1406), so a
     rotation reports no node gone. D14's failure (keepalives queued behind the drain, then the
     node judged down by keepalive silence, membership_liveness.cc:42) no longer arises:
     keepalives ride Bulk and take the replacement once its hellos complete, and a raced one is
     handed back. Keeping Control close-then-redial is sound.
  4. The group-frame wait: no deadlock and no reorder. A sender moves its groups only when its old
     link ended (both close_notify, or a failure), so frames wait on a replacement only at an end
     that already sent its own close_notify (its table drained, or aborted at `drain_by`) and owes
     nothing on the old link; what it waits for is the peer's close_notify, written on the old link
     before any frame on the replacement, and its reads of the old link depend on no frame of the
     replacement. A peer's abort ends the old link here by its failure, at worst at `dead_after`.
     `promote` replays the waiting frames through `arrived` in order before any later read posts
     (host_transport.h:1414-1424). The per-link bound is in code (`Later::held`,
     host_transport.h:848-852, 1527-1556).
  5. F5: correct both ways. Only an accepted hello waits (links.h:378-379), and only on a counting
     Bulk link with the lane made before that connection began (links.h:589-602): the rotating
     end's replacement at the peer waits for the Drain; a crossed dial (began before the link it
     meets) is refused at once; the rotating end never waits, its old link being superseded at
     `start_drain`. A dial the peer makes for handed-back calls (host_transport.h:2100-2101) that
     reaches the rotating end after its replacement is made waits the full 5 s on that
     replacement and is then refused: benign, a lingering connection (N3).

### Findings

| ID | Blocking | Kind | Introduced | Finding | Evidence | Fix | Class | Regression |
|---|---|---|---|---|---|---|---|---|
| F1 | no | defect | this branch | Closed: unqueued own calls are handed back and re-placed. | rpc_test uncalled-requeued in 68db6a; mutant 162c80 | - | a call fails because of a rotation | |
| F2 | no | gap | this branch | Closed for inline calls (D7, `retained`); the streamed remainder is F7. | rpc_test raced-requeued, rotate peer-calls in 68db6a; mutant ab77f4 | - | a call fails because of a rotation | |
| F3 | no | gap | this branch | The text and the code keep a bound per link, but the A3 case F3 asked for (one group's full data window on each link across the switch, `overrun` 0) is not there: groups-sender/receiver keep at most two frames in flight and do not check `overrun`. | rotate_test.cc:560; host_transport.h:1547-1550 | Add that case, or `overrun` 0 at a full window to groups-*. | receive bound per link | |
| F4 | no | gap | this branch | Closed: the journal lists each site with its rule and test. | journal "F4" | - | one link per lane assumed | |
| F5 | no | nit | this branch | Closed (D3 text and `await_superseded`). | links.h:589-602 | - | D3 wait scope | |
| F6 | no | nit | this branch | Closed: the lag term is dropped. | rpc-lane.md Checks | - | criterion wording | |
| F7 | yes | defect | this branch | A streamed call that crossed the peer's Drain still ends `not_processed` (R5), while the same call unqueued at this end's drain is handed back. The reason given, that its sent chunks are not kept, is false: no credit comes for a call above the Drain id, so only its Call's first chunk (at most 64 KiB, an inline request's bound) was sent. In Xapiand every request over 64 KiB is such a call; raced at the non-rotating node, a forward of a large write answers 503. | Probe R5; rpc.h:792-793 (`p.end` required), 893; rpc.cc:366-382; write_route.cc:461-464 | Retain the first chunk of every call (`c.out.queued == p.bytes.size()`, without `p.end`). `hand_back` already carries `total`, and the caller's later chunks go through `write(RpcCall)` on the new table. raced-requeued's streamed half then asserts it is handed back with its first chunk byte-equal and its total, and a host case streams a 1 MiB request across the peer's Drain to `ok`, byte-equal. Mutant: the `p.end` condition. Drop R5 and the D7 sentence. | a call fails because of a rotation | F2's fix (inline only) |
| F8 | yes | defect | this branch | `groups_test rotate-held` fails 3 of 5 at the head: the transfer times out (3 s `snapshot_timeout`) while node 3's reads are held, and every failure shows `hello settled no`, so the hold ran its full 5 s. The hook releases on a hello settling after its first held read (groups_test.cc:1683-1699, unchanged from main), which was the old design's leader redial. In the new design the replacement is often made before that read, so nothing settles, and a 5 s hold of the link carrying the transfer outlasts the transfer's timeout. This is root-caused by reading the hook against the printed lines; no failing run shows which connection was held. | 8f2008; probe c0ab2f; groups_test.cc:1683-1699, 1809, 1815 | Hold the old link's reads by connection from the rotate, and release them once node 3's replacement is established (D4's event), within `snapshot_timeout`. Print which connection was held and when the replacement was made, so that a failure tells a test hold from a transport stall (a D3 wait at the leader). The fixed case passes repeated (`--repeat until-fail:10`) and still fails under groups-follow-new. | A3 evidence models the old design | |

Non-blocking notes:

- N1: `requeued` re-pends with `again` false (host_transport.h:1831). A fetch's second ask handed
  back then ends at its deadline instead of `connection_aborted` when the dial makes no link.
- N2: `retained` bytes are not charged to any pool. That is up to 64 KiB per call until the peer's
  first frame, bounded by the calls the `calling` pool admits.
- N3: the peer's eager dial for handed-back calls can lose to the replacement and linger 5 s in
  D3's wait (above, question 5). Consider waiting only on a link made before this host's last
  rotation.
- F7 has the Class of F1 and F2 at this lens, so a converge item opens.

Not run: CI at 3ed15e4 (still running). No TSan: no question needed it beyond CI's row. F8's
held connection was not instrumented. F7's host-level case (a 1 MiB streamed forward across
the peer's Drain) was shown at the rpc::Lane level only. I did not measure the R5 window under a
real network's socket buffers.
