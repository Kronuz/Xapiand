# Query fixed cost

Status: first draft (T1), for the design lens. Measurements: [docs/perf/query-fixed-cost.md](../perf/query-fixed-cost.md).

## Question

D198 asks S (master) for 0.8x X's (v1.0.0-alpha.11) p50 and p99 on every C-wiki class. query-floor-table left five
misses: and/count, and/search, phrase/count and phrase/search p50 need 24-30% cuts, phrase/count p99 needs 43%. D230
moved them here on the theory that the per-request fixed cost (the missing-id GET's floor is 54-67% of S's count
time) is where they live. This draft splits the fixed cost by stage in S and X, ranks the changes that cut it, and
says whether they reach the targets.

## Answer

They do not. S's server fixed cost is 61-79 us per query, and the changes below cut 21-30 us of it: 10-15% on
and/count and phrase/count, 5-8% on and/search, 7-11% on phrase/search. The rest of the targets sit in two stages that
are not fixed cost:

1. The phrase engine. S's `engine::search` stage takes 120-128 us on phrase against X's 64-66 us. That 56-63 us gap is
   all of phrase's miss and more. With the engine at X's cost and the fixed-cost changes, phrase/count p50 falls to
   about 0.125 ms (target 0.149) and phrase/search to about 0.195 ms (target 0.189, borderline).
2. The `and` engine and the hits. S's `and` engine stage (102 us on count) is already 15% faster than X's. and/count
   still misses by 11-20 us after the fixed-cost changes, and and/search by 42-51 us. Its other levers are the
   hits stage (126 us: ten documents read and built) and their serialization (27 us).

The phrase/count p99 miss (43%) is a tail of the phrase engine, not fixed cost.

## Where a request's time goes (S, us per request, mean)

| class | wall | wire (kernel, client) | server fixed | engine | results, serialize |
|---|---|---|---|---|---|
| floor (missing-id GET) | 135.9 | 42.1 | 36.0 | 1.4 | 56.4 (the throw, the error object) |
| and/count | 216.2 | 46.2 | 61.4 | 102.3 | 6.3 |
| phrase/count | 242.9 | 53.1 | 63.0 | 120.5 | 6.3 |
| and/search | 439.7 | 80.8 | 79.0 | 126.9 | 153.0 |
| phrase/search | 316.3 | 59.8 | 68.7 | 128.4 | 59.4 |

The floor misleads as a fixed-cost proxy. 56 of its 136 us are the not-found exception and the error response, which
no query pays. The wire (19-34 us in, 23-50 us write and out) is the client's write, loopback and wake, so most of it
is not the server's to cut.

## Stage by stage: S against X

The stage table with sites is in the perf note. The stages where S and X differ:

**S pays, X does not:**

| stage | S | X | site |
|---|---|---|---|
| shard lookup: names, gates and records, resolver | 8.0-11.5 | 4.0-6.1 | search_views.cc:3027-3076 (resolve_index_endpoints), 2962 (pass_gates), 3083 (expand_paths) |
| header replay | 3.8-6.3 | 1.4-2.0 | search_views.cc:4176-4178 replays every header through process_header (473): Accept is lowered, looked up in AcceptCache and rebuilt into a set per request |
| schema | 4.2-6.5 | 2.8-6.6 | handler.cc:374-386: `make_shared<Schema>` and `check_stop_words` per call |
| phrase engine (not fixed cost) | 120-128 | 64-66 | handler.cc:1654 `engine::search` |

**X pays, S does not.** X runs the handler on another thread than the connection's read. That costs 5-10 us to hand
the request over and 10-20 us to hand the reply back and write it. S runs inline on the reactor and pays neither, so
S has nothing to take from X here. X's probe build is 16-45 us slower than plain X, for a cause not found (perf note),
so X's handoff rows are upper bounds.

**Both pay alike:** Request construction and its per-request 10 s watchdog (3-5 us, search_views.cc:3594-3629,
L_TIMED_VAR at 3626), url_resolve and the route table (3-5), the body's decode (4-7, 3655), QueryDSL and prepare
(10-14, handler.cc:1362-1504), pin (4.5-5), the latency summary (3-4, search_views.cc:367-373), headers and writer
end (2-3), and the not-found throw and error response on the floor (35-39 plus 14-17).

