# memory-floor-wiki review: correctness

Commit: Xapiand:062c21e261fc (code; head e33c9e808 adds only journal and docs/perf commits)
Verdict: CHANGES
Date: 2026-12-22

## Evidence I relied on

- A2 test 261222-101349-03e5a8 (test_memory_floor and _restore pass), mutant 261222-101351-66e1cc (bound back at 4 MiB:
  `most >= bound - bound / 8` fails), mutant 261222-052530-e5c583 (Xapiand:557eea09f, pend counts stored data only:
  test_memory_floor_restore fails; the counting test's body is unchanged since that commit).
- A2 footprint 8839d0 / 8e326e and A3 8d9456 / 5991b0 / 8a4040 / 9aefb1, as the lead established; not rerun.
- CI at Xapiand:0553ef7e0 (same src and tests as 062c21e26): build + unit + smoke, ASan + UBSan, TSan (build and
  unit) all green. That covers use-after-free of the freed parsed bodies on the paths the suite drives.

## What I checked myself

Scripts in `.scratch/xapiand/review-memory-floor-wiki-correctness/` (home checkout):

- `held-live.sh`, job 261222-123833-f1d5d8 (exit 0): the byte-for-byte check runs for real: `its held_bytes() 1856,
  live 1856` (live is not 0 on this build), Document 2112 of which native 1856. Same run: `300 objects under a
  1048576-byte bound: 0 pending, holding 0 bytes`, so that test's per-write floor check is vacuous here.
- `mutant-no-held.sh`, job 261222-124031-6042ef (exit 0 = gap shown): `pend` with `held_bytes()` dropped from the
  sum (handler.cc:3492) passes all 26 checks of test_memory_floor_restore. The slot's source was restored after
  the run.

Read by hand, the answers to the questions:

1. `held_bytes()` (strata/document.cc:437-452, engine/document.h:171-183): counts every heap member of
   StrataDocument (fields_, terms_, table_, nodes_ = positions, slot_, bytes_ = term bytes, values_ nodes and
   strings, data_ = stored data, key_, field names) and of Document (fields_, table_, names). DocTerm has no heap
   members. It is exact for libc++ (probe above, and Linux CI ran the same equality check). Cost per pend is
   O(fields + values): terms and positions are not walked. test_memory_floor checks values (held == live, byte
   for byte), not counts.
2. The pending count (handler.cc:3467-3496): it only adds (pend) and resets to 0 when `_pending` is exchanged out
   at the start of `apply_pending`. Nothing subtracts, so it cannot underflow. A failed apply leaves no stale count:
   the reset comes before the apply, and the objects are cleared in the chore whether or not the apply threw. This
   is unchanged from master. Every drain goes through `apply_pending`: the bound inside a run, the run's end, an
   update of a pending id or another stored read (`take_one`), and the close/commit. Write order and
   read-your-writes are unchanged from master: input order in `_pending`, and a stored read waits on
   `apply_pending`. The new body freeing is race-free by construction: `pend_range` finishes before
   `pull_round`; the chores reset `run[k].obj` only for k in [at, stop), which are pended and never prepared
   again, and prepare only j >= stop (`fetch(round, stop)`). During the `when_all` the loop's `apply_pending`
   reads only `_pending`'s copies, and the copies have no `obj`. Writes with an error or no term enter
   `_pending` uncounted (an exception_ptr and an empty body: small).
3. See F1. Both named mutants fail it: 4 MiB (66e1cc) and stored-data-only (e5c583). A mutant that drops the
   document's bytes from the count passes it (6042ef).
4. No change to answers, error codes or ordering: results are still put per idx in input order, and
   `_unwritten_status` is unchanged. The visible change is when the pending writes flush: by held bytes at 8 MiB
   a child instead of stored data at 4 MiB, so C-logs takes two flushes a request where master takes one. Another
   client's reader can therefore see a request's writes in two steps, which master also did past 4 MiB of data.
   A3 shows no class lost, and disk is at 0.998.

## Findings

| ID | Blocking | Kind | Introduced | Finding | Evidence | Fix | Class | Regression |
|---|---|---|---|---|---|---|---|---|
| F1 | yes | gap | this branch | No test pins the document's share of the pending count. `test_the_pending_bound_counts_what_a_write_holds` ends with 0 pending, so `CHECK_LE(pending * least, held)` checks 0 <= 0. The 8 MiB test samples only at batch ends, with a 1/8 band. A `pend` that leaves out `held_bytes()` passes all 26 checks. | job 261222-124031-6042ef; job 261222-123833-f1d5d8 (`0 pending, holding 0 bytes`); tests/test_memory_floor_restore.cc:245-251; handler.cc:3492 | Under a bound that is never reached (seam 1<<40), check the count's value: `pending_held_bytes()` at least `pending * (sizeof(Admitted) + MSGPACK_ZONE_CHUNK_SIZE) + the documents' held_bytes()`, with the documents' bytes measured independently (for example one object's prepared Document), or exactly equal to that sum. The mutant in `mutant-no-held.sh` is its fails-without. | the bound's count measures what a write holds | "" |
| N1 | no | nit | this branch | `pending_bodies()` is always 0, because `pend` builds each copy with `std::nullopt` (handler.cc:3495). The "hold no parsed object" checks guard that shape, not memory freed; the A2 footprint is the real proof. | handler.cc:3495, 3743-3746 | Optional: say so in the test's comment. | | |
| N2 | no | nit | this branch | The count is a floor: the prepared body's zone counts one 8 KiB chunk, while later chunks, map key indexes and error or no-term writes are left out (documented at handler.cc:3485-3487). The A2 footprint bounds the real peak. | handler.cc:3485-3492 | None needed. | | |
| N3 | no | nit | this branch | `test_the_pending_bound_counts_what_a_write_holds` depends on timing: whether the 300 objects pend in one round (0 pending at the end) or across slices changes what it checks. | job 261222-123833-f1d5d8 | Pin `seams.objects_per_prepare` as the rounds test does, folded into F1's fix. | | |

## Not run

- Linux libstdc++ equality of `held_bytes()` with live bytes beyond what CI's green run implies (I did not read
  CI's log to confirm live != 0 there).
- A TSan run of the reactor path where pull chores free bodies while `apply_pending` runs: the restore tests use
  inline chores, so they do not drive it. The overlap was checked by reading (question 2), and CI's TSan suite was
  green.
- Measurements (A2, A3): established by the lead's jobs, not rerun.
