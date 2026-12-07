# strata-refound review: design (with the durability questions)

Commit: strata:645cbac7
Verdict: CHANGES
Date: 2026-12-01

APPROVE: lands as is, at this commit's code, with no blocking finding. CHANGES: lands once each
blocking finding's fix and its test pass the suite at the fixed commit; with only nits, an APPROVE.
REJECT: the approach is wrong; the quest is re-planned.

The shape is right: a new group based at the old group's last checkpoint, new identity, the marker
as the commit point, and one consensus addition. Four gaps stand between it and a buildable
contract: the order after the marker, the found's durability, a close that leaves records past the
bundle, and ids that collide with other groups on the host.

## Evidence I relied on

None: the quest has no jobs at strata:645cbac7 (`campaign status strata-refound`), and the change is
one design document. Everything below I read or probed myself.

## What I checked myself

- `docs/design/refound.md` and `docs/design/journal-binding.md` at strata:645cbac7, and the code
  they cite: strata `group.hh` (open 248-314, close 380-416, checkpoint 1118-1245, recover and adopt
  1249-1340), `repair.hh`; consensus at consensus:6f7d92d (`driver.h`, `worker.h`, `storage.h`,
  `core.h`, `membership.h`, `transport/hello.h`, `docs/DRIVER.md`); journal at journal:0163834
  (`host.h`, `journal.h`); completion's flush modes (`posix_sync.h`, `io.h`); faultlab's faultfs
  crash model (`filesystem.h`, `file.h`); Xapiand at Xapiand:14eda2c05 (`shard_group.cc`,
  `shard_map.cc`, `membership_root.cc`, `docs/design/cluster-membership.md` M3, M7), and the
  cluster quest's A9, A11 and B13.
