# prospect-two-phase-source: journal

State: ready for review
Quest: .campaign/xapiand/quests/prospect-two-phase-source.md (the lead's; never edit it)

Keep this current and commit it with the work, so a fresh contributor can continue. `campaign
status` reads State and the first step under Next. State is one of: working, waiting on jobs <ids>,
ready for review, fixing <findings>, blocked on <who>: <what>.

## Doing

One entry (a `-` bullet) per step, newest last; the live part of this journal (State, Next, Evidence,
open findings) stays under about 150 lines: `campaign journal <id> --trim` moves old entries out.

- Step 1 (code + A1 test), in the prospect worktree: `source_scorer` two-phase (operators.hh) with one cost
  choice in `approx_advance`: the lead's mean step (EMA over ~16 candidates, each step capped at 32) below
  `dense_step` (4) scans the column to the next accepted value (the column leads), else returns the next present
  ordinal untested and `matches()` tests it (the lead leads). test/two_phase_source_test.cc keeps today's scorer
  verbatim (`scan_source`) and compares both. Scratch: /Users/kronuz/code/Kronuz/Xapiand/.scratch/xapiand/prospect-two-phase-source
  (`build.sh PROSPECT BUILD` builds Xapiand at query-floor's head dd0279736, archived in xapiand-src, with
  query-floor's deps and automata a289a07 for prospect main).
- Code at prospect:3de2f67; two_phase_source_test passes locally (2448 queries compared, 1193 with matches; sparse
  lead tests 97 values for df 97 where the scan tested 19,561). operators_test ok. Mutant branch
  quest/xapiand/prospect-two-phase-source-mutant (prospect:5a6f521, matches() always true; never land).
- Xapiand at query-floor's head does not build against prospect main with Xapiand's termdict pin d7f5954
  (fielddict.hh:502 needs termdict 3f13708's cursor::seek(from, visit)). A cmake -D override
  (FETCHCONTENT_SOURCE_DIR_TERMDICT, no Xapiand file edit) supplies 3f13708 for every arm; all three build.
- Calibration c1 (one strict round, S only, 40 term_range queries x search/count, scratch `calib/c1`, never
  evidence): test-only (probe) and the hybrid both cut narrow-range queries 3-10x (302/404/206 at 900-3600 s:
  2.3-4.1 ms -> 0.3-0.5 ms count). But the unbounded scan under a dense estimate lost on `304` narrow ranges
  (#29 count 0.80 test-only vs 2.78 hybrid): bursts of 304 inside the rejected stretch flip the estimate to
  dense and one scan then reads to the range. Fix prospect:7fbc1d4: the scan ahead tests at most 64 values,
  then hands back the next present ordinal untested. Wide `status:200` cells move +-15% between arms in one
  round (noise); c2 = 3 rounds x 6 arms (main, test-only, budget 16/64/unbounded, step 12) is running.

## Next

1. Build and run two_phase_source_test; mutant (matches() always true) on a branch, never landed.
2. Calibrate `dense_step` on C-logs term_range (scratch knob via env, never committed): arms scan-only, test-only, hybrid.
3. A2 jobs (strict, 5 rounds + A/A): S at eef601d, at e512c5d, at the head; X.
4. A3 doc + README row; State ready for review; `campaign verify`.

## Blocked on

- msg-1146 (to the lead): the file set names test/CMakeLists.txt, which prospect lacks; tests register in the
  root CMakeLists.txt. Default taken: 3 lines added there (two_phase_source_test), nothing else; widen the set to
  CMakeLists.txt or rule otherwise.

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
