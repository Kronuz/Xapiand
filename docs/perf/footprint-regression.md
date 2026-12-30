# footprint-regression: the C-wiki peak footprint between e5864abe0 and b0df74f65

> Status: CURRENT (2026-12-29). Bisect of quest `footprint-regression` (A1) on macOS. The first bad commit and one
> mechanism are measured; a second step after it is being split (jobs 261229-201616-70bc40, 261229-201619-356e20).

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
| 43078e009 | msgpack pin c3a7b36 (S1) | 139.5-152.8 (144.6) | 171.5-187.2 (182.1) | 261229-164912-065ebc |
| 2f212c92c | indexing-allocations' landing | 140.5-154.1 (145.1) | 169.3-185.0 (179.0) | 261229-163912-cfe41a |
| 1aeb91c06 | head (master b0df74f65's src) | | 170.9-188.3 (181.5) | in each job above |

**The first bad commit is Xapiand:f26cd00ee** (S3, +17 MiB, ranges disjoint). A second step of about +14 MiB lies
in 1c0fcfde9..43078e009: Xapiand:4c8410f50 (the S5 pins) does not build, so its buildable fix 661c87eb5 and S5b's
908c7f7bc are the next points (A/B 261229-201619-356e20).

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

## The rest: not yet attributed

Of S3's other change, the `Region` (64 KiB heap blocks per pending generation, freed after its writes) holds
13-26 MiB at the sampled peaks, where e586's pending documents held about 18 MiB (`intern` plus `add_posting`):
the same documents, within the probe's noise (job 261229-201622-615b97, `msl_cmp.py`). Sampled MSL peaks are too
noisy to place the remaining 20 MiB; the A/B of the second step's commits (356e20) is the next measurement.

## The trade

Head indexes faster than e586 in every A/B here (8a08af: 10,356 vs 9,527 docs/s, 8.7%; 090293: 6,247 vs 5,240).
The Builder's share of the footprint buys none of it: the heap arm keeps head's speed (6,231 docs/s) without the
pool.

## Proposed fix (Mechanism 1)

The Builder's document on the default resource, the pool deleted (`src/database/schema/index.cc`: `Builder`,
`BuilderLease`; the comment's claim that a document allocates nothing once the pool holds its shape becomes "once
the document's vectors hold its shape", which `clear()` keeps). `held_bytes()` then counts what the thread holds,
so `BUILDER_KEPT` bounds it. Expected: about -10 MiB (181.5 to 171.2 MiB in 090293), no speed cost. It does not
reach e586's range alone; the second step's mechanism is the other part.