- Probe jobs 261201-164042-151b15 and 261201-164356-2c71a5 (the second extends the first with
  the `plain-capture` mutant). Both run
  `.scratch/xapiand/review-strata-refound-design/switch_crash_model.py` in the strata worktree. It
  is an executable crash-order model of the switch, with faultfs's semantics: a plain sync on macOS
  pushes into the drive's cache, a full sync settles everything pushed on its device, and devices
  are independent. It enumerates every power cut and kill at every step, on one and on two devices
  (the group tests' world has `host_disk` and `dir_disk`, world.hh:310-314). It exits 0 when the
  design as written fails in plain mode, full mode passes, the fixed order (F1) passes, and the
  `plain-capture` mutant survives. Rerun it on the fixed design.
- The rejected alternatives' reasons are true. A group opened with no bundle unlinks the set and
  empties the state (group.hh:1289, 1320, 1325). strata's applied position never moves back
  (applied-term.md:15). Checkpoints and closed records carry the configuration (storage.h:154-156,
  driver.h:786-792), and host rows are keyed by group id (host.h).
- Records and terms (question 3): with the bundle at the log's last index (F3), the index, the set
  and the state are the old group's. `H = (P_b, T_b)` is the new log's base, which
  `retains_suffix` accepts (core.h:346-347), so D2 holds with no rewrite, and terms past `T_b`
  are new in the new group's history.
- Old copies (question 1): every equal-id case is refused by Recovery's configuration check,
  because the cluster ids differ and R refuses equal identities (storage.h:151-156, 229). A closed
  record is bound to the host's incarnation (core.h:105). New members join as learners at a fresh
  incarnation (membership.h:122-130). No path lets an old copy vote, and F4 and F8 are the gaps.

## Findings

| ID | Blocking | Kind | Finding | Evidence | Fix |
|---|---|---|---|---|---|
| F1 | yes | defect | D3 and the Lifecycle (refound.md:39-44, 56-59) leave the order after the marker unstated, and it fails under plain mode. The delete (`Host::delete_group`) and the found (`create_from_capture`) sync the journal's device with plain syncs; on macOS plain is fsync into the drive's cache (posix_sync.h:72-89, io.h:274-275), and every host commit ends in a plain `sync_directory` (host.h:546-826). The marker's unlink is a plain change on the index's device, and nothing orders it after them: both of D3's barriers come before the delete, and both are on the index's device. A power cut can keep the unlink and lose the found and the delete, which leaves neither group and loses the application state, held only by the marker and the deleted journal. It can also keep the found and lose the delete, which leaves both groups and no marker. On two devices, D3's full commit also outlives the old journal's tail, so a cut in Closing leaves the old group refused (journal older), not "the old group; Xapiand opens it". | Probe 261201-164356-2c71a5. In plain mode the design fails 13 cuts on two devices and 2 on one, among them both outcomes above; full mode and kills pass. The fixed order passes. | State the order per device: a full barrier on the journal host's device before the close checkpoint's strata commit, and another after `create_from_capture` returns and before the marker's unlink (one barrier covers both the delete and the found). completion has no full sync under plain mode (posix.h:61, io.h:270-298), so name that call as an ask. The alternative is to state that plain mode on macOS makes no power-cut promise for the switch, and drop D3 and C1's plain power-cut cases. Test: C1's plain-mode power cut on the world's two disks at every write through the unlink. Mutant `unlink-unbarriered` (the unlink without the journal-device barrier) dies NEITHER. |
| F2 | yes | gap | The ask (refound.md:124-133) says what a crash leaves (absent or whole), but not that the call returns only once the founded group is durable. The open unlinks the marker after the call returns (Opening). The found's records ride the group's first turn (journal.h:578-581), and the table entry commits before that turn (host.h:255-258), so in every flush mode a found not yet durable can lose to the unlink: neither group. | Argument from the cited code, and F1's model, whose full-mode pass assumes the found is durable when the call returns. | Add to the ask: "completes once the founded group (table entry, base checkpoint, artifact, hard state) is durable". C5: a power cut right after the call returns recovers the group whole. strata C1 mutant `unlink-before-found` dies. |
| F3 | yes | defect | Closing to Marking (refound.md:54-56) admits a close that leaves records past the bundle. The Marked row even says "old group closed (or stored...)". The close loops until a checkpoint covers the commit index, not the log's last index (group.hh:387-391). An entry placed before `closing_` can become durable after the last checkpoint; `none` writes are acknowledged at placement (group.hh:316-326), and Xapiand streams upload chunks that way (Xapiand handler.cc:2492-2496). That entry stays only in the old journal, because the store releases instead of closing (worker.h:690-697). A normal reopen replays it: lifetime_test.cc:438, 499 count placed `none` writes as acknowledged and recover them past the close's last bundle. The re-found writes the marker at `P_b`, deletes that journal, and loses the entry. | Code: group.hh:316-326, 387-391; worker.h:690-697; consensus keeps stepping and delivering until `w.close()` (driver.h:840-860, 1137-1147); lifetime_test.cc:12-16, 438, 493, 499. | Closing leaves to Marking only when the old group closed into the table at the bundle. That means status `closed`, its checkpoint at `(P_b, T_b)`, `closed_record_` present, and strata applied at `P_b`. Otherwise `refound` fails before the marker with nothing written; the old group's reopen replays the entry and a retry covers it. Test: C3 with writes in flight (both ack levels) and a `refound` at every event of lifetime's `points` harness, every acknowledged write in the target's digest. Mutant `marker-on-released` dies. |
| F4 | yes | gap | D1's equal ids reach past the shard's own old id. Another group on this host can hold the target id: another shard's old group not yet re-founded, or an old group the carry never re-founds. M3 excludes `.xapiand/*` from the join, and the root is group 1 in every cluster (Xapiand membership_root.cc:54). R (refound.md:62-65) never checks the host at the target id, and rule 4 (refound.md:74) takes any stored or closed group there as the new one. The target's open then recovers that journal under the target's configuration, Recovery refuses it (storage.h:154-156, 229), and the re-found is wedged after its commit point with no Lifecycle row. When two shards swap ids, the incarnation check is all that keeps one shard's `refound_finish` from deleting the other's live group. No listed case kills an `id-only` that deletes by id: with one shard's equal ids, a deleted new group re-founds identically from the marker. | Code: host.h:118-144 (status by id), 264-265; storage.h:154-156, 229; Xapiand cluster-membership.md M1 and M3 (both roots count ids). | R refuses a target id the host holds (status not `none`) unless it is the old id. Contracts state Xapiand's rule: the root reserves target ids that no group on the joining host holds (the join lists them), and old groups the carry does not re-found are deleted first. Tests: C4 "target id held by another group", nothing written; C1 with two shards swapping ids, a crash at every step. Mutants `target-unchecked` and `id-only` (delete by id) die. |
| F5 | no | gap | C1's `plain-capture` mutant cannot die. On the index's device, the marker's full sync settles strata's earlier plain commit, because a device flush settles everything pushed (faultfs file.h:204-219, filesystem.h:441-460), as F_FULLFSYNC flushes the drive's cache. D3's first barrier is subsumed. | Probe 261201-164356-2c71a5: the mutant survives every cut on the fixed order, and adds no failure kind to the design. | Drop that barrier (one F_FULLFSYNC fewer per group), or have the mutant drop both index-device barriers. |
| F6 | no | gap | `refound_finish` deletes a stored group by "recovering it ungated, then Driver::leave": a second mechanism. `Driver::leave` on an id not open already deletes a closed or released group with no Worker (driver.h:452-455, 835, 1167-1172; DRIVER.md:337 `not_open`, `released`). The recover persists a term and a NoOp into a journal about to go. A damaged or bounded old journal fails it, which wedges the re-found after its marker. It must also never run strata's open: `adopt`'s `files_.recover` would cut the set to that journal's bundle (group.hh:1319-1320), which can predate the marker's. | Code as cited. | Check the incarnation, then call `leave`. The marker then needs no old configuration. |
| F7 | no | gap | Three Lifecycle events have no answer. First, a close failure between `closing_` and the marker (a checkpoint error, a fence, ENOSPC): what `refound` throws, and that Xapiand reopens the closed old group. Second, the old group lost or bounded after the marker: with equal ids `create_group` refuses a lost id (host.h:265). Third, rule 3: `create` takes no `accept`, so the Founded row's "the open's gate holds H" has no gate on that path. | refound.md:51-77. | Add those rows. Rule 3 checks `H ==` the marker's `(P_b, T_b)` before `create_from_capture`, so a mismatch writes nothing instead of founding a group that `adopt` then fences (group.hh:1318). |
| F8 | no | gap | Tests miss two rows. Rule 2 has no case. C2(c) cites rule 1, which needs the marker. After Serving new, the old id's open is refused by D4 with distinct ids, but with equal ids it finds the new group and is refused by Recovery's configuration check. The Serving new row's "finds no group" is wrong for equal ids. | refound.md:60, 69-74, 157-162. | Add C2(c) after the unlink for distinct and equal ids, a rule 2 case, and fix the row. |
| F9 | no | nit | Q1's coincidence is near-certain, not rare. An old copy that runs on campaigns at `T_b + 1` and appends its NoOp at `P_b + 1`, as the new group's Start does, so its later `(P, T)` pairs match new entries. | refound.md:23, 180-184. | Option: found the new group's hard term far above `T_b` (for example `T_b + 2^32`, a parameter of the ask), so no old copy's term names a new entry. Q1 (a) stays acceptable under the trusted-cluster model. |
| F10 | no | nit | The Contracts leave two values unstated. With equal ids, a closed record that Xapiand keeps by id (Xapiand shard_group.cc:704-707), handed to the target's open, fails it as "closed state of another replica" (core.h:105). The founded group's epoch is also unstated, though `CaptureMetadata` carries one (worker.h:46) and consensus refuses an older epoch's checkpoints (group.hh:1813). | Code as cited. | State that the target's open takes no closed record, and that the founded group's epoch is 0, which strata's capture passes. |
| F11 | no | nit | "Taken at any time" overclaims: a copy taken after the join holds the new identity, and Xapiand's M7 admission refuses it (cluster A11), not this design's reasons. "D4" (refound.md:60, 152) means journal-binding's D4. The marker has no magic or version, yet it can outlive an upgrade mid-carry. Barriers can batch once per device per carry phase, which matters for C6 and M3's 10,000-index budget. | refound.md:81, 31-34, 175-176. | Fix the text. |

Blocking: yes or no. Kind: defect (wrong behavior), gap (unproven claim or missing test), nit. A
failing probe is blocking until root-caused to a finding whose fix has a fails-without test. A
finding that would remove or narrow user-visible behavior offers options, including keeping it,
and is never blocking.

## Not run

- No strata, consensus or journal build or test ran. I argued F2, F3 and F4 from the cited code
  and did not exercise them. F3's window (an entry durable after the close's last checkpoint) is
  allowed by that code and by lifetime's oracle, but no run shows it.
