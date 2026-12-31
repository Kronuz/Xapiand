# adopt-answers-waiters review: correctness

Commit: strata:3fc4fb58732a17f998865c36960ce186eef979b5
Verdict: APPROVE
Date: 2026-12-31

## Evidence I relied on

- 261231-162016-fe9509 (strata:3fc4fb58): the three cases pass.
- Fails-without at 67be24c0 (both `answer_covered` calls and the registration check removed), each
  failing for the right reason: 261231-162026-2f15c8 quorum ("the activation answers the waiter it
  covers", "... once settled", "the quorum waiter answers compacted: unanswered"); 261231-162035-3bbbaf
  reader ("the apply wait resumes applied: parked", "readers_ holds no wait"); 261231-162044-c81824
  unregistered ("the late registration answers compacted: unanswered"). At 87a3894a (registration
  check alone removed): 261231-162054-3b8ee7 unregistered fails the same way, so the check is
  load-bearing for the late registration. Every failure is the waiter left unanswered, never a setup
  check (the placement, the cut-off, the checkpoints and the install all passed).
- 261231-162103-0188ff (A3): TSan, `group_(adopt_waiters|install)` 11 tests x25 -j3, all passed. The
  job shares the slot's `.deps`, but its log rebuilds the dependency objects (workpool, zstd: 32
  compile lines) under the TSan flags, so the binaries are one flavor.

## What I checked myself

Read, at strata:3fc4fb58, include/strata/group/group.hh: `pending` (:1303-1395), `answer_waiter`
(:1398), `answer_covered` (:1415), `applied_waiter` and `wake_readers` (:1212-1300), `read_applied`
(:419), `adopt`/`adopt_damaged` (:1768-1828), `activate_image` (:2168), `fail_waiters` (:2229),
`enter_damaged` (:2266), drain's damaged refusal (:1065-1088), `validate`/`activate` (:670-708).
No probe job: every question settled from the code and the jobs above.

1. Compacted is the true answer. After `adopt` at P_b nothing at or below P_b applies again: the
   activation runs on the chore after the ranges queued below the boundary (`activate`, :692), and
   consensus delivers past it; a new placement is above the log, so above every P_b `covered_` holds.
   A waiter at i <= P_b may be another term's entry in the image (the quorum test is exactly that: the
   deposed leader's term-t placement, overwritten in the new term); consensus's `compacted` is "below
   the retained log, its term unknown" (consensus driver.h:78, DRIVER.md:25), an indeterminate answer,
   which is what this replica knows. `recent_` is checked before `covered_` at registration, so an
   outcome apply recorded before the activation still wins. No double answer: every answer erases the
   entry and clears `linked` under `mu_`; `answer_waiter` and `fail_waiters` find nothing it took.
2. No window. `covered_` is written and the sweep of `waiters_` runs in one `mu_` section; both
   registration checks read `covered_` under `mu_`. A registration before the section lands in
   `waiters_` and is swept; one after it reads `covered_`. A reader registering after
   `applied_.store(P_b)` is settled by `applied_ >= index`; one before it is in `readers_` when
   `wake_readers` runs. `adopt_damaged` sweeps the covered quorum waiters and readers first;
   `enter_damaged`'s `fail_waiters` then answers only what is left (above P_b) and sets `refused_`: one
   answer each.
3. Readers woken at <= P_b resume on their own scheduler and run `fn` through `on_chore`, a later
   chore item than the activation's, which ends only after `files_.recover`, the state and strata's
   install: they read the image, never an entry past its volumes. In `adopt_damaged`, the woken
   readers' `on_chore` item meets `damaged_` (set in the same chore item) and drain refuses it
   (`refuse_damaged`, replica_damaged), so no read is served from a damaged replica.
4. The `before_register` hook and its `co_await` sit under `#ifdef STRATA_GROUP_TEST_HOOKS` (group.hh
   :49, :408), defined only by test translation units (adopt_waiters_test.cc :11 and three others,
   CMakeLists.txt :260); the production `propose` is unchanged. The production cost is one compare
   under the `mu_` registration already takes.

## Findings

| ID | Blocking | Kind | Introduced | Finding | Evidence | Fix | Class | Regression |
|---|---|---|---|---|---|---|---|---|
| N1 | no | gap | this branch | `adopt_damaged`'s `answer_covered` (group.hh:1818) has no test, and no test fails with it alone removed: the three cases run the healthy `adopt`. Without it nothing waits forever (`enter_damaged` answers every waiter replica_damaged and sets `refused_`; the reinstall's own `adopt` sets `covered_`), so it changes only which indeterminate error a covered waiter gets. Its one extra effect: when a damaged replica's reinstall lands below the damaged P_b (`validate` accepts a damaged replica at or below applied, :673), an unregistered placement in (P_b', P_b] answers `compacted` at registration although apply will reach it. Still within the contract (indeterminate), only less precise. | group.hh:1818, :673, :2266 | Either a fourth case (an activation whose staged file fails its check, a quorum waiter at <= P_b answering compacted) or drop the call and the install-activation.md sentence that claims it; R1's reason (covered_ after the reinstall) is already met by the reinstall's adopt. | covered waiters answered | "" |
| N2 | no | nit | this branch | install-activation.md's table says a reader at <= P_b "resumed, applied at P_b"; on the damaged path it resumes and then gets replica_damaged from the chore's refusal. True for `read_applied`, worth a clause. | install-activation.md, "Waiters the image covers"; group.hh:1081 | One clause in the table. | docs | "" |

## Not run

- No probe of the damaged activation path (N1): settled by reading, not by a run; N1 is non-blocking
  because the waiters there are answered either way.
- A4: strata CI run 53047322383 at 3fc4fb58 was still queued when I wrote this; the tool's check
  carries it, not this review.
- No multi-threaded interleaving test of a registration racing `answer_covered`: world.hh is
  single-threaded; the race is settled by the shared `mu_` section (point 2), and TSan ran clean.
- Session title: I ran as a subagent of the lead, not my own session.
