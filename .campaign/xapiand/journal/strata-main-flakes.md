# strata-main-flakes: journal

State: waiting on jobs 261215-221516-8bbbe5 261215-221521-1d91f2 261215-221526-2c48dc 261215-221531-2cffc8 (ready for review at da4eca70a914)
Quest: .campaign/xapiand/quests/strata-main-flakes.md (the lead's; never edit it)

Keep this current and commit it with the work, so a fresh contributor can continue. `campaign
status` reads State and the first step under Next. State is one of: working, waiting on jobs <ids>,
ready for review, fixing <findings>, blocked on <who>: <what>.

## Doing

- Round 1 code is strata:da4eca70 (tests only, three files): A1 `after-park-slow` run in build_wait_test (gate_delay_ms 20 in gated_io); A2 `apply_through` in parallel_ingest_test plus `starved_worker` (test-local held_io, first worker seg- create held 1.5 s); A3 attach runs twice, second with the writer's first write 250 ms late, opens wait for first_write(), check `written > before`.
- Local: all three pass at da4eca70 (build under quiet light, ./build in the strata worktree); each mutant fails locally (A1 `write 4 answers before the build blocks`, A2 CHECK mismatches, A3 `5, 0 then 0 writes`).
- Mutants are local branches in the strata worktree, never pushed: scratch-mutant-a1 strata:4cd76600, scratch-mutant-a2 strata:5962f5b3, scratch-mutant-a3 strata:f8bf31ee (each = da4eca70 + the old test logic, the new case kept).
- A3 extends the existing `attach` case (CMakeLists.txt is outside the file set, so no new ctest name).

## Next

1. Wait for the jobs below; then the lead reviews and lands (strata CI at the pushed head is A4's second half).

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
| A1 | the suite 261215-221516-8bbbe5 at strata:da4eca70 (the new case passes); fails-without job 261215-221521-1d91f2 at mutant strata:4cd76600 (old after-park wait, new `after-park-slow` case kept) |
| A2 | the suite 261215-221516-8bbbe5 at strata:da4eca70 (the new case passes); fails-without job 261215-221526-2c48dc at mutant strata:5962f5b3 (apply_through = old yield loop, `starved_worker` kept) |
| A3 | the suite 261215-221516-8bbbe5 at strata:da4eca70 (the new case passes); fails-without job 261215-221531-2cffc8 at mutant strata:f8bf31ee (old `written > 0` check, delayed-writer run kept) |
| A4 | build-test job 261215-221516-8bbbe5 at strata:da4eca70; CI strata run 49733328531 (green) |

The three mutant jobs share the quest's slot (a `--slot` resubmit returned the same job: slot is not in a job's identity); the lead may split them if they collide on the build dir.

## Result

<When the round's jobs pass: what changed, its measured effect with numbers and the jobs behind them,
and what it leaves open. Results and how it works go in the docs of the repository it changed
(docs/perf/, docs/mechanisms/, a library's own); name them here. `campaign map` shows this.>

## Rulings I made

<Decisions inside the quest's scope, so the reviewer can check them.>
