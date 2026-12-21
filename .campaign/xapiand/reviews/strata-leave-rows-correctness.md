# strata-leave-rows review: correctness

Commit: strata:9b0735aad8c2b7fc078c7dcaba55802567e68012
Verdict: APPROVE
Date: 2026-12-08

APPROVE: lands as is, at this commit's code, with no blocking finding. CHANGES: lands once each
blocking finding's fix and its test pass the suite at the fixed commit; with only nits, an APPROVE.
REJECT: the approach is wrong; the quest is re-planned.

## Evidence I relied on

- 261208-214428-534cdc (probe 3, exit 0): 51/51 group and placement ctests; voters_test
  `membership` (live, replayed, compacted, bundle between, 3 and 5 voters, founding with a
  witness), refound_test `codec` and `membership`; the bundle-encode-unchecked mutant fails
  `bundle codec`; and group_footprint at this head and at strata main 3d4700ae (Q4 below).
- 261208-214840-f5fc95 (A4 test, exit 0) and its eight mutants 261208-214847-6e395e to
  261208-214902-a5200b, each killed (exit 1, recorded done): newest membership, untracked
  Configuration, not captured, no seed, fixed seed, re-found keeps the old membership, re-found
  publishes the marker's bytes, encode unchecked. Together they cover every write of
  `membership_`.
- 261208-214904-241168 (A2/A3 tests, exit 0): `leave rows: ok`, root records, the root corpus.
  `campaign` marks it raced on its slot; its code is this commit, so I read its output as the
  values it printed, and leave the evidence bookkeeping to the contributor's reruns.
- 261208-214936-612381 (suite, exit 0): 155/155 at this commit.

## What I checked myself

Scripts in `.scratch/xapiand/review-strata-leave-rows/` (home checkout); `run.sh` adds two targets
to the job's own slot and runs them. Job 261208-223406-232e39 at this commit, exit 0.

- **Q1, membership at an index.** Read every write of `membership_` (group.hh): a Configuration
  entry at the top of `apply_entry` (:953), before the application sees it; the capture copies it
  at `applied_` (:1180) in a chore item queued behind the range, so P_b and the membership agree;
  `adopt` takes the bundle's (:1420); `adopt_damaged` clears it until the reinstall (:1439); with no
  bundle, `recover` takes the founding seed (:1376-1383); a re-found's base takes the target's
  founding membership and publishes it re-encoded (:293, :298). `founding()` (:249-254) matches
  consensus's `initial_state` (worker.h:843-847): options' founding, else the fixed voters, else
  unknown for a joiner. No path reads the Driver's newest membership; the `membership-newest`
  mutant shows a test catches one that does. Consensus has no other entry kind that changes
  membership (types.h:69) and its "in force at i" is the newest Configuration entry at or below i
  (core.h note_append), the rule the tracker follows.
- **Q2, bundle version 2.** `bundle_fuzz_probe.cc` under ASan and UBSan: four valid bundles (no
  membership, one voter, 2 + witness, the 2 + 2 window with a learner and limits) mutated 200,000
  times each by flips, random bytes, truncation, insertion, deletion and wide 4-byte lengths, each
  decoded as is and with its CRC resealed: 1,600,000 inputs, 79,026 accepted, 1,520,974 refused as
  `corrupt_bundle`, no other exception, no sanitizer report; every accepted bundle encodes again,
  round-trips and matches `encoded_size`. A version-1 bundle is refused cleanly ("bundle magic or
  version"); formats stay open until release, so refusal rather than migration is in policy.
  `encode`'s `validate_membership(m, ceilings)` is exactly the check `decode_membership` runs
  (membership.h:189), so encode refuses only what decode would; every membership the group can
  hold came through that decoder or through `found`'s stricter check (worker.h:149), so no legal
  membership is refused. Consensus has no joint configurations (single-step rule, membership.h
  `validate_change`); witnesses (2 + 1, 3 + 1 and 2 + 2 windows) and learners pass.
- **Q3, root rows.** Read delete, ack, retire, note_removal, the bounded `view::scan` and
  `leaves()`. `race_probe.cc` runs the commands as the root's writer prepares them (each on the
  index plus this leader's placed, unapplied commands, submit.hh:43-47), over every choice of
  applying between prepares: a delete then M6 (retire the node, retire its rows, remove it) for a
  record member and for a learner outside the record, a delete against `remove_node` of an active
  loadless node, and `note_removal` then M6: 26 cases, 0 failures; no row outlives M6 and none
  names an absent node. A3's test (rows added and acked ahead and behind between pages, page
  sizes 1, 2, the bound, one byte) covers exactly-once for rows present through the pass.
