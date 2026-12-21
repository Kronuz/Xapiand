> Status: WORKING (2026-12-21) quest `query-floor-wiki`: A1 located (madvise on medium frees); change 1 measuring.

# query-floor-wiki: C-wiki's sub-millisecond queries and the prospect bump's fixed cost

D198 asks every query class of speed-floor's harness to run at most 0.8x the time of X (v1.0.0-alpha.11) at p50 and
p99. query-floor's final round (docs/perf/query-floor.md, "A4") left C-wiki `and` and phrase at 1.06-1.15x X, and its
e6 A/B put the prospect 4e676ab bump (Xapiand:b8ba49455) at +0.04-0.08 ms per term, `and` and phrase query against
fix 2 (Xapiand:444ba0a3d).

## Method

- Arms: S at fix 2 (Xapiand:444ba0a3d), S at the bump (Xapiand:b8ba49455, whose `src/`, `CMakeLists.txt` and `cmake/`
  equal master's at Xapiand:54f19f90e: master differs in tests only), X (speed-floor's build at cfc2a5b80, sha256
  dc1447f7...). Release, AppleClang, x86_64.
- Profiles: speed-floor's driver (Xapiand:37f4fec42 over the closing harness Xapiand:ec4e6d937) loads C-wiki's first
  50,000 documents, then runs the 40 term and 40 `and` queries of the kept set, each as a top-10 search and as a
  count, 250 times at concurrency 1, while macOS `sample` takes the server for 25 s at 1 ms. Busy samples are every
  sample whose leaf is not a wait (`kevent`, `__ulock_wait`, `__psynch_cvwait` and the like). Scripts in the quest's
  scratch: `profwiki.sh`, `profpair.sh`, `sdiff.py` (inclusive and self samples per function, compared across arms).
- Host: Intel Core i9-9980HK (8 cores, 16 threads), 32 GiB, macOS 15.8.1, APFS.

## A1: where the bump's fixed cost is

Profile p1 (job 261221-130004-163c61, strict): 40,000 requests per arm.

| | fix 2 | bump (= master) | X |
|---|---|---|---|
| busy samples | 7,239 | 9,821 | 12,093 |
| `madvise` (self) | 401 | 2,217 | 12 (logger only) |
| ... under `free_medium` | 393 | 2,204 | 0 |
| ... under `Request::~Request` (msgpack unpacker) | 177 | 1,177 | - |
| ... under `Shard::get` (stored frame decode) | 142 | 735 | - |
| `Shard::get` inclusive | 609 | 1,294 | - |
| latency pass, wall | 22.5 s | 25.3 s | 34.1 s |

The bump added 2,582 busy samples, 0.065 ms per request, the +0.04-0.08 ms e6 measured. `madvise` from libmalloc's
medium allocator (`free_medium` -> `mvm_madvise_free`) is 1,816 of them (70%); most of the rest is the same mechanism
seen from the other side: pages handed back by `madvise` fault in again at the next medium allocation's first touch,
which lands in `std::string::append` under `strata::stored_plugin::reader::decode_stored_frame` (364 -> 995 samples).

Two per-request medium buffers are freed this way, both on every request of these classes:

1. Xapiand's `Request` (src/server/search_views.h) builds a `msgpack::unpacker` for every request; its constructor
   allocates `MSGPACK_UNPACKER_INIT_BUFFER_SIZE`, 64 KiB, a medium block, which only a RESTORE streaming a
   MessagePack body reads. `~Request` frees it: 1,177 `madvise` samples at the bump.
2. A search's hits: `Shard::get` -> `OwnedDocView` -> `SegmentDocView::data()` (src/engine/strata/doc_view.cc) calls
   strata's `stored_plugin::reader::stored(ordinal)`, which decodes the hit's whole stored frame into a fresh
   `stored_frame` (a string resized to the frame's size, then grown again for its offset table), and frees it: two
   medium allocations, a zero fill and a decompression of the frame per hit.

Both were there before the bump; what changed is how often a medium free hands its pages back: `madvise` time per
request went from 0.010 ms at fix 2 to 0.055 ms at the bump (samples x 1 ms / 40,000 requests). libmalloc decides
that from its medium magazine's free state, which is process-wide, so the bump could move it without adding code to
these paths. Prospect's own work grew far less: `prospect::search_task` inclusive 577 -> 725 samples (+148, 6% of the
increase, 0.004 ms per request), with no prospect, termdict or automata function above +13 self samples. The cause is
the per-request medium allocations, in Xapiand (the unpacker, the uncached frame decode) and in strata
(`stored(ordinal)` allocates a frame per call); X frees no medium block per request (12 `madvise` samples, all in its
logger).
