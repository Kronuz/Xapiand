# consensus-snapshot-progress review: design

Commit: consensus:351458b9008ae05f84a09699129468e88e895163
Verdict: APPROVE
Date: 2026-12-24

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

## Re-check (converge, 789353d)

Commit: consensus:789353d28884
Verdict: CHANGES

The question: does 789353d implement the converge ruling (quest file, Decisions) as a class? The
code does. The ruling's test does not yet: its own mutant passes the storage parameter.

### Evidence I relied on

All at 789353d, all ended. Suite 261224-004632-7efa38 (exit 0, 108/108, steady, stalled, silent,
answering, step-*, over-*, install_position with retained mode 13). ASan/UBSan x20
261224-004632-28e28a (exit 0, 16/16 x20). CI green at 789353d (A4). Mutants, each killed (exit 8
with a FAIL line in its log): advance-none 261224-004701-aa497b (step-readback), -2750bc
(step-storage), -fccf26 (answering), -004702-8f76d5 (install-position); phase-only
261224-004642-427912 (step-readback), -004643-3348aa (install-position); async-site
261224-004650-f28595 (step-storage); sync-site 261224-004654-55519f (install-position);
repeat-always 261224-004637-d18efd, -004638-86b5a8 ("node 3 sent 501 Accepted", over-validate,
over-activate); refused-advances 261224-004646-436b37 (mode 13: "250 refusals"); advance-always
261224-004712-5cb28e; verify-unstamped 261224-004715-8a3ef0; installing-unstamped
261224-004709-a78be4; repeat-before-final 261224-004705-0523a0. These settle the old F3 (no
stamp without a step, past the final Credit): closed.

### What I checked myself

Probes (scripts in `.scratch/xapiand/review-consensus-snapshot-progress-design/`):
261224-034058-2c903b (`recheck3.sh`, P1 and P2; its P3 edit was mangled by zsh, rerun below) and
261224-035858-46f6c9 (`recheck3b.sh`, P3 and P4), Release, at 789353d.
- P1, the head: step-readback "25 steps slowed 150 ms, 1 flight, 0 timed out, Accepted 36";
  step-storage "6 steps slowed 1200 ms, 1 flight, 0 timed out, Accepted 36"; install-position
  68 and 6, sync and async.
- P2, phase-only (0f778ff's edit) against step-storage: "1 flight, 0 timed out, Accepted 11,
  85 checks, 0 failures". It passes.
- P3, no advance at the Publish completion: step-storage passes (Accepted 35, 0 failures);
  install-position async fails ("past validation the position moved by 5").
- P4, no advance at the OpenVerification completion: step-storage passes (Accepted 35);
  install-position async fails ("67 for 64 reads").

By question:
1. Bypasses. Receiver: `Checkpoint::moved` has one writer, `advance_install` (worker.h:1257),
   and one reader, `snapshot_position` (worker.h:497-500). Its two callers count by default:
   the tail of `finish_maintenance_io`'s switch, for every checkpoint IO kind (worker.h:1168),
   and `prepare_one` whenever `prepare_step` returns true (worker.h:1259). Every `return false`
   hands the step to IO or refuses it (fund_capture, worker.h:1301; no verification open,
   1279-1283). The channel repeats Accepted only on a changed position
   (snapshot_channel.h:151-153), taking the baseline at the final Chunk (:269). Sender: `active`
   is written only at a phase start (core.h:1024, 2011) and by `SnapshotProgress`
   (core.h:1033-1037). That event is emitted only by `source_progressed` (worker.h:1202-1203),
   whose callers are the source's verify (sync 1230, async 1137), a Credit's `consume_source`
   (worker.h:578-586, snapshot_channel.h:278) and `source_installing` (worker.h:588-593). That
   last caller needs AwaitResult, and the channel calls it only past the final Credit with no
   flight open (snapshot_channel.h:256). `plan_event` refuses a host-submitted SnapshotProgress
   (admission.h:56). I found no path that moves the position, or resets the deadline, outside
   these. The steps that never call `advance_install` are the waits the lifecycle table lists
   (ValidateImage, the cutover's record, ActivateImage, the Pressure retry). Each is bounded by
   `snapshot_timeout`, and over-validate and over-activate drive the two answers.
2. Deadlines. A stalled flight still ends in bound: stalled (no Credit) and silent (no Chunk)
   release TimedOut within a tick of `snapshot_timeout`, and silent's receiver drops its
   reception within a tick (7efa38). A steady one is not ended early: steady takes over 3x the
   timeout in one flight, and answering and step-* run past the final Credit in one flight. The
   test-side bounds of 789353d are sound. The 500-Accepted cap and the 3x deadline end over-*
   on a FAIL line, never by passing. The head sends 36, the cap trips at 501 (d18efd), and the
   cap is reset before the second flight. Progress stamped on a stale Core clock can shorten a
   window by under one heartbeat. snapshot-progress.md states this, and it is accepted.
3. The parameterized test. `step(name, readback)` has two parameters. Readback slows each
   64 KiB read and kills phase-only (427912). Storage slows the six other storage steps
   together, and every one of them is a phase change. The bundle is one chunk (6 slowed = 2
   seals, open, bundle begin and chunk, publication), so per-phase and per-step counts agree:
   P2 passes. A step whose successor is unslowed (the open, then the first readback; the
   publication, then the ActivateImage answer) leaves no gap when its advance is dropped: P3 and
   P4 pass. Only the Worker-level exact count (install-position) kills them. `step` checks no
   Accepted count. N6's exact count went to `first` instead (snapshot_first_flight_test.cc:347,
   `before == 1 && accepted > before`), so the ruling's "folds into the same test" is not met.
   The mutant set has whole-site mutants only, no per-step bypass. The class's other half is
   killed (repeat-always, advance-always, refused-advances).

### Findings

| ID | Blocking | Kind | Introduced | Finding | Evidence | Fix | Class | Regression |
|---|---|---|---|---|---|---|---|---|
| F3 | no | gap | this branch | Closed: over-validate and over-activate kill repeat-always, install-position's exact count kills advance-always, and mode 13 kills refused-advances. | 261224-004637-d18efd, -004638-86b5a8, -004712-5cb28e, -004646-436b37 | | no stamp without a step (post-final liveness) | round 1 |
| C1 | yes | gap | this branch | The ruling's test does not fail its own mutant on every step. Phase-only passes step-storage. A dropped advance at the open or the publication also passes it, so only the Worker-level count shows them. The ruling folded N6's exact Accepted count into this test, and `step` checks none. snapshot-progress.md's table and CHANGELOG cite step-storage for those steps, and claim "each bundle chunk" / "the bundle's chunks", but no test drives more than one bundle chunk. | probes 261224-034058-2c903b P2 (phase-only: Accepted 11, 0 failures), 261224-035858-46f6c9 P3/P4 (Accepted 35, 0 failures; install-position fails); test/snapshot_progress_test.cc:475-510 (no Accepted check); docs/mechanisms/snapshot-progress.md lifecycle table, "a storage IO completes" row | In `step`, check node 3's Accepted past its final Credit by value: exactly one per install step, 36 in all at P1 (one for the Begin, then 35 steps). One assertion then kills phase-only, publish-skip and open-skip in both parameters (11 and 35 against 36). Add fails-without jobs: phase-only at step-storage, plus one per-step skip (`recheck3b.sh` has the edit). For the bundle, either a case whose bundle spans two or more chunks, or docs that say "the bundle's chunk". | every install step moves the position, a test per step (F2's) | "" |
| N11 | no | nit | this branch | One line is indented a tab short. | test/snapshot_first_flight_test.cc:215 | Optional. | | |