- The model encodes faultfs's semantics as `filesystem.h` and `file.h` state them; it is not
  faultfs itself. It assumes no ordering point after the journal's commits, which hold only plain
  `sync_directory` calls (host.h). It does not model the turn log's internal ordering.
- I did not check whether journal can make `create_from_capture` atomic with its existing create
  and checkpoint records, or C6's cost.
- I did not check Xapiand's carry (not built), the node hello and certificate path beyond
  `hello.h`, or how shard groups' `GroupOpen` identities will be set.

## Re-check (Commit: strata:c10202cb)

Commit: strata:c10202cb
Verdict: APPROVE
Date: 2026-12-01

The four blockers are closed in the text and in the model, and F5-F11 are folded. What remains is
text alignment and test-shape notes, none blocking.

### Evidence I relied on

- Model job 261201-165347-cda7e4 (passed at strata:c10202cb). It ran
  `.scratch/xapiand/strata-refound/refound_model.py` in the strata worktree, not the review's
  `switch_crash_model.py`, which the lead's prompt named. The file today hashes to the job's
  recorded script fingerprint (sha256 prefix 9f8798a70dd1e024af1d8e32). I reran it at level none
  and got exit 0, the same 20 lines. Its part 1 is the review's crash-order model with the
  revised step list.
- Read: the diff 645cbac7..c10202cb (`docs/design/refound.md`); consensus:6f7d92d `types.h:37`,
  `driver.h:334-379`, `worker.h:684-693`, `core.h:1526, 1585`; completion:834bbbd `io.h:101,
  266-298`; strata `include/strata/group/repair.hh:58-78`.

