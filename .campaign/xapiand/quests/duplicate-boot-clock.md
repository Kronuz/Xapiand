# duplicate-boot-clock: A supervisor's restart after a leader re-election is admitted: DuplicateClock restarts at the first answer naming an election

Risk: high. The lead writes this quest; contributors read it and never edit it. Its machine state
(status, branch, checks, reviews) is in `state.json`: `campaign status duplicate-boot-clock`.

## Outcome

A node restarted by its supervisor after a clean exit is admitted when the root leader is
re-elected around its first hello: `DuplicateClock` (src/cluster/membership_admission.cc) treats a
start taken from a refusal that names no election as provisional, and restarts the clock at the
first answer that names one, so a clock started under election E1 never ends inside E2's 2 s
window. A real duplicate (a hot copy of a running node) is still refused: it exits within 2.5 s
of its first keepalive answer, inside leader_changes' 3 s. No wire change. Found by cluster-flakes
(process_three, 261223-135909-8835a3; cert_renewal_process_crash, 261223-154251-374604); repro
~/.scratch/xapiand/cluster-flakes/duplicate_clock_repro.cc prints DEFECT (exit 1) at master.

## Acceptance criteria

Three to five, at outcome level: `- A1 <criterion>: <the test that shows it>`. An untagged one
needs a job tagged `--for A1` passing at the landed code, often the suite; tag one `[artifact]`
(a committed `path`), `[decision]` (a PLAN.md Decisions id), `[manual]` (checked by hand) or `[ci]`
(CI green at the landed commit) when no job can show it.

- A1 test_membership's test_retry gains the re-election case (the repro's sequence: refusal with no election, answer naming E1, re-election E2, restart admitted) and fails at the base; the `since == t0` expectation after a named answer is replaced by the restarted clock's value.
- A2 A hot copy of a running node is still refused within the bound, through E1 and through a re-election: a test that checks the refusal and its time, plus one mutant (the restart applied to a named start too) the tests kill.
- A3 The suite passes at the landed code, with cluster_process_three and cluster_cert_renewal_process_crash 10 of 10 beside a full suite (one job, `--cpus 8`).
- A4 [ci] CI green at the landed commit.

## Contracts

None beyond the behavior in Outcome; no wire change.

## Decisions

- Lead, 2026-12-23 (cluster-flakes' split): option (b) of cluster-flakes' journal, an unnamed start is provisional, over (a), the refusing hello naming its election (a wire change). Correctness review: can a duplicate escape refusal by riding re-elections (a leader flapping every 2 s), and does a restart's admission ever overlap a live copy's keepalives.

## May land early

None.

## Tasks

One contributor: implementation, strong tier, high effort. (files; assignment, tier, effort;
after T0)`. Each merges into the quest branch on its own tests.>
