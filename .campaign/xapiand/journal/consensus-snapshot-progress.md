# consensus-snapshot-progress: journal

State: ready for review (fix round 1 at consensus:c90da6e; jobs being queued)
Quest: .campaign/xapiand/quests/consensus-snapshot-progress.md (the lead's; never edit it)

Keep this current and commit it with the work, so a fresh contributor can continue. `campaign
status` reads State and the first step under Next. State is one of: working, waiting on jobs <ids>,
ready for review, fixing <findings>, blocked on <who>: <what>.

## Doing

Fix round 1 (review consensus-snapshot-progress-correctness, CHANGES F1; lead: keep R1, fix F1,
N1 in scope, N2-N4 cheap).
- F1: `test/worker_test.cc --verify-progress` (ctest consensus_worker_verify_progress), a Worker
  with a 500 ms `snapshot_timeout` verifying a 64-chunk source at 25 ms of clock per turn, sync
  and async storage: verified in 6850 / 10150 ms (13.7x / 20x), chunks <= 100 / 150 ms apart,
  0 TimedOut.
- N1 (class: a phase whose work grows with the image is bounded on progress, not total time;
  sites: source verify sync, async; Credit; post-final install). Past the final Chunk the
  receiver's channel repeats Accepted whenever `Worker::snapshot_position` changes (each storage
  step, readback chunk, application answer); the leader, after its final Credit, takes it as
  progress (`Worker::source_installing` -> `SnapshotProgress`). Rule: the flight ends
  `snapshot_timeout` after the install last moved; each of ValidateImage / ActivateImage must
  answer within `snapshot_timeout` of its call. Test `snapshot_progress_test answering`: 1.5 s +
  1.5 s holds, answered 2995 ms after the final Credit, one flight Installed, 0 TimedOut.
- N2: snapshot-progress.md reworded (stamp is the Core's last Tick, short by an un-ticked turn).
- N3: `silent` checks node 3 drops its reception 2000 ms after its last Chunk (new
  `GroupState::receiving`). N4: `stalled`/`silent` print the gap only when released.

## Next

1. Commit, mutant commits (verify-unstamped; installing-unstamped), queue suite + mutants + A3
   ASan x20, push; State ready for review with the ids.

## Blocked on

Nothing. Outside the file set (journaled per the lead): `test/worker_test.cc` (F1's sync/async
Worker cases; the Driver forces async storage, and the fixture lives there) and
`test/snapshot_first_flight_test.cc` (`first` asserted exactly one Accepted; now >= 1, since
the receiver repeats it past the final Chunk).
Detent: a new `Event` alternative (additive) wants a line in Detent's docs/LIBRARY_BOUNDARIES.md
(lead's, other repository). Wire: no format change; a repeated Accepted is a no-op to a leader
without the rule (it only sets `accepted`), and a receiver without the rule sends none.

## Evidence

| Criterion | Evidence |
|---|---|
| A1 | 261223-164808-e369f8 (non-transport suites, Release, at c928ab6; snapshot_progress_steady); 261223-164811-c62cc5 (fails-without at mutant progress-never-stamped, consensus:cc75e6e) |
| A2 | 261223-164808-e369f8 (snapshot_progress_stalled/silent, first_flight gone/corrupt, driver_install orphan); 261223-164814-856d95 (fails-without at mutant progress-every-tick, consensus:4580865) |
| A3 | 261223-164817-c05130 (ASan/UBSan, -j4 x20: groups rotate-sender/receiver/held at their current 15 s, snapshot_progress_*, first_flight_*) |
| A4 | CI on quest/xapiand/consensus-snapshot-progress at c928ab6 (pushed) |

## Result

<pending>

## Rulings I made

- R1 One event for every kind of progress: a verified chunk (AwaitSource) and a credited chunk
  (Sending) both stamp `active`; verifying a huge image had the same total-time bound.
- R2 Progress is stamped at the Core's clock (its last Tick), like the channel's receiver stamp;
  the Worker steps the Core only while the flight is `snapshot_active`, so no step on followers.
- R3 Progress is accepted while the Core is `busy()`: it emits nothing, and refusing it under a
  steady write load would time out a moving flight.
- R4 The receiver needed no change: its channel already stamps `active` per accepted Chunk.
- R5 (N1) The receiver's progress rides a repeated Accepted, not a new TransferKind: a new kind
  needs an RFTXFR version bump (an older peer closes the session on an unknown kind), while a
  repeated Accepted is a no-op to an older leader. Accepted means "the receiver holds this
  transfer"; repeated past the final Chunk it says the install moved.
- R6 (N1) The position is computed from the install's state (phase, readback or bundle offset,
  chunk, view, activation, its answer), not a counter bumped per call: a step refused under
  pressure changes nothing and stamps nothing, so a wedged receiver is still released.
- R7 (N1) The application's own calls stay opaque: each of ValidateImage and ActivateImage is
  bounded by `snapshot_timeout` of its call (the Driver cannot see an application's reads
  through `ArtifactReader` without a journal or public API change). Stated in DRIVER.md.
- R8 (N3) `Driver::GroupState::receiving` (additive, trailing default) is how a test sees a
  follower's reception end; the old mutants' code (core.h) did not move, so their
  fails-without jobs (261223-164811-c62cc5, 261223-164814-856d95) still hold.
