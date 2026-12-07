# journal-delete-released review: durability

Commit: journal:fc791ab61fd5a481b7cae00c9852416e3825ef7a
Verdict: CHANGES
Date: 2026-12-01

APPROVE: lands as is, at this commit's code, with no blocking finding. CHANGES: lands once each
blocking finding's fix and its test pass the suite at the fixed commit; with only nits, an APPROVE.
REJECT: the approach is wrong; the quest is re-planned.

## Evidence I relied on

- CI run 46642966740 on journal:fc791ab: green on every row, linux-tsan and linux-asan-ubsan
  included. It runs the whole ctest suite, host_delete's six cases among them, so A1-A3's tests
  pass at this commit under both sanitizers and on every platform. That covers the power-cut sweep
  (`crash`, `crash_finish`) and `loop_thread` under TSan.
- The local evidence jobs (ea7719, 6a6645, 15b47c, the fails-without 8277b9, 089ad6, db32e1, and
  the suite 5df9bb) were still queued or running when I wrote this. I relied on none of them. I
  read the three mutant diffs (journal:c267d74 floor at base, journal:bf3848a released skipped,
  journal:93f232b log not forgotten), and each removes exactly the mechanism its criterion names.

## What I checked myself

Probes are in /Users/kronuz/code/Kronuz/journal-wt/xapiand/journal-delete-released/.scratch/review-journal-delete-released/
(`probe.cc` includes test/host_delete_test.cc's harness; `run.sh [case]` builds it with
ASan/UBSan and runs it). I ran them locally under `quiet light`. The same run is queued as job
261201-043226-535814 at fc791ab. At fc791ab, P1 and P2 are expected to FAIL; P1 control, P2
closed and P3 are expected to PASS.

- P1 `failed_turn`: a released group's last turn fails with EIO at its barrier after its bytes
  are durable (faultfs `fault{sync, 1, EIO, after=true}`), so the driver fails. Its Store ends, and
  `delete_group` accepts the group with floor F = 3 (TurnLog::sequence, which never counted the
  failed turn). A reopen finds the id **lost** (status 3), not none. Every later create of it
  throws "the turn log lost this group". FAIL.
- P1 `failed_turn_control`: the same failed turn with no delete. The reopen keeps the group
  stored with its acknowledged records. PASS. So P1's lost id comes from the delete, not from the
  failed turn alone.
- P2 `failed_commit`: the delete's first commit fails at the directory sync after its rename
  (faultfs `fault{sync_directory, 1, EIO}`). In memory the entry is restored open and **not in
  doubt**, while the shard file in the namespace says deleted. A new Store holds and recovers the
  group and acknowledges a batch. After a clean restart, with no power cut, the group is **lost**
  (status 3): "recover failed: the turn log lost this group". The acknowledged batch, the earlier
  ones and the checkpoint are all gone, and `mark_lost` removes the artifacts. FAIL.
- P2 `failed_commit_closed`: the same failure on a closed group (the case before this change).
  The restored closed entry reopens through `reopen_group`, whose dirty commit rewrites the shard
  before the next turn, so the acknowledged batch survives. PASS. The defect is new with the
  released case.
- P3 `released_repartition`: a released group deleted, then the host is re-partitioned from 1 to
  3 loops while the log still holds its records. It stays deleted, none of its records is carried,
  and the next create recovers only its own. PASS. (`stays_deleted` covers only the closed case.)

From reading the code:

- Q1, floor. `F = max(base, bound, TurnDriver::sequence)` passes every acknowledged record. All
  three released ways keep `sequence` (`TurnLog::sequence` reads `evicted_` for an evicted group),
  and a turn in flight at the release is refused through `staged()`, which counts `flight_`. Once
  that turn completes, `sequence` counts it (the `refused` case shows this). The one hole is a
  failed driver: `fail()` clears `pending_` and `flight_`, so `staged()` is false, but the failed
  turn's bytes may be durable past `sequence` (P1). Slot mates and segment mates keep their
  records (tests b, c, d, and P3). Each incarnation's records start at `retired + 1 = F + 2`.
- Q2, crash steps. The sweep cuts after every faultfs mutation of the delete. Each mutation is one
  disk operation: the remove of `.pending`, the create, write, sync, rename and directory sync,
  then the artifact unlinks and their directory sync, then the second commit. It counts whole and
  gone per kind, and `crash_finish` cuts every mutation of the finishing open. That design
  matches the Lifecycle table, and CI runs it green. The table holds for power cuts. It does not
  hold for an I/O error at step 2 (P2), which the doc's "A failure in step 2 leaves the group
  closed or released" (host-delete.md:107) states as safe.
