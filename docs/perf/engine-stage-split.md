# C-wiki's engine stage split: Xapiand's adapter, prospect and strata, S against X

The engine stage is S's `engine::search` span in query-fixed-cost's stamps: `M_ENG` to `M_SRCH` around
`co_await engine::search(...)` in `DatabaseHandler::search_batch` (src/database/handler.cc:1654). This note splits
it into Xapiand's adapter, prospect's matcher and strata's reads, per class, at the p50 and the p99, against X's.

Host: Intel i9-9980HK, macOS 15.8.1, loopback, one keep-alive connection at concurrency 1, one shard, `--solo`;
C-wiki 50k documents, the kept sets at 10 draws per query (seed 7). S is the quest's head Xapiand:411535b40 (master
0b6f29289 and this note's scripts; strata 153f0d02, prospect 4e676ab; the engine's sources are 03bea35cf's); X is
v1.0.0-alpha.11 (Xapiand:cfc2a5b80). X's Glass database is one.

The load is clean: retired-segments-linger's `loadstate.sh` passes it (job 261225-084936-f6d1c0: S loaded with the
server's stop 10 s after the harness's, so its last merge commits; first try, 186,460 KiB; the wiki index's head is
seg-10, 18-21, five segments, and no file or segment id outside it), and passes it again after both strict jobs. A
dirty load (an uncommitted merge, the eleven-segment head) makes a worker redo that merge during the timed blocks;
"Server CPU" below measures it.

In short: on a clean load S's engine stage is below X's at the p50 in every class (47-56 us against 57-70) and far
below it at the p99. 64-65% of it is per-segment setup (build and term lookups, paid five times), where X's matching
is its largest part. Three changes (prospect: impacts only when pruning, one-entry term decode; Xapiand: build once
per request) predict 15-18 us off the count classes. query-fixed-cost's slower S engine (90-154 us) and 2x CPU are
its load's state: on a dirty load a worker redoes the load's last merge, 0.13-0.51 ms of CPU per request.

## Instrument

