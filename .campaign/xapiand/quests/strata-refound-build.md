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

- Lead (2026-12-02), on T2 round 1 (journal 7708e5b19, strata:c43ae091): three rulings.
  1. The found under a plain-mode power cut: option (a). The found's atomicity is consensus's and
     journal's promise (`consensus:create-from-capture`): asked of Detent, with the
     `crash plain two power distinct` cuts 53-74. strata's rule 3 stays. Until it lands,
     `group_refound_crash_plain` fails with that name in Blocked on, and the plain mutants run on
     `crash plain two power equal`.
  2. group_footprint: a high-water capacity is not a destroyed group's leftover. The test warms
     the host to the same peak first (2x COUNT rows opened, closed and destroyed), as it warms the
     schedulers. Then the bound stays zero for what one destroyed group leaves. The retained
     TurnLog pools (about 20 KB at a 128-row peak) go to Detent as a many-indexes cost with
     those numbers, and to hunt.md. The test prints the retained bytes per peak group, so the
     number stays visible.
  3. A5 runs as exclusive jobs under the cap, never as a local hold. Each job is 250 groups per
     arm; four per platform give the 1,000, reported per group with the jobs' spread.

- Lead (2026-12-02), on group_footprint after the warm-up (strata:dd7421c2, 152 B left, all of it journal's TurnLog
  nodes and reclaim blocks): a pool settles and a leak grows. The test runs the warm-up cycle (COUNT groups
  opened, written, closed and destroyed) until one full cycle adds no bytes, at most 8 cycles, then measures. A
  destroyed group's bound stays 0 B. Never settling within 8 cycles is a failure that prints the per-cycle growth,
  because that's a leak. The cycles it took and the retained bytes per peak group are printed; journal's shrink
  (Detent's journal-turnlog-shrink) owns that number.

- Lead (2026-12-02), on the steady-state warm-up (strata:cae2f8cf): fresh groups never settle. Each cycle of 64
  new ids adds about 1,000 B, about 16 B per destroyed id. That growth is a leak until its owner is named and shown
  to be bounded, so the next contributor names it first (GROUP_FOOTPRINT_TRACE over two fresh cycles). Then the test
  takes option 1: the run's own sequence, rows then groups, measured at the settled cycle, with the destroyed
  bound at 0 B. A separate churn check opens and destroys fresh ids for 8 cycles and holds per-id growth to 0 B
  (or to the bound a ruling sets once the owner is known). The pin prefix lands after both pass.

- Lead (2026-12-06), on msg-641 (strata:a851295b; owner named: journal `Host::commit`, 8 B in `nodes_[slot]` plus
  8 B of `orphans_[slot]` capacity per table slot first written, journal dbd0dc4 host.h:562-578). Churn bound:
  exactly 16 B per newly written slot and 0 B otherwise, so the per-host total is capped by the 4096 slots at
  64 KiB; any byte past that fails. Destroyed bound: 0 B over the whole settled run; the per-window split is
  printed, not checked, because journal's lazy frees move about 481 B per group into the next run's rows
  window without changing the total. The slot cost goes to Detent's journal-turnlog-shrink with these numbers.

## May land early

The pin commit (consensus:f6bc278, journal:a2f10bf, task:477a7d3, completion:9ca83cc, faultlab:0d1d33d, with
`flush_device` forwarded in counted_io, install.hh and the test IOs), once its build-test is green:
Xapiand's cluster pin move needs it (cluster B54). The marker codec, R and the close-at-bundle check behind their tests (design step 2). Not the
flushes, the open's rules or `refound_finish`: they are the part the review exists for.

## Tasks

- T1 Step 2: the marker, R, the close-at-bundle check, `refound` through Left, C4 (implementation,
  strong, high).
- T2 Step 3: the pins, the flushes, the open's rules, `refound_pending`, `refound_finish`, C1-C3
  and C6 (implementation, strong, high; after T1).

- Lead (2026-12-07), on the Linux churn failure (strata CI 47789024843 at 86a6fd0a; cause in the journal at
  Xapiand:225c0b025: journal's TurnLog spares_ is a std::deque, and libstdc++ allocates a 512 B node every 64
  rotations): option 1. journal holds the pool without allocating on rotation (asked of Detent, msg-848); the
  churn check and its 0 B bound stay as ruled. Option 2 (spare_segments = 0) measures a configuration nobody runs;
  option 3 subtracts the node, a raised bound. The prefix lands on the journal pin that carries the fix.

- Lead (2026-12-07), Detent msg-684: strata flushes only its index device at the marker; 'marker 0' refusals stand at
  both journal commits. T2's flushes (A1's two-device power cuts) must show the marker is durable only after every
  device the group writes is flushed, or name why one device suffices. Hunt rows hold the 9 aborting seeds and the
  test's process-history dependence.
- Lead (2026-12-07), on T2's round at strata:9748b770: the 9 aborting seeds were strata's (the marker's bytes now
  ordered ahead of its rename, 7d5118b3); msg-684's 'marker 0' refusals are journal's plain close (Order::none table
  record) and unordered checkpoint artifacts, asked of Detent. A1's plain rows wait on both; A5's APFS rows rerun at the
  head (the extra index flush changes them).

- Lead (2026-12-08, fix round 1, kill then power): option (a). A kill's restart that serves the target, then a power cut, loses it in both modes with or without strata's flush (probe 261208-073236-710122): the journal's recovery serves bytes it never synced, which every journal consumer meets. The fix is the journal's (recovery syncs the log segments and table it read before a recovered group serves); asked of Detent's lead. Strata keeps no found-path flush; this quest lands after that journal change, with `crash ... later` in the sweep and `unlink-unbarriered` killed on it. Option (b) is not taken: a second flush in strata hides the journal's gap for one consumer only and still fails cuts 72, 75, 91 and 94.

- Lead (2026-12-08): Detent's strata-close-flush-both-devices builds on this branch at strata:411c5956 and lands right after it (msg-738). Any later change here to `group::close` or `flush_around_commits` is announced to Detent's lead before it is pushed.

- Lead (2026-12-08, msg-739): the kill-then-power loss is fixed on journal main by journal-record-order's L7 (journal:08893ef; proof: strata 411c5956 against journal 10168c3, `crash full/plain kill later` 0 FAIL, and with L7 removed they fail at job 261208-073236-710122's counts). This quest no longer waits on journal-recovery-sync: pin journal 804b671, delete the gate, and put `later` back in the sweep.
