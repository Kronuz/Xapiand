# query-floor-wiki: journal

State: working
Quest: .campaign/xapiand/quests/query-floor-wiki.md (the lead's; never edit it)

Keep this current and commit it with the work, so a fresh contributor can continue. `campaign
status` reads State and the first step under Next. State is one of: working, waiting on jobs <ids>,
ready for review, fixing <findings>, blocked on <who>: <what>.

## Doing

One entry (a `-` bullet) per step, newest last; the live part of this journal (State, Next, Evidence,
open findings) stays under about 150 lines: `campaign journal <id> --trim` moves old entries out.

- Setup: scratch `/Users/kronuz/code/Kronuz/Xapiand/.scratch/xapiand/query-floor-wiki` : bin/ holds S-444ba0a3d
  (fix 2), S-b8ba49455 (the bump) and X, copied from query-floor's scratch; q/ holds C-wiki's term+and (80) and phrase
  (26) subsets of `wiki.kept.jsonl`. `profwiki.sh OUT QUERIES ROLE BIN [RUNS]` loads C-wiki 50k and samples the server
  25 s over RUNS passes (speed-floor's driver Xapiand:37f4fec42, harness Xapiand:ec4e6d937, refs SF and CH, port 18997);
  `profpair.sh OUTDIR QUERIES NAME=ROLE:BIN ...` runs several arms in one job.
- Master's src/, CMakeLists.txt and cmake/ equal the bump's (Xapiand:b8ba49455; master differs in tests only), so the
  bump binary is current master's code.
- The bump arm holds more than the pins: Xapiand:3ecd513b2 merged master (src: `_boost`, sort `icase`, id ranges in
  search_views.cc, cluster naming; url_parser def41f8 -> fcf2dc3) beside prospect eef601d -> 4e676ab, termdict
  d7f5954 -> 3f13708, automata a289a07.
- p1 (261221-130004-163c61, strict, done): A1 located. The bump's +0.065 ms per request is 70% `madvise` from
  libmalloc's medium frees (401 -> 2,217 samples of 7,239 -> 9,821 busy), the rest mostly page faults at the next
  touch (stored frame decode's string growth); prospect's own search_task grew +148 samples (6%). Medium frees per
  request: Request's msgpack unpacker (64 KiB, only read by a msgpack RESTORE) and Shard::get's whole-frame decode
  per hit (strata stored(ordinal), a fresh frame per call). docs/perf/query-floor-wiki.md "A1".
- Change 1 (Xapiand:5d251519e, then Xapiand:4daea9e84): the Request's unpacker is made at its first use
  (body_unpacker()). 5d251519e made it where dispatch picks STREAM_MSGPACK, which test_restore_stream bypasses (it sets
  the mode itself); 4daea9e84 moved it to first use. e1 measures 5d251519e's binary: for searches its request path is
  4daea9e84's (the two differ only on the msgpack RESTORE path).
- Superseded, cancelled by the tool (never by me): "query-floor-wiki's head moved to 5d251519e1e7" took t1
  261221-130315-9b47d6; "moved to 4daea9e84364" took t1 261221-131036-a863f2, build 261221-131046-34859a, e1 rounds
  261221-131047-a3a2ef .. -131051-b8e364 and p3 261221-131058-e6f175 (all queued at the older code commit).
- Queued at Xapiand:6372bdf99 (src = 4daea9e84): build master f1fcdfa2a 261221-131019-28d2e0 -> build change 1
  261221-131317-b7a3cb -> e1 rounds 261221-131318-00dcb9, -131319-9b375e, -131320-4f1b07, -131321-21ff16,
  -131323-cc2e9e -> p3 261221-131324-05532a; beside, no build: t1 261221-131325-da7c4a, p2 261221-130148-dbb100.
  Rule kept from here: no code commit while a probe or round of the quest is queued.
- t1 (done): S's server time is 0.80-0.86x X on and/phrase, 0.22x on term; client minus server is 0.23-0.27 ms on
  every arm and class; the bump's p99 tail is outside Response-Time (term/count client p99 0.485 -> 1.076, server
  0.150 -> 0.151): the ~Request madvise delays the next request. docs "A2".
- p2 (done): agg path is AggregationMatchSpy::see (62% of busy); per-document bucket key formatting (std::format of
  a long double in HistogramAggregation, src/aggregations/bucket_numeric.h:201) ~23%; ValuesHandler::values ~18%.
- e1 (done) and p3 (done): change 1 removes ~unpacker's madvise (685 -> 0 samples, busy -9%, p99 and/count 1.66 ->
  0.71 in p3), but e1's harness rounds read it 0.97-1.18x master at p50, inside X's A/A (0.90-1.12). The master
  rebuild (same source as the bump) ran and/count at S/X 0.94 where the bump binary ran 1.13 in e6: suspect a
  build-to-build spread as large as the "regression". docs "Change 1".
- Change 2 (Xapiand:83c4af6df): SegmentDocView::data() decodes into a thread_local stored_frame. Change 3
  (Xapiand:4f2474b18): HistogramAggregation formats a bucket's key once per run (A2b).
- Queued: build c2 261221-152049-c649c1 -> build c3 261221-152051-db7b07 -> e2 (C-wiki, arms fix2, bump, master
  rebuild, c1, c2 in the same rounds: the build-to-build A/A beside each change) 261221-152053-c7d818,
  -152055-187cd2, -152057-536f6d, -152100-03bc84, -152102-c8ce9b -> e3 (C-logs agg subset, c2 vs c3)
  261221-152103-08de5f, -152105-fe65ed, -152107-bd044b, -152109-d97ee1, -152112-530712.
- e2 rounds 2-5 and e3 rounds 1-5 above were invalidated: round 2 (-152055-187cd2) ended exit 124 at ~280 s, not the
  10 min cap: quiet's "met CPU speed limit 60%" note, so the rest skipped. Resubmitted (same binaries, commit
  4f2474b18, refs SF/CH as before) as one --after chain after the done e2 round 1 -c7d818: each round K split into
  `a` (fix2, bump, master) and `b` (c1, c2) jobs, same abround.sh and same ab/e2/<arm>/wiki/{S,X}/rK paths, so
  compare.py reads them unchanged; e3 one job per round (abq.sh, c2 c3). Chain order: 2a 2b 3a 3b 4a 4b 5a 5b, e3 1-5.
  Round 2's partial r2 files from -152055-187cd2 are overwritten by 2a/2b.
