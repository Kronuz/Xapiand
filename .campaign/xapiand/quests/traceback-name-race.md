# traceback-name-race: traceback publishes a callstack's name with release ordering

Risk: high. The lead writes this quest; contributors read it and never edit it. Its machine state
(status, branch, checks, reviews) is in `state.json`: `campaign status traceback-name-race`.

## Outcome

traceback publishes each thread's `name` so that any thread that sees the thread's entry also
sees its name: the store happens-before the publication (an atomic pointer stored with release, or
stored before the CAS that publishes the entry, read with acquire). Today `name` is a plain field
written at traceback.cc:1001 and :1013 and read at :825 with no ordering, a data race that can show
a torn or stale pointer on weak-memory hosts (arm64). Found by the D187 platform audit
(Xapiand `.scratch/xapiand/platform-audit/libraries.md`, row 7).

## Acceptance criteria

- A1 The suite passes on the running platform (the gate).
- A2 A test where threads set and clear names while another dumps callstacks repeatedly passes
  under TSan with no report; a mutant that makes the store relaxed (or plain) is reported by TSan.
  Both as jobs (the mutant with `--fails-without`).
- A3 [ci] traceback's CI is green on every platform it runs.

## Contracts

`traceback.h`'s public API is unchanged.

## Decisions

- Lead (2026-12-01): a correctness fix, pinned in Xapiand when it lands (D187); the pin rides
  `cluster`'s next pin move.

## May land early

None.

## Tasks

- T1 The ordering, the TSan test and its mutant (traceback.cc, test/**; implementation, strong, high). (files; assignment, tier, effort;
after T0)`. Each merges into the quest branch on its own tests.>
