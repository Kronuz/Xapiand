# query-floor-table: C-wiki term/and/phrase at 0.8x X, and the prospect bump's fixed cost (split from query-floor-wiki)

Risk: normal. The lead writes this quest; contributors read it and never edit it. Its machine state
(status, branch, checks, reviews) is in `state.json`: `campaign status query-floor-table`.

## Outcome

<The behavior that exists when this quest lands, in one paragraph.>

## Acceptance criteria

Three to five, at outcome level: `- A1 <criterion>: <the test that shows it>`. An untagged one
needs a job tagged `--for A1` passing at the landed code, often the suite; tag one `[artifact]`
(a committed `path`), `[decision]` (a PLAN.md Decisions id), `[manual]` (checked by hand) or `[ci]`
(CI green at the landed commit) when no job can show it.

- A3 Before and after per class, speed-floor's driver under `strict`, five rounds, one `exclusive` run for the final table, in `docs/perf/query-floor-wiki.md`, losses stated: every C-wiki class and the C-logs agg cells at most 0.8x X at p50 and p99 on macOS; results identical (an identity test per change).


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
