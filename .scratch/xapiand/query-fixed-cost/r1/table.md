## Client wall per request (latstamp), us: p50 / mean, median over passes [range of the p50s]

| class | s | sp | x | xp |
|---|---|---|---|---|
| floor | 131.5 / 138.3 [116.0-136.0] | 132.0 / 137.5 [116.0-142.0] | 122.5 / 142.2 [117.0-129.0] | 158.5 / 165.7 [149.0-165.0] |
| and/count | 203.0 / 220.7 [185.0-225.0] | 205.0 / 215.2 [186.0-221.0] | 167.0 / 222.8 [156.0-183.0] | 212.0 / 267.8 [188.0-236.0] |
| and/search | 398.0 / 419.8 [375.0-404.0] | 408.0 / 435.9 [393.0-449.0] | 382.0 / 438.1 [339.0-394.0] | 398.0 / 485.3 [355.0-458.0] |
| phrase/count | 206.5 / 223.5 [184.0-224.0] | 228.0 / 242.2 [217.0-247.0] | 149.0 / 160.0 [144.0-187.0] | 189.0 / 198.0 [153.0-195.0] |
| phrase/search | 283.0 / 300.5 [247.0-297.0] | 295.0 / 316.6 [287.0-328.0] | 204.0 / 234.2 [190.0-235.0] | 221.0 / 252.0 [196.0-262.0] |

## Server per request: Response-Time p50 us, CPU ms, wakeups (median over passes)

| class | s | sp | x | xp |
|---|---|---|---|---|
| floor | 79.8 / 0.261 / 1.00 | 81.7 / 0.261 / 1.08 | 70.4 / 0.124 / 1.18 | 88.8 / 0.148 / 1.29 |
| and/count | 140.5 / 0.423 / 1.01 | 140.0 / 0.415 / 1.00 | 101.2 / 0.205 / 1.38 | 121.7 / 0.249 / 1.33 |
| and/search | 310.7 / 0.801 / 1.61 | 318.2 / 0.826 / 1.65 | 268.7 / 0.413 / 1.40 | 283.0 / 0.455 / 1.34 |
| phrase/count | 148.1 / 0.431 / 1.01 | 158.1 / 0.471 / 1.02 | 93.0 / 0.144 / 1.25 | 111.8 / 0.182 / 1.34 |
| phrase/search | 208.3 / 0.577 / 1.20 | 221.1 / 0.608 / 1.23 | 133.5 / 0.218 / 1.27 | 145.8 / 0.235 / 1.24 |

## floor: the reply's path by stage, us per request (mean; stages add to the mean wall)

