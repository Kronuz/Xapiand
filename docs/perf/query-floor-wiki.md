> Status: WORKING (2026-12-21) quest `query-floor-wiki`: changes 1-3 landed; A2's per-class table names the root-record
> read as S's largest cost X lacks; a probe measures what removing it buys.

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

## A2 per class: where S's server time goes that X's does not

Probe t2 (job 261221-192302-8b17c5, strict, the rerun of 261221-180648-31a283; `reqcpu.py`): each arm loads C-wiki
50k, then runs each class of the kept set as one block, 20 times per query at concurrency 1, and reads the server's
CPU and wakeups (`proc_pid_rusage`) around the block. Per request, change 2 (= the head on these classes, change 3
touches only histograms) against X:

| Class | client p50 ms | client CPU ms | Response-Time p50 ms | server CPU ms | server wakeups |
|---|---|---|---|---|---|
| floor | 0.202 / 0.287 | 0.124 / 0.159 | 0.069 / 0.096 | 0.110 / 0.151 | 1.14 / 1.14 |
| and/count | 0.321 / 0.325 | 0.165 / 0.163 | 0.139 / 0.141 | 0.206 / 0.239 | 1.70 / 1.92 |
| and/search | 0.581 / 0.582 | 0.195 / 0.191 | 0.317 / 0.328 | 0.418 / 0.470 | 1.68 / 1.71 |
| phrase/count | 0.343 / 0.401 | 0.170 / 0.200 | 0.151 / 0.160 | 0.221 / 0.244 | 1.63 / 1.53 |
| phrase/search | 0.394 / 0.390 | 0.173 / 0.175 | 0.173 / 0.192 | 0.299 / 0.279 | 1.48 / 1.87 |

S's server already spends 0.86-0.93x X's CPU on `and` and phrase/count (1.07x on phrase/search), and the Python
client's own CPU, 0.17-0.20 ms, is half of every client p50 in both arms. For `and`/count to meet 0.8x X at the
client (0.260 ms) with that client cost fixed, S's server share must fall by about 0.06 ms a request, 30% of its CPU.

Profile p4 (job 261221-192302-b820a3, strict; `profclass.py`): per class, the class's requests loop at concurrency 1
while macOS `sample` takes the server for 8 s at 1 ms, and the server's CPU per request is read in the same window.
`phases2.py` buckets each busy sample by the first phase that matches its stack and scales the shares by that CPU.
S's ms / X's ms per request (S's share of its busy samples):

| Phase | floor | and/count | and/search | phrase/count | phrase/search |
|---|---|---|---|---|---|
| http: socket io and HTTP parse | 0.033 / 0.024 (15%) | 0.055 / 0.044 (18%) | 0.060 / 0.067 (11%) | 0.061 / 0.042 (20%) | 0.069 / 0.050 (16%) |
| parse/plan: request body, query | 0.004 / 0.004 (2%) | 0.011 / 0.026 (4%) | 0.019 / 0.019 (3%) | 0.014 / 0.022 (4%) | 0.008 / 0.026 (2%) |
| open: cluster root-record reads | 0.076 / - (35%) | 0.091 / - (29%) | 0.078 / - (14%) | 0.077 / - (25%) | 0.091 / - (22%) |
| open: resolve, schema, pool | 0.025 / 0.023 (12%) | 0.038 / 0.016 (12%) | 0.036 / 0.026 (7%) | 0.031 / 0.016 (10%) | 0.033 / 0.032 (8%) |
| postings: engine (X: all of `get_mset`) | 0.001 / 0.022 (0%) | 0.046 / 0.090 (15%) | 0.064 / 0.173 (12%) | 0.038 / 0.048 (12%) | 0.054 / 0.048 (13%) |
| response: stored fetch, build, metrics, log | 0.007 / 0.006 (3%) | 0.014 / 0.006 (4%) | 0.093 / 0.079 (17%) | 0.015 / 0.005 (5%) | 0.045 / 0.022 (11%) |
| response: http_lib's medium frees | 0.000 / - (0%) | 0.000 / - (0%) | 0.040 / - (7%) | 0.029 / - (9%) | 0.020 / - (5%) |
| loop: interrupter wakes, clocks, scheduler | 0.040 / 0.027 (18%) | 0.042 / 0.042 (14%) | 0.053 / 0.068 (10%) | 0.036 / 0.044 (12%) | 0.049 / 0.066 (12%) |
| other: madvise elsewhere, malloc, unwind, view code | 0.032 / 0.046 (15%) | 0.014 / 0.022 (5%) | 0.101 / 0.074 (19%) | 0.008 / 0.020 (3%) | 0.048 / 0.037 (11%) |
| server CPU per request (under `sample`) | 0.218 / 0.152 | 0.312 / 0.247 | 0.543 / 0.505 | 0.309 / 0.197 | 0.417 / 0.281 |

- Under `sample` S's server CPU reads 0.312 ms on `and`/count against t2's unsampled 0.206 (X: 0.247 against 0.239):
  the sampler suspends every thread 1,000 times a second and costs S more, whose requests wake more threads (below).
  The shares are p4's; the absolute cost of a site is what removing it measures.
- The one site X has no counterpart for, in every class: two root-record reads per request, 14-35% of S's busy
  samples, 0.076-0.091 ms per request in p4. `pass_gates` (src/server/search_views.cc) reads the index's record for
  its tombstone, then `SchemasLRU::_update` (src/database/schemas_lru.cc, through `ClusterSchemas::read` in
  src/manager.cc) reads it again for the schema; each `cluster::Server::record` -> `ShardMap::stamped`
  (src/cluster/shard_map.cc) posts to the ShardMap's home loop (a kqueue interrupter `write` and that thread's wake),
  which on the root's leader skips the cache, reads the root records with a 100 ms retry timer armed, and posts the
  answer back (a second interrupter write and wake). Of `and`/count's 2,485 busy samples: the home thread 439, the
  posts' interrupter writes 210, the reactors' interrupter reads 52. A floor request (a GET of a missing id) pays
  the same 0.076 ms, so the cost is per request, not per query.
