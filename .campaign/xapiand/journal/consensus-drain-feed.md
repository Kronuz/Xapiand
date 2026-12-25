# consensus-drain-feed: journal

State: waiting on CI: consensus:2a594ac (run 51634902345)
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

1. CI run 51634902345 on consensus:2a594ac (pushed); green, the lead lands the two tests-only
   commits (8448965, 2a594ac) and drops the rest of the quest, per the ruling below.

## Blocked on

Nothing.

## CI fix (round 2)

CI run 51623083747 at consensus:8448965: every job green but macos-x86_64 and macos-arm64, where
only the paced pair failed ("ended 4 after 10001 ms: request 11730944 of 16777216, rotate_aborted
1"). The unpaced cases took 0.96 s there, so the transport was fast: the 12 ms sleeps stretched
to ~50 ms and the writer moved ~1.2 MiB/s against drain_by 10 s.

consensus:2a594ac paces by rounds, not a rate: the rest of the request in 28 rounds of 512 KiB,
each written once host 2 read the last (the call idles mid-stream between rounds while the lane
drains), and a check counts the rounds. Unpaced cases unchanged. Locally (quiet light, Ninja,
RelWithDebInfo): paced-caller 576 ms, paced-server 564 ms, unpaced ~450 ms; every rotate case
passes (17; graceful_rotate is another target, not built).

Mutant (local, quiet light, reverted): host_transport.h:1205 `calls->drained()` ->
`calls->draining()`, which closes a draining lane under its started call. All five stream cases
fail: "the call ended 4 after 0-1 ms: request 2097152 of 16777216, answer 0".

## Lead ruling

Lead, 2026-12-24 (later): the premise is refuted (cert-ca-replace's stall is Xapiand's
log-full-turn). The five stream cases land early as drain-contract coverage; the rest of the
quest is dropped. Fix the paced cases' host-speed dependence in the test, not the transport.

Lead, 2026-12-24: options 1 and 3. The refutation stands. The five stream cases land early as
drain-contract regression coverage. The tests-only commit is consensus:8448965 (CI run
51623083747), which the lead lands with `--upto`. Attribution in Xapiand goes to a cert-ca-replace
contributor, using the dump list above.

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
| A1 | refuted at the base: the five stream cases pass at consensus:8448965 (base plus tests; log above); probe job 261224-101715-9232a9 (every rotate_test case, no --for); paced pair made host-speed independent at consensus:2a594ac, CI run 51634902345 pending |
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

- Paced by a round count (28 x 512 KiB, each after host 2 read the last), not a sized drain_by:
  it keeps drain_by fixed at 10 s and bounds the phase by scheduling hops, not bytes per second.
- I ran the five stream cases once directly under `ctest -V`, outside `quiet light`, to read their
  timings (about 15 s, two processes).
