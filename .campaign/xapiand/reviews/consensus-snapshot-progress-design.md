# consensus-snapshot-progress review: design

Commit: consensus:351458b9008ae05f84a09699129468e88e895163
Verdict: CHANGES
Date: 2026-12-23

The check the converge ruling requires: does the one-writer step count end the class "progress
stamp per moving chunk, each site tested", and is the design's other half (no stamp without a step)
proven?

## Evidence I relied on

None has a result yet: the fix round's 13 jobs (suite 261223-225949-5ccd8f, ASan x20
261223-225955-86b756, and 11 fails-without) are queued, and CI run 51513824786 at 351458b is queued.
The mutants they run are the right ones for the class, by their diffs: advance-none
(consensus:fe03905, `advance_install` empty), phase-only (consensus:2f66a22, 64bae5's analog),
async-site (consensus:4f7c4b7, the `finish_maintenance_io` call removed) and sync-site
(consensus:1e64804, `prepare_one` ignores `prepare_step`'s answer). Their results are evidence for
the class's closure once they end; I did not rerun them.

## What I checked myself

Probe job 261223-230908-06d57a, script `.scratch/xapiand/review-consensus-snapshot-progress-design/probe.sh`
(with `edit_test.py`, which adds two cases to snapshot_progress_test): D1 `over-validate` (node 3's
first ValidateImage held 1.5x `snapshot_timeout`), D2 `over-activate` (its first ActivateImage held
1.5x), each checking the first flight ends TimedOut `snapshot_timeout` after node 3's last
Accepted or Credit, then node 3 installs and equals the leader by value; D3 mutant repeat-always
(the channel repeats Accepted at every `run_one`, position or not: `snapshot_channel.h:152`)
against the suite's snapshot_progress, first_flight, driver_install and worker tests; D4 D1 and D2
under that mutant. Result: see the probe section below.

Code read, by question:

1. One writer. `Checkpoint::moved` (worker.h:1047) is written only by `advance_install`
   (worker.h:1257) and read only by `snapshot_position` (worker.h:499). Its two callers cover every
   install step by default, which is what ends the class: `finish_maintenance_io` advances after
   the switch for every checkpoint IO kind (worker.h:1168), so a new IO kind is counted without a
   new call, and `prepare_one` advances whenever `prepare_step` returns true (worker.h:1259), so a
   new phase counts unless it opts out with an explicit `return false`. Every `return false` is a
   step handed to IO (counted at completion) or refused (`fund_capture`, no verification open yet,
   worker.h:1279-1283, 1301, 1310). No `return true` path repeats without a state change: each
   runnable phase is gated (`preparation_runnable`, worker.h:1090-1097: Application needs a chunk,
   Readback no pending view, Cutover `pack_count_ == 0`, and a second Cutover step would throw for
   its missing permit, worker.h:1303). Steps that take time and reach neither caller: the waits of
   R10 (below), `request_install`'s Control permit (worker.h:533, `Pressure` retried from the
   channel, snapshot_channel.h:138), a refused `fund_capture`, and reclaim steps interleaved by
   `maintenance()` (worker.h:1178, not install progress, R12). Each is a refusal or a bounded
   journal step, so a refusal that persists ends the flight, which is the intended property (R6).
2. R10. The application's answers and the cutover's durable record do sit between two counted
   steps: ValidateImage follows FinishVerification (+1) and precedes Cutover (+1); the cutover's
   record is the `io_job_` append, which blocks every maintenance turn until durable
   (worker.h:639-650), between Cutover (+1) and EncodeBundle (+1); ActivateImage follows the
   Publish completion (+1) and precedes the Result. None is bounded by `snapshot_timeout` by
   construction: the application's two are bounded by the contract DRIVER.md states, the record by
   journal latency. One alone outlasting the timeout ends the flight TimedOut. Before the cutover is
   admitted, the leader's Cancel disposes the checkpoint (worker.h:1064-1069) and the late answer is
   dropped as stale (driver.h:1328-1332); after it, Cancel is `TooLate` (worker.h:1066) and the
   install runs to its end. D1 and D2 run both.
3. Stale or repeated `moved`. The count starts at 0 per checkpoint, the channel compares it only
   against its own reception's last value (snapshot_channel.h:151-153, taken at that reception's
   final Chunk, :269), and the leader takes an Accepted only for the source token in AwaitResult
   (worker.h:588-593) and the Core's key while `snapshot_active` (a term change clears `peers_`, a
   removed peer is absent). A restarted receiver has a new checkpoint and a new key, so its count
   restarting at 0 aliases nothing. One edge: a fenced Worker's position turns `nullopt`
   (worker.h:498), a change, so the channel sends one Accepted with no step: at most one extra
   `snapshot_timeout` (N9).
