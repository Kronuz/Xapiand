# consensus-snapshot-progress review: correctness

Commit: consensus:15f859cc7aeb0976f6eec47f306a9699db178314
Verdict: CHANGES
Date: 2026-12-23

## Evidence I relied on

- 261223-165121-39a63d (Release, 101 non-transport tests at 15f859c, all pass): the existing core
  timeout tests (a Core without a Worker keeps the start-based length), worker, driver_install,
  first_flight and snapshot_progress steady/stalled/silent.
- 261223-164811-c62cc5 (A1 fails-without, mutant progress-never-stamped, consensus:cc75e6e): fails
  on FAIL lines, "steady: 8 flight(s), 7 timed out ... FAIL: steady: no flight ends TimedOut",
  "FAIL: steady: one Begin", "FAIL: steady: one flight, released Installed".
- 261223-164814-856d95 (A2 fails-without, mutant progress-every-tick, consensus:4580865): fails on
  FAIL lines, "FAIL: stalled: the first flight ends", "... ends TimedOut", "... within a tick".
- CI run 51457344960 at 15f859c: all ten jobs green. linux-asan-ubsan runs rotate-sender 10.70 s and
  rotate-receiver 10.64 s at the 3 s timeout; linux-tsan runs rotate-receiver 17.95 s.

The tests check values, not counts: one Begin, one flight released `Installed`, `timed_out() == 0`,
`took >= 3 * flight`, `stalled` in `[flight, flight + dt]`, two flights with the second `Installed`,
and node 3's state equal to the leader's by value.

## What I checked myself

Probe job 261223-165806-f1a5ff, script
`.scratch/xapiand/review-consensus-snapshot-progress-correctness/probe.sh` (ASan/UBSan, fresh
checkout at 15f859c):
- P2, the edge of the timeout: Credits 1950 ms apart against a 2000 ms `snapshot_timeout` (the
  `steady` case with `c.period = 1950`). "steady: 1 flight(s), 0 timed out, Chunks 26, Credits 25,
  installed 1, the transfer took 48750 ms": 24x the timeout, one flight. Passes.
- P1, mutant verify-unstamped: removes `source_progressed()` from both SourceVerify sites (sync at
  worker.h:1214, async at worker.h:1123). All 13 tests (snapshot_progress_*, first_flight_*,
  driver_install_*, consensus_worker, consensus_consensus) still pass: see F1.

Code read, by question:
1. Liveness. Every progress event is a real advance, so a flight cannot be held open forever:
   `consume_source` (worker.h:572-579) retires only the head slot whose `view` matches, and a
   repeated Credit returns `Stale`. The channel throws "unmatched Credit" for a Credit that names no
   chunk in flight (snapshot_channel.h:263-264). A flight therefore gets at most (verified chunks +
   credited chunks + 2) extensions, then is released. A stale or older key stamps nothing: the Core
   compares keys (core.h:1033-1037), and the Worker steps only while `snapshot_active`
   (worker.h:1186-1188, core.h:244-247, which also checks the term). A term change clears
   `peers_` (core.h:806). Hosts cannot submit the event: `plan_event` throws (admission.h:56). The
   step emits nothing for a leader: `wakes` is false, and `reacknowledge` returns for a non-follower
   (core.h:709-710). `next_deadline` arms `active + snapshot_timeout` (core.h:454), and `active`
   only moves forward to `now_`, so it adds no busy loop.
2. Safety. The handler reads and writes only `snapshot->active`, under the role, peer and key
   checks. A removed peer is not in `peers_`. The variant index shift touches only the read_lease
   test's trace (test/read_lease_test.cc:276). Detent and cluster do not use Event indices.
3. Receiver. Confirmed: snapshot_channel.h:136-137 stamps `active` per accepted Chunk and closes
   the session `timeout` after the last stamp, before the final Chunk. driver.h:960-964 wakes the
   group from `in.active`, which is at or after the channel's stamp. Both ends agree: the receiver's
   last stamp comes before the leader's matching Credit, so it releases first and closes the
   session. A leader release sends Cancel, or closes a session cut mid-frame (snapshot_channel.h:
   148-153). A Busy receiver stamps nothing and sends no Credit, so the two stall together.

## Findings