C1 has F2's Class, so by the rule the converge item opens again (an architecture review first).
The code is the class: one writer and two generic callers. C1's fix is test-only, with optional
doc wording, and no code moves.

### Not run

- A bundle of two or more chunks (C1): no fixture builds one, so it was not run.
- The cutover's durable record slowed: it goes through the Host's completion, not the Driver's
  seam. Argued, as in the table.
- TSan and other platforms are CI's (green at 789353d).

## Re-check (C1, dc9a44a)

Commit: consensus:dc9a44a29ae0
Verdict: APPROVE

Scope: C1 only, on `git diff 789353d dc9a44a` (test, docs, CHANGELOG; no code moves).

1. Exact count. `step` (test/snapshot_progress_test.cc:500-505) now checks node 3's Accepted
   equals `1 + 4 + reads + 6`, with `reads` the image size rounded up at 65536. It is one
   function, so step-readback and step-storage both check it. The derivation holds: the image is
   4 bytes, the payloads and `filler = 24 * 65536` (:90-97), so 25 reads at the receiver's
   65536-byte read back (worker.h:1286 async, :1288 sync into the 65536-byte chunk, :1001),
   giving 36. The suite at dc9a44a passes both cases against the computed value, so the
   enumeration matches the run (and 789353d's probe P1 printed Accepted 36 for each).
2. Fails-without. Each mutant commit's parent is dc9a44a and its diff from dc9a44a is the one
   mutant line in worker.h: 971c172 (phase-only, :1257), 9f7eb46 (no advance on Publish, :1168),
   e7a0e67 (no advance on OpenVerification, :1168). Each job ran step-storage, exit 8, on a
   FAIL line: 261224-042834-f2e121 "11 of 36", 261224-042839-845689 "35 of 36",
   261224-042845-d1d3ce "35 of 36". Phase-only, publish-skip and open-skip, which passed
   step-storage at 789353d (P2-P4), are now killed by the test the ruling names.
3. Suite 261224-042853-fdaa9f at dc9a44a: exit 0, 108/108, step-storage and step-readback
   passed. ASan/UBSan x20 261224-042854-13659e is still queued; only tests and docs changed
   since 28e28a passed x20 at 789353d, so it does not bear on this verdict.
4. Docs. snapshot-progress.md's table row now says "the bundle's chunk (the tests drive one)"
   and CHANGELOG "the bundle's chunk"; the test's step list counts one bundle chunk (the 6), and
   the fixture's bundle is one chunk. The claim matches what a test drives.

N11's indent is fixed (snapshot_first_flight_test.cc:215).

### Findings

| ID | Blocking | Kind | Introduced | Finding | Evidence | Fix | Class | Regression |
|---|---|---|---|---|---|---|---|---|
| C1 | no | gap | this branch | Closed: `step` checks node 3's Accepted exactly (36) in both cases; phase-only, publish-skip and open-skip each fail step-storage; the docs claim only the one bundle chunk a test drives. | test/snapshot_progress_test.cc:500-505; 261224-042834-f2e121, 261224-042839-845689, 261224-042845-d1d3ce; 261224-042853-fdaa9f | | every install step moves the position, a test per step (F2's) | round 2 |
| N11 | no | nit | this branch | Closed: indent fixed. | test/snapshot_first_flight_test.cc:215 | | | |

### Not run

- No builds or probes of my own: every check above was settled by reading and the jobs named.
- The three mutants against step-readback: the count check is shared, and phase-only already
  fails step-readback (427912).
- ASan/UBSan x20 at dc9a44a (261224-042854-13659e): queued, not waited on.
- A bundle of two or more chunks: no fixture builds one; the docs no longer claim it.
