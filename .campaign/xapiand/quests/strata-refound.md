# strata-refound: strata re-founds a group from its checkpoint as a lone voter of another cluster

Risk: high. The lead writes this quest; contributors read it and never edit it. Its machine state
(status, branch, checks, reviews) is in `state.json`: `campaign status strata-refound`.

## Outcome

strata can carry a group's committed data into another cluster: a group whose replica set held
one voter re-founds from its own checkpoint as the lone voter of a group in a cluster it never
peered with, keeping its records, and no copy of the old group can later rejoin as a member of the
new one. Xapiand's `cluster` A9 (the last clause: a solo node's indexes carried into a cluster by
`--token`, M3) builds on it; today such a founder is refused `cluster`, naming both ids (B13).
This quest designs the mechanism; building follows in its own quest once the design is approved.

## Acceptance criteria

- A1 [artifact] `docs/design/refound.md` in strata: the re-found's states and events as a lifecycle
  table (each state leaves by an event at this node); what identity the new group takes (group id,
  incarnation, terms, the journal's binding) and why an old copy can never vote in it; the crash
  points (before, during and after the identity switch) with what recovery finds at each; what
  Xapiand calls and what it gets back.
- A2 [artifact] The same file names the tests that will prove it, each with the mutant it kills:
  at least a crash at every step of the switch, an old copy refused after the re-found, and the
  records identical before and after.
- A3 [decision] The design review's acceptance, recorded in PLAN.md's Decisions.

## Contracts

Consumes: strata's group, placement and checkpoint APIs; Detent's consensus membership and the
journal binding (`docs/design/journal-binding.md`). Provides (designed here, built later): the call
Xapiand's `cluster` A9 makes, named in A1.

## Decisions

- Lead B13 (Xapiand cluster quest, 2026-11-30): its own strata quest, in parallel with `cluster`.
- Lead (2026-12-01): gates X1 (RELEASE_MAP, Needs from shared libraries); design first, since group
  identity and durability decisions are expensive to reverse.
- Open: whether consensus needs a change (a reset of membership from a checkpoint). If so, the
  design names it as an ask for Detent's lead, with its smallest shape.

- Lead (2026-12-01): Detent builds both asks (Detent D182 at Detent:0580e297, msg-519).
  consensus-create-from-capture (high risk; this design's contract verbatim) follows
  consensus-links-boot-tiebreak and lazy-noop-close (shared driver.h/worker.h). completion-flush-device
  starts after completion-native-sync-timing's seam lands, then journal-flush-device forwards it.
  Each pins on landing (D178). The strata build waits on all three.
- Lead (2026-12-01): completion-flush-device landed at completion:9ca83cc (msg-528): syncfs on Linux,
  F_FULLFSYNC on macOS, directory fsync on FreeBSD (no UFS cache flush). Still waiting:
  journal-flush-device (after faultlab's crash-model support) and consensus-create-from-capture.
  faultlab-flush-device landed at faultlab:0d1d33d (msg-529): faultfs injects faults on flush_device
  and models it; the build re-pins faultlab with completion:9ca83cc.
  journal-flush-device landed at journal:ad42bb7 (msg-536): all three flush_device pieces are in.
  On re-pinning faultlab, check strata's tests for fixed op-name tables (faultlab's op enum gained
  flush_device in the middle). create_from_capture now waits on journal-store-found: Store::create
  staged an empty checkpoint before the capture, so a crash between reopened a partial group.
  journal-store-found landed at journal:dbd0dc4 (msg-543): Store::found takes the slot without a record;
  the first publication is the single commit point (absent or whole across 1,386 cuts); create, found
  and close_group refuse with EIO on a failed loop. consensus-create-from-capture resumes on it.

## May land early

None: a design.

## Tasks

- T1 The design (docs/design/refound.md; design, strong, high). (files; assignment, tier, effort;
after T0)`. Each merges into the quest branch on its own tests.>
