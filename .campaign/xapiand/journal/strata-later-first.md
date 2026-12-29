# strata-later-first: journal

State: waiting on jobs 261216-003338-9d5dbf 261216-003439-d47713 261216-003402-39086f
Quest: .campaign/xapiand/quests/strata-later-first.md (the lead's; never edit it)

Keep this current and commit it with the work, so a fresh contributor can continue. `campaign
status` reads State and the first step under Next. State is one of: working, waiting on jobs <ids>,
ready for review, fixing <findings>, blocked on <who>: <what>.

## Doing

One entry (a `-` bullet) per step, newest last; the live part of this journal (State, Next, Evidence,
open findings) stays under about 150 lines: `campaign journal <id> --trim` moves old entries out.

- Applied ~/.scratch/xapiand/later-first/proposed-fix.patch (strata:b288d7f4): the later-first loop stops at the later rotation (`builds.posted` past the seal's build), then waits for the re-wake.
- Added the permanent case `later-first-slow` (part of the full run, inline too): `gated_io::later_delay_ms` delays a worker's `seg-` create after the gate fired, run at 3 ms and 30 ms.
- Mutant strata:510a4322 restores the old loop and keeps the delayed case; locally it prints FAIL lines at 3 and 30 ms (twice). strata:643a37c3 restores the fix (head). Pushed once.
- Local: fixed loop passes later-first, later-first-slow x3, full and inline runs.

## Next

1. When the jobs end: check them, fill the Evidence rows, record the CI run id. Nothing else.
2. Cancelled by the tool, not by me: 261216-003349-149917 and 261216-003413-d739d0 (fails-without at strata:510a4322, an ancestor of the head: the revert commit changed the test, so it can no longer hold). Superseded by 261216-003439-d47713 at e43cffb5 (child of the head, never pushed; recorded in ~/.scratch/xapiand/later-first/mutant-commit.txt).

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
| A1 | 261216-003338-9d5dbf (passing: later-first and later-first-slow at 3, 30 ms, strata:643a37c3); 261216-003439-d47713 (fails-without at the unpushed mutant e43cffb5: old loop on top of the fix) |
| A2 | build-test via `campaign verify` (261216-003402-39086f); [ci] strata CI run 49754425672 | |

## Result

Tests only, test/group/build_wait_test.cc: the later-first loop no longer assumes the later build ends within ~8 writes; the delayed case (3, 30 ms) is permanent. Sweep numbers in ~/.scratch/xapiand/later-first/sweep.out.

## Rulings I made

- Delay values 3 and 30 ms (sweep: the old loop fails from 3 ms; 0 and 1 ms pass); the quest's 10 and 100 ms are covered by the sweep, not the permanent case.
- The mutant commit stays in the branch history (restored by strata:643a37c3); it is never pushed as its own branch.
