# Query fixed cost: the stage split (S at master, X at v1.0.0-alpha.11)

Measurements behind [docs/design/query-fixed-cost.md](../design/query-fixed-cost.md). Host: Intel i9-9980HK, macOS
15.8.1, loopback, one keep-alive connection, C-wiki 50k documents, one shard, `--solo`.

## Instrument

A stage probe stamps `CLOCK_MONOTONIC` at each stage boundary of the reply's path into a mapped array (on only when
`XAPIAND_QFC_STAMPS` names its file); the client (`latstamp`, harness/latency's `latclient` plus each request's start
on the same clock) gives each request's wall. Each server stamp carries the request id set at the idle read's wake
(`H_READ`) and the thread. Consecutive stamps on the reply's path give its gaps; the gaps add up to the client's wall
exactly, so the stage table accounts for every microsecond. macOS's monotonic clock ticks in 1 us; the tables are
means over 1040-1600 requests per class, so sub-microsecond means are meaningful, single gaps are not.

- S's points: branch `probe/query-fixed-cost-stamps`, Xapiand:992171d02 (src/qfc_probe.h, search_views.cc,
  handler.cc), plus `http_lib-S.patch` (http_lib's connection loop).
- X's points: `x-probe.patch` over v1.0.0-alpha.11 (Xapiand:cfc2a5b80) and its http_lib, the same names.
- Scripts: `.scratch/xapiand/query-fixed-cost/` (`qfc_build.sh`, `stamp.sh`, `stamprun.py`, `stampread.py`,
  `latstamp.c`), committed on the quest branch.

Run: job 261224-193625-6f1c97 (strict, 89 s), builds 261224-193614-609c6b (S at Xapiand:639b81c20, whose src is
master's), 261224-193624-3bf0e1 (SP), 261224-193615-fb99ff (XP). Four arms, four passes in rotated order (s, sp, x,
xp; then reversed and shifted). Classes: the floor (a missing-id GET, 300 per pass), and the 40 `and` and 26 phrase
kept queries as count and search, 10 range draws each. Full table with every gap:
`.scratch/xapiand/query-fixed-cost/r1/table.md`.

## Client wall, us (p50, median of four passes; range of the pass p50s)

| class | s | sp | x | xp |
|---|---|---|---|---|
| floor | 131.5 [116-136] | 132.0 [116-142] | 122.5 [117-129] | 158.5 [149-165] |
| and/count | 203.0 [185-225] | 205.0 [186-221] | 167.0 [156-183] | 212.0 [188-236] |
| and/search | 398.0 [375-404] | 408.0 [393-449] | 382.0 [339-394] | 398.0 [355-458] |
| phrase/count | 206.5 [184-224] | 228.0 [217-247] | 149.0 [144-187] | 189.0 [153-195] |
| phrase/search | 283.0 [247-297] | 295.0 [287-328] | 204.0 [190-235] | 221.0 [196-262] |

The plain arms agree with query-floor-table's final table (S and/count 0.209 ms, X 0.203 by ab.sh; phrase/count 0.214
and 0.186): the same shape, S's phrase well behind X.

Probe overhead. In S it is 0.5-2 us on the floor and `and` (s against sp) and 12-22 us on phrase. In X it is 16-45 us
(x against xp), far more than ~35 stamps cost, and the configure caches of the X and XP builds match. Its cause is
not found. So XP's stages are an upper bound: the stages that differ most from SP (the handoffs in and out of the
handler thread, write) are the suspect ones. S's split stands on SP.

## Server CPU per request, ms (process user+sys over each block / requests; median of passes)

| class | s | x |
|---|---|---|
| floor | 0.261 | 0.124 |
| and/count | 0.423 | 0.205 |
| and/search | 0.801 | 0.413 |
| phrase/count | 0.431 | 0.144 |
| phrase/search | 0.577 | 0.218 |

S burns about twice X's CPU at close to X's wall: (0.261 - 0.124) ms extra per 0.138 ms request is about one more
core busy while it serves. That is cost (power), not latency. This run does not split it by thread.

## Stage split, us per request (mean; SP for S, XP for X)

The engine runs on S's reactor thread, inline (M_ENG and M_SRCH on the H_READ thread in every request). X runs the
handler on another thread than the connection's read (every request), so X pays two handoffs that S does not.

