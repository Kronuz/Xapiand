# traceback-arm64-unwind: traceback: dump fence and arm64 frame-record unwind

Risk: normal. The lead writes this quest; contributors read it and never edit it. Its machine state
(status, branch, checks, reviews) is in `state.json`: `campaign status traceback-arm64-unwind`.

## Outcome

traceback's dump orders its frame loads before the owner reload (R1 of traceback-name-race: an acquire fence in the dump, release fences before the relaxed frame stores), and on arm64 outside Apple the snapshot's signal handler walks frame records instead of calling libgcc's backtrace(). A thread interrupted inside ld.so's lazy-binding trampoline no longer dies of SIGILL (FEAT_FPAC failing AUTIA1716 on a frame whose CFI misses the signing state): test_index_delete_node's arm64 deaths and a production snapshot crash, 12 of 120 runs before, 0 of 160 after (flake sweep, msg-621). R2 (A-B-A slot handoff) stays open.

## Acceptance criteria

- A1 The suite passes at the landed head: `campaign verify --for A1`.
- A2 [ci] traceback's CI is green on every platform at the landed head, arm64 included.

## Contracts

None changed.

## Decisions

- Lead (2026-12-06): a fix branch from the 2026-12-05 flake sweep (msg-621), landed as written (fix/arm64-signal-unwind); the lead read the diff.


<Internal code behind tests, unless the quest is a format, wire or public API. "None" when
everything waits for the review; `land --upto` refuses then.>

## Tasks

None: the branch is complete.
