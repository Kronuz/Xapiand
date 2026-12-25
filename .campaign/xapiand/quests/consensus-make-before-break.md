# consensus-make-before-break: A CA rotation opens a link's replacement before it drains the old one: no call to the peer waits on the drain

Risk: high. The lead writes this quest; contributors read it and never edit it. Its machine state
(status, branch, checks, reviews) is in `state.json`: `campaign status consensus-make-before-break`.

## Outcome

A rotation (consensus's transport reload, consensus-rotate) no longer drains a link before its
replacement is up. For each peer, the rotating host dials the new context's link first, moves new
calls to it once its hellos complete, and lets the old link finish its started calls until they end
or `drain_by`. No call placed during a rotation waits behind a long stream on the old link, so the
cluster's short-deadline calls (keepalive 500 ms, membership_node.cc:612; the root ask 2 s,
shard_map.cc:286; a forward's half of the write deadline, write_route.cc:247-258) keep their
latency, and no peer is judged down for a rotation.

## Acceptance criteria

- A1 Calls placed while a rotation drains a link with a started long stream go to the new link at
  once: rotate_test cases with a 64 MiB stream held across the rotation at either end, checking
  each short call's latency (p99 within twice the p99 outside the rotation) and outcome (`ok`, none
  `timed_out`, none refused); mutant: queue new calls behind the drain (today's behavior), killed
  by a FAIL line.
- A2 The old link's started calls end on it: the held stream lands byte-equal, `rotate_aborted` 0
  when it ends inside `drain_by`; a stream outliving `drain_by` is aborted as today (one case);
  mutant: close the old link when the new one is up.
- A3 Both links up never doubles a call or reorders a group's frames: Raft and Bulk frames for one
  group stay on one link from their first frame (a test with a group's appends across the switch,
  no term change, no duplicate); mutant: move started groups to the new link.
- A4 [artifact] `docs/mechanisms/rpc-lane.md` and `docs/mechanisms/host-transport.md`: the
  rotation's lifecycle with both links, the switch point and the failure rows (the new link's dial
  fails; the peer rotates at the same time; drain_by passes).
- A5 [ci] CI green on consensus's main at the landed commit (macOS, ASan/UBSan, TSan).

## Contracts

Provides `consensus:make-before-break`: HostTransport's reload keeps a peer's old link until its
started calls end or `drain_by`, and routes calls placed after the new link's hellos to the new
link. No change to the wire format or the hello. cert-ca-replace consumes it by a consensus pin
bump; its A1 `rotate-stall` gains a check that no node is judged down across a rotation.

## Decisions

- Lead, 2026-12-25: opened by the trigger the lead set on 2026-12-23 (cert-ca-replace quest file,
  "make-before-break trigger" and N16): cert-ca-replace's design review at Xapiand:c2bdc4d45 (D14)
  measured in-window p99 of 4-8 s against the 1 s bound and 5 refused writes in two runs at the
  merged head (jobs 261225-100509-606c5e, 261225-104247-87c8cf), not load and not F4.
- Open (design): how a new call picks a link while both are up, and whether the peer must know
  (one-sided switch preferred: no hello change).
- Lead, 2026-12-25 (design review F1, F2 at Xapiand:3a64221de): a call not yet on the wire when a
  drain starts, at either end, is re-placed by the transport on the current link (or `pending`),
  never ended `not_processed` to its caller: one place for the rule, no consumer re-asks. F2's
  raced call keeps its inline request until the old link proves it unprocessed. A1's check counts
  every `not_processed` as a failure. A lane-rule change on the wire stays the owner's and is not
  taken.

## May land early

Tests and internal helpers behind them; the switch itself waits for the review.

## Tasks

- T1 Design note (docs/mechanisms/rpc-lane.md section, with the lifecycle table and failure rows),
  then the implementation and its tests (design assignment, strong tier, high effort).
