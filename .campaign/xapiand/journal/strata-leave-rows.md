# strata-leave-rows: journal

State: waiting on jobs 261208-214428-534cdc (probe 3), round 3 at strata:9b0735aa (Evidence)
Quest: .campaign/xapiand/quests/strata-leave-rows.md (the lead's; never edit it)

Keep this current and commit it with the work, so a fresh contributor can continue. `campaign
status` reads State and the first step under Next. State is one of: working, waiting on jobs <ids>,
ready for review, fixing <findings>, blocked on <who>: <what>.

## Doing

T2b (A4) built at strata:b5de3a5f, docs at strata:4545f12d, after the lead widened the set
(Xapiand:7b860f9e3): group.hh tracks the membership in force at the applied index
(entry::membership; Configuration entries, capture, adopt, founding seed, damaged reset, the
re-found's base re-encoded with the target's founding membership); bundle version 2 carries it.
Tests: voters_test `membership`, refound_test `codec` (bundle_codec) and `membership`; seven
mutants in test/group/mutants.py. Round 3 at strata:4545f12d, behind probe 261208-205121-0a2dce.

## Next

1. Wait for probe 3 (261208-214428-534cdc at strata:9b0735aa: probe 2's command, mutant
   bundle-encode-unchecked, group_footprint at strata main 3d4700ae for the before). Round 3's
   A2-A5 jobs (Evidence) hold behind it. If it fails, read its log, fix, and resubmit with
   ~/.scratch/xapiand/strata-leave-rows/resubmit.sh (one call; drop its --after when no probe).
2. When it passes, record footprint before (main) and after against own_heap's 1 KiB bound in
   Evidence (probe 2 at strata:62d416d8: 11,162 B per idle group, the group's own -622 B,
   sizeof group 1064).
3. Probe 2's failure, root-caused: group_refound aborted in `bundle_codec`, whose wide
   membership (one data voter, a witness, leaving 1) is no membership consensus holds (D9: 2 + 1,
   or 3 + 1 / 2 + 2 inside a window); decode_membership refused it correctly. A test-fixture
   bug, not the decoder, encoder or base. Fixed at strata:ebf7506c (rf = 2 + witness and its
   2 + 2 window round-trip; a lone witness beside one data voter refused at encode and decode;
   encode validates as decode does) and strata:9b0735aa (mutant bundle-encode-unchecked).
   `group_refound_test membership` had not run in ctest: the abort came first.

## Blocked on

Nothing. Xapiand migrates its callers at its pin bump: create_namespace takes a command_bound
(before settings_version; attributes stay last), delete_namespace takes the drop memberships, the
bound and a cursor (membership_root.cc:560, 572); its drop reads entry::membership.

## Messages

- Lead, 2026-12-08 (widened set, build A4): merged Xapiand master into the journal branch
  (Xapiand:96fe7526e); A4 built (strata:b5de3a5f, 4545f12d); round 3 queued; group_catalog_attach
  left alone (hunt row).

## Evidence

Round 3 at strata:9b0735aa; the A4 and A2/A3 tests run after probe 261208-214428-534cdc, each
mutant after its test. (Earlier rounds: round 3 at 4545f12d skipped behind probe 1; round 2's
tests 261208-203716-a1ce3d passed.)

| Criterion | Evidence |
|---|---|
| A1 | D191 (Xapiand PLAN.md, Xapiand:c4b3ff040): docs/design/leave-rows.md accepted |
| A2 | tests 261208-214904-241168; fails-without: skip-learners 261208-214906-169a84, retire-past-bound 261208-214908-bbf912, delete-past-bound 261208-214910-bd96c5, split-ignores-cursor 261208-214913-0694ba, last-incarnation 261208-214915-e267dd, retired-gets-row 261208-214917-123cbe, ack-any-incarnation 261208-214920-ea4614, remove-with-rows 261208-214922-80060f, removal-over-dropped 261208-214924-7f5ed9, create-long-path 261208-214926-f11c66, bounded-scan-overlay 261208-214929-8de7c5, leave-incarnation-zero 261208-214931-adabbf (all pending) |
| A3 | tests 261208-214904-241168; fails-without page-inclusive 261208-214934-6f78ec (pending) |
| A4 | tests 261208-214840-f5fc95; fails-without: membership-newest 261208-214847-6e395e, membership-untracked 261208-214849-4b29f7, membership-not-captured 261208-214851-ee26f1, membership-no-seed 261208-214853-ebadfa, membership-fixed-seed 261208-214855-54de23, refound-old-membership 261208-214857-14a82f, refound-marker-bytes 261208-214900-6404f5, bundle-encode-unchecked 261208-214902-a5200b (all pending) |
| A5 | suite 261208-214936-612381 (pending); [ci] the push of strata:9b0735aa |
| A6 | docs/mechanisms/leave-rows.md at strata:4545f12d, costs from strict job 261207-020828-ddb27e (lead: rerun) |

CI at strata:1b78b0e2 (run 47798441160): only linux-x86_64-gcc failed, one test,
group_catalog_attach ("five groups opened while the first wrote: 5, 0 writes"). Not this branch:
the branch changes no group code or test (its diff is placement, test/placement and docs). The
test races its writer thread against five pins and needs at least one write committed before
they open, so a fast open or a slow first commit on a loaded runner fails it. Probe at strata
main 3d4700ae, 261208-203837-c9addf: 0 failures in 4 x 300 parallel runs on the Mac, so it is
not reproduced here; the attribution rests on the diff (no group code) and the race's shape, not
on a failing run at main. The lead made it a hunt row (Xapiand:7b860f9e3); left alone.

## Result

The placement side of strata:leave-rows (D191), in docs/mechanisms/leave-rows.md. Measured
(strict job 261207-020828-ddb27e, development Mac, faultfs, medians): a row is a 17-byte key and a
20-byte value at a 16-byte path, 13.0 bytes on disk committed; an ack is a 23-byte command
(prepare 0.40 us, apply 0.74 us); a delete applies 1.01 us per row (21,000 rows, 21.2 ms), a
retire 1.23 us per erase (49,932 in a 1 MiB command); the range read costs 0.17 us per row.

## Rulings I made

- D2: rows for every role (witnesses too: they hold the group's journal); a node with two
  incarnations gets one row at the higher; members whose node record is absent or retired get
  none (keeps I1: every row's node has a non-retired record).
- D3: one bound, the root's command_bytes, passed as max_bytes; a delete that does not fit writes
  rows first in leading commands with a caller cursor, the record's erase last.
- D4: acks match the incarnation, not the strata version (an erased key re-put restarts at 1).
- D5: remove_node refuses while the node has rows.
- D7: Q2 by tracking the applied membership in the group and carrying it in the bundle (v2), not
  a Driver accessor (compaction answers the base membership for older indexes).
- D191 path limit: `max_leave_path(command_bytes)` = bound less 64 (the widest fixed bytes of a
  one-row command), checked by create_namespace, which now takes a `command_bound`.
- A delete's `at_drop` may give a group an empty membership (explicit "no member to tell"); the
  existing test callers pass empties (root_world.hh `no_members`).
- retire_leaves requires the node's record absent or retired (an active one is `invalid`).
- The range read's byte bound stops after the row that reaches it (at least one row a page).
- The view's scan reads n + (overlay keys in range) index records, so pending erases never hide
  the next live rows (mutant bounded-scan-overlay).
- Merge (strata:df796711): create_namespace's parameters are (path, shards, rf, bound,
  settings_version, placed, attributes): the bound is required, so it comes before main's
  defaulted ones.
- T2b: the tracker is a unique_ptr (8 B in the group, one heap copy while known), not an
  inline optional, for the many-indexes footprint; entry::membership is valid for the call only.
- T2b: a re-found's base takes the target's founding membership (consensus founds the new group
  by the founding rule); its published base is the marker's bundle re-encoded with it, so a
  restart before the next checkpoint recovers the new group's membership, not the old one's.
- T2b: no canonical re-encode check in the bundle decoder: decode_membership already refuses
  trailing bytes and fixes its version by the limits' presence, so one encoding holds.
- T2b: bundle encode runs decode's validate_membership (against the ceilings), so a writer
  throws std::invalid_argument, as for an invalid file name, rather than publish a base recovery
  fails closed on; the cost is one pass over at most 255 members per checkpoint.
- T2b: A4's cases live in voters_test (`membership` argument, and once each in its default run)
  and refound_test (`codec`, `membership`), since CMakeLists.txt is outside the set.
- Session: run as a subagent of the lead, not a titled session of its own.
