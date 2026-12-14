# strata-parallel-ingest: journal

State: compile round 4 (strata:6df6acc9); waiting on job 261214-005404-8ec652
Quest: .campaign/xapiand/quests/strata-parallel-ingest.md (the lead's; never edit it)

## Doing

Phase 1 (strata:e79f2888): freeze (newest list, freeze number, ids and identities), build (a
function of the buffer and its plan), install (segs_ in id order, deferred deletes, pending
renames); rule 1, rule 2, the install's key scan removed. `test/ingest_identity.cc` and
`test/digest_vs_ref.py ... PROGRAM` compare file bytes per commit with main.

Phase 2 (strata:d556ffd5): `executor::open_for(work_kind)` (R1's distinct name), a flush-class
build group per index, `run_build` static over a `build_env` (never touches the index), the
state word with claim, `await_build` (synchronous callers: claim or `atomic::wait`, R2),
`rotate()`/`drain_builds()` behind `group_access` (freeze only when the active buffer was due,
rule 4's stall at 2L claiming queued builds, `wait` only for a worker's), the group's
`step::build_wait` parking with a count read before the rotate (no lost wakeup), a checkpoint
draining builds before its capture, a failed build's stall and retry with its ids.
Tests: `test/parallel_ingest_test.cc` (identity under held/reordered builds vs the inline run, byte
for byte per commit; memory_bound; build_enospc); mutants `test/parallel_ingest_mutants.py`.

## Next

1. Job 261214-005404-8ec652 (round 4 at strata:6df6acc9: the six targets that instantiate the
   changed headers, -k 0; their tests, group_refound_builds_rule-table, and ingest_identity and
   digest_streams vs strata:4fdfaa23): fix what it shows. Round 3 (261209-071237-15b358,
   strata:d6fb6b4f) compiled every changed header; its one error was the test's `access` alias
   colliding with POSIX access(), renamed at strata:6df6acc9. After green: then the full
   ctest (round 2's full build, 261209-064202-5db0c2, ran 25 of 265 steps in 8 minutes on the busy
   host and was cancelled for the targeted one). Round 1 (261209-061235-0b681a, strata:997a682a) failed to compile: const lane pin,
   apply_pending's freeze number in index_merge.hh; fixed at strata:6650e43a with the two tests
   that reached install_flushed. Never commit strata code while a job is queued uncited.
2. Once green: one `--fails-without` job per mutant (rule1-off, deferred-dropped,
   deferred-at-freeze, rule2-off, freeze-always, stall-at-L, stall-off, retry-new-id,
   failure-ignored); prospect_integration.sh vs main (the inverting path).
3. Written, unrun: `threaded` (real workers, reads of frozen buffers while they build; run it
   under TSan: a `-fsanitize=thread` build of parallel_ingest_test) and `xapiand_binding` (counting
   block_guard, merges holding the workers, guard 0). Still to write: the mutant "JC waits through
   WorkGroup::wait" (call `build_group_->wait()` in `drain_builds`); the
   rule 3 mutant (install on completion); group-level tests: refound_mutants.py and
   group_refound_test's cases on the new path; build installs as their own chore items (today
   they install at the next flush point or checkpoint).
4. prospect: its tuple buffer's flush must be safe beside reads of the frozen buffer
   (`drain_for_flush` is called at the freeze when the inverter has it); TSan in prospect.

## Blocked on

Nothing (the lead widened the file set, 2026-12-09).

## Evidence

| Criterion | Evidence |
|---|---|
| A1 | strata `docs/design/parallel-ingest.md` and `docs/perf/parallel-ingest.md` at strata:5e3e950d (branch quest/xapiand/strata-parallel-ingest); design lens CHANGES at strata:326f2c61, D1-D6 fixed in text, re-check pending |
| A2 | pending: job 261214-005404-8ec652 (targeted build and tests, ingest_identity and digest_streams vs strata:4fdfaa23) at strata:6df6acc9 |
| A3 | not started (phase 3) |
| A4 | not started (phase 2) |
| A5 | not started (phase 4) |

No jobs run. The JC split comes from the indexing profile's existing `sample` outputs
(Xapiand home `.scratch/xapiand/speed-floor/indexing-profile/{logs,wiki}/sample.txt`), bucketed
by innermost stage frame; the method and table are in `docs/perf/parallel-ingest.md`. The script
is scratch at `~/.scratch/xapiand/strata-parallel-ingest/buckets.py`.

Lead's note (Detent's constraints, quest file's msg-787 line): both addressed in the design.
1. Rule table: "The group's driver" keeps every row's calls and order; releases and pins run in
   the one-item checkpoint so no entry applies between a commit and its release; A3's plan runs
   `refound_mutants.py` and `group_refound_test`'s rule-table, checkpoint-cut, close-cut,
   running-cut, release-cut and held-cut on the new path.
2. Host API: no change to strata::group; basic_index gains group-facing members only; three
   observable effects named for Detent (builds on `options.background`, up to 2x the buffer share
   per index while builds run, close waits for builds).

Design review findings, each fix and the case that will prove it (no jobs: design text):

| Finding | Fix in the design | Proof case |
|---|---|---|
| D1 | "The seal table": every field with its sealed form; view-style shares; change lists tagged by freeze number; durable step drops only what the seal took | A2 `post_seal_writes`, A3 `crash_after_sealed_edit`, a mutant per sealed field |
| D2 | Rule 1: deletes naming an unbuilt frozen buffer defer onto it, apply at its install; rule 7 (views are cuts) | A2 `supersede_frozen` (docs cap, map bytes, rotate, seal); mutants: apply at freeze, drop |
| D3 | Rule 4: Lucene's stall at 2L (L under pressure); node overshoot `(G + W) x 0.26 x (L + T)` | A4 `memory_bound`; mutants: stall at L, stall off |
| D4 | Own flush-class build group per index (`executor::open(work_kind)`); claim, then wait on the build's word; JC parks its chore item (`step::build_wait`) | A4 `xapiand_binding`; Xapiand Debug `blocking_violations()` 0; mutant: `WorkGroup::wait` |
| D5 | "What a host can observe", seven items, for Detent before phase 2 | the lead's message |
| D6 | "A failed build": durable removal, retry with the freeze-time id, group stall, seal waits | A3 `build_enospc`; mutant: a new id fences |

N1-N6 folded in (per-thread C-wiki figure beside the stage table's in both docs; (a)'s decode and
composition; buffer members per side; per-buffer reservation; `pin_wanted` at item 1; A5's rows
tied to the build lane's width with a `per_group` 2 row).

## Result

Design: (c) freeze, build, install, with a sealed commit. Measured basis (JC busy samples):
segment build 35.1% / 52.2% (C-logs / C-wiki), strata inversion 3.3% / 3.3% (at most 12.0% /
9.8% with stage 1), Xapiand's transaction build 48.7% / 33.3%. JC's cap 55k -> 85k docs/s on
C-logs, 19k -> 40k on C-wiki (arithmetic on the profile; A5 measures). Next JC limit after it:
Xapiand's transaction build (75% / 70% of what remains), Xapiand's to fix.

## Rulings I made

- N4 implemented in phase 2 (strata:2d392d71): each build job carries its buffer's storage
  reservation, released at its install; without it a group that rotates between checkpoints
  holds every reservation until the next commit (the group tests run with a storage budget).
  Test: parallel_ingest_test `storage_reservation`; mutant `reservation-kept`.
- The group notifier's handle is a shared_ptr the group keeps (strata:2d392d71): a group whose
  index closed first (borrowed::close_index) clears it without touching the index.
- The group tests take the new path under STRATA_GROUP_BUILDS=1 (strata:d6fb6b4f): a held-builds
  executor (writer claims every build) and a 2 KiB buffer share; ctest runs rule-table, held-cut,
  checkpoint-cut, close-cut, running-cut and release-cut that way.
- Observed, not changed: `rotate()` no longer publishes or runs `maybe_merge()` as `refresh()` did
  at each flush_owed; merges publish and start at checkpoints (rule 7). For the correctness review.

- Builds get their own executor group per index, flush class, `per_group` wide (one under
  Xapiand), not the merges' group: by arithmetic the shared lane would cap at 61k / 24k, below JC.
  A second build per index waits for A5's `per_group` 2 row.
- One wait shape for every waiter: claim queued builds, then wait on the build's word (JC by
  parking its chore item, synchronous callers on the atomic). No special lane per mode.
- A retried build reuses its freeze-time id once the partial file's removal is durable: "never
  reused" relaxes to "never reused while a file of that name may exist", the rule's reason.
- Rule 7 added (views are cuts): the finish publishes the seal's cut, since `publish_point`
  publishes only with empty buffers and a live publish could hide a superseded copy's successor.
- C-wiki's per-thread figures apply the stage shares to 0.059 (JC 35k, build lane 32k, group
  34k); both docs show them beside the stage table's (N1); A5 settles which holds.

- Chose (c) over (b): (b) moves at most 12% of JC beyond (c) at the cost of N buffers, N segments
  per freeze and cross-buffer deletes; over (a): inversion proper is 3.3% of JC.
- Byte identity is claimed with merges held still and no budget pressure; under pressure freeze
  points may differ (documents and deletes still identical). Stated in the design.
- Pins and waiting releases keep today's one-item checkpoint (same seal, build, complete, awaited
  in place), so D199's "a release never moves the head" holds without new rules.
- The complete (syncs, edit) stays on the chore in this quest; moving it off is a follow-up only if
  A5 names its latency.
- Xapiand's turn held across the checkpoint wait and its double decode are named as Xapiand's,
  not strata changes.
- Session not titled by me (subagent of the lead's session).
