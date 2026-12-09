# strata-parallel-ingest: journal

State: phase 1 in progress (code at strata:e79f2888, waiting on job 261209-055646-878517)
Quest: .campaign/xapiand/quests/strata-parallel-ingest.md (the lead's; never edit it)

## Doing

Phase 1, the inline split (design re-check APPROVE at strata:5e3e950d; Detent cleared phase 2,
msg-793). Code at strata:e79f2888: freeze (newest list, freeze number, ids and identities),
build (a function of the buffer and its plan), install (segs_ in id order, deferred deletes,
pending renames); rule 1 (deletes naming a frozen copy defer onto it), rule 2 (active-only
counters), the install's key scan removed. Identity program `test/ingest_identity.cc` (file bytes
hash per commit) and `test/digest_vs_ref.py ... PROGRAM`.

## Next

1. Job 261209-055646-878517 (build, targeted ctest, digest_streams and ingest_identity vs
   strata:4fdfaa23): fix what it shows; then prospect_integration.sh vs main (inverting path).
2. Phase 2: `executor::open_for(work_kind)` (R1), the build group, claim and waits, `rotate`,
   installs as chore items, rule 4's stall, the failed build's retry; tests post_seal-free ones of
   phase 2 (memory_bound, supersede_frozen, xapiand_binding, TSan), mutants with FAIL lines.

## Blocked on

- Lead: the quest's file set lists only the two docs; phases 1-2 change
  `include/strata/core/{index,index_apply,index_buffer,index_flush,index_merge,index_read}.hh`,
  `CMakeLists.txt`, `test/digest_vs_ref.py`, `test/ingest_identity.cc` (and, in phase 2,
  `include/strata/core/executor.hh`, `work_pool_executor.hh`, `include/strata/group/group.hh`,
  `test/parallel_ingest_test.cc`). Please widen it; I proceed on the assignment meanwhile.

## Evidence

| Criterion | Evidence |
|---|---|
| A1 | strata `docs/design/parallel-ingest.md` and `docs/perf/parallel-ingest.md` at strata:5e3e950d (branch quest/xapiand/strata-parallel-ingest); design lens CHANGES at strata:326f2c61, D1-D6 fixed in text, re-check pending |
| A2 | not started (phase 1) |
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
