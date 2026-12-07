# fst-neon-label: fst: NEON label search on arm64

Risk: normal. The lead writes this quest; contributors read it and never edit it. Its machine state
(status, branch, checks, reviews) is in `state.json`: `campaign status fst-neon-label`.

## Outcome

fst searches a node's labels with NEON on arm64, as it does with SSE2 on x86-64 (the same 16-byte loads inside the trailer's padding): lookups 128.9 to 98.0 ns, 24% faster, 8 interleaved rounds with disjoint ranges (the 2026-12-05 flake sweep (msg-621)).

## Acceptance criteria

- A1 The suite passes at the landed head: `campaign verify --for A1`.
- A2 [ci] fst's CI is green on every platform at the landed head, arm64 included.

## Contracts

None changed.

## Decisions

- Lead (2026-12-06): a fix branch from the 2026-12-05 flake sweep (msg-621), landed as written (perf/neon-find-label); the lead read the diff.

## May land early

None.

## Tasks

None: the branch is complete.
