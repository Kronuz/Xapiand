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
