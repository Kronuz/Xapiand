# crc32c-fixes: crc32c: FreeBSD arm64 hardware CRC, one draw per statement

Risk: normal. The lead writes this quest; contributors read it and never edit it. Its machine state
(status, branch, checks, reviews) is in `state.json`: `campaign status crc32c-fixes`.

## Outcome

crc32c detects the CRC instructions at run time on FreeBSD arm64 (elf_aux_info), as on Linux, instead of the table (~12x slower; a FreeBSD 14.3 arm64 probe says hardware no on main, yes with the fix), and its test draws one random value per statement, so a seed draws the same cases on every compiler (the faultfs-seed hunt row; the 2026-12-05 flake sweep (msg-621)).

## Acceptance criteria

- A1 The suite passes at the landed head: `campaign verify --for A1`.
- A2 [ci] crc32c's CI is green on every platform at the landed head, arm64 included.

## Contracts

None changed.

## Decisions

- Lead (2026-12-06): a fix branch from the 2026-12-05 flake sweep (msg-621), landed as written (perf/freebsd-arm64-crc, fix/one-draw-per-statement); the lead read the diff.

## May land early

None.

## Tasks

None: the branch is complete.
