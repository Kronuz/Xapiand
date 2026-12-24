# CA replacement: the stall of a rotating renewal

What a renewal's link rotation (break-before-make, design D9) costs the calls between nodes while
a large streaming write crosses the rotating link. Case: `test_ca_replace.py rotate-stall` (A1,
N16). It fails on any refused, 5xx or `timed_out` call and on `rotate_aborted` above 0; an
in-window p99 above 1 s, or a call `timed_out` by its own shorter deadline, opens the
make-before-break follow-up instead (the lead's ruling, N16).

## Setup

Four nodes (three root voters), A1 `live`'s 3-shard rf 2 index and load: at every node a write and
a count every ~100 ms, each timed, never retried. A 1-shard rf 2 index `stall` takes one 64 MiB
blob, streamed from a node that holds no copy into the shard's leader, paced over 12 s. A hold
(`save` in the rotating node's `ca-hold`) keeps the rotating node's resigning renewal unsaved
until the stream has sent its first MiB; released, the save reloads with `rotate`, so the rotation
drains the link with the stream in flight. Run twice in one cluster: generation 2 rotates the
shard's leader (the stream's receiver), generation 3 the sender.

The window is from the hold's release (the save and its rotating reload follow within
milliseconds) to the stream's answer plus 1 s: consensus logs no line at the redial, so the
stream's end bounds the drain. Calls inside are those placed in the window; outside, those placed
before the stream started or 5 s after its answer. `CA_STALL_REPORT=PATH` writes every run's
numbers and each in-window call (offset from the release, seconds, kind, node, status).

## Results

macOS arm64 (the development host, `quiet light`), Xapiand RelWithDebInfo. Latencies in seconds;
"In" and "Out" are the load's writes and counts, the 64 MiB stream excluded.

| Consensus | Generation | Rotating | Stream | Window | In: calls, p50, p99, max | Out: calls, p50, p99, max |
|---|---|---|---|---|---|---|
| c9620a7 | 2 | the receiver | 503 `not_leader: 1` | 12.7 | 448, 0.005, 0.119, 0.184 | 720, 0.005, 0.070, 0.212 |
| c9620a7 | 3 | the sender | 504 `aborted` | 12.7 | 424, 0.006, 0.100, 2.005 | 1624, 0.005, 0.090, 3.483 |
| 2aa14c6 | 2 | the receiver | 504 `aborted` | 12.8 | 630, 0.003, 0.030, 1.019 | 361, 0.003, 0.040, 0.107 |
| 2aa14c6 | 3 | the sender | 504 `aborted` | 12.7 | 608, 0.003, 0.007, 1.585 | 1600, 0.003, 0.020, 1.019 |

At 2aa14c6 (consensus-graceful-close) every one of the load's 2280 calls answered 2xx, and
`rotate_aborted` was 0 at every node. The stream failed at both rotations, so A1 fails here.

**Why the stream fails (F4, open).** The other end renews within the same window too: every node
renews at each generation, and only the rotating node is held. Two causes show:

1. The settle's trust write cuts the draining link. The last save lets the record settle 0.36 s
   (generation 2) and 0.72 s (generation 3) after the release, and each node's trust write then
   drops the old CA. That reload does not rotate, so `Links::reload` aborts every link whose
   peer's chain no longer verifies (consensus `links.h:155-163`). The old link, handshaked under
   the old leaf, is still draining with the stream on it. The call ends `connection_aborted`,
   counted in `unverified`, not in `rotate_aborted`. A run printing the counters every 0.5 s
   saw the receiver's `unverified` go 0 to 1 at the generation 3 abort, and stay 0 elsewhere.
2. Generation 2 in that run answered 503 `not_leader: 1` with `unverified` 0 at every node, and
   one load write answered `not_leader` at generation 3. A group still loses or refuses
   leadership at a rotation. Not attributed.

A diagnostic run held every node's settle until the stream answered. Generation 2 then answered
`not_leader: 1` again. Generation 3's stream did not finish on the draining link within the 30 s
`drain_by` and was aborted there (`rotate_aborted` 1), with in-window calls answering
`not_leader` and `expired`. The holds stop the root's driver, so that run is not clean evidence
that a drain stalls on its own.

## Make-before-break (N16)

The load's numbers do not trigger the follow-up. The in-window p99 is 0.030 s and 0.007 s, far
below 1 s, and no call ended `timed_out` or refused. Every in-window max (1.0 s, 1.6 s) is matched
by a max outside the window. The stream's failure is A1's, not the trigger's: F4 cause 1 is the
settle's trust write, not the rotation's drain. Make-before-break does not fix it either: a call
started on the old link stays there until it ends. The verdict is final once F4 is fixed and the
stream lands, with these numbers rerun.
Linux is not measured yet.
