# cluster-flakes: Cluster process tests hold under suite load: their deadlines follow the mechanism they wait for

Risk: normal. The lead writes this quest; contributors read it and never edit it. Its machine state
(status, branch, checks, reviews) is in `state.json`: `campaign status cluster-flakes`.

## Outcome

The cluster process tests (tests/cluster/test_cluster_process.py: process_removed, process_three,
process_cold_lagging, process_leader_restart) pass under the full suite's load on this host and on
CI, because each deadline they wait on is derived from the mechanism it waits for (the failure
detector's suspicion and down timeouts, the election timeout, the stop timeout) and the scheduling
slack the suite measures, not a fixed wall-clock guess. Each assertion keeps its meaning: a node is
still required to be logged down, a leader still required to be known. Where a failure is a product
defect (a node that does not exit on SIGTERM, hunt.md:709), it is fixed or split as its own quest,
never absorbed by a longer deadline. Today these tests fail one suite run in two or three: three
suite runs of root-write-not-leader each failed a different one, and an A/B of 3 rounds of the 44
cluster tests failed 1 of 132 at the fix and 3 of 132 at its merge-base (261223-161317-630cbf,
261223-161318-d2b1a3).

## Acceptance criteria

Three to five, at outcome level: `- A1 <criterion>: <the test that shows it>`. An untagged one
needs a job tagged `--for A1` passing at the landed code, often the suite; tag one `[artifact]`
(a committed `path`), `[decision]` (a PLAN.md Decisions id), `[manual]` (checked by hand) or `[ci]`
(CI green at the landed commit) when no job can show it.

- A1 Each of the four tests passes 20 of 20 runs while a full suite runs beside it at -j4 (one job, `--cpus 8`), at the landed code. For each deadline changed, a fails-without probe that stalls the mechanism it waits on by a measured amount (SIGSTOP and SIGCONT of the node process for longer than the old fixed deadline's margin and shorter than the derived one, or the harness's scheduling-slack input set to the value the suite measured at load 19-30) fails at the base deadline on a FAIL line and passes at the derived one.
- A2 For each deadline changed, the test file names the mechanism and its configured timeout it derives from (a comment or a named constant read from the node's configuration), and no assertion is removed or weakened in meaning: the lead reads the diff against this rule.
- A3 The SIGTERM-after-cold-start exit failure (hunt.md:709) is reproduced alone and either fixed with a test that fails without the fix, or split to its own quest with the repro.
- A4 [ci] CI green on master at the landed commit.

## Contracts

<What this quest provides or consumes (APIs, formats, protocols), stated precisely enough that a
quest depending on it can start before it lands.>

## Decisions

<Decisions made, and by whom; open questions, naming the owner or the lead.>

## May land early

<Internal code behind tests, unless the quest is a format, wire or public API. "None" when
everything waits for the review; `land --upto` refuses then.>

## Tasks

<The steps that build the feature, one agent each: `T1 <what> (files; assignment, tier, effort;
after T0)`. Each merges into the quest branch on its own tests.>

- Lead, 2026-12-24: A1's fails-without changed from '1 or more of 20 at the base' to a stall probe per deadline: the base passed 20 of 20 beside the suite for process_removed (c60fb4), process_three (5d1cea) and process_cold_lagging (3277e4); the measured base rate (3 of 132 runs of 44 tests, d2b1a3) is too low for 20 runs of one test to show it. A3: the SIGTERM hang sampled in afd0ca run 16 is in the logger library (main in Logging::finish, msg-1); reproduce it alone and split it with the repro (the lead creates the logger quest), unless the cause is in Xapiand's own shutdown order.
- Lead, 2026-12-24, A3: the SIGTERM hang is stop-registry-task's defect (node3 got SIGTERM 5 ms after Ready, its Stop 2 waited the full 35 s for an index registry task, then the abandoned exit; repro 261224-0221xx-1b6fe8, `.scratch/xapiand/cluster-flakes/cold_alone.sh`; not a logger hang, logger pin bb4876d8). A3's split is that quest; its evidence is the repro job. Because the stop bound now adds EXIT_TAIL after the 35 s bound, a node that hits that hang would pass here: cluster-flakes lands after stop-registry-task, and its stop checks must still fail on a node log saying "did not end" or "abandoned" (the review checks this; no deadline absorbs a product defect).
- Lead, 2026-12-24: the A3 repro 261224-022103-1b6fe8 (cold_lagging alone, 40 runs at fa901fe68) met no stalled registry task in 40 runs: the hang did not reproduce alone, so A3's attribution rests on the suite's hang lines and stop-registry-task's fix (its mutant b44608 fails, 27.62 s). A3 stays after=stop-registry-task; the stop checks' deadline scan (F2) is what catches a return.