- e2 and e3 (done, all ten e2 jobs and five e3 jobs exit 0), tabulated in docs/perf/query-floor-wiki.md "e2" and
  "e3" (compare.py over ab/e2, ab/e3). e2: the bump's binary against a rebuild of its source differs 0.01-0.08 in S/X
  at p50, inside X's own A/A (0.90-1.09 medians, single rounds 0.73-1.36): no build artifact this instrument resolves;
  the bump costs nothing at p50 against fix 2 and shows at p99 (and/search 0.799 -> 1.277); change 1 and change 2 move
  no p50 cell past the A/A. Head (change 2): term meets everywhere, `and` meets at p99; `and`/phrase miss at p50
  (0.96-1.13), phrase at p99 (0.87-0.97 median, rounds to 1.3). e3: change 3 takes agg_histogram/search p50 S/X 0.826
  -> 0.531 (c3/c2 0.658, rounds 0.647-0.682, A/A 0.898-1.039), p99 0.755 -> 0.528; agg_stats/search p99 0.722 at the
  median of five rounds (one above 0.8): both A2b cells meet.
- Decisions (docs "Decisions on changes 1-3"): all three kept. 1: -9% server CPU (p3), no latency effect resolved. 2:
  no p50 effect, p99 search cells 3-23% lower inside the spread; its CPU goes to t2. 3: measured win.
