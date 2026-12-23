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

## e2: the build A/A, fix 2, the bump, changes 1 and 2 in the same rounds

Five strict rounds of the C-wiki kept set (speed-floor's driver, 3 runs per arm per round, the arms rotating so each
leads in turn). Each round is two jobs: `a` runs fix 2, the bump's shipped binary and master rebuilt from the bump's
source (Xapiand:f1fcdfa2a); `b` runs change 1 (Xapiand:6372bdf99) and change 2 (Xapiand:83c4af6df). Jobs: round 1
261221-152053-c7d818 (all five arms), 2a/2b 261221-160233-e8ae70, -160248-d154cb, 3a/3b -160250-0c4a4e, -160252-510a9d,
4a/4b -160254-b013c9, -160256-33466c, 5a/5b 261221-164519-b9bffb, -164520-e2b299 (5a's first try -160259-368561 ended
at the CPU speed limit, exit 124). S/X per round, median (min-max) over the five rounds:

| Class | fix 2 | bump | master rebuild | change 1 | change 2 |
|---|---|---|---|---|---|
| p50 term/count | 0.521 (0.486-0.552) | 0.560 (0.459-0.591) | 0.501 (0.407-0.552) | 0.440 (0.368-0.752) | 0.459 (0.358-0.639) |
| p50 term/search | 0.663 (0.623-0.722) | 0.698 (0.594-0.789) | 0.636 (0.550-0.722) | 0.576 (0.448-0.909) | 0.567 (0.431-0.742) |
| p50 and/count | 1.016 (0.974-1.136) | 1.001 (0.872-1.041) | 0.962 (0.743-1.042) | 0.951 (0.781-1.130) | 0.979 (0.814-1.068) |
| p50 and/search | 1.043 (0.902-1.199) | 0.953 (0.928-1.337) | 0.949 (0.882-1.172) | 0.979 (0.730-1.185) | 0.960 (0.727-1.027) |
| p50 phrase/count | 1.111 (1.046-1.254) | 1.009 (0.870-1.228) | 0.927 (0.767-0.972) | 1.075 (0.934-1.259) | 1.125 (0.893-1.273) |
| p50 phrase/search | 1.057 (1.009-1.213) | 0.944 (0.855-1.269) | 0.918 (0.761-0.988) | 1.087 (0.951-1.228) | 1.022 (0.849-1.254) |
| p99 term/count | 0.510 (0.393-0.540) | 0.477 (0.358-1.207) | 0.490 (0.434-0.728) | 0.430 (0.369-1.291) | 0.545 (0.340-0.631) |
| p99 term/search | 0.596 (0.400-1.460) | 0.884 (0.376-1.697) | 0.521 (0.334-0.932) | 0.508 (0.357-1.055) | 0.390 (0.219-0.513) |
| p99 and/count | 0.535 (0.390-0.570) | 0.590 (0.392-0.854) | 0.403 (0.348-0.592) | 0.410 (0.352-0.499) | 0.474 (0.386-0.563) |
| p99 and/search | 0.799 (0.694-1.363) | 1.277 (0.496-1.444) | 0.700 (0.564-0.859) | 0.686 (0.508-1.290) | 0.666 (0.521-0.733) |
| p99 phrase/count | 0.942 (0.553-1.021) | 1.095 (0.963-2.540) | 1.107 (0.637-2.478) | 1.008 (0.546-2.229) | 0.969 (0.734-1.320) |
| p99 phrase/search | 1.061 (0.741-1.909) | 1.082 (0.894-2.357) | 0.890 (0.626-1.035) | 1.025 (0.801-1.836) | 0.868 (0.646-1.294) |

X against itself in the same rounds (X beside one arm over X beside another): medians 0.90-1.09 at p50, 0.81-1.21 at
p99, single rounds 0.73-1.36 and 0.58-1.78. That is the instrument's resolution: about 10% at p50 over five rounds, far
more at p99.

- Build A/A: the bump's shipped binary and a rebuild of its exact source differ by 0.01-0.08 in S/X at p50, the
  shipped one higher, inside X's own A/A in the same jobs (0.90-0.97 at p50). e6's 1.13 against e1's 0.94 on
  and/count is drift between jobs, not a build artifact this instrument can see.
