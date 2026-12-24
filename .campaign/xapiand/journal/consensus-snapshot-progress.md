# consensus-snapshot-progress: journal

State: ready for review (fix round 2 at consensus:351458b, pushed; jobs 261223-225949-5ccd8f 261223-225955-86b756 and 11 fails-without, Evidence; CI on the branch)
Quest: .campaign/xapiand/quests/consensus-snapshot-progress.md (the lead's; never edit it)

Keep this current and commit it with the work, so a fresh contributor can continue. `campaign
status` reads State and the first step under Next. State is one of: working, waiting on jobs <ids>,
ready for review, fixing <findings>, blocked on <who>: <what>.

## Doing

Fix round 2 (re-check CHANGES F2; lead's converge ruling d19e57df3: one site moves the install
position). consensus:351458b.
- F2: `Worker::snapshot_position` is the count `Checkpoint::moved`; `advance_install()` is its
  one writer, called by `prepare_one` (a step done in place: sync storage, and the CPU steps on
  async) and by `finish_maintenance_io` (each storage IO's completion). Class: "each receiver
  install step moves the position"; sites: sync step, async completion (one call each).
  Tests: `snapshot_progress_test step-readback` (node 3's 25 reads back at 150 ms each, via a
  completion seam `SlowedCompletion` on the loop's clock: installed 3745 ms after the final
  Credit, 1 flight Installed, 0 TimedOut) and `step-storage` (its 6 other storage steps at 1.2 s:
  5995 ms, same), both checking boundary, term and image bytes by value;
  `worker_test --install-position` (sync and async: 64 reads back, 68 moves, >= 6 past
  validation). Docs claim only these steps (snapshot-progress.md table, CHANGELOG, DRIVER.md).
- N5: gone with the packing (a 64-bit count +1 per step, compared for inequality only).
- N6: `snapshot_first_flight_test first`: exactly 1 Accepted until node 3's last Credit, >= 1
  after.
- N7: nothing (ruling).
- Mutant commits (refs/mutants/csp-f2-*, children of 351458b; `.scratch/csp-f2/mutants.sh`):
  advance-none fe03905, phase-only 2f66a22 (64bae5's analog), async-site 4f7c4b7, sync-site
  1e64804, verify-unstamped 202b5a7 (F1, as 2f6a3d), installing-unstamped 4ca58e2 (N1, as
  77a4bc), repeat-before-final 29079c0 (N6, R2's).

## Next

1. Jobs at consensus:351458b; then the lead's design-lens review of the ruling's code and the
   correctness re-check. Finding map: F2 = 261223-225827-4d0429, -225832-334750, -225841-14400d,
   -225847-be500f (advance-none fails step-readback, step-storage, answering, install-position),
   -225853-036232, -225858-f40211 (phase-only fails step-readback, install-position),
   -225905-3f599c (async-site fails step-storage), -225911-ce3a0d (sync-site fails
   install-position) + suite 261223-225949-5ccd8f; N6 = 261223-225934-448c08 (repeat-before-final
   fails first) + suite; F1 = 261223-225918-369b07; N1 = 261223-225926-02d6a9.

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
| A1 | 261223-225949-5ccd8f (non-transport suite, Release, at 351458b: steady, answering, step-readback, step-storage, worker_verify_progress, worker_install_position, first_flight); fails without: 261223-164811-c62cc5 (progress-never-stamped, core.h unchanged), 261223-225918-369b07 (verify-unstamped, F1), 261223-225926-02d6a9 (installing-unstamped, N1), 261223-225827-4d0429, 261223-225832-334750, 261223-225841-14400d, 261223-225847-be500f (advance-none, F2), 261223-225853-036232, 261223-225858-f40211 (phase-only, F2), 261223-225905-3f599c (async-site, F2), 261223-225911-ce3a0d (sync-site, F2), 261223-225934-448c08 (repeat-before-final, N6) |
| A2 | 261223-225949-5ccd8f (stalled, silent, first_flight, driver_install); fails without: 261223-164814-856d95 (progress-every-tick, core.h unchanged) |
| A3 | 261223-225955-86b756 (ASan/UBSan x20 -j4, rotate-* at 3 s, snapshot_progress_* incl. step-*, first_flight_*, worker_install_position, at 351458b) |
| A4 | CI on quest/xapiand/consensus-snapshot-progress at 351458b (pushed) |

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
- R9 (F2, ruling) The position is a step count with one writer, `advance_install`, called where a
  storage step completes (`prepare_one` for a step done in place, `finish_maintenance_io` for an
  IO's completion). A step handed to IO or refused (cutover not funded, no verification open)
  returns false from `prepare_step` and moves nothing, so R6's property holds.
- R10 (F2) The application's answers and the cutover's durable record do not move the position:
  each is a wait between two storage steps (validation: last readback to cutover; activation:
  publication to Result), so it is bounded by `snapshot_timeout` as DRIVER.md states, and a call
  there would be a site no test can tell apart. `answering` still holds 1.5 s + 1.5 s in one flight.
- R11 (N5) No edge test: the packed field is gone, and a 64-bit count that moves by one per step
  never equals its previous value, wrap included.
- R12 (F2) `step-storage` slows `StoreArtifactOperation`, `ArtifactOpen` and `StorePublication`
  only (not reclaim or appends, which no install step waits on): 6 such steps follow node 3's
  final Chunk.
