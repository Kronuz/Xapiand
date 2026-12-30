> Status: DONE (2026-12-24): query-floor-wiki landed at Xapiand:5507a4064 (records view, resolver node walk; sites M,
> E and change 5 reverted). "Final table on master" (quest `query-floor-table`) measures it: A3 is not met on C-wiki
> and/phrase p50 and phrase p99, nor at the strict median on C-logs agg_terms p50 and agg_stats p99.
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

## Probe r1: what the root-record reads cost

An upper bound for change R, never landed: `cluster::Server::record` answers a present record from a per-thread
memo that any attributes replace on the node drops (`proto/record-memo.patch` in the quest's scratch). It is wrong in
a cluster (another node's replace goes unseen) and gives the same answers on one node. Jobs at Xapiand:05a5ff5ee,
all exit 0, no strict job with a CPU speed-limit note: build 261221-204357-52a89d; identity, head against the probe,
0 of 876 C-wiki kept-set responses and 0 of 90 C-logs agg responses differ (261221-204408-8aaad5,
261221-204411-3c61c6); t3 261221-204413-578a5a (reqcpu: head, probe, X); five strict A/B rounds, head and probe each
against X, rotating (261221-204415-72355f, -204417-be0fc2, -204420-48ceb5, -204422-8e5e03, -204424-e9da99); and t4
261221-214006-f062b1 at Xapiand:b61e2b311 (reqcpu: probe, the pre-merge build Xapiand:4f2474b18, head, X in one run).

A/B r1, `compare.py ab/r1 head probe wiki`: ms are medians over the five rounds; ratios are per round, median (min-max).

| Class | probe ms | head ms | X ms | probe S/X | head S/X | probe/head | X A/A |
|---|---|---|---|---|---|---|---|
| p50 term/count | 0.278 | 0.453 | 0.590 | 0.443 (0.398-0.538) | 0.811 (0.686-0.980) | 0.579 (0.477-0.716) | 0.936 (0.732-1.032) |
| p50 term/search | 0.540 | 0.765 | 1.010 | 0.495 (0.483-0.627) | 0.826 (0.667-1.013) | 0.706 (0.569-0.837) | 0.942 (0.725-1.029) |
| p50 and/count | 0.343 | 0.521 | 0.371 | 0.866 (0.791-1.097) | 1.584 (1.008-1.826) | 0.666 (0.570-0.746) | 0.928 (0.719-1.101) |
| p50 and/search | 0.527 | 0.747 | 0.596 | 0.794 (0.737-1.046) | 1.411 (0.863-1.658) | 0.705 (0.606-0.815) | 0.947 (0.735-1.110) |
| p50 phrase/count | 0.355 | 0.452 | 0.352 | 0.990 (0.957-1.136) | 1.269 (1.129-1.644) | 0.775 (0.585-0.869) | 1.009 (0.751-1.216) |
| p50 phrase/search | 0.387 | 0.503 | 0.403 | 0.962 (0.941-1.173) | 1.278 (1.074-1.531) | 0.797 (0.609-0.867) | 1.011 (0.785-1.326) |
| p50 or/count | 0.395 | 0.544 | 0.767 | 0.507 (0.405-0.534) | 0.699 (0.604-0.854) | 0.698 (0.671-0.775) | 1.013 (0.816-1.066) |
| p50 or/search | 0.775 | 0.927 | 1.450 | 0.528 (0.409-0.583) | 0.651 (0.513-0.774) | 0.775 (0.771-0.910) | 1.044 (0.779-1.089) |
| p99 term/count | 0.526 | 0.592 | 0.974 | 0.565 (0.358-0.878) | 0.532 (0.465-0.834) | 0.949 (0.690-1.165) | 1.078 (0.731-1.296) |
| p99 term/search | 0.928 | 0.946 | 2.360 | 0.356 (0.266-1.038) | 0.445 (0.319-0.579) | 0.990 (0.670-2.332) | 0.965 (0.781-1.128) |
| p99 and/count | 0.663 | 0.759 | 1.480 | 0.403 (0.309-1.178) | 0.545 (0.405-0.676) | 0.772 (0.713-2.311) | 1.011 (0.778-1.072) |
| p99 and/search | 1.370 | 1.680 | 2.170 | 0.552 (0.515-0.981) | 0.795 (0.490-1.315) | 0.817 (0.513-1.256) | 0.983 (0.724-1.100) |
| p99 phrase/count | 0.552 | 0.709 | 0.586 | 0.963 (0.827-3.349) | 0.981 (0.844-2.116) | 0.780 (0.378-2.422) | 1.217 (1.168-1.409) |
| p99 phrase/search | 0.692 | 0.880 | 0.915 | 0.895 (0.816-2.029) | 0.951 (0.736-1.904) | 0.856 (0.701-1.605) | 1.132 (1.111-1.336) |
| p99 or/count | 0.644 | 0.738 | 3.630 | 0.184 (0.157-0.582) | 0.210 (0.178-0.415) | 0.883 (0.580-2.482) | 0.967 (0.766-1.315) |
| p99 or/search | 1.570 | 2.130 | 11.600 | 0.153 (0.101-0.200) | 0.189 (0.113-0.246) | 0.991 (0.503-1.245) | 0.966 (0.791-1.232) |

Server per request, unsampled (reqcpu, one run each; Response-Time p50 ms / server CPU ms / server wakeups):

| Class | t3 head | t3 probe | t3 X | t4 head | t4 probe | t4 pre-merge | t4 X |
|---|---|---|---|---|---|---|---|
| floor | 0.212 / 0.209 / 11.7 | 0.089 / 0.133 / 1.1 | 0.095 / 0.150 / 1.2 | 0.208 / 0.199 / 12.1 | 0.093 / 0.143 / 1.1 | 0.094 / 0.142 / 1.0 | 0.100 / 0.168 / 1.2 |
| and/count | 0.254 / 0.247 / 11.4 | 0.133 / 0.190 / 2.8 | 0.148 / 0.258 / 1.7 | 0.295 / 0.304 / 10.1 | 0.139 / 0.192 / 1.7 | 0.152 / 0.245 / 1.3 | 0.137 / 0.235 / 2.2 |
| and/search | 0.462 / 0.600 / 11.7 | 0.407 / 0.609 / 1.8 | 0.367 / 0.531 / 1.2 | 0.508 / 0.583 / 9.0 | 0.360 / 0.496 / 1.8 | 0.384 / 0.489 / 1.7 | 0.302 / 0.443 / 1.5 |
| phrase/count | 0.269 / 0.257 / 12.8 | 0.183 / 0.269 / 1.6 | 0.122 / 0.165 / 2.9 | 0.351 / 0.368 / 8.4 | 0.138 / 0.198 / 1.6 | 0.160 / 0.242 / 1.3 | 0.157 / 0.228 / 1.5 |
| phrase/search | 0.328 / 0.412 / 13.7 | 0.203 / 0.341 / 1.9 | 0.165 / 0.233 / 2.9 | 0.342 / 0.366 / 9.6 | 0.187 / 0.291 / 1.5 | 0.200 / 0.331 / 1.3 | 0.207 / 0.320 / 1.4 |

- The probe takes every C-wiki class faster at p50, by 20-42% (probe/head 0.58-0.80), where X against itself reads
  0.93-1.04: 0.10-0.23 ms a request. At p99 it reads `and` and phrase 14-23% lower (0.77-0.86), term and `or` not
  (0.88-0.99); X's own p99 A/A medians run 0.97-1.22, single rounds 0.72-1.41, so the p99 effects are not resolved.
- Against 0.8x X: `and`/search meets at p50 (0.794), `and`/count comes within 8% (0.866), phrase stays at 0.96-0.99.
  At p99 phrase/count (0.963) and phrase/search (0.895) miss, the rest meet. No class reads slower at the median;
  the probe's worst single rounds (p99 phrase/count 3.35, and/count 1.18) are single-round tails like head's (2.12).
- The hop is new: head pays 8-15 server wakeups a request where the probe, X and the pre-merge build pay 1-4, and
  head's floor Response-Time is 0.208-0.212 ms against 0.089-0.100 for the other three, in both runs. The pre-merge
  build (Xapiand:4f2474b18, master before the merge at Xapiand:3b7464d6b) and the probe agree within the run-to-run
  spread on every class (floor 0.094 / 0.093 ms; the probe 0-14% lower elsewhere). The cause is in the merge:
  one-delete's Xapiand:5809a2908 removed `Server::record`'s `closed` answer, so a closed cluster of one (the harness's
  node, and every node before its first token) now reads its own root through `ShardMap::stamped`: a post to the home
  loop, a second post in `lookup_until`, the root group's loop for `index_at`, a post back, and the caller's resume,
  twice a request
  (`pass_gates`, then `ClusterSchemas::read`). An open node in a cluster always paid these hops; there `Server::shards`
  adds a third for a search's fan-out.
- So head's and/count at 1.58x X (e2's pre-merge change 2: 0.98) is that regression, and p4's "open: cluster root-record
  reads" row (14-35% of head's busy samples) measured it. Server CPU moves less consistently than latency: head minus
  probe is -0.06 to +0.17 ms by class in t4 (and/count 0.304 -> 0.192; term/search and or/search lower at head), in
  single runs whose spread (probe phrase/count 0.269 in t3, 0.198 in t4) is as large; the wakeups and Response-Time
  are the resolved effect.

Verdict: site R is worth building. The probe moves every p50 class past the harness's resolution and closes
`and`/search's gap to 0.8x X; it restores what master answered before one-delete and no more, so phrase (0.96-0.99 at
p50) and `and`/count (0.87) still need the next sites (H, E) after it. Option 2 below, rather than option 1 (one read
per request, carried from `pass_gates` to the schema load): option 1 removes one of the two hops on one node; option 2
removes both, and the fan-out's `shards` hop, on every node of a cluster.

## Site R, option 2: a records view any thread reads (design)

Today a record answer comes from one of two places, both on the shard map's home loop: a node that leads the root
reads the root group's applied state on the group's loop (`index_at` through `RootRecords::run`); any other node
answers from `ShardMap`'s cache (`cache_`, `lru_`, `generation_`), filled by the leader's answers and emptied by the
root epoch changes the membership keepalives carry (`ShardMap::changed`). Option 2 makes that cache the one view, on
every node and in every role, and lets any thread read it: `Server::record`, `Server::read` and `Server::shards` look
there first on the caller's thread and post only on a miss.

- Shape: a fixed array of stripes (64, by path hash), each a `std::shared_mutex` over a map from path to
  `std::shared_ptr<const Entry>` (the record, its version, a reference bit) and the stripe's generation. One cache,
  replacing `cache_`, `lru_` and `generation_`; `capacity_` bounds it as now.
- Publication: a writer builds the immutable `Entry`, then inserts it under the stripe's exclusive hold. A reader
  takes the stripe's shared hold, copies the `shared_ptr`, releases, and builds its answer from the entry.
- Lifetime and reclamation: an entry replaced or erased is freed when its last reader drops its copy (the reference
  count), so no reader holds a lock past its lookup and no epoch scheme is needed. The view lives in the `ShardMap`,
  destroyed at `Node::unbind` after the drains; a reader reaches it only through `Server::Impl::root()`, which answers
  unknown from `quiesce` (open) or `unbind` (closed) on, as today.
- Eviction: a reader sets the entry's reference bit (relaxed); the home loop, inserting past capacity, erases the
  first entry of the stripe whose bit is clear, clearing the bits it passes (CLOCK). A reader never writes the map, so
  the LRU splice that needs the home loop today goes away.
- Fill: a miss reads the stripe's generation, takes today's hop, and the answer's continuation (home loop) inserts a
  present record only if that generation has not moved (`keep()`'s rule, per stripe). Absent and unknown are never
  kept: a deleted or missing path takes the hop each time, as now.
- Invalidation where the record changes: at a node holding a root replica (the leader, the closed node, a follower),
  `RootApp::advance` erases every path the applied command writes, and bumps its stripe's generation, in the apply
  step itself, before any read on the group's loop can see the applied state. A fill that read the record before the
  apply carries the generation that erase moved, so it is dropped. Elsewhere `ShardMap::changed` erases the paths a
  keepalive names, and empties everything on a whole change, as now.

Lifecycle of one path's entry in a node's view:

| State | Event | Writer (thread) | Next state | A read answers |
|---|---|---|---|---|
| empty | a read (record, read, shards) | none | filling, at the stripe's generation g | the hop's answer |
| filling(g) | the hop answers present, generation still g | home loop (the answer's continuation) | held(r, v) | r |
| filling(g) | the hop answers present, generation moved | home loop | empty | the hop's answer, not kept |
| filling(g) | the hop answers absent or unknown | home loop | empty | absent or unknown, not kept |
| held(r, v) | a read | the reader sets the reference bit | held | r, with no post |
| held | the root applies a write to the path at a replica here: create, an attributes replace (a schema save), a delete's tombstone, the last ack's erase | the group's loop, in `RootApp::advance` | empty, generation + 1 | the next read fills from the applied record |
| held | a keepalive's root change names the path (a node with no root replica) | home loop (`ShardMap::changed`) | empty, generation + 1 | the next read fills |
| any | a whole change (floor, paths, back, lead) | home loop (`ShardMap::changed`) | every path empty, every generation + 1 | fills again |
| any | this node gains or loses the root's lead (`RootRecords::take` sees the leader move; the group's driver leaves Leader) | home loop; the group's loop for the driver's step | every path empty, every generation + 1 | fills again, in the new role |
| held | an insert past capacity finds its bit clear | home loop | empty | the next read fills |
| any | `quiesce` (open node) or `unbind` (closed node), then `Node::unbind` | `Server::Impl`, then home loop | view destroyed | unknown: `root()` answers it before any view read |

What each reader sees:

- A schema change: `ClusterSchemas`'s save is an attributes replace at the root; its apply empties the path at every
  replica, and the keepalive empties it on the other nodes, so the next `SchemasLRU::_update` reads the new version.
  At the leader the replace's answer leaves after its apply, so the writer's next read sees its own write.
- A delete: the tombstone's commit empties the path; `pass_gates`' next read fills the tombstoned record and answers
  deleted (a write 503s). The last holder's ack erases the record and empties the path again; absent is never kept.
- A leader change: no entry crosses a role change (the lead row), so a new leader answers from its applied state and
  a deposed one fills from the new leader, as today. A deposed leader that has not yet heard it reads, as today, what
  its driver still calls Leader: the driver's step that leaves Leader empties the view in the same step.
- A read on a node with no root replica answers what today's cache answers, no staler: the same fills, the same
  keepalive invalidations.
- A remote ask at the leader keeps reading the applied state (`ShardMap::answer`), unchanged.

Open for the design lens: whether `cs::Driver` exposes its role change on the group's loop (the lead row's second
trigger); without it the view reads a `leading` word the group's loop sets at each step, checked per read.