- **Q4, footprint** (probe 3, both sides in one job): an idle group's heap 10,842 to 11,162 B
  (+320 B, +3.0%); `sizeof(group)` 920 to 1,064 B (+144 B); the group's own share -942 to -622 B
  against the 1,024 B bound; a closed group's own 1,660 to 1,980 B against `sizeof + own_heap` =
  2,088 B, so the margin there goes from 284 B to 108 B. Within the bound; see N2.
- **CI at this commit** (run 48238359815): every row green but linux-tsan, which fails
  `catalog_stress` on a TSan data race at include/strata/core/catalog_observe.hh:45
  (`catalog::key_at`). That binary compiles no file this branch changes (catalog_stress_test.cc
  and catalog_world.hh include only strata core), so it is not this quest's code; see N5.

## Findings

| ID | Blocking | Kind | Finding | Evidence | Fix |
|---|---|---|---|---|---|
| N1 | no | gap | The no-bundle seed comes from the options passed at this open (group.hh:273), while consensus recovers the founding roles from its own record (storage.h:261-281). A caller that reopens a witness group without `options.founding`, before its first checkpoint, would read the witness as a Voter. Members and incarnations stay the same, so rows don't change, only the reported role. Consensus itself relies on the same options at a bare recovery (worker.h:843-847), so reopening with the same options is already the contract. | group.hh:249-254, :273 | Optional: say "pass the same options at every open" beside `founding()`, or seed from the Driver's recovered founding. |
| N2 | no | nit | The membership is held twice per group: the tracker's heap copy, and `recovered_.membership`, an inline `optional<Membership>` that adds 144 B to `sizeof(group)`. The cost is +320 B per group, about 320 MB per million open groups, and it leaves a closed group 108 B under its bound. | probe 3 footprint lines | Owner's call. Options: keep it; drop the membership from `recovered_` after adopt; or hold it once (shared or moved). |
| N3 | no | gap | A null `entry::membership` means "unknown": a joiner before its join entry, after a damaged reset until the reinstall, or a re-found where the local node is not a founder. Xapiand's drop must treat null as "cannot write rows", never as "no members", or a delete would write no rows. | group.hh:43-45 | At the Xapiand pin bump, a check that a null membership at a drop refuses the delete. |
| N4 | no | nit | `create_namespace` bounds the path by the `command_bound` its caller passes. If a Configuration entry with limits later lowers the root's `command_bytes`, the delete of a namespace whose path is longer than the new bound refuses `invalid` for good. This follows ruling D191. | root.hh:333 | Owner's call: keep it, or refuse a root limits change below the longest path. |
| N5 | no | gap | linux-tsan CI fails `catalog_stress` with a data race in `catalog::key_at` (catalog_observe.hh:45). The race is in code this branch does not change and is not in hunt.md. A5's [ci] half still needs a green run. | CI 48238359815, job 148079140780 | Lead: add a hunt row and rerun CI. |
| N6 | no | nit | D5 says no row is written for a retired node "meanwhile". That holds through the writer's ready point and pending view (submit.hh:43-47), not through a command's own conditions: a delete prepared on a view without the retire would still put its row. The probe shows the claim holds under the writer. | docs/design/leave-rows.md:142-147 | Optional: name the writer's pending view as the mechanism in D5. |

## Not run

- Sanitizer builds of the group and placement suites (CI's), and other platforms.
- A crash model for bundle version 2 beyond the contributor's restart cases: the bundle's
  durability path (sync, commit, publish) is unchanged, and the membership rides inside the bytes
  the existing CRC and publication cover.
- A joiner that catches up from index 1 by log, not by install, then serves an install from a
  checkpoint taken before its join entry: argued harmless (a drop always follows the joins of
  its members), not run.
- The A2/A3 mutant reruns the contributor resubmitted after the slot race, and the A6 strict
  bench rerun (261208-221933-5102d4).

Session: run as a subagent of the lead, not a titled session of its own.
