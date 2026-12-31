# install-activation-reads review: correctness

Commit: strata:20c80aaee05f5c9a21b2dcf5afcd84cd68c7c456
Verdict: APPROVE
Date: 2026-12-31

APPROVE: lands as is, at this commit's code, with no blocking finding. CHANGES: lands once each
blocking finding's fix and its test pass the suite at the fixed commit; with only nits, an APPROVE.
REJECT: the approach is wrong; the quest is re-planned. APPROVE pending J1 J2: an APPROVE once the
named jobs pass (a fails-without job by failing); the tool settles it, CHANGES naming a job that does
not pass, and reads it pending until then. A job still running is never a gap, nor a CHANGES. A
re-check after an APPROVE covers the diff since that APPROVE's commit; a new class outside the diff is
a new quest or a hunt row, not a CHANGES.

## Evidence I relied on

All at strata:bc08e088; the head strata:20c80aae differs only in docs (group-close.md,
group-install.md), so the code and tests these jobs ran are the head's.

- A2 261230-224800-c7c251: `reads` 24 steps, 14 old, 10 new, no FAIL. Fails without:
  261231-001919-9825dd, the `index-first` mutant, which restores the exact old order (renames and
  `sync_directory` after `ix.install`); 813 FAILs, the first at step 5 (`order`): a fresh view's
  locator names a volume the replica lacks. That proves the order, not just any change.
- A3 261231-001855-738879 (`crash`: 150 cuts over 29 mutations, a process kill and 4 power-loss
  seeds per cut), 261231-001905-1286ec (`plain`: 248 cuts, macOS plain mode with 8 cache seeds),
  261231-001911-b36e75 (group_install*/group_repair* 10/10). Fails without: 261231-001926-0e076c,
  `index-first-crash` (the same old order), 832 FAILs, the first at a process cut (8) where the
  index on the device names a volume the replica lacks.
- A4 261230-224848-445a05: TSan over 37 ^group_ tests, `group_install_activation_reads` with its
  reader thread among them.
- A5 (CI) is the contributor's; I did not wait on it.

## What I checked myself

I read the code and needed no probe job: the evidence above covers what the tests can see, and
what follows is settled by `file:line`.

1. Q1, does the old view read the same bytes after the renames. `stage` (install.hh:511-526) seeds
   each `ia.X` from the replica's own `app.X` up to `min(own, pinned length)` and refetches the
   whole file when the CRC32C fails (568-587), so `ia.X` is the pin's file byte for byte. The old
   view at A is still readable over it if no committed effect in A+1..P_b rewrote a range a view
   at A names. That is the live path's contract too: `apply_entry` runs effects before strata's
   write, so a view held across live applies is exposed the same way. `file_set::write`
   (file_set.hh:43-50) does not enforce it, but both writers keep it. Xapiand's effects
   (Xapiand src/database/shard_group.cc:250-325) write records at offsets `place_blobs` allocates,
   write chunks into open stagings or uploads no entry names yet, seal, and retire whole files.
   The blob test app writes the same way.
   - A lagging replica: a non-asked install needs boundary > commit_index (consensus
     core_snapshot.h:87), so A <= commit < P_b and the pin's lengths cover the old view.
   - A damaged replica: see N1. Lengths can shrink there, but reads are refused.
   - A shorter or rewritten stage: covered by the CRC refetch above.
   - Compaction: strata's merges move index segments, which old views keep mapped (D11), not set
     files.
   - Names the pin omits go only in `files_.recover` after the install (group.hh:1750), under R3's
     retire contract.
2. Q2, the crash steps. Renames skip a moved file (`open_if`, install.hh:673), and `staged_damage`
   treats set files as not required (201), so a repeat after k of n renames moves the rest.
   `ix.install` always rolls over, because `install` sets `rollover_owed_` (index_checkpoint.hh:95)
   and a forced roll reaches `roll_over`'s `order_files_and_directory` before the manifest's
   `replace` (index_commit.hh:384-386). That ordering point is on the same IO the renames went
   through (group.hh:251, `files_(directory)` and the index on `directory`), and on POSIX it is
   fsync of the files plus fsync of the directory (completion posix.h:259-276; macOS a barrier on
   the directory). So no cut keeps the new manifest without the renames, and R1 (no barrier of its
   own) holds. A cut after the install and before the staged manifest's removal installs again; a
   cut after that removal skips the install; a cut after the marker's removal makes `resume` sweep.
   `cut_each` cuts at every mutation of a single activation, n = 0..ops, and checks values on both
   sides of the repeat.
