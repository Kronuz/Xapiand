# group-read-token review: correctness

Commit: strata:20fd03c8082b5554d04b082d145d5f52b08e7ecf
Verdict: CHANGES
Date: 2026-12-27

## Evidence I relied on

- A1 261227-092343-8e659a (follower-read-cancel at 20fd03c8) passed; its mutant 261227-092351-133c8d
  (strata:7587f7e7, `applied_at` drops its token) fails on the check it targets: "the apply wait
  ends by its token within 100 ms" (not done), then "ends with task::cancelled: no error" and
  "readers_ no longer holds it". Its read_applied half passes at the mutant too (0 parked in
  readers_): that half proves the Driver's probe, as A1's amendment says, and the `wait_applied`
  half proves the new wait.
- A2 261227-092347-8a4f52 (read-race 1000 at 20fd03c8) passed: 413 woken, 587 cancelled.
- CI 52129717275 at 20fd03c8 green, linux-tsan and ASan rows included (per the lead's brief).

## What I checked myself

Read `git diff origin/main...20fd03c8` (group.hh, lifetime_test.cc, replication-group.md), task's
`cancel_callback`/`cancel_state` (task-src/task/cancel.hh:149-200, 373-410) and the Driver's `Call`
(consensus driver.h:615-660).

Questions answered by reading:

1. One claim. Every site that takes an entry out of `readers_` does so under `mu_` and clears
   `linked` there: wake_readers (group.hh:1288), fail_waiters (group.hh:2201), cancelled() via
   unlink (group.hh:1259-1271), the destructor (group.hh:1222-1225). cancelled() posts only when it
   found `linked`. A cancel during registration: the callback is emplaced before `mu_` is taken
   (group.hh:1233), so an already-requested token runs cancelled() inline, finds it unlinked and does
   nothing; `settled()` under `mu_` then sees `token.requested()` (the requested bit is set before
   any callback runs, cancel.hh:95-113) and resumes inline with `task::cancelled`. A cancel racing
   the park either takes `mu_` first (unlinked, no-op; the park sees the request) or after (unlinks,
   posts). A cancel after a wake was posted finds it unlinked. Correct by reading on every path; the
   tests cover only part of it (F1, F2).
2. Lifetime. The callback is a member of the non-movable waiter (copy deleted, no move; address
   stable), reset in await_resume on every resumed path and in the destructor; `~cancel_callback`
   waits for a callback running on another thread (cancel.hh:168-186), so it cannot outlive the
   waiter. The destructor locks `self->mu_` after every resume (handle is never cleared): the group
   must outlive the read's frame, which ~group's contract ("no call in flight", group.hh:258) and
   `~pending` (group.hh:1305) already require (N2).
3. `settled()` order refused, applied, cancelled: a read already applied gets its answer, a refusal
   beats both, as on main. Parked, the first claimer decides. Right contract: the Driver's `Call`
   is also first-claim, and an answer already available costs no unbounded wait.
4. Values: the tests check outcomes (`task::cancelled` by type, `fn` not run, `reads_waiting()`
   zero, the 100 ms bound), not only counts. The mutant fails on its target check (above).

Probes, script `.scratch/xapiand/review-group-read-token/mutate.sh` (applies mutant M1, M2 or M3
to group.hh in the job checkout; rerun at a fix head with the same commands):

| Probe | Mutant | Command | Result |
|---|---|---|---|
| 261227-105955-591af2 | M1: cancelled() without its `linked` check | `group_lifetime_test read-race 1000` | caught: exit 138 (SIGBUS) |
| 261227-105956-40a73c | M1 under ASan | same | caught: ASan BUS, round 3 |
| 261227-105957-4732c7 | M2: `settled()` ignores `token.requested()` | follower-read-cancel; read-race 1000 | survives: both `lifetime: ok` (379 woken, 621 cancelled) |
| 261227-105957-25e810 | M3: fail_waiters leaves a refused reader `linked` | `group_lifetime_test` (every case) | survives: `lifetime: ok` |

So the wake/cancel race is guarded by read-race; the registration-time cancel and the refusal
claim are not guarded by any test.

## Findings

| ID | Blocking | Kind | Introduced | Finding | Evidence | Fix | Class | Regression |
|---|---|---|---|---|---|---|---|---|
| F1 | yes | gap | this branch | The registration-time cancel ("a cancelled one never parks", replication-group.md) is untested: with `settled()`'s `token.requested()` branch removed, an already-requested token's inline callback is a no-op and the wait parks until apply, and the whole lifetime suite still passes. | probe 261227-105957-4732c7; group.hh:1252 | A deterministic case: `wait_applied(applied() + 1, t)` with `t` already requested ends at once with `task::cancelled`, `reads_waiting() == 0`, nothing ever parked; a fails-without job on mutant M2. | one claim per waiter: every cancel path ends the wait | "" |
| F2 | yes | gap | this branch | The refusal side of the claim is untested: no test parks a reader in `readers_` when a close or fence refuses it, so dropping `r->linked = false` (after which the destructor, or a later cancel, unlinks from a cleared `readers_`) passes the whole suite. | probe 261227-105957-25e810; group.hh:2201 | A case that parks a cancellable `wait_applied`, closes (or fences) the group, then requests its token, and checks it ends once with `cs::closed` (or `fenced`), not `task::cancelled`, and `reads_waiting() == 0`; a fails-without job on mutant M3. | one claim per waiter: wake, refusal, cancel | "" |
| N1 | no | nit | this branch | read-race's "woke" holds for any error-free resume, since `applied() >= held_at` is read after the write ended: a premature wake would count as woken. Reading `applied()` in the waiter right after its resume would make it a value check. | lifetime_test.cc read_race, `const bool woke` | optional | test strength | "" |
| N2 | no | nit | this branch | `~applied_waiter` locks `self->mu_` after every resume, a group access main's waiter did not make after a refusal. Within ~group's contract, as for `~pending`. Clearing `handle` in await_resume (linked is known false there) would remove it. | group.hh:1219-1225 | optional | lifetime after resume | "" |
| N3 | no | nit | this branch | For a frame destroyed while parked, the destructor resets the callback before unlinking, so a cancel running on another thread right then can still post the dying handle. Unlinking under `mu_` first and then resetting closes that window. The journal says no test destroys a parked frame. | group.hh:1219-1225 | optional | lifetime while parked | "" |
| N4 | no | nit | main | After the apply wait, read_applied's `on_chore` hop takes no token. That is a local wait, so it stays out of this quest; noted for request-deadline's A8 inventory. | group.hh:425-430 | none here | request-bounded waits | "" |

## Not run

Whole suite and TSan locally (CI's at 20fd03c8). No test destroys a parked frame (N3). Refusal racing a
cancel from two threads (F2's case is sequential; the claim under `mu_` makes the order the only
variable). The mutant slots review-grt-m1, -m1a, -m2 and -m3 under ~/.scratch/campaign/jobs/slots
can be pruned. This review ran as a subagent, not as a titled session.
