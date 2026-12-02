# datetime-isdigit: datetime classifies digits on unsigned chars

Risk: normal. The lead writes this quest; contributors read it and never edit it. Its machine state
(status, branch, checks, reviews) is in `state.json`: `campaign status datetime-isdigit`.

## Outcome

datetime never passes a negative `char` to the cctype classifiers: every `isdigit` (and any
other `is*` or `to*` call) on a `char` casts to `unsigned char`, as the file already does at :163
and :733. Today a byte >= 0x80 in a parsed string is undefined behavior where `char` is signed
(x86_64, macOS arm64), so results can differ by platform. Found by the D187 platform audit
(libraries.md row 8).

## Acceptance criteria

- A1 The suite passes (the gate).
- A2 A test parses strings holding bytes 0x80-0xFF at each position a digit is read, and each is
  refused (values checked, not counts), under UBSan where the build supports it. A job.
- A3 [ci] datetime's CI is green on every platform it runs.

## Contracts

`datetime.h`'s public API is unchanged.

## Decisions

- Lead (2026-12-01): a correctness fix, pinned in Xapiand with the next pin move (D187).

## May land early

None.

## Tasks

- T1 The casts and the test (implementation, economical, medium). (files; assignment, tier, effort;
after T0)`. Each merges into the quest branch on its own tests.>
