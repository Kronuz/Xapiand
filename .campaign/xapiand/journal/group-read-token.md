# group-read-token: journal

State: waiting on jobs 261227-092343-8e659a 261227-092347-8a4f52 261227-092351-133c8d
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

## Next

1. Jobs: A1 head + mutant, A2 read-race; push; `campaign verify group-read-token --for A2`.
2. The lead rules on "Blocked on" below; the round is evidenced for option 1 either way.

## Blocked on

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
| A1 | job 261227-092343-8e659a (follower-read-cancel at strata:20fd03c8); fails-without job 261227-092351-133c8d at mutant strata:7587f7e7 (applied_at drops its token) |
| A2 | job 261227-092347-8a4f52 (read-race 1000 rounds); CI suite and linux-tsan at strata:20fd03c8 (pushed; `campaign verify --for A2` queued) |
| A3 | CI green at the landed commit |

## Result

<When the round's jobs pass: what changed, its measured effect with numbers and the jobs behind them,
and what it leaves open. Results and how it works go in the docs of the repository it changed
(docs/perf/, docs/mechanisms/, a library's own); name them here. `campaign map` shows this.>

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
