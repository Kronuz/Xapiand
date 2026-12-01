# manifest-log-timing: journal

State: waiting on jobs 261201-001754-93df18 (A1) and mutants 261201-001742-3f98e8, 261201-001806-25e24d, 261201-001808-2cbc42, 261201-001810-e00afd, 261201-001812-a7af7b, 261201-001814-72d381 (A2); ready for review once they pass
Quest: .campaign/xapiand/quests/manifest-log-timing.md (the lead's; never edit it)

Keep this current and commit it with the work, so a fresh contributor can continue. `campaign
status` reads State and the first step under Next. State is one of: working, waiting on jobs <ids>,
ready for review, fixing <findings>, blocked on <who>: <what>.

## Doing

Code done at strata:58dca8ef (pushed). Every wall-clock CHECK in test/manifest_log_test.cc is now a bound on bytes or
allocations through operator new (time is printed, no CHECK); six mutants chained in slot `mutants`.

## Next

1. When the jobs pass, fill Evidence from `campaign brief` and set State to ready for review.

## Blocked on

<What, and who decides. "Nothing" when nothing.>

## Evidence

Jobs prove criteria by their tags (`--for A1`); paste `campaign brief`'s generated table here.
Write the rows of [artifact], [decision] and [manual] criteria (a `path`, a decision id, who
checked what), name every job you examined, failures included (`campaign brief` lists failed
jobs no journal names), and answer each message by its id (msg-N).

| Criterion | Evidence |
|---|---|
| A1 | build-test job 261201-001754-93df18 (whole suite at strata:58dca8ef); local run of manifest_log_test passes, Release -O3 |
| A2 | mutants, each `--fails-without` via `test/manifest_log_mutants.py --run NAME build`: 261201-001742-3f98e8 (names copied per declaration), 261201-001806-25e24d (identities copied per edit), 261201-001808-2cbc42 (delete edit collects the set's ordinals), 261201-001810-e00afd (dense neighbour copies the words), 261201-001812-a7af7b (ordinals merged into one run per insert), 261201-001814-72d381 (read applies each edit to a copy of the state). Local kills, CHECK lines that fire: see Result |
| A3 | [artifact] comments in test/manifest_log_test.cc at the replay_cost header (`struct cost`), the deletes lambda ("A3's shape") and at_bound ("SR2 at the reader's bound"): each names what it counts (operator new bytes or allocations), the healthy figure and the regression's |

## Result

Changed: test/manifest_log_test.cc (replay_cost, deleted_sets), test/manifest_log_mutants.py (strata:58dca8ef).
No wall-clock CHECK remains: `measured()` returns seconds, allocations and bytes; seconds are only printed.
Healthy figures (Release -O3, macOS): 10x declarations 13.9x the bytes (a third more allocations per declaration at
40000 than at 4000, linear after), bound 20x, a quadratic copy is 100x; 2000 segment adds on 100x the state 1.00x,
bound 2x; 128 delete edits on 20M documents allocate 1 KiB, 1 KiB, 8.7 KiB against decodes of 9.6, 3.4 and 3.3 MB,
bound a sixteenth; the log's read 1.004x to 1.014x the snapshot's, bound 9/8; at 2x D7's edit bound 1.10x and 1.13x,
bound 2x. Under TSan operator new is TSan's, so the CHECKs skip (as the decode bounds already did).

Local kills (CHECK that fires): names copied per declaration: fields bytes; identities copied per edit: segments bytes
and allocations; delete edit collects ordinals: apply and read bounds of all three sets and both at-bound reads; dense
neighbour copies words: apply bound of the 10M-deleted and clumped sets and the clumped at-bound read (it also aborts
in the allocation-failure stage, a noexcept bad_alloc); ordinals merged per insert: the sparse apply, read and
at-bound; read applies on a copy: every read bound.

Left open: a regression that scans and allocates nothing (the old mutants "names scanned per declaration", "identities
scanned per edit", "dense neighbour walks the words") is no longer seen by manifest_log; their time is printed. Catching
them needs a counter in manifest_log.hh or fields.hh at the scanned loops (outside this quest's file set), which a
regression adding an uncounted loop would bypass anyway.

## Rulings I made

<Decisions inside the quest's scope, so the reviewer can check them.>

- test/manifest_log_mutants.py is outside the quest's file set but is the "script under test/" the lead named: it held the
  scanning mutants, which allocate nothing and would now survive, so three were replaced by allocating copies and a
  `--run NAME BUILD` mode added (exit status is the test's; 127 when the mutant does not apply or build, so a failed
  mutation never reads as a kill; it restores the file with `git checkout` first).
- Bounds are on bytes (and allocations where a copy adds one per step) against the same run's snapshot decode or a
  small ratio, not absolute figures, so libc++ and libstdc++ node sizes cancel; margins are 3x to 100x of healthy.
- Mutants run in one slot `mutants`, chained with --after so two never mutate the same checkout.

- 261201-002425-c9873d (the lead's resubmit of build-test): failed at cmake because the lead's resubmit split the command at `&&`; not a test result. A2's passing run is 261201-002517-46cfa4.