| stage | site (S) | floor S | floor X | and/count S | and/count X | phrase/count S | phrase/count X | and/search S | phrase/search S |
|---|---|---|---|---|---|---|---|---|---|
| wire in: client write, loopback, wake | kernel | 19.6 | 25.4 | 22.4 | 30.2 | 25.0 | 27.0 | 34.4 | 25.8 |
| parse: request line, headers | http_lib | 2.2 | 2.5 | 2.9 | 3.1 | 3.2 | 2.7 | 3.7 | 2.8 |
| parse: extension, Request(), watchdog | search_views.cc:3594-3629 | 3.0 | 7.2 | 3.8 | 4.7 | 3.9 | 4.9 | 4.9 | 3.7 |
| parse: body, access log, handoff (X) | http_lib, http_log | 0.4 | 4.8 | 1.1 | 9.2 | 1.1 | 7.9 | 1.4 | 1.1 |
| parse: header replay | search_views.cc:4176-4178, 473 | 3.8 | 1.4 | 5.2 | 2.0 | 5.4 | 2.0 | 6.3 | 5.2 |
| routing: url_resolve, route table, view | search_views.cc:2867, 773 | 3.0 | 3.5 | 4.1 | 5.2 | 4.4 | 4.7 | 3.5 | 3.0 |
| shard lookup: names, gates, resolver | search_views.cc:3027-3076, 2962 | 8.0 | 4.0 | 9.0 | 5.2 | 9.7 | 4.7 | 11.5 | 10.1 |
| query setup: body decode | search_views.cc:3655, 3739 | - | - | 4.7 | 4.7 | 4.2 | 3.8 | 7.2 | 5.3 |
| query setup: schema | handler.cc:374-386 | 4.2 | 3.2 | 4.3 | 3.0 | 4.6 | 2.8 | 6.5 | 5.9 |
| query setup: QueryDSL, prepare (floor: the id's term) | handler.cc:1362, 1504 | 1.7 | 2.0 | 12.1 | 12.1 | 11.3 | 10.3 | 14.4 | 12.1 |
| open or pin | handler.cc:1611-1629 | 2.6 | 6.7 | 4.5 | 7.0 | 4.9 | 6.3 | 4.9 | 5.0 |
| engine: search (floor: find_key) | handler.cc:1654 | 1.4 | 8.7 | 102.3 | 120.9 | 120.5 | 64.5 | 126.9 | 128.4 |
| results: hits read and built | search_view | 0.3 | 0.7 | 4.7 | 4.4 | 4.5 | 3.4 | 126.4 | 49.8 |
| the not-found throw and unwind | handler.cc:2054 | 39.3 | 35.4 | - | - | - | - | - | - |
| serialize (floor: error mapping, object) | search_views.cc:3554, 4232 | 17.1 | 14.3 | 1.6 | 2.4 | 1.8 | 2.0 | 26.6 | 9.6 |
| serialize: latency summary | search_views.cc:367-373 | 2.8 | 3.0 | 3.0 | 3.1 | 3.8 | 3.3 | 3.3 | 4.1 |
| serialize: headers, writer end | search_views.cc:379-417 | 1.5 | 1.5 | 1.9 | 1.9 | 2.0 | 1.7 | 3.2 | 2.3 |
| handle returns (census, access log) | search_views.cc:4131-4223 | 2.6 | 11.6 | 4.8 | 14.8 | 4.4 | 12.3 | 8.4 | 8.1 |
| write: head, send | http_lib | 9.7 | 29.5 | 10.3 | 33.0 | 11.9 | 29.5 | 15.7 | 14.3 |
| wire out: loopback, client read | kernel | 12.8 | -1.5 | 13.5 | -0.5 | 16.2 | -0.8 | 30.7 | 19.7 |
| **sum = mean wall** | | **135.9** | **163.9** | **216.2** | **266.6** | **242.9** | **192.8** | **439.7** | **316.3** |

X stamps the send after its write completes and its coroutine resumes, so X's wire out reads about zero and its write
row holds both. Teardown (send to the next idle read) is 2.2 us in S and never overlaps the next request.

## S's per-request fixed cost by class, us

Server fixed cost is the wall less the wire (in, write, out), the engine, the results and their serialization.

| class | wall | wire | engine | results + their serialize | server fixed |
|---|---|---|---|---|---|
| floor | 135.9 | 42.1 | 1.4 | 56.4 (throw, error object) | 36.0 |
| and/count | 216.2 | 46.2 | 102.3 | 6.3 | 61.4 |
| phrase/count | 242.9 | 53.1 | 120.5 | 6.3 | 63.0 |
| and/search | 439.7 | 80.8 | 126.9 | 153.0 | 79.0 |
| phrase/search | 316.3 | 59.8 | 128.4 | 59.4 | 68.7 |
