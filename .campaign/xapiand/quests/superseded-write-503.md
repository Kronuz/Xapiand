# superseded-write-503: A write another term's entry superseded answers a retryable 503, not 500

Risk: normal. The lead writes this quest; contributors read it and never edit it. Its machine state
(status, branch, checks, reviews) is in `state.json`: `campaign status superseded-write-503`.

## Outcome

deposed-turn-held's open finding F-superseded-500 (its journal, "Open findings", run12 of tests/test_deposed_turn.py
CASE install): a single-entry write whose placement another term's entry took raises `cs::superseded`, which
reaches the client unmapped as a 500 "another term's entry committed at the placement". It applied nothing, so the
answer is a retryable 503. After this quest both consensus verdicts of a write's proposal (`superseded`, nothing
applied; `compacted`, outcome unknown) map in one place, `propose_entry` (src/database/shard_group.cc), and
handler.cc `propose_final`'s own `catch (superseded)` is gone.

## Acceptance criteria

- A1 A test drives a single-entry write into `superseded` (deposed-turn-held's XAPIAND_TURN_HOLD switch, CASE install
  or a shard_group unit case) and checks a 503 with Retry-After and the superseded text, never 500; it fails without
  the fix (a mutant job with a FAIL line).
- A2 [artifact] One mapping site: `propose_entry` maps both verdicts; `propose_final` holds no catch for either; the
  journal lists every caller of propose_entry/propose_final with what each now answers.
- A3 [ci] CI green at the landed commit.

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