| stage | sp (S) | xp (X) | S - X |
|---|---|---|---|
| wire in: write, loopback, the reactor's wake | 19.6 | 25.4 | -5.8 |
| parse: request line and headers | 2.2 | 2.5 | -0.3 |
| parse: the extension (admission peaks, Request(), its watchdog) | 3.0 | 7.2 | -4.2 |
| parse: body, take, writer, watch | 0.1 | 4.8 | -4.7 |
| handle: the access log and the handler's frames | 0.3 | 0.0 | +0.3 |
| parse: header replay (process_header) | 3.8 | 1.4 | +2.4 |
| routing: url_resolve, the route table | 2.2 | 3.0 | -0.8 |
| routing: the view's frames, query_field_maker | 0.8 | 0.5 | +0.3 |
| shard lookup: names, gates and records, resolver | 8.0 | 4.0 | +4.0 |
| query setup: schema | 4.2 | 3.2 | +1.0 |
| query setup: QueryDSL, prepare, the id's term | 1.7 | 2.0 | -0.2 |
| open or pin: pin, engine_for_read | 2.6 | 6.7 | -4.1 |
| query: the engine (search, find_key) | 1.4 | 8.7 | -7.4 |
| response: results back, hits, the object | 0.3 | 0.7 | -0.4 |
| response: the not-found throw and its unwind | 39.3 | 35.4 | +3.9 |
| serialize: MsgPack -> JSON (on a 404, the error's mapping and object too) | 17.1 | 14.3 | +2.8 |
| serialize: the latency summary (metrics) | 2.8 | 3.0 | -0.2 |
| serialize: headers, writer end | 1.5 | 1.5 | -0.0 |
| handle: returns (census, the access log's response) | 2.6 | 11.6 | -9.0 |
| write: head, send | 9.7 | 29.5 | -19.8 |
| wire out: loopback, the client's read | 12.8 | -1.5 | +14.2 |
| **sum (= mean wall)** | **135.9** | **163.9** | -28.0 |
| wall mean / p50 (n) | 135.9 / 132.0 (1200) | 163.9 / 158.0 (1200) | |

floor, after the send (teardown), us per request (mean):

| gap | sp | xp |
|---|---|---|
| H_LOOP>H_WAIT | 1.1 | 1.0 |
| H_LOOP>X_DTOR1 | 0.0 | 0.0 |
| H_SENT>X_DTOR0 | 0.5 | 0.5 |
| X_DTOR0>H_LOOP | 1.0 | 0.0 |
| X_DTOR0>X_DTOR1 | 0.3 | 0.6 |
| X_DTOR1>H_LOOP | 1.0 | 1.5 |
| X_DTOR1>H_WAIT | 1.2 | 1.9 |
| of it, after the next request's first byte | 0.0 | 4.6 |
| total (send to idle read) | 2.2 | 3.1 |

floor, every gap on the reply's path, us: mean / p50 (requests with it)

| gap | sp | xp |
|---|---|---|
| D_THROW>X_ERR | 39.28 / 39.00 (1200) | 35.38 / 35.00 (1200) |
| H_RET>H_SENT | 9.74 / 10.00 (1123) | 29.51 / 28.00 (1200) |
| c0 | 19.57 / 18.00 (1200) | 25.38 / 22.00 (1200) |
| X_ERR>X_SER | 17.06 / 17.00 (1200) | 14.25 / 14.00 (1200) |
| H_SENT>c1 | 12.77 / 11.00 (1200) | -1.46 / -1.00 (1200) |
| X_ERRD>H_RET | 1.01 / 1.00 (1123) | 10.54 / 10.00 (1200) |
| D_PIN>D_FIND | 1.36 / 1.00 (1200) | 8.74 / 8.00 (1200) |
| D_TERM>D_PIN | 2.60 / 2.00 (1200) | 6.70 / 6.00 (1200) |
| H_BODY>X_HDL | - | 4.80 / 8.00 (669) |
| X_OPEN>D_SCHEMA | 4.21 / 4.00 (1200) | 3.18 / 3.00 (1200) |
| X_HDL>X_HDRS | 3.81 / 4.00 (1200) | 1.39 / 1.00 (1200) |
| X_QF>X_RES | - | 3.79 / 4.00 (1200) |
| X_CTOR>X_HDL | 0.14 / 1.00 (166) | 3.79 / 8.00 (531) |
| X_GATE>X_RES | 3.73 / 4.00 (1200) | - |
| X_SER>X_METRIC | 2.78 / 3.00 (1200) | 3.02 / 3.00 (1200) |
| X_EXP>X_GATE | 3.01 / 3.00 (1200) | - |
| X_HDRS>X_DISP | 2.18 / 2.00 (1200) | 2.98 / 3.00 (1200) |
| H_READ>X_EXT | 2.21 / 2.00 (1200) | 2.53 / 2.00 (1200) |
| D_SCHEMA>D_TERM | 1.74 / 2.00 (1200) | 1.95 / 2.00 (1200) |
| X_METRIC>X_EMIT | 1.50 / 1.00 (1200) | 1.52 / 2.00 (1200) |
| X_EXT>H_HDRS | 1.03 / 2.00 (601) | 1.50 / 2.00 (635) |
| X_EXT>X_CTOR | 0.82 / 1.00 (599) | 1.32 / 2.00 (565) |
| X_EMIT>X_ERRD | 0.90 / 1.00 (1123) | 1.07 / 1.00 (1200) |
| D_FIND>D_THROW | 0.32 / 0.00 (1200) | 0.75 / 1.00 (1200) |
| X_ERRD>H_SENT | 0.64 / 10.00 (77) | - |
| X_CTOR>H_HDRS | 0.52 / 1.00 (599) | 0.47 / 1.00 (565) |
| X_QF>X_EXP | 0.52 / 0.00 (1200) | - |
| X_DISP>X_VIEW | 0.49 / 0.00 (1200) | 0.14 / 0.00 (1200) |
| X_CTOR>H_CALL | 0.37 / 1.00 (346) | - |
| X_VIEW>X_QF | 0.28 / 0.00 (1200) | 0.34 / 0.00 (1200) |
| H_CALL>X_HDL | 0.33 / 0.00 (1034) | - |
| X_ROUTE>X_OPEN | 0.29 / 0.00 (1200) | - |
| X_DSHARD>X_ROUTE | 0.24 / 0.00 (1200) | - |
| X_RES>X_OPEN | - | 0.24 / 0.00 (1200) |
| X_RES>X_DSHARD | 0.23 / 0.00 (1200) | - |
| H_BODY>H_CALL | 0.09 / 0.00 (854) | - |
| X_CTOR>H_BODY | 0.08 / 1.00 (89) | 0.09 / 1.00 (104) |
| X_EMIT>H_RET | 0.07 / 1.00 (77) | - |
| H_HDRS>H_BODY | 0.01 / 0.00 (1111) | 0.00 / 0.00 (1096) |
| X_DTOR0>X_DTOR1 | 0.00 / 0.00 (231) | 0.00 / 0.00 (86) |
| H_RET>X_ERRD | 0.00 / 0.00 (77) | - |
| H_BODY>X_CTOR | 0.00 / 0.00 (346) | 0.00 / 0.00 (531) |
| H_SENT>X_DTOR0 | 0.00 / 0.00 (605) | 0.00 / 0.00 (305) |
| H_HDRS>X_CTOR | 0.00 / 0.00 (89) | 0.00 / 0.00 (104) |
| H_CALL>X_CTOR | 0.00 / 0.00 (166) | - |

## and/count: the reply's path by stage, us per request (mean; stages add to the mean wall)

| stage | sp (S) | xp (X) | S - X |
|---|---|---|---|
| wire in: write, loopback, the reactor's wake | 22.4 | 30.2 | -7.8 |
| parse: request line and headers | 2.9 | 3.1 | -0.2 |
| parse: the extension (admission peaks, Request(), its watchdog) | 3.8 | 4.7 | -0.9 |
| parse: body, take, writer, watch | 0.5 | 9.2 | -8.8 |
| handle: the access log and the handler's frames | 0.6 | 0.0 | +0.6 |
| parse: header replay (process_header) | 5.2 | 2.0 | +3.1 |
| routing: url_resolve, the route table | 2.4 | 3.3 | -0.9 |
| routing: the view's frames, query_field_maker | 1.7 | 1.9 | -0.1 |
| shard lookup: names, gates and records, resolver | 9.0 | 5.2 | +3.8 |
| query setup: body decode (JSON -> MsgPack) | 4.7 | 4.7 | -0.1 |
| query setup: schema | 4.3 | 3.0 | +1.4 |
| query setup: QueryDSL, prepare, the id's term | 12.1 | 12.1 | +0.0 |
| open or pin: pin, engine_for_read | 4.5 | 7.0 | -2.6 |
| query: the engine (search, find_key) | 102.3 | 120.9 | -18.5 |
| response: results back, hits, the object | 4.7 | 4.4 | +0.3 |
| serialize: MsgPack -> JSON (on a 404, the error's mapping and object too) | 1.6 | 2.4 | -0.8 |
| serialize: the latency summary (metrics) | 3.0 | 3.1 | -0.1 |
| serialize: headers, writer end | 1.9 | 1.9 | -0.1 |
| handle: returns (census, the access log's response) | 4.8 | 14.8 | -10.1 |
| write: head, send | 10.3 | 33.0 | -22.7 |
| wire out: loopback, the client's read | 13.5 | -0.5 | +14.0 |
| **sum (= mean wall)** | **216.2** | **266.6** | -50.3 |
| wall mean / p50 (n) | 216.2 / 205.0 (1600) | 266.6 / 213.0 (1600) | |

and/count, after the send (teardown), us per request (mean):

| gap | sp | xp |
|---|---|---|
| H_LOOP>H_WAIT | 1.0 | 1.2 |
| H_SENT>X_DTOR0 | 0.6 | 0.5 |
| X_DTOR0>X_DTOR1 | 0.4 | 0.6 |
| X_DTOR1>H_LOOP | 1.1 | 2.7 |
| X_DTOR1>H_WAIT | 1.5 | 2.8 |
| of it, after the next request's first byte | 0.0 | 5.1 |
| total (send to idle read) | 2.5 | 4.1 |

and/count, every gap on the reply's path, us: mean / p50 (requests with it)

| gap | sp | xp |
|---|---|---|
| M_ENG>M_SRCH | 102.32 / 89.00 (1600) | 120.85 / 65.00 (1600) |
| H_RET>H_SENT | 10.33 / 11.00 (1441) | 33.00 / 30.00 (1600) |
| c0 | 22.44 / 20.00 (1600) | 30.23 / 26.00 (1600) |
| H_SENT>c1 | 13.52 / 11.00 (1600) | -0.48 / 0.00 (1600) |
| X_HEND>H_RET | 0.95 / 1.00 (1441) | 12.07 / 11.00 (1600) |
| M_SCHEMA>M_DSL | 11.74 / 11.00 (1600) | 7.22 / 7.00 (1600) |
| H_BODY>X_HDL | - | 9.17 / 9.00 (1517) |
| M_PREP>M_PIN | 3.49 / 3.00 (1600) | 6.84 / 6.00 (1600) |
| X_HDL>X_HDRS | 5.15 / 4.00 (1600) | 2.00 / 2.00 (1600) |
| M_DSL>M_PREP | 0.37 / 0.00 (1600) | 4.85 / 5.00 (1600) |
| X_OPEN>X_BODY | 4.66 / 4.00 (1600) | 4.73 / 4.00 (1600) |
| X_GATE>X_RES | 4.38 / 4.00 (1600) | - |
| X_QF>X_RES | - | 4.37 / 4.00 (1600) |
| X_BODY>M_SCHEMA | 4.33 / 4.00 (1600) | 2.98 / 3.00 (1600) |
| M_SRCH>X_MSET | 3.54 / 3.00 (1600) | 3.25 / 3.00 (1600) |
| X_EXP>X_GATE | 3.48 / 3.00 (1600) | - |
| X_HDRS>X_DISP | 2.41 / 2.00 (1600) | 3.32 / 3.00 (1600) |
| X_SER>X_METRIC | 2.98 / 3.00 (1600) | 3.10 / 3.00 (1600) |
| H_READ>X_EXT | 2.92 / 3.00 (1600) | 3.09 / 3.00 (1600) |
| X_EXT>X_CTOR | 2.41 / 2.00 (1515) | 2.89 / 3.00 (1473) |
| X_EMIT>X_HEND | 2.42 / 3.00 (1441) | 2.77 / 3.00 (1600) |
| X_OBJ>X_SER | 1.63 / 2.00 (1600) | 2.38 / 2.00 (1600) |
| X_METRIC>X_EMIT | 1.85 / 2.00 (1600) | 1.95 / 2.00 (1600) |
| X_VIEW>X_QF | 1.18 / 1.00 (1600) | 1.74 / 2.00 (1600) |
| X_CTOR>H_HDRS | 1.22 / 1.00 (1515) | 1.17 / 1.00 (1473) |
| X_MSET>X_OBJ | 1.19 / 1.00 (1600) | 1.16 / 1.00 (1600) |
| X_HEND>H_SENT | 1.10 / 11.00 (159) | - |
| M_PIN>M_ENG | 0.96 / 1.00 (1600) | 0.21 / 0.00 (1600) |
| X_RES>X_OPEN | 0.56 / 0.00 (1600) | 0.79 / 1.00 (1600) |
| H_CALL>X_HDL | 0.63 / 0.00 (1600) | - |
| X_DISP>X_VIEW | 0.57 / 0.00 (1600) | 0.14 / 0.00 (1600) |
| X_QF>X_EXP | 0.57 / 1.00 (1600) | - |
| X_CTOR>X_HDL | - | 0.45 / 7.00 (83) |
| H_BODY>H_CALL | 0.37 / 0.00 (1583) | - |
| X_EMIT>H_RET | 0.30 / 3.00 (159) | - |
| X_EXT>H_HDRS | 0.12 / 2.00 (85) | 0.19 / 2.00 (127) |
| H_HDRS>H_BODY | 0.08 / 0.00 (1532) | 0.07 / 0.00 (1556) |
| X_CTOR>H_BODY | 0.04 / 1.00 (68) | 0.03 / 1.00 (44) |
| X_CTOR>H_CALL | 0.01 / 1.00 (17) | - |
| X_DTOR0>X_DTOR1 | 0.00 / 0.00 (200) | 0.00 / 0.00 (72) |
| H_RET>X_HEND | 0.00 / 0.00 (159) | - |
| H_BODY>X_CTOR | 0.00 / 0.00 (17) | 0.00 / 0.00 (83) |
| H_SENT>X_DTOR0 | 0.00 / 0.00 (750) | 0.00 / 0.00 (469) |
| H_HDRS>X_CTOR | 0.00 / 0.00 (68) | 0.00 / 0.00 (44) |

## and/search: the reply's path by stage, us per request (mean; stages add to the mean wall)

| stage | sp (S) | xp (X) | S - X |
|---|---|---|---|
| wire in: write, loopback, the reactor's wake | 34.4 | 33.3 | +1.1 |
| parse: request line and headers | 3.7 | 3.0 | +0.7 |
| parse: the extension (admission peaks, Request(), its watchdog) | 4.9 | 4.9 | +0.0 |
| parse: body, take, writer, watch | 0.6 | 10.6 | -10.1 |
| handle: the access log and the handler's frames | 0.8 | 0.0 | +0.8 |
| parse: header replay (process_header) | 6.3 | 2.0 | +4.3 |
| routing: url_resolve, the route table | 2.0 | 2.5 | -0.5 |
| routing: the view's frames, query_field_maker | 1.5 | 1.6 | -0.1 |
| shard lookup: names, gates and records, resolver | 11.5 | 6.1 | +5.4 |
| query setup: body decode (JSON -> MsgPack) | 7.2 | 5.3 | +1.9 |
| query setup: schema | 6.5 | 6.6 | -0.2 |
| query setup: QueryDSL, prepare, the id's term | 14.4 | 12.9 | +1.5 |
| open or pin: pin, engine_for_read | 4.9 | 6.8 | -2.0 |
| query: the engine (search, find_key) | 126.9 | 127.0 | -0.2 |
| response: results back, hits, the object | 126.4 | 165.2 | -38.8 |
| serialize: MsgPack -> JSON (on a 404, the error's mapping and object too) | 26.6 | 28.0 | -1.4 |
| serialize: the latency summary (metrics) | 3.3 | 3.3 | -0.0 |
| serialize: headers, writer end | 3.2 | 2.9 | +0.3 |
| handle: returns (census, the access log's response) | 8.4 | 18.9 | -10.5 |
| write: head, send | 15.7 | 40.3 | -24.6 |
| wire out: loopback, the client's read | 30.7 | 4.5 | +26.2 |
| **sum (= mean wall)** | **439.7** | **485.7** | -46.0 |
| wall mean / p50 (n) | 439.7 / 407.0 (1600) | 485.7 / 401.0 (1600) | |

and/search, after the send (teardown), us per request (mean):

| gap | sp | xp |
|---|---|---|
| H_LOOP>H_WAIT | 1.3 | 1.3 |
| H_SENT>X_DTOR0 | 0.9 | 0.9 |
| X_DTOR0>X_DTOR1 | 0.4 | 0.7 |
| X_DTOR1>H_LOOP | 1.1 | 2.4 |
| X_DTOR1>H_WAIT | 1.7 | 2.9 |
| of it, after the next request's first byte | 0.0 | 4.4 |
| total (send to idle read) | 3.1 | 4.6 |

and/search, every gap on the reply's path, us: mean / p50 (requests with it)

| gap | sp | xp |
|---|---|---|
| M_ENG>M_SRCH | 126.86 / 102.00 (1600) | 127.02 / 63.00 (1600) |
| X_MSET>X_HITS | 94.85 / 143.00 (1199) | 120.17 / 190.00 (1137) |
| H_RET>H_SENT | 15.71 / 15.00 (1547) | 40.29 / 36.00 (1600) |
| c0 | 34.39 / 26.00 (1600) | 33.31 / 27.00 (1600) |
| X_MSET>X_OBJ | 21.05 / 43.00 (401) | 32.90 / 49.00 (463) |
| H_SENT>c1 | 30.68 / 26.00 (1600) | 4.48 / 3.00 (1600) |
| X_OBJ>X_SER | 26.59 / 27.00 (1199) | 27.97 / 29.00 (1137) |
| M_SCHEMA>M_DSL | 13.47 / 12.00 (1600) | 7.36 / 6.00 (1600) |
| X_HEND>H_RET | 1.08 / 1.00 (1547) | 12.39 / 11.00 (1600) |
| H_BODY>X_HDL | - | 10.56 / 9.00 (1534) |
| X_HITS>X_SER | 5.95 / 9.00 (401) | 8.18 / 13.00 (463) |
| X_OPEN>X_BODY | 7.16 / 5.00 (1600) | 5.29 / 5.00 (1600) |
| M_PREP>M_PIN | 3.82 / 4.00 (1600) | 6.65 / 6.00 (1600) |
| X_BODY>M_SCHEMA | 6.46 / 6.00 (1600) | 6.64 / 6.00 (1600) |
| X_EMIT>X_HEND | 6.63 / 6.00 (1547) | 6.46 / 6.00 (1600) |
| X_HDL>X_HDRS | 6.33 / 5.00 (1600) | 2.04 / 2.00 (1600) |
| M_DSL>M_PREP | 0.96 / 1.00 (1600) | 5.57 / 5.00 (1600) |
| X_GATE>X_RES | 5.24 / 4.00 (1600) | - |
| X_QF>X_RES | - | 4.89 / 4.00 (1600) |
| X_EXP>X_GATE | 4.50 / 4.00 (1600) | - |
| M_SRCH>X_MSET | 3.79 / 4.00 (1600) | 3.24 / 3.00 (1600) |
| H_READ>X_EXT | 3.70 / 3.00 (1600) | 2.98 / 3.00 (1600) |
| X_EXT>X_CTOR | 3.29 / 2.00 (1583) | 3.06 / 3.00 (1500) |
| X_SER>X_METRIC | 3.28 / 3.00 (1600) | 3.29 / 3.00 (1600) |
| X_METRIC>X_EMIT | 3.21 / 3.00 (1600) | 2.91 / 3.00 (1600) |
| X_HDRS>X_DISP | 1.99 / 2.00 (1600) | 2.48 / 2.00 (1600) |
| X_CTOR>H_HDRS | 1.60 / 1.00 (1583) | 1.31 / 1.00 (1500) |
| X_VIEW>X_QF | 0.69 / 1.00 (1600) | 1.45 / 1.00 (1600) |
| X_RES>X_OPEN | 0.95 / 1.00 (1600) | 1.18 / 1.00 (1600) |
| M_PIN>M_ENG | 1.06 / 1.00 (1600) | 0.19 / 0.00 (1600) |
| X_DISP>X_VIEW | 0.82 / 1.00 (1600) | 0.11 / 0.00 (1600) |
| X_HITS>X_OBJ | 0.78 / 1.00 (1199) | 0.71 / 1.00 (1137) |
| H_CALL>X_HDL | 0.78 / 1.00 (1600) | - |
| X_QF>X_EXP | 0.76 / 1.00 (1600) | - |
| X_HEND>H_SENT | 0.47 / 12.00 (53) | - |
| H_BODY>H_CALL | 0.41 / 0.00 (1599) | - |
| X_CTOR>X_HDL | - | 0.35 / 7.00 (66) |
| X_EMIT>H_RET | 0.20 / 6.00 (53) | - |
| X_EXT>H_HDRS | 0.03 / 2.00 (17) | 0.16 / 2.00 (100) |
| H_HDRS>H_BODY | 0.15 / 0.00 (1584) | 0.07 / 0.00 (1566) |
| X_CTOR>H_BODY | 0.01 / 1.00 (16) | 0.02 / 1.00 (34) |
| X_CTOR>H_CALL | 0.00 / 1.00 (1) | - |
| X_DTOR0>X_DTOR1 | 0.00 / 0.00 (14) | 0.00 / 0.00 (32) |
| X_OBJ>X_HITS | 0.00 / 0.00 (401) | 0.00 / 0.00 (463) |
| H_RET>X_HEND | 0.00 / 0.00 (53) | - |
| H_BODY>X_CTOR | 0.00 / 0.00 (1) | 0.00 / 0.00 (66) |
| H_SENT>X_DTOR0 | 0.00 / 0.00 (346) | 0.00 / 0.00 (294) |
| H_HDRS>X_CTOR | 0.00 / 0.00 (16) | 0.00 / 0.00 (34) |

## phrase/count: the reply's path by stage, us per request (mean; stages add to the mean wall)

| stage | sp (S) | xp (X) | S - X |
|---|---|---|---|
| wire in: write, loopback, the reactor's wake | 25.0 | 27.0 | -1.9 |
| parse: request line and headers | 3.2 | 2.7 | +0.5 |
| parse: the extension (admission peaks, Request(), its watchdog) | 3.9 | 4.9 | -1.0 |
| parse: body, take, writer, watch | 0.5 | 7.9 | -7.4 |
| handle: the access log and the handler's frames | 0.6 | 0.0 | +0.6 |
| parse: header replay (process_header) | 5.4 | 2.0 | +3.5 |
| routing: url_resolve, the route table | 2.6 | 3.0 | -0.4 |
| routing: the view's frames, query_field_maker | 1.8 | 1.7 | +0.1 |
| shard lookup: names, gates and records, resolver | 9.7 | 4.7 | +4.9 |
| query setup: body decode (JSON -> MsgPack) | 4.2 | 3.8 | +0.5 |
| query setup: schema | 4.6 | 2.8 | +1.8 |
| query setup: QueryDSL, prepare, the id's term | 11.3 | 10.3 | +1.0 |
| open or pin: pin, engine_for_read | 4.9 | 6.3 | -1.4 |
| query: the engine (search, find_key) | 120.5 | 64.5 | +55.9 |
| response: results back, hits, the object | 4.5 | 3.4 | +1.1 |
| serialize: MsgPack -> JSON (on a 404, the error's mapping and object too) | 1.8 | 2.0 | -0.2 |
| serialize: the latency summary (metrics) | 3.8 | 3.3 | +0.5 |
| serialize: headers, writer end | 2.0 | 1.7 | +0.3 |
| handle: returns (census, the access log's response) | 4.4 | 12.3 | -7.9 |
| write: head, send | 11.9 | 29.5 | -17.6 |
| wire out: loopback, the client's read | 16.2 | -0.8 | +17.0 |
| **sum (= mean wall)** | **242.9** | **192.8** | +50.0 |
| wall mean / p50 (n) | 242.9 / 229.0 (1040) | 192.8 / 182.0 (1040) | |

phrase/count, after the send (teardown), us per request (mean):

| gap | sp | xp |
|---|---|---|
| H_LOOP>H_WAIT | 1.0 | 1.2 |
| H_SENT>X_DTOR0 | 0.6 | 0.4 |
| X_DTOR0>X_DTOR1 | 0.4 | 0.5 |
| X_DTOR1>H_LOOP | 1.1 | 2.1 |
| X_DTOR1>H_WAIT | 1.7 | 2.5 |
| of it, after the next request's first byte | 0.0 | 4.7 |
| total (send to idle read) | 2.8 | 3.5 |

phrase/count, every gap on the reply's path, us: mean / p50 (requests with it)

| gap | sp | xp |
|---|---|---|
| M_ENG>M_SRCH | 120.45 / 106.00 (1040) | 64.54 / 60.00 (1040) |
| H_RET>H_SENT | 11.94 / 12.00 (985) | 29.49 / 27.00 (1040) |
| c0 | 25.03 / 21.00 (1040) | 26.98 / 21.00 (1040) |
| H_SENT>c1 | 16.17 / 13.00 (1040) | -0.81 / 0.00 (1040) |
| M_SCHEMA>M_DSL | 10.89 / 10.00 (1040) | 4.25 / 4.00 (1040) |
| X_HEND>H_RET | 1.01 / 1.00 (985) | 10.35 / 9.00 (1040) |
| H_BODY>X_HDL | - | 7.81 / 8.00 (909) |
| M_PREP>M_PIN | 3.82 / 4.00 (1040) | 6.08 / 5.00 (1040) |
| M_DSL>M_PREP | 0.43 / 0.00 (1040) | 6.03 / 6.00 (1040) |
| X_HDL>X_HDRS | 5.42 / 5.00 (1040) | 1.96 / 2.00 (1040) |
| X_GATE>X_RES | 4.66 / 4.00 (1040) | - |
| X_BODY>M_SCHEMA | 4.62 / 4.00 (1040) | 2.80 / 3.00 (1040) |
| X_OPEN>X_BODY | 4.23 / 4.00 (1040) | 3.76 / 3.00 (1040) |
| X_QF>X_RES | - | 4.08 / 4.00 (1040) |
| X_SER>X_METRIC | 3.83 / 3.00 (1040) | 3.29 / 3.00 (1040) |
| X_EXP>X_GATE | 3.71 / 3.00 (1040) | - |
| H_READ>X_EXT | 3.22 / 3.00 (1040) | 2.68 / 2.00 (1040) |
| M_SRCH>X_MSET | 3.21 / 3.00 (1040) | 2.34 / 2.00 (1040) |
| X_HDRS>X_DISP | 2.59 / 2.00 (1040) | 2.97 / 3.00 (1040) |
| X_EMIT>X_HEND | 2.64 / 3.00 (985) | 1.95 / 2.00 (1040) |
| X_EXT>X_CTOR | 2.45 / 2.00 (1016) | 2.39 / 2.00 (867) |
| X_METRIC>X_EMIT | 2.00 / 2.00 (1040) | 1.72 / 2.00 (1040) |
| X_OBJ>X_SER | 1.83 / 2.00 (1040) | 1.98 / 2.00 (1040) |
| X_VIEW>X_QF | 1.20 / 1.00 (1040) | 1.61 / 2.00 (1040) |
| X_CTOR>H_HDRS | 1.35 / 1.00 (1016) | 1.09 / 1.00 (867) |
| X_MSET>X_OBJ | 1.29 / 1.00 (1040) | 1.03 / 1.00 (1040) |
| M_PIN>M_ENG | 1.04 / 1.00 (1040) | 0.20 / 0.00 (1040) |
| X_CTOR>X_HDL | - | 0.98 / 7.00 (131) |
| X_RES>X_OPEN | 0.65 / 1.00 (1040) | 0.67 / 1.00 (1040) |
| X_QF>X_EXP | 0.63 / 1.00 (1040) | - |
| X_HEND>H_SENT | 0.61 / 11.00 (55) | - |
| X_DISP>X_VIEW | 0.61 / 1.00 (1040) | 0.11 / 0.00 (1040) |
| H_CALL>X_HDL | 0.61 / 1.00 (1040) | - |
| X_EXT>H_HDRS | 0.06 / 2.00 (24) | 0.39 / 2.00 (173) |
| H_BODY>H_CALL | 0.33 / 0.00 (1038) | - |
| X_EMIT>H_RET | 0.16 / 3.00 (55) | - |
| H_HDRS>H_BODY | 0.16 / 0.00 (1018) | 0.06 / 0.00 (998) |
| X_CTOR>H_BODY | 0.02 / 1.00 (22) | 0.07 / 1.00 (42) |
| X_CTOR>H_CALL | 0.00 / 1.00 (2) | - |
| X_DTOR0>X_DTOR1 | 0.00 / 0.00 (62) | 0.00 / 0.00 (95) |
| H_RET>X_HEND | 0.00 / 0.00 (55) | - |
| H_BODY>X_CTOR | 0.00 / 0.00 (2) | 0.00 / 0.00 (131) |
| H_SENT>X_DTOR0 | 0.00 / 0.00 (421) | 0.00 / 0.00 (312) |
| H_HDRS>X_CTOR | 0.00 / 0.00 (22) | 0.00 / 0.00 (42) |

## phrase/search: the reply's path by stage, us per request (mean; stages add to the mean wall)

| stage | sp (S) | xp (X) | S - X |
|---|---|---|---|
| wire in: write, loopback, the reactor's wake | 25.8 | 24.4 | +1.4 |
| parse: request line and headers | 2.8 | 2.1 | +0.7 |
| parse: the extension (admission peaks, Request(), its watchdog) | 3.7 | 4.4 | -0.7 |
| parse: body, take, writer, watch | 0.5 | 7.6 | -7.1 |
| handle: the access log and the handler's frames | 0.6 | 0.0 | +0.6 |
| parse: header replay (process_header) | 5.2 | 1.7 | +3.5 |
| routing: url_resolve, the route table | 1.7 | 2.2 | -0.5 |
| routing: the view's frames, query_field_maker | 1.3 | 0.7 | +0.7 |
| shard lookup: names, gates and records, resolver | 10.1 | 4.9 | +5.1 |
| query setup: body decode (JSON -> MsgPack) | 5.3 | 3.9 | +1.5 |
| query setup: schema | 5.9 | 6.2 | -0.3 |
| query setup: QueryDSL, prepare, the id's term | 12.1 | 10.5 | +1.6 |
| open or pin: pin, engine_for_read | 5.0 | 6.2 | -1.2 |
| query: the engine (search, find_key) | 128.4 | 65.7 | +62.7 |
| response: results back, hits, the object | 49.8 | 53.8 | -4.0 |
| serialize: MsgPack -> JSON (on a 404, the error's mapping and object too) | 9.6 | 7.8 | +1.7 |
| serialize: the latency summary (metrics) | 4.1 | 3.3 | +0.8 |
| serialize: headers, writer end | 2.3 | 2.0 | +0.4 |
| handle: returns (census, the access log's response) | 8.1 | 15.5 | -7.3 |
| write: head, send | 14.3 | 29.9 | -15.6 |
| wire out: loopback, the client's read | 19.7 | 0.2 | +19.5 |
| **sum (= mean wall)** | **316.3** | **253.0** | +63.4 |
| wall mean / p50 (n) | 316.3 / 298.0 (1040) | 253.0 / 220.0 (1040) | |

phrase/search, after the send (teardown), us per request (mean):

| gap | sp | xp |
|---|---|---|
| H_LOOP>H_WAIT | 1.1 | 1.0 |
| H_SENT>X_DTOR0 | 0.8 | 0.5 |
| X_DTOR0>X_DTOR1 | 0.4 | 0.5 |
| X_DTOR1>H_LOOP | 1.1 | 2.5 |
| X_DTOR1>H_WAIT | 1.8 | 2.2 |
| of it, after the next request's first byte | 0.0 | 3.8 |
| total (send to idle read) | 3.1 | 3.3 |

phrase/search, every gap on the reply's path, us: mean / p50 (requests with it)

| gap | sp | xp |
|---|---|---|
| M_ENG>M_SRCH | 128.40 / 115.00 (1040) | 65.69 / 61.00 (1040) |
| X_MSET>X_HITS | 36.17 / 24.00 (769) | 32.67 / 22.00 (623) |
| H_RET>H_SENT | 14.27 / 14.00 (1023) | 29.90 / 27.00 (1040) |
| c0 | 25.84 / 23.00 (1040) | 24.42 / 21.00 (1040) |
| H_SENT>c1 | 19.74 / 16.00 (1040) | 0.20 / 0.00 (1040) |
| X_MSET>X_OBJ | 7.21 / 8.00 (271) | 14.28 / 8.00 (417) |
| M_SCHEMA>M_DSL | 11.11 / 11.00 (1040) | 3.82 / 4.00 (1040) |
| X_HEND>H_RET | 1.09 / 1.00 (1023) | 10.45 / 10.00 (1040) |
| X_OBJ>X_SER | 9.56 / 3.00 (769) | 7.81 / 4.00 (623) |
| H_BODY>X_HDL | - | 7.57 / 8.00 (913) |
| X_EMIT>X_HEND | 6.70 / 6.00 (1023) | 5.02 / 4.00 (1040) |
| M_DSL>M_PREP | 1.01 / 1.00 (1040) | 6.69 / 6.00 (1040) |
| X_BODY>M_SCHEMA | 5.86 / 6.00 (1040) | 6.17 / 5.00 (1040) |
| M_PREP>M_PIN | 3.91 / 4.00 (1040) | 6.01 / 5.00 (1040) |
| X_OPEN>X_BODY | 5.33 / 5.00 (1040) | 3.87 / 4.00 (1040) |
| X_HDL>X_HDRS | 5.19 / 5.00 (1040) | 1.67 / 2.00 (1040) |
| X_GATE>X_RES | 4.72 / 5.00 (1040) | - |
| X_SER>X_METRIC | 4.11 / 3.00 (1040) | 3.31 / 3.00 (1040) |
| X_QF>X_RES | - | 3.95 / 4.00 (1040) |
| X_HITS>X_SER | 2.23 / 3.00 (271) | 3.88 / 3.00 (417) |
| X_EXP>X_GATE | 3.81 / 4.00 (1040) | - |
| M_SRCH>X_MSET | 3.39 / 3.00 (1040) | 2.34 / 2.00 (1040) |
| H_READ>X_EXT | 2.79 / 3.00 (1040) | 2.12 / 2.00 (1040) |
| X_EXT>X_CTOR | 2.47 / 2.00 (1031) | 2.14 / 2.00 (872) |
| X_METRIC>X_EMIT | 2.35 / 2.00 (1040) | 1.98 / 2.00 (1040) |
| X_HDRS>X_DISP | 1.69 / 2.00 (1040) | 2.21 / 2.00 (1040) |
| X_CTOR>H_HDRS | 1.21 / 1.00 (1031) | 0.98 / 1.00 (872) |
| M_PIN>M_ENG | 1.04 / 1.00 (1040) | 0.18 / 0.00 (1040) |
| X_RES>X_OPEN | 0.93 / 1.00 (1040) | 0.98 / 1.00 (1040) |
| X_CTOR>X_HDL | - | 0.93 / 7.00 (127) |
| X_HITS>X_OBJ | 0.76 / 1.00 (769) | 0.60 / 1.00 (623) |
| X_DISP>X_VIEW | 0.70 / 1.00 (1040) | 0.08 / 0.00 (1040) |
| X_VIEW>X_QF | 0.65 / 1.00 (1040) | 0.58 / 1.00 (1040) |
| H_CALL>X_HDL | 0.60 / 1.00 (1040) | - |
| X_QF>X_EXP | 0.59 / 1.00 (1040) | - |
| H_BODY>H_CALL | 0.41 / 0.00 (1039) | - |
| X_EXT>H_HDRS | 0.02 / 2.00 (9) | 0.36 / 2.00 (168) |
| X_HEND>H_SENT | 0.20 / 12.00 (17) | - |
| X_EMIT>H_RET | 0.14 / 5.00 (17) | - |
| H_HDRS>H_BODY | 0.12 / 0.00 (1032) | 0.04 / 0.00 (999) |
| X_CTOR>H_BODY | 0.01 / 1.00 (8) | 0.04 / 1.00 (41) |
| X_CTOR>H_CALL | 0.00 / 1.00 (1) | - |
| X_DTOR0>X_DTOR1 | 0.00 / 0.00 (3) | 0.00 / 0.00 (77) |
| X_OBJ>X_HITS | 0.00 / 0.00 (271) | 0.00 / 0.00 (417) |
| H_RET>X_HEND | 0.00 / 0.00 (17) | - |
| H_BODY>X_CTOR | 0.00 / 0.00 (1) | 0.00 / 0.00 (127) |
| H_SENT>X_DTOR0 | 0.00 / 0.00 (212) | 0.00 / 0.00 (317) |
| H_HDRS>X_CTOR | 0.00 / 0.00 (8) | 0.00 / 0.00 (41) |
