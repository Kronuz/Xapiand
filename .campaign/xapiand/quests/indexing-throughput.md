# indexing-throughput: Indexing is our specialty: restructure the per-document pipeline (split from indexing-restructure)

Risk: high. The lead writes this quest; contributors read it and never edit it. Its machine state
(status, branch, checks, reviews) is in `state.json`: `campaign status indexing-throughput`.

## Outcome

<The behavior that exists when this quest lands, in one paragraph.>

## Acceptance criteria

Three to five, at outcome level: `- A1 <criterion>: <the test that shows it>`. An untagged one
needs a job tagged `--for A1` passing at the landed code, often the suite; tag one `[artifact]`
(a committed `path`), `[decision]` (a PLAN.md Decisions id), `[manual]` (checked by hand) or `[ci]`
(CI green at the landed commit) when no job can show it.

- A3 Allocation churn: allocations per document fall by at least 5x (counted, not sampled) with identical output. A Kronuz/msgpack change is its own quest in that repository, named here.
- A4 One encode: each document is encoded once on its way to strata; output identical.
- A5 Parallel per-shard write (after cluster lands): documents for different shards index concurrently; one shard's order, durability and the commit row are unchanged. A TSan run, a crash test and a mutant.
- A6 Before and after on speed-floor's driver, exclusive, macOS and Linux, five rounds, A/A beside each A/B, in `docs/perf/indexing-restructure.md`: docs/s, CPU per document, peak memory and index bytes per phase, losses stated. The final table puts indexing at least 2x X's docs/s on both corpora, or names the remaining limit with its profile.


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
