# consensus-rotate: consensus: rotating reload (drain, no call aborted) and join over a set of pins

Risk: high. The lead writes this quest; contributors read it and never edit it. Its machine state
(status, branch, checks, reviews) is in `state.json`: `campaign status consensus-rotate`.

## Outcome

`HostTransport::reload(tls, Reload{.rotate = true, .drain_by, .applied})` moves every link of a host
to a new TLS context with no call aborted inside `drain_by`: Bulk lanes drain through the rpc lane's
Drain, break-before-make on the transport as pinned (one rpc lane per peer); Control links close
gracefully; no handshake begun under the old context becomes a lasting link. `join` takes a set of
pins and accepts a certificate issued under any CA of the offer. The full specification, with
file:line on consensus bc89f1a, is Xapiand's docs/design/ca-replace.md, section "Consensus quest:
rotating reload and join over a bundle" (approved at Xapiand:bc2f7d31d), criteria C1 to C11 there.

## Acceptance criteria

- A1 Rotation aborts no started call within `drain_by` and queues calls placed during it for the
  redial (the brief's C1 to C4, with C2's mutant as N13 below): rpc_host_test / links_test cases
  checking each call's outcome and `rotated`, `rotate_aborted` counts, each with its mutant
  (a FAIL line in `test/transport/rpc_mutants.py` or its successor).
- A2 A Bulk snapshot transfer survives a rotation at the sender and, in a second run, at the
  receiver (C11): the snapshot is byte-equal, frame counts match, `refused` and `malformed` are 0,
  no group's term changes, the held call is `ok`; mutant: `abort()` for the drained `close()`.
  Includes N14's receiver-side run with the old connection's reads held until the redial's hellos
  complete, expecting `refused` 0.
- A3 Control links close gracefully and handshakes in flight under the old context are rotated
  (the brief's Control and handshake items): no group's term changes across a rotation; a link
  established from a pre-rotation handshake is rotated at once.
- A4 `join` over a set of pins (Xapiand's decision D6; the brief's part 2, C9 included: two CAs with
  the same subject verify under the second): admission tests with values, a mutant that checks
  only the first pin.
- A5 [ci] CI green on consensus's main at the landed commit (macOS, ASan/UBSan, TSan).

## Contracts

Provides `consensus:transport-reload` (the `Reload` struct and `reload` overload, `rotated` and
`rotate_aborted` stats, `applied` on loop 0 once every loop ran it) and `consensus:join-pins`
(`join` over a pin set). Xapiand's cert-ca-replace consumes both and bumps its pin after this lands.
Existing `reload(tls)` without rotate keeps today's behavior.

## Decisions

- Lead, 2026-12-23: break-before-make, as the brief states; make-before-break is a later follow-up
  opened only by Xapiand's A1 `rotate-stall` numbers.
- Lead, 2026-12-23 (design review notes): N13, C2's mutant also pumps a redial at Drain (stopping
  the count in `find` alone is equivalent, since `pump` never dials while the lane's link is set,
  host_transport.h:1045-1047). N14, if the held-reads run shows `refused` above 0, the fix is
  `wins` refusing a hello for the lane until the old link ends.
- Lead, 2026-12-23 (fix round 2, R12): A2's terms check reads the terms after node 3 has taken
  the leader's term (asserted, `joined`) and just before the reload (groups_test.cc:1738-1748 at
  consensus:7fa6d4a). That is the right window: an election 1 and 2 hold while node 3 is cut off
  (sanitizer CI slows heartbeats past the election timeout) is not the rotation's, and any term the
  rotation moves still moves after this read and fails :1803. K1's 15 s transfer bound is paired
  with `transfers_timed_out == 0`, so a restart can no longer hide inside the bound.
- Lead, 2026-12-23 (R13): the rotate-held segfault was the test's own (node 3 read through
  `c.nodes[3]` before the constructor returned, groups_test.cc:1679 at 7fa6d4a), fixed at
  consensus:c9620a7. K1's 15 s stays: the `transfers_timed_out == 0` misses in local ASan runs of
  48-101 s at load 70-100 are the leader's total-time snapshot deadline (core.h:1912), a
  pre-existing liveness defect now its own quest, consensus-snapshot-progress; CI decides here.

## May land early

None: a public API and the link lifecycle.

## Tasks

One contributor (implementation, strong tier, high effort).
