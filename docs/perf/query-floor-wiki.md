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

## A2: where a sub-millisecond request spends its time

Probe t1 (job 261221-131325-da7c4a, strict; `reqtime.py`): each arm loads C-wiki 50k, then runs the kept set's 146
queries as search and count, 20 times each at concurrency 1 over the harness's own requests and keep-alive client,
and records beside the client's time the server's `Response-Time` (from the `Request`'s construction, after the
headers are parsed, to the response's status line) and `Operation-Time` (the search itself). p50, ms:

| Class | fix 2: client / server / search | bump (= master): client / server / search | X: client / server / search |
|---|---|---|---|
| floor (GET of a missing id) | 0.247 / 0.082 / - | 0.232 / 0.078 / - | 0.298 / 0.098 / - |
| term/count | 0.299 / 0.073 / 0.050 | 0.328 / 0.083 / 0.058 | 0.663 / 0.382 / 0.348 |
| term/search | 0.618 / 0.379 / 0.311 | 0.694 / 0.408 / 0.344 | 1.156 / 0.844 / 0.772 |
| and/count | 0.398 / 0.139 / 0.111 | 0.372 / 0.121 / 0.095 | 0.420 / 0.152 / 0.111 |
| and/search | 0.619 / 0.352 / 0.281 | 0.575 / 0.318 / 0.243 | 0.666 / 0.371 / 0.298 |
| phrase/count | 0.378 / 0.132 / 0.108 | 0.353 / 0.122 / 0.095 | 0.397 / 0.153 / 0.116 |
| phrase/search | 0.432 / 0.181 / 0.155 | 0.423 / 0.167 / 0.132 | 0.440 / 0.196 / 0.150 |
| or/count | 0.403 / 0.150 / 0.124 | 0.411 / 0.153 / 0.127 | 0.859 / 0.571 / 0.538 |
| or/search | 0.852 / 0.575 / 0.515 | 0.847 / 0.561 / 0.497 | 1.677 / 1.358 / 1.295 |

p99, client / server:

| Class | fix 2 | bump (= master) | X |
|---|---|---|---|
| term/count | 0.485 / 0.150 | 1.076 / 0.151 | 1.209 / 0.864 |
| term/search | 1.182 / 0.886 | 2.234 / 1.857 | 3.390 / 2.902 |
| and/count | 0.666 / 0.341 | 1.005 / 0.315 | 1.704 / 1.399 |
| and/search | 1.594 / 1.292 | 2.321 / 1.678 | 2.499 / 2.127 |
| phrase/count | 0.659 / 0.245 | 1.156 / 0.268 | 0.582 / 0.245 |
| phrase/search | 0.936 / 0.603 | 1.891 / 1.344 | 1.111 / 0.695 |

- What S does inside the request already costs less than X's in every class: server time 0.80x X on `and`/count,
  0.86x on `and`/search, 0.80x on phrase/count, 0.85x on phrase/search, 0.22x on term/count (bump arm). The search
  itself (parse, plan, open, postings, collect) is 0.86x X on `and`/count and 0.82-0.88x on phrase.
- Everything outside the server's window, the same on both: client minus server is 0.23-0.27 ms on every class and
  arm (the Python client, loopback, the server's header parse before the `Request` exists, the response's write and
  the `Request`'s teardown). Against X's `and`/count of 0.420 ms, 0.8x is 0.336 ms: with 0.25 ms outside, S's server
  time would have to be 0.085 ms, 0.56x X's 0.152 ms, for the class to meet at the client. That share is what
  every sub-millisecond class of the harness measures.
- The bump's p99 tail is outside the server's window: term/count's client p99 went 0.485 -> 1.076 ms while its server
  p99 stayed 0.150 -> 0.151. The teardown runs after the response is written and before the connection reads the
  next request, so a `madvise` in `~Request` (A1) delays the next request at the client and never shows in its
  `Response-Time`. Change 1 targets exactly that.

## Change 1: the request's unpacker made at its first use (Xapiand:4daea9e84)

`Request` now holds `std::optional<msgpack::unpacker>`, made by `body_unpacker()` where a streamed MessagePack body
first needs it; no other request allocates the 64 KiB buffer.

- Profile p3 (job 261221-131324-05532a): master rebuilt (Xapiand:f1fcdfa2a, the bump's source) against change 1
  (Xapiand:6372bdf99), term and `and` as in p1. `madvise` under `~unpacker` 685 -> 0 samples, `madvise` in all 1,960
  -> 787 (the rest under `Shard::get`'s frame decode, 943 -> 541), busy samples 8,835 -> 8,035 (-9%), latency pass
  25.1 -> 23.8 s; in that run the p99 of and/count 1.66 -> 0.71 ms, and/search 2.70 -> 1.63, term/count 1.50 -> 0.92.
- A/B e1, five strict rounds of the C-wiki kept set (jobs 261221-131318-00dcb9, -131319-9b375e, -131320-4f1b07,
  -131321-21ff16, -131323-cc2e9e; builds 261221-131019-28d2e0, -131317-b7a3cb): change 1 over master, per class
  medians 0.97-1.18 at p50 inside X's own A/A of 0.90-1.12, the rounds swinging S's and/count p50 from 0.308 to
  0.408 ms. Per query (each query's median over rounds of new minus base) change 1 reads 0.01-0.11 ms slower on 20-38
  of 40, which no removed allocation explains; rounds 1-3 carry it, round 4 has it the other way.
- The master rebuild itself, the bump's exact source, ran C-wiki at S/X 0.94 on and/count p50 where the bump's own
  binary ran 1.13 in e6: same code, another build, 17% apart. e2 puts both builds, fix 2, change 1 and change 2 in
  the same rounds to measure that build-to-build spread before any of these differences is read as code.