4. Docs and tests. The step lists in snapshot-progress.md's table, CHANGELOG.md and DRIVER.md match
   the code (BeginApplication and BeginBundle completions also count, unlisted: N10). The tests
   check values where they matter: step-readback and step-storage check one flight released
   Installed, none TimedOut, `took >= flight`, the leader's boundary, term and image bytes, and the
   installed state; first checks exactly one Accepted until the last Credit and more after.
   worker_test `--install-position` checks lower bounds (`moves >= read`, `moves >= 6`,
   worker_test.cc:1912, 1917): it catches a missing step, not an extra one. That is the gap below:
   every doc states the other half, "its flight ends `snapshot_timeout` after the install's last
   step" (snapshot-progress.md:53-54, CHANGELOG.md:19, DRIVER.md:480-481, 498-499), and no test
   drives it.

## Findings

| ID | Blocking | Kind | Introduced | Finding | Evidence | Fix | Class | Regression |
|---|---|---|---|---|---|---|---|---|
| F3 | yes | gap | this branch | Past the final Credit, no test drives a stalled install to its release. The design's liveness rests on "the count moves only on a completed step": a repeat without a step holds the flight open forever on a wedged receiver, and the docs and CHANGELOG claim the flight ends `snapshot_timeout` after the install's last step. Every suite test that checks a TimedOut release stalls before the final Chunk (stalled and silent after the fourth Credit or Chunk, snapshot_progress_test.cc:405-411; first_flight gone and corrupt, snapshot_first_flight_test.cc:357, 373-380); answering, step-* and first only check none times out. A repeat-always mutant, or a refused step that advances, passes them. | probe 261223-230908-06d57a D3 (repeat-always against the suite) and D4; snapshot_progress_test.cc:405-411, snapshot_first_flight_test.cc:357, 373-380, worker_test.cc:1912, 1917 | Add a suite case past the final Credit in which one wait alone outlasts `snapshot_timeout` (the probe's `over-validate`, edit_test.py has it): the first flight ends TimedOut within a tick of `snapshot_timeout` after node 3's last Accepted, and the next installs, node 3 equal to the leader by value. A fails-without job at the repeat-always mutant (probe.sh has the edit). Optional: `--install-position` checks the position's exact step count, so an extra advance fails too. | no stamp without a step (post-final liveness) | round 1 |
| N8 | no | gap | this branch | A storage step that alone outlasts `snapshot_timeout` restarts the flight every time (TimedOut, Cancel, the next flight repeats the step): notably a seal, which syncs the whole image, on a slow disk with a large image. The docs bound only the application's answers ("must each be answered within it"); the same bound holds for each storage step and the cutover's record, and is unstated. Strictly looser than main's total-time bound. | worker.h:1275, 1340 (seals); snapshot-progress.md:54-58 | Optional: one sentence in snapshot-progress.md and DRIVER.md that each storage step and the cutover's durable record must also finish within `snapshot_timeout`. Hunt candidate with N1: progress inside a long seal. | | |
| N9 | no | nit | this branch | A fenced receiver's `snapshot_position` becomes `nullopt`, which differs from the last value sent, so the channel sends one Accepted without a step: the leader's flight lasts at most one extra `snapshot_timeout`. | worker.h:498, snapshot_channel.h:152 | Optional: repeat only when the position has a value. | | |
| N10 | no | nit | this branch | snapshot-progress.md's table omits the BeginApplication and BeginBundle completions, which also advance (worker.h:1149, 1159, then 1168). | docs/mechanisms/snapshot-progress.md:45-46 | Optional: "each artifact begun". | | |

F3 is a different invariant from F1 and F2's class (a step that moves must stamp): it is that
class's dual, no stamp without a step, which the one-writer count makes structural in the Worker
but which nothing tests past the final Credit. The class F1 and F2 named is closed by the design:
one writer, two callers that count by default, and a mutant per caller (async-site, sync-site),
pending their results.

## Probe result (261223-230908-06d57a)

Cancelled while still queued (exit -1, never ran), after I had handed back; rerun it with `campaign job rerun 261223-230908-06d57a`. It was still queued when I ended my run (the host queue held the quest's own 13 jobs too, over 40
minutes). F3 stands on the file:line evidence: no suite test stalls an install past the final
Credit. The job settles the rest: D3 exit 0 confirms that no suite test notices repeat-always; D1
and D2 passing at the head show a single over-long wait ends TimedOut at the timeout and the
install then completes, with no wedge (pre-cutover restart, post-cutover TooLate). A D1 or D2
failure at the head is a new blocking defect for the lead to root-cause before the fix round.

## Not run

- The fix round's 13 jobs and CI at 351458b: queued; this verdict does not depend on them, F3 does
  not either.
- A slow cutover record (the journal append goes through the Host's own completion, not the
  Driver's storage seam, so the probe cannot slow it): argued from worker.h:639-650.
- A storage step alone longer than `snapshot_timeout` (N8): argued, not run.
- TSan and platforms are CI's.
