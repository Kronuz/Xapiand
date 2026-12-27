# group-read-token: journal

State: ready for review at 8ff488150cb4 (round 2 jobs passed; A1's job rerun at the head by the lead; CI run 52143768891)
Quest: .campaign/xapiand/quests/group-read-token.md (the lead's; never edit it)

Keep this current and commit it with the work, so a fresh contributor can continue. `campaign
status` reads State and the first step under Next. State is one of: working, waiting on jobs <ids>,
ready for review, fixing <findings>, blocked on <who>: <what>.

## Doing

One entry (a `-` bullet) per step, newest last; the live part of this journal (State, Next, Evidence,
open findings) stays under about 150 lines: `campaign journal <id> --trim` moves old entries out.

- Round 1 at strata:20fd03c8: `applied_waiter` takes the read's token (group.hh); lifetime_test
  cases `follower-read-cancel` (A1) and `read-race` (A2); doc bullets in replication-group.md.
  Local, quiet light: whole group_lifetime_test ok (11 s); read-race 1000 rounds: 422 woken by
  apply, 578 cancelled; mutant (strata:7587f7e7, ref refs/mutants/group-read-token/applied-at-token)
  fails 4 checks of follower-read-cancel and read-race's round 0.

- Fix round 2 at strata:8ff48815 (review CHANGES): F1 case `read-registration` (already-requested
  token: wait ends at once, task::cancelled, never parked; mutant M2 strata:6b1f3ff9, ref
  refs/mutants/group-read-token/M2). F2 case `read-refusal` (parked wait, fence refuses it, token
  requested before the resume runs: ends once with cs::fenced, readers_ empty; mutant M3
  strata:bae37d1e). Locally M2 fails 3 checks; M3 segfaults (the stale `linked` unlinks from the
  cleared readers_: UB, no FAIL line possible before it). N2 (await_resume clears `handle`) and N3
  (destructor unlinks under mu_ before resetting the callback) done; N1, N4 left alone.
  Class: one claim per waiter (wake, refusal, cancel); sites: wake_readers, fail_waiters,
  cancelled(), destructor, registration: read-race, read-refusal, read-registration cover them.

## Next

1. The lead rules on "Blocked on" below; under option 1 the round is evidenced, CI pending.
2. Pushed strata:20fd03c8; CI (suite macos-arm64, linux-tsan) running: check `campaign brief`.

## Blocked on

- Answered (lead, 2026-12-27): option 1. Premise verified at consensus driver.h:1156; A1 now names the apply wait via `wait_applied` (quest file amended on master). Land on CI green.

Lead: the quest's premise. At strata's consensus pin (consensus:f6bc2785), `Driver::read` itself
completes only once consensus's applied index reaches the read index (driver.h `settle`, Kind::read:
`w.applied_index() >= *x->read_index`), and consensus's applied index is strata's own report,
sent after its `applied_.store` (range_work -> notify_applied; adopt before `activated`). At a
follower, consensus also refuses NotLeader `election_max` after the forward when apply lags
(consensus docs/mechanisms/follower-read.md). So once the probe returns, `applied_ >= ready.index`
(or `refused_` is set, the damaged path), and `applied_at` never parks: a read behind a held or
stalled apply waits in the probe, which already ends by the token. Shown by follower-read-cancel:
the read ends cancelled with `reads_waiting() == 0`, and its read_applied half passes at the mutant
too; A1's "parks a read_applied ... readers_ no longer holds it" cannot happen as written.
Options:
1. Land this round (recommended): the token reaches the apply wait by construction, not by a
   cross-library ordering invariant; zero cost unless it parks. A1 is proven on the apply wait
   alone (`wait_applied`, a STRATA_GROUP_TEST_HOOKS hook) with the mutant failing; the criterion's
   wording moves from "read_applied parks" to "the apply wait parks". request-deadline's A8 row
   cites both: the probe's token and this one.
2. Delete the wait: replace `applied_at` by the invariant (refused_ else applied_ >= ready.index,
   else logic_error) and remove readers_, applied_waiter and wake_readers. Simplest shape, but it
   rests on that invariant across install, repair and recovery forever; needs its own proof.
3. Drop the quest: request-deadline's A8 row cites consensus's follower-read deadline and the
   probe's token.

## Evidence

Jobs prove criteria by their tags (`--for A1`); paste `campaign brief`'s generated table here.
Write the rows of [artifact], [decision] and [manual] criteria (a `path`, a decision id, who
checked what). A row cites only what proves its criterion: every job it names passed at the code,
or is a fails-without result that still holds; a proof job still running stays in its row, where
`land` waits for it. Name the other jobs you examined, failures included, below the table (`campaign brief`
lists failed jobs no journal names), and answer each message by its id (msg-N).

| Criterion | Evidence |
|---|---|
| A1 | 261227-092343-8e659a; fails without: 261227-092351-133c8d |
| A2 | 261227-092347-8a4f52; CI suite and linux-tsan at strata:20fd03c8 (running) |
| A3 | CI run 52143768891 at 8ff48815: running (20fd03c8's 52129717275 was green) |
| round 2 note | M2 failed 3 checks (exit 1); M3 segfaults (exit 139): the stale `linked` unlinks from a cleared readers_, UB before any FAIL line can print |
| round 2 (F1) | read-registration 261227-111720-606e4d; fails without M2 (strata:6b1f3ff9): 261227-111722-a6736a |
| round 2 (F2) | read-refusal 261227-111708-858376; fails without M3 (strata:bae37d1e): 261227-111711-6e0f1d |
| round 2 suite | group_lifetime_test at 8ff48815: 261227-111713-091e4c |

Job logs: 8e659a "read ended in 0.074 ms (0 parked in readers_), the apply wait in 0.078 ms";
8a4f52 "1000 rounds, 413 woken by apply, 587 cancelled"; 133c8d (mutant) fails 4 checks of the
apply wait, while its read_applied half passes: the probe, not readers_, holds the read.

## Result

strata:20fd03c8: `applied_at(index, token)`; the waiter's readers_ entry is the claim (wake,
refusal or cancel posts the one resume); `reads_waiting()`; test hook `wait_applied`. How it works:
strata docs/mechanisms/replication-group.md, "A linearizable read". Open: the premise ruling
(Blocked on); install activation stores applied_ without wake_readers (moot while the wait never
parks; the next entry's wake covers it).

## Rulings I made

- Shape: the Driver's `Call` (claim then post) and core's `pin_awaiter` (callback registered in
  await_suspend, reset in await_resume). The claim is the `readers_` entry under `mu_`, a `linked`
  flag beside it; wake_readers, fail_waiters and the cancel each clear it, so one resume.
- The callback registers before the waiter parks (outside `mu_`, since an already-requested
  token runs it inline); the park re-checks `token.requested()` under `mu_`, so no request is lost.
- Order in `settled()`: refused, then applied, then cancelled: a read already applied ignores the
  token (core pin's "need not wait is taken whatever the token").
- Error: `task::cancelled`, what consensus's Driver throws for a cancelled call.
- `~applied_waiter` unlinks a still-parked entry (a frame destroyed while parked left a dangling
  pointer in readers_ before; same class as the cancel's unlink). No test drives frame destruction.
- New observer `reads_waiting()` (readers_.size() under mu_) for A1's "readers_ no longer holds it".
- `await_suspend` returns bool (false resumes inline) instead of posting to home when settled.
- A1 runs on world.hh's inline three-voter world (a follower stalled on no_space), A2 on threads
  (lone voter, apply held in before_write) so TSan sees the cancel/wake crossing.
