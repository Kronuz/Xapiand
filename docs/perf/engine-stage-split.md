# C-wiki's engine stage split: Xapiand's adapter, prospect and strata, S against X

The engine stage is S's `engine::search` span in query-fixed-cost's stamps: `M_ENG` to `M_SRCH` around
`co_await engine::search(...)` in `DatabaseHandler::search_batch` (src/database/handler.cc:1654). This note splits
it into Xapiand's adapter, prospect's matcher and strata's reads, per class, at the p50 and the p99, against X's.

Host: Intel i9-9980HK, macOS 15.8.1, loopback, one keep-alive connection at concurrency 1, one shard, `--solo`;
C-wiki 50k documents, the kept sets at 10 draws per query (seed 7). S is master at Xapiand:03bea35cf (strata
153f0d02, prospect 4e676ab); X is v1.0.0-alpha.11 (Xapiand:cfc2a5b80). S's load leaves four segments in its shard;
X's Glass database is one.

In short: on a clean load S's engine stage is at or below X's at the p50 (46-53 us against 59-65) and far below it
at the p99. 60-64% of it is per-segment setup (build and term lookups, paid four times), where X's matching is its
largest part. Three changes (prospect: impacts only when pruning, one-entry term decode; Xapiand: build once per
request) predict 15-18 us off the count classes. query-fixed-cost's slower S engine (90-154 us) and 2x CPU are its
load's state, not master's code: on that load a worker thread burns 0.13-0.48 ms per request.

## Instrument