- Merged master (Xapiand:3b7464d6b; cluster/index_delete/pool changes, none in the file set).
- Local iteration (quiet light, CPU speed limit 60-64%, indicative only): reqcpu.py (per class: client wall and CPU,
  Response-Time, server CPU and wakeups from proc_pid_rusage) and profclass.py (a `sample` per class), phases.py
  (busy samples by request phase). Head vs X, per request: Python client CPU 0.22-0.27 ms (S) and 0.27-0.33 (X), so
  about half of S's client time is the client itself; server CPU exceeds Response-Time by 0.06-0.09 ms (head parse,
  send, teardown). Head's and/count server samples: engine 34%, socket + HTTP parse 27% (three recv and one send per
  request, a timer arm that writes the reactor's interrupter), loop 7%, resolve 6%, view 5%, response 4%, malloc 4%,
  query parse 4%, body parse 3%, timing 2%, metrics 2%. No single site above a third; search_views.cc's own share
  (resolve, view, response, body) is about 18%.
- Changes 1-3 landed on master as an increment (Xapiand:aaf866f6a, merge Xapiand:b7fccd214); merged master into the
  branch (Xapiand:ac72505b2: .campaign files only, src equal to the head binary's, bin/xapiand-S-e9b56bd9e).
- Done: identity 261221-180626-1fd96f, 261221-180632-b4392a, suite 261221-180638-ce5d28, t2 rerun
  261221-192302-8b17c5 (31a283 also exit 0; t2/ holds the rerun's files), p4 rerun 261221-192302-b820a3. The first
  p4, 261221-180650-9a556b, ended exit 125 (the slot moved under it: the suite built between) and is superseded by
  b820a3; it is no evidence.
- A2 table (docs "A2 per class", phases2.py over p4; callers.py and incl.py for the sites): S's largest cost X lacks,
  in every class, is two root-record reads per request (pass_gates' tombstone check, then the schema's record
  through ClusterSchemas::read), each a post to ShardMap's home loop and back: 14-35% of S's busy samples, 0.076-0.091
  ms per request under `sample`. Next: http_lib's 64 KiB body scratch freed per request (0-9%), Endpoint/resolve
  (7-12%). The engine is already 0.37-0.51x X's on `and`. t2 (unsampled): S's server CPU 0.86-0.93x X on `and` and
  phrase/count, 1.07x on phrase/search; the client's own CPU is half of every client p50.

## Next

1. Queued (build 261221-180543-cc2c90; identity 261221-180626-1fd96f (C-wiki), 261221-180632-b4392a (C-logs agg); suite 261221-180638-ce5d28; probes t2 261221-180648-31a283, p4 261221-192302-b820a3 (p4 rerun, after t2 rerun 261221-192302-8b17c5; the first was refused, exit 125, the suite job built in its slot between)): wait, then read idcheck.json under $Q/id/{wiki,logs}, $Q/t2/*/reqcpu.json (reqcpu table), $Q/p4/*/*.sample.txt with phases.py --per <requests from profclass.json>. Was: submit at the merged head the identity jobs (idcheck.sh: response bodies of master
   rebuild -> c1 -> c2 -> c3 -> head, C-wiki kept set and C-logs agg subset, --for A3), `campaign verify --for A1`,
   then the strict probes t2 (reqcpu.sh: c1, c2, X: change 2's server CPU, the client/server split per class) and p4
   (profclass.sh: head, X: per-class profile for A2), chained with --after.
2. With t2 and p4 in: A2's per-class table in the docs; the lead's ruling below decides the next change.

## Blocked on

- For the lead (decision, recommendation 3 then 1): what follows changes 1-3. The p50 misses (`and`/phrase 0.96-1.13
  against 0.8) need S's client time 15-30% lower, 0.04-0.09 ms per request. About half of it is the Python client's
  own CPU (0.22-0.27 ms per request at the CPU speed limit, in both arms), so S's server side must drop 25-45%. The
  local profile of and/count at the head (indicative; p4 confirms) has no site above a third: the engine 34%
  (prospect/termdict, a quarter of it allocation), the HTTP layer 27% (http_lib: three recv and one send per request;
  a per-request timer arm that writes the kqueue reactor's interrupter: reactor::LagProbe and DatabasePool::pin's
  deadline), Xapiand's request path about 25% (resolve 6%: three or four Endpoint parses per request, view 5%,
  response 4%, body parse 3%, timing 2%, metrics 2%). This quest's files hold about 18% of it, each site under 6%:
  below the harness's 10% resolution at the client.
  1. Widen the file set to a request-path diet over the largest sites (http_lib's reads, the reactor's timer arm,
     Endpoint/resolve in src/endpoint.cc, src/manager.cc, src/database/wide_search.*, prospect's per-query
     allocations): four repositories, each change measured by server CPU per request, the harness at the end.
  2. Restate the sub-millisecond cells in server terms (Response-Time, or server CPU per request: S at 0.80-0.86x and
     about 0.67x X), since the client's floor is in both arms: a criterion change, the owner's.
  3. Land changes 1-3 now with their identity jobs and the suite, and record and/phrase p50 as missed with this
     measured reason (A1 allows "the measured reason it stays").
  Recommendation: 3 now (small and landed), then 1 as its own quest started from p4's per-site table.

## Evidence

Jobs prove criteria by their tags (`--for A1`); paste `campaign brief`'s generated table here.
Write the rows of [artifact], [decision] and [manual] criteria (a `path`, a decision id, who
checked what). A row cites only what proves its criterion: every job it names passed at the code,
or is a fails-without result that still holds; a proof job still running stays in its row, where
`land` waits for it. Name the other jobs you examined, failures included, below the table (`campaign brief`
lists failed jobs no journal names), and answer each message by its id (msg-N).

| Criterion | Evidence |
|---|---|
| A1 | profile p1 261221-130004-163c61 (docs "A1"); e1 261221-131318-00dcb9, -131319-9b375e, -131320-4f1b07, -131321-21ff16, -131323-cc2e9e; p3 261221-131324-05532a; builds 261221-131019-28d2e0, -131317-b7a3cb, 261221-152049-c649c1, -152051-db7b07; e2 (docs "e2", all done) 261221-152053-c7d818, -160233-e8ae70, -160248-d154cb, -160250-0c4a4e, -160252-510a9d, -160254-b013c9, -160256-33466c, 261221-164519-b9bffb, -164520-e2b299; suite pending 261221-180638-ce5d28 |
| A2 | pending t2 261221-180648-31a283 (c1, c2, X), p4 261221-192302-b820a3 (p4 rerun, after t2 rerun 261221-192302-8b17c5; the first was refused, exit 125, the suite job built in its slot between) (head, X, per class); probe t1 261221-131325-da7c4a and profile p1; docs/perf/query-floor-wiki.md "A2" |
| (build) | head binary 261221-180543-cc2c90 (bin/xapiand-S-e9b56bd9e, code = Xapiand:3b7464d6b) |
| A3 | identity pending 261221-180626-1fd96f (C-wiki kept set), 261221-180632-b4392a (C-logs agg): bodies master rebuild -> c1 -> c2 -> c3 -> head; timing part open (Blocked on) |
| A2b | profile p2 261221-130148-dbb100; e3 (docs "e3", done) 261221-164521-c99861, -164523-42dc1e, -164524-b136c2, -164526-51c28e, -164527-91837b |

Examined, not evidence: e2 5a first try 261221-160259-368561 (exit 124, CPU speed limit); -160302-64e65c and e3 -160306-b745c6, -160309-0cb4a5, -160311-a8ea12, -160313-ac4a55 skipped after it; CI run 50902102058 red on test_loop_yield under TSan (known flake, loop-yield-tsan).

## Result

<When the round's jobs pass: what changed, its measured effect with numbers and the jobs behind them,
and what it leaves open. Results and how it works go in the docs of the repository it changed
(docs/perf/, docs/mechanisms/, a library's own); name them here. `campaign map` shows this.>

## Rulings I made

- e2/e3 read by run-level S/X per round (each arm against the X run beside it), medians over five rounds, X against
  X as the A/A; a difference counts only outside that band (references/measurement.md).
- Changes 1 and 2 kept on CPU and allocation grounds although no latency cell resolves them: both remove a medium
  allocation per request (or per hit), neither changes a result (identity jobs), and change 2 keeps at most one frame
  per reading thread (dropped past 1 MiB).
- CI's red at Xapiand:4221d0a24 is test_loop_yield under TSan, a known flake other quests own (loop-yield-tsan,
  loop-yield-race); nothing here touches the loop.