| ID | Blocking | Kind | Introduced | Finding | Evidence | Fix | Class | Regression |
|---|---|---|---|---|---|---|---|---|
| F1 | yes | gap | this branch | R1 (verified chunks in AwaitSource stamp `active`) has no test. No test fails when both SourceVerify `source_progressed()` calls are removed, so verifying a published image that takes longer than `snapshot_timeout` can regress silently to the start-based bound. DRIVER.md and CHANGELOG state that behavior. | job 261223-165806-f1a5ff P1 (13/13 pass on the mutant); worker.h:1123, worker.h:1214 | Add a case in which verifying the source takes longer than `snapshot_timeout` but each chunk takes less (a throttled faultfs read in the Driver test, which uses async SourceVerify, and the sync path if any test reaches it), plus a fails-without job at the verify-unstamped mutant. Or, the lead's call, drop R1: the two calls and the doc rows. | progress stamp per moving chunk, each site tested | "" |
| N1 | no | gap | main | After the final Credit, AwaitResult is still total-time bounded: the receiver's semantic validation (the application reads the whole image) and activation must finish within `snapshot_timeout`, and that work grows with image size. An application that needs longer than the timeout restarts forever. The doc states this (snapshot-progress.md, "After the final Chunk"); it is no worse than main. | snapshot_channel.h:137 (`!final`), worker.h:578 | Hunt candidate: a receiver-side progress or keepalive signal during validation and activation. | | |
| N2 | no | nit | this branch | A Credit taken in a Driver turn whose Worker turn did not tick the Core (an early return, IOPending with output pending) stamps the Core's older `now_`, which shortens the no-progress window by that lag. snapshot-progress.md says "stamps that turn's Tick", which is not always true. P2 shows no effect at 50 ms of margin. | worker.h:612-633, snapshot_channel.h:268 | Optional: carry the channel's tick in `SnapshotProgress`, or reword the doc. | | |
| N3 | no | gap | this branch | `silent` claims "node 3 drops its reception" but does not check when. Only the second install shows it indirectly: a stale `receiving_` would refuse the new Begin. | test/snapshot_progress_test.cc:28-30, 343-360 | Optional: check that node 3's reception ends within `flight + dt` of its last Chunk. | | |
| N4 | no | nit | this branch | When the first flight never ends, `stalled` prints `one.ended - c.last_credit` as an unsigned underflow (18446744073705950771 ms), in the A2 mutant log. | test/snapshot_progress_test.cc:351; job 261223-164814-856d95 | Print only when `one.released`. | | |

## Not run

- A3 under load: 261223-165122-742fe9 finished after the first draft: it passed with exit 0, "100%
  tests passed out of 10", ASan x20 at -j4, with rotate-* at the 3 s timeout. That job shows the
  3 s bound holds under load.
- I did not probe a Core without a Worker beyond the existing core tests in the suite.
- TSan is CI's: it is green at 15f859c.

## Re-check (fix round 1, c90da6e)

Commit: consensus:c90da6e52fcb
Verdict: CHANGES
Date: 2026-12-23

### Evidence I relied on

- 261223-184144-34b4d1 (Release suite at c90da6e, exit 0, "100% tests passed out of 103"):
  answering, verify_progress, steady/stalled/silent (silent now checks node 3's reception end by
  value), first_flight first/gone/corrupt, driver_install_*.
- 261223-184147-2f6a3d (F1 fails-without, verify-unstamped at consensus:ac57602): fails on FAIL
  lines on both paths: "sync: verified in 0 ms ... 869 timed out", "async: ... 868 timed out".
- 261223-184150-77a4bc (N1 fails-without, installing-unstamped at consensus:6eb53ba): "answering:
  1 flight(s), 1 timed out ... FAIL: answering: no flight ends TimedOut".
- 261223-184152-255052 (A3, ASan/UBSan x20 at -j4, exit 0, "100% tests passed out of 11").
- CI run 51475434409 at c90da6e: every job green (headers skipped by plan).

### What I checked myself

Probe jobs, scripts in `.scratch/xapiand/review-consensus-snapshot-progress-correctness/`:
- 261223-184908-96b8be (`recheck1.sh`, ASan/UBSan, at c90da6e, exit 0):
  - R1, a stuck receiver (a `stuck` case that never answers ValidateImage): "released 1 reason 5
    (TimedOut), ended - asked_validation 2005 ms, ended - last_credit 2000 ms, Accepted 56". A
    receiver repeats Accepted only on a changed position, and a stuck step changes none, so the
    flight ends at `snapshot_timeout`. Repeats do not hold it open.
  - R2, mutant repeat-before-final (`receiving_->final` dropped from the repeat condition,
    snapshot_channel.h:151): all 12 snapshot_progress, first_flight and driver_install tests
    pass. See N6.
  - R3 and R4, F1's sites one at a time (sync only, async only): `--verify-progress` fails on each,
    with 3 and 4 FAIL lines. F1's class is closed, with a test per site.
- 261223-184957-64bae5 (`recheck2.sh`, at c90da6e): R5, mutant position-phase-only.
  `snapshot_position` (worker.h:501) changes only on a phase change or an activation answer: no
  readback bytes, no chunk or view steps. All 12 tests pass. See F2.

