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

- A1 Each of the four tests passes 20 of 20 runs while a full suite runs beside it at -j4 (one job, `--cpus 8`), at the landed code; fails 1 or more of 20 at the base.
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
