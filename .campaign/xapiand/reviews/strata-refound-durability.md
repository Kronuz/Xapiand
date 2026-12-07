# strata-refound review: durability

Commit: strata:f833f5ef
Verdict: APPROVE
Date: 2026-12-01

APPROVE: lands as is, at this commit's code, with no blocking finding. CHANGES: lands once each
blocking finding's fix and its test pass the suite at the fixed commit; with only nits, an APPROVE.
REJECT: the approach is wrong; the quest is re-planned.

Scope: `git diff c10202cb..f833f5ef` (one commit, `docs/design/refound.md`), plus the durability
notes from the design re-check at strata:c10202cb (`strata-refound-design.md`, "Re-check"). F1-F11
of the design review were closed there and are not reopened here.

This commit closes the durability notes N1-N4. D3's three flushes, the Lifecycle and C1 now state
one order, and the model kills the early-flush ordering that the old text allowed.

## Evidence I relied on

- Model job 261201-170029-f845b6 (rev 3), which passed (exit 0) at strata:f833f5ef. It runs
  `.scratch/xapiand/strata-refound/refound_model.py` in the strata worktree. The file today hashes
  to the job's recorded fingerprint (sha256 prefix baa29688df79bbc88a479fcf). I reran it at level
  none: exit 0, 22 lines, `close-flush-early` dies ("cut after 3: before the marker: the old group
  refused (journal older)").

## What I checked myself

- The diff c10202cb..f833f5ef, line by line, against N1-N4.
- The model's rev 3 changes. `close_flush_early` (refound_model.py:67-71) moves the journal
  barrier ahead of `old_log_through_Pb`, which is the ordering N1 warned about: a flush at the
  loop's start, with the log's last entries through P_b pushed after it. The design order
  (`DESIGN`, lines 35-45) is unchanged from the re-checked one. `classify` (lines 100-118) now
  checks "old deleted, no marker" first. That only relabels a state that was already failing, so
  no design case changes outcome; the design still passes plain and full modes on one and two
  devices.

## Findings

| ID | Blocking | Kind | Finding | Evidence | Fix |
|---|---|---|---|---|---|
| N1 | no | gap | Closed. The Closing row (refound.md:80) now flushes the journal's device "just before that last checkpoint's strata commit", which is D3 row 1. D2 (refound.md:38-39) and the Marking row (refound.md:81) put the index device's flush after the rename. | refound.md:38-39, 80-81; model `DESIGN` steps 1-3 and 5. | None. |
| N2 | no | gap | Closed. C1 runs with writes in flight at both ack levels, and names `close-flush-early` (the flush before the checkpoint loop, so a write placed during the loop lands past it). The Model paragraph lists it among the mutants it kills. | refound.md:186-195, 221-225; job 261201-170029-f845b6, `close-flush-early` dies in plain mode. | None. |
| N3 | no | nit | Closed. `marker-after-delete` now dies with the right label ("the old group deleted with no marker"). The Model paragraph states that the ids part models kills only. The design names the model as `refound_model.py`, matching the job. | refound_model.py:106-107; refound.md:225. | None. |
| N4 | no | nit | Closed. C1 says "chained (shard C takes A's freed id; D4 refuses a swap)", and C4 says "two shards swapping ids (both refused, D4)". | refound.md:188, 210-211. | None. |
| N5 | no | nit | Carried, unchanged. Rule 4 meeting a group at the target id that another shard founded (a duplicate reservation, which the root forbids) stops at Recovery's configuration check after the commit point. That is a stop, not data loss. | refound.md:107; design re-check N5. | Optional: rule 4's error names the other group. |
| N6 | no | nit | The diff's new C1 and Model lines are not wrapped to the file's width. | refound.md:188-192, 223. | Rewrap. |

Blocking: yes or no. Kind: defect (wrong behavior), gap (unproven claim or missing test), nit. A
failing probe is blocking until root-caused to a finding whose fix has a fails-without test.

## Not run

- No build or test: the change is a design document, and the two asks (consensus
  `create_from_capture`, completion `IO::flush_device`) do not exist yet.
- The model is faultfs's semantics as `filesystem.h` and `file.h` state them, not faultfs itself.
  The tests that bind them are C1 and C5, in the build quest.
