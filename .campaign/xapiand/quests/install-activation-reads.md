# install-activation-reads: a read during an install's activation never sees an index entry whose bytes the replica's volumes lack

Risk: high (durability and concurrency: the install path). The lead writes this quest; contributors read it and
never edit it. Its machine state (status, branch, checks, reviews) is in `state.json`:
`campaign status install-activation-reads`.

## Outcome

strata's group keeps one invariant for readers: an index entry a reader can see names bytes the replica's volumes
hold. A live apply keeps it (volume bytes before the index entry, group.hh:1124-1150). An install's activation
breaks it: `activate()` (include/strata/group/install.hh:656) installs the image's index (`ix.install`, :671)
before the set's staged files replace the replica's own (:691), and the group still answers `readable()` true, so
a read in that window finds the index past its volume. Xapiand's blob-read-at-catchup caught it live: gate_faults
kill9 job 261230-185513-ea9492 logged 6 short reads ("A stored blob's record ends before its locator's size")
with readable() true, and probe 261230-210139-5b60e5 put both reads it caught inside an activation (installs 0 at
the error, 1 within 200 ms; the retry answered 200).

When this lands, no reader sees that window: either activation replaces the set files before the index goes live
(crash repeats must still find the whole staged checkpoint or strata holding it, group-close.md's install path),
or the group is not readable from the activation's start until its end, or a better mechanism the design note
argues for. The note picks one and says why.

## Acceptance criteria

- A1 [artifact] `docs/mechanisms/install-activation.md`: the invariant, the chosen ordering or exclusion, why the
  others lose, and the crash cases at each step of the new order (what a repeat finds).
- A2 A test in test/group/install_activation* that reads during an activation (a reader racing `activate()`, or a
  hook between its steps) and checks every read is either the old content, the new content or a refusal, never an
  entry past its bytes; it fails without the fix (FAIL lines at a mutant ref).
- A3 A crash test at every step of the new activation order: a repeat finds the whole staged checkpoint or strata
  holding it, and the replica's bytes equal the pin's after recovery (the existing crash-model harness for the
  install path, extended).
- A4 TSan of the group tests, one job.
- A5 [ci] strata CI green at the landed commit.

## Contracts

No format or wire change; a fix that needs one goes under Blocked on and waits for the lead.

## Decisions

The lead: Xapiand's blob-read-at-catchup consumes this through a strata pin bump after it lands; it does not
add a retry on its side.

## May land early

None.

## Tasks

T1 the whole quest (implementation, Opus, high: the design note first).
