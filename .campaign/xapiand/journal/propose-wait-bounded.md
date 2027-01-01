# propose-wait-bounded: journal

State: waiting on jobs (evidence round at e848381a; ids follow) 270101-131850-661326 270101-131900-1f53ed 270101-131908-d10f2c 270101-132005-13d769 270101-132026-e5662e 270101-132030-796c69 270101-132035-5a629b 270101-132040-6f40e9
Quest: .campaign/xapiand/quests/propose-wait-bounded.md (the lead's; never edit it)

Keep this current and commit it with the work, so a fresh contributor can continue. `campaign
status` reads State and the first step under Next. State is one of: working, evidence
round at <sha>, waiting on jobs <ids>, ready for review, fixing <findings>, blocked on <who>: <what>.

## Doing

- Round 1 (strata:7a2ce763 on quest/xapiand/propose-wait-bounded, not pushed): `pending` takes the
  propose token; a cancel callback (registered before it links, as `applied_waiter`'s) unlinks it
  under `mu_` and answers `task::cancelled`; `await_ready`/`await_suspend` check the token last (a
  known answer wins). New observer `proposals_waiting()`. Test test/group/propose_token_test.cc
  (cases deadline, early, late, read); doc docs/mechanisms/group-propose-wait.md (verdict, the
  waiter's lifecycle table, read_applied).
- Local iteration (quiet light, Release, build/rel): all four cases pass. Mutant `pending p{*this, {}}`
  (the wait ignores the token, the base's behavior): deadline, early, late FAIL ("unanswered");
  read passes (read_applied needed no change). Neighbors adopt_waiters, lifetime, voters,
  close_mode at the fix: 12/12 ctest rows pass (local, Release).
- msg-1 (lead widened the file set to strata's CMakeLists.txt): registration committed at
  strata:44af49ee. Mutant for fails-without: strata:02603477 on branch
  mutant/propose-wait-bounded-token (child of 44af49ee; `pending p{*this, {}}`).

- Fix round 1 (correctness review CHANGES at 44af49ee: F1, F2 test gaps; N1, N2 nits), at
  strata:e848381a. New cases in test/group/propose_token_test.cc, registered in CMakeLists.txt:
  - `race [rounds]` (F1, N1): the reviewer's propose-race probe as a suite case, a lone voter with
    loop and chore on real threads (`threads::driven`, own thread-safe `started`), four modes per
    round; mode 2 delays the cancel 0-900 us by round, so the apply wins some ties (local Release
    400 rounds: 83 applied, 17 cancelled at once; 91 cancels before the link).
  - `suspend` (F2): new hook `before_cancel_callback` (STRATA_GROUP_TEST_HOOKS, group.hh) in
    await_suspend before the callback registers requests the token; only await_suspend's check
    answers it.
  - N2: docs/mechanisms/group-propose-wait.md Tests section names both.
- Mutants (children of e848381a): strata:c82bede9 mutant/propose-wait-bounded-nolock
  (`pending::cancelled()` without `mu_`); strata:7e57c53a mutant/propose-wait-bounded-nosuspendcheck
  (await_suspend's token check removed). Local Release at nosuspendcheck: suspend FAILs
  ("unanswered"), race FAILs round 7; early passes, as the reviewer found.

## Next

1. When the jobs end: paste `campaign brief`'s Evidence table, confirm each finding's jobs below;
   on all green set State "ready for review" (lead: `campaign accept propose-wait-bounded
   correctness --confirm F1=... --confirm F2=...`).

## Findings (correctness review at 44af49ee)

| ID | Fix | Jobs to confirm |
|---|---|---|
| F1 | case `race` (threads; TSan sees a claim outside `mu_`) | pass: 270101-132005-13d769 (A3 TSan 25x, race included); fails without at nolock strata:c82bede9: 270101-131908-d10f2c (TSan, race 10x) |
| F2 | case `suspend` (hook `before_cancel_callback`) | pass: 270101-131850-661326 (six cases, Release); fails without at nosuspendcheck strata:7e57c53a: 270101-131900-1f53ed |
| N1 | mode 2 delays the cancel 0-900 us by round: both outcomes | local Release: 83 applied, 17 cancelled of 100 ties |
| N2 | doc Tests section names suspend and race | docs/mechanisms/group-propose-wait.md |

Class (F1, F2): a quorum waiter is claimed once, under `mu_`, across threads. Sites: answer_waiter,
answer_covered, fail_waiters, pending::cancelled, ~pending's unlink, and await_suspend's token
check (registration window). race covers answer_waiter vs cancelled (modes 0-2) and the
registration window (mode 3); suspend covers the registration window deterministically;
answer_covered and fail_waiters share `mu_` with cancelled, checked by code read (review), their
single-thread answers covered by adopt_waiters and close_mode.

## Lead: please cancel (I do not cancel jobs)

- 270101-123147-3b3702 (old A3 at 44af49ee) and 270101-131914-e22955 (its copy at e848381a, queued
  before I saw the timing): `group_lifetime` runs ~170 s under TSan (3b3702: 6 runs in 1024 s), so
  25x cannot fit 30 min; 3b3702 was voided at its cap once and requeued. Replaced by A3 (a)
  13d769 and the four `group_lifetime` shards (R5).

## Blocked on

Nothing.

## Evidence

| Criterion | Evidence |
|---|---|
| A1 | 270101-131850-661326 (six cases at e848381a); fails without at mutant strata:02603477: 270101-123130-80b1d3 (deadline), 270101-123135-f30431 (early), 270101-123141-201f26 (late); at strata:7e57c53a: 270101-131900-1f53ed (suspend) |
| A2 | include/strata/group/group.hh, docs/mechanisms/group-propose-wait.md |
| A3 | 270101-132005-13d769 (TSan 25x: propose_token incl. suspend and race, adopt_waiters, install*, lifetime_reopen_turn, voters, close_mode); group_lifetime TSan 4 x 7x: 270101-132026-e5662e, 270101-132030-796c69, 270101-132035-5a629b, 270101-132040-6f40e9; fails without (F1) at strata:c82bede9: 270101-131908-d10f2c |
| A4 | CI at the landed commit (strata branch pushed at 44af49ee) |

msg-1: answered: registration committed at strata:44af49ee, round submitted.

## Result

Pending the round's jobs. What changed: strata group.hh's quorum waiter ends at its token with
`task::cancelled`; docs: docs/mechanisms/group-propose-wait.md.

## Rulings I made

- R1 The verdict is `task::cancelled`, no new type: consensus's DRIVER.md call table gives it for a
  `propose` cancelled after acceptance ("still written and may commit (unknown outcome)") and for
  a cancelled `committed` ("the entry is unaffected"); the group's quorum wait is those two in
  one. So a cancel in either step of `group::propose` means the same unknown outcome, which
  Xapiand's contract answers 504 `unknown_outcome` (shard-rpc.md:98; `placed_in_turn` already sets
  `unapplied_` on it). Not `superseded` (claims nothing applied), `compacted` (claims an image),
  `closed` (claims the group closed).
- R2 A known answer wins over the token: at registration, `recent_`, the refusal and `covered_` are
  checked before `token.requested()`, as `applied_waiter::settled` orders them.
- R3 read_applied: no code change. Both its waits take the token (Driver `read`, `applied_waiter`);
  the test's `read` case shows the apply wait ends at its deadline with `task::cancelled` and the
  probe by then (NotLeader at the step-down, or cancelled). Its comment now says so (A2).
- R4 A3's "group tests" scoped to the waiter paths (propose_token, adopt_waiters, install*,
  lifetime, voters, close_mode), as adopt-answers-waiters scoped its TSan job; the crash tests
  (1500 s timeouts) are CI's TSan shards.
- R5 A3 split: group_lifetime 25x under TSan is ~71 min, past a job's 30 min, and `--long` jobs
  prove nothing before landing; so the rest of the set runs 25x in one job and group_lifetime in
  four 7x shards (SHARD=1..4, 28 runs).
- R6 F2's deterministic case uses a new sync hook, `before_cancel_callback`, in await_suspend
  before `callback.emplace` (the existing `before_register` runs before await_ready, whose check
  catches the request first, so `early` passes at the mutant).
