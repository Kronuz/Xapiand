# Query fixed cost: the stage split (S at master, X at v1.0.0-alpha.11)

Measurements behind [docs/design/query-fixed-cost.md](../design/query-fixed-cost.md). Host: Intel i9-9980HK, macOS
15.8.1, loopback, one keep-alive connection, one shard, `--solo`; C-wiki 50k documents, C-logs 200k.

## Instrument

A stage probe stamps `CLOCK_MONOTONIC` at each stage boundary of the reply's path into a mapped array (on only when
`XAPIAND_QFC_STAMPS` names its file); the client (`latstamp`, harness/latency's `latclient` plus each request's start
on the same clock) gives each request's wall. Each server stamp carries the request id set at the idle read's wake
(`H_READ`) and the thread. Consecutive stamps on the reply's path give its gaps, which add up to the client's wall by
construction: the tables bucket every microsecond, they do not prove that nothing is missed. macOS's monotonic clock
ticks in 1 us, so single gaps are coarse; the tables average 120-335 requests per cell.

- S's points: branch `probe/query-fixed-cost-stamps`, Xapiand:992171d02 (src/qfc_probe.h, search_views.cc,
  handler.cc), plus `http_lib-S.patch` (http_lib's connection loop): S's base plus the stamps only.
- X's points: `x-probe.patch` over v1.0.0-alpha.11 (Xapiand:cfc2a5b80) and its http_lib, the same names.
- Scripts in `.scratch/xapiand/query-fixed-cost/`: `qfc_build.sh`, `stamp.sh` (r1), `stamp2.sh` (named arms),
  `stamprun.py`, `stampread.py` (all-request means, every gap), `median.py` (the band split below), `latstamp.c`.

Arms: s (S plain: Xapiand:639b81c20, master's src at the quest's start), sp (S with stamps), sp0 (the SP binary with
its stamps off), x (X plain: query-floor-wiki's `xapiand-X`), xp (X with stamps). Builds 261224-193614-609c6b (S),
261224-193624-3bf0e1 (SP), 261224-193615-fb99ff (XP). Each run rotates its arms over four passes (as named, reversed,
shifted, shifted and reversed). Queries: the kept sets at their range draws (seed 7).

| run | job | corpus, classes | arms | draws |
|---|---|---|---|---|
| r1 | 261224-193625-6f1c97 (strict) | C-wiki: floor (300 per pass), 40 `and` and 26 phrase queries as count and search | s, sp, x, xp | 10 |
| r2 wiki | 261224-205457-8abc11 (strict) | as r1 | s, sp, sp0 | 10 |
| r2 logs | 261224-205458-4210d3, 261224-205459-7816df (strict: S's arms, then X's) | C-logs: 10 agg_terms and 10 agg_stats queries, search | s, sp; x, xp | 15 |

median.py read r1 in job 261224-204943-106a59 and r2 logs in job 261224-210822-d00c1e; r2 wiki's reading is in its
own log (`r2/wiki/median.md`).

## The reading: the p40-p60 band

The targets are p50 and p99, so the split is read at the median: per class, arm and pass, the requests whose wall
sits between that pass's p40 and p60, their gaps averaged per stage. The all-request means of the first draft
(`r1/table.md`) carry each arm's tail: X's and/count engine mean is 120.9 us, its band 61.5.

## Client wall, us (p50, median of four passes; range of the pass p50s)

| class | s (r1) | sp (r1) | x (r1) | xp (r1) | s (r2) | sp0 (r2) | sp (r2) |
|---|---|---|---|---|---|---|---|
| floor | 131.5 [116-136] | 132.0 [116-142] | 122.5 [117-129] | 158.5 [149-165] | 137.5 [133-173] | 137.5 [117-142] | 127.5 [119-140] |
| and/count | 203.0 [185-225] | 205.0 [186-221] | 167.0 [156-183] | 212.0 [188-236] | 206.0 [193-262] | 207.5 [181-228] | 200.0 [191-205] |
| and/search | 398.0 [375-404] | 408.0 [393-449] | 382.0 [339-394] | 398.0 [355-458] | 437.0 [372-484] | 442.0 [424-449] | 406.0 [369-443] |
| phrase/count | 206.5 [184-224] | 228.0 [217-247] | 149.0 [144-187] | 189.0 [153-195] | 250.5 [211-295] | 232.0 [219-261] | 210.5 [205-215] |
| phrase/search | 283.0 [247-297] | 295.0 [287-328] | 204.0 [190-235] | 221.0 [196-262] | 303.5 [230-355] | 292.0 [275-295] | 262.0 [255-284] |

### Where SP's overhead sits (F2)

It is not the probe. r1 read sp 12-22 us above s on phrase (+21.5 on phrase/count, +6.9 of it inside
Operation-Time). r2 runs the SP binary with its stamps off beside both: sp reads 6-42 us below s (phrase/count -40.0,
phrase/search -41.5) and sp0 between them (-18.5, -11.5), while each arm's pass p50s span 30-90 us. The 35 stamps cost
about 1 us. What moved r1's sp is the run, not the stamps or the build, so S's split stands on SP. The phrase/count
engine gap is the range of the two runs at the band: S 97.5 (r2) to 109.6 (r1) against X's 62.6, 35-47 us.

XP is 16-45 us slower than plain X in r1, far more than its stamps cost; its cause is not found. XP's handoff, return
and write rows (about 59 us on and/count) are where that excess can sit, so they are upper bounds, and S's engine gap,
read against XP, is a lower bound.

## Stage split at the band, us per request (r1: sp for S, xp for X)

| stage | site (S) | floor S | floor X | and/count S | and/count X | phrase/count S | phrase/count X | and/search S | and/search X | phrase/search S | phrase/search X |
|---|---|---|---|---|---|---|---|---|---|---|---|
| wire in: client write, loopback, wake | kernel | 18.5 | 22.2 | 22.7 | 32.2 | 24.9 | 23.9 | 34.3 | 32.7 | 26.3 | 23.7 |
| parse: request line, headers, extension, Request(), watchdog | http_lib, search_views.cc:3594-3629 | 4.9 | 9.3 | 7.5 | 8.1 | 7.1 | 7.0 | 8.6 | 7.8 | 6.7 | 6.5 |
| parse: body, access log, handoff (X) | http_lib, http_log | 0.4 | 4.5 | 1.1 | 9.7 | 1.4 | 7.4 | 1.4 | 11.2 | 1.1 | 7.3 |
| parse: header replay | search_views.cc:4176-4178, 473 | 3.5 | 1.4 | 5.1 | 2.1 | 5.5 | 1.8 | 6.1 | 2.0 | 5.1 | 1.7 |
| routing: url_resolve, route table, view | search_views.cc:2867, 773 | 2.8 | 3.4 | 4.4 | 5.1 | 4.5 | 4.4 | 3.5 | 4.1 | 3.0 | 2.8 |
| shard lookup | search_views.cc:2962-3142 | 7.6 | 4.0 | 9.0 | 5.2 | 9.5 | 4.5 | 11.3 | 6.4 | 10.1 | 4.9 |
| of it, names (S) | expand_paths | 0.5 | | 0.5 | | 0.7 | | 0.8 | | 0.6 | |
| of it, gates and records (S) | pass_gates | 2.9 | | 3.6 | | 4.0 | | 4.5 | | 3.7 | |
| of it, resolve (S); names and resolve (X) | wide_search.cc:108 | 3.6 | 3.7 | 4.3 | 4.5 | 4.3 | 4.0 | 5.1 | 5.2 | 4.8 | 4.0 |
| query setup: body decode | search_views.cc:3655, 3739 | - | - | 4.3 | 4.6 | 4.0 | 3.5 | 6.7 | 5.7 | 4.8 | 3.8 |
| query setup: schema | handler.cc:374-386 | 4.0 | 3.1 | 4.3 | 3.0 | 4.4 | 2.6 | 6.4 | 6.7 | 5.9 | 6.3 |
| query setup: QueryDSL, prepare (floor: the id's term) | handler.cc:1362, 1504 | 1.7 | 1.9 | 11.5 | 12.2 | 10.6 | 9.7 | 14.2 | 13.6 | 12.2 | 10.9 |
| open or pin | handler.cc:1611-1629 | 2.4 | 6.9 | 4.4 | 7.2 | 4.8 | 6.3 | 5.0 | 6.9 | 5.0 | 6.3 |
| engine: search (floor: find_key) | handler.cc:1654 | 1.4 | 8.5 | 90.1 | 61.5 | 109.6 | 62.6 | 111.9 | 67.3 | 153.7 | 75.3 |
| results: hits read and built | search_view | 0.3 | 0.7 | 4.6 | 4.4 | 4.5 | 3.2 | 124.5 | 147.9 | 20.4 | 24.2 |
| the not-found throw and unwind | handler.cc:2054 | 37.5 | 35.0 | - | - | - | - | - | - | - | - |
| serialize (floor: error mapping, object) | search_views.cc:3554, 4232 | 16.9 | 13.8 | 1.6 | 2.4 | 2.0 | 2.0 | 22.0 | 26.4 | 2.6 | 2.7 |
| serialize: latency summary | search_views.cc:367-373 | 2.8 | 2.8 | 3.0 | 3.1 | 3.2 | 2.6 | 3.3 | 3.3 | 3.5 | 2.8 |
| serialize: headers, writer end | search_views.cc:379-417 | 1.5 | 1.5 | 1.9 | 2.0 | 2.0 | 1.7 | 2.6 | 2.8 | 2.2 | 1.8 |
| handle returns (census, access log) | search_views.cc:4131-4223 | 2.8 | 11.2 | 4.5 | 15.4 | 4.3 | 11.7 | 7.9 | 19.1 | 7.0 | 15.0 |
| write: head, send | http_lib | 9.5 | 28.9 | 10.3 | 34.2 | 11.7 | 27.8 | 15.2 | 39.2 | 13.3 | 29.0 |
| wire out: loopback, client read | kernel | 11.4 | -1.2 | 13.3 | -0.6 | 16.5 | -1.3 | 25.5 | 4.8 | 18.7 | -0.7 |
| **band wall** | | **130.0** | **157.7** | **203.4** | **211.8** | **230.5** | **181.6** | **410.3** | **407.9** | **301.6** | **224.5** |
| all-request mean wall | | 135.9 | 163.9 | 216.2 | 266.6 | 242.9 | 192.8 | 439.7 | 485.7 | 316.3 | 253.0 |
| all-request mean engine | | 1.4 | 8.7 | 102.3 | 120.9 | 120.5 | 64.5 | 126.9 | 127.0 | 128.4 | 65.7 |

The engine runs on S's reactor thread, inline (M_ENG and M_SRCH on the H_READ thread in every request); X runs its
handler on another thread than the connection's read (two threads in every request), so X pays the handoffs S does
not. X stamps the send after its write completes and its coroutine resumes, so X's wire out reads about zero and its
write row holds both. r2's sp band agrees with r1's within 1-2 us on every fixed-cost row (`r2/wiki/median.md`).

### The engine per kept query (r1, median of each query's 40 draws), S over X

| class | queries | S/X p50 [p25-p75] | S slower on | median query engine S / X (us) |
|---|---|---|---|---|
| and/count | 40 | 1.63 [0.79-2.16] | 27 | 84.8 / 62.8 |
| and/search | 40 | 1.84 [1.01-2.48] | 30 | 102.5 / 62.8 |
| phrase/count | 26 | 2.02 [1.46-2.62] | 25 | 104.2 / 61.8 |
| phrase/search | 26 | 2.08 [1.50-2.71] | 25 | 114.8 / 63.5 |

## S's per-request fixed cost at the band, us

Server fixed cost is the band wall less the wire (in, write, out), the engine, and the results with their serialization.

| class | band wall | wire | engine | results + serialize | server fixed (r1) | server fixed (r2) |
|---|---|---|---|---|---|---|
| floor | 130.0 | 39.4 | 1.4 | 54.7 (throw, error object) | 34.5 | 34.1 |
| and/count | 203.4 | 46.3 | 90.1 | 6.2 | 60.9 | 57.1 |
| phrase/count | 230.5 | 53.1 | 109.6 | 6.5 | 61.3 | 58.8 |
| and/search | 410.3 | 75.0 | 111.9 | 146.5 | 76.9 | 77.7 |
| phrase/search | 301.6 | 58.3 | 153.7 | 23.1 | 66.5 | 63.7 |
| C-logs agg_terms/search (r2) | 77,489 | 122 | 77,158 | 64 | | 146 |
| C-logs agg_stats/search (r2) | 61,949 | 116 | 61,640 | 51 | | 142 |

## The C-logs agg cells (F6)

At the band (us; sp, xp) the engine stage is 77,158 against 110,014 on agg_terms and 61,640 against 93,081 on
agg_stats: 99.5-99.6% of the wall. Per kept query S's engine is 0.70x X's on agg_terms and 0.66x on agg_stats, S
faster on all 10 of each. Every other stage sums to about 330 us in S and 343 in X. S's fixed-cost rows read about
twice their C-wiki values (shard lookup 22-24, schema 24-25, parse 15-16), and X's grow alike (lookup 10, schema 18,
parse 15): each request follows 60-80 ms of aggregation.

Client wall in these runs (ms; S's and X's arms ran in two jobs, so the ratio crosses a few minutes of host state):

| cell | s | x | s/x |
|---|---|---|---|
| agg_terms/search p50 | 75.8 [72.1-79.7] | 112.2 [102.1-113.7] | 0.675 |
| agg_terms/search p99 | 100.8 [92.6-168.0] | 167.2 [141.1-197.3] | 0.603 |
| agg_stats/search p50 | 58.6 [55.5-61.2] | 92.3 [84.4-96.4] | 0.635 |
| agg_stats/search p99 | 75.6 [65.8-112.5] | 113.1 [103.4-113.9] | 0.668 |

Both cells meet 0.8 here. query-floor-table's strict median misses them by 0.019 (agg_terms p50, 0.819 of X's time)
and 0.001 (agg_stats p99, 0.801), inside rounds of 0.71-0.83 and 0.60-1.32. A fixed-cost cut of 10-15 us is 0.02% of
these queries and cannot decide either cell. These runs are a split, not A3's table (15 draws per query, S and X
apart).