3. Q3, open handles. A rename over `app.X` swaps the directory entry. An fd or mapping opened
   earlier keeps the old inode, which nothing writes after the rename (file_set opens by name), so
   it still holds the old view's bytes; Linux, macOS and FreeBSD agree. A reader with the new view
   opened its fd after acquiring that view, so after the renames: Xapiand opens per read
   (shard_group.cc:195), and so does the test (install_activation_test.cc:234-249).
4. Q4, values. `read_all` compares every key's bytes with the old replay's and the new replay's
   documents and fails on a missing volume or a short read. `check_cut` requires the content to
   match its head. `check_repeat` checks each set file's length and CRC32C against the pin's and the
   catch-up digest against a replay.

## Findings

| ID | Blocking | Kind | Introduced | Finding | Evidence | Fix | Class | Regression |
|---|---|---|---|---|---|---|---|---|
| N1 | no | nit | this branch | install-activation.md overstates two invariants. "Each pinned file extends the replica's own byte for byte" and "at every cut the index on the device names bytes its volumes hold" are false for a requested reinstall: consensus takes a boundary at or below the commit index when the damaged replica asked (core_snapshot.h:87, `asked_by`), so the replica's strata head A can be past P_b. Its `app.X` is then longer than the pin's, and from the renames until `ix.install` (a cut included) the old index names bytes past the renamed file. The old order had no such window. Reads are refused there: `enter_damaged` sets `readable_at_` to ~0 (group.hh:2229), the damage marker lasts until `clear_damaged` after the install, and the consumer gates on `readable()`/`damaged()` (Xapiand blob-read-at-catchup shard_group.cc:1153-1158). So this is a wording gap, not a defect. | install.hh:668-674; group.hh:2229, 2255-2268 | Say "a replica behind the pin (every install but a damaged replica's reinstall)" in install-activation.md and in the comment at install.hh:668, and name the reinstall case under "A damaged replica's activation". | activation: the old view over the pin's volumes | |
| N2 | no | nit | this branch | Both arguments, the note's "Why the old view over the pin's volumes is sound" and the comment at install.hh:668, rest on an unstated contract: no committed effect rewrites a range a still-visible index entry names. `file_set::write` allows positional rewrites (file_set.hh:43), and "deterministic and positional" alone does not give "extends". The contract is the live path's own, and Xapiand and the blob app keep it (Q1 above). | docs/mechanisms/install-activation.md "Why the old view..."; file_set.hh:43-50 | One sentence in the note naming the contract beside R3's retire contract. | activation: the old view over the pin's volumes | |
| N3 | no | nit | main | Stale install.hh and group.hh line refs in group-close.md. Row 13 cites install.hh:494, 497, 503; 510, 568, 579; 584-594, but they are now 499, 502, 508; 515, 573, 584; 589-600. That row is unchanged on this branch and was already off on main. Rows 303 and 327 (327 new here) cite group.hh:1445 for `commit_at`, which is at group.hh:1735, and row 10 cites group.hh:1453 for `release_quarantine`, which is at 1742; group.hh is unchanged, so those were stale on main too. | docs/mechanisms/group-close.md:303, 327, 390, 393 | Refresh the refs, or cite function names. | doc line refs | |
| N4 | no | gap | this branch | No test holds an fd across the renames (Q3 rests on POSIX rename semantics plus per-read opens), and none exercises `reads` with a stage whose kept bytes failed the CRC32C (the refetch-whole path). Neither changes the verdict: both follow from Q1 and Q3 above. | install_activation_test.cc:234-249, 223-229 | Optional: a `reads` variant that opens each volume once before the activation and keeps it, and one whose learner's own volume differs in a range no entry names. | activation reads | |

## Not run

- No probe jobs: Q1-Q4 are settled by the evidence jobs and the `file:line` reads above.
- A cut during the repeat (two crashes) is not tested; it follows from each step's existence check
  (`open_if` renames, `remove_if`, the staged-manifest test), not from a run.
- The damaged reinstall with the replica's head past P_b (N1) is not run: reads are refused there
  by code, not by a test.
- CI (A5) at strata:20c80aae: running, the contributor's.
- Main's 4 new files (sim gate docs, sim_test.cc) were not merged into the branch and not reviewed.
