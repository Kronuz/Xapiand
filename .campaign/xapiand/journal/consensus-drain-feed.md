# consensus-drain-feed: journal

State: blocked on lead: A1 refutes the candidate cause; the stall is not in consensus's drain as reproduced (see Attribution); probe job 261224-101715-9232a9 queued
Quest: .campaign/xapiand/quests/consensus-drain-feed.md (the lead's; never edit it)

Keep this current and commit it with the work, so a fresh contributor can continue. `campaign
status` reads State and the first step under Next. State is one of: working, waiting on jobs <ids>,
ready for review, fixing <findings>, blocked on <who>: <what>.

## Doing

- A1 attribution at the base (consensus:2aa14c6). Added rotate_test cases `stream-caller`,
  `stream-server`, `stream-both`, `stream-paced-caller`, `stream-paced-server` (tests only): a
  16 MiB streamed echo started before a rotation, its request held at 2 MiB until `applied` ran,
  then written at once or at 5 MiB/s. All five pass at the base: the candidate cause does not
  reproduce. Stopped for the lead, as the quest's Decisions say.

## Next

1. Lead rules on Blocked on; nothing runs until then.

## Blocked on

Lead: the candidate cause is refuted, and no consensus test reached a stall. Options:

1. Attribute in Xapiand first (recommended): cert-ca-replace's rotate-stall dumps, per node at
   the stall, the node2-node3 Bulk link's `lane_stats`/`stats(k)` (frames_out, bytes_out,
   rotated, drains), the leader's `StreamedBody` paused/queued state (Xapiand
   src/cluster/write_route.cc:377-396: the sink pauses, holding the sender's credit, while the
   view is behind) and the sender's `Sender` queued_/sendable. This quest then resumes with a
   consensus test of the shape found, or closes as not a consensus bug.
2. Re-scope this quest to hypothesis H2 below without attribution: not recommended, it would fix
   an unproven cause.
3. Land the five stream cases now as regression coverage of the drain contract (the quest's
   "May land early": tests only) alongside option 1.

## Attribution (A1)

Command at base 2aa14c6 plus the test commit (RelWithDebInfo, Ninja, macOS arm64):
`ctest -R rotate_stream -V`. Log lines:

```
stream-caller: the call ended 0 after 387 ms: request 16777216 of 16777216 at host 2, answer 16777216, mismatched 0; rotate_aborted 0 0
stream-server: the call ended 0 after 400 ms: request 16777216 of 16777216 at host 2, answer 16777216, mismatched 0; rotate_aborted 0 0
stream-both: the call ended 0 after 416 ms: request 16777216 of 16777216 at host 2, answer 16777216, mismatched 0; rotate_aborted 0 0
stream-paced-caller: the call ended 0 after 3453 ms: request 16777216 of 16777216 at host 2, answer 16777216, mismatched 0; rotate_aborted 0 0
stream-paced-server: the call ended 0 after 3453 ms: request 16777216 of 16777216 at host 2, answer 16777216, mismatched 0; rotate_aborted 0 0
```

Outcome 0 is `ok`. Each case also checks that the old link closed with no link failed or dead,
and that both ends established Bulk twice.

Why host_transport.h:1160-1161 cannot stop a started call: `connection.draining()` is
`Connection::closing_` (connection.h:100), not the lane's drain. `start_drain`
(host_transport.h:1664) sends Drain and never closes. The rotating end calls `close()` only at
host_transport.h:1205, once `rpc::Lane::drained()` holds (rpc.h:470: Drain sent and `calls_`
empty, served and called calls alike). The peer closes only on reading that end's close_notify
(connection.h:364), after every frame the rotating end put. So no end closes while it or its peer
holds a started call, and feed keeps putting chunks and credit while draining.

Hypotheses for the real stall, unproven (each needs option 1's data):

- H1 (Xapiand): the leader's streamed sink pauses while its view is behind
  (write_route.cc:377-396, `StreamedBody::offer`), so credit stops while the leader's write path
  waits. What it waits for during a rotation is unknown.
- H2 (the consensus contract and Xapiand together): a circular wait. A started call S needs a
  call N, placed during the drain to the same peer, to progress. N waits in `pending` for the new
  link (rpc-lane.md, Rotation), the new link waits for the old one to close, and the old one waits
  for S. Only `drain_by` breaks it: 30 s plus the save, which matches the 31.4-31.6 s windows.
  Consensus cannot see such a dependency. If option 1 confirms it, the fix is a contract change
  (a call placed during a drain still starts on the old link while that link is up), which is
  the lead's to rule.

## Evidence

| Criterion | Evidence |
|---|---|
| A1 | refuted at the base: the five stream cases pass at consensus:8448965 (base plus tests; log above); probe job 261224-101715-9232a9 (every rotate_test case, no --for) |
| A2 | not started (blocked) |
| A3 | not started (blocked) |
| A4 | not started |
| A5 | not started |

## Result

Nothing changed in consensus's code. Five rotate_test cases cover a streamed call across a
rotation at either end or both, written at once or paced (test/transport/rotate_test.cc,
CMakeLists.txt).

Examined: locally, every rotate_test case (13 with the TLS fixture) passes at consensus:8448965
under `quiet light`.

## Rulings I made

- I ran the five stream cases once directly under `ctest -V`, outside `quiet light`, to read their
  timings (about 15 s, two processes).
