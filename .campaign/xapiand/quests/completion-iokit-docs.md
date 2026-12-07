# completion-iokit-docs: completion: Apple Silicon IOKit barrier classification measured

Risk: low. The lead writes this quest; contributors read it and never edit it. Its machine state
(status, branch, checks, reviews) is in `state.json`: `campaign status completion-iokit-docs`.

## Outcome

completion's barrier docs record barrier-warning N6 as measured on an Apple M4: the internal SSD classifies as an internal Apple SSD and an APFS disk image warns (the 2026-12-05 flake sweep (msg-621)).

## Acceptance criteria

- A1 The suite passes at the landed head: `campaign verify --for A1`.
- A2 [ci] completion's CI is green on every platform at the landed head, arm64 included.

## Contracts

None changed.

## Decisions

- Lead (2026-12-06): a fix branch from the 2026-12-05 flake sweep (msg-621), landed as written (docs/apple-silicon-iokit); the lead read the diff.

## May land early

None.

## Tasks

None: the branch is complete.