- The bump against fix 2: no cost at p50 (and/count 1.016 -> 1.001, phrase/count 1.111 -> 1.009). Its cost is in the
  tail: p99 and/search 0.799 -> 1.277, phrase/count 0.942 -> 1.095, term/search 0.596 -> 0.884, as t1 put it outside
  the server's window.
- Change 1 against master: p50 within the A/A on every class; p99 and/search 0.700 -> 0.686, term/count 0.490 ->
  0.430, inside the spread. Its measured effect is CPU: p3's -9% busy samples (0.221 -> 0.201 ms per request).
- Change 2 against change 1: p50 within the A/A (and/count 0.951 -> 0.979, phrase/count 1.075 -> 1.125); p99
  term/search 0.508 -> 0.390, phrase/search 1.025 -> 0.868, and/search 0.686 -> 0.666, inside the spread.
- Where the head stands (change 2's column): term meets at p50 and p99; `and` meets at p99; `and` and phrase miss at
  p50 by 15-30% (0.96-1.13 against 0.8), phrase at p99 by 10-20%.

## e3: change 3 on the C-logs agg cells (A2b)

Five strict rounds of the C-logs agg subset (`q/logs.agg.jsonl`), change 2 against change 3 (Xapiand:4f2474b18), jobs
261221-164521-c99861, -164523-42dc1e, -164524-b136c2, -164526-51c28e, -164527-91837b:

| Class | change 2 S/X | change 3 S/X | change 3 / change 2 | X A/A |
|---|---|---|---|---|
| p50 agg_histogram/search | 0.826 (0.746-0.874) | 0.531 (0.484-0.559) | 0.658 (0.647-0.682) | 0.955 (0.898-1.039) |
| p50 agg_stats/search | 0.738 (0.610-0.829) | 0.701 (0.594-0.801) | 0.984 (0.922-1.033) | 0.982 (0.873-1.115) |
| p50 agg_terms/search | 0.775 (0.730-0.827) | 0.699 (0.671-0.788) | 0.975 (0.933-1.051) | 0.930 (0.805-1.044) |
| p99 agg_histogram/search | 0.755 (0.709-0.817) | 0.528 (0.470-0.563) | 0.660 (0.608-0.821) | 1.006 (0.855-1.125) |
| p99 agg_stats/search | 0.729 (0.493-0.840) | 0.722 (0.634-0.909) | 0.979 (0.879-1.298) | 1.138 (0.970-1.313) |
| p99 agg_terms/search | 0.795 (0.642-0.832) | 0.702 (0.600-0.731) | 0.925 (0.907-1.111) | 0.955 (0.784-1.122) |

- Change 3 takes agg_histogram/search 34% faster at p50 (106 -> 70 ms; every round 0.647-0.682, outside the A/A) and at
  p99 (123 -> 80 ms): the cell that straddled 0.8 now meets at 0.53 in every round.
- agg_stats/search p99, the other straddling cell, change 3 does not touch (0.979): 0.722-0.729 at the median of ten
  strict rounds over both arms, one round of five above 0.8 at each. It meets at the strict median.

## Decisions on changes 1-3

1. Change 1 (the unpacker at first use): kept. No latency effect this instrument resolves; 9% less server CPU per
   request (p3), and one 64 KiB allocation per request fewer.
2. Change 2 (the per-thread stored frame): kept. No p50 effect; p99 of the search classes 3-23% lower, inside the
   spread; its CPU is measured in t2. It keeps at most one frame (dropped past 1 MiB) per reading thread.
3. Change 3 (a histogram bucket's key once per run): kept, a measured win (above).

## A4 (records-view): a request reads the records on its own thread

The records view (docs/design/records-view.md) answers a request's root records from the node's own replica, on the
request's thread, where master hops to the root's home thread for each. Arms: master at Xapiand:7c15611b8 (the
branch's base) and the view at records-view:a7e05f1c5, both Release, AppleClang, x86_64 (builds ending 5058ce and
e33771); the branch's later commits change tests and the journal only (`git diff --stat a7e05f1c5 HEAD -- src` is
empty). X is v1.0.0-alpha.11 as above. Host as in Method. Scripts in query-floor-wiki's scratch: `reqcpu.sh`,
`abround.sh`, `compare.py`, `idcheck.sh`.

### Server wakes per request (t3's measure)

Job ending 59dde9, strict: a closed cluster of one over C-wiki's first 50,000 documents, each class one block of its
kept-set queries, 20 times each at concurrency 1; the server process's wakeups and CPU per request from
`proc_pid_rusage` around the block. Means per request; client and `Response-Time` at p50, ms.

| Class | wakeups: master / view / X | server CPU ms: master / view / X | Response-Time p50: master / view / X | client p50: master / view / X |
|---|---|---|---|---|
| floor (GET of a missing id) | 7.62 / 1.26 / 1.14 | 0.623 / 0.113 / 0.121 | 0.226 / 0.071 / 0.077 | 0.408 / 0.220 / 0.224 |
| term/count | 8.38 / 2.79 / 1.69 | 0.228 / 0.121 / 0.400 | 0.234 / 0.083 / 0.370 | 0.414 / 0.242 / 0.585 |
| term/search | 8.59 / 2.94 / 1.35 | 0.670 / 0.399 / 0.940 | 0.558 / 0.338 / 0.741 | 0.801 / 0.566 / 1.079 |
| and/count | 14.26 / 1.83 / 1.91 | 0.307 / 0.184 / 0.256 | 0.286 / 0.133 / 0.148 | 0.452 / 0.300 / 0.360 |
| and/search | 9.71 / 1.76 / 1.23 | 0.561 / 0.459 / 0.459 | 0.498 / 0.375 / 0.302 | 0.733 / 0.638 / 0.587 |
| phrase/count | 14.22 / 2.48 / 2.91 | 0.290 / 0.206 / 0.159 | 0.301 / 0.150 / 0.121 | 0.459 / 0.322 / 0.276 |
| phrase/search | 14.57 / 2.76 / 2.78 | 0.361 / 0.250 / 0.239 | 0.336 / 0.173 / 0.165 | 0.507 / 0.345 / 0.332 |
| or/count | 9.11 / 2.80 / 1.31 | 0.398 / 0.187 / 0.880 | 0.350 / 0.148 / 0.502 | 0.571 / 0.298 / 0.790 |
| or/search | 14.05 / 3.36 / 1.68 | 0.738 / 0.551 / 2.168 | 0.690 / 0.468 / 1.038 | 0.920 / 0.739 / 1.342 |

- Wakeups per request fall from 7.6-14.6 to 1.3-3.4 on every class, inside the design's 1-4, beside X's 1.1-2.9.
- Server CPU per request: the floor 0.623 -> 0.113 ms (5.5x less); every query class 1.2-2.1x less.
- One run per arm (no spread): the five rounds below are the latency evidence.

### C-wiki and C-logs against X, five strict rounds

Speed-floor's driver over the kept sets (C-wiki's first 50,000 documents, C-logs' first 200,000), 3 runs per arm per
round, master and the view rotating so each leads in turn, each against X in the same round. Per class: S's and X's
median ms over the rounds; S/X per round and the view over master per round (each S against the other S in the same
round), median (min-max); X A/A is X beside master over X beside the view, the instrument's resolution.

C-wiki, jobs ending 0083e4, 0f82d1, 627f61, f80740, 04dab5:

| Class | master S ms | view S ms | X ms | master S/X | view S/X | view/master | view against master | X A/A |
|---|---|---|---|---|---|---|---|---|
| p50 term/count | 0.451 | 0.250 | 0.567 | 0.75 (0.73-0.84) | 0.44 (0.43-0.57) | 0.60 (0.53-0.71) | 1.66x faster | 1.00 (0.95-1.07) |
| p50 term/search | 0.745 | 0.511 | 0.973 | 0.74 (0.71-0.79) | 0.55 (0.51-0.63) | 0.74 (0.64-0.83) | 1.35x faster | 1.00 (0.96-1.09) |
| p50 and/count | 0.483 | 0.363 | 0.358 | 1.40 (1.33-1.44) | 0.92 (0.88-1.03) | 0.72 (0.64-0.75) | 1.40x faster | 0.94 (0.88-1.03) |
| p50 and/search | 0.640 | 0.522 | 0.558 | 1.17 (1.14-1.23) | 0.90 (0.85-0.99) | 0.80 (0.73-0.82) | 1.26x faster | 1.04 (0.91-1.06) |
| p50 phrase/count | 0.466 | 0.303 | 0.330 | 1.54 (1.22-1.59) | 0.86 (0.74-1.04) | 0.65 (0.55-0.75) | 1.53x faster | 0.99 (0.80-1.00) |
| p50 phrase/search | 0.501 | 0.342 | 0.386 | 1.46 (1.18-1.55) | 0.83 (0.76-1.07) | 0.70 (0.56-0.79) | 1.44x faster | 0.95 (0.86-1.01) |
| p50 or/count | 0.456 | 0.347 | 0.744 | 0.62 (0.60-0.83) | 0.45 (0.39-0.51) | 0.76 (0.58-0.79) | 1.32x faster | 0.93 (0.86-1.08) |
| p50 or/search | 0.772 | 0.676 | 1.395 | 0.57 (0.56-0.71) | 0.45 (0.42-0.50) | 0.85 (0.67-0.91) | 1.18x faster | 0.92 (0.87-1.03) |
| p99 term/count | 0.568 | 0.435 | 0.945 | 0.65 (0.55-0.88) | 0.50 (0.34-0.99) | 0.77 (0.42-1.68) | 1.30x faster | 0.98 (0.91-1.08) |
| p99 term/search | 1.042 | 0.823 | 2.238 | 0.42 (0.37-0.56) | 0.36 (0.33-0.51) | 0.74 (0.61-1.24) | 1.35x faster | 1.02 (0.84-1.18) |
| p99 and/count | 0.799 | 0.624 | 1.428 | 0.59 (0.54-0.82) | 0.41 (0.40-0.47) | 0.77 (0.55-0.90) | 1.31x faster | 0.90 (0.86-0.97) |
| p99 and/search | 1.567 | 1.295 | 2.038 | 0.80 (0.66-0.83) | 0.60 (0.54-0.63) | 0.90 (0.79-0.96) | 1.11x faster | 0.92 (0.82-1.01) |
| p99 phrase/count | 0.748 | 0.660 | 0.522 | 1.37 (1.15-1.66) | 1.20 (1.10-1.22) | 0.88 (0.66-1.20) | 1.13x faster | 0.97 (0.70-1.44) |
| p99 phrase/search | 0.826 | 0.685 | 0.841 | 1.05 (0.92-2.22) | 0.79 (0.60-0.98) | 0.79 (0.31-0.87) | 1.26x faster | 0.95 (0.87-1.07) |
| p99 or/count | 0.849 | 0.650 | 3.218 | 0.26 (0.20-0.35) | 0.17 (0.13-0.22) | 0.75 (0.52-0.90) | 1.34x faster | 0.84 (0.78-0.98) |
| p99 or/search | 1.294 | 1.136 | 10.7 | 0.13 (0.11-0.18) | 0.10 (0.08-0.13) | 0.88 (0.55-1.07) | 1.14x faster | 0.86 (0.85-1.15) |

C-logs, jobs ending 1cc24d, 5ae296, e8b883, 589f32, 1ca8c2. Rounds 1 and 2 first ran as the jobs ending e3e96b and
f1c64b; both met the CPU speed limit (quiet's exit 124), so their results are invalid and excluded: rounds 1 and 2 are
their reruns, which rewrote the same output files.

| Class | master S ms | view S ms | X ms | master S/X | view S/X | view/master | view against master | X A/A |
|---|---|---|---|---|---|---|---|---|
| p50 agg_histogram/search | 75.0 | 70.7 | 125.3 | 0.59 (0.52-0.63) | 0.56 (0.53-0.60) | 0.97 (0.87-1.05) | 1.03x faster | 1.02 (0.97-1.07) |
| p50 agg_stats/search | 60.2 | 63.6 | 80.0 | 0.77 (0.65-0.80) | 0.76 (0.63-0.90) | 1.03 (0.98-1.20) | 3% slower | 0.99 (0.82-1.02) |
| p50 agg_terms/search | 81.8 | 78.5 | 97.2 | 0.82 (0.69-0.90) | 0.81 (0.72-0.89) | 0.95 (0.88-1.07) | 1.05x faster | 1.00 (0.98-1.06) |
| p50 range_size/count | 7.19 | 6.90 | 10.4 | 0.70 (0.65-0.72) | 0.66 (0.60-0.70) | 0.94 (0.85-0.98) | 1.06x faster | 1.02 (1.01-1.03) |
| p50 range_size/search | 12.1 | 11.0 | 19.1 | 0.64 (0.56-0.64) | 0.57 (0.51-0.64) | 0.89 (0.79-0.99) | 1.13x faster | 1.05 (0.95-1.06) |
| p50 range_time/count | 5.25 | 4.84 | 8.50 | 0.59 (0.51-0.83) | 0.58 (0.54-0.69) | 0.91 (0.70-1.15) | 1.09x faster | 1.04 (1.00-1.17) |
| p50 range_time/search | 8.95 | 8.80 | 16.1 | 0.55 (0.50-0.76) | 0.53 (0.47-0.59) | 0.99 (0.68-1.07) | 1.01x faster | 1.02 (0.88-1.05) |
| p50 sort_size/count | 0.815 | 0.632 | 51.1 | 0.02 (0.01-0.02) | 0.01 (0.01-0.01) | 0.80 (0.65-0.81) | 1.25x faster | 0.98 (0.84-1.03) |
| p50 sort_size/search | 25.7 | 26.4 | 80.8 | 0.32 (0.27-0.38) | 0.31 (0.29-0.33) | 1.10 (0.84-1.24) | 10% slower | 0.96 (0.90-1.05) |
| p50 sort_time/count | 0.807 | 0.607 | 59.5 | 0.01 (0.01-0.02) | 0.01 (0.01-0.02) | 0.69 (0.56-1.20) | 1.45x faster | 1.00 (0.94-1.27) |
| p50 sort_time/search | 42.0 | 40.0 | 88.9 | 0.47 (0.40-0.52) | 0.45 (0.42-0.55) | 0.96 (0.82-1.06) | 1.05x faster | 1.00 (0.90-1.15) |
| p50 term_range/count | 0.707 | 0.542 | 1.545 | 0.46 (0.40-0.49) | 0.34 (0.28-0.38) | 0.75 (0.71-0.86) | 1.34x faster | 0.97 (0.82-1.07) |
| p50 term_range/search | 1.411 | 1.264 | 1.889 | 0.75 (0.57-0.82) | 0.67 (0.58-0.77) | 0.93 (0.84-1.06) | 1.07x faster | 1.00 (0.91-1.24) |
| p99 agg_histogram/search | 92.3 | 83.8 | 152.7 | 0.54 (0.53-0.64) | 0.56 (0.43-0.60) | 0.94 (0.76-1.12) | 1.06x faster | 1.02 (0.99-1.05) |
| p99 agg_stats/search | 71.4 | 78.5 | 97.7 | 0.75 (0.62-0.83) | 0.76 (0.65-0.82) | 1.10 (1.02-1.19) | 10% slower | 0.97 (0.81-1.02) |
| p99 agg_terms/search | 97.9 | 93.3 | 119.3 | 0.75 (0.68-0.90) | 0.77 (0.58-0.87) | 0.94 (0.86-1.03) | 1.06x faster | 0.98 (0.91-1.24) |
| p99 range_size/count | 22.5 | 19.6 | 26.3 | 0.74 (0.61-0.81) | 0.75 (0.68-0.83) | 0.89 (0.71-1.09) | 1.13x faster | 1.19 (1.07-1.29) |
| p99 range_size/search | 38.2 | 39.6 | 53.7 | 0.68 (0.63-0.89) | 0.78 (0.69-0.82) | 0.99 (0.85-1.09) | 1.01x faster | 1.07 (0.96-1.27) |
| p99 range_time/count | 18.7 | 19.6 | 30.0 | 0.62 (0.56-0.68) | 0.65 (0.55-0.68) | 0.97 (0.83-1.22) | 1.03x faster | 1.01 (0.85-1.16) |
| p99 range_time/search | 32.6 | 30.2 | 68.2 | 0.45 (0.44-0.53) | 0.42 (0.38-0.47) | 0.92 (0.85-1.01) | 1.08x faster | 1.00 (0.86-1.09) |
| p99 sort_size/count | 20.2 | 20.4 | 81.6 | 0.23 (0.21-0.27) | 0.25 (0.21-0.26) | 1.03 (0.88-1.17) | 3% slower | 1.01 (0.81-1.14) |
| p99 sort_size/search | 56.5 | 59.8 | 118.2 | 0.47 (0.43-0.50) | 0.47 (0.43-0.57) | 1.03 (0.93-1.17) | 3% slower | 1.00 (0.85-1.21) |
| p99 sort_time/count | 19.6 | 20.0 | 89.9 | 0.22 (0.20-0.24) | 0.20 (0.19-0.24) | 1.02 (0.78-1.11) | 2% slower | 0.97 (0.86-1.20) |
| p99 sort_time/search | 72.4 | 72.4 | 125.9 | 0.56 (0.49-0.60) | 0.51 (0.49-0.68) | 1.01 (0.87-1.08) | 1% slower | 1.03 (0.84-1.18) |
| p99 term_range/count | 17.1 | 18.3 | 29.3 | 0.60 (0.54-0.86) | 0.57 (0.51-0.77) | 1.06 (0.75-1.11) | 6% slower | 0.99 (0.82-1.21) |
| p99 term_range/search | 30.7 | 31.6 | 63.9 | 0.48 (0.42-0.53) | 0.49 (0.47-0.64) | 1.08 (0.90-1.15) | 8% slower | 1.02 (0.98-1.18) |

- C-wiki: the view is faster than master on every class at p50, 1.18-1.66x, every round of every class below 1 (medians
  0.60-0.85 against X's A/A medians of 0.92-1.04), and 1.11-1.35x at p99. Master's `and` and phrase at p50 ran
  1.17-1.54x X's time; the view's run 0.83-0.92x. The saving is a fixed 0.10-0.23 ms per request at p50, the root hop t3
  counts.
- C-wiki against D198's 0.8x: term and `or` meet at p50 and p99; `and` meets at p99 (0.41-0.60) and misses at p50 by
  13-15% (0.90-0.92); phrase misses at p50 by 4-8% (0.83-0.86) and phrase/count at p99 by 50% (1.20x X's time, every
  round 1.10-1.22: X's p99 0.522 ms against the view's 0.660).
- C-logs: most classes take 5-80 ms, where a fixed 0.1-0.2 ms saving is under 3%, inside X's A/A (0.96-1.07 at p50,
  0.97-1.19 at p99). The count classes that finish under 1.6 ms show it: sort_size/count 1.25x, sort_time/count 1.45x,
  term_range/count 1.34x faster at p50. The losses: agg_stats/search p50 3% slower (0.98-1.20, inside the A/A) and p99
  10% slower (1.02-1.19, every round above 1, outside the A/A's 0.81-1.02); sort_size/search p50 10% slower (0.84-1.24,
  inside the spread); term_range p99 6-8% slower (inside). The view changes no aggregation or sort code: agg_stats' p99
  is a measured loss with no mechanism found. Every C-logs class stays at or under 0.82x X at p50 and 0.78x at p99 in
  both arms.
- Identity: the view's binary loads each kept set, then the view and master answer it in turn, bodies compared with
  timing keys dropped (`idcheck.sh`, the view first): 0 of 876 C-wiki and 0 of 1290 C-logs responses differ (jobs
  ending 59c3dc, d3d77f). Loading with master first fails: the view's binary refuses master's data dir at open ("The
  replica list '.xapiand/groups.replicas' is damaged: an owned manifest names its generation's start", exit 65; jobs
  ending 3e3c2a, 903b0b, 41ec4a). That is journal 9e507b4's manifest format (its CHANGELOG: no reader for the older
  layout), pinned on master by Xapiand:f7abf1bc9 after 7c15611b8, not the view.
- The arms differ by more than the view: 7c15611b8 predates master's pins of consensus bc89f1a, journal 9e507b4 and
  completion c4d6fab (Xapiand:f7abf1bc9), which the view's commit carries. The wakeup drop is the view's root hop by
  its mechanism; the latency columns hold both changes.