## Server CPU per request, ms (r1; process user+sys over each block / requests; median of passes)

| class | s | x |
|---|---|---|
| floor | 0.261 | 0.124 |
| and/count | 0.423 | 0.205 |
| and/search | 0.801 | 0.413 |
| phrase/count | 0.431 | 0.144 |
| phrase/search | 0.577 | 0.218 |

S burns about twice X's CPU at close to X's wall: about one more core busy while it serves. That is cost (power), not
latency. query-floor-wiki's A2 read S at 0.206 against X's 0.239 three days earlier (engine-stage-split's hunt row).

## The identity check (A2, F4)

`idcross.py` (the design's "Identity"), proved by `idproof.sh` on C-wiki: 1,945 responses per arm, 1,852 reads (the
latency plan at 3 draws, the floor, the 146 kept queries under four Accept values) and 93 in the mutation sequence over
`twitter` and `twitter/user` (204 x9, 200 x70, 404 x10, 400 x4).

- Job 261224-210820-5b1c3a (light, exit 0): S against a copy of S, 0 differ, and its self-test catches a flipped
  header byte (Content-Type `utf-8` -> `utf-9`) and a flipped body byte; S against SP (sha256 8c1af07d... against
  63dcd72d..., another build with the same responses), 0 differ; S against the one-byte mutant (`aggregations` ->
  `aggregationz`, byte 14340118), 1,042 differ (each search's body; the 20 the report lists are all at that key), exit
  1 as required.
- Job 261224-205404-11cdfa (failed, superseded): the A/A and S against SP differed on the 146 MessagePack answers only,
  by their `took` float; the mask now covers MessagePack's `took`.

## The C-wiki load state at master (r4)

Master 3f22590d2 (strata b0d2321f, merges-settle-at-stop) loads C-wiki 50k with a merge still running at the
harness's stop (SIGTERM, graceful): 12 of 12 loads, over S and SP builds, end 208.0-211.3 MB with
`wiki/strata/seg-18.sx` (25.8-29.4 MB) left and segment id 18 never committed (loadstate.sh exit 1). Jobs:
261226-002017-294cbf (1 load), 261226-070426-cd48af (5, S-3f22590d2), 261226-070428-396160 (5, SP-2070cacf8),
261226-071506-4c0893 (1). Reloading does not reach a clean load.

What a reopen does with it (probes, S-3f22590d2 on the dirty load, a graceful stop each time):

| reopen | wiki/strata after the stop | size |
|---|---|---|
| idle 15 s, then 60 s, no request (261226-071506-4c0893) | unchanged: seg-18.sx left, id 18 uncommitted (the index is never opened) | 208.6 MB |
| one missing-id GET, idle 5 s (261226-073322-dc22d8) | seg-18.sx reclaimed at the open; the merge reruns as seg-20 and the stop leaves seg-20.sx | 208.8 MB |
| one missing-id GET, idle 90 s (same job, same dir) | the merge commits: head seg-1, seg-10, seg-21, no file left; ids 18 and 20 uncommitted | 182.6 MB |

So a stop while a merge runs leaves its output file under Xapiand's shutdown, which merges-settle-at-stop's
criterion (a running merge is cancelled, its file removed) says it does not; the open's reclaim works. Every timed
arm opens its clone of a dirty load, so it reclaims the file and reruns the merge in the background during its
passes. A settled load (a read, then the merge's commit) holds no leftover file but still fails loadstate.sh on the
uncommitted ids, which its log keeps for good.

## r5: the cut and the wall on a clean load (C-wiki)

Each job built its binaries and a clean C-wiki load (loadstate.sh exit 0 at try 1, 181.8 MB, stop held 60 s) in its
light build step, then ran four passes per arm under an exclusive hold. Every arm's clone passed loadstate.sh after its
stop. The reading rule was written before any r5 number existed (quest journal history, "r5 reading rule").

- Stages, job 261226-104724-7d34a7: pb and pb2 are the probe at master (Xapiand:2070cacf8, SP sha256 e10ce8ba), and pa
  is the probe at the fixed head (Xapiand:67eb3b1a0 = a27610137's stamps over Xapiand:b28ed336e's code, SP sha256
  152591e9).
- Wall: the first job was 261226-104728-774e9a and the repeat 261226-111105-156e6f. sb and sb2 are master 3f22590d2,
  sa is the head b28ed336e. The S builds are not bit-identical across jobs, so each job's report names its own hashes:
  in the repeat, S-3f22590d2 is fa9ea93e and S-b28ed336e is ed91866c.

### Each change's stage, us per request at the band (pa - pb, the cut; pb2 - pb, the A/A)

| change, stage | floor | and/count | and/search | phrase/count | phrase/search | reading |
|---|---|---|---|---|---|---|
| 1 header replay | -0.2 / -0.2 | +0.1 / -0.2 | -1.0 / -0.2 | +0.1 / +0.3 | -0.2 / -0.3 | proved on 1 of 4 query classes: not proved, reverted |
| 1 routing (stated beside) | -0.1 / -0.0 | +0.0 / -0.1 | -0.5 / -0.4 | +0.1 / -0.1 | +0.2 / +0.1 | |
| 2 gates and records | -0.5 / -0.1 | -0.2 / +0.1 | -0.6 / -0.3 | -0.3 / -0.2 | -0.5 / +0.4 | proved, 4 of 4 |
| 3 latency summary | -2.0 / -0.1 | -2.1 / +0.1 | -2.6 / -0.2 | -2.3 / -0.1 | -2.6 / -0.4 | proved, 4 of 4 |
| 4 resolve | -1.0 / -0.1 | -0.6 / -0.1 | -1.8 / -0.5 | -0.8 / -0.4 | -0.9 / +0.3 | proved, 4 of 4 |
| 5 schema | -0.8 / -0.1 | -0.5 / -0.1 | -1.3 / -0.5 | -0.5 / -0.3 | -1.0 / -0.3 | proved on both count classes |
| 6 the not-found throw | -29.0 / -1.3 | | | | | proved on the floor; its error serialization cuts -14.8 more |

Changes 2-5 cut 3.4 us of and/count's request, 6.3 of and/search's, 3.9 of phrase/count's and 5.0 of
phrase/search's. The design predicted 10-15 us for changes 1-5, so the measured cut is a third to a half of that.
Change 1 predicted 3-4 us and cuts only on and/search (1.0 us). On the other three query classes its stage moves
less than the A/A, so by the pre-stated rule the lead reverted it (2026-12-26). r5's pa and sa arms still carry it:
the other changes' rows read their own stages and stand, while the stamped totals and the wall below include change
1's 0-1.0 us.

Stamped totals, pb then pa: the floor drops from 119.2 to 68.5 us (-50.8; A/A -5.0), mostly change 6. The query
classes move far less: and/count 130.3 to 128.3 (-2.0 of 130; A/A +0.9), phrase/count 142.5 to 132.3 (-10.2; A/A
-5.8), phrase/search 171.1 to 158.9 (-12.2; A/A +3.2), and/search 336.5 to 315.5 (-21.0; A/A -21.0, so within
noise). The C-wiki engine stage is 36.5-47.3 us in every arm, the clean-load value (engine-stage-split).

### Client wall, us (sa - sb, median over four paired passes; A/A is the largest |sb2 - sb|)

| cell | first job 774e9a | its A/A | repeat 156e6f | its A/A | reading |
|---|---|---|---|---|---|
| floor p50 | -21.0 | 3.0 | -58.0 | 29.0 | faster |
| floor p99 | -78.0 | 58.0 | -30.5 | 43.0 | faster, then no regression |
| and/count p50 | +8.0, every pass positive | 7.0 | -13.0 | 108.0 | flagged, then not in the repeat |
| and/count p99 | +39.0 | 59.0 | -8.0 | 137.0 | no regression |
| and/search p50, p99 | +47.5, +2.0 | 48.0, 151.0 | -26.5, -89.0 | 163.0, 398.0 | no regression |
| phrase/count p50, p99 | +10.0, +46.5 | 48.0, 167.0 | +1.0, -15.5 | 69.0, 143.0 | no regression |
| phrase/search p50, p99 | -26.5, +8.5 | 56.0, 274.0 | +2.0, -74.5 | 70.0, 676.0 | no regression |

The rule repeats a flagged cell once in a new job before it counts, and the repeat clears and/count p50. Its A/A is
wide, though: one pass read sb2 108 us above sb. So the repeat shows no regression larger than that pass-to-pass
spread. It does not show that the 2.0 us stamped cut of changes 1-5 (change 1 included) reaches and/count's wall. Every other query cell reads no
regression in both jobs. The floor is faster by 21-58 us at p50, depending on the job.

C-logs, stated beside (not gating). Stage 261226-113036-a95a96 reruns 261226-104733-2f28ba, which hit its
10-minute bound (exit 124). It ran at 0852760b7, changes 1-6 with change 1 still in. Totals in stamped us (pa - pb,
A/A pb2 - pb):

| class | pb | pa | pa - pb | A/A | reading |
|---|---|---|---|---|---|
| floor | 108.8 | 116.5 | +7.8 | +9.4 | no cut |
| range_time/count | 8,196.2 | 8,289.4 | +93.2 | +49.6 | no cut |
| range_time/search | 14,044.1 | 14,209.5 | +165.4 | +130.4 | no cut |
| range_size/count | 6,615.0 | 6,684.6 | +69.6 | -22.8 | no cut |
| range_size/search | 11,444.7 | 10,883.3 | -561.4 | -403.2 | cut proved |
| term_range/count | 349.2 | 313.6 | -35.6 | -15.1 | cut proved |
| term_range/search | 1,057.9 | 1,069.4 | +11.5 | -19.6 | no cut |
| sort_time/search | 48,511.0 | 47,738.4 | -772.6 | +359.7 | cut proved |
| sort_size/search | 32,300.7 | 32,038.7 | -261.9 | -600.8 | no cut |
| agg_histogram/search | 76,638.6 | 75,253.8 | -1,384.8 | -1,705.1 | no cut |
| agg_terms/search | 85,532.0 | 81,683.8 | -3,848.2 | -988.8 | cut proved |
| agg_stats/search | 66,934.4 | 65,482.9 | -1,451.4 | -1,365.2 | cut proved |

On C-logs the engine stage is milliseconds and its pass-to-pass spread is wider than the whole fixed cost, so the
totals carry no reading of the 5-60 us this quest cuts; the "cut proved" totals are engine noise past a smaller A/A.
The floor's own band was thin (63-120 requests a pass), and its +7.8 sits inside its +9.4 A/A. The per-stage rows
carry the signal: on agg_stats/search the latency summary goes 6.2 to 1.7 us (-4.5; A/A +0.7) and the schema stage
22.7 to 19.6 us (-3.1; A/A -1.8). Wall 261226-114817-f4b57f, the rerun of 261226-104737-2e21ae, compares master 3f22590d2 with the F1-fixed head
b28ed336e (change 1 still in) under the same pre-stated rule: all 24 cells (12 classes, p50 and p99) read no
regression. The floor moves +4.0 us at p50 (A/A 27.0) and +10.5 at p99 (A/A 66.0); every query class's A/A is
hundreds to thousands of us, so this row bounds regressions and shows no cut.