- http_lib's body scratch (http_asio.h, `serve_connection_body`): a 64 KiB buffer made at a request body's first
  read and freed at the next idle wait, so every POSTed search allocates and frees a medium block; with the response
  writer's body, 5-9% of the search and phrase classes, 0% on `and`/count in this run: whether a medium free calls
  `madvise` is libmalloc's process-wide decision, as in A1.
- Smaller sites, each under the harness's resolution: resolve, schema and pool +0.002-0.022 ms over X (Endpoint
  parses in `pass_gates` and the resolve), metrics and the access log +0.005-0.014 ms, the reactor's other
  interrupter wakes (`reactor::LagProbe`'s timer arm, DatabasePool::pin's deadline) +0.007-0.011 ms.
- Where S is already cheaper: the engine (prospect, termdict, strata) is 0.51x X's `get_mset` on `and`/count and
  0.37x on `and`/search (X's figure holds its parse, plan and open too); phrase/search is the exception at 1.14x.
  Request-body parse is 0.24-0.27x X's, 0.92x on `and`/search.

Candidate changes and the share of S's busy samples each targets (p4):

| Change | Repository | floor | and/count | and/search | phrase/count | phrase/search |
|---|---|---|---|---|---|---|
| R: answer a request's root-record reads without the home-loop hop | Xapiand (src/cluster, src/manager.cc, src/database/schemas_lru.cc) | 35% | 29% | 14% | 25% | 22% |
| H: keep http_lib's body scratch across a connection's requests | http | 0% | 0% | 7% | 9% | 5% |
| E: Endpoint parses and resolve | Xapiand (search_views.cc, src/endpoint.cc) | 12% | 12% | 7% | 10% | 8% |

R is the next site: the largest share in every class, and the only one big enough to move a sub-millisecond class
past the harness's 10% resolution at the client.

## Probe r1: what the root-record reads cost (queued)

An upper bound for change R, never landed: `cluster::Server::record` answers a present record from a per-thread
memo that any attributes replace on the node drops (`proto/record-memo.patch` in the quest's scratch). It is wrong in
a cluster (another node's replace goes unseen) and gives the same answers on one node, which the identity jobs check.
Jobs at Xapiand:05a5ff5ee: build 261221-204357-52a89d; identity, head against the probe, C-wiki kept set
261221-204408-8aaad5 and C-logs agg 261221-204411-3c61c6; t3, the t2 table for head, probe and X,
261221-204413-578a5a; five strict A/B rounds of the C-wiki kept set, head and probe each against X, rotating,
261221-204415-72355f, -204417-be0fc2, -204420-48ceb5, -204422-8e5e03, -204424-e9da99.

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
