# footprint-regression: C-wiki peak footprint back to e5864abe0's or better: find and fix the 27 MiB regression

Risk: normal. The lead writes this quest; contributors read it and never edit it. Its machine state
(status, branch, checks, reviews) is in `state.json`: `campaign status footprint-regression`.

## Outcome

Xapiand on strata's peak physical footprint (D243) while indexing C-wiki is back to Xapiand:e5864abe0's (148.2 MiB) or lower. Master b0df74f65 reads 175.2 MiB, disjoint ranges (A/B 261229-152617-0517e3), and that puts S at 1.25x X's peak, missing speed-floor's A3. The first step bisects the 96 src commits in e5864abe0..b0df74f65 and names the mechanism; the lead then widens the file set for the fix.

## Acceptance criteria

Three to five, at outcome level: `- A1 <criterion>: <the test that shows it>`. An untagged one
needs a job tagged `--for A1` passing at the landed code, often the suite; tag one `[artifact]`
(a committed `path`), `[decision]` (a PLAN.md Decisions id), `[manual]` (checked by hand) or `[ci]`
(CI green at the landed commit) when no job can show it.

- A1 [artifact] `docs/perf/footprint-regression.md`: the bisect, naming the first commit whose C-wiki peak footprint leaves e5864abe0's range, with its jobs and the mechanism measured (allocation sites or the structure that grew).
- A2 The Builder's share fixed: C-wiki peak footprint at the fix at least 10 MiB below master's median, as an A/B under strict on macOS (e5864abe0, master, the fix) with every range stated: a job tagged `--for A2`. The rest, back to e5864abe0's range, is footprint-residue's (lead, 2026-12-30).
- A3 No loss elsewhere: indexing docs/s and the query mix's p50 and p99 at the fixed commit no worse than master's beyond its noise (speed-floor's driver): a job tagged `--for A3`.
- A4 [ci] CI green at the landed commit.

## Contracts

None: an internal memory fix; no format, wire or API change.

## Decisions

Lead 2026-12-29: the metric is D243's physical footprint. If the growth is a deliberate trade (a buffer that buys speed), the journal states the trade in numbers and the lead decides.

## May land early

The bisect note (A1) alone.

## Tasks

<The steps that build the feature, one agent each: `T1 <what> (files; assignment, tier, effort;
after T0)`. Each merges into the quest branch on its own tests.>