Code read, by question:
1. Can repeats hold a flight open without progress? No. Each flight has a fresh key
   (`SnapshotKey{term, token(), base}`, core.h:2010), so a repeat from an ended flight, an older
   term or another peer fails the key check on both the channel (snapshot_channel.h:254) and the
   Core (core.h:1036). `source_installing` also requires the source token and `AwaitResult`
   (worker.h:590-595). A removed peer is not in `peers_`. The transport is ordered and reliable,
   so a duplicate is idempotent anyway (`active = now_`). A canceling or disconnected reception
   sends none (snapshot_channel.h:151). R1 shows a stuck step ends the flight.
2. Is "the install moved" well defined and monotonic? The leader compares nothing; the receiver
   sends when the position differs from the last one it sent. The value is not numerically
   monotonic: Cutover to AwaitRejection lowers `phase`, and the flags fall back to 0 after each
   chunk. But no value recurs without a real step. Phases never revisit, `bytes` (the verifier
   offset, then the bundle offset) only grows within a phase, and the flags cycle only while
   `bytes` grows. A step that does not finish (Cutover's `fund_capture` retry, one long
   ValidateImage or IO) changes nothing, so it is bounded by `snapshot_timeout` (R1). A
   validation that reads a huge image in one ValidateImage call longer than the timeout restarts
   every flight. The docs say so (DRIVER.md "Each of `ValidateImage` and `ActivateImage` must
   therefore be answered within `snapshot_timeout`"), and it is strictly looser than main's bound,
   because `active` only moves forward. That residual is N1's hunt row.
3. Interop. A leader at 15f859c handles Accepted as `sending_->accepted = true` only: a repeat is
   a no-op. A receiver without the rule sends no repeats, and the new leader then keeps the
   last-Credit bound. Same frame, same empty body, no wire change. Confirmed.
4. `first` relaxed to `>= 1`. It no longer catches an Accepted sent outside the Begin and the
   post-final install (R2 passes). Begin == 1 and Result == 1 still catch a restart, and the
   leader ignores mid-transfer Accepted. The cost is only frames and a control slot that briefly
   blocks Chunks. See N6.

### Findings

| ID | Blocking | Kind | Introduced | Finding | Evidence | Fix | Class | Regression |
|---|---|---|---|---|---|---|---|---|
| F1 | no | gap | this branch | Closed. A test per site: sync and async each fail alone (R3, R4) and together (2f6a3d). | 261223-184908-96b8be R3/R4; 261223-184147-2f6a3d | | progress stamp per moving chunk, each site tested | "" |
| F2 | yes | gap | this branch | The per-step granularity of the post-final position has no test. The docs and CHANGELOG claim each storage step, "each 64 KiB read back" and "the bundle's chunks" move the install, so "an image whose readback, validation and activation together outlast the timeout installs in one flight". `answering` moves only at phase changes and application answers (its readback is fast). A position that changes only per phase passes every test, so a readback or bundle encode longer than `snapshot_timeout` would regress silently to restart-forever. | 261223-184957-64bae5 R5 (12/12 pass on the mutant); worker.h:501; CHANGELOG.md "Fixed" first bullet; snapshot-progress.md "After the final Chunk" | A case in which node 3's readback (or its storage steps past the final Chunk) outlasts `snapshot_timeout`, each step within it: for example, throttled faultfs reads on node 3 in snapshot_progress_test, or a Worker test that checks by value that `snapshot_position` changes at each readback chunk and bundle write. Add a fails-without job at R5's mutant (`recheck2.sh` has the edit). Or narrow the docs and CHANGELOG to the steps that are tested: the lead's call. | progress stamp per moving chunk, each site tested | round 1 |
| N5 | no | nit | this branch | `bytes << 4` in `snapshot_position` spills into the phase byte past 2^52 bytes. A collision needs an exact equal value, so the effect is nil. | worker.h:501 | Optional: a comment, or a 52-bit bound check. | | |
| N6 | no | gap | this branch | `first` at `>= 1` Accepted hides an Accepted repeated before the final Chunk (R2: 12/12 pass). The leader ignores it, so the cost is traffic only. | 261223-184908-96b8be R2; test/snapshot_first_flight_test.cc:342 | Optional: count node 3's Accepted until its final Credit `== 1`, and those after it `>= 1`. | | |
| N7 | no | nit | this branch | Repeats run about one per 64 KiB read back (two position changes per chunk), coalesced only by a full control slot: about 0.03% of the image's bytes in return frames, plus a Core step per repeat on the leader. | snapshot_channel.h:151-153 | None needed. Optionally send at most one per Tick. | | |

F2 shares F1's Class, so by the rule a converge item opens (lead: rule, split or extend).

### Not run

- Interop with a leader or receiver binary at 15f859c: argued from the code at 15f859c
  (snapshot_channel.h Accepted case), not run.
- TSan is CI's (green at c90da6e). Under load, only A3's x20 run (255052).
- A real slow readback (faultfs throttling) on the Driver path: that is F2's required test.
