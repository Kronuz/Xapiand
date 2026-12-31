# adopt-answers-waiters: journal

State: waiting on jobs 261231-162016-fe9509 261231-162026-2f15c8 261231-162035-3bbbaf 261231-162044-c81824 261231-162054-3b8ee7 261231-162103-0188ff, CI run 53047322383 (evidence round at 3fc4fb58)
Quest: .campaign/xapiand/quests/adopt-answers-waiters.md (the lead's; never edit it)

Keep this current and commit it with the work, so a fresh contributor can continue. `campaign
status` reads State and the first step under Next. State is one of: working, evidence
round at <sha>, waiting on jobs <ids>, ready for review, fixing <findings>, blocked on <who>: <what>.

## Doing

One entry (a `-` bullet) per step, newest last; the live part of this journal (State, Next, Evidence,
open findings) stays under about 150 lines: `campaign journal <id> --trim` moves old entries out.

- A1 inventory (below, "Waiters and the paths that pass them"), read at strata main b0e267e7.
- Tests: test/group/adopt_waiters_test.cc (cases quorum, reader, unregistered), world.hh's three voters at seed 21:
  the leader cut off holding a waiter at its own placement; another leads, commits two writes, both others
  checkpoint past it; healed, the cut-off replica installs at P_b >= placement. Checked at the activation's own
  step (applied == P_b, nothing past it applied), then after settle + same_digests.
- Fix in include/strata/group/group.hh: `answer_covered(through)` (covered_ = max, quorum waiters <= through
  answer cs::compacted, readers <= through resume), called at the end of `adopt` and in `adopt_damaged` before
  enter_damaged; `pending::await_ready`/`await_suspend` answer compacted when placement <= covered_ and recent_
  holds no outcome. Test seam: STRATA_GROUP_TEST_HOOKS `before_register`, awaited between placement and
  registration in `propose`.

## Waiters and the paths that pass them (A1; strata main b0e267e7, include/strata/group/group.hh)

Waiter kinds:
1. `waiters_` (:2386), `pending` (:1303): a quorum proposal registered at its placement. Answered by
   `answer_waiter` (:1381) at the exact index of each entry apply_entry applies (:1157), and by `fail_waiters`
   (:2191) at a fence, close or damage.
2. Placed, not yet registered: `outstanding_` (:2389) keeps each one's `since`; `answer_waiter` stores the outcome
   in `recent_` (:2388, :1392) for an index above the lowest `since`; registration takes it (:1332, :1344) or
   `refused_` (:1328, :1350).
3. `readers_` (:2387), `applied_waiter` (:1212): read_applied's and wait_applied's apply wait. `wake_readers`
   (:1287) resumes every reader at <= each applied entry's index; registration checks applied_ (:1254);
   `fail_waiters` refuses; the token cancels.
4. Not index-keyed, not passed by an activation: `publication_` (`release_awaiter` :1912; a flight's release,
   close, fence), `seal_awaiter` (:1016; builds end), `chore_awaiter`/`idle_awaiter` (:814, :833; the chore queue).
5. consensus's own (not strata's): staged proposals (Core `drop_staged` at step-down) and its read waiters
   (NotLeader at step-down, core_election.h); the Driver's propose waiter ends at ProposalPlaced, before strata
   registers.

Paths that move applied_ or published_ without applying entries one by one:
| Path | Moves | At main: answers the waiters it passes? |
|---|---|---|
| `adopt` (:1732), from activate_image (:2136: an install, a repair's reinstall) and recover at open (:1712, :1714: a re-found's rule 3 included) | applied_ :1761, published_ :1762 | No. waiters_ <= P_b never answered (F5); readers_ <= P_b wait for the next applied entry (forever if none); a placement <= P_b registering later parks forever. At open no waiter exists yet. |
| `adopt_damaged` (:1773) | applied_ :1779, published_ :1780 | Yes, as damage: enter_damaged -> fail_waiters answers every waiters_/readers_ entry replica_damaged; refused_ answers later registrations until the reinstall's adopt clears it (:1766), after which a placement <= P_b registering would park (closed by covered_, the reinstall's P_b >= it). |
| checkpoint publish (:1562) | published_ = max(published_, through) | Not a pass: through <= applied_, every entry applied one by one. |
| refound, repair | no path of their own: refound opens through recover -> adopt; repair reinstalls through activate_image -> adopt | as adopt |

At the fix (quest head): `answer_covered` (group.hh :1415) called by adopt (:1810) and adopt_damaged (:1821);
registration checks covered_ (:1344, :1368).

## Next

1. When the jobs end: paste `campaign brief`'s table; A4 is CI run 53047322383 at strata:3fc4fb58; then ready for
   the correctness review (high risk).

## Blocked on

Nothing.

## Evidence

Jobs prove criteria by their tags (`--for A1`); paste `campaign brief`'s generated table here.
Write the rows of [artifact], [decision] and [manual] criteria (a `path`, a decision id, who
checked what). A row cites only what proves its criterion: every job it names passed at the code,
or is a fails-without result that still holds; a proof job still running stays in its row, where
`land` waits for it. Name the other jobs you examined, failures included, below the table (`campaign brief`
lists failed jobs no journal names), and answer each message by its id (msg-N).

| Criterion | Evidence |
|---|---|
| A1 [artifact] | this journal, "Waiters and the paths that pass them" (each waiter kind and each path at file:line, verdicts); the rule in strata docs/mechanisms/install-activation.md, "Waiters the image covers" |
| A2 | 261231-162016-fe9509 (the three cases at strata:3fc4fb58); fails without at 67be24c0 (no covered answer at all): 261231-162026-2f15c8 quorum, 261231-162035-3bbbaf reader, 261231-162044-c81824 unregistered; at 87a3894a (registration check only removed): 261231-162054-3b8ee7 unregistered |
| A3 | 261231-162103-0188ff (TSan, ctest -R '^group_(adopt_waiters|install)' --repeat until-fail:25 -j3) |
| A4 | CI run 53047322383 at strata:3fc4fb58 (queued) |

Local runs under `quiet light` (not evidence): the three cases pass at the fix; at the 67be24c0 mutant each prints
its FAIL lines (quorum 3, reader 4, unregistered 3: "the activation answers the waiter it covers", "... once
settled", unanswered/parked). At 87a3894a only unregistered fails (3 FAIL lines); quorum and reader pass, so
the registration check is load-bearing for the late registration alone. Mutant branch quest/xapiand/adopt-answers-waiters-mutant (strata, pushed; never
lands): its push started CI run 53047329126, cancelled at once (a mutant's CI result proves nothing and the
runners are shared).

## Result

<When the round's jobs pass: what changed, its measured effect with numbers and the jobs behind them,
and what it leaves open. Results and how it works go in the docs of the repository it changed
(docs/perf/, docs/mechanisms/, a library's own); name them here. `campaign map` shows this.>

## Rulings I made

- R1 adopt_damaged answers covered waiters compacted too (before enter_damaged refuses the rest): one rule for
  every path that passes entries unapplied, and covered_ then also holds for a registration after the
  reinstall clears refused_.
- R2 The unregistered case needs a seam between placement and registration (single-threaded world: no natural
  window); `before_register` is a STRATA_GROUP_TEST_HOOKS hook, compiled out of every other build.
- R3 No lifecycle table round: covered_ is one monotone watermark under mu_ in the shape the lead ruled
  (D247, option 1), not a new state machine; its rule is in docs/mechanisms/install-activation.md.