### Model against the design

`DESIGN` (refound_model.py:35-45) is D3's table in order. Step 2 is the journal flush before the
close's strata commit. Step 5 is the marker's full sync on the index's device, which settles
strata's commit at P_b. Step 8 is the journal flush after the found and before the unlink. Each
mutant matches its finding:

| Mutant | Model | Finding | Dies |
|---|---|---|---|
| `close-unbarriered` | drops step 2 | F1, close tail | plain: "old group refused (journal older)" |
| `unlink-unbarriered` | drops step 8 | F1 | plain: "NEITHER group" |
| `unlink-before-found` | the found's write moves after the unlink | F2 | plain and full: "NEITHER group" |
| `marker-unsynced` | the marker plain | F5's replacement: the index-device row | plain: "H below the base" |
| `marker-after-delete` | the marker after the delete | the commit point | plain: old deleted, no marker (mislabeled "journal older", N3) |
| `marker-on-released` | marker over a close with an acknowledged tail | F3 | always |
| `target-unchecked` | R without the held-id check, "held by another" | F4 | wedged at recovery |
| `id-only` | finish deletes by id, "chained" | F4 | "A deleted C's group" |

### Findings, re-checked

| ID | Status | Where |
|---|---|---|
| F1 | closed | D3's table (refound.md:49-62): a full flush on the journal's device before the close checkpoint's strata commit and another before the unlink, in every mode, plus the marker's own flush on the index's device; line 109 makes the second flush cover every unlink, the restart paths included. Model: the design passes plain and full on one and two devices; `close-unbarriered` and `unlink-unbarriered` die. N1 is the Lifecycle row's looser wording. |
| F2 | closed | The ask's durability clause (refound.md:161-162), C5 (212-214), and D3 row 3. Model: `unlink-before-found` dies in full mode too, which is F2's point. |
| F3 | closed | D2 (refound.md:41-45) writes the marker only over status `closed` at (P_b, T_b) with the closed record and strata at P_b. Otherwise `refound_refused`, with nothing written. The condition suffices: the store closes only when its frontier has no batch past the checkpoint, so `closed` implies an empty tail; otherwise it releases (consensus worker.h:684-693). The Closing and Marked rows and C3 with writes in flight cover it. Model: `marker-on-released` dies, but part 2 restates the rule; the code reference carries the proof (N3). |
| F4 | closed | D4 (refound.md:64-70), R (88-91), `refound_finish` by incarnation (146-148), rule 4 (107), C1's trade case, C4's held-id and swap cases. Model: all five id scenarios pass; `target-unchecked` and `id-only` die. |
| F5 | closed | `plain-capture` is gone; D3 row 2 states the marker's flush settles strata's commit. |
| F6 | closed | `refound_finish` is `Driver::leave` with the incarnation check, and the marker carries no old configuration (refound.md:35-37, 82, 146-148). |
| F7 | closed | Closing's failure exits (refound.md:80), the lost or bounded old group (93-96), and rule 3's H check before any write (104-106). |
| F8 | closed | C2(c) after the unlink for distinct and equal ids (199), rule 2 in C4 (209), and Serving new's row (86). |
| F9 | closed | D1's hard term T_b + 2^32 (refound.md:24, 27-31). |
| F10 | closed | No closed record at the target's open (99), and epoch 0 in the table and the ask (24, 160). |
| F11 | closed | "Before the join commits" (113), journal-binding D4 named (86), `STRF` v1 with refusal of unknown versions (35-39), and per-phase batching (61-62). |

