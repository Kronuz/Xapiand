# footprint-regression: the C-wiki peak footprint between e5864abe0 and b0df74f65

> Status: CURRENT (2026-12-30). Quest `footprint-regression` on macOS: the bisect (A1), two steps and their
> mechanisms, and the fix of the first (Xapiand:2e8125e90), which takes 11 MiB of the 30 back. Quest
> `footprint-residue` pins msgpack 6893226 (the second step's fix) and places the rest of the gap (PLAN D246).

## What ran

- **Metric**: D243's peak physical footprint (the kernel's lifetime `phys_footprint` maximum) of Xapiand on strata
  while it indexes C-wiki's first 50,000 articles: speed-floor's `harness/bench/footprint_ab.sh` at Xapiand:44243826
  over the closing harness at Xapiand:ec4e6d93, arms rotated per round, 5 rounds, at `light` (memory, not time).
- **Binaries**: Release, AppleClang, x86_64, `-G Ninja`, one per commit (`build.sh` in the home's
  `~/.scratch/xapiand/footprint-regression/`, with its probes, patches and parsers: `probe_msl.sh`, `probe_vm.sh`,
  `msl_top.py`, `msl_cmp.py`, `vm_peak.py`, `exp/`).
- **Attribution**: `malloc_history -allBySize` under `MallocStackLogging=lite` every 1 s (live bytes by stack), and
  `vmmap -summary` every 2 s (dirty bytes per malloc region). Both probes slow the server; they name sites, the
  A/Bs give the footprint.
- Two load jobs must never run at once: the harness's server takes port 18990, and a second one talks to the first
  (jobs 261229-190136-e5db52 and 261229-190138-c13743 did, and are invalid). Load jobs share the slot
  `footprint-ab-light`, which runs them one after another.

## The bisect

Medians in MiB, each row with e5864abe0 (e586) in the same job; ranges are the five rounds.

