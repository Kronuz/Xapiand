# memory-floor-wiki: journal

State: ready for review
Quest: .campaign/xapiand/quests/memory-floor-wiki.md (the lead's; never edit it)

Keep this current and commit it with the work, so a fresh contributor can continue. `campaign
status` reads State and the first step under Next. State is one of: working, waiting on jobs <ids>,
ready for review, fixing <findings>, blocked on <who>: <what>.

## Doing

One entry (a `-` bullet) per step, newest last; the live part of this journal (State, Next, Evidence,
open findings) stays under about 150 lines: `campaign journal <id> --trim` moves old entries out.

- 2026-12-21 Step 1, the residual at master 4ea4527c7 (indexing-restructure landed): harness copied from
  memory-floor's scratch to the home's `.scratch/xapiand/memory-floor-wiki/` (`sx.sh`, `run.sh`, `capture.py`,
  `lite.sh`, `sites.py`, ...). Jobs at abfd7c7ea (code = master): 261221-233258-a93591 C-wiki S vs X 5 rounds;
  261221-233307-dc6b30 C-logs S vs X 3 rounds; 261221-233306-7c837f C-wiki lite attribution (2 snapshots from 110 MiB).
- a93591 exit 124 in 241.6 s (not the 30-minute cap: its 5 rounds ran to the end; quiet: "met CPU speed limit 68% at
  23:56:00; its result is invalid"); 7c837f and dc6b30 skipped behind it. Its rows, informative only: S peak 151.7,
  152.4, 160.0, 150.0, 151.1 (median 151.7) MiB at 2.0 s; X 141.8, 143.1, 127.8, 130.8, 134.9 (134.9) at 4.1-4.8 s;
  S/X 1.125. Resubmitted at abfd7c7ea, none chained (msg from the coordinator): 261221-235858-1de0e0 attribution,
  261221-235900-8701e5 C-wiki 5 rounds (about 4 minutes, well under the cap), 261221-235901-2101d1 C-logs 3 rounds.
- Results (all exit 0, at abfd7c7ea): C-wiki S 151.5 vs X 134.5 MiB median, S/X 1.126 (8701e5); C-logs S 97.6 vs X
  139.3, 0.701 (2101d1). Attribution (1de0e0, 160.4 MB live at 4.83 s, 4,000 objects, 3,715 prepared): parse zone
  35.5 MB, default `prepared` tuple zone holding a copy 35.5, StrataDocument 39.1 (10.5 KiB/doc), key index 9.2,
  data 4.4. Cause: `pend`'s bound counts stored data only (1.2 KiB/object vs ~40 KiB held), so every 1,000-doc
  request keeps its whole batch pending until close; and `one.prepared = prepare_plain(...)` copies into the default
  MsgPack's zone (msgpack `_assignment`). Written up in docs/perf/memory-floor.md "At master after
  indexing-restructure".

- 2026-12-22 Step 2, fix 1 (lead extended the file set to handler.cc/h, option 1 first). Checked first: the prepared
  body does not point into the parse zone (`Schema::index` builds `data_obj` fresh; every stored value is assigned
  through msgpack's `object_with_zone<msgpack::object>`, a deep copy into the destination zone, `.deps` msgpack 1e9aaaf
  `msgpack/object.hpp:269`; term and document are owned). Xapiand:c6d0e3343: `Admitted::prepared` an optional the
  prepare emplaces (no default zone, no copy); `Admitted::obj` an optional `pend` leaves empty: the body stays in the
  run (freed in the run's chore at each chunk's end) or the loop-prepared update. Test
  `tests/test_memory_floor_restore.cc` (300 plain, 300 updates pending: `pending_bodies()` 0) passes in build-dev
  (Debug); at mutant Xapiand:c3aea8a0e (branch memory-floor-wiki-mutant-pend, never land: pend moves the whole
  Admitted) it fails 300 of 300 both cases. A3 harness: `.scratch/.../a3.sh`, `a3_compare.py` (head and master as S
  against one X run per round, D198 table per arm, head/master per metric).

## Next

1. On the lead's extension of the file set to src/database/handler.cc: option 1 below, its A/B (C-wiki 5 rounds,
   C-logs 3, A/A in the same job), then A3 (speed-floor's driver, strict), then Linux memory.peak (no VM is up;
   strata's linux-vm dir is gone, so the Linux rows need a VM the lead names).

## Blocked on

Lead: the 17 MiB C-wiki gap is in `src/database/handler.cc`, outside the file set (document.cc/h, tests, the note).
Inside it, StrataDocument exact sizing saves about 11 MiB at best and needs a "built" call from the handler anyway.
Options (numbers from 1de0e0's snapshot, 4,000 pending objects):
1. `Admitted::prepared` as `std::optional`, emplaced by the prepare (moved, not copied into a default zone), and
   `one.obj` released once prepared: one 8.9 KiB zone per object, about 35 MiB at the spike, if the prepared body
   does not point into the parse zone (to check). Smallest change; no batching change, so A3 risk is low.
2. `pend` counts what a pending object holds (data + document + zones; a `held_bytes()` on the Native, which adds
   src/engine/document.h) instead of its data: bounds the peak by `PENDING_BYTES` whatever the batch size, but makes
   batch commands smaller than a log entry, an A3 risk to measure.
Recommendation: 1, with handler.cc (and tests/test_memory_floor*.cc) in the set; 2 only if 1 leaves a gap.

## Evidence

Jobs prove criteria by their tags (`--for A1`); paste `campaign brief`'s generated table here.
Write the rows of [artifact], [decision] and [manual] criteria (a `path`, a decision id, who
checked what). A row cites only what proves its criterion: every job it names passed at the code,
or is a fails-without result that still holds; a proof job still running stays in its row, where
`land` waits for it. Name the other jobs you examined, failures included, below the table (`campaign brief`
lists failed jobs no journal names), and answer each message by its id (msg-N).

| Criterion | Evidence |
|---|---|
| A2 | none yet: before rows 261221-235900-8701e5 (C-wiki 1.126), 261221-235901-2101d1 (C-logs 0.701) at abfd7c7ea = master |
| A3 | none yet |

Other jobs: 261221-233258-a93591 (exit 124: CPU speed limit 68%, rows informative), 261221-233306-7c837f and
261221-233307-dc6b30 (skipped behind it), 261221-235858-1de0e0 (attribution, exit 0).

## Result

<When the round's jobs pass: what changed, its measured effect with numbers and the jobs behind them,
and what it leaves open. Results and how it works go in the docs of the repository it changed
(docs/perf/, docs/mechanisms/, a library's own); name them here. `campaign map` shows this.>

## Rulings I made

- No StrataDocument change this round: its best in-set saving (exact sizing, ~11 MiB) cannot close 17 MiB and needs
  a handler hook; spent no experiment on it.
- The coordinator's note on a93591 said it hit the 30-minute cap; its log shows the 5 rounds finished in 241.6 s and
  quiet invalidated it for the CPU speed limit. Kept 5 rounds in one ~4-minute job (8701e5 passed).
- Session: a subagent of the lead, not a titled session of its own.
