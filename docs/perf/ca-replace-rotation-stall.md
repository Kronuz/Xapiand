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

macOS arm64 (the development host, `quiet light`), consensus at c9620a7, Xapiand at the branch's
head before consensus-graceful-close. Latencies in seconds.

| Generation | Rotating | Stream | Window | In: calls, p50, p99, max | Out: calls, p50, p99, max |
|---|---|---|---|---|---|
| 2 | the receiver | 503 `not_leader: 1` | 12.7 | 448, 0.005, 0.119, 0.184 | 720, 0.005, 0.070, 0.212 |
| 3 | the sender | 504 `aborted` | 12.7 | 424, 0.006, 0.100, 2.005 | 1624, 0.005, 0.090, 3.483 |

Every load call inside both windows answered 2xx; `rotate_aborted` was 0 at every node. The
stream itself failed at both rotations, so A1 fails here. The rotation closes the node's Control
links gracefully, and consensus at c9620a7 reports any Control end as the node gone (F1 cause 2,
quest consensus-graceful-close): the stream's group elects (503 `not_leader`) or its call is cut
(504 `aborted`). This run also guessed the shard's leader (its notice needs `-v`, now passed), so
the generation 2 row may rotate a follower.

## Open

The numbers that decide the make-before-break follow-up come from the run after the consensus
pin moves past consensus-graceful-close: the stream answered `ok`, its blob read back by value,
and the in-window p99 against the 1 s trigger. Linux is not measured yet.
