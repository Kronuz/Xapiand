# one-draw-string-similarity: string-similarity: one random draw per statement

Risk: low. The lead writes this quest; contributors read it and never edit it. Its machine state
(status, branch, checks, reviews) is in `state.json`: `campaign status one-draw-string-similarity`.

## Outcome

string-similarity's tests, benches and tools draw at most one random value per statement, so one seed draws the same cases on every compiler (gcc evaluates function arguments in another order than clang): the faultfs-seed hunt row, from the 2026-12-05 flake sweep (msg-621). Test code only.

## Acceptance criteria

- A1 The suite passes at the landed head: `campaign verify --for A1`.
- A2 [ci] string-similarity's CI is green on every platform at the landed head, arm64 included.

## Contracts

None changed.

## Decisions

- Lead (2026-12-06): a fix branch from the 2026-12-05 flake sweep (msg-621), landed as written (fix/one-draw-per-statement); the lead read the diff.

## May land early

None.

## Tasks

None: the branch is complete.