| Commit | What | e586 | Point | Job |
|---|---|---|---|---|
| 924d44475 | before log-full-turn | 131.0-148.8 (139.9) | 125.7-146.1 (135.7) | 261229-161828-2d632a (strict) |
| 072dd4b2d | log-full-turn | 140.6-147.4 | 142.3-151.3 | 261229-163908-48c2b1 |
| 862551892 | before indexing-allocations | 143.2-149.7 (146.7) | 136.8-149.8 (140.6) | 261229-163910-99efa0 |
| fad1a76b1 | indexing-allocations S2, end | 139.4-151.6 (141.2) | 141.4-154.5 (148.4) | 261229-173242-0cf6bb |
| **f26cd00ee** | **S3: the prepared document in its generation's region** | 140.5-150.7 (143.5) | **160.0-166.0 (160.8)** | 261229-173247-828c28 |
| 1c0fcfde9 | S5a | 142.5-156.4 (146.1) | 160.1-171.9 (167.7) | 261229-164908-a6006c |
| 661c87eb5 | S5 pins (strata b0d2321f, prospect 0113374), buildable | 140.2-146.8 (143.0) | 162.2-176.6 (163.5) | 261229-212325-174a7e |
| 908c7f7bc | S5b: no pended document written in the apply | same job | 156.1-171.6 (162.2) | 261229-212325-174a7e |
| **43078e009** | **msgpack pin c3a7b36 (S1)** | same job | **165.5-184.1 (181.2)** | 261229-212325-174a7e |
| 43078e009 | msgpack pin c3a7b36 (S1) | 139.5-152.8 (144.6) | 171.5-187.2 (182.1) | 261229-164912-065ebc |
| 2f212c92c | indexing-allocations' landing | 140.5-154.1 (145.1) | 169.3-185.0 (179.0) | 261229-163912-cfe41a |
| 1aeb91c06 | head (master b0df74f65's src) | | 170.9-188.3 (181.5) | in each job above |

**The first bad commit is Xapiand:f26cd00ee** (S3, +17 MiB, ranges disjoint). **The second step is
Xapiand:43078e009** (+19 MiB over 908c7f7bc in one job, 174a7e; in the first job's rounds s5 and mp overlap only at
s5's top). 1c0fcfde9, 661c87eb5 and 908c7f7bc read the same (161.2, 163.5, 162.2). Between 908c7f7bc and 43078e009
lie two test commits and a merge of master (Xapiand:9c4c95b2b), whose `src/` changes are cluster admission and a
relayed-write refusal, off the single-node load; the merge was not built alone. 4c8410f50 does not build (its
consensus pin), so 661c87eb5 stands for it.

## Mechanism 1: the thread Builder's pool holds 16 blocks per size it ever used

S3 builds each document in a `thread_local` Builder whose storage is a `std::pmr::unsynchronized_pool_resource`
(`src/database/schema/index.cc`, `Builder`), then copies it exactly into the pending generation's `Region`. A lease
keeps the pool unless the document's `held_bytes()` passes `BUILDER_KEPT` (1 MiB).

libc++'s pool carves each new chunk into at least 16 blocks of the pool's size, and keeps every chunk until
`release()`. Measured (`exp/pool/pool.cc`, this host's `/usr/lib/libc++.1.dylib`):

| Allocation | Upstream held |
|---|---|
| one 64 KiB block | 1.0 MiB |
| one 256 KiB block | 4.0 MiB |
| a vector grown to 256 KiB, then freed | 8.0 MiB (32x its capacity) |
| the same, `largest_required_pool_block` 4 KiB | 2.0 MiB while alive, 33 KiB after |

`held_bytes()` counts the document's capacities, so `BUILDER_KEPT` never sees the pool's chunks. At head's sampled
peak `StrataDocument::intern` holds 24.1-25.6 MiB of live chunks in about 150 allocations through
`__fixed_pool::__allocate_in_new_chunk` (e586: 12.3-13.4 MiB in about 5,800); the chunks grow over a run
(27.9 MiB at 3.6 s to 42.8 MiB at 21 s, job 261229-172431-4774cb). Only one header per block is written, so the
chunks' dirty pages are fewer than their live bytes.

### Why the arena experiment did not help

`exp/builder-arena.patch` put the Builder on a `monotonic_buffer_resource` over a 256 KiB thread buffer, released per
document (A/B 261229-175450-8a08af: e586 146.8, head 175.1, arena 177.5). It did reach the retaining pool: in MSL
job 261229-190533-dcde51 the arena's `intern` chunks are gone, and the threads' TLS buffers appear instead
(9.2-9.6 MiB). Its per-document upstream chunks go back to malloc, whose medium magazine keeps them dirty: the
arena's live bytes are 171.3 MiB at a 186.7 MiB footprint, where head's are 201.6-210.6 at 191.1-195.8. In
`vmmap` (job 261229-190532-f1341a, 46 threads in every arm) MALLOC_MEDIUM's dirty bytes at the sampled maximum are
20.5-24.6 MiB at e586, 49.3-70.7 at head, 53.0-66.9 with the arena. Freeing per document trades pool chunks for
freed-but-dirty medium blocks, about the same pages.

### Its share, measured

A/B 261229-190559-090293, 5 rounds:

| Arm | Peak MiB | Median | docs/s median |
|---|---|---|---|
| e586 | 137.9-155.3 | 147.1 | 5,240 |
| head | 177.3-188.5 | 181.5 | 6,247 |
| cap: `exp/builder-pool-cap.patch`, pool blocks past 4 KiB to the heap | 168.4-177.6 | 169.5 | 6,113 |
| heap: `exp/builder-heap.patch`, the Builder's document on `new_delete_resource` | 156.7-177.3 | 171.2 | 6,231 |

The Builder's pool is 10-12 MiB of the 34 MiB regression; with either change the peak is still above e586's range.
Neither costs measurable indexing speed in this run (head 6,247, cap 6,113 and heap 6,231 docs/s; one light run on a
loaded host, so differences under about 5% are noise).

## Mechanism 2: the msgpack pin, more medium-zone pages

Xapiand:43078e009 moves msgpack from 1e9aaaf to c3a7b36: values decoded into a caller's zone, views that copy on
their first write and keep the shared zone, and a map's index (control blocks, hash nodes, buckets) in one pool per
map whose chunks double (msgpack `docs/mechanisms/map-pool.md`, `docs/mechanisms/zone-decode.md`). In `vmmap`
(job 261229-224448-ae65aa, 3 rounds) the lifetime peak is 154.7-167.4 MiB at 908c7f7bc and 175.2-184.7 at
43078e009; at the sampled maximum MALLOC_MEDIUM's dirty bytes are 33.9-58.9 against 55.9-85.7 MiB, SMALL is level
(64.8-91.0 against 66.0-80.9) and TINY falls 1-3 MiB. In MSL (job 261229-224449-abafa4) the one site that grows is
`MsgPack::_init_map`, the per-map pools: 5.9 to 11.7 MiB live. The request body's zone is level (19.7 MiB as
`shared_ptr<msgpack::zone>`, 19.8 as `MsgPack::Body::zone`). The snapshots do not place the rest of the medium
growth by site. Its fix lies in msgpack (`msgpack_class.h` `Pool`, `msgpack_init.h` `_init_map`), outside this
quest's files. Speed in the same job: 9,160 against 9,467 docs/s (1.03x, one light run, within its noise), so no
trade is measured for it.

## What the fix leaves: medium-zone pages, by step

Probes at the fix (vmmap 261229-212436-b25b1a, MSL 261229-212437-113ed4, 2 rounds each), against e5864abe0:

| | e5864abe0 | fix 2e8125e90 |
|---|---|---|
| Lifetime peak, these rounds (MiB) | 141.9-145.7 | 173.2-175.6 |
| MALLOC_MEDIUM dirty at the sampled maximum | 23.9-33.6 | 46.7-57.1 |
| MALLOC_SMALL dirty | 75.4-89.5 | 80.5-81.0 |
| MALLOC_TINY + NANO dirty | 11.4-14.1 | 6.1-6.4 |
| The Builder (`StrataDocument::intern`) live | 11.3 (pending documents) | 1.4 |
| `Region::block` live (pending documents, 64 KiB blocks) | 0 | 13.1-18.8 |

The residue is all medium-zone pages. Two pieces make it:

1. **The msgpack pin, about 19 MiB** (Mechanism 2).
2. **S3's Region, about 6 MiB** (S3's +17 MiB less the Builder's 11). The pending documents are the same bytes
   (e5864abe0 kept them in small allocations: `intern` 11.3, `add_posting` 3.8, `append_write` 1.6 MiB); the
   Region keeps them in 64 KiB medium blocks, freed after their generation's writes, which the medium magazine
   keeps dirty, as the arena experiment showed for per-document chunks. Its files are `src/database/handler.{h,cc}`
   (`Region`), outside this quest's.

Neither piece buys measured speed: f26cd00ee indexes at 5,253 against e5864abe0's 5,316 docs/s (828c28), and the
pin's step is within noise. Head's 1.10x over e5864abe0 (A/B 261229-212155-bcd25d) comes from elsewhere in the
range, and the fix keeps it.

Another site of Mechanism 1's class (a `thread_local` `unsynchronized_pool_resource`) is `ShardGroup`'s
`written_pool` (`src/database/shard_group.cc`): one map of a command's written keys per thread, small nodes and one
bucket array, so its chunks are bounded near its largest command's map; not measured here.

## The fix (Mechanism 1), measured

Xapiand:2e8125e90: the Builder's document on the heap, its pool deleted (`src/database/schema/index.cc`). `clear()`
keeps the vectors' capacities, so a document still allocates nothing once they hold its shape, and `held_bytes()`
now counts what the thread holds, so `BUILDER_KEPT` (1 MiB) bounds it. Strict A/B 261229-212155-bcd25d, C-wiki
50,000, 7 rounds rotated, speed-floor's driver with its latency pass (3 runs per query, 146 queries):

| Arm | Peak footprint MiB | docs/s | Query mix p50 ms | Query mix p99 ms |
|---|---|---|---|---|
| e5864abe0 | 133.1-143.1 (median 141.0) | 10,341-11,203 (11,059) | 0.452-0.532 (0.483) | 0.796-0.981 (0.837) |
| head 1aeb91c06 | 162.4-183.7 (171.0) | 11,894-12,206 (12,068) | 0.408-0.491 (0.420) | 0.744-0.872 (0.798) |
| fix 2e8125e90 | 154.8-167.0 (159.9) | 10,544-12,270 (12,060) | 0.397-0.493 (0.415) | 0.729-0.877 (0.807) |

Fix against head, paired by round: docs/s 0.874-1.030 (median 1.008), the mix's p50 0.891-1.018 (0.985), p99
0.938-1.089 (1.006): no loss beyond noise (A3). The fix takes 11.1 MiB off the median, and its range stays above
e5864abe0's (154.8 against 143.1): **A2 is not met by this fix alone**. What remains is Mechanism 2 and the Region,
above, both outside this quest's files. The unit suite passes at the fix (job 261229-212157-fe0030).

## The Region (quest footprint-residue)

S3's `Region` (`src/database/handler.{h,cc}`) takes 64 KiB blocks from the heap for a pending generation and frees
them all once its writes are applied, in a flush chore on another thread than the prepares that took them. On this
host malloc's small zone ends at 32 KiB, so the blocks are medium-zone ones, whose freed pages the magazine keeps
dirty; the next generation's blocks need not land on them.

Sizing the blocks for the small zone is worse, not better. A probe (`fp2.c` in the home's
`~/.scratch/xapiand/footprint-residue/`: 8 MiB generations by 4 threads, each freed by a fifth thread one
generation later, so two are live, beside mixed 1-96 KiB churn) peaks at 26.6 MiB with 64 KiB blocks and at
63.3-74.4 MiB with 8, 16, 31 and 32 KiB ones.

A fix was tried, measured and reverted (Xapiand:fdbf7ee12): it moves the peak within noise, and the gap is bytes in
use, not freed blocks (below). It reused the blocks (Xapiand:7311eadd5): a released region's 64 KiB blocks became spares, process-wide, which
the next region of any indexer took before the heap, at most the live regions' bytes after every release. Its test
(`tests/test_handler_region.cc`, failed by the mutant Xapiand:300186cab) went with the revert, and its spares lock
failed CI's `async_check --strict`.

Measured, C-wiki 50,000, 7 rounds rotated, speed-floor's driver with its latency pass:

| Arm | Peak footprint MiB | docs/s | Query mix p50 ms | Query mix p99 ms | Job |
|---|---|---|---|---|---|
| master 18e1e8e48 | 151.5-166.8 (163.5) | 11,220-12,735 (12,371) | 0.388-0.469 (0.430) | 0.675-0.846 (0.745) | 261230-021457-acae2f (strict) |
| the Region fix 7311eadd5 | 153.8-166.2 (160.9) | 11,781-12,546 (12,353) | 0.402-0.476 (0.462) | 0.685-0.777 (0.742) | same job |
| e5864abe0 | 136.9-151.8 (141.2) | 10,385-11,458 (11,230) | 0.428-0.524 (0.468) | 0.758-1.257 (0.813) | 261230-042856-b84da6 (exclusive) |
| master 18e1e8e48 | 157.6-173.1 (163.6) | 11,781-12,502 (12,222) | 0.412-0.482 (0.444) | 0.707-0.852 (0.768) | same job |
| 5565920c8 (the Region fix, msgpack 6893226) | 151.6-171.9 (157.5) | 11,700-12,555 (12,264) | 0.409-0.506 (0.447) | 0.715-0.890 (0.768) | same job |

Paired by round: the Region fix against master, footprint 0.922-1.063 (median 1.012), docs/s 1.009; 5565920c8 against
master, footprint 0.947-1.022 (0.960), docs/s 0.981-1.066 (0.992), p50 1.031, p99 0.995; e5864abe0 against master,
footprint 0.865, docs/s 0.872-0.973 (0.917). The Region fix alone moves the peak within noise, the pin about 4%:
5565920c8's median is 16.3 MiB above e5864abe0's and its range lies above e5864abe0's median: the pin brings the peak below master's, not into e5864abe0's range, and
e5864abe0 indexes 8% slower than master. Peak RSS is level in every arm (medians 402.5-409.4 MiB).

### What the remaining gap is

Probes at head (5565920c8), against master and e5864abe0:

- **vmmap** (job 261230-071345-5b952e, 3 rounds, every 2 s): the peak comes during the load. At the sampled maxima
  MALLOC_MEDIUM's dirty bytes are 14.9-50.0 MiB at e5864abe0 and 34.8-76.2 at head (master 43.0-73.8), SMALL
  61.9-84.6 against 63.8-74.8, TINY and NANO 11.7-12.7 against 5.2-7.0. The gap is medium-zone pages, and the
  medium zone's dirty bytes swing about 40 MiB within one run, so 2 s samples bracket the peak loosely.
- **Freed or in use** (job 261230-072445-ec1810, loads only, 5 rounds, light): the same binaries under libmalloc's
  `MallocAggressiveMadvise=1`, which gives freed pages back as they are freed, and `MallocMediumZone=0`:

| Arm | Plain | MallocAggressiveMadvise=1 | MallocMediumZone=0 |
|---|---|---|---|
| e5864abe0 | 134.0-144.8 (139.0) | 53.7-63.5 (59.8) | 166.7-185.1 (173.5) |
| head | 154.8-174.1 (157.4) | 73.7-79.0 (75.3) | 180.9-191.9 (184.5) |

About 80 MiB of either peak is freed pages malloc keeps dirty. The gap stays (15.5 MiB under madvise, 18.4 plain), so
it is bytes in use at the peak, not the allocator's retention: no reuse or trim of the Region's freed blocks can close
it, which matches the Region fix's 1.012 above. docs/s in this light run is too noisy to price the madvise (head
paired 0.950, 0.638-1.206).

### Giving freed pages back, priced

An experiment (Xapiand:41685a85c, ref `refs/exp/footprint-residue/relief`, not for landing) calls
`malloc_zone_pressure_relief` after a Region's release, at most once per `XAPIAND_EXP_RELIEF_MS` (0, 250, 1000).
It gives back every zone's freed pages, not only the Region's. Exclusive job 261230-080259-89ce91, 5 rounds, loads
only, medians:

| Arm | Peak footprint MiB | docs/s | Paired vs head: footprint | docs/s |
|---|---|---|---|---|
| head 5565920c8 | 148.7-177.8 (163.4) | 11,361-12,264 (11,592) | | |
| e5864abe0 | 136.9-147.4 (142.2) | 10,195-11,295 (10,935) | 0.871 | 0.930 |
| relief, every release (0 ms) | 83.6-98.1 (86.8) | 8,462-10,570 (10,416) | 0.550 | 0.852 |
| relief, at most every 250 ms | 140.4-153.1 (151.3) | 10,071-11,429 (11,012) | 0.913 | 0.951 |
| relief, at most every 1,000 ms | 147.5-164.7 (154.1) | 9,789-11,927 (11,158) | 0.975 | 0.963 |

Relief at every release halves the peak, well below e5864abe0's, for 15% of docs/s; spaced to 250 ms it keeps about
a third of that saving for 5%. Peak RSS rises with relief (medians 515.6-523.5 MiB against 411.0). It is a
speed-for-memory policy over all of malloc, not a fix of the gap, which is bytes in use.

### Where the gap's bytes are

MSL probe 261230-071348-e665f7 (`MallocStackLogging=lite`, e5864abe0, master and 5565920c8, 2 rounds, snapshots
every 2-3 s): live MiB by the innermost Xapiand frame, the mean of the rounds, at each arm's peak-footprint snapshot
and the maximum over the run. The probe slows the server and samples the peak at different load phases, so a row is
good to about 2 MiB. Total live at the peak snapshot is 140.0 MiB at e5864abe0 and 156.8 at head, 5565920c8 (+16.8), against
the 15.5-18.4 MiB gap measured without the probe.

| Site | Zone | e5864abe0 peak | head peak | +/- | e5864abe0 max | head max | +/- | Introduced |
|---|---|---|---|---|---|---|---|---|
| Pending documents: e5864abe0's `StrataDocument::intern`, `add_posting`, `append_write`; head's `Region::block` (with 3.1 of `intern` and `add_posting`) | small, tiny -> medium | 15.3 | 24.8 | +9.5 | 21.6 | 31.0 | +9.4 | S3, Xapiand:f26cd00ee..a9e1c7603 (f26cd00ee, de12a2285, 908c7f7bc, a9e1c7603; `src/database/handler.{h,cc}`) |
| A map's index pool, `MsgPack::_init_map` | tiny -> small | 4.1 | 7.5 | +3.4 | 5.7 | 9.5 | +3.8 | msgpack pin c3a7b36 (Xapiand:43078e009; msgpack:6f010cc, one pool per map); the 6893226 pin leaves it (master 7.4) |
| The request body's zone: `shared_ptr<msgpack::zone>`, then `MsgPack::Body::zone` | small | 14.0 | 15.7 | +1.7 | 18.6 | 19.9 | +1.3 | the same pin (msgpack:be670d6, decode into a caller's zone); level in job 261229-224449-abafa4 |
| One turn's record buffer, `TurnLog::stage` (a doubled vector) | medium | 1.2 | 2.2 | +1.0 | 1.2 | 2.2 | +1.0 | the journal pin is the same (9e507b4); head's turns carry more bytes |
| `MsgPack::MsgPack`, asio's `do_run_one`, `BlockingScheduler::drive`, `ShardApplication::transaction` | medium, small | 1.5 | 4.4 | +2.9 | | | | spread over the range |
| The index builders: strata's `basic_index`, prospect's `chunked` | medium, small | 29.3 | 38.9 | +9.6 | 40.5 | 38.9 | -1.6 | phase, not size: the run's maxima match |
| Journal file maps, `PosixFile::map` | file-backed, outside the footprint | 16.1 | 7.0 | -9.2 | 54.0 | 35.6 | | |