Files it needs, all outside the quest's set (Blocked on, in the journal): src/cluster/shard_map.h and
src/cluster/shard_map.cc (the view, its fills and erases; `stamped`, `read`, `shards` read it before posting);
src/cluster/membership_root.h and src/cluster/membership_root.cc (the erase in `RootApp::advance`, the lead flip in
`take` and the driver's step); src/cluster/node.cc (wiring the erase and flip callbacks); src/cluster/server.cc
(`record`, `read`, `shards` read the view first); tests/cluster/test_shard_map.cc (one value-checking test per
lifecycle row, and a reader on another thread under TSan); docs/mechanisms/shard-groups.md ("The shard map": the
lifecycle table, once it passes review).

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
  is a measured loss with no mechanism found. (Not reproduced: g1-g5 in "r2" read the same binaries
  0.902 at p99, the view faster; noise between days.) Every C-logs class stays at or under 0.82x X at p50 and 0.78x at p99 in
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

## r2: what is left after the records view

Arms: the head at Xapiand:3a438929b (master with records-view landed; the branch's `src/` equals master's), built by
job ending 29e64c; X as above. Host as in Method; every strict job below carries no CPU speed-limit note.

### Profile p5 (job ending 4cf485, p4's method)

S's ms / X's ms per request (S's share of its busy samples), `phases2.py` over p5:

| Phase | floor | and/count | and/search | phrase/count | phrase/search |
|---|---|---|---|---|---|
| open: cluster record read (hop to the root's home loop) | 0.003 / 0.000 (2%) | 0.004 / 0.000 (2%) | 0.005 / 0.000 (1%) | 0.005 / 0.000 (2%) | 0.006 / 0.000 (2%) |
| response: medium free in http_lib (64 KiB body scratch, writer) | 0.000 / 0.000 (0%) | 0.074 / 0.000 (27%) | 0.039 / 0.000 (7%) | 0.013 / 0.000 (5%) | 0.050 / 0.000 (15%) |
| other: medium free elsewhere (madvise) | 0.000 / 0.000 (0%) | 0.002 / 0.002 (1%) | 0.102 / 0.002 (19%) | 0.024 / 0.001 (10%) | 0.043 / 0.002 (13%) |
| response: stored fetch (hits) | 0.002 / 0.000 (2%) | 0.001 / 0.000 (0%) | 0.032 / 0.026 (6%) | 0.000 / 0.000 (0%) | 0.010 / 0.003 (3%) |
| postings: engine (S: prospect/termdict/strata; X: get_mset) | 0.002 / 0.019 (2%) | 0.039 / 0.104 (14%) | 0.096 / 0.147 (18%) | 0.037 / 0.055 (16%) | 0.048 / 0.053 (14%) |
| parse/plan: query | 0.001 / 0.001 (1%) | 0.004 / 0.006 (2%) | 0.004 / 0.001 (1%) | 0.006 / 0.004 (3%) | 0.001 / 0.001 (0%) |
| open: resolve, schema, pool | 0.026 / 0.027 (21%) | 0.054 / 0.022 (20%) | 0.039 / 0.031 (7%) | 0.061 / 0.018 (26%) | 0.045 / 0.034 (13%) |
| response: build and serialize | 0.003 / 0.004 (2%) | 0.005 / 0.005 (2%) | 0.041 / 0.047 (8%) | 0.004 / 0.004 (2%) | 0.014 / 0.018 (4%) |
| response: metrics and access log | 0.001 / 0.001 (1%) | 0.007 / 0.002 (3%) | 0.022 / 0.005 (4%) | 0.004 / 0.001 (2%) | 0.015 / 0.004 (4%) |
| parse: request body | 0.001 / 0.003 (1%) | 0.016 / 0.019 (6%) | 0.011 / 0.017 (2%) | 0.014 / 0.017 (6%) | 0.020 / 0.026 (6%) |
| loop: interrupter wake (other posts, timers) | 0.001 / 0.001 (1%) | 0.003 / 0.002 (1%) | 0.007 / 0.004 (1%) | 0.002 / 0.001 (1%) | 0.005 / 0.001 (1%) |
| http: socket io and parse | 0.081 / 0.023 (65%) | 0.054 / 0.042 (20%) | 0.079 / 0.066 (15%) | 0.055 / 0.037 (23%) | 0.065 / 0.053 (19%) |
| loop: timing calls | 0.002 / 0.023 (1%) | 0.004 / 0.017 (1%) | 0.012 / 0.050 (2%) | 0.004 / 0.023 (2%) | 0.006 / 0.034 (2%) |
| other: exception unwind | 0.000 / 0.022 (0%) | 0.000 / 0.000 (0%) | 0.001 / 0.000 (0%) | 0.000 / 0.000 (0%) | 0.000 / 0.000 (0%) |
| other: malloc/free | 0.000 / 0.004 (0%) | 0.001 / 0.010 (0%) | 0.008 / 0.018 (1%) | 0.001 / 0.009 (0%) | 0.002 / 0.016 (0%) |
| other: view code | 0.000 / 0.011 (0%) | 0.000 / 0.012 (0%) | 0.030 / 0.060 (5%) | 0.000 / 0.011 (0%) | 0.004 / 0.025 (1%) |
| loop: scheduler and the rest | 0.002 / 0.008 (1%) | 0.004 / 0.014 (2%) | 0.014 / 0.028 (3%) | 0.004 / 0.010 (2%) | 0.007 / 0.015 (2%) |
| server CPU per request (under `sample`) | 0.125 / 0.146 | 0.272 / 0.256 | 0.541 / 0.503 | 0.234 / 0.191 | 0.341 / 0.285 |

- The root-record reads, 14-35% of S's samples in p4, are 1-2% (0.003-0.006 ms): the view leaves no hop.
- The largest cost X lacks is now medium frees, a block of 32 KiB or more allocated and freed per request, which
  libmalloc ends with an `madvise` of the freed pages: the two medium-free rows together are 28% of `and`/count, 26%
  of `and`/search, 15% of phrase/count and 28% of phrase/search (0.037-0.141 ms), against X's 1%. Their callers
  (`callers.py`): http_lib's body scratch freed at the connection's idle wait (`serve_connection_body`, 928 of
  and/count's 3,785 samples), http_lib's `AsioResponseWriter` body (212 on and/search), `Request::decode`'s rapidjson
  pool chunk (329 on and/search, 373 on phrase/count) and `MsgPack::to_string`'s buffer in `write_http_response`
  (238 on and/search). Which free pays the `madvise` moves between runs and classes (libmalloc decides per process,
  as in A1), so the class is one cost: removing one site can move its `madvise` to the next.
- Resolve, schema and pool (site E) is +0.008-0.043 ms over X; http socket io and parse +0.012-0.058 ms.
- The engine stays cheaper than X's `get_mset` on every class (0.39-0.91x).

### The class's bound: libmalloc's medium allocator off (t6, job ending d490a3)

`reqcpu.py` as t3, one run per arm: records-view's binary (a7e05f1c5), the head, the head with `MallocMediumZone=0`
(every block libmalloc would place in its medium zone goes to the small or large zone instead: no medium free, no
`madvise` on one; `bin/xapiand-S-3a438929b-nomedium` in the scratch), and X. Per request, view / head / nomed / X:

| Class | client p50: view / head / nomed / x | Response-Time p50 | server CPU ms | wakeups |
|---|---|---|---|---|
| floor | 0.221 / 0.223 / 0.219 / 0.333 | 0.073 / 0.074 / 0.072 / 0.106 | 0.119 / 0.374 / 0.116 / 0.175 | 1.06 / 1.31 / 1.24 / 1.05 |
| term/search | 0.627 / 0.576 / 0.553 / 0.953 | 0.361 / 0.343 / 0.338 / 0.665 | 0.504 / 0.564 / 0.387 / 0.816 | 2.63 / 2.56 / 3.19 / 1.28 |
| term/count | 0.233 / 0.233 / 0.269 / 0.595 | 0.080 / 0.090 / 0.093 / 0.355 | 0.149 / 0.125 / 0.132 / 0.407 | 2.68 / 2.54 / 1.79 / 1.48 |
| and/search | 0.682 / 0.668 / 0.541 / 0.661 | 0.395 / 0.394 / 0.311 / 0.356 | 0.572 / 0.482 / 0.396 / 0.549 | 1.89 / 2.03 / 2.49 / 1.44 |
| and/count | 0.333 / 0.334 / 0.285 / 0.419 | 0.143 / 0.165 / 0.130 / 0.159 | 0.272 / 0.213 / 0.175 / 0.292 | 1.95 / 2.16 / 2.74 / 1.45 |
| or/search | 0.839 / 0.795 / 0.702 / 1.479 | 0.550 / 0.524 / 0.442 / 1.157 | 0.758 / 0.606 / 0.517 / 2.457 | 2.99 / 3.57 / 3.22 / 1.77 |
| or/count | 0.342 / 0.335 / 0.325 / 0.803 | 0.152 / 0.183 / 0.153 / 0.520 | 0.285 / 0.222 / 0.202 / 0.903 | 1.96 / 2.88 / 2.28 / 1.33 |
| phrase/search | 0.377 / 0.422 / 0.410 / 0.403 | 0.179 / 0.216 / 0.182 / 0.190 | 0.312 / 0.288 / 0.260 / 0.277 | 2.29 / 2.44 / 1.44 / 1.71 |
| phrase/count | 0.283 / 0.335 / 0.283 / 0.349 | 0.128 / 0.169 / 0.125 / 0.149 | 0.196 / 0.206 / 0.168 / 0.202 | 2.49 / 2.60 / 2.26 / 1.79 |

- The head and the view's binary agree within the run's noise: master after the view adds no cost.
- With no medium frees, the client p50 of `and` and phrase/count is 15-19% lower than the head's (and/search 0.668
  -> 0.541 ms, and/count 0.334 -> 0.285, phrase/count 0.335 -> 0.283) and server CPU 10-25% lower; phrase/search
  moves 3%. One run: the five rounds of ab/nm are the latency evidence.
- Five rounds of the full harness (ab/nm, below) do not confirm it: with the medium zone off, S is slower.

### ab/nm: the bound over five rounds (jobs ending f77cd3, 3fce5a, c32df4, 6001d1, cbfca8)

`abround.sh` as e2: speed-floor's driver over C-wiki's kept set, 3 runs per arm per round, the head
(`bin/xapiand-S-3a438929b`) and nomed (the same binary under `MallocMediumZone=0`) rotating so each leads in turn, each
against X in the same round; `compare.py ab/nm head nomed wiki`. Per class, median (min-max) over the rounds:

| Class | head S/X | nomed S/X | nomed / head | X A/A |
|---|---|---|---|---|
| p50 and/count | 0.938 (0.761-1.184) | 0.988 (0.874-1.353) | 1.099 (0.900-1.379) | 0.969 (0.928-1.195) |
| p50 and/search | 0.901 (0.771-1.040) | 0.971 (0.880-1.257) | 1.155 (0.933-1.306) | 0.996 (0.901-1.103) |
| p50 phrase/count | 0.999 (0.790-1.309) | 1.279 (0.817-1.542) | 1.296 (0.848-1.467) | 1.015 (0.794-1.240) |
| p50 phrase/search | 0.943 (0.823-1.295) | 1.239 (0.782-1.632) | 1.252 (0.827-1.475) | 1.058 (0.730-1.241) |
| p50 term/count | 0.437 (0.394-0.567) | 0.490 (0.446-0.531) | 1.078 (0.811-1.278) | 0.981 (0.956-1.055) |
| p50 term/search | 0.524 (0.480-0.654) | 0.563 (0.518-0.601) | 1.081 (0.851-1.118) | 1.028 (0.911-1.084) |
| p99 and/count | 0.433 (0.347-0.493) | 0.434 (0.370-0.731) | 1.061 (1.026-1.633) | 0.966 (0.829-1.292) |
| p99 and/search | 0.570 (0.505-0.766) | 0.639 (0.561-0.953) | 1.067 (0.843-1.542) | 0.989 (0.850-1.224) |
| p99 phrase/count | 0.985 (0.699-1.371) | 1.038 (0.822-1.411) | 1.202 (0.593-1.540) | 1.011 (0.697-1.679) |
| p99 phrase/search | 0.819 (0.593-0.964) | 0.851 (0.556-1.086) | 1.072 (0.909-1.345) | 1.106 (0.697-1.175) |

Per round, the geometric mean over the eight p50 classes of nomed over the head is 1.13, 1.27, 1.22, 0.90, 1.18
(`perround.py`); X over X in the same rounds 1.07, 0.87, 1.02, 1.09, 0.99.

- t6's 15-19% p50 drop on `and` and phrase/count is not confirmed: under the harness nomed is 8-30% slower at the
  median on every p50 class and slower in four of five rounds, beyond X's own spread in those rounds.
- The probe is not a clean bound. `MallocMediumZone=0` sends every 32 KiB-8 MiB block to the large zone, which maps
  and unmaps pages per block: it removes the medium free's `madvise` and adds a page-table round trip of its own. t6
  ran one client at a time (`reqcpu.py`); the harness runs the load and every class in one process, and pays more
  there. The class's real price is therefore known only from server CPU under `sample` (p5: 0.037-0.141 ms per
  request), not from latency.
- Verdict: site M is dropped (msg-1's rule). No mechanism shared by four sites goes in on a bound the harness does
  not show.

### ab/c4: change 4, the per-thread body chunk (jobs ending a9225a, 1a9c79, e0d8e2, 4a057d, d790aa)

Change 4 (Xapiand:bd5da21f0, Xapiand:46360a214): every request's rapidjson Document in `search_views.cc` builds in a
64 KiB chunk each thread keeps, removing `Request::decode`'s medium free (329-373 samples in p5). Identity: c4's
binary loads each kept set, then c4 and the head answer it: 0 of 876 C-wiki and 0 of 1290 C-logs responses differ
(jobs ending ccce01, 5e9369). A/B as ab/nm, the head against c4 (`bin/xapiand-S-46360a214`):

| Class | head S/X | c4 S/X | c4 / head | X A/A |
|---|---|---|---|---|
| p50 and/count | 0.983 (0.859-1.188) | 0.900 (0.770-1.304) | 0.925 (0.809-1.422) | 0.953 (0.801-1.067) |
| p50 and/search | 0.998 (0.816-1.072) | 0.819 (0.747-1.299) | 0.979 (0.836-1.474) | 0.896 (0.842-1.081) |
| p50 phrase/count | 1.038 (0.611-1.192) | 0.814 (0.793-1.219) | 0.879 (0.841-1.164) | 1.034 (0.798-1.617) |
| p50 phrase/search | 0.953 (0.595-1.240) | 0.833 (0.759-1.196) | 0.904 (0.774-1.157) | 1.020 (0.791-1.574) |
| p50 term/count | 0.504 (0.397-0.566) | 0.466 (0.392-0.691) | 0.913 (0.752-1.557) | 0.945 (0.853-1.117) |
| p50 term/search | 0.603 (0.479-0.672) | 0.562 (0.481-0.833) | 0.940 (0.808-1.491) | 0.948 (0.850-1.165) |
| p99 and/count | 0.454 (0.358-0.532) | 0.420 (0.376-0.507) | 1.035 (0.883-1.385) | 0.983 (0.801-1.069) |
| p99 and/search | 0.627 (0.550-0.675) | 0.685 (0.502-0.819) | 1.016 (0.915-1.461) | 0.976 (0.788-1.143) |
| p99 phrase/count | 0.825 (0.620-2.135) | 0.923 (0.744-1.037) | 1.072 (0.475-1.224) | 0.981 (0.797-1.322) |
| p99 phrase/search | 0.978 (0.812-1.333) | 0.868 (0.735-0.996) | 0.878 (0.761-1.165) | 0.892 (0.828-1.219) |

Per round, c4 over the head (geometric mean, p50 classes): 0.82, 0.90, 0.85, 1.13, 1.37, c4 leading in rounds 1, 3
and 5; X over X 1.18, 1.08, 1.00, 0.92, 0.94.

- The medians lean 2-12% toward c4 at p50, but rounds 4 and 5 reverse it by 13-37%, with no order effect (c4 led in
  rounds 1, 3 and 5), and every interval holds 1. Not resolved: no latency win.
- Its share of the bound: none can be stated, since ab/nm shows no bound to share.
- Verdict: reverted (Xapiand:a18664ece; `src/` equals master's again). It keeps 64 KiB per reactor thread, and a
  change kept on unmeasured grounds is not kept.
- The instrument: each arm's timed latency phase lasts 0.64-0.86 s per run (`phase_seconds`), so a round's p50 rests on
  under a second of timing; the same head binary reads S/X 0.90-1.00 at p50 `and` in ab/nm and 0.98-1.00 in ab/c4. A
  site worth 0.02-0.05 ms of a 0.3 ms request (7-15%) sits inside that.

### g1-g5: the C-logs agg cells after the view (jobs ending 391e12, fd33e8, fec737, 932d87, 189f61)

`abq.sh` over C-logs' agg subset, three arms in each round, each against X: m0 (Xapiand:7c15611b8, records-view A4's
master), m1 (Xapiand:ef6a1f134, master just before the view: `git diff ef6a1f134 a7e05f1c5 -- src` is the view only),
view (Xapiand:a7e05f1c5). Per class, median (min-max) over five rounds:

| Class | m0 S/X | m1 S/X | view S/X | m1 / m0 | view / m1 | view / m0 | X A/A (view, m0) |
|---|---|---|---|---|---|---|---|
| p50 agg_histogram/search | 0.587 | 0.561 | 0.548 | 0.971 (0.884-1.047) | 1.024 (0.923-1.100) | 0.967 (0.950-0.994) | 1.010 (0.873-1.044) |
| p50 agg_stats/search | 0.754 | 0.752 | 0.778 | 0.987 (0.861-1.083) | 1.018 (0.925-1.161) | 1.004 (0.999-1.024) | 0.980 (0.923-1.104) |
| p50 agg_terms/search | 0.860 | 0.834 | 0.806 | 1.000 (0.881-1.023) | 0.983 (0.945-1.055) | 0.948 (0.929-0.997) | 0.976 (0.913-1.047) |
| p99 agg_histogram/search | 0.569 | 0.523 | 0.463 | 0.929 (0.874-1.081) | 0.952 (0.907-1.129) | 0.952 (0.837-1.026) | 0.824 (0.697-1.185) |
| p99 agg_stats/search | 0.777 | 0.730 | 0.736 | 0.984 (0.948-0.992) | 0.944 (0.905-1.054) | 0.902 (0.888-1.041) | 0.977 (0.763-1.272) |
| p99 agg_terms/search | 0.860 | 0.865 | 0.700 | 1.012 (0.914-1.057) | 0.947 (0.886-1.036) | 0.964 (0.879-1.002) | 0.901 (0.797-0.983) |

- agg_stats/search p99, 10% slower under the view in records-view's A4 (1.02-1.19, every round above 1), is 10%
  faster here on the same two binaries (view / m0 0.902, four of five rounds below 1), and neither step moves it
  beyond X's spread: master's pins (m1 / m0) 0.984, the view (view / m1) 0.944. The cause is neither: A4's reading is
  noise between days, a session's drift that five rotating rounds did not cancel.
- Every arm meets 0.8 on both A2b cells at the median: agg_histogram/search p50 0.55-0.59, agg_stats/search p99
  0.73-0.78.

### Next site, after M

Head's S/X over the ten rounds above (ab/nm and ab/c4, the same binary), median (min-max): p50 and/count 0.953
(0.761-1.188), and/search 0.934 (0.771-1.072), phrase/count 1.005 (0.611-1.309), phrase/search 0.945 (0.595-1.295);
p99 phrase/count 0.905, phrase/search 0.861. The 0.8 target needs a further 15-20% off `and` and phrase. Ranked by
p5's server CPU over X on those classes:

1. Site E, resolve: +0.032 ms on and/count, +0.043 on phrase/count, +0.008-0.011 on the search classes. Within it
   (`esplit.py`, deepest frame) `resolve_index` holds 9-11% of the count classes' busy samples:
   `IndexResolverLRU::resolve_index_endpoints` copies the index's `IndexSettings` (its `vector<IndexSettingsShard>`) out
   of the LRU and builds `Endpoints` from strings (`Endpoint::Endpoint`, `Node::get_node`) on every request; then
   `Endpoint::` 3-5%, `Schema::` and `SchemasLRU` 4-5%, `pass_gates` 2-3%, `normalize_path` 1-2%. Files:
   `src/index_resolver_lru.*` (in indexing-throughput's set), `src/endpoint.*`, `src/manager.cc`
   (`resolve_index_endpoints_impl`).
2. http socket io and parse: +0.012-0.018 ms on those classes, in the http library.
3. Metrics and access log: +0.003-0.017 ms.

Site M stays the largest single cost in server CPU (0.037-0.141 ms), and the harness does not see it; E is the same
size in CPU on the count classes and has no allocator in between. Whether any 7-15% site can be shown under this
harness at all is the instrument question above.

## r3: E1, a recorded index's read from its record

E1 (Xapiand:aa1b7aaae, `src/manager.cc`): `XapiandManager::resolve_index_endpoints_impl` already answered a recorded
index's endpoints from the record and dropped the settings resolver's; a plain read (not writable, no settings, no
create) now returns the record's at once and skips the resolver (p5: `IndexResolverLRU::resolve_index_endpoints`, 5-6.5%
of the count classes' busy samples). Built by job ending 93df47 (`bin/xapiand-S-db49cd393`); the head is Xapiand:3a438929b
as in r2. Identity: e1's binary loads each kept set, then e1 and the head answer it: 0 of 876 C-wiki and 0 of 1290 C-logs
responses differ (jobs ending dd791c, 0ff83d). Every strict job below exited 0 with no CPU speed-limit note.

### ab/e1: five rounds with the longer latency phase (jobs ending f7895e, d86ef0, 5f8648, 54ee0a, d81e7d)

`abroundn.sh 15`: abround's driver with 15 latency runs per arm instead of 3 (the quest's Decisions, 2026-12-23), so each
arm's timed phase is 2.1-2.6 s for S and 4.3-4.8 s for X (was 0.64-0.86 s). The head and e1 each against X, e1 leading in
rounds 1, 3 and 5. Per class, median (min-max) over the five rounds (`compare.py`):

| Class | head S/X | e1 S/X | e1 / head | X A/A |
|---|---|---|---|---|
| p50 and/count | 1.010 (0.840-1.121) | 0.885 (0.823-1.107) | 0.935 (0.824-1.084) | 1.024 (0.958-1.136) |
| p50 and/search | 0.920 (0.832-0.955) | 0.881 (0.720-0.931) | 0.983 (0.820-0.989) | 1.034 (0.919-1.090) |
| p50 phrase/count | 0.970 (0.813-1.240) | 0.788 (0.762-0.880) | 0.973 (0.711-0.991) | 0.963 (0.804-1.107) |
| p50 phrase/search | 0.936 (0.834-1.223) | 0.739 (0.710-0.862) | 0.926 (0.677-0.964) | 0.957 (0.778-1.099) |
| p50 term/count | 0.459 (0.419-0.509) | 0.469 (0.449-0.553) | 1.030 (0.935-1.217) | 1.027 (0.944-1.101) |
| p50 term/search | 0.542 (0.503-0.593) | 0.540 (0.495-0.641) | 1.025 (0.958-1.179) | 1.039 (0.871-1.102) |
| p50 or/count | 0.520 (0.460-0.587) | 0.479 (0.407-0.523) | 0.929 (0.743-1.029) | 0.972 (0.952-1.055) |
| p50 or/search | 0.504 (0.450-0.549) | 0.465 (0.420-0.538) | 0.949 (0.770-1.077) | 1.022 (0.923-1.109) |
| p99 and/count | 0.460 (0.341-0.538) | 0.403 (0.353-0.456) | 0.930 (0.728-1.176) | 0.995 (0.840-1.067) |
| p99 and/search | 0.631 (0.619-0.770) | 0.562 (0.516-0.739) | 0.882 (0.753-1.156) | 1.049 (0.783-1.087) |
| p99 phrase/count | 1.008 (0.873-1.296) | 0.947 (0.591-1.297) | 1.022 (0.845-1.202) | 0.793 (0.731-1.260) |
| p99 phrase/search | 0.995 (0.723-1.949) | 0.806 (0.392-0.883) | 0.811 (0.366-1.156) | 0.998 (0.651-1.149) |
| p99 term/count | 0.495 (0.362-0.600) | 0.422 (0.390-0.598) | 1.010 (0.723-1.173) | 1.029 (0.942-1.076) |
| p99 term/search | 0.393 (0.298-0.842) | 0.385 (0.282-0.560) | 1.102 (0.404-1.247) | 1.006 (0.830-1.267) |
| p99 or/count | 0.183 (0.142-0.233) | 0.211 (0.147-0.256) | 1.081 (0.856-1.098) | 1.135 (0.989-1.199) |
| p99 or/search | 0.134 (0.086-0.191) | 0.123 (0.092-0.136) | 0.968 (0.614-1.071) | 1.084 (0.984-1.237) |

Per round, e1 over the head (geometric mean; `orderread.py`, the drift-corrected column divides by X over X):

| Round (leads) | p50 all: S | X / X | corrected | p50 `and`+phrase: S | X / X | corrected |
|---|---|---|---|---|---|---|
| 1 (e1) | 1.006 | 1.067 | 0.943 | 0.939 | 1.144 | 0.820 |
| 2 (head) | 0.923 | 0.975 | 0.947 | 0.921 | 0.903 | 1.020 |
| 3 (e1) | 0.977 | 0.979 | 0.998 | 0.883 | 1.046 | 0.845 |
| 4 (head) | 0.847 | 0.993 | 0.852 | 0.813 | 0.987 | 0.824 |
| 5 (e1) | 0.955 | 1.038 | 0.921 | 0.966 | 1.068 | 0.904 |

- The longer phase narrows X's per-round A/A at p50 from 0.92-1.18 (ab/c4) to 0.975-1.067.
- e1 leans 5-8% faster at p50 (median 0.955 over all classes, 0.921 on `and` and phrase, all five rounds below 1 there
  in both orders; drift-corrected gmean 0.931), the size p5 predicts. The medians sit inside X's A/A band (0.975-1.067
  over all classes, 0.903-1.144 on `and` and phrase) and the all-class interval holds 1: not resolved. p99 moves with
  the tail's noise (phrase p99 corrected 0.55-1.02).

### t7 and t8: server CPU per request (jobs ending 4a06fd; 922394, 23aea8, 52c2bc, 392bcc, c931aa)

`reqcpu.py` as t3, 20 runs per class. t7 is one run of head, e1 and X; t8 is five rounds of the head, e1 and hb (the
head's binary again, the A/A), the order rotating. t8, per class, median (min-max) over the five rounds (`t8read.py`):

| Class | head CPU ms | e1 CPU ms | e1 / head | hb / head (A/A) | client p50 e1 / head |
|---|---|---|---|---|---|
| floor | 0.125 | 0.130 | 0.977 (0.386-3.517) | 1.160 (0.406-3.485) | 1.054 (0.981-1.191) |
| term/search | 0.520 | 0.499 | 1.033 (0.688-2.074) | 1.118 (0.661-3.371) | 1.022 (0.940-1.207) |
| term/count | 0.164 | 0.140 | 1.024 (0.681-1.596) | 1.064 (0.698-2.321) | 0.992 (0.890-1.167) |
| and/search | 0.502 | 0.400 | 0.945 (0.637-2.138) | 0.839 (0.652-1.788) | 0.947 (0.797-1.443) |
| and/count | 0.228 | 0.221 | 0.928 (0.833-1.885) | 1.137 (0.801-2.203) | 0.941 (0.793-1.505) |
| or/search | 0.686 | 0.704 | 0.933 (0.717-2.176) | 0.919 (0.584-2.158) | 1.020 (0.934-1.250) |
| or/count | 0.223 | 0.214 | 0.973 (0.826-1.467) | 0.962 (0.857-2.666) | 1.038 (0.844-1.168) |
| phrase/search | 0.303 | 0.302 | 0.867 (0.734-1.814) | 1.062 (0.620-1.934) | 0.956 (0.723-1.201) |
| phrase/count | 0.226 | 0.200 | 1.030 (0.740-1.696) | 1.080 (0.791-1.686) | 1.027 (0.719-1.403) |

Per round, geometric mean over the eight classes, e1 / head: 1.839, 0.972, 0.995, 0.795, 0.775; hb / head 1.028, 1.141,
2.214, 0.888, 0.728.

- The head against itself spans 0.73-2.21 a round: process CPU over a 20-run block is no instrument for a 5% site. t7's
  one run (e1 / head 0.90-1.40 per class; the head's floor 0.151 ms there, 0.374 in t6) says the same.
- Verdict: E1 resolves no win in latency or server CPU; reverted (Xapiand:eafa425e7, `src/` equals Xapiand:3a438929b's).
  Its test (a read of a recorded index loads no settings) stays parked in the quest's scratch,
  `e1/test_node-recorded-read.patch`.

### What is left

Site E in p5, by deepest named frame (`esplit.py`), share of S's busy samples on and/count, phrase/count, and/search,
phrase/search: all of E 21.8%, 27.6%, 8.7%, 14.4%; `resolve_index` 8.9%, 10.8%, 1.9%, 5.0% (E1 took 5-6.5 points of it
on the count classes); `Endpoint::` 3.2%, 5.1%, 1.5%, 2.5%; `Schema::` and `SchemasLRU` 4.3%, 4.6%, 1.9%, 2.4%;
`pass_gates` 1.9%, 2.9%, 1.0%, 1.8%; `normalize_path` 1.4%, 1.9%, 0.4%, 0.9%. Outside E: http socket io and parse
(+0.012-0.018 ms over X, the http library) and metrics and the access log (+0.003-0.017 ms).

- Every single site left is smaller than E1, which five rounds of the longer phase could not resolve. Taken as one,
  E is 22-28% of the count classes' samples and 9-14% of the search classes': the size the 0.8 target still needs
  (`and` 10-20%, phrase p99 5-20% over five rounds at the head).
- One change at a time (D198) cannot show any of them under this harness; site E built whole (E1, the request's own
  Endpoint parse, the schema lookup, pass_gates) and measured as one A/B can. That reads D198's unit as the site,
  the lead's call.

### Site E whole: the parse, the resolver's endpoints, one parse per name

Built as one change (the quest's Decisions, 2026-12-23, option a), one commit per piece:

- E2 (Xapiand:472edd54c, `src/endpoint.cc`): under a plain data directory (absolute, slashed, no empty or dotted name)
  a relative index name normalizes alone, which is what cwd followed by it normalizes to unless it climbs out of
  itself; then, and for an absolute name, the old concatenate-and-normalize decides. A segment is checked for a UUID
  before it is copied. `Endpoint::normal` builds the endpoint of a path already in normal form without parsing it.
  Test: test_a_relative_path_parses_as_its_absolute_spelling (tests/test_endpoint.cc; five directory spellings,
  partitioned or not, climbing names included).
- E3 (Xapiand:c34657904, `src/index_resolver_lru.cc`, `src/manager.cc`): the resolver sets each shard's endpoint with
  `Endpoint::normal` instead of parsing it once per replica, and reads each replica's node as it walks them
  (`resolve_nodes`, its only caller gone, is removed). Tests: test_a_read_names_the_shards_its_paths_parse_to,
  test_a_read_follows_a_shard_count_change (tests/test_node.cc).
- E4 (Xapiand:286304f5f, `src/server/search_views.cc`, `src/database/wide_search.*`): a request's names are parsed once
  and the endpoints go to `pass_gates`, the per-name resolve and `wide_search::resolve`; each parsed them again.
- E1 is not in site E. `Server::shards` answers `closed` on a node that is its own root, so a closed cluster of one
  (the bench's node, test_node's) records no shards and never takes E1's branch: its parked test failed in the
  worktree on exactly that, and p5 shows `Server::shards` with no callee. ab/e1's 5-8% lean was noise.
- The schema lookup gets no piece: on a cache hit it is one `Schema::check` of the cached schema (p5 0.7%) and two LRU
  lookups, and the check's foreign-URI output is needed each time; dropping it needs a memo per cached schema.

Identity (jobs ending d7ca18, 190ad1): E and the head answer C-wiki's kept set alike, 0 of 876 responses differ, and
C-logs', 0 of 1290. The worktree's test_node passes whole (3556 checks).

Profile p6 (job ending b82942, `profclass.sh` as p5 but under `light`, head and E, 8 s per class). Share of S's busy
samples, inclusive, head then E:

| Frame | and/count | phrase/count | and/search | phrase/search |
|---|---|---|---|---|
| `Endpoint::Endpoint` | 1.7% -> 1.0% | 1.0% -> 0.5% | 1.2% -> 0.7% | 1.0% -> 0.5% |
| `IndexResolverLRU::resolve_index_endpoints` | 1.3% -> 0.4% | 1.0% -> 0.4% | 0.6% -> 0.5% | 0.8% -> 0.5% |
| `pass_gates` | 2.1% -> 0.8% | 1.0% -> 0.5% | 1.6% -> 0.7% | 1.2% -> 0.6% |
| all of site E (`esplit.py`) | 11.8% -> 8.8% | 7.5% -> 6.1% | 7.2% -> 7.2% | 7.4% -> 7.6% |

- The parse's share halves on every class and the resolver's drops by a third to two thirds; site E as a whole drops
  1.4-3 points on the count classes and none on the search classes, where the schema lookup and the record reads
  stay. A light profile shares its cores, so its absolute shares sit below p5's strict ones (site E 22-28% there on
  the count classes); the head and E ran in the same job.
- Expected effect: 1-3% of server time on the count classes. That is smaller than E1's predicted 5-6.5% and well
  inside the harness's A/A band (X/X 0.975-1.067 per round at the longer phase): the A/B below most likely resolves
  nothing, which would make site E the second loser in a row (change 4's site M the first).

### ab/e: site E whole over five rounds (jobs ending 7c8af4, 3771a1, f5006a, ad1ae1, 2160d2)

`abroundn.sh 15` as ab/e1; the head (`bin/xapiand-S-3a438929b`) and E (`bin/xapiand-S-286304f5f`) each against X, E
leading rounds 1, 3 and 5. Every job exited 0 with no CPU speed-limit note. The suite at E (job ending b018a3) passed.
Per class, median (min-max) over the five rounds (`compare.py ab/e head e wiki`):

| Class | head S ms | E S ms | X ms | head S/X | E S/X | E / head | X A/A |
|---|---|---|---|---|---|---|---|
| p50 and/count | 0.367 | 0.367 | 0.345 | 1.098 (0.889-1.190) | 1.081 (0.925-1.194) | 1.022 (0.951-1.098) | 0.952 (0.806-1.196) |
| p50 and/search | 0.575 | 0.554 | 0.551 | 1.019 (0.816-1.135) | 0.982 (0.821-1.042) | 0.981 (0.896-1.095) | 0.963 (0.822-1.099) |
| p50 phrase/count | 0.347 | 0.365 | 0.319 | 1.056 (0.919-1.874) | 1.200 (0.966-1.446) | 1.140 (0.679-1.454) | 0.942 (0.799-1.082) |
| p50 phrase/search | 0.381 | 0.422 | 0.368 | 1.027 (0.915-1.892) | 1.141 (0.977-1.458) | 1.136 (0.663-1.550) | 0.939 (0.823-1.066) |
| p50 term/count | 0.311 | 0.286 | 0.575 | 0.569 (0.403-0.578) | 0.491 (0.421-0.578) | 0.944 (0.819-1.203) | 0.980 (0.826-1.190) |
| p50 term/search | 0.602 | 0.568 | 0.979 | 0.630 (0.463-0.653) | 0.571 (0.500-0.655) | 0.974 (0.827-1.183) | 1.020 (0.857-1.197) |
| p50 or/count | 0.413 | 0.390 | 0.785 | 0.521 (0.469-0.599) | 0.518 (0.453-0.625) | 0.938 (0.916-1.249) | 0.993 (0.922-1.066) |
| p50 or/search | 0.770 | 0.745 | 1.480 | 0.497 (0.466-0.603) | 0.522 (0.450-0.632) | 0.945 (0.901-1.215) | 0.986 (0.921-1.115) |
| p99 and/count | 0.729 | 0.628 | 1.520 | 0.491 (0.354-0.579) | 0.428 (0.398-0.469) | 0.852 (0.774-1.132) | 0.987 (0.871-1.129) |
| p99 and/search | 1.750 | 1.640 | 2.360 | 0.780 (0.540-0.891) | 0.693 (0.595-0.841) | 0.936 (0.921-1.152) | 0.976 (0.933-1.129) |
| p99 phrase/count | 0.644 | 0.509 | 0.570 | 0.944 (0.732-1.563) | 0.929 (0.781-1.515) | 0.929 (0.546-1.774) | 1.050 (0.925-1.561) |
| p99 phrase/search | 0.944 | 0.883 | 0.851 | 1.116 (0.849-2.010) | 1.072 (0.906-1.272) | 0.808 (0.463-1.448) | 0.975 (0.873-1.301) |
| p99 term/count | 0.467 | 0.412 | 0.934 | 0.488 (0.392-0.549) | 0.457 (0.386-0.487) | 0.926 (0.770-0.985) | 1.063 (0.888-1.323) |
| p99 term/search | 0.998 | 0.822 | 2.250 | 0.414 (0.294-0.460) | 0.374 (0.308-0.383) | 0.813 (0.779-1.080) | 1.072 (0.859-1.183) |
| p99 or/count | 0.677 | 0.701 | 3.610 | 0.202 (0.175-0.253) | 0.153 (0.145-0.276) | 0.911 (0.835-1.314) | 0.942 (0.834-1.028) |
| p99 or/search | 1.840 | 1.410 | 10.900 | 0.175 (0.107-0.180) | 0.116 (0.091-0.172) | 0.893 (0.657-1.334) | 0.904 (0.855-1.180) |

Per round, E over the head (geometric mean; `orderread.py ab/e head e wiki e,head,e,head,e`, the corrected column
divides by X over X):

| Round (leads) | p50 all: S / X/X / corrected | p50 `and`+phrase | p99 all | p99 phrase |
|---|---|---|---|---|
| 1 (E) | 0.861 / 1.172 / 0.735 | 0.792 / 1.220 / 0.649 | 0.809 / 1.103 / 0.734 | 0.503 / 1.005 / 0.500 |
| 2 (head) | 0.983 / 1.042 / 0.943 | 1.012 / 0.997 / 1.015 | 0.818 / 1.046 / 0.781 | 0.751 / 0.912 / 0.823 |
| 3 (E) | 1.048 / 0.973 / 1.077 | 1.106 / 0.972 / 1.138 | 0.865 / 0.900 / 0.961 | 0.867 / 0.734 / 1.180 |
| 4 (head) | 0.958 / 1.055 / 0.908 | 1.048 / 1.122 / 0.934 | 0.893 / 1.025 / 0.871 | 1.036 / 1.044 / 0.992 |
| 5 (E) | 1.247 / 0.920 / 1.355 | 1.283 / 0.966 / 1.329 | 1.231 / 0.883 / 1.395 | 1.520 / 0.945 / 1.608 |
| gmean, corrected | 0.983 (0.735-1.355) | 0.986 (0.649-1.329) | 0.923 (0.734-1.395) | 0.950 (0.500-1.608) |

- E over the head straddles 1.0 on every class but p99 term/count (0.926, 0.770-0.985), one of sixteen cells, which
  already meets 0.8 at the head (S/X 0.488). On the classes A3 still misses E reads slower or flat: p50 and/count
  1.022, phrase/count 1.140, phrase/search 1.136. Order explains none of it: the corrected gmean is 0.98-0.99 at p50
  with rounds 1 and 5 (both led by E) at opposite ends.
- Verdict: no resolved win; site E is the second loser in a row (site M the first), counted by site (D198's
  third-loser rule). Reverted at Xapiand:ecac0a647 except the resolver's node walk, kept as a simplification with
  identity unchanged (journal, "Rulings I made"): `resolve_nodes` built a vector of vectors only for its one caller
  to walk; the caller now reads each name's node as it walks the shard. Endpoint::normal, the relative-name parse and
  the parse-once go; tests/test_endpoint.cc returns to the head's.

## r4: where a ~0.35 ms request's time goes, per stage, against X

Arms: the A/B's head arm (`bin/xapiand-S-3a438929b`; the branch head Xapiand:ecac0a647 differs from it only by the kept
node walk) and X, C-wiki 50k, the harness's own client (http.client, keep-alive, concurrency 1). Two strict jobs, both
exit 0 with no CPU speed-limit note:

- t9 (job 261223-103148-7d7e5b, `reqstage.sh`/`reqstage.py`): each arm loaded once, then the kept set run S, X, X, S
  (passes a and b), 30 runs per query. Per request: the client's wall split into send, wait and read, the client
  thread's own CPU, the server's Response-Time (the `Request`'s construction to the status line: resolve, open,
  search, response built and serialized) and Operation-Time (open, body and query parse, search, hits built); per class
  block, the server process's CPU (`proc_pid_rusage`). Read with `r4read.py t9 CLASS...`.
- p7 (job 261223-103155-eabaaa, `profclass.sh` as p5): macOS `sample` at 1 ms for 8 s per class; `phases2.py`'s
  buckets grouped into the request's stages by `r4phases.py p7 head x CLASS...`.

### Wall per request (t9, mean of passes a and b, ms, S / X)

| Stage | floor | and/count | phrase/count | phrase/search | and/search | term/count |
|---|---|---|---|---|---|---|
| client p50 | 0.268 / 0.260 | 0.340 / 0.371 | 0.355 / 0.340 | 0.400 / 0.385 | 0.604 / 0.611 | 0.300 / 0.555 |
| client mean | 0.273 / 0.268 | 0.352 / 0.432 | 0.368 / 0.345 | 0.436 / 0.412 | 0.633 / 0.681 | 0.323 / 0.550 |
| the driver's own CPU (build, send, parse the reply) | 0.155 / 0.148 | 0.172 / 0.185 | 0.175 / 0.169 | 0.177 / 0.170 | 0.191 / 0.191 | 0.181 / 0.181 |
| outside the server's window (loopback, wakes, read and header parse, write) | 0.029 / 0.033 | 0.032 / 0.041 | 0.044 / 0.031 | 0.058 / 0.034 | 0.084 / 0.085 | 0.043 / 0.053 |
| server window: routing and resolve, serialize (Response-Time - Operation-Time) | 0.090 / 0.088 | 0.040 / 0.047 | 0.038 / 0.044 | 0.046 / 0.055 | 0.067 / 0.066 | 0.041 / 0.039 |
| server window: open, parse, search, hits (Operation-Time) | - | 0.108 / 0.160 | 0.112 / 0.102 | 0.155 / 0.154 | 0.293 / 0.340 | 0.058 / 0.278 |
| server CPU per request, unsampled (whole process) | 0.135 / 0.143 | 0.203 / 0.267 | 0.206 / 0.196 | 0.266 / 0.262 | 0.429 / 0.490 | 0.160 / 0.384 |

The floor is the harness's GET of a missing id (its server window is all routing and the not-found answer). X's
and/count pass a ran slow (client mean 0.513 against 0.350 in pass b); its other classes agree across passes within
0.05 ms.

### Server CPU per request by stage (p7, under `sample`, ms, S / X)

| Stage | floor | and/count | and/search | phrase/count | phrase/search |
|---|---|---|---|---|---|
| accept, read and HTTP parse, write | 0.093 / 0.025 | 0.060 / 0.037 | 0.105 / 0.062 | 0.065 / 0.034 | 0.078 / 0.036 |
| routing and resolve (records, resolver, schema, pool) | 0.021 / 0.025 | 0.069 / 0.021 | 0.045 / 0.031 | 0.061 / 0.024 | 0.057 / 0.043 |
| parse (request body, query) | 0.002 / 0.005 | 0.026 / 0.026 | 0.027 / 0.024 | 0.021 / 0.027 | 0.023 / 0.036 |
| query (engine: postings, collect) | 0.002 / 0.025 | 0.048 / 0.073 | 0.113 / 0.128 | 0.070 / 0.051 | 0.090 / 0.037 |
| hits' stored fetch | 0.002 / 0.000 | 0.001 / 0.000 | 0.036 / 0.020 | 0.001 / 0.000 | 0.010 / 0.002 |
| serialize, metrics and access log | 0.004 / 0.007 | 0.014 / 0.006 | 0.064 / 0.054 | 0.015 / 0.005 | 0.029 / 0.015 |
| loop, allocator and the rest | 0.006 / 0.068 | 0.022 / 0.080 | 0.101 / 0.146 | 0.017 / 0.055 | 0.052 / 0.095 |
| server CPU per request (under `sample`) | 0.130 / 0.154 | 0.240 / 0.243 | 0.490 / 0.466 | 0.249 / 0.197 | 0.339 / 0.263 |

p5 (same binaries and method, job ending 4cf485) against p7, S's cells that move by more than 0.03 ms: and/count's
http stage 0.128 -> 0.060 (which free pays libmalloc's `madvise` moves between runs, r2), and/search's loop row 0.174
-> 0.101, the engine on phrase/count 0.037 -> 0.070 and phrase/search 0.048 -> 0.090. Routing and resolve holds within
0.011 ms on every class (and/count 0.058-0.069, phrase/count 0.061-0.066).

### What 0.8 needs

- Half of every fast class's client time is the driver's own Python CPU, the same in both arms: 0.172-0.177 ms of
  0.352-0.436 on `and`/count and phrase, 0.155 of the floor's 0.273. Loopback and the server's work outside its window
  add 0.03-0.06 ms. What Xapiand's request path can still move is the rest: 0.180 ms on and/count, 0.193 on
  phrase/count, 0.259 on phrase/search.
- The target, from ab/e's head medians (the A3 instrument): and/count 0.367 against 0.8 x 0.345 = 0.276, a cut of
  0.091 ms; phrase/count 0.347 against 0.255, 0.092 ms; phrase/search 0.381 against 0.294, 0.087 ms. That is 51%, 48%
  and 34% of the movable part, and 61%, 61% and 44% of S's whole server window (0.148, 0.150, 0.200 ms).
- phrase/count's target, 0.255 ms, is below the floor at the same client: a GET of a missing id costs 0.268 ms on S and
  0.260 on X. and/count's, 0.276, is 3% above it. Meeting 0.8 on these classes means a full query answered in about
  the time either server takes to answer that a document does not exist.
- In server CPU S already matches X on and/count (0.240 / 0.243 under `sample`, 0.203 / 0.267 unsampled) and is 1.05x on
  phrase/count unsampled. The largest single stage S spends on these classes is routing and resolve: 0.058-0.069 ms
  under `sample` on and/count (p5, p7; 21-29%), 0.061-0.066 on phrase/count; scaled by t9's unsampled CPU, 0.043-0.058
  and 0.050-0.058 ms. The engine on phrase/count reads 0.037-0.070 across p5 and p7, the http stage 0.060-0.128 on
  and/count, both moving between runs. Removed whole, routing and resolve is about half of the 0.091 ms cut; brought to
  X's own cost (X spends 0.018-0.024 there) it frees 0.036-0.048 ms. The engine against X's: +0.019 at most on
  phrase/count (p7), -0.018 in p5. The http stage, in the http library: +0.023-0.086 over X on and/count, +0.030-0.031
  on phrase/count.
- The server's CPU per request exceeds its wall on the request's path (and/count 0.203 ms of CPU against a 0.148 ms
  window plus 0.032 outside it): the access log, metrics, teardown and other threads run beside or after the reply.
  A CPU cut is therefore an upper bound on the client-time cut it buys.

### Answer: no single site in Xapiand's request path can reach 0.8 on these classes

The largest stage, routing and resolve, is 0.043-0.058 ms unsampled on and/count against a 0.091 ms cut: removed
entirely it reaches S/X (0.367 - 0.058) / 0.345 = 0.90 at best, not 0.8; brought to X's cost (0.036-0.048 freed),
0.92-0.96. phrase/count needs 0.092 ms against 0.050-0.058 there: (0.347 - 0.058) / 0.319 = 0.91 at zero. Every other
stage is smaller or moves between profiles by more than its excess over X. Even S's whole excess over X on every stage
combined is several sites in three components (routing and resolve in Xapiand, the http library's stage, the engine on
phrase, plus serialize and the log): 0.06-0.14 ms of CPU on and/count, 0.08-0.11 on phrase/count. Taken whole it would
bring S/X to 0.66-0.86 and 0.75-0.85, only if every CPU microsecond were on the reply's path, which t9 shows it is not.
The 0.8 target on and/count and phrase at this client asks a full query to cost about what a missing-id GET costs, the
floor of both servers; half of every such request is the driver's own Python CPU, which neither server can move.

## r5: A3 with a C client (D224)

D224 times A3's latency phase with a C client, so the driver's own Python CPU (0.15-0.19 ms a request, r4) no longer
sits in both arms; the server's costs outside its timed window (loopback, wakes, socket reads and writes) stay in.
The instrument is `harness/latency/` (its README): `latclient.c` replays the latency phase's requests over one
keep-alive HTTP/1.1 connection at concurrency 1 and times each with `CLOCK_MONOTONIC` from the first byte written to
the last body byte read; `floor_c.py` runs speed-floor's driver unchanged except `loadtest.latency_phase`, whose
requests the harness still builds (warm-up pass, client floor, then each query's runs with its range draws) and whose
statistics are the harness's own functions, so `closing_floor.py report` reads the rounds as before. The index phase
and the gate's other phases stay on the driver.

Arms: master (Xapiand:c1c18c6da, `bin/xapiand-S-c1c18c6da`), the head (Xapiand:6e4ad7839, `bin/xapiand-S-6e4ad7839`:
master's `src/` plus the resolver's node walk) and X, C-wiki 50k and C-logs 200k, the kept query sets, `--runs 3`.
Each strict round runs master, head and the head again (`aa`, the A/A), each against its own X run, names rotated;
the exclusive final runs master and head once. Jobs: the journal's Evidence, rows "r5".

### Identity: the C client sends what the driver sends and reads what it reads

`idcheck.py` (jobs ending adff3e C-wiki, 968395 C-logs) records the plan's requests through a capture server as the
harness's `Client` sends them and as latclient sends them (equal byte for byte, request by request), then has S and X
answer the plan through both clients (status and body equal per request, timing keys dropped as idcheck.sh does). The
worktree smoke under `quiet light` (not evidence) on C-wiki: 976 requests, 0 byte streams differ; S and X 684
responses each (584 2xx; the floor's GETs answer 404), 0 differ.

### Per stage with the C client (job ending 8d9d35)

`stage.sh` as t9: the head (`bin/xapiand-S-6e4ad7839`) and X, each loaded once, the kept set run S, X, X, S (passes a
and b), 20 runs per query, each pass timed through latclient (`stage-*.json`) and through the driver's client beside it
(`reqstage-*.json`). Mean of passes a and b, ms per request, S / X; "outside" is the client's wall less its own CPU
and the server's Response-Time (loopback, wakes, socket reads and writes, the server's work outside its window).

| Stage (latclient) | floor | term/count | and/count | and/search | phrase/count | phrase/search |
|---|---|---|---|---|---|---|
| client p50 | 0.128 / 0.129 | 0.110 / 0.366 | 0.179 / 0.193 | 0.395 / 0.390 | 0.201 / 0.180 | 0.272 / 0.229 |
| client mean | 0.133 / 0.144 | 0.117 / 0.354 | 0.188 / 0.245 | 0.445 / 0.468 | 0.209 / 0.187 | 0.317 / 0.260 |
| client CPU (latclient's thread) | 0.015 / 0.017 | 0.015 / 0.019 | 0.016 / 0.019 | 0.023 / 0.026 | 0.018 / 0.018 | 0.023 / 0.020 |
| outside the server's window | 0.037 / 0.047 | 0.039 / 0.061 | 0.047 / 0.061 | 0.085 / 0.084 | 0.051 / 0.054 | 0.079 / 0.063 |
| server response (Response-Time) | 0.081 / 0.080 | 0.063 / 0.274 | 0.125 / 0.164 | 0.337 / 0.359 | 0.140 / 0.115 | 0.214 / 0.178 |
| of it, routing, resolve and serialize | - | 0.019 / 0.026 | 0.021 / 0.025 | 0.060 / 0.059 | 0.024 / 0.024 | 0.037 / 0.034 |
| of it, operation (Operation-Time) | - | 0.043 / 0.247 | 0.104 / 0.138 | 0.277 / 0.299 | 0.116 / 0.091 | 0.178 / 0.144 |
| server CPU per request (whole process) | 0.120 / 0.129 | 0.103 / 0.335 | 0.171 / 0.229 | 0.405 / 0.443 | 0.192 / 0.171 | 0.287 / 0.243 |

The driver's client in the same job (send, wait and read split the client's wall):

| Stage (the driver) | floor | term/count | and/count | and/search | phrase/count | phrase/search |
|---|---|---|---|---|---|---|
| client p50 | 0.267 / 0.254 | 0.250 / 0.554 | 0.354 / 0.449 | 0.526 / 0.662 | 0.325 / 0.327 | 0.411 / 0.388 |
| client mean | 0.283 / 0.270 | 0.268 / 0.561 | 0.378 / 0.507 | 0.545 / 0.755 | 0.339 / 0.335 | 0.446 / 0.419 |
| client CPU (the driver's thread) | 0.162 / 0.147 | 0.158 / 0.190 | 0.183 / 0.216 | 0.177 / 0.214 | 0.165 / 0.163 | 0.182 / 0.170 |
| send / wait / read | 0.042, 0.234, 0.006 / 0.040, 0.224, 0.006 | 0.050, 0.212, 0.006 / 0.058, 0.496, 0.007 | 0.058, 0.313, 0.007 / 0.071, 0.428, 0.008 | 0.053, 0.484, 0.008 / 0.065, 0.680, 0.011 | 0.052, 0.281, 0.006 / 0.053, 0.277, 0.006 | 0.058, 0.381, 0.008 / 0.054, 0.358, 0.007 |
| outside the server's window | 0.028 / 0.033 | 0.015 / 0.044 | 0.030 / 0.052 | 0.043 / 0.086 | 0.022 / 0.025 | 0.047 / 0.032 |
| server response (Response-Time) | 0.093 / 0.090 | 0.095 / 0.327 | 0.165 / 0.239 | 0.324 / 0.455 | 0.153 / 0.147 | 0.217 / 0.216 |
| of it, operation (Operation-Time) | - | 0.050 / 0.275 | 0.124 / 0.186 | 0.257 / 0.378 | 0.109 / 0.101 | 0.172 / 0.160 |
| server CPU per request (whole process) | 0.141 / 0.145 | 0.129 / 0.393 | 0.214 / 0.314 | 0.373 / 0.552 | 0.192 / 0.193 | 0.272 / 0.270 |

- latclient's own CPU is 0.015-0.023 ms a request against the driver's 0.158-0.183: the C client removes 0.14-0.17 ms
  of client CPU from every request, in both arms. A missing-id GET (the floor) costs 0.128 ms at latclient on either
  server, of which 0.081 is the server's window.
- At latclient S's whole client time on and/count is below X's (p50 0.179 / 0.193, 1.08x faster; mean 1.30x faster);
  its Operation-Time is 0.104 against X's 0.138 and its server CPU 0.171 against 0.229.
- phrase is where S spends time X does not: S's Operation-Time exceeds X's by 0.025 ms on phrase/count (0.116 / 0.091)
  and 0.034 on phrase/search (0.178 / 0.144), and its server CPU by 0.021 and 0.044. In the driver's passes the same
  excess reads 0.008 and 0.012 ms, so the engine's phrase cost moves between passes by as much as it exceeds X;
  routing, resolve and serialize equal X's on both phrase classes (0.024 / 0.024, 0.037 / 0.034).
- The two passes disagree on one arm's class mean by up to 25% at latclient (S phrase/search 0.282 in pass a, 0.351
  in b) and 55% at the driver (X and/count 0.616 and 0.398).

### A3 before and after with the C client

Five strict rounds per corpus (C-wiki jobs ending 69a8c6, 3c18ba, b8789f, e17860, 2cb311; C-logs master and head
03b8a5, f158d5, 3272fe, 547749, e8bbae, the A/A 233188, 66c0a0, 60511e, b50f45, 952cd7), all exit 0, no CPU
speed-limit note. Per class: the median over the five rounds of each arm's p50 and p99, and of the geometric mean of
each query's fastest run (the harness's mean measure); X pools its 15 runs (one beside each S run). Ratios are the
median of the per-round ratios (S over the X run beside it), the five rounds' range in brackets. The A/A is `aa`
(the head again) over the head, for S and for X: how far identical arms move between runs. Read with
`abread.py` and the quest's `.scratch/xapiand/query-floor-wiki/r5read.py` (`wiki`, `logs`, `stage`); the finals with
speed-floor's `closing_floor.py report` (Xapiand:37f4fec42).

C-wiki, p50 (ms; ratios):

| Class | master | head | X | head/X | head/master | A/A S | A/A X |
|---|---|---|---|---|---|---|---|
| term/count | 0.146 | 0.137 | 0.447 | 0.33 (0.28-0.52) | 0.92 (0.84-1.95) | 0.89 (0.72-1.31) | 1.01 (0.95-1.16) |
| term/search | 0.457 | 0.434 | 0.895 | 0.55 (0.48-0.76) | 0.95 (0.90-1.53) | 0.89 (0.83-1.23) | 1.05 (1.00-1.15) |
| and/count | 0.203 | 0.210 | 0.218 | 0.91 (0.74-1.35) | 1.02 (0.70-1.53) | 0.94 (0.79-1.50) | 1.11 (0.92-1.40) |
| and/search | 0.390 | 0.400 | 0.449 | 0.92 (0.73-1.27) | 1.03 (0.71-1.28) | 0.96 (0.94-1.49) | 1.16 (1.02-1.37) |
| phrase/count | 0.201 | 0.198 | 0.205 | 0.91 (0.68-1.51) | 0.94 (0.84-1.43) | 1.10 (0.77-1.51) | 0.87 (0.72-1.28) |
| phrase/search | 0.251 | 0.251 | 0.259 | 0.90 (0.60-1.40) | 0.97 (0.77-1.29) | 1.01 (0.81-1.63) | 0.89 (0.70-1.22) |
| or/count | 0.227 | 0.231 | 0.635 | 0.32 (0.29-0.48) | 1.04 (0.76-1.48) | 1.04 (0.91-1.62) | 1.02 (0.86-1.30) |
| or/search | 0.607 | 0.653 | 1.413 | 0.42 (0.35-0.55) | 1.08 (0.78-1.33) | 0.95 (0.92-1.52) | 0.97 (0.88-1.47) |

C-wiki, the mean measure (geometric mean of each query's fastest run, ms; ratios):

| Class | master | head | X | head/X | head/master | A/A S | A/A X |
|---|---|---|---|---|---|---|---|
| term/count | 0.138 | 0.129 | 0.384 | 0.37 (0.32-0.60) | 0.92 (0.85-1.92) | 0.89 (0.71-1.29) | 1.06 (0.97-1.24) |
| term/search | 0.423 | 0.404 | 0.839 | 0.53 (0.46-0.74) | 0.96 (0.90-1.60) | 0.88 (0.83-1.26) | 1.05 (0.96-1.18) |
| and/count | 0.189 | 0.196 | 0.222 | 0.90 (0.71-1.30) | 1.04 (0.70-1.52) | 0.94 (0.78-1.51) | 1.12 (0.93-1.48) |
| and/search | 0.343 | 0.367 | 0.388 | 0.94 (0.74-1.25) | 1.07 (0.75-1.39) | 0.95 (0.87-1.46) | 1.10 (0.99-1.39) |
| phrase/count | 0.194 | 0.188 | 0.195 | 0.91 (0.68-1.45) | 0.97 (0.79-1.33) | 1.07 (0.81-1.57) | 0.93 (0.69-1.26) |
| phrase/search | 0.252 | 0.246 | 0.257 | 0.91 (0.67-1.38) | 0.97 (0.80-1.24) | 1.05 (0.85-1.55) | 0.94 (0.72-1.27) |
| or/count | 0.212 | 0.220 | 0.715 | 0.28 (0.24-0.42) | 1.04 (0.74-1.51) | 1.02 (0.88-1.64) | 0.98 (0.93-1.32) |
| or/search | 0.587 | 0.614 | 1.706 | 0.33 (0.28-0.43) | 1.05 (0.79-1.31) | 0.96 (0.95-1.51) | 0.98 (0.91-1.41) |

C-wiki, p99 (ms; ratios):

| Class | master | head | X | head/X | head/master | A/A S | A/A X |
|---|---|---|---|---|---|---|---|
| term/count | 0.209 | 0.239 | 0.853 | 0.29 (0.13-0.38) | 1.03 (0.80-1.70) | 1.16 (0.81-2.89) | 0.99 (0.65-1.55) |
| term/search | 0.654 | 0.642 | 2.427 | 0.31 (0.20-0.41) | 1.07 (0.70-1.59) | 1.20 (0.90-2.03) | 0.99 (0.77-1.24) |
| and/count | 0.424 | 0.400 | 1.394 | 0.30 (0.25-0.39) | 0.83 (0.68-1.51) | 1.09 (0.77-1.50) | 1.04 (0.93-1.20) |
| and/search | 1.379 | 1.317 | 2.275 | 0.56 (0.51-0.73) | 0.96 (0.78-1.17) | 1.02 (0.93-1.45) | 1.02 (0.86-1.24) |
| phrase/count | 0.383 | 0.307 | 0.388 | 0.77 (0.63-1.47) | 0.90 (0.63-1.87) | 1.36 (0.67-2.88) | 0.88 (0.67-1.22) |
| phrase/search | 0.560 | 0.547 | 0.727 | 0.74 (0.59-1.74) | 0.98 (0.91-2.28) | 1.01 (0.47-1.22) | 0.83 (0.70-1.16) |

C-logs, the agg cells (ms; ratios):

| Cell | master | head | X | head/X | head/master | A/A S | A/A X |
|---|---|---|---|---|---|---|---|
| agg_histogram/search p50 | 73.9 | 74.0 | 141.0 | 0.53 (0.50-0.58) | 1.00 (0.96-1.05) | 1.00 (0.87-1.12) | 1.05 (0.91-1.15) |
| agg_histogram/search mean | 75.2 | 74.3 | 139.9 | 0.55 (0.53-0.57) | 1.01 (0.93-1.07) | 1.00 (0.86-1.11) | 1.04 (0.97-1.12) |
| agg_stats/search p50 | 64.3 | 63.3 | 94.2 | 0.67 (0.65-0.77) | 0.97 (0.95-1.06) | 1.01 (0.90-1.03) | 0.98 (0.89-1.11) |
| agg_stats/search mean | 64.4 | 62.8 | 91.5 | 0.67 (0.64-0.72) | 0.96 (0.91-1.05) | 1.01 (0.91-1.05) | 0.98 (0.92-1.14) |
| agg_stats/search p99 | 77.5 | 71.3 | 100.6 | 0.69 (0.62-0.72) | 0.95 (0.85-1.06) | 1.00 (0.81-1.11) | 1.01 (1.00-1.20) |

Every other C-logs cell meets 0.8 at the head's strict median (range_size p99 count 0.67 and search 0.71, one round at
0.81 on count); `abread.py logs` has them all.

The exclusive finals (jobs ending 696471 C-wiki, e7a2fd C-logs; one round, `closing_floor.py report`), head/X with
master/X beside it:

| Cell | head S / X (ms) | head/X | master/X |
|---|---|---|---|
| and/count p50 | 0.171 / 0.217 | 0.788, meets | 0.946 |
| and/search p50 | 0.349 / 0.436 | 0.8005, misses by 0.06% | 1.091 |
| phrase/count p50 | 0.170 / 0.192 | 0.885, misses | 0.938 |
| phrase/search p50 | 0.206 / 0.252 | 0.817, misses | 0.908 |
| phrase/count p99 | 0.403 / 0.349 | 1.155, misses | 0.853 |
| phrase/search p99 | 0.482 / 0.722 | 0.668, meets | 1.529 |
| term and or p50 and p99, and p99 | - | 0.11-0.54, meet | 0.09-0.64 |
| C-logs agg cells | histogram p50 72.4 / 138.9, stats p50 61.4 / 79.7, stats p99 64.5 / 95.0 | 0.52, 0.77, 0.68, meet | 0.53, 0.67, 0.57 |

C-logs' final at the head meets every cell; master's final missed range_size/count and /search p99 (1.06, 1.13),
which the head's strict rounds and final meet (0.67-0.79).

### A3's result with the C client

A3 is not met. Its bar is S at least 1.25x faster than X (0.8x X's time) on every C-wiki class and the C-logs agg
cells, at p50 and p99.

- Met, with margin: term (p50 count 3.0x faster than X, search 1.8x; p99 3.4x and 3.2x), or (p50 3.1x and 2.4x), and
  at p99 (count 3.3x, search 1.8x), every C-logs agg cell (histogram p50 1.9x, stats p50 1.5x, stats p99 1.45x).
- Missed: and and phrase at p50. At the strict median S is 1.10x faster than X on and/count, 1.09x on and/search,
  1.10x on phrase/count and 1.11x on phrase/search, short of 1.25x; the exclusive final gives 1.27x (meets), 1.25x
  (0.8005, misses by 0.06%), 1.13x and 1.22x.
- Open at p99 phrase: the strict median meets (phrase/count 1.30x faster, phrase/search 1.35x) and the final misses on
  phrase/count, 15% slower than X, while phrase/search meets at 1.50x. phrase/count p99's A/A spans 0.67-2.88 a
  round: neither reading decides it.
- The head is not faster than master on any class: head/master medians 0.83-1.08, inside the A/A's own medians
  (0.88-1.36) and ranges (0.47-2.89). The head's `src/` is master's plus the resolver's node walk, so none was
  expected; A3's after arm is master at this instrument.
- The C client moved the and/phrase ratios toward S: at the driver (ab/e's head medians) S was 6% slower than X on
  and/count and 9% slower on phrase/count; at latclient it is 1.10x faster on both. Removing the driver's 0.14-0.17 ms
  of client CPU from both arms did not bring them to 0.8.
- The instrument at latclient resolves about 10% at the five-round median (A/A medians 0.87-1.16 on the and/phrase
  classes, both servers) and 0.7-1.6 per round. The remaining cut, from 0.90-0.92 to 0.8, is 11-13%: and/count 0.025
  ms of the head's 0.210, phrase/count 0.024 of 0.198, phrase/search 0.028 of 0.251, and/search 0.052 of 0.400; 0.8x
  X on and/count (0.174 ms) and phrase/count (0.164) is 0.02-0.03 ms above latclient's floor, a missing-id GET
  (0.145 ms at the rounds' median on S, 0.151 on X).
- Where it could come from: on phrase S's Operation-Time exceeds X's by 0.008-0.034 ms (the per-stage table), the
  same size as the cut and as the passes' own movement. On and/count S is below X in every stage (window 0.125 /
  0.164, outside 0.047 / 0.061, server CPU 0.171 / 0.229): its gap to 0.8 at p50 is the distribution's shape (p50
  1.08x faster, mean 1.30x) and the rounds' spread, not a stage S spends more on than X.

## r6: phrase's Operation-Time, the third site (D198)

The r5 ruling's third site: on phrase S's Operation-Time (open, body and query parse, search, hits) exceeded X's by
0.025-0.034 ms in r5's latclient passes and by 0.008-0.012 ms in the driver's passes of the same job. r6 locates it
before any change.

### p8: both servers up, both clients interleaved (job ending b009c9)

`phrprof.sh`/`phrprof.py` (the quest's scratch; reader `r6read.py`, `r6incl.py`, `r6callers.py`): the head
(`bin/xapiand-S-6e4ad7839`) and X loaded as `stage.sh` does, then both started at once on their own ports, so the arms
and the clients alternate within seconds instead of in passes minutes apart. Phase T, unsampled: 30 rounds; each runs
the four (arm, client) pairs in a rotated order (reversed on odd rounds), each pair the floor, and/count, phrase/count
and phrase/search blocks (each class's queries at 7 range draws, 3 times) on a fresh keep-alive connection. Phase P:
macOS `sample` at 1 ms per arm, client and phrase class, in the order S-C, S-py, X-C, X-py and back, the client running
a fixed count of the class's requests inside the window; busy samples scale by the server's CPU per request.

Phase T, Operation-Time (ms; median over the 30 rounds, S - X within the round, its range in brackets):

| Class | client | S mean | X mean | S - X mean | S p50 | X p50 | S - X p50 |
|---|---|---|---|---|---|---|---|
| and/count | latclient | 0.116 | 0.155 | -0.039 [-0.060, +0.000] | 0.105 | 0.094 | +0.008 [-0.004, +0.035] |
| and/count | driver | 0.144 | 0.162 | -0.016 [-0.053, +0.026] | 0.113 | 0.102 | +0.012 [-0.012, +0.028] |
| phrase/count | latclient | 0.113 | 0.102 | +0.011 [-0.014, +0.029] | 0.107 | 0.098 | +0.009 [-0.016, +0.024] |
| phrase/count | driver | 0.143 | 0.108 | +0.038 [-0.002, +0.078] | 0.112 | 0.105 | +0.007 [-0.010, +0.032] |
| phrase/search | latclient | 0.195 | 0.164 | +0.036 [+0.003, +0.084] | 0.154 | 0.138 | +0.022 [-0.004, +0.052] |
| phrase/search | driver | 0.214 | 0.169 | +0.049 [+0.001, +0.117] | 0.162 | 0.144 | +0.023 [-0.018, +0.082] |

- The excess reproduces at p50 and is the same under both clients: phrase/count +0.009 / +0.007 ms, phrase/search
  +0.022 / +0.023. It is not the client's: r5's split between passes (0.025-0.034 against 0.008-0.012) was the passes'
  own drift, which interleaving removes.
- What does move is S's mean and tail: S's mean exceeds its p50 by 0.006-0.031 ms on phrase/count and 0.041-0.052 on
  phrase/search, X's by 0.004-0.026, and S's mean excess over X reads 0.011 in one client and 0.038 in the other.

Phase P, S's server CPU per request inside Operation-Time (ms, inclusive; latclient's runs / the driver's):

| Function | phrase/count S | phrase/count X | phrase/search S | phrase/search X |
|---|---|---|---|---|
| engine (S: get_mset and prospect's search_task; X: get_mset with Xapian) | 0.035 / 0.063 | 0.047 / 0.085 | 0.062 / 0.077 | 0.057 / 0.078 |
| Request::decoded_body (json_load, the DOM to MsgPack, the DOM freed) | 0.006 / 0.052 | 0.005 / 0.017 | 0.020 / 0.036 | 0.007 / 0.018 |
| of it, the rapidjson document freed (`~GenericDocument`) | 0.000 / 0.034 | 0.000 / 0.001 | 0.013 / 0.022 | 0.001 / 0.002 |
| QueryDSL | 0.007 / 0.019 | 0.003 / 0.012 | 0.014 / 0.019 | 0.004 / 0.012 |
| `madvise` anywhere in the process | 0.000 / 0.048 | 0.000 / 0.000 | 0.055 / 0.093 | 0.000 / 0.000 |

- The engine is not the excess: S's prospect phrase work (term lookups `term_table::info` 0.014-0.030, the scorer's
  `next` 0.005-0.007) costs no more than X's Xapian match.
- The excess is libmalloc's medium-zone `madvise`, which X never pays and S pays in some runs and not others: on
  phrase/count 0.000 ms a request in latclient's runs and 0.048 in the driver's, on phrase/search 0.055 and 0.093.
  Inside Operation-Time its one site is the request body's rapidjson document: `Request::decode` parses every body
  into a `rapidjson::Document` whose pool takes a 64 KiB chunk (rapidjson's default chunk capacity) for a DOM of a
  few hundred bytes, and frees it when the decode returns. That free is medium-sized; when libmalloc's medium zone
  decides to return pages, it pays `madvise` on the request's thread (0.013-0.034 ms a request where it does). The
  rest of S's `madvise` is outside Operation-Time: the search response's MsgPack (`MsgPack::Body::~Body`, 0.023 on
  phrase/search) and http_lib's writer (site M, r2).
- Why it moves between passes: which free pays `madvise` depends on the medium zone's state, which every medium free
  before it moves, so it changes from run to run whatever the client (r2 saw the same move on and/count's http stage).

## Final table on master

Quest `query-floor-table` (A3, 2026-12-24) measures query-floor-wiki's landing on master with r5's instrument
(speed-floor's driver at Xapiand:37f4fec42 over the closing harness Xapiand:ec4e6d937, latclient timing the latency
phase; C-wiki 50k and C-logs 200k, the kept query sets, `--runs 3`; host as in Method).

- Arms: before is the landing's first parent Xapiand:1361d2b00 (`bin/xapiand-S-1361d2b00`, build job ending 75916a);
  after is the landing Xapiand:5507a4064, run as `bin/xapiand-S-908ef1c2a` (built at Xapiand:908ef1c2a by job ending
  5418a6; its `src/`, `CMakeLists.txt` and `cmake/` equal 5507a4064's); X is alpha.11 (cfc2a5b80, sha256 dc1447f7...).
  Before and after differ in `src/` only by the resolver's node walk (`src/index_resolver_lru.*`).
- Identity: C-wiki job 261224-160937-b334f5, 876 responses, 0 differ before -> after. C-logs: job
  261224-185404-64369c, pending at this writing (the first submission, ending 739ce9, did not run: exit 125, its build
  slot moved).
- Strict rounds, all exit 0 with no CPU speed-limit note: C-wiki (before, after and after again as `aa`, each against
  its own X run, names rotated) jobs ending 15c902, dbd435, 683ca2, dc211e, 99dfc1; C-logs before and after c5ee09,
  094045, bef3de, d6b7bb, 96c1a5, its A/A (`aa` against X) 7c9134, 81eb52, cadb31, 0d0d33, e36905. Round 1's first
  C-logs job (ending 311af6) met quiet's CPU speed limit at 72% (exit 124, invalid); c5ee09 is its rerun.
- Exclusive finals, one round each, before and after: C-wiki job ending c4439b, C-logs job ending 024144, read with
  `closing_floor.py report` at Xapiand:37f4fec42.
- Reading: per cell the median over the five rounds of each arm's p50 or p99 and its range; X pools its 15 runs.
  Ratios are the median of the per-round ratios (S over the X run beside it, after over before in the same round), the
  range in brackets; "of X's time" is S's time as a fraction of X's, the D198 bar being 0.8. The A/A is `aa` over
  after (the same binary): how far identical arms move between runs, for S and for X. Readers:
  `harness/latency/abread.py` and the quest's `.scratch/xapiand/query-floor-table/tread.py` and `table.py`.

C-wiki (ms; ratios):

| Cell | before S ms | after S ms | X ms (15 runs) | after vs before | after vs X | at 0.8 X (strict) | final after / X ms | final after vs X; before vs X | A/A S; A/A X |
|---|---|---|---|---|---|---|---|---|---|
| term/count p50 | 0.131 (0.119-0.162) | 0.148 (0.118-0.185) | 0.427 (0.389-0.474) | 15% slower [1.37× faster to 54% slower] | 2.78× faster [3.39× faster to 2.45× faster] | meets (0.360 of X's time) | 0.173 / 0.430 | 2.49× faster (0.402); 3.35× faster (0.298) | 3% slower [1.16× faster to 83% slower]; 7% slower [1.16× faster to 12% slower] |
| term/search p50 | 0.399 (0.368-0.472) | 0.437 (0.369-0.509) | 0.843 (0.776-0.911) | 12% slower [1.25× faster to 38% slower] | 1.94× faster [2.10× faster to 1.72× faster] | meets (0.515 of X's time) | 0.494 / 0.794 | 1.61× faster (0.622); 2.18× faster (0.458) | 4% slower [1.11× faster to 59% slower]; 2% slower [1.11× faster to 7% slower] |
| and/count p50 | 0.227 (0.188-0.267) | 0.209 (0.163-0.273) | 0.203 (0.173-0.224) | 11% slower [1.50× faster to 20% slower] | 5% slower [1.25× faster to 30% slower] | **misses** (1.050 of X's time) | 0.253 / 0.227 | 11% slower (1.115); 20% slower (1.205) | 12% slower [1.14× faster to 57% slower]; 2% slower [1.26× faster to 20% slower] |
| and/search p50 | 0.412 (0.356-0.504) | 0.411 (0.329-0.491) | 0.407 (0.337-0.462) | 13% slower [1.47× faster to 19% slower] | 14% slower [1.24× faster to 22% slower] | **misses** (1.139 of X's time) | 0.443 / 0.445 | equal (0.996); equal (1.000) | 8% slower [1.15× faster to 39% slower]; 14% slower [1.23× faster to 21% slower] |
| phrase/count p50 | 0.252 (0.210-0.260) | 0.214 (0.147-0.250) | 0.186 (0.157-0.211) | 1.20× faster [1.71× faster to 16% slower] | 13% slower [1.09× faster to 40% slower] | **misses** (1.128 of X's time) | 0.254 / 0.288 | 1.13× faster (0.882); 7% slower (1.072) | 8% slower [1.04× faster to 76% slower]; 9% slower [1.20× faster to 21% slower] |
| phrase/search p50 | 0.330 (0.238-0.335) | 0.253 (0.171-0.320) | 0.236 (0.191-0.267) | 1.23× faster [1.96× faster to 24% slower] | 8% slower [1.16× faster to 31% slower] | **misses** (1.085 of X's time) | 0.334 / 0.355 | 1.06× faster (0.941); 6% slower (1.057) | 5% slower [1.06× faster to 99% slower]; 7% slower [1.14× faster to 16% slower] |
| or/count p50 | 0.284 (0.218-0.307) | 0.274 (0.192-0.292) | 0.619 (0.561-0.675) | 1.01× faster [1.48× faster to 26% slower] | 2.17× faster [3.10× faster to 2.00× faster] | meets (0.461 of X's time) | 0.289 / 0.635 | 2.20× faster (0.455); 2.45× faster (0.408) | equal [1.13× faster to 40% slower]; 4% slower [1.11× faster to 8% slower] |
| or/search p50 | 0.686 (0.549-0.726) | 0.634 (0.484-0.707) | 1.393 (1.199-1.462) | 3% slower [1.42× faster to 21% slower] | 1.98× faster [2.62× faster to 1.91× faster] | meets (0.505 of X's time) | 0.708 / 1.362 | 1.92× faster (0.520); 2.13× faster (0.470) | equal [1.10× faster to 42% slower]; 10% slower [1.16× faster to 17% slower] |
| term/count p99 | 0.222 (0.202-1.214) | 0.216 (0.173-0.251) | 0.794 (0.698-0.876) | 1.04× faster [4.84× faster to 11% slower] | 3.24× faster [4.53× faster to 3.05× faster] | meets (0.309 of X's time) | 0.242 / 0.726 | 3.00× faster (0.333); 4.62× faster (0.216) | 7% slower [1.32× faster to 346% slower]; 12% slower [1.14× faster to 25% slower] |
| term/search p99 | 0.655 (0.553-1.267) | 0.618 (0.522-0.730) | 2.273 (2.000-2.351) | 1.10× faster [1.74× faster to 16% slower] | 3.27× faster [4.35× faster to 3.08× faster] | meets (0.306 of X's time) | 0.650 / 2.236 | 3.44× faster (0.291); 4.26× faster (0.235) | 4% slower [1.12× faster to 316% slower]; 1.01× faster [1.10× faster to 13% slower] |
| and/count p99 | 0.484 (0.419-1.066) | 0.413 (0.312-0.472) | 1.371 (1.202-1.474) | 1.55× faster [2.95× faster to 1.01× faster] | 3.00× faster [4.50× faster to 2.86× faster] | meets (0.333 of X's time) | 0.493 / 1.294 | 2.62× faster (0.381); 3.47× faster (0.288) | 11% slower [1.05× faster to 137% slower]; 6% slower [1.16× faster to 16% slower] |
| and/search p99 | 1.358 (1.296-2.283) | 1.225 (1.096-1.404) | 2.169 (1.800-2.290) | 1.11× faster [1.63× faster to 1% slower] | 1.63× faster [1.81× faster to 1.52× faster] | meets (0.615 of X's time) | 1.451 / 2.035 | 1.40× faster (0.713); 1.05× faster (0.951) | 3% slower [1.04× faster to 50% slower]; 4% slower [1.27× faster to 23% slower] |
| phrase/count p99 | 0.443 (0.385-1.170) | 0.446 (0.299-0.481) | 0.347 (0.281-0.740) | 1.07× faster [2.62× faster to 15% slower] | 40% slower [1.16× faster to 66% slower] | **misses** (1.398 of X's time) | 0.448 / 0.637 | 1.42× faster (0.703); 1.01× faster (0.988) | 1% slower [1.31× faster to 211% slower]; 16% slower [1.02× faster to 163% slower] |
| phrase/search p99 | 0.676 (0.531-1.805) | 0.577 (0.484-0.646) | 0.686 (0.595-0.749) | 1.26× faster [2.95× faster to 8% slower] | 1.15× faster [1.36× faster to 1.07× faster] | **misses** (0.870 of X's time) | 0.593 / 1.066 | 1.80× faster (0.556); 1.32× faster (0.759) | 7% slower [1.06× faster to 220% slower]; 4% slower [1.05× faster to 14% slower] |
| or/count p99 | 0.568 (0.438-1.278) | 0.528 (0.414-0.588) | 3.585 (3.054-3.800) | 1.23× faster [2.17× faster to 21% slower] | 5.93× faster [8.85× faster to 5.34× faster] | meets (0.169 of X's time) | 0.531 / 3.445 | 6.49× faster (0.154); 6.98× faster (0.143) | 2% slower [1.12× faster to 81% slower]; 16% slower [1.23× faster to 20% slower] |
| or/search p99 | 1.170 (0.960-2.624) | 1.141 (1.017-1.224) | 11.3 (9.4-13.0) | 1.15× faster [2.14× faster to 19% slower] | 9.38× faster [10.73× faster to 8.18× faster] | meets (0.107 of X's time) | 1.281 / 10.866 | 8.48× faster (0.118); 6.53× faster (0.153) | 4% slower [1.14× faster to 133% slower]; 10% slower [1.19× faster to 24% slower] |

C-logs, the agg cells (ms; ratios):

| Cell | before S ms | after S ms | X ms (15 runs) | after vs before | after vs X | at 0.8 X (strict) | final after / X ms | final after vs X; before vs X | A/A S; A/A X |
|---|---|---|---|---|---|---|---|---|---|
| agg_histogram/search p50 | 71.3 (69.8-73.5) | 73.8 (63.5-76.0) | 135.6 (122.4-150.0) | 3% slower [1.16× faster to 7% slower] | 1.71× faster [2.33× faster to 1.66× faster] | meets (0.586 of X's time) | 65.8 / 144.6 | 2.20× faster (0.455); 1.81× faster (0.553) | 1.03× faster [1.07× faster to 13% slower]; 16% slower [1.11× faster to 19% slower] |
| agg_stats/search p50 | 62.5 (60.2-63.1) | 62.7 (59.8-64.5) | 93.9 (77.1-98.5) | equal [1.02× faster to 3% slower] | 1.31× faster [1.53× faster to 1.26× faster] | meets (0.765 of X's time) | 56.6 / 81.8 | 1.44× faster (0.692); 1.66× faster (0.604) | 1.04× faster [1.08× faster to 5% slower]; 9% slower [1.03× faster to 20% slower] |
| agg_terms/search p50 | 79.8 (73.2-82.4) | 78.6 (77.1-82.9) | 105.2 (92.8-116.9) | 1.03× faster [1.06× faster to 13% slower] | 1.22× faster [1.41× faster to 1.20× faster] | **misses** (0.819 of X's time) | 71.8 / 96.7 | 1.35× faster (0.743); 1.33× faster (0.752) | 5% slower [2% slower to 7% slower]; 3% slower [1.05× faster to 26% slower] |
| agg_histogram/search p99 | 76.4 (75.5-88.5) | 81.8 (73.3-85.6) | 159.4 (144.7-232.2) | 1.03× faster [1.08× faster to 13% slower] | 2.09× faster [2.84× faster to 1.79× faster] | meets (0.478 of X's time) | 76.4 / 187.2 | 2.45× faster (0.408); 1.83× faster (0.547) | 1.04× faster [1.12× faster to 6% slower]; 1.05× faster [1.36× faster to 42% slower] |
| agg_stats/search p99 | 76.2 (69.4-93.0) | 76.9 (66.5-125.5) | 99.4 (90.1-133.4) | 1% slower [1.17× faster to 35% slower] | 1.25× faster [1.66× faster to 32% slower] | **misses** (0.801 of X's time) | 65.0 / 96.7 | 1.49× faster (0.672); 1.83× faster (0.546) | 1.03× faster [1.78× faster to 7% slower]; 6% slower [1.10× faster to 39% slower] |
| agg_terms/search p99 | 86.7 (86.3-102.1) | 86.5 (85.6-114.0) | 120.2 (109.2-130.1) | 1.01× faster [1.09× faster to 12% slower] | 1.32× faster [1.51× faster to 1.02× faster] | meets (0.756 of X's time) | 83.6 / 115.2 | 1.38× faster (0.725); 1.45× faster (0.692) | 7% slower [1.33× faster to 54% slower]; 1% slower [1.02× faster to 12% slower] |

Every other C-logs cell meets 0.8 X: at the strict median after takes at most 0.67 of X's time (range_size p99; single
rounds up to 0.83), in the final at most 0.72.

### What misses 0.8 X on master

A3 is not met. At the strict median (after; the cut is the share of S's time that 0.8 X needs removed):

- C-wiki and/count p50: 5% slower than X; a 24% cut (0.209 ms against 0.8 X = 0.162). The final: 11% slower.
- C-wiki and/search p50: 14% slower than X; a 30% cut (0.411 against 0.326). The final: equal (0.996 of X's time).
- C-wiki phrase/count p50: 13% slower than X; a 29% cut (0.214 against 0.149). The final: 1.13× faster (0.882).
- C-wiki phrase/search p50: 8% slower than X; a 26% cut (0.253 against 0.189). The final: 1.06× faster (0.941).
- C-wiki phrase/count p99: 40% slower than X; a 43% cut (0.446 against 0.278). The final meets, 1.42× faster.
- C-wiki phrase/search p99: 1.15× faster than X, short of 1.25×; an 8% cut (0.577 against 0.549). The final meets,
  1.80× faster.
- C-logs agg_terms/search p50: 1.22× faster than X (0.819 of X's time), a 2% cut; its rounds read 0.71-0.83, S's
  median 78.6 ms is under 0.8 X's pooled 84.2, and the final meets (0.743).
- C-logs agg_stats/search p99: 0.801 of X's time, a 0.1% cut; its rounds read 0.60-1.32 (one round 32% slower than X),
  and the final meets (0.672).

term and `or` meet by 1.6-9.4× at every percentile, and/search p99 by 1.63× and and/count p99 by 3.0×; agg_histogram
meets by 1.7-2.5×. The two C-logs misses sit inside their own rounds' spread and the final meets them; the C-wiki `and`
and phrase p50 misses hold in every reading, strict and final.

### Before against after

No cell resolves a change from before to after past the A/A. phrase p50 reads 1.20× and 1.23× faster in the after slot,
but the same binary in its `aa` slot reads 1.05× and 1.10× faster than before, and S's A/A on phrase runs up to 76% and
99% slower in a round. term p50 reads 12-15% slower in the after slot, 22-28% in the `aa` slot and 22-26% in the final,
inside S's A/A range on term (up to 83% slower in a round); r5 read the same `src/` difference 8% faster on term/count
(0.92, 0.84-1.95). Where the per-round ratio and the medians disagree (and/count p50: after/before 11% slower per round,
0.227 -> 0.209 ms by medians), the rounds moved more than the arms differ. C-logs agg cells read 0.97-1.03 after over
before at p50, inside their A/A.

Against r5's rounds (Xapiand:c1c18c6da, 2026-12-23) S's C-wiki phrase reads slower against X: before/X on phrase p50 is
33% and 35% slower here against r5 master/X's 1.04× and 1.02× faster (0.96, 0.98), with S's phrase/count p50 at 0.252 ms
against 0.201 and X's at 0.186 against 0.205. Master changed 12 files of `src/` between c1c18c6da and 1361d2b00
(src/database/shard.cc among them, +447 lines); these rounds do not separate that from the day's host state.

### The remaining gap

The profiles above put what remains in the per-request fixed cost, not in a stage S spends more on than X. r4 found no
single site in Xapiand's request path that reaches 0.8 on and/count or phrase ("Answer"), and r5's per-stage split (job
ending 8d9d35) has S below X in every stage on and/count (window 0.125 / 0.164 ms, server CPU 0.171 / 0.229), its gap
being the distribution's shape and the rounds' spread. On phrase, p8 (job ending b009c9) puts S's Operation-Time excess
at +0.007-0.009 ms (count) and +0.022-0.023 (search) at p50, under both clients, in libmalloc's medium-zone `madvise`
when the request body's 64 KiB rapidjson chunk is freed; change 5, which moved that DOM into the decode's frame, read no
win (c5/base p50 1.10-1.27 against an A/A of 0.84-0.98; query-floor-wiki's journal history, reverted at
Xapiand:95a94b7e5). In these rounds latclient's floor, a missing-id GET, is 0.115-0.141 ms p50 on S and 0.122-0.148 on
X: 54-67% of S's 0.209-0.214 ms on and/count and phrase/count, and within 0.01-0.05 ms of their 0.8 X targets (0.162,
0.149).
