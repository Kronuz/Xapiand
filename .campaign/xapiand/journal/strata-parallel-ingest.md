# strata-parallel-ingest: journal

State: design ready for review
Quest: .campaign/xapiand/quests/strata-parallel-ingest.md (the lead's; never edit it)

## Doing

Nothing: T0 (design) is done at strata:326f2c61, pushed; it waits for the design lens.

## Next

1. Design review of strata `docs/design/parallel-ingest.md` (design lens), then phase 1 (the split
   inline, rule 1, ids at the freeze, the identity test against main), which may land early.

## Blocked on

Nothing.

## Evidence

| Criterion | Evidence |
|---|---|
| A1 | strata `docs/design/parallel-ingest.md` and `docs/perf/parallel-ingest.md` at strata:326f2c61 (branch quest/xapiand/strata-parallel-ingest); design lens not yet run |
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

## Result

Design: (c) freeze, build, install, with a sealed commit. Measured basis (JC busy samples):
segment build 35.1% / 52.2% (C-logs / C-wiki), strata inversion 3.3% / 3.3% (at most 12.0% /
9.8% with stage 1), Xapiand's transaction build 48.7% / 33.3%. JC's cap 55k -> 85k docs/s on
C-logs, 19k -> 40k on C-wiki (arithmetic on the profile; A5 measures). Next JC limit after it:
Xapiand's transaction build (75% / 70% of what remains), Xapiand's to fix.

## Rulings I made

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
