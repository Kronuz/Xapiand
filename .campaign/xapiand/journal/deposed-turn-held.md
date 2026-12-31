# deposed-turn-held: journal

State: working: root-causing the holder (local reproduction with stage instrumentation)
Quest: .campaign/xapiand/quests/deposed-turn-held.md (the lead's; never edit it)

Keep this current and commit it with the work, so a fresh contributor can continue. `campaign
status` reads State and the first step under Next. State is one of: working, evidence
round at <sha>, waiting on jobs <ids>, ready for review, fixing <findings>, blocked on <who>: <what>.

## Doing

One entry (a `-` bullet) per step, newest last; the live part of this journal (State, Next, Evidence,
open findings) stays under about 150 lines: `campaign journal <id> --trim` moves old entries out.

- Forensics (seed 151, job 261230-200104-f58831 a1): node2 led `gate` in term 1; exactly one HTTP request was
  unanswered at its SIGSTOP (3529 arrivals, 3528 answers): a prefix `GET /gate/k7` at 09:10:57. It never answers:
  shutdown at 09:20:56 still reports "HTTP is busy". The turn is held throughout (autocommit busy every 30 s), so the
  GET is the holder or is stuck beside it. A prefix GET's turn: `ShardEndpoint::fresh` (pool.cc:467) ->
  `take_turn` (pool.cc:390; caught_up only when `unapplied_`) -> `engine_->refresh()`, a chore that runs on the
  group's chore behind its applies (test_pool `test_a_group_index_is_used_on_its_chore`).
- Unbounded awaits under a turn found by reading (strata b0d2321f, consensus 1f288fc): strata `group::propose`'s
  `co_await p` after placement ignores the token (ends at this replica's apply of the placement index);
  `read_applied`'s `applied_at` and `on_chore` ignore it; `read_caught_up` (the ready point, ensure_ready under a
  write's turn) passes no token at all; `checkpoint_held` waits `release_since` for a Sending flight's release, a
  leader-side event (commit's checkpoint and the pressure checkpoint run under a turn); the strata chore queue halts
  while `hold_`/`installing_`/`stalled_`/`build_parked_`, and a refresh queued behind it waits with it.
- Probe: tests/test_deposed_turn.py (3 processes, load on every node, SIGSTOP the `dt` leader 5-8 s per round, the
  deposed node must serve within 16 s, every node stops within 40 s) over a build with temporary stage
  instrumentation (~/.scratch/xapiand/deposed-turn-held/xstage-instrumentation.patch, never committed): a busy
  refusal prints the holder's stage.

## Next

1. Build, run the probe under quiet light; read the XSTAGE lines of a stuck round.
2. Prove the holder with a deterministic switch, then fix at the mechanism.

## Blocked on

<What, and who decides. "Nothing" when nothing.>

## Evidence

Jobs prove criteria by their tags (`--for A1`); paste `campaign brief`'s generated table here.
Write the rows of [artifact], [decision] and [manual] criteria (a `path`, a decision id, who
checked what). A row cites only what proves its criterion: every job it names passed at the code,
or is a fails-without result that still holds; a proof job still running stays in its row, where
`land` waits for it. Name the other jobs you examined, failures included, below the table (`campaign brief`
lists failed jobs no journal names), and answer each message by its id (msg-N).

| Criterion | Evidence |
|---|---|
| <A1> | <from `campaign brief`> |

## Result

<When the round's jobs pass: what changed, its measured effect with numbers and the jobs behind them,
and what it leaves open. Results and how it works go in the docs of the repository it changed
(docs/perf/, docs/mechanisms/, a library's own); name them here. `campaign map` shows this.>

## Rulings I made

<Decisions inside the quest's scope, so the reviewer can check them.>
