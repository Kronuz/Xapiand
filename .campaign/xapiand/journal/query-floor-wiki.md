# query-floor-wiki: journal

State: waiting on jobs 261223-040946-fd33e8 261223-040949-fec737 261223-040952-932d87 261223-040954-189f61 261223-041047-ccce01 261223-041050-5e9369 261223-041052-a9225a 261223-041055-1a9c79 261223-041057-e0d8e2 261223-041059-4a057d 261223-041101-d790aa 261223-043256-f77cd3 261223-043257-3fce5a 261223-043258-c32df4 261223-043259-6001d1 261223-043300-cbfca8
Quest: .campaign/xapiand/quests/query-floor-wiki.md (the lead's; never edit it)

Keep this current and commit it with the work, so a fresh contributor can continue. `campaign
status` reads State and the first step under Next. State is one of: working, waiting on jobs <ids>,
ready for review, fixing <findings>, blocked on <who>: <what>.

## Doing

One entry (a `-` bullet) per step, newest last; the live part of this journal (State, Next, Evidence,
open findings) stays under about 150 lines: `campaign journal <id> --trim` moves old entries out.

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
- Probe r1 (site R's upper bound, never committed: proto/record-memo.patch in the quest's scratch, applied in the job's
  checkout by protobuild.sh and restored on exit): `cluster::Server::record` answers a present record from a
  per-thread memo, dropped by any attributes replace on the node; unsafe in a cluster, identical on one node. Queued at
  Xapiand:05a5ff5ee: build 261221-204357-52a89d (bin/xapiand-P-memo-05a5ff5ee) -> identity head vs probe, C-wiki kept
  261221-204408-8aaad5, C-logs agg 261221-204411-3c61c6 -> t3 (reqcpu: head, probe, X; strict) 261221-204413-578a5a
  -> A/B rounds 1-5 (abround.sh ab/r1, head and probe each against X, rotating) 261221-204415-72355f, -204417-be0fc2,
  -204420-48ceb5, -204422-8e5e03, -204424-e9da99.
- Probe r1 (done, all nine jobs exit 0, no CPU speed-limit note on any strict job): identity 0 of 876 (C-wiki) and 0
  of 90 (C-logs agg) differ; t3: head's server does 9-15 wakeups a request where probe and X do 1.1-2.9, and its
  floor Response-Time p50 is 0.212 ms against probe 0.089 and X 0.095. A/B r1 (compare.py ab/r1): probe/head
  0.58-0.80 at p50 on every class, X A/A 0.93-1.04. Head's and/count S/X 1.58 where e2's change 2 read 0.98: the hop
  is new at the master merge (3b7464d6b): one-delete's Xapiand:5809a2908 removed Server::record's `closed` answer, so
  a closed cluster of one now reads its own root through ShardMap::stamped. Queued t4 (strict, at b61e2b311)
  261221-214006-f062b1: reqcpu for probe, pre-merge c3 (bin/xapiand-S-4f2474b18), head, X in one run, the
  attribution measured in one job.
- t4 (done, exit 0, no speed-limit note): pre-merge c3 and the probe agree (floor Response-Time 0.094 / 0.093 ms,
  wakeups 1.0 / 1.1); head 0.208 ms and 12.1 wakeups; X 0.100 and 1.2. Docs "Probe r1" (tables: A/B r1 per class,
  t3/t4 per request) and "Site R, option 2" (view shape, publication, reclamation, fill and invalidation rules, the
  lifecycle table, what a schema change, a delete and a leader change answer, the files). Verdict: build R as option 2;
  after it `and`/count (0.87) and phrase (0.96-0.99 at p50, 0.90-0.96 at p99) still miss: H and E next.
- r2 (2026-12-23): records-view landed (Xapiand:323a72792); merged master (Xapiand:3a438929b, src equal to master's).
  Queued: builds head 261223-033911-29e64c (bin/xapiand-S-3a438929b), master before the view ef6a1f134
  261223-033914-69472f (the second parent of records-view's last master merge: `git diff ef6a1f134 a7e05f1c5 -- src`
  is the view only); in slot qfw-meas (binaries by path, no slot build between): p5 profclass head vs X
  261223-033939-4cf485, t5 reqcpu head vs X 261223-033940-406906; g1-g5 abq.sh C-logs agg subset, arms m0 7c15611b8,
  m1 ef6a1f134, view a7e05f1c5 (records-view's A4 binaries): 261223-033941-391e12, -033943-c6a930, -033944-873d11,
  -033945-e0afe5, -033946-9e6d8c. view/m1 names the view's share of agg_stats p99, m1/m0 master's pins.
- r2 results so far: builds 29e64c, 69472f done; p5 261223-033939-4cf485 and t5 261223-033940-406906 done (no
  speed-limit note); g1 261223-033941-391e12 done. Site R is gone: the record read is 1-2% of S's busy samples (was
  14-35%). The next class is medium frees per request (libmalloc's madvise on free_medium), 15-28% of S's samples on
  `and` and phrase (0.04-0.14 ms under `sample`), X 1%: sites http_lib's body scratch (serve_connection_body) and
  AsioResponseWriter (http), Request::decode's rapidjson pool chunk (search_views.cc), MsgPack::to_string's buffer
  (msgpack.cc). E (resolve, schema, pool) +0.008-0.043 ms over X. Docs "r2" (to write).
- Change 4 (Xapiand:bd5da21f0, fix Xapiand:46360a214): BodyPool, every per-request rapidjson Document in
  search_views.cc builds in a per-thread 64 KiB chunk (a nested parse takes its own). First build 806643 failed (a
  private constant). My code commit cancelled g2-g5 and t6 (not cited): resubmitted at 46360a214 as build
  261223-040941-063d8d (bin/xapiand-S-46360a214), t6 261223-040944-d490a3 (reqcpu: view a7e05f1c5, head, head with
  MallocMediumZone=0 = the class's upper bound, X), g2-g5 261223-040946-fd33e8, -040949-fec737, -040952-932d87,
  -040954-189f61.
- Change 4's proof, queued after build 063d8d: identity (c4 loads, then c4 and head answer) C-wiki
  261223-041047-ccce01, C-logs 261223-041050-5e9369 (id4/); A/B rounds 1-5 (abround.sh ab/c4, head and c4 each
  against X) 261223-041052-a9225a, -041055-1a9c79, -041057-e0d8e2, -041059-4a057d, -041101-d790aa.
- Build 063d8d done (bin/xapiand-S-46360a214). t6 d490a3 done (one run): head = view within noise (no master
  regression after records-view); medium zone off against head, client p50: and/search 0.541/0.668, and/count
  0.285/0.334, phrase/count 0.283/0.335, phrase/search 0.410/0.422; server CPU 10-25% lower. Queued the bound's A/B,
  ab/nm rounds 1-5 (head, nomed): 261223-043256-f77cd3, -043257-3fce5a, -043258-c32df4, -043259-6001d1,
  -043300-cbfca8.

## Next

Plan (r2, site M: medium frees per request; docs "r2"). Mechanism: a buffer of 32 KiB or more made and freed per
request ends in libmalloc's free_medium, which madvises the freed pages back; X does none. Four sites share the cause:
(M1) Request::decode's rapidjson pool chunk, change 4, in the set; (M2) MsgPack::to_string's buffer in
write_http_response, src/msgpack.cc, outside the set; (M3) http_lib's body scratch freed at each idle wait and (M4)
AsioResponseWriter's body, both in the http repository (A4). Identical: every DOM, response and byte; only where the
memory comes from. Expected: M1 alone 10% of busy samples on and/search and phrase/count in p5 (0.02-0.05 ms server
CPU), less if the madvise moves to the next site; all four, t6's bound: client p50 15-19% lower on `and` and
phrase/count, enough for `and` (0.90-0.92 in A4) to reach 0.8 if ab/nm confirms it.

1. g1-g5 done: `compare.py ab/g m1 view logs` (the view's share of agg_stats/search p99) and `compare.py ab/g m0 m1
   logs` (master's pins); write the cause in docs "r2". g1 alone: view/m1 0.95 at p99, 1.16 at p50 (one round).
2. Change 4: id4/{wiki,logs}/idcheck.json differ 0; `compare.py ab/c4 head c4 wiki`; keep or revert by D198; if kept,
   `campaign verify query-floor-wiki --for A1` (suite) and the docs row.
3. `compare.py ab/nm head nomed wiki`: the class's bound, for the lead's ruling on M2-M4 (Blocked on).
4. Then E (resolve, schema, pool: +0.008-0.043 ms over X in p5).

## Blocked on

- For the lead (file set, A4; recommendation: take M2-M4 if ab/nm confirms t6): M2 needs src/msgpack.cc (and its
  header) in the set: MsgPack::to_string writes into a per-thread buffer kept across calls, the string returned as
  now. M3 and M4 are the http repository's: serve_connection_body keeps its 64 KiB body scratch for the connection
  (freed when the connection ends), and AsioResponseWriter reuses its body buffer; each lands in http with its own
  test, then Xapiand's http_lib pin moves in one commit. Memory cost: one 64 KiB block per reactor thread (M1, M2) and
  per open connection (M3).
- A2's p4 (261221-192302-b820a3) raced in the slot per `campaign brief`; p5 (r2) supersedes it as the profile at the
  current head (its jobs run in their own slot, qfw-meas). Site R's earlier entries are closed: records-view landed.

## Evidence

Jobs prove criteria by their tags (`--for A1`); paste `campaign brief`'s generated table here.
Write the rows of [artifact], [decision] and [manual] criteria (a `path`, a decision id, who
checked what). A row cites only what proves its criterion: every job it names passed at the code,
or is a fails-without result that still holds; a proof job still running stays in its row, where
`land` waits for it. Name the other jobs you examined, failures included, below the table (`campaign brief`
lists failed jobs no journal names), and answer each message by its id (msg-N).

| Criterion | Evidence |
|---|---|
| A1 | profile p1 261221-130004-163c61 (docs "A1"); e1 261221-131318-00dcb9, -131319-9b375e, -131320-4f1b07, -131321-21ff16, -131323-cc2e9e; p3 261221-131324-05532a; builds 261221-131019-28d2e0, -131317-b7a3cb, 261221-152049-c649c1, -152051-db7b07; e2 (docs "e2", all done) 261221-152053-c7d818, -160233-e8ae70, -160248-d154cb, -160250-0c4a4e, -160252-510a9d, -160254-b013c9, -160256-33466c, 261221-164519-b9bffb, -164520-e2b299; suite 261221-180638-ce5d28 |
| A3 (r2 change 4, pending) | identity 261223-041047-ccce01, 261223-041050-5e9369; A/B ab/c4 261223-041052-a9225a, -041055-1a9c79, -041057-e0d8e2, -041059-4a057d, -041101-d790aa |
| A2 (r2, pending) | p5 261223-033939-4cf485, t5 261223-033940-406906, t6 261223-040944-d490a3; class bound ab/nm 261223-043256-f77cd3, -043257-3fce5a, -043258-c32df4, -043259-6001d1, -043300-cbfca8; agg_stats p99 attribution g1-g5 261223-033941-391e12, 261223-040946-fd33e8, -040949-fec737, -040952-932d87, -040954-189f61 |
| A2 | profile p4 261221-192302-b820a3 (head, X, per class) and probe t2 261221-192302-8b17c5 (c1, c2, X; unsampled CPU): docs/perf/query-floor-wiki.md "A2 per class"; site R's share, docs "Probe r1": build 261221-204357-52a89d, identity 261221-204408-8aaad5, 261221-204411-3c61c6, t3 261221-204413-578a5a, A/B r1 261221-204415-72355f, -204417-be0fc2, -204420-48ceb5, -204422-8e5e03, -204424-e9da99, t4 261221-214006-f062b1; probe t1 261221-131325-da7c4a and profile p1 261221-130004-163c61 (docs "A2", "A1") |
| (build) | head binary 261221-180543-cc2c90 (bin/xapiand-S-e9b56bd9e, code = Xapiand:3b7464d6b = the merged head's src) |
| A3 | identity 261221-180626-1fd96f (C-wiki kept set), 261221-180632-b4392a (C-logs agg): bodies master rebuild -> c1 -> c2 -> c3 -> head; timing part open (`and`/phrase p50, phrase p99) |
| A2b | profile p2 261221-130148-dbb100; e3 (docs "e3", done) 261221-164521-c99861, -164523-42dc1e, -164524-b136c2, -164526-51c28e, -164527-91837b |

Examined, not evidence: p4's first run 261221-180650-9a556b (exit 125, the slot moved under it), superseded by b820a3; t2's first run 261221-180648-31a283 (exit 0, its files overwritten by the rerun 8b17c5); e2 5a first try 261221-160259-368561 (exit 124, CPU speed limit); -160302-64e65c and e3 -160306-b745c6, -160309-0cb4a5, -160311-a8ea12, -160313-ac4a55 skipped after it; CI run 50902102058 red on test_loop_yield under TSan (known flake, loop-yield-tsan).

## Result

<When the round's jobs pass: what changed, its measured effect with numbers and the jobs behind them,
and what it leaves open. Results and how it works go in the docs of the repository it changed
(docs/perf/, docs/mechanisms/, a library's own); name them here. `campaign map` shows this.>

## Rulings I made

- r2 measurement jobs run in their own slot (qfw-meas): they read binaries by absolute path, so no slot build moves
  under them. MallocMediumZone=0 is a probe only (a bound): a process-wide allocator policy is not the change.
- Change 4 is built before ab/nm reads: M1 is the class's one site inside the set, its proof is its own A/B.

- Probe r1 runs uncommitted code (a scratch patch applied in the job's checkout): src/cluster is outside the set, and an
  upper bound needs no landing; no suite for it, identity only, since its bodies are what the bound assumes.
- r1's strict jobs carry no CPU speed-limit note (the host read 78-100% after them); ratios are within-round, so the
  limit's level moves absolute ms, not S/X. t4 was queued for the attribution (pre-merge beside head, probe and X in
  one run), the one number r1 lacked.
- Site R's design is option 2, not option 1: option 1 keeps the hop for one read on one node and all of them in a
  cluster; option 2 is one mechanism (the cache, readable from any thread) for every node and role.
- A2's absolute costs scale p4's shares by p4's own server CPU (under `sample`); t2's unsampled CPU is beside it, and
  the probe measures a site's real price.

- e2/e3 read by run-level S/X per round (each arm against the X run beside it), medians over five rounds, X against
  X as the A/A; a difference counts only outside that band (references/measurement.md).
- Changes 1 and 2 kept on CPU and allocation grounds although no latency cell resolves them: both remove a medium
  allocation per request (or per hit), neither changes a result (identity jobs), and change 2 keeps at most one frame
  per reading thread (dropped past 1 MiB).
- CI's red at Xapiand:4221d0a24 is test_loop_yield under TSan, a known flake other quests own (loop-yield-tsan,
  loop-yield-race); nothing here touches the loop.
