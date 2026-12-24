# consensus-snapshot-progress: journal

State: ready for review (fix round 1 at consensus:c90da6e, pushed; jobs 261223-184144-34b4d1 261223-184147-2f6a3d 261223-184150-77a4bc 261223-184152-255052; CI on the branch)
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

1. Jobs and CI at consensus:c90da6e; then the lead's review of fix round 1. Finding map:
   F1 = 261223-184147-2f6a3d (fails without, mutant verify-unstamped consensus:ac57602, both
   SourceVerify `source_progressed()` calls removed) + suite 261223-184144-34b4d1
   (consensus_worker_verify_progress); N1 = 261223-184150-77a4bc (fails without, mutant
   installing-unstamped consensus:6eb53ba, the leader's `source_installing` call removed) +
   suite (consensus_snapshot_progress_answering); N3/N4 = suite (silent, stalled).
   Local at c90da6e: 42 targeted tests pass (worker, driver_*, snapshot_*, transport
   groups_install).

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
| A1 | 261223-184144-34b4d1 (non-transport suite, Release, at c90da6e: steady, answering, worker_verify_progress); fails without: 261223-164811-c62cc5 (progress-never-stamped, core.h unchanged), 261223-184147-2f6a3d (verify-unstamped, F1), 261223-184150-77a4bc (installing-unstamped, N1) |
| A2 | 261223-184144-34b4d1 (stalled, silent incl. node 3's reception end, first_flight, driver_install); fails without: 261223-164814-856d95 (progress-every-tick, core.h unchanged) |
| A3 | 261223-184152-255052 (ASan/UBSan x20 -j4, rotate-* at 3 s, snapshot_progress_*, first_flight_*, at c90da6e); 261223-165122-742fe9 passed the same at 15f859c |
| A4 | CI on quest/xapiand/consensus-snapshot-progress at c90da6e (pushed) |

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