- Q3, concurrency. `holds_` and `released_` are touched only under `holds_mutex_`, and the delete
  reads only `holding()`. A hold that ends on another thread after the check leaves a stale
  `released_` entry. `settle` then evicts a group the log has forgotten (TurnLog::evict returns
  early: a no-op) and erases `opened_`. `Journal::create_shared` runs `hold()`, and so `settle`,
  before `create_group`, so the stale entry is consumed before the next incarnation exists
  (journal.h:571-572). `park` skips the deleted id, because `update` drops the filed entry from
  memory, so `resident()` is null. A released group that is not yet settled is deleted the same
  way as a settled one: `forget` drops both index_ and evicted_. CI TSan runs `loop_thread`.
- Q4, R2. Mapping a held open group to EWOULDBLOCK matches `hold()` and the closed-with-pin case
  (see N1).
- Q5, closed case. F is the base for a closed group (`sequence` is 0 after the close's forget). The
  added `forget` keeps any larger retired floor. The closed sweep, `closed_empty` and P2 closed
  pass. I found no regression.

## Findings

| ID | Blocking | Kind | Finding | Evidence | Fix |
|---|---|---|---|---|---|
| D1 | yes | defect | When the first commit of a released group's delete fails after its rename, the shard holds `deleted` but memory holds the group open and not in doubt. A new Store can hold it and acknowledge writes past F. The next open then marks the group lost: every acknowledged record and artifact is lost, and the id is refused for good. No power cut is needed, only an EIO from the directory sync. Closed groups are safe because `reopen_group` recommits. | include/journal/host.h:308 (`update` restores without `in_doubt`), docs/mechanisms/host-delete.md:107; probe P2 `failed_commit` (job 261201-043226-535814) | Leave a released group in doubt when its delete's first commit fails, as `close_into_table` does (host.h:426-430). `hold()` then refuses it with EIO until the host reopens. Correct the doc's step-2 failure line. Test: P2's sequence in host_delete_test (`hold` refused, or a clean restart finds the group whole or deleted, never lost), fails-without at fc791ab. |
| D2 | yes | defect | `delete_group` accepts a released group on a failed driver. `fail()` empties `pending_` and `flight_`, so `staged()` is false, but the failed turn's records can be durable past `TurnLog::sequence`. F misses them, and the next open marks the id lost forever instead of none. The control with no delete keeps the group. | include/journal/host.h:300-306; probe P1 `failed_turn` and its control `failed_turn_control` (job 261201-043226-535814) | Refuse the delete while `turns.failed()`, since the host must reopen first, or take F past every sequence the failed turns staged. Add the row to the Lifecycle table. Test: P1's sequence (refused, or the id is created again empty after the reopen), fails-without at fc791ab. |
| N1 | no | nit | Staged or in-flight records give `logic_error`, while `hold()` treats the same unsettled state as EWOULDBLOCK (busy). `Driver::leave`, which deletes "right after releasing", meets `logic_error` whenever the Store's last turn is still in flight, and that is a transient state. Matches A3 as written. Changing it is the owner's call: keep it, or map staged to EWOULDBLOCK so the caller retries after the turn. | include/journal/host.h:303 vs 223-226 | Owner's call; no change required. |
| N2 | no | gap | `stays_deleted` (later slot commit, re-partition) runs only the closed kind. P3 shows the released kind passes the re-partition. | test/host_delete_test.cc `stays_deleted`; probe P3 | Optional: run `stays_deleted` for a released group too. |

## Not run

- The local evidence jobs (A1-A4 and the suite) had not finished. I relied on CI 46642966740
  instead and did not read their results.
- I did not build a released bounded group (status `bounded`, F from `bound`). The floor's `bound`
  term is unexercised by any test or probe.
- No real-filesystem (PosixIO) run and no qemu. Every crash and fault probe ran on faultfs.
- No TSan run of my own: CI's linux-tsan covers `loop_thread`, and no probe adds threads.

## Re-check (cf2bebb)

Commit: journal:cf2bebb55aa9917286e0b37bd276d3f48bc95d5e
Verdict: APPROVE
Date: 2026-12-01

Scope: fix round 1 (fc791ab..cf2bebb; the main merge 06df57e only moves dependency pins). I
read the include/journal/host.h diff, the new `failed_commit` and `failed_turn` tests, the
updated `refused` test, host-delete.md's step-2 text (lines 110-115), and the two mutant diffs
(journal:7042ca6 r1-no-doubt, journal:b662fea r1-failed-driver). Each mutant removes exactly its
fix.

Evidence relied on:
- Fails-without jobs, all done with exit 1: 261201-044034-ea3325 (D1), 261201-044038-8d1de3
  (D2), 261201-044042-1af7fa (N1), 261201-044046-56fb3b (N2).
- A2 261201-044028-f3401d and A3 261201-044031-7858c1 pass at cf2bebb.
- Not relied on: A1 caf981, A4 fd5ba6 and 87f9d0, suite 5d1236 and CI at cf2bebb, all still
  queued or running.

Probes rerun at cf2bebb: `run.sh` in .scratch/review-journal-delete-released/ of the journal
worktree, under quiet light with ASan/UBSan, against deps at the new pins (faultlab 0b7a0b0,
completion 834bbbd). Result: 94 checks, 0 failures. The probe asserts more than before; where a
fix now refuses, it follows the refusal through to a reopen.
- P1 `failed_turn`: the delete on a failed driver is refused with EIO. After the reopen the
  group is stored, a delete succeeds, the id reopens as none, and the next incarnation recovers
  only `fresh`. PASS.
- P2 `failed_commit`, released and closed: after the injected directory-sync EIO the entry is in
  doubt, and a second delete and a `hold()` both fail with EIO. A clean restart finishes the
  recorded delete (status none), and the id is then created again empty. PASS.
- P4 `in_doubt`, new: a failed delete commit, then (optionally) a slot mate's create that commits
  the slot, then a power cut under 8 draws, for released and closed groups. Every outcome is whole
  or deleted, never lost. Without the slot commit: 7 whole and 1 gone, both kinds. With it: 8 whole,
  because that commit rewrites the in-memory entry over the deleted one and undoes the delete
  durably. The id is usable afterwards in every draw. PASS.
- P1 control and P3 (re-partition): PASS.

Question 2, in doubt. The flag lives only in memory (host_table.h:69 is not encoded), so a reopen
is what clears it for a released group. The reopen then reads whichever shard is on disk:
- `deleted`, with every record at or below F: `mark_lost` finishes the delete.
- open, because the rename never landed or a later slot commit rewrote it: the group is whole.
P2 and P4 show both outcomes. A closed group in doubt can also lose the flag when a later commit
of its slot drops the filed entry from memory (host.h `update`/`commit` erase filed entries). That
same commit writes it closed over the deleted one, so the disk agrees with memory before any hold
can succeed. That is safe, and P4's closed run with a slot commit shows it. I found no new way to
wedge a group: every refusal clears at the reopen. A closed group on a failed driver is refused
too (R7), which is conservative and also clears at the reopen.

Question 3, consistency. `delete_group` checks EIO (in doubt, or failed driver) before
EWOULDBLOCK (held, or staged or in flight). `hold()` uses the same order: EIO in doubt, then
EWOULDBLOCK for held or unsettled. Staged now maps to EWOULDBLOCK in both. `hold()` has no
failed-driver check, which predates this quest and is outside it.

| ID | Status | Note |
|---|---|---|
| D1 | closed | in doubt on a failed first commit (host.h:311-312); test `failed_commit`; fails-without ea3325; P2 and P4 pass |
| D2 | closed | refused with EIO on a failed driver (host.h:303); test `failed_turn`; fails-without 8d1de3; P1 passes |
| N1 | closed (owner's ruling) | staged or in flight gives EWOULDBLOCK, matching `hold()`; job 1af7fa |
| N2 | closed | `stays_deleted` runs the released case; job 56fb3b |
| N3 | no, nit | `hold()`'s EIO text says "the group's failed close may be on disk" (host.h:219) for a failed delete too; a wording-only fix |
| N4 | no, note | `campaign status` flags CMakeLists.txt as outside the file set. The diff is only the main merge's pin moves (06df57e..cf2bebb leaves it unchanged); the lead's call |

Not run in the re-check: the suite and CI at cf2bebb (queued or running), and A1/A4 at the head.
The verdict assumes they pass.