- S's stamps: local branch `probe/engine-stage-split-stamps`, Xapiand:a98229c01 (master 0b6f29289 + query-fixed-cost's
  stamps + the engine's; its `src` diff is [probe/xapiand-S.patch](engine-stage-split/probe/xapiand-S.patch), byte for
  byte), prospect's in [probe/prospect.patch](engine-stage-split/probe/prospect.patch) at its pin; X's in
  `probe/x-probe.patch` and `probe/x-engine.patch`. [probe/qfc_probe.h](engine-stage-split/probe/qfc_probe.h) stamps a
  nanosecond clock (`CLOCK_UPTIME_RAW` on `CLOCK_MONOTONIC`'s timeline) and masks points by `XAPIAND_QFC_POINTS`.
- Arms, rotated over four passes (two per strict job): s and sa (S plain twice: the A/A), spo (SP, probe off), spe
  (SP stamping `M_ENG` and `M_SRCH` only), sq (SP, query-fixed-cost's points only, none inside the engine), sp (SP,
  every point), x (X plain), xp (X stamped). Each block also reads every server thread's CPU (`proc_pidinfo`).
- The load guard: [esp_guard.sh](engine-stage-split/esp_guard.sh) loads S through retired-segments-linger's
  `stopdelay.py` (the stop 10 s late) and retries until `loadstate.sh` passes (three loads at most); every S arm
  runs only on a load it passes, so no job measures a dirty load.
- Jobs (all at Xapiand:411535b40, exit 0): builds 261225-084934-31a3a2 (S, SP) and 261225-084935-a45e89 (XP); load
  261225-084936-f6d1c0; strict passes 261225-084938-5f5670 (a, b) and 261225-084939-1cf642 (c, d); profile
  261225-084941-9cf780 (strict: `sample` 6 s per class on spo and x, then S against query-floor-wiki's S on its own
  load 261225-084937-5956da); CPU probe 261225-084942-1f2ea9 (strict, "Server CPU" below). A repeat at Xapiand:6aa45b3cc
  (261225-080957-d6939d, 261225-080958-a4cccf, 261225-081001-4049ef, same binaries' sources, its own clean load
  261225-080955-6fdf06) is the run-to-run check below.
- Scripts in [engine-stage-split/](engine-stage-split/): `esp_build.sh`, `esp_guard.sh`, `esp_stamp.sh`, `esprun.py`,
  `threadcpu.py`, `esp_prof.sh`, `esp_prof.py`, `esp_cpu.sh`, `latstamp.c` (run), `espread.py` and `espprof_read.py`
  (read). Reproduce, in `.scratch/xapiand/engine-stage-split/`: `python3 docs/perf/engine-stage-split/espread.py 10
  r3ab r3cd --gaps` (and `--note`; `r3ab` or `r3cd` alone for the halves), `espread.py 10 p3` and `espread.py 10 c3`
  (CPU), `espprof_read.py p3 20 [--parts]`.

Reading. Stamps go to the request whose client window holds them. A request's engine stage is its `M_ENG>M_SRCH`
span; its consecutive gaps go to the parts by name, so the parts add up to the stage request by request. Per
class: the p50; the band (requests whose stage sits at p40-p60) and its parts' means; the median query (the query
whose median stage is the median of the queries'), its parts the means over its own p40-p60 draws (n 8); and the
p99 tail (requests at or above the p99, n 11-17), its parts the tail's means.

## Split

### S's parts against X's, us (sp and xp; band / median query / p99 tail)

| part | repository: site | and/count | and/search | phrase/count | phrase/search |
|---|---|---|---|---|---|
| build: one segment's scorer tree, run once per segment (five) | Xapiand: src/engine/strata/search.cc:506-656, build_positional 456-502, called per segment at 897-900; prospect: `term_table::info` searcher.hh:241-250 (short lists' impacts, reader.hh:1499-1504), the scorers' constructors (search.hh) | 21.0 / 22.6 / 56.3 | 23.3 / 23.3 / 51.5 | 22.0 / 24.4 / 56.1 | 22.9 / 20.5 / 64.9 |
| term lookups: each term's info in every segment | prospect: `term_table::column` searcher.hh:293-297, `find_term` reader.hh:364-377 (termdict `find_run`, fst `floor_value`) | 12.6 / 10.8 / 25.1 | 14.2 / 12.4 / 27.4 | 12.3 / 11.0 / 28.9 | 13.3 / 17.5 / 28.8 |
| iteration: counting or collecting, and exact_count | prospect: searcher.hh:378-414 (`exact_count`, `count_task`, the collector's windows) | 8.6 / 7.3 / 121.1 | 9.6 / 11.1 / 650.2 | 8.8 / 5.8 / 29.6 | 9.0 / 6.5 / 18.6 |
| search_task: frames, segment loop, seeds, merge | prospect: shards.hh:294-312, searcher.hh:345-419 | 4.2 / 4.3 / 13.2 | 5.6 / 5.9 / 15.4 | 5.5 / 4.7 / 10.6 | 6.3 / 4.7 / 12.8 |
| adapter: frames, hold, views, snapshot, scopes, options, result, returns | Xapiand: handler.cc:1654, engine/search.cc:66-69, engine/strata/search.cc:676-760, 848-896, 903-948 (returns 935, 948), shard.cc:1699-1712 | 5.0 / 4.9 / 6.6 | 5.9 / 6.7 / 8.8 | 5.0 / 5.1 / 8.5 | 5.4 / 5.3 / 8.3 |
| strata: the reader handle's acquire | strata: include/strata/core/index.hh:1386, from shard.cc:1710 | 0.1 / 0.1 / 0.1 | 0.1 / 0.1 / 0.1 | 0.1 / 0.1 / 0.1 | 0.1 / 0.1 / 0.1 |
| **S: sum of parts** | | **51.5 / 49.8 / 222.4** | **58.7 / 59.3 / 753.4** | **53.6 / 50.9 / 133.9** | **56.9 / 54.5 / 133.5** |
| S: engine stage | p50; the median query's draws' mean (its median); the tail's mean (p99) | 51.6; 49.8 (49.8); 222.4 (203.6) | 58.9; 59.3 (59.2); 753.4 (737.1) | 53.1; 50.9 (51.1); 133.9 (123.8) | 56.8; 54.5 (54.4); 133.5 (120.8) |
| S: sum against the stage | band sum / p50; median query sum / median | -0.1%; -0.0% | -0.3%; +0.3% | +1.1%; -0.3% | +0.2%; +0.2% |
| X: prepare_mset | Xapian: `Enquire::prepare_mset` | 15.4 / 13.0 / 26.1 | 17.7 / 15.6 / 28.5 | 15.3 / 18.7 / 21.2 | 17.0 / 20.2 / 23.8 |
| X: get_mset (the match) | Xapian: `Enquire::get_mset` | 40.2 / 44.1 / 1171.3 | 46.5 / 51.0 / 1560.7 | 43.5 / 40.1 / 122.8 | 45.7 / 43.5 / 133.9 |
| X: adapter | Xapiand alpha.11: engine/xapian/search.cc:136-195, 224-232 | 2.1 / 2.3 / 3.0 | 2.6 / 2.5 / 3.7 | 2.1 / 2.0 / 2.2 | 2.2 / 2.3 / 2.6 |
| **X: sum of parts** | | **57.7 / 59.4 / 1200.3** | **66.9 / 69.0 / 1592.9** | **60.9 / 60.8 / 146.2** | **64.9 / 66.1 / 160.3** |
| X: engine stage | as for S | 57.0; 59.4 (59.9); 1200.3 (1151.9) | 69.6; 69.0 (69.1); 1592.9 (1558.0) | 61.2; 60.8 (61.7); 146.2 (136.8) | 64.6; 66.1 (66.0); 160.3 (148.0) |
| X: sum against the stage | as for S | +1.1%; -0.9% | -3.9%; -0.1% | -0.4%; -1.5% | +0.5%; +0.2% |

S's parts sum to its engine stage within 1.1% at the p50 and 0.3% at the median query in every class; the tail's
parts sum to its mean by construction. X's do within 1.5%, but for and/search at the p50 (-3.9%): its band mean
(66.9 us) sits below its p50 (69.6), whose four pass p50s (68.1-73.0) leave the median in a sparse stretch of the
distribution; the parts sum to that band's mean exactly, and to the median query within 0.1%. The full per-part
rows, with each gap, are `espread.py --gaps`.

By repository at the band (the build row apportioned by the profile's shares, as below): Xapiand's adapter is 11.3,
13.1, 14.5 and 17.8 us (its adapter row plus 30%, 31%, 43% and 54% of build); prospect is 40.1, 45.5, 39.0 and 39.0;
strata's acquire is 0.1 us. By the sampled stage's owners (p3), Xapiand owns 30.1, 28.4, 35.9 and 38.5% (its frames'
malloc and free included) and prospect with termdict, fst and bitpack the rest but 0-0.3% (strata). strata's postings
reads are prospect's iterators over the mapped segments; strata's part in them is the mapped-region check,
`residency::verified_regions::verify` (strata/core/section_io.hh:254), 1.1, 1.4, 2.5 and 2.9% of the sampled stage. No document is
read inside the stage: the hits are read after `M_SRCH`, in the results stage.

Run to run: the repeat on its own clean load (r2) reads the stage at spe 48.7, 56.9, 51.1, 54.0 us against xp 54.8,
61.3, 58.8, 60.7, and its parts within 1.0 us of these at the band (build 21.6-23.6, term lookups 12.3-14.1); the
first clean run (r1, master 03bea35cf, four segments) read spe 46.3-52.8 against xp 58.7-65.4. The split holds
across the three.

### What each part is made of (sampled profile p3, spo, share of the engine stage)

| part | and/count | and/search | phrase/count | phrase/search | top frames (share of the stage) |
|---|---|---|---|---|---|
| build | 31.4% | 24.3% | 32.9% | 34.1% | malloc and free (9.1, 8.0, 8.0, 11.1%), `build_positional` (phrase 6.0, 5.0%), `load_next_block` and `term_table::info` (the short lists' impacts), `format::competitive` (1.4-2.2%), bzero |
| term lookups | 27.8% | 27.5% | 30.7% | 34.4% | `decode_term_info` walking the run (6.2, 6.3, 7.7, 10.5%), termdict `find_run` (5.2, 5.8, 6.0, 4.7%), fst `floor_value` (3.6, 3.6, 4.4, 4.1%) |
| iteration and search_task | 29.4% | 36.9% | 26.5% | 23.6% | `postings_iterator::load_next_block`, `advance`, `scatter`, `term_scorer::score` (and/search 8.7%), `phrase_scorer::find`, `positions_reader::read` |
| adapter: hold and the rest | 11.4% | 11.4% | 9.9% | 7.9% | `hold`, `run`, malloc and free, `__next_prime` (the scopes' hash tables) |

Samples in the stage: 439, 415, 365, 343 (a share's standard error is about 2.3 points). Against p1 on the first clean
load, term lookups match (24.7-30.7% there); iteration and search_task read 23.6-36.9% against 23.5-47.3%, and/search's
10 points beyond the error. X's stage is
Xapian's to 99%: `GlassPostList::move_forward_in_chunk_to_at_least` (48.1, 31.2, 10.7, 11.7%) and `pread` (18.6,
20.1, 37.9, 41.0%), X reading its tables by syscall where S reads mapped bytes.

S against X, part by part. S's matching proper (iteration and search_task, 13-15 us) is a third of X's `get_mset`
(40-47 us), which holds X's postlist opening and reads. S pays it back in per-segment setup: build and term lookups
are 34-38 us, 64-65% of S's band, against X's `prepare_mset` at 15-18. Five segments multiply every per-segment
row: build, term lookups, the seeds and wraps.

### Per query (median of each kept query's 40 draws, sp over xp)

| class | queries | S/X p50 [p25-p75] | S slower on | median query engine S / X (us) |
|---|---|---|---|---|
| and/count | 40 | 1.07 [0.50-1.40] | 20 | 50.7 / 60.1 |
| and/search | 40 | 1.02 [0.57-1.28] | 20 | 59.8 / 69.8 |
| phrase/count | 26 | 0.95 [0.74-1.18] | 11 | 53.0 / 62.1 |
| phrase/search | 26 | 0.83 [0.71-1.18] | 11 | 54.8 / 66.0 |

Half the `and` queries are slower on S: the short ones, where five segments' setup outweighs X's one database; S's
lead is on the long ones (p25 0.50-0.57).

### The A/A and the probe's own cost

Engine stage p50 by arm, us, with the range of the four pass p50s:

| class | spe (2 stamps) | sq (query-fixed-cost's, none inside) | sp (every point) | xp |
|---|---|---|---|---|
| and/count | 47.0 [44.2-54.4] | 52.3 [43.8-60.2] | 51.6 [48.1-58.2] | 57.0 [50.6-66.8] |
| and/search | 56.0 [50.6-62.6] | 58.5 [51.5-65.8] | 58.9 [55.0-65.8] | 69.6 [68.1-73.0] |
| phrase/count | 52.0 [48.1-56.2] | 49.1 [44.5-56.1] | 53.1 [47.7-57.7] | 61.2 [54.0-68.2] |
| phrase/search | 53.1 [45.7-56.2] | 47.4 [45.5-48.9] | 56.8 [50.2-60.7] | 64.6 [56.1-70.3] |

- The A/A of the stage: spe and sq stamp nothing inside it and differ by 5.3, 2.5, 2.9 and 5.7 us, in both
  directions; S's arms' pass p50s span 3.4-16.4 us, xp's 4.9-16.2. Halves of the run (passes a-b against c-d) move
  sp's parts at the band by at most 4.3 us (build on phrase/search, 25.1 against 20.8) and keep their order in every
  class.
- The client wall's A/A, s against sa, is 0.8, 22.0, 5.2, 8.0 and 1.0 us at the p50 (floor and the four classes; s
  128.0, 139.0, 341.8, 161.5, 206.5; sa 128.8, 161.0, 347.0, 153.5, 205.5). spo (the probe compiled, off) is inside
  it: 134.0, 137.0, 323.8, 165.0, 217.0.
- A stamp costs about 0.06 us: `E_VIEW1>E_VIEWS`, two stamps with a loop's exit between, reads 0.06-0.10 us. sp's 47
  stamps inside the stage (49 gaps) cost about 3 us by stage: search_task's rows carry 15 gaps (about 0.9 us), the
  seeds and wraps 8 (0.5), build 6 (0.4), iteration and exact_count 7 (0.4), term lookups 2 (0.1), each adapter row
  1 (0.06); X's 7 gaps about 0.4 us. sp sits 1.1-4.6 us above spe: inside the arm-to-arm spread above.
  query-fixed-cost's F2 holds here too: the probe is below the run's noise.

S's engine stage is below X's at the p50 in every class (spe 47-56 against xp 57-70; the per-query medians
1.02-1.07 on `and`, 0.83-0.95 on phrase). query-fixed-cost's r1 read S at 90-154 us at the band, on a dirty load;
"Server CPU" below places that run.

### p99

S's engine tail is below X's in every class (S's p99 204, 737, 124, 121 us against X's 1152, 1558, 137, 148), and
on `and` it is iteration: 121.1 and 650.2 us of the tails' 222.4 and 753.4. The client wall's p99 (median of
passes) is S 290.0, 1301.5, 285.0, 481.5 against X 1276.0, 1999.5, 293.5, 529.5 us: 0.23x and 0.65x on `and`,
0.97x and 0.91x on phrase (sa: 324.5, 1282.5, 282.5, 502.0). Phrase's p99 misses 0.8x outside the engine stage
(S's engine tail is 13 and 27 us below X's there).

## Quests

### Per part: the change and its predicted cut

A cut is the part's stamped time (band) times the share of the part's samples the change removes; a range when the
change removes a share that depends on the query. The shares are p1's (the first clean load); p3 reads the same
frames at the same shares within its error, and `decode_term_info` higher (6.2-10.5% of the stage against
4.5-7.4%), so C's cut is if anything low. The parts here are within 2.1 us of r1's at the band.

| change | repository: site | and/count | and/search | phrase/count | phrase/search |
|---|---|---|---|---|---|
| A. Short lists' impacts only when a collector prunes: a count (no `k`) never needs them; a top-k asks when its threshold first rises | prospect: `term_table::info` searcher.hh:241-250, `complete_impacts` and `tail_impacts` reader.hh:357-361, 1499-1504 | 10.4 | 0-12.0 | 9.5 | 0-6.9 |
| B. Build the query once per request: one walk of the query tree to a flat plan (terms, weights, offsets, operators), each segment binding only its term infos; the scorers from a per-request arena | Xapiand: src/engine/strata/search.cc:456-656, the per-segment call at 897-900 | 4.7-5.1 | 4.1-5.6 | 4.1-7.1 | 6.0-9.3 |
| C. `find_term` decodes the one entry it returns: each entry's offsets kept findable without decoding the run before it | prospect: reader.hh:364-377, format.hh:363 (`decode_term_info`) | 2.5 | 2.5 | 1.6 | 3.0 |
| **predicted engine stage, from spe's p50** | | **47.0 - 17.6-18.0 = 29.0-29.4** | **56.0 - 6.6-20.1 = 35.9-49.4** | **52.0 - 15.2-18.2 = 33.8-36.8** | **53.1 - 9.0-19.2 = 33.9-44.1** |

B's range runs from its allocation share (the arena alone) to three quarters of Xapiand's build share (one walk for
every segment). The dictionary seeks (fst and termdict, 8.8-10.4% of the stage) and the iteration have no change
named: iteration is S's lead over X, and a seek per term and segment is what a segmented index pays. Merging to
fewer segments would cut every per-segment row, but a live index keeps several; it is not counted.

### The residuals on a clean load

F7 sets each class's target at X's engine stage less a residual: what the wall still misses of 0.8x X's after
query-fixed-cost's 10-15 us fixed-cost cut and S's engine gap to X's, `S wall p50 - 0.8 x X wall p50 - (10..15) +
(X engine - S engine)` (spe and xp). Its residuals (and/count 3-8 us, phrase/count 3-20, and/search 26-31) came from
query-fixed-cost's r1, on a dirty load; recomputed from r1 here they were 0-4, 14-19, 29-34 and 39-44. On the two
clean runs, with S's wall read from s and from sa (the A/A):

| class | r3, s | r3, sa | r2, s | r2, sa | median of the four | recomputed (r1) |
|---|---|---|---|---|---|---|
| and/count | none (-7.6..-2.6) | 14.4-19.4 | none (-6.8..-1.8) | none (-8.3..-3.3) | none (-7.2..-2.2) | 0-4 |
| and/search | 40.0-45.0 | 45.2-50.2 | 42.1-47.1 | 9.1-14.1 | 41.1-46.1 | 14-19 |
| phrase/count | 31.3-36.3 | 23.3-28.3 | 33.2-38.2 | 25.2-30.2 | 28.3-33.3 | 29-34 |
| phrase/search | 48.2-53.2 | 47.2-52.2 | 28.9-33.9 | 29.4-34.4 | 38.3-43.3 | 39-44 |

A residual is a difference of walls, and the wall's A/A is 1-22 us inside one job (and/count's s and sa here 22 us
apart, and/search's 33 us in r2), so one run does not resolve it to its 5 us band. At the median of the four
estimates the recomputed set holds on and/count (no residual: S's wall is 0.79-0.91x X's), phrase/count and
phrase/search; and/search's is 41-46, not 14-19 (S's and/search wall 0.85-0.95x X's, its engine 13.6 us below).

The phrase and and/search residuals (28-46 us) exceed what the engine can give: S's engine is already 9-14 us below
X's there, and A-C together cut 7-20 us more. Their misses sit outside the engine stage, on the request path
around it.

### The named quests' first criteria

Each criterion is S's engine stage (`M_ENG>M_SRCH`, the spe arm: SP stamping those two points only) at the p50 under
`strict`, on a load `loadstate.sh` passes, against xp's in the same job, the s/sa A/A and spe's pass range beside
it, the per-query medians beside the band. The target is X's engine stage less the residual's larger end: the clean
load's (median of the four) first, the recomputed and F7's beside it. Which set rules is the lead's.

| quest | its first criterion (clean-load residuals) | recomputed (r1); F7 | S now (spe; sp per query) | predicted after its changes |
|---|---|---|---|---|
| prospect-and-cost (A, C; B with it or in Xapiand's own quest) | and/count engine p50 at most 57.0 us (X's, no residual), per-query median at most 60.1; and/search at most 23.6 (69.6 - 46) | and/count 53.0, and/search 50.6; F7: and/count 49.0 (per query 45.1), and/search 38.6 | and/count 47.0 (met), 50.7 per query (met); and/search 56.0 (32.4 over) | and/count 29.0-29.4: met; and/search 35.9-49.4: 12.3-25.8 over (met against the recomputed 50.6) |
| prospect-phrase-cost (A, C; B as above) | phrase/count engine p50 at most 28.2 us (61.2 - 33); phrase/search at most 21.6 (64.6 - 43) | phrase/count 27.2, phrase/search 20.6; F7: phrase/count 41.2 (per query 49.5), phrase/search none stated | phrase/count 52.0, 53.0 per query; phrase/search 53.1, 54.8 per query | phrase/count 33.8-36.8: 5.6-8.6 over (met against F7's 41.2); phrase/search 33.9-44.1: 12.3-22.5 over |
| and-search-hits | not needed for the engine: the hits stage sits after `M_SRCH` and this split does not measure it; and/search's residual (41-46 us) is the request path outside the engine, where query-fixed-cost read S's hits below X's (124.5 against 147.9) | | | |
| phrase-p99-tail | the phrase wall p99 at most 0.8x X's (now 0.97x and 0.91x); its engine tail is below X's, so the criterion's stage split must come from the request path outside the engine | | S's engine p99 124 and 121 against X's 137 and 148 | |

### Server CPU: the hunt row

The hunt row: S's server CPU per request on C-wiki read 2x X's in query-fixed-cost's r1 (0.423 against 0.205 ms on
and/count, job 261224-193625-6f1c97), where query-floor-wiki read 0.206 against 0.239. Server CPU per request, ms,
by thread (median over passes; process user+sys over each block), on clean loads:

| class | s, head (r3) | x (r3) | s, head (p3) | qfw, S-83c4af6df (p3) |
|---|---|---|---|---|
| floor | 0.115 | 0.133 | 0.125 | 0.117 |
| and/count | 0.137 | 0.212 | 0.152 | 0.165 |
| and/search | 0.341 | 0.437 | 0.329 | 0.350 |
| phrase/count | 0.152 | 0.152 | 0.141 | 0.160 |
| phrase/search | 0.216 | 0.213 | 0.191 | 0.222 |

On a clean load S uses 0.65-1.01x X's CPU, all of it on `reactor-1` (S runs the request inline on its reactor; X's
is on unnamed threads); no worker thread runs. Against query-floor-wiki's S the head is 0.86-1.07x (S-83c4af6df's
load is guarded on its wiki index, seven segments: that binary leaves its meta index's merge uncommitted at every
load, seg-2.sx and seg-5, three of three), so no commit range holds a CPU regression.

The 2x is a dirty load. c3 (job 261225-084942-1f2ea9, strict, `esp_cpu.sh`) runs query-fixed-cost's S (Q,
Xapiand:639b81c20) and the head's S each on the head's clean load and on a fresh load by Q as the speed jobs load
(the stop not delayed), every run on an APFS clone of its data. Q's load is retired-segments-linger's dirty state:
228,936 KiB, the eleven-segment head (seg-1..9, 11, 12), seg-10.sx left and seg-10 never committed.

| class | s: head on its clean load | q: Q on the clean load | qq: Q on Q's load | qs: head on Q's load |
|---|---|---|---|---|
| floor | 126.0 / 0.120 | 138.0 / 0.128 | 126.0 / 0.247 (workers 0.130) | 114.5 / 0.255 (workers 0.138) |
| and/count | 144.0 / 0.140 | 150.0 / 0.146 | 213.0 / 0.436 (workers 0.228) | 186.0 / 0.405 (workers 0.209) |
| and/search | 339.8 / 0.333 | 329.2 / 0.337 | 409.5 / 0.866 (workers 0.453) | 432.2 / 0.991 (workers 0.513) |
| phrase/count | 152.8 / 0.145 | 155.2 / 0.148 | 200.5 / 0.401 (workers 0.209) | 216.5 / 0.436 (workers 0.225) |
| phrase/search | 188.2 / 0.200 | 194.5 / 0.209 | 280.2 / 0.544 (workers 0.269) | 346.0 / 0.705 (workers 0.359) |

(client wall p50 us / server CPU ms per request; two passes; workers: the `Xapiand:W12`-`W15` threads, one per
pass, mean over passes.) On the dirty load either binary runs one worker per pass at 0.13-0.51 ms per request and
the reactor pays up to 0.15 ms more (0.207 against 0.139 on and/count); the query classes' wall grows by 42-158 us.
On the clean load Q runs like the head. That worker is the merge the load left uncommitted, redone after each reopen
(retired-segments-linger's W14, docs/perf/retired-segments-linger.md), and the reactor's extra is the eleven
segments the head still names: query-fixed-cost's r1 and r2 loaded to that state (234-235 MB), so their S arms'
CPU (0.42-0.80 ms) and S engine stage (90-154 us against 47-56 here) are its, not the code's. Whether a load ends
clean is a race at the stop (retired-segments-linger), not a commit range; merges-settle-at-stop (strata:b0d2321f3)
fixes it in strata, and until Xapiand pins it every speed job needs the guard.
