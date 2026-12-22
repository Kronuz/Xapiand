# memory-floor-wiki: journal history

Doing entries trimmed from the journal, oldest first.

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

