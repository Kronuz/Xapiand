# strata-refound-build: strata re-founds a group from its checkpoint (build)

Risk: high. The lead writes this quest; contributors read it and never edit it. Its machine state
(status, branch, checks, reviews) is in `state.json`: `campaign status strata-refound-build`.

## Outcome

strata builds the re-found that the accepted design specifies (D188, strata `docs/design/refound.md`
at strata:f833f5ef). A lone voter's group is founded again at its last checkpoint as a new group
with a new identity, through consensus's `Driver::create_from_capture` (consensus:4dedd18 over
journal:dbd0dc4). The marker is the commit point. Full device flushes run in every mode, and an
old copy of the data never votes in the new group. A crash at any step ends either serving the
old group, where a second `refound` completes it, or serving the new group with identical records.
Xapiand's token join (M3) and index salvage build on it.

## Acceptance criteria

- A1 A crash at every step ends whole (design C1): kill and power cut on faultfs, in full and plain
  modes, on one and two devices, at each write from the first journal flush to the unlink, with
  writes in flight at both ack levels. The design's seven C1 mutants each fail only their case.
- A2 An old copy never votes (C2 (a)-(c)), and mutant `identity-kept` fails (b).
- A3 The records are identical (C3): the digest before, after the open, after a restart and on two
  installed learners, with a `refound` at every lifetime `points` event. Mutants `found-empty` and
  `marker-on-released` fail.
- A4 Refusals change nothing (C4): every refusal listed in the design leaves the index, the set and
  the journal's recovered state byte-equal. Mutants `voters-unchecked` and `target-unchecked` fail.
- A5 The cost (C6): 1,000 lone voters re-founded on one host under `quiet exclusive`, on APFS and
  ext4 (the Linux VM), with wall time and flushes per group and batched per phase, reported as
  measured.
- A6 [artifact] docs/mechanisms/refound.md: how the re-found works, its lifecycle and crash points,
  and the model's job.

## Contracts

Consumes `consensus:create-from-capture` (consensus:4dedd18; an existing group refuses with
`exists`, a failed loop surfaces EIO and changes nothing), `journal:found` (journal:dbd0dc4),
`journal:flush-device` (journal:ad42bb7), completion:9ca83cc and faultlab:0d1d33d. Provides the
`refound`, `refound_pending` and `refound_finish` group operations named in the design's Contracts.

## Decisions

- Lead (2026-12-02): every ask has landed (msg-536, msg-543, msg-547). Pin consensus:4dedd18,
  journal:dbd0dc4 and completion:9ca83cc and faultlab:0d1d33d, in the order consensus's own pins
  give. faultlab's op enum gained `flush_device` in the middle, so check strata's tests for fixed
  op-name tables (hunt.md). Journal manifests grew 4 bytes, so exact pool-size assertions shift;
  update them on that evidence, not by loosening them.
- Lead: the design's model scripts are in the strata-refound worktree's .scratch; commit them
  beside the design (docs/design/refound/) as this quest's first commit, then the lead cleans that
  worktree.
- Lead: Q1 (index salvage) is refused here, as the design recommends; M9's design decides it.

- Lead (2026-12-02), on T1 (strata:e7313453): Left moves to T2 with the pins (option 2). It needs
  `Driver::leave` (consensus:5106335) and the pin move needs `flush_device` in counted_io.hh and the
  test IOs, so the set gains include/strata/core/counted_io.hh, install.hh and test/**. T2 also
  completes A4 (rules 2 and 3 need the open's rules). The build-test job tagged A1 proves no criterion;
  C1's evidence is T2's.

## May land early

The pin commit (consensus:4dedd18, journal:dbd0dc4, completion:9ca83cc, faultlab:0d1d33d, with
`flush_device` forwarded in counted_io, install.hh and the test IOs), once its build-test is green:
Xapiand's cluster pin move needs it (cluster B54). The marker codec, R and the close-at-bundle check behind their tests (design step 2). Not the
flushes, the open's rules or `refound_finish`: they are the part the review exists for.

## Tasks

- T1 Step 2: the marker, R, the close-at-bundle check, `refound` through Left, C4 (implementation,
  strong, high).
- T2 Step 3: the pins, the flushes, the open's rules, `refound_pending`, `refound_finish`, C1-C3
  and C6 (implementation, strong, high; after T1).