The pending documents carry most of the gap. e5864abe0 held 15.3 MiB of them in small and tiny allocations, freed
document by document; S3's Region holds 21.7 MiB of 64 KiB medium blocks for the same pending bound
(`PENDING_BYTES`, 8 MiB per shard, both commits). Its bump allocation frees nothing until the generation is applied,
so a document's dropped buffers and each lease's tail likely stay in its blocks where e5864abe0 gave them back (not
counted separately). The map pools are the second site, the rest under 2 MiB each.

### Pending documents on the heap: tried, measured, not taken

An experiment (Xapiand:04c5ff6bd, ref `refs/exp/footprint-residue/heapdocs`, not for landing) copies each prepared
document onto the default resource, so the Region stays empty and the pending documents live in small and tiny
allocations, as at e5864abe0. Exclusive job 261230-123659-3ff74c (`fp_ab.sh`, C-wiki 50,000, loads only, 7 rounds
rotated; head fdbf7ee12 is master's source with the msgpack 6893226 pin):

| Arm | Peak footprint MiB | docs/s | Paired vs head: footprint | docs/s |
|---|---|---|---|---|
| head fdbf7ee12 | 152.2-169.1 (162.1) | 10,303-11,937 (11,684) | | |
| e5864abe0 | 137.6-151.8 (145.9) | 10,824-11,142 (10,918) | 0.854-0.997 (0.879) | 0.920-1.056 (0.937) |
| heapdocs 04c5ff6bd | 154.6-166.0 (159.7) | 9,632-11,825 (11,577) | 0.943-1.090 (0.984) | 0.875-1.008 (0.983) |

Peak RSS is level (medians 399.3, 406.5 and 400.1 MiB). The heap saves 1.6% of the peak for 1.7% of docs/s, both
inside the rounds' spread. Moving the pending documents off the Region does not bring the peak to e5864abe0's:
heapdocs' whole range lies above e5864abe0's maximum. Not taken (PLAN D246): the Region keeps its blocks, and the
rest of the gap to e5864abe0 (12% smaller, 6.3% slower) is memory that buys speed.

### The pin against master (A2, A3)

Master 70b46bc1c against the head 4555da3f5 (master with the msgpack 6893226 pin), C-wiki 50,000, 7 paired rounds,
each ratio head/master in the same round:

| Host | Peak | Anonymous / RSS | docs/s | Mix p50 |
|---|---|---|---|---|
| macOS, phys_footprint (261230-231711-fbd148, exclusive) | 0.888-1.006 (0.960) | RSS 0.981-1.083 (1.017) | 0.978-1.085 (1.001) | 0.901-1.208 (1.063) |
| Linux VM, cgroup memory.peak (261231-022318-263fa2, 261231-022319-cbada4) | 0.949-1.039 (1.001) | anon 0.894-1.029 (0.972) | 0.927-1.021 (0.999) | |

On macOS the pin's peak footprint is 4% below master's. On Linux the cgroup peak is level (its range straddles 1)
and the anonymous maximum is 2.8% lower: the medium-zone pages the pin saves are a macOS allocator effect
(Mechanism 2), and glibc's arenas do not show them in the peak. Throughput is level on both; the mix p50's range
straddles 1 on macOS.

