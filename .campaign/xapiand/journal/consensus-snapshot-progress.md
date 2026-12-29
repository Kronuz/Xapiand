# consensus-snapshot-progress: journal

State: waiting on jobs 261224-042853-fdaa9f 261224-042854-13659e 261224-042834-f2e121 261224-042839-845689 261224-042845-d1d3ce (fix round 4, C1 + N11, ready for review at consensus:dc9a44a, pushed; Evidence)
Quest: .campaign/xapiand/quests/consensus-snapshot-progress.md (the lead's; never edit it)

Keep this current and commit it with the work, so a fresh contributor can continue. `campaign
status` reads State and the first step under Next. State is one of: working, waiting on jobs <ids>,
ready for review, fixing <findings>, blocked on <who>: <what>.

## Doing

Fix round 4 (design re-check C1, N11; test and docs only, consensus:dc9a44a; no code moves).
- Class (C1 = F2's): every install step moves the position, a test per step. Sites: each step
  `advance_install` counts (the last chunk's write, the application's seal, the verification's
  open, each 64 KiB read back, the verification's end, the cutover, the bundle's encoding,
  begin, chunk and seal, the publication). One value-checking test covers them all: `step`
  (both parameters) checks node 3's Accepted == 1 (the Begin) + 4 + reads + 6, reads derived
  from the image (ceil(bytes / 64 KiB) = 25): 36. A dropped advance at any one step reads 35.
- Local at dc9a44a: step-readback and step-storage pass (Accepted 36). Mutants at
  refs/mutants/csp-c1-* (children of dc9a44a, `.scratch/csp-c1/mutants.sh`): phase-only
  971c172 FAILs both (step-storage 1 failure, the count; step-readback 44 of 36, 10 timed out);
  publish-skip 9f7eb46 and open-skip e7a0e67 FAIL both on the count alone (35 of 36).
- Bundle (C1 item 3): docs narrowed, no multi-chunk case (R17).
- N11: snapshot_first_flight_test.cc:215 indented.

Fix round 3 (F3):
Fix round 3 (design CHANGES F3, N8-N10; owner rule V5: lifecycle table and a class sweep both
ways). consensus:29474a1.
- Lifecycle table: docs/mechanisms/snapshot-progress.md "Lifecycle past the final Chunk", every
  receiver install event (each step kind, BeginApplication/BeginBundle completions (N10), steps
  handed to IO, refused steps, request_install Pressure, ValidateImage, the cutover's durable
  record, ActivateImage, an unchanged run_one, a fence, a restart, a term change) x moves
  `moved`, its bound, its test.
- Class (F3), the dual of F1/F2's: "no stamp without a step: the position moves, and Accepted
  repeats, only on a completed install step". Sites and their value-checking tests:
  1. the channel's repeat (only on a changed position): `snapshot_progress_test over-validate`,
     `over-activate` (one wait 1.5x snapshot_timeout past the final Credit: first flight TimedOut
     exactly 2000 ms after node 3's last Accepted (within a tick), then node 3 at the leader's
     boundary, term and image bytes; over-validate by a second flight Installed, over-activate by
     the first flight's install past the cutover, TooLate). Mutant repeat-always.
  2. `prepare_one` counts only `prepare_step` true (a refused step): `worker_test` retained
     mode 13 (incoming cutover refused under a 14000-byte replacement pool: 250 Pressure turns,
     position held at 6). Mutant refused-advances (the refusal returns true). Runs in the
     `consensus_worker_install_position` ctest (the prelude runs retained_checkpoint_funding).
  3. steps handed to IO count once, at completion: `--install-position` exact counts (68 = the
     last chunk's write, seal, open, 64 reads, end; 6 past validation), sync and async. Mutant
     advance-always (prepare_one advances whatever prepare_step answers).
  F1/F2's direction (every step advances) kept: advance-none, phase-only, async-site, sync-site,
  verify-unstamped (F1), installing-unstamped (N1), repeat-before-final (N6).
- over-validate and over-activate pass at the head (no defect).
- N8: bound stated (snapshot-progress.md, DRIVER.md, CHANGELOG): each storage step (a seal) and
  the cutover's durable record must finish within snapshot_timeout. Hunt row for the lead below.
- N9: bounded in the table, no code change (R13).
- N10: the table's "an artifact begun" row.
- Mutants: refs/mutants/csp-f3-* (children of 29474a1, `.scratch/csp-f3/mutants.sh`):
  advance-none 3967ef7, phase-only 6246fbf, async-site 7684aff, sync-site e1c0479,
  advance-always 2e5e1c8, refused-advances 7ddad0c, verify-unstamped f1b1d4a,
  installing-unstamped 2eb1a14, repeat-before-final f81ae50, repeat-always 2f5bc83.
- Local: repeat-always made node 3's loop spin (no output in 120 s; a sample shows node 3's
  `Node::run` never returning inside one `deliver`): its fails-without jobs died on ctest's 300 s
  timeout. consensus:789353d (test only) ends over-* on a FAIL line: node 3's Accepted counted at
  the send, past 500 (R14) a FAIL naming the expected end (TimedOut snapshot_timeout after node 3's
  last Accepted) and exit; a first flight open 3x snapshot_timeout after that Accepted FAILs the
  same way. Local: head over-validate/over-activate pass (0 failures, all 8 cases 677 checks);
  repeat-always FAILs "node 3 sent 501 Accepted" and exits 1 in 3.3 s and 0.04 s.
- Mutants rebuilt at 789353d: refs/mutants/csp-f3b-* (`.scratch/csp-f3/mutants-b.sh`):
  advance-none a3e7ceb, phase-only 0f778ff, async-site 3860dd2, sync-site 9be06ce,
  advance-always beb2cf4, refused-advances 2df3873, verify-unstamped e920718,
  installing-unstamped b2a6e50, repeat-before-final b1c89fa, repeat-always 0c32b63.

## Next

1. Round 4 jobs at consensus:dc9a44a: suite 261224-042853-fdaa9f (rerun of 7efa38), ASan x20
   261224-042854-13659e (rerun of 28e28a); C1 fails-without at step-storage: phase-only
   261224-042834-f2e121, publish-skip 261224-042839-845689, open-skip 261224-042845-d1d3ce.
   Lead: `accept design --confirm C1=261224-042853-fdaa9f` once they pass. The 15 round-3
   mutants touch worker.h / snapshot_channel.h / core.h, which this round leaves unchanged:
   not rerun.
2. (Round 3, done) Jobs at consensus:789353d (Evidence; finding map: F3 = d18efd, 86b5a8, 436b37, 5cb28e + suite
   7efa38; F2 = aa497b, 2750bc, fccf26, 8f76d5, 427912, 3348aa, f28595, 55519f + suite; F1 =
   8a3ef0; N1 = a78be4; N6 = 0523a0); then the design re-check of F3 and the correctness
   re-check of F2.

## Blocked on

Nothing. For the lead, a hunt row (N8, with N1): progress inside one long storage step (a
seal syncing a large image on a slow disk, or one long cutover record) restarts every flight;
the bound is stated, not lifted.
Outside the file set (journaled per the lead): `test/worker_test.cc` (F1's sync/async
Worker cases; the Driver forces async storage, and the fixture lives there) and
`test/snapshot_first_flight_test.cc` (`first` asserted exactly one Accepted; now >= 1, since
the receiver repeats it past the final Chunk).
Detent: a new `Event` alternative (additive) wants a line in Detent's docs/LIBRARY_BOUNDARIES.md
(lead's, other repository). Wire: no format change; a repeated Accepted is a no-op to a leader
without the rule (it only sets `accepted`), and a receiver without the rule sends none.

## Evidence

| Criterion | Evidence |
|---|---|
| A1 | Round 4 at consensus:dc9a44a: 261224-042853-fdaa9f (suite); fails without (C1, refs/mutants/csp-c1-*): 261224-042834-f2e121 (phase-only), 261224-042839-845689 (publish-skip), 261224-042845-d1d3ce (open-skip), each at step-storage. Round 3: mutants at refs/mutants/csp-f3b-* (children of 789353d). 261224-004632-7efa38 (non-transport suite, Release, at 789353d: steady, answering, step-*, over-*, worker_verify_progress, worker_install_position, first_flight); fails without: 261223-164811-c62cc5 (progress-never-stamped, core.h unchanged), 261224-004715-8a3ef0 (verify-unstamped, F1), 261224-004709-a78be4 (installing-unstamped, N1), 261224-004701-aa497b, 261224-004701-2750bc, 261224-004701-fccf26, 261224-004702-8f76d5 (advance-none, F2), 261224-004642-427912, 261224-004643-3348aa (phase-only, F2), 261224-004650-f28595 (async-site, F2), 261224-004654-55519f (sync-site, F2), 261224-004705-0523a0 (repeat-before-final, N6) |
| A2 | 261224-004632-7efa38 (stalled, silent, over-validate, over-activate, first_flight, driver_install, install_position with retained mode 13); fails without: 261223-164814-856d95 (progress-every-tick, core.h unchanged), 261224-004637-d18efd, 261224-004638-86b5a8 (repeat-always, F3: over-validate, over-activate), 261224-004646-436b37 (refused-advances, F3: refused cutover), 261224-004712-5cb28e (advance-always, F3: exact count) |
| A3 | 261224-042854-13659e (round 4, at dc9a44a); 261224-004632-28e28a (ASan/UBSan x20 -j4, rotate-* at 3 s, snapshot_progress_* incl. step-* and over-*, first_flight_*, worker_install_position, at 789353d) |
| A4 | CI on quest/xapiand/consensus-snapshot-progress at dc9a44a (pushed dc9a44a) |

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
- R13 (N9) A fence is bounded in the table, not changed: `run_one` returns at its top for a
  fenced Worker (close_fenced resets the reception) before the repeat, so the one spurious
  Accepted needs a fence inside the same `run_one` after its frames are processed, which no
  test can reach. A code change there would be a fix no test tells apart.
- R14 (F3) over-* stop at 500 Accepted from node 3 (a step moves the install ~30 times here):
  past it, a repeat without a step is holding the flight; the check names the count.
- R16 (F3) over-*'s bound on a spin is a count, not a time: node 3's loop repeating without a
  step never idles, so the cluster's clock does not advance and a deadline in snapshot_timeout
  cannot fire. The send-side count (R14's 500) catches it; the 3x snapshot_timeout deadline
  covers a first flight that stays open with the clock moving.
- R17 (C1) No multi-chunk bundle case: the incoming bundle is the receiver's frozen state at
  its cutover (configuration, hard state, retained entries), one Bundle write here (step-storage
  slows 6: two seals, the open, the bundle's begin and chunk, the publication); past 64 KiB it
  needs retained entries the isolated receiver does not hold at its cutover (argued, not built). The docs
  name the one chunk the tests drive: the lifecycle table's "the bundle's chunk (the tests
  drive one)", CHANGELOG "the bundle's chunk".
- R18 (C1) `step`'s expected count is named by step, with the reads from the image size, not a
  literal 36; both parameters check it (phase-only, publish-skip, open-skip each FAIL both).
- R15 (F3) The refused-step test is Worker-level (retained mode 13), at the one refusal the
  install can meet past the final Chunk under quota; the Driver test cannot starve one group's
  replacement pool alone.
