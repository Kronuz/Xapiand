# CA replacement: the stall of a rotating renewal

What a renewal's link rotation (make-before-break since consensus 9093b49; break-before-make
before it, design D9) costs the calls between nodes while a large streaming write crosses the
rotating link. Case: `test_ca_replace.py rotate-stall` (A1,
N16). It fails on any refused, 5xx or `timed_out` call and on `rotate_aborted` above 0 (a record-read 503 with
Retry-After voids the generation, which reruns with a fresh replacement; a second 503 fails); an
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

macOS arm64 (the development host, `quiet light`, load average 9 to 19), Xapiand RelWithDebInfo.
Latencies in seconds; "In" and "Out" are the load's writes and counts, the 64 MiB stream excluded
(no stream answered a retryable 503 in these runs).

| Consensus | Job, run | Generation | Rotating | Stream | Window | In: calls, p50, p99, max | Out: calls, p50, p99, max |
|---|---|---|---|---|---|---|---|
| 9093b49 | 15e08b, 1 | 2 | the receiver | 204 in 12.08 | 12.8 | 680, 0.004, 0.039, 0.101 | 1802, 0.004, 0.010, 0.138 |
| 9093b49 | 15e08b, 1 | 3 | the sender | 204 in 12.11 | 12.8 | 664, 0.005, 0.064, 0.084 | 4594, 0.004, 0.013, 0.138 |
| 9093b49 | 15e08b, 2 | 2 | the receiver | 204 in 12.11 | 12.8 | 666, 0.005, 0.045, 0.056 | 1672, 0.005, 0.014, 0.074 |
| 9093b49 | 15e08b, 2 | 3 | the sender | 204 in 12.09 | 12.8 | 670, 0.005, 0.040, 0.112 | 4430, 0.005, 0.016, 0.098 |
| 9093b49 | 32450e, 1 | 2 | the receiver | 204 | 12.8 | 448, 0.006, 0.165, 0.347 | 1050, 0.006, 0.171, 0.284 |
| 9093b49 | 32450e, 1 | 3 | the sender | 204 | 12.7 | 248, 0.008, 0.244, 0.283 | 2770, 0.006, 0.166, 0.347 |
| 9093b49 | 32450e, 2 | 2 | the receiver | 204 | 12.9 | 350, 0.007, 0.192, 0.221 | 804, 0.007, 0.196, 0.333 |
| 9093b49 | 32450e, 2 | 3 | the sender | 204 | 12.8 | 680, 0.004, 0.036, 0.120 | 2880, 0.005, 0.175, 0.393 |
| 2aa14c6 | 606c5e, 1 | 2 | the receiver | 503 (A9) in 12.56 | 13.3 | 28, 0.049, 7.040, 7.040 | 704, 0.042, 0.207, 0.355 |
| 2aa14c6 | 606c5e, 1 | 3 | the sender | 204 | 13.0 | 29, 0.045, 7.309, 7.309 | 1518, 0.036, 0.215, 7.040 |

Jobs: 261225-170035-15e08b (Xapiand:d40379329, the resend rule) and 261225-165821-32450e
(Xapiand:8fe3d75e1, before it) at consensus 9093b49; 261225-100509-606c5e (Xapiand:d5dc0c700) at
2aa14c6. Every 9093b49 run read the blob back by value, refused none of its load (5538, 5384, 3191
and 3856 calls), and ended with `rotate_aborted` 0 and `unverified` 0 at every node before each
generation and across each settle. The no-rotation control (`stall-control`) landed both streams in
12.1 s with no resend and no refusal (261225-170037-501c4f at d40379329, 32450e at 8fe3d75e1).

At 2aa14c6 (break-before-make) the rotating end's queued calls, keepalives included, waited for the
redial: the sender was judged down mid-stream, in-window calls took up to 7.3 s, and 2 load writes
answered 503 `not_leader: 2`. Its generation 2 stream answered the record read's 503 (A9, master's:
`schemas_lru.cc` `record_schema`), which also appears with no rotation (stall-control
261225-163729-1d95d1 at 9093b49, and the architecture review's control at master's pin). The earlier
rounds' numbers (c9620a7, 2aa14c6 before the settle clause) and F4's two causes are in the journal and
the architecture review (Xapiand:df3abb825): cause 1 closed by the settle clause, cause 2 by
log-full-turn.

## Make-before-break (N16)

Make-before-break (consensus 9093b49) is in, and the trigger is unmet: the in-window p99 is 0.036
to 0.244 s in all eight rotations, below 1 s (the outside p99 of the same runs is 0.010 to 0.196 s),
and no call ended `timed_out`, refused or `rotate_aborted`. A started call with more than `drain_by`
(30 s) left at the rotation is still aborted on the old link, inside its own deadline: a 64 MiB
upload paced over 40 s (deadline 72 s) answered 504 `shard rpc: aborted` across the receiver's
rotation and 204 with none (the design reviewer's probe 261225-172219-7a1a70); every 64 MiB upload
slower than 0.47 s/MiB is in that set (docs/mechanisms/ca-replace.md, failure rows; D17, open).

Linux is not measured yet.