- S's stamps: local branch `probe/engine-stage-split-stamps`, Xapiand:d9e287304 (master + query-fixed-cost's stamps +
  the engine's), in [probe/xapiand-S.patch](engine-stage-split/probe/xapiand-S.patch); prospect's in
  [probe/prospect.patch](engine-stage-split/probe/prospect.patch) at its pin; X's in `probe/x-probe.patch` and
  `probe/x-engine.patch`. [probe/qfc_probe.h](engine-stage-split/probe/qfc_probe.h) stamps a nanosecond clock
  (`CLOCK_UPTIME_RAW` on `CLOCK_MONOTONIC`'s timeline) and masks points by `XAPIAND_QFC_POINTS`.
- Arms, rotated over four passes (two per strict job): s and sa (S plain twice: the A/A), spo (SP, probe off), spe
  (SP stamping `M_ENG` and `M_SRCH` only), sq (SP, query-fixed-cost's points only, none inside the engine), sp (SP,
  every point), x (X plain), xp (X stamped). Each block also reads every server thread's CPU (`proc_pidinfo`).
- Jobs: builds 261224-205239-f3ad1a (S, SP) and 261224-205240-6854ac (XP); load 261224-205331-4f52eb; strict passes
  261224-205414-be6e9b (a, b) and 261224-205415-41cda8 (c, d); profile 261224-205823-2efc1c (strict: `sample` 6 s per
  class on spo and x, then S against query-floor-wiki's S, its load 261224-205821-ce6520); CPU probe
  261224-221548-4c822b (strict, "Server CPU" below). All exit 0.
- Scripts in [engine-stage-split/](engine-stage-split/): `esp_build.sh`, `esp_stamp.sh`, `esprun.py`,
  `threadcpu.py`, `esp_prof.sh`, `esp_prof.py`, `esp_cpu.sh`, `latstamp.c` (run), `espread.py` and
  `espprof_read.py` (read). The jobs ran them from `.scratch/xapiand/engine-stage-split/`, whose `as-run.sha256`
  holds their bytes as run (`esp_build.sh` now reads the patches beside it; the readers gained the tables below).
  Reproduce, in the scratch directory: `python3 docs/perf/engine-stage-split/espread.py 10 r1ab r1cd --gaps` (and
  `--note`; `r1ab` or `r1cd` alone for the halves), `espread.py 10 p1` and `espread.py 10 c1` (CPU),
  `espprof_read.py p1 20 [--parts]`.

Reading. Stamps go to the request whose client window holds them. A request's engine stage is its `M_ENG>M_SRCH`
span; its consecutive gaps go to the parts by name, so the parts add up to the stage request by request. Per
class: the p50; the band (requests whose stage sits at p40-p60) and its parts' means; the median query (the query
whose median stage is the median of the queries'), its parts the means over its own p40-p60 draws (n 8); and the
p99 tail (requests at or above the p99, n 11-17), its parts the tail's means.

## Split

### S's parts against X's, us (sp and xp; band / median query / p99 tail)

| part | repository: site | and/count | and/search | phrase/count | phrase/search |
|---|---|---|---|---|---|
| build: one segment's scorer tree, run once per segment (four) | Xapiand: src/engine/strata/search.cc:506-656, build_positional 456-502, called per segment at 897-900; prospect: `term_table::info` searcher.hh:241-250 (short lists' impacts, reader.hh:1499-1504), the scorers' constructors (search.hh) | 22.5 / 21.0 / 71.1 | 24.4 / 26.6 / 44.5 | 22.0 / 21.8 / 59.3 | 22.7 / 20.0 / 57.4 |
| term lookups: each term's info in every segment | prospect: `term_table::column` searcher.hh:293-297, `find_term` reader.hh:364-377 (termdict `find_run`, fst `floor_value`) | 12.8 / 9.4 / 35.3 | 13.8 / 15.3 / 35.1 | 10.9 / 10.1 / 28.9 | 11.2 / 11.6 / 22.9 |
| iteration: counting or collecting, and exact_count | prospect: searcher.hh:378-414 (`exact_count`, `count_task`, the collector's windows) | 9.4 / 11.4 / 146.5 | 11.4 / 6.0 / 812.5 | 10.1 / 7.4 / 17.2 | 10.1 / 5.9 / 24.8 |
| search_task: frames, segment loop, seeds, merge | prospect: shards.hh:294-312, searcher.hh:345-419 | 4.9 / 5.5 / 27.2 | 6.6 / 5.3 / 24.4 | 5.6 / 6.3 / 11.0 | 6.5 / 7.2 / 21.8 |
| adapter: frames, hold, views, snapshot, scopes, options, result, returns | Xapiand: handler.cc:1654, engine/search.cc:66-69, engine/strata/search.cc:676-760, 848-896, 903-948 (returns 935, 948), shard.cc:1699-1712 | 5.8 / 4.8 / 9.1 | 6.8 / 6.9 / 11.5 | 5.2 / 4.8 / 9.5 | 5.6 / 6.4 / 6.2 |
| strata: the reader handle's acquire | strata: include/strata/core/index.hh:1386, from shard.cc:1710 | 0.1 / 0.1 / 0.2 | 0.2 / 0.1 / 0.1 | 0.1 / 0.1 / 0.1 | 0.2 / 0.1 / 0.1 |
| **S: sum of parts** | | **55.6 / 52.3 / 289.3** | **63.2 / 60.2 / 928.1** | **53.9 / 50.5 / 125.9** | **56.3 / 51.2 / 133.3** |
| S: engine stage | p50; the median query's draws' mean (its median); the tail's mean (p99) | 55.5; 52.3 (51.7); 289.3 (229.2) | 62.9; 60.2 (60.6); 928.1 (777.8) | 53.2; 50.5 (50.5); 125.9 (117.0) | 55.4; 51.2 (51.6); 133.3 (124.3) |
| S: sum against the stage | band sum / p50; median query sum / median | +0.2%; +1.0% | +0.4%; -0.5% | +1.3%; -0.0% | +1.6%; -0.8% |
| X: prepare_mset | Xapian: `Enquire::prepare_mset` | 16.1 / 19.7 / 24.2 | 17.1 / 14.9 / 25.7 | 16.8 / 18.1 / 26.7 | 17.5 / 20.2 / 21.5 |
| X: get_mset (the match) | Xapian: `Enquire::get_mset` | 40.2 / 36.5 / 1194.5 | 43.1 / 44.6 / 1530.8 | 46.1 / 44.2 / 148.2 | 45.7 / 43.4 / 129.4 |
| X: adapter | Xapiand alpha.11: engine/xapian/search.cc:136-195, 224-232 | 2.2 / 2.1 / 3.0 | 2.6 / 2.5 / 3.7 | 2.3 / 2.1 / 2.9 | 2.4 / 2.4 / 5.8 |
| **X: sum of parts** | | **58.4 / 58.3 / 1221.7** | **62.8 / 62.0 / 1560.2** | **65.1 / 64.3 / 177.9** | **65.6 / 66.0 / 156.7** |
| X: engine stage | as for S | 58.7; 58.3 (58.3); 1221.7 (1145.8) | 63.4; 62.0 (62.8); 1560.2 (1525.7) | 65.3; 64.3 (64.5); 177.9 (156.6) | 65.4; 66.0 (66.1); 156.7 (145.7) |
| X: sum against the stage | as for S | -0.5%; -0.1% | -1.0%; -1.3% | -0.3%; -0.2% | +0.3%; -0.1% |

Every class's parts sum to its engine stage within 1.6% at the p50 and 1.3% at the median query, for S and X; the
tail's parts sum to its mean by construction. The full per-part rows, with each gap, are `espread.py --gaps`.

By repository at the band (the build row apportioned by the profile below): Xapiand's adapter is 12.5, 14.3, 14.7
and 18.0 us (its adapter row plus 30%, 31%, 43% and 54% of build); prospect is 43.0, 48.7, 39.1 and 38.1; strata's
acquire is 0.1-0.2 us. strata's postings reads are prospect's iterators over the mapped segments; strata's part in
them is the mapped-region check, `residency::verified_regions::verify` (strata/core/section_io.hh:254), 1.4%, 1.8%,
2.6% and 4.8% of the sampled stage (0.6-2.4 us inside prospect's rows). No document is read inside the stage: the
hits are read after `M_SRCH`, in the results stage.

### What each part is made of (sampled profile, spo, share of the engine stage)

| part | and/count | and/search | phrase/count | phrase/search | top frames |
|---|---|---|---|---|---|
| term lookups (`column`, `add`, `find_term`) | 30.2% | 24.7% | 30.7% | 27.5% | fst `floor_value` and termdict `find_run` 12.6, 6.6, 13.5, 9.0%; `decode_term_info` walking the run 5.8, 4.5, 4.6, 7.4% |
| short lists' impacts at the scorer's build (`info` less `column`) | 15.0% | 9.6% | 15.5% | 11.6% | `load_next_block`, `term_table::info`, `format::competitive`, malloc |
| Xapiand's own build (no prospect frame below it) | 9.7% | 6.0% | 15.5% | 20.9% | `build_positional`, malloc and free (6.8, 3.3, 6.6, 10.1%) |
| the rest of build (prospect's scorer constructors) | 7.7% | 4.0% | 4.8% | 5.9% | `postings_iterator` and `positions_reader` constructors |
| iteration and search_task | 23.9% | 47.3% | 23.5% | 24.3% | `postings_iterator::advance`, `term_scorer::score`, `conjunction_scorer::align`, `phrase_scorer::find` |
| adapter: hold and the rest | 13.6% | 8.4% | 10.0% | 9.8% | `hold`, `run`, malloc and free |

Samples in the stage: 414, 332, 349, 378 (a share's standard error is about 2.5 points). X's stage is Xapian's to
96.1-99.3%: `GlassPostList::move_forward_in_chunk_to_at_least` (43.4, 29.0, 13.2, 9.1%) and `pread` (22.4, 20.8,
36.8, 42.5%), X reading its tables by syscall where S reads mapped bytes.

S against X, part by part. S's matching proper (iteration and search_task, 14-18 us) is a third of X's
`get_mset` (40-46 us), which holds X's postlist opening and reads. S pays it back in per-segment setup: build and
term lookups are 33-38 us, 60-64% of S's stage, against X's `prepare_mset` at 16-18. Four segments multiply every
per-segment row: build, term lookups, the seeds and wraps.

### Per query (median of each kept query's 40 draws, sp over xp)

| class | queries | S/X p50 [p25-p75] | S slower on | median query engine S / X (us) |
|---|---|---|---|---|
| and/count | 40 | 1.03 [0.57-1.40] | 21 | 52.3 / 59.8 |
| and/search | 40 | 1.09 [0.58-1.41] | 21 | 61.2 / 63.5 |
| phrase/count | 26 | 0.88 [0.70-1.12] | 11 | 52.4 / 65.1 |
| phrase/search | 26 | 0.91 [0.72-1.14] | 10 | 53.1 / 66.1 |

### The A/A and the probe's own cost

Engine stage p50 by arm, us, with the range of the four pass p50s:

| class | spe (2 stamps) | sq (query-fixed-cost's, none inside) | sp (every point) | xp |
|---|---|---|---|---|
| and/count | 46.3 [39.1-50.9] | 41.2 [38.7-51.9] | 55.5 [50.2-73.0] | 58.7 [57.6-61.2] |
| and/search | 52.8 [46.2-60.8] | 46.0 [44.6-49.0] | 62.9 [59.9-72.1] | 63.4 [54.8-66.0] |
| phrase/count | 49.6 [41.4-55.0] | 41.1 [32.9-43.7] | 53.2 [50.3-55.7] | 65.3 [64.0-67.6] |
| phrase/search | 51.0 [47.7-55.6] | 45.8 [25.8-51.3] | 55.4 [49.6-58.0] | 65.4 [60.8-67.3] |

- The A/A of the stage: spe and sq stamp nothing inside it and differ by 5.1, 6.8, 8.5 and 5.2 us (sq lower with
  more stamps); S's arms' pass p50s span 4.4-25.5 us, xp's 3.6-11.2. Halves of the run (passes a-b against c-d) move
  sp's parts at the band by at most 4.4 us (build on and/count, 24.5 against 20.1) and keep their order in every class.
- The client wall's A/A, s against sa, is 18.2, 18.8, 13.0 and 1.7 us at the p50 (s 129.0, 313.0, 147.0, 194.8; sa
  147.2, 331.8, 160.0, 196.5). spo (the probe compiled, off) is inside it: 146.5, 328.0, 158.2, 203.5.
- A stamp costs about 0.06 us: `E_VIEW1>E_VIEWS`, two stamps with a loop's exit between, reads 0.06-0.07 us, and
  the eight seed-and-wrap gaps of a request sum to 0.55-0.61 us. sp's 47 stamps inside the stage (49 gaps) cost
  about 3 us by stage: search_task's rows carry 15 gaps (about 0.9 us), the seeds and wraps 8 (0.5), build 6 (0.4),
  iteration and exact_count 7 (0.4), term lookups 2 (0.1), each adapter row 1 (0.06); X's 7 gaps about 0.4 us. sp
  sits 3.6-10.1 us above spe and 9.6-16.9 above sq: the rest of that is the arm-to-arm spread above, not the
  stamps. query-fixed-cost's F2 holds here too: the probe is below the run's noise.

S's engine stage is at or below X's at the p50 in every class (spe 46-53 against xp 59-65; the per-query medians
1.03-1.09 on `and`, 0.88-0.91 on phrase). query-fixed-cost's r1 read S at 90-154 us at the band, in a run whose S
burned twice X's CPU; "Server CPU" below places that run.

### p99

S's engine tail is below X's in every class (S's p99 229, 778, 117, 124 us against X's 1146, 1526, 157, 146), and
on `and` it is iteration: 146.5 and 812.5 us of the tails' 289.3 and 928.1. The client wall's p99 (median of
passes) is S 287.5, 1111.0, 268.0, 485.0 against X 1156.0, 1875.5, 278.5, 499.0 us: 0.25x and 0.59x on `and`,
0.96x and 0.97x on phrase. Phrase's p99 misses 0.8x outside the engine stage (S's engine tail is 40 and 21 us below
X's there).

## Quests

### Per part: the change and its predicted cut

A cut is the part's stamped time (band) times the share of the part's samples the change removes; a range when the
change removes a share that depends on the query.

| change | repository: site | and/count | and/search | phrase/count | phrase/search |
|---|---|---|---|---|---|
| A. Short lists' impacts only when a collector prunes: a count (no `k`) never needs them; a top-k asks when its threshold first rises | prospect: `term_table::info` searcher.hh:241-250, `complete_impacts` and `tail_impacts` reader.hh:357-361, 1499-1504 | 10.4 | 0-12.0 | 9.5 | 0-6.9 |
| B. Build the query once per request: one walk of the query tree to a flat plan (terms, weights, offsets, operators), each segment binding only its term infos; the scorers from a per-request arena | Xapiand: src/engine/strata/search.cc:456-656, the per-segment call at 897-900 | 4.7-5.1 | 4.1-5.6 | 4.1-7.1 | 6.0-9.3 |
| C. `find_term` decodes the one entry it returns: each entry's offsets kept findable without decoding the run before it | prospect: reader.hh:364-377, format.hh:363 (`decode_term_info`) | 2.5 | 2.5 | 1.6 | 3.0 |
| **predicted engine stage, from spe's p50** | | **46.3 - 17.6-18.0 = 28.3-28.7** | **52.8 - 6.6-20.1 = 32.7-46.2** | **49.6 - 15.2-18.2 = 31.4-34.4** | **51.0 - 9.0-19.2 = 31.8-42.0** |

B's range runs from its allocation share (the arena alone) to three quarters of Xapiand's build share (one walk for
four segments). The dictionary seeks (fst and termdict, 7-14% of the stage) and the iteration have no change named:
iteration is S's lead over X, and a seek per term and segment is what a segmented index pays. Merging to fewer
segments would cut every per-segment row, but a live index keeps several; it is not counted.

### The named quests' first criteria

Each criterion is S's engine stage (`M_ENG>M_SRCH`, the spe arm: SP stamping those two points only) at the p50 under
`strict`, against xp's in the same job, the s/sa A/A and spe's pass range beside it, the per-query medians beside the
band. The targets are X's engine stage here less each class's residual as F7 rules it (and/count 3-8 us at the
band, 10-15 by per-query medians; phrase/count 3-20 and 7.6-12.6; and/search 26-31), the larger end taken.

| quest | its first criterion | S now (spe; sp per query) | predicted after its changes |
|---|---|---|---|
| prospect-and-cost (A, C; B with it or in Xapiand's own quest) | and/count engine p50 at most 50.7 us (58.7 - 8), per-query median at most 44.8 (59.8 - 15); and/search at most 32.4 (63.4 - 31) | and/count 46.3 (met at the band), 52.3 per query (7.5 over); and/search 52.8 (20.4 over) | and/count 28.3-28.7 (per query 34.3-34.7): met; and/search 32.7-46.2: 0.3-13.8 over even with A's whole share |
| prospect-phrase-cost (A, C; B as above) | phrase/count engine p50 at most 45.3 us (65.3 - 20), per-query median at most 52.5 (65.1 - 12.6); phrase/search: F7 states no residual; this run's (below, 39-44) would set it at 21.4 (65.4 - 44) | phrase/count 49.6 (4.3 over), 52.4 per query (met); phrase/search 51.0 | phrase/count 31.4-34.4 (per query 34.2-37.2): met; phrase/search 31.8-42.0: 10.4-20.6 over 21.4 |
| and-search-hits | not needed for the engine: the hits stage sits after `M_SRCH` and this split does not measure it; query-fixed-cost read S's hits below X's (124.5 against 147.9) | | |
| phrase-p99-tail | the phrase wall p99 at most 0.8x X's (now 0.96x and 0.97x); its engine tail is below X's, so the criterion's stage split must come from the request path outside the engine | S's engine p99 117 and 124 against X's 157 and 146 | |

F7's residuals come from query-fixed-cost's r1, whose S ran on a load that keeps a worker thread busy (below). Recomputed from this run's
walls (S's p50 less 0.8x X's, less query-fixed-cost's 10-15 us fixed-cost cut, less S's engine gap to X's), the
residuals are 0-4 us (and/count), 14-19 (and/search), 29-34 (phrase/count) and 39-44 (phrase/search): S's walls
here sit at 0.81, 0.85, 0.99 and 1.00x X's, and its engine 11-16 us below X's, so on phrase its cost is outside the
engine. The wall's A/A (13-19 us on three classes) is as large as the `and` residuals. Which residuals set the
quests is the lead's ruling.

### Server CPU: the hunt row

The hunt row: S's server CPU per request on C-wiki read 2x X's in query-fixed-cost's r1 (0.423 against 0.205 ms on
and/count, job 261224-193625-6f1c97), where query-floor-wiki read 0.206 against 0.239. Server CPU per request, ms,
by thread (median over passes; process user+sys over each block):

| class | s, master (r1) | x (r1) | s, master (p1) | qfw, S-83c4af6df (p1) |
|---|---|---|---|---|
| floor | 0.119 | 0.120 | 0.117 | 0.119 |
| and/count | 0.128 | 0.193 | 0.134 | 0.153 |
| and/search | 0.307 | 0.406 | 0.308 | 0.354 |
| phrase/count | 0.141 | 0.141 | 0.134 | 0.152 |
| phrase/search | 0.208 | 0.208 | 0.198 | 0.210 |

S's CPU per request did not grow from query-floor-wiki's S to master: master is 0.87-0.98x S-83c4af6df's, all of
it on `reactor-1` (S runs the request inline on its reactor; X's is on unnamed threads), so no commit range holds a
CPU regression. Against X, S uses 0.66-1.00x X's CPU.

The 2x is the data query-fixed-cost's S loaded. c1 (job 261224-221548-4c822b, strict, `esp_cpu.sh`) runs
query-fixed-cost's S (Q, Xapiand:639b81c20) and master's S each on master's load and on a fresh load by Q, every run
on an APFS clone of its data:

| class | s: master on master's load | q: Q on master's load | qq: Q on Q's load | qs: master on Q's load |
|---|---|---|---|---|
| floor | 117.5 / 0.113 | 111.0 / 0.106 | 137.0 / 0.269 (W14 0.143) | 116.5 / 0.248 (W14 0.131) |
| and/count | 139.5 / 0.138 | 136.0 / 0.131 | 210.5 / 0.428 (W14 0.221) | 223.5 / 0.448 (W14 0.233) |
| and/search | 317.0 / 0.309 | 312.8 / 0.315 | 417.2 / 0.843 (W14 0.440) | 433.8 / 0.910 (W14 0.475) |
| phrase/count | 130.8 / 0.124 | 138.0 / 0.133 | 220.0 / 0.442 (W14 0.227) | 299.5 / 0.716 (W14 0.434) |
| phrase/search | 168.5 / 0.182 | 161.2 / 0.176 | 276.2 / 0.546 (W14 0.276) | 350.5 / 0.709 (W14 0.354) |

(client wall p50 us / server CPU ms per request; two passes.) On Q's load either binary runs a worker thread,
`Xapiand:W14`, at 0.13-0.48 ms per request, and the reactor itself takes up to 0.18 ms more (0.206 against 0.131 on
and/count for Q); the query classes' wall grows by 74-182 us. On master's load Q runs like master. query-fixed-cost's r1 and r2
loaded with Q (234-235 MB on disk after the load, as Q's load here), so their S arms carry this thread: their CPU (0.42-0.80 ms) and their S engine stage (90-154 us
against 46-63 here) are this state's, not master's.

Q's load differs from master's in its strata index's root records (`.xapiand/root/records`: a 210-byte manifest
and no segment, against master's 2,298-byte manifest and `seg-28.sx`), in eight merged-away segment files left
beside the merged one (`wiki/strata/seg-1,2,4-9.sx`, 5.2-5.6 MB each, beside `seg-10.sx`), and in its group
journal's turns (1-2 against 37-38): 229,000 against 186,272 KiB. S-83c4af6df's load has root record segments
(`seg-1.sx`, `seg-3.sx`) and no leftover files, like master's. The commits between Q and master's S are
1de554664 ("Place a created index at the root before writing its settings") and 90eb9a5f7 ("Check a create's
settings before its place"), with two merges: the load-time difference sits in 639b81c20..03bea35cf, and since
S-83c4af6df's load is clean, it entered in 83c4af6df..639b81c20. Open: what W14 runs on such a data directory, and
that master does not settle it (qs): a `sample` of W14 on Q's load is the next probe.
