# propose-wait-bounded review: correctness

Commit: strata:44af49ee3e6b9ce65bffd0e47bff211e675f55de
Verdict: CHANGES
Date: 2027-01-01

## Evidence I relied on

- 270101-123124-95340f (done 0): the four propose_token cases pass at the fix.
- 270101-123130-80b1d3, -123135-f30431, -123141-201f26 (done 1, fails-without): deadline, early and
  late fail at mutant strata:02603477 (`pending p{*this, {}}`).
- 270101-123147-3b3702 (A3 TSan 25x) was still running when I wrote this. It cannot settle the
  concurrency risk anyway: every test in its set runs the group's loop and chore on
  `task::inline_scheduler` (test/group/world.hh:151), one thread, so none of its runs puts the new
  cancel callback on another thread from `answer_waiter`, `answer_covered` or `fail_waiters`.

## What I checked myself

Code, at the commit:

- Lifetimes. The callback lives in `pending`, in the propose frame; the frame cannot be copied or
  moved (group.hh:1331-1332). It is reset in `await_resume` (1408) and in `~pending` (1339), both
  outside `mu_`. `task::cancel_callback` follows `std::stop_callback`: it deregisters and waits for
  a callback still running on another thread (.deps/task-src/task/cancel.hh:168-186, 368-370), so
  `cancelled()` never runs on a freed frame. It also never deadlocks: the group never requests a
  token under `mu_` (no `.request(` in include/strata/group). The `handle` and `home` written before
  `callback.emplace` are published by the token's lock bit.
- Claim. Every site that removes a waiter takes `mu_` and clears `linked` before it posts:
  `answer_waiter` (1449-1456), `answer_covered` (1467-1474), `fail_waiters` (2283-2288),
  `cancelled()` (1412-1418) and `~pending`'s `unlink`. So at most one answer and one resume.
  `await_ready` returns true without registering the callback, and `await_resume` resets an empty
  optional. Exceptions from `place` leave before `await_suspend` and unclaim in the destructor.
- Honesty. A known answer wins over the token: await_ready checks refused, recent, covered, then
  the token; await_suspend checks recent, refused, covered, then the token (1355-1402). A linked
  waiter that the token takes has no answer known on this replica. `task::cancelled` matches
  consensus DRIVER.md:183-184 (.deps/consensus-src/docs/DRIVER.md). Xapiand's `placed_in_turn`
  (src/database/shard.cc:1294-1302) catches `task::cancelled` and sets `unapplied_`; `propose_entry`
  (src/database/shard_group.cc:1153) passes it through as `error`. No path now answers
  `task::cancelled` where a verdict is known.
- Unchanged paths. `ack::none` (group.hh:403-407) is untouched. `place` still gets the token; the
  waiter holds a copy taken before the move (408-409). `submit.hh:78` passes an empty token, so it
  behaves as before. `read_applied` (426-427) already passed the token to `Driver::read` and to
  `applied_waiter`, and R3's claim that it needs no change holds.

Probes: scripts in `.scratch/xapiand/review-propose-wait-bounded-correctness/` (`run.sh MODE N`
patches `propose_race.inc` into test/group/lifetime_test.cc in a fresh checkout and builds
`group_lifetime_test` under TSan). `propose-race` follows lifetime_test's `read-race`, with a lone
voter on real threads and each round's apply held. It runs four modes: cancel then release;
release, applied, then cancel; both at once from two threads; and a cancel from another thread
the moment the entry is placed, racing registration. It checks that the write answers exactly
once with its verdict or `task::cancelled` (always `task::cancelled` when the cancel came first),
that the entry applies either way, and that `proposals_waiting() == 0`.

- 270101-124543-1d3c79 (fix, done 0): 5 × 400 rounds, TSan clean, 100 answered by apply and 300
  cancelled per run, 79-86 cancels before the link per run.
- 270101-123755-0b0800 (fix, first run): all 5 runs printed `lifetime: ok`. It exited 127 only
  because I edited run.sh while zsh was reading it; 1d3c79 is the clean rerun.
- 270101-123757-fa47aa (mutant: `pending::cancelled()` without `mu_`, exit 134): TSan data race in
  run 1, `answer_waiter` group.hh:1448 on the chore thread against `pending::unlink()`
  group.hh:1423 from `cancelled()` 1414 on the requester. The probe reaches the race.
- 270101-123843-b6a6af (mutant: await_suspend's `token.requested()` block, group.hh:1397-1402,
  removed, exit 1): all four `group_propose_token_test` cases pass ("propose_token: ok" ×4), so the
  suite does not see the mutant. The probe fails it in round 3 (mode 3): "cancelled before the
  apply, the write answers task::cancelled". The cancel was lost in the registration window, and
  the write waited for its apply, which is F2's hang in small.

## Findings

| ID | Blocking | Kind | Introduced | Finding | Evidence | Fix | Class | Regression |
|---|---|---|---|---|---|---|---|---|
| F1 | yes | gap | this branch | The new cancel callback runs on the requester's thread against `answer_waiter`, `answer_covered` and `fail_waiters` on the chore and loop threads. No suite test puts them on different threads: propose_token_test and A3's TSan set run on one inline scheduler. The code is right (probe 1d3c79 passes). But nothing in the suite would catch a regression to the claim, as the nolock mutant shows. | group.hh:1412-1418 vs 1446-1456; world.hh:151; probes 270101-124543-1d3c79 (pass), 270101-123757-fa47aa (mutant fails, TSan) | Add a threaded race case like `propose-race` to the suite, for example in lifetime_test next to `read-race` (that file is outside the quest's file set, so the lead widens it) or in propose_token_test with the same `driven` threads. Add it to A3's TSan job and run it fails-without at the nolock mutant. | quorum waiter claimed once under mu_ across threads | "" |
| F2 | yes | gap | this branch | await_suspend's token check (group.hh:1397-1402) is what makes "a request it misses is seen here" hold. No suite test fails without it: single-threaded, await_ready's check (1365) catches every early request first. Across threads the window is reachable, and losing it brings back F2's unbounded wait. | probe 270101-123843-b6a6af: propose_token ok ×4 at the mutant; propose-race round 3 fails | The F1 test's registration-race mode covers it: make it a fails-without at this mutant. Or add a deterministic case that requests the token between await_ready and the callback's registration, for example a STRATA_GROUP_TEST_HOOKS hook in await_suspend before `callback.emplace`. | quorum waiter claimed once under mu_ across threads | "" |
| N1 | no | nit | this branch | In every probe run, the "both at once" mode ended with `task::cancelled`: the cancel thread always beat the held apply's release. The apply-wins side of a true tie is reached only through mode 1. TSan's happens-before checks cover the shared state either way. | 1d3c79 counts (100 applied = mode 1 only) | Optional: spin the release thread too, or yield before the cancel. | | |
| N2 | no | nit | this branch | The doc's Tests section (group-propose-wait.md) lists only the single-threaded cases. Name the race case there once F1 lands. | docs/mechanisms/group-propose-wait.md:68-79 | Doc line with the F1 test. | | |

## Not run

I did not run A3's TSan job (3b3702, still running at writing) or CI (A4, running); I did not
probe a frame destroyed while parked with a cancel in flight (a pre-existing shape that
`answer_waiter` shares); I did not run Xapiand's F2 end-to-end probe (both followers killed, turn
bound, node stop), which belongs to the Xapiand-side quest that consumes this. My probes ran on
this macOS host only.
