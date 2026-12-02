# strata-refound-build: journal

State: waiting on jobs 261202-045707-176f47 (the pin fix's build and ctest at strata:2163bb2f; T2's Left and flushes resume after it, uncommitted in the worktree)
Quest: .campaign/xapiand/quests/strata-refound-build.md (the lead's; never edit it)

Keep this current and commit it with the work, so a fresh contributor can continue. `campaign
status` reads State and the first step under Next. State is one of: working, waiting on jobs <ids>,
ready for review, fixing <findings>, blocked on <who>: <what>.

## Doing

T1 (design step 2) done at strata:e7313453: `include/strata/group/refound.hh` (the marker codec,
write/read/remove, R, the close-at-bundle check, `refound` through Marked), group.hh's
`configuration()`/`identity()`, `test/group/refound_test.cc` (ctest `group_refound`, 33 cases
locally), `test/group/refound_mutants.py`. Left is not built (Blocked on).

## Next

1. Pin move committed and pushed alone at strata:74c33edc (consensus:4dedd18, journal:dbd0dc4,
   completion:9ca83cc, faultlab:0d1d33d; `flush_device` in counted_io.hh, install.hh and 19
   test IOs). Its whole build and ctest run as probe 261202-032529-3a4548 (no `--for`: verify
   is held while State is working). It failed to build: completion:9ca83cc's PosixIO API
   (Findings). Fixed at strata:2163bb2f (tests and benches, bench/** now in the set); whole
   tree builds locally; build and ctest probe 261202-045707-176f47 at 2163bb2f (no `--for`;
   `campaign verify --force` was refused by the permission classifier, so a probe instead).
   No fixed op-name table and no exact pool-size assertion found in strata's tests.
2. T2 in progress (uncommitted in the worktree, on top of the pins): Left; the D3 flushes; the open's rules 1-3; `refound_pending`, `refound_finish`;
   C1 sweep, chained ids, open-rule refusals; docs/mechanisms/refound.md. Debugging the new
   cases locally, then commit and queue evidence.

T1's jobs at strata:e7313453 all passed: group_refound_test 261202-003003-6f597f (A4, exit 0);
mutants voters-unchecked 261202-003005-d8eaf8 and target-unchecked 261202-003007-c851fc
(--fails-without, A4, both killed: exit 1); build-test 261202-003010-ae4a7f (exit 0; tagged A1
by the verify call, but it does not prove C1, which is T2's). A4 stays partial until T2's rule 2
and rule 3 refusals. Model job 261202-002402-82b347 passed at strata:fe19630e.

## Findings

- Process 66237 (`group_refound_test old-open`, 3 h 17 min, killed 2026-12-02): not a wait
  in the test. Its stack (`sample`): `main` -> `world::~world` -> `world::shut` ->
  `inline_scheduler::run` -> `std::terminate` -> `abort`. The equal-ids case of `old-open`
  (the old configuration opened over the new group, C2 (c)) throws out of a task during the
  world's shutdown; `lldb --batch` stays attached to a crashed process, so the abort looked
  like a hang. Every wait in refound_test is already bounded (400,000 steps). Fix: find the
  throw (the refused open's teardown, or `shut` on a group whose open failed) and test it;
  run debuggers with `--one-line-on-crash quit`, never bare `--batch`.
- journal:dbd0dc4 / completion:9ca83cc made `PosixIOOptions::flush_mode` required and moved
  the options before the mode (`PosixIO(dir, options, mode)`): the pin commit alone did not
  build (probe 261202-032529-3a4548, footprint_test.cc:199). The benches and tests that build
  a PosixIO migrate with the pins, in `FlushMode::full` (the old default synced files in full).

## Blocked on

Nothing. (Resolved by the lead's 2026-12-02 Decision, option (b): Left and the pins moved to T2.
The original ask follows.) The pin move is outside this quest's file set. `refound` through Left needs
`Driver::leave` (consensus:5106335, after the current pin deb12f7b), so T1 needs the pins at
consensus:4dedd18 / journal:dbd0dc4 / completion:9ca83cc / faultlab:0d1d33d. completion's
`IO::flush_device()` is pure virtual (hunt.md), so the move must add it to every IO strata owns:
`include/strata/core/counted_io.hh`, `include/strata/group/install.hh` and 19 test IOs
(`test/*.cc`, `test/*.hh`, `test/group/host_io.hh`, `test/group/file_set_test.cc`,
`test/group/group_catalog_test.cc`), none but install.hh in the file set. Options:
(a) widen the file set to `include/strata/core/counted_io.hh, test/**` for the pin move, and I
add Left here; (b) Left moves to T2 with the pins. Recommend (b): T1 lands everything up to the
marker, all within the set; Left is one call (`co_await l.driver().leave(old.id())` guarded by
the marker's incarnation) that T2 adds with its pins.

## Evidence

Jobs prove criteria by their tags (`--for A1`); paste `campaign brief`'s generated table here.
Write the rows of [artifact], [decision] and [manual] criteria (a `path`, a decision id, who
checked what). A row cites only what proves its criterion: every job it names passed at the code,
or is a fails-without result that still holds; a proof job still running stays in its row, where
`land` waits for it. Name the other jobs you examined, failures included, below the table (`campaign brief`
lists failed jobs no journal names), and answer each message by its id (msg-N).

| Criterion | Evidence |
|---|---|
| <A1> | <from `campaign brief`> |

## Result

<When the round's jobs pass: what changed, its measured effect with numbers and the jobs behind them,
and what it leaves open. Results and how it works go in the docs of the repository it changed
(docs/perf/, docs/mechanisms/, a library's own); name them here. `campaign map` shows this.>

## Rulings I made

- R's identity check refuses a target whose configuration identity or journal identity equals
  the old group's; an equal cluster identity alone is not refused (the configuration identity
  binds the group in hello and Recovery).
- A lone voter: the Driver's membership is one Voter whose incarnation is the configuration's
  `local`, or, with no membership change made, the fixed voters are exactly `{local}`. The
  target: voters exactly `{local}`, and a founding membership, if any, one Voter at `local`.
- D4's held check counts the host's status (not `none`) and the loop's table.
- "Holds a stage" is a complete stage (`staged()`), the one the open's binding reads.
- A marker naming the same target does not refuse (the design refuses only another target).
- The marker is written on the loop after the close (blocking IO there, once per re-found), to
  the directory `refound` takes before the close: the close's teardown lets go of `files().io()`.
- The marker's magic and version are "STRF" and a 4-byte version; `encode(refound_marker)`
  beside the bundle's and pin's `encode`, `decode_marker` as the pin's `decode_pin`.
- C4's open-rule refusals (rule 2's identities, rule 3's H off the bundle) are T2's: they test
  the open's rules, which T2 builds.

<Decisions inside the quest's scope, so the reviewer can check them.>

## Jobs that never started (tool)

- Model job (`python3 -I docs/design/refound/refound_model.py` at strata:fe19630e): 261202-000300-88a2a5,
  261202-001420-6428e6 (--fresh, runner lost), 261202-002126-6820fa (after the slot fix: the
  slot's gitfile still points at a pruned worktree, `.../strata/.git/worktrees/xapiand-strata-refound-build`).
  261202-002402-82b347 (after the second slot reset) passed. Locally under quiet light the model prints "all cases pass, every
  mutant dies" (iteration only, not evidence).
