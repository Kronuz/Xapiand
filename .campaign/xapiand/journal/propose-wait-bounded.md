# propose-wait-bounded: journal

State: waiting on jobs (evidence round at 44af49ee3e6b; ids follow) 270101-123124-95340f 270101-123130-80b1d3 270101-123135-f30431 270101-123141-201f26 270101-123147-3b3702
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

## Next

1. When the jobs end: paste `campaign brief`'s Evidence table; on all green set State "ready for review".

## Blocked on

Nothing.

## Evidence

| Criterion | Evidence |
|---|---|
| A1 | 270101-123124-95340f (four cases at the fix); fails without at mutant strata:02603477: 270101-123130-80b1d3 (deadline), 270101-123135-f30431 (early), 270101-123141-201f26 (late) |
| A2 | include/strata/group/group.hh, docs/mechanisms/group-propose-wait.md |
| A3 | 270101-123147-3b3702 (TSan 25x: propose_token, adopt_waiters, install*, lifetime, voters, close_mode) |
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
