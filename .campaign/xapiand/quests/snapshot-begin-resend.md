# snapshot-begin-resend: A snapshot flight resends its Begin until Accepted

Risk: high. The lead writes this quest; contributors read it and never edit it. Its machine state
(status, branch, checks, reviews) is in `state.json`: `campaign status snapshot-begin-resend`.

## Outcome

A snapshot flight whose Begin is lost waits its whole `snapshot_timeout` (60 s, types.h:116) today: the sender
sends Begin once (snapshot_channel.h:164-168) and nothing resends it, while the transport drops frames on the
assumption that "Raft resends" (transport/host_transport_send.h:8). Seen in Xapiand probe 270101-125452-b417a8
(round 22 of 30, replica-missing-prefix's journal): node1's Begin for flight a9 to a just-restarted node3 went out on
the Bulk lane at 13:18:20.846 and never arrived; the flight was cancelled at 13:19:20.850 (60.004 s); the next
flight installed in 80 ms. After this quest a sender resends its Begin each `rpc_timeout` until the flight is
Accepted (or ends), so a lost Begin costs about one `rpc_timeout`, not `snapshot_timeout`. The receiver already
answers a repeated identical Begin with Accepted (snapshot_channel.h:244-247); no new frame, no wire or format
change (D249).

## Acceptance criteria

- A1 A test drops a flight's first Begin (a transport test hook or a lossy test transport, deterministic) and the
  install completes within a few `rpc_timeout`s, not `snapshot_timeout`; it fails without the fix (a job with a
  FAIL line at the base or a mutant).
- A2 A test drops the Accepted (the Begin arrives, its answer is lost): the resent Begin is answered Accepted again
  and the install completes once, with one reservation at the receiver; and a resend that crosses a Cancel or a
  completed flight keeps today's answers (Result for a completed key, no second reservation).
- A3 The existing snapshot, install and transfer tests pass, under TSan as well (the Worker and driver threads),
  with macOS TSan jobs run with D251's options
  (TSAN_OPTIONS=ignore_interceptors_accesses=0:ignore_noninstrumented_modules=0).
- A4 [artifact] docs/mechanisms/snapshot-channel.md states the resend: when, how often, when it stops, and why a
  repeated Begin is safe.
- A5 [ci] CI green at the landed commit.

## Contracts

The snapshot channel's frames are unchanged (Begin, Accepted, Chunk, Credit, Cancel, Result); only when a Begin is
sent changes. Detent consumes consensus and needs no change (msg-1751); tell its lead which consensus commit lands.

## Decisions

- Owner, 2027-01-01 (D249): resend Begin until Accepted, the receiver idempotent on a repeated Begin.
- Lead: locating the exact transport step that dropped a9 (stats.dropped per lane, the Bulk link's rotation at
  admission) is welcome in the journal but not required; the resend covers every drop below the channel.

## May land early

Nothing.

## Tasks

One contributor (implementation; strong tier, high effort).