S's server CPU per request is twice X's, about one more core busy while it serves (perf note). That is cost, not
latency. It is listed here as a finding for its own quest.

## Changes, ranked by predicted cut per line

Each change keeps responses byte-identical. Identity is proved by speed-floor's idcheck over the kept C-wiki and
C-logs queries (every response's bytes before and after), plus each change's own test. Predicted cuts are per query
from the stage means. Lines are estimates.

| # | change | stage, site | cut (us) | lines | us/line | identity also by |
|---|---|---|---|---|---|---|
| 1 | Not-found by value: `find_docid_term` returns no docid instead of throwing; retrieve_document_view writes the 404 | floor only: handler.cc:2054, search_views.cc:4232 | 40-45 (floor) | 30 | 1.4 | the 404 body and headers compared byte for byte |
| 2 | Latency summary child per (method, status), resolved once; Observe only | search_views.cc:367-373 | 2.5-3.5 | 15 | 0.2 | /metrics output after the same requests |
| 3 | Schema shared per index and schema version; `check_stop_words` once per version | handler.cc:374-386 | 4-6 | 25 | 0.2 | schema-change tests (a new version is seen at once) |
| 4 | Accept cached as the built `accept_set` (keyed by the raw value); the replay skips headers http_lib already applied | search_views.cc:473-520, 4176 | 3.5-4 | 20 | 0.2 | negotiation tests (Accept, ;indent, method override) |
| 5 | Resolved route per (path, gate and cluster generation) on the reactor: names, gates' pass and the resolver's shard list, rechecked against both generations | search_views.cc:2962-3142 | 5-8 | 60 | 0.1 | gates and nested-index tests; a lifecycle table first (a new mechanism) |
| 6 | One in-flight scan per reactor replaces the per-request L_TIMED_VAR watchdog | search_views.cc:3621-3651 | 2-3 | 40 | 0.06 | the watchdog's log on a request held over 10 s; lifecycle table first |
| 7 | Body decoded straight from JSON into the QueryDSL's input, without the intermediate MsgPack | search_views.cc:3655, handler.cc:1362 | 3-5 | 200 | 0.02 | QueryDSL tests |

Changes 2-7 sum to 21-30 us per query. Change 1 sits outside the target classes: it cuts the floor, not the misses.
Change 5 is the largest gap to X, and changes 5 and 6 add mechanisms, so each starts with its lifecycle table
(states x events) under the design lens.

## Reachability, class by class (p50, ms)

| class | target | S now | after 2-7 | gap left | where it is |
|---|---|---|---|---|---|
| and/count | 0.162 | 0.203 | 0.173-0.182 | 0.011-0.020 | engine (102 us) |
| and/search | 0.326 | 0.398 | 0.368-0.377 | 0.042-0.051 | hits (126 us), their serialize (27 us), engine |
| phrase/count | 0.149 | 0.207 | 0.177-0.186 | 0.028-0.037 | phrase engine (+56 us over X) |
| phrase/search | 0.189 | 0.283 | 0.253-0.262 | 0.064-0.073 | phrase engine (+63 us over X) |
| phrase/count p99 | 0.278 | 0.446 | - | most of it | the phrase engine's tail |

"S now" is this run's plain s arm (median of four passes). The final table's arms agree within 4%.

So the quest's 24-30% needs, besides changes 2-7:

1. A phrase engine at X's cost, a strata-side quest. It closes phrase/count and nearly phrase/search.
2. 10-20% off the `and` engine stage, or the same from the hits stage on search: stored-document reads batched per
   shard, and MsgPack written straight to JSON for hits.
3. A tail study of phrase/count p99, after item 1.

## Open

- XP's 16-45 us overhead over plain X has no named cause. A rebuilt plain X from the same tree as XP would separate
  the build from the probe. It does not change S's split.
- S's doubled CPU per request needs a per-thread split (which thread burns the extra core).