### The asks

1. `create_from_capture(GroupId, journal::Identity, Capture, Term, cancel_token)` mirrors
   `Driver::create(GroupId, journal::Identity, cancel_token)` (driver.h:334). The configuration
   and membership come from the group's options, as for `create`, so the call needs only the
   base and the term. It is minimal. It is sufficient with its durability clause, because D3 row
   3's flush turns "durable" into power-cut durable on macOS plain. Epoch 0 is stated.
2. `IO::flush_device()` has the shape of `sync_directory()` (io.h:273), a synchronous void, so it
   is consistent. The journal's `IO` is completion's IO, which repair's marker already uses
   (repair.hh:62-78), so one virtual serves both devices: the marker's directory and, through
   `Host::flush_device()`, the journal's. It is minimal and sufficient. The flush must follow the
   rename (N1).
3. Term width: `using Term = std::uint64_t` (consensus types.h:37). A search of consensus, journal
   and strata found no 32-bit term field and no term packed into another word. The only increments
   are elections (core.h:1585; prevote does not raise the hard term, core.h:1526). A lone voter
   that stays leader does not churn terms. T_b + 2^32 therefore leaves 2^32 re-founds of one
   lineage before 2^64, so overflow is not a concern.

### Notes (non-blocking)

| ID | Blocking | Kind | Note | Fix |
|---|---|---|---|---|
| N1 | no | gap | The Closing row (refound.md:80) puts the journal flush before "checkpoints until one covers the commit index". Entries placed before `closing_` can become durable after that flush and be covered by a later checkpoint, so a flush done once at the loop's start leaves F1's "journal older" window open. D3 row 1 says the flush comes just before the last checkpoint's strata commit, which is correct, and the model encodes it. Marking's "directory flushed" likewise must put the device flush after the rename. | Align the Closing row to "a journal flush before each strata commit in Closing (or the last, once drained)". Say the marker's `flush_device` follows the rename. |
| N2 | no | gap | C1 has no writes in flight, so a flush placed too early (N1) passes it; `close-unbarriered` only drops the flush. | Run C1 with `none` writes in flight, and add a mutant `close-flush-early` (the flush before the loop) that dies. |
| N3 | no | nit | The model is `.scratch/xapiand/strata-refound/refound_model.py`, not `switch_crash_model.py`. Part 2 restates F3's rule, and worker.h:684-693 is the proof. `marker-after-delete` dies for the right state under the wrong label (old deleted, no marker, printed as "journal older"). The ids part models kills only. | Relabel the message. Keep the model with the quest, since the design cites it as `refound_model.py`. |
| N4 | no | nit | C1 says "two shards trading ids across a carry", but D4 refuses a swap (both refused in C4 and in the model's `swapped`). The trade that reaches finish is the model's `chained` (C takes A's freed id). Xapiand's reservation rule forbids that too, so in practice equal ids are the case the incarnation check guards. | Name it "chained ids (one shard takes another's freed id)" in C1. |
| N5 | no | nit | Rule 4 takes any stored group at the target id that is not the marker's old incarnation. A group there founded by another shard (a duplicate reservation, which the root forbids) fails Recovery's configuration check, which is a fail-stop after the commit point, not corruption. | None needed under the trusted-cluster model. Optionally, rule 4 names the other group in its error. |

### Not run

- No build or test. The asks do not exist yet; C5 belongs to Detent's quests.
- I did not re-verify the line references carried over unchanged from the first review.
