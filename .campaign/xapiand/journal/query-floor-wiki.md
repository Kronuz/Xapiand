# query-floor-wiki: journal

State: waiting on jobs 261223-063716-93df47 261223-063719-dd791c 261223-063722-0ff83d 261223-063725-4a06fd 261223-063729-f7895e 261223-063733-d86ef0 261223-063740-5f8648 261223-063747-54ee0a 261223-063751-d81e7d 261223-063759-4bc9c6
Quest: .campaign/xapiand/quests/query-floor-wiki.md (the lead's; never edit it)

Keep this current and commit it with the work, so a fresh contributor can continue. `campaign
status` reads State and the first step under Next. State is one of: working, waiting on jobs <ids>,
ready for review, fixing <findings>, blocked on <who>: <what>.

## Doing

One entry (a `-` bullet) per step, newest last; the live part of this journal (State, Next, Evidence,
open findings) stays under about 150 lines: `campaign journal <id> --trim` moves old entries out.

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

- r2 read (2026-12-23; all 17 jobs exit 0, strict, no CPU speed-limit note; docs "r2": ab/nm, ab/c4, g1-g5, Next
  site). ab/nm (f77cd3, 3fce5a, c32df4, 6001d1, cbfca8) does not confirm t6: nomed/head p50 per class 1.08-1.30 at the
  median, per-round gmean 1.13/1.27/1.22/0.90/1.18 against X/X 0.87-1.09; MallocMediumZone=0 trades the medium
  madvise for large-zone map/unmap, so it is no clean bound. Site M dropped (msg-1). ab/c4 (a9225a, 1a9c79, e0d8e2,
  4a057d, d790aa): c4/head p50 medians 0.88-0.98, per round 0.82/0.90/0.85/1.13/1.37 against X/X 0.92-1.18: not
  resolved; identity ccce01 0/876, 5e9369 0/1290. Change 4 reverted (Xapiand:a18664ece, src = master's). g1-g5 (391e12,
  fd33e8, fec737, 932d87, 189f61): agg_stats/search p99 view/m0 0.902 on A4's own binaries, view/m1 0.944, m1/m0 0.984:
  A4's 10% loss is noise (labelled in docs "A4"); every arm meets 0.8 on both A2b cells. Each arm's latency phase is
  0.64-0.86 s a run: 7-15% sites sit inside the harness's spread. Scripts: perround.py, esplit.py (quest scratch).

- E1 (Xapiand:aa1b7aaae, State at Xapiand:db49cd393): a plain read of a recorded index answers from the record and
  skips the settings resolver (p5: IndexResolverLRU::resolve_index_endpoints 187-245 inclusive samples, 5-6.5% of the
  count classes). Queued: build 261223-063716-93df47 (bin/xapiand-S-db49cd393); after it, identity e1 vs head C-wiki
  261223-063719-dd791c, C-logs 261223-063722-0ff83d (id5/); t7 reqcpu head, e1, X 261223-063725-4a06fd (t7/); A/B
  ab/e1 rounds 1-5 with the longer latency phase (abroundn.sh 15: 15 latency runs per arm, abround's 3) 261223-063729-f7895e,
  -063733-d86ef0, -063740-5f8648, -063747-54ee0a, -063751-d81e7d; suite 261223-063759-4bc9c6.

## Next

1. When E1's jobs end: id5/{wiki,logs} differ 0; `compare.py ab/e1 head e1 wiki` and `perround.py ab/e1 head e1 wiki`
   (X A/A beside each arm); t7's server CPU per request (head vs e1); docs "r2", section "E1". Keep E1 on a resolved
   A/B or a measured server-CPU drop at no latency loss (Decisions); else revert as change 4.
2. Then E2 (Endpoint/normalize_path per request: the request's own Endpoint parse, 3-5%), then http io (http library,
   a request quest), metrics/access log.

## Blocked on

- For the lead (file set): E1's test needs tests/test_node.cc in the set; it is written and parked as
  .scratch/xapiand/query-floor-wiki/e1/test_node-recorded-read.patch (create a 2-shard index, invalidate its cached
  settings, read-resolve it: endpoints equal the write's, two recorded shards, resolver loads() unchanged; fails
  without E1, since the uncached read loads the settings once). Recommendation: add tests/test_node.cc; I apply the
  patch with a --fails-without job at E1's parent.
- For the lead (instrument, the owner's gate; Decisions 2026-12-23 allows quest-local longer phases): the gate's
  harness keeps a 0.64-0.86 s latency phase per arm.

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
| A3 (E1, pending) | identity 261223-063719-dd791c, 261223-063722-0ff83d; A/B ab/e1 (abroundn.sh 15) 261223-063729-f7895e, -063733-d86ef0, -063740-5f8648, -063747-54ee0a, -063751-d81e7d |
| A2 (E1, pending) | t7 261223-063725-4a06fd; build 261223-063716-93df47 |
| A1 (E1 suite, pending) | 261223-063759-4bc9c6 |
| A3 (r2 change 4, done: not resolved, reverted at Xapiand:a18664ece; docs "ab/c4") | identity 261223-041047-ccce01, 261223-041050-5e9369; A/B ab/c4 261223-041052-a9225a, -041055-1a9c79, -041057-e0d8e2, -041059-4a057d, -041101-d790aa |
| A2 (r2, done; docs "r2") | p5 261223-033939-4cf485, t5 261223-033940-406906, t6 261223-040944-d490a3; class bound ab/nm 261223-043256-f77cd3, -043257-3fce5a, -043258-c32df4, -043259-6001d1, -043300-cbfca8; agg_stats p99 attribution g1-g5 261223-033941-391e12, 261223-040946-fd33e8, -040949-fec737, -040952-932d87, -040954-189f61 |
| A2 | profile p4 261221-192302-b820a3 (head, X, per class) and probe t2 261221-192302-8b17c5 (c1, c2, X; unsampled CPU): docs/perf/query-floor-wiki.md "A2 per class"; site R's share, docs "Probe r1": build 261221-204357-52a89d, identity 261221-204408-8aaad5, 261221-204411-3c61c6, t3 261221-204413-578a5a, A/B r1 261221-204415-72355f, -204417-be0fc2, -204420-48ceb5, -204422-8e5e03, -204424-e9da99, t4 261221-214006-f062b1; probe t1 261221-131325-da7c4a and profile p1 261221-130004-163c61 (docs "A2", "A1") |
| (build) | head binary 261221-180543-cc2c90 (bin/xapiand-S-e9b56bd9e, code = Xapiand:3b7464d6b = the merged head's src) |
| A3 | identity 261221-180626-1fd96f (C-wiki kept set), 261221-180632-b4392a (C-logs agg): bodies master rebuild -> c1 -> c2 -> c3 -> head; timing part open (`and`/phrase p50, phrase p99) |
| A2b | profile p2 261221-130148-dbb100; e3 (docs "e3", done) 261221-164521-c99861, -164523-42dc1e, -164524-b136c2, -164526-51c28e, -164527-91837b |

Examined, not evidence: p4's first run 261221-180650-9a556b (exit 125, the slot moved under it), superseded by b820a3; t2's first run 261221-180648-31a283 (exit 0, its files overwritten by the rerun 8b17c5); e2 5a first try 261221-160259-368561 (exit 124, CPU speed limit); -160302-64e65c and e3 -160306-b745c6, -160309-0cb4a5, -160311-a8ea12, -160313-ac4a55 skipped after it; CI run 50902102058 red on test_loop_yield under TSan (known flake, loop-yield-tsan).

## Result

<When the round's jobs pass: what changed, its measured effect with numbers and the jobs behind them,
and what it leaves open. Results and how it works go in the docs of the repository it changed
(docs/perf/, docs/mechanisms/, a library's own); name them here. `campaign map` shows this.>

## Messages

- msg-1 (lead: site M conditional on ab/nm): ab/nm does not confirm t6 (nomed slower at p50 on every class at the
  median, four of five rounds), so site M is dropped as ruled: no src/msgpack.cc request, no http quest request for
  M3/M4. Change 4 is reverted (its A/B resolves no win). Next site ranked: E, resolve (Next, Blocked on).
- msg-2 (lead: site E's files in the set; deciding A/Bs may run a longer latency phase): building E as change E1
  (Xapiand:aa1b7aaae, src/manager.cc); its A/B runs `abroundn.sh 15` (15 latency runs per arm, about 5x abround's
  phase), named in each job. State is off "blocked".

## Rulings I made

- E1's shape (p5's resolve_index tree): XapiandManager::resolve_index_endpoints_impl already answered a recorded
  index's endpoints from the record (recorded_endpoints) and dropped the resolver's; a plain read (not writable, no
  settings, no create) now skips the resolver. Identical by construction; the one difference is a failing settings read
  (.xapiand/indexes), which no longer fails a read whose record answers. Writes and creates are untouched.
- E1's test (a read of a recorded index reads no settings, even uncached: loads() unchanged, endpoints equal the
  write's) is parked as .scratch/xapiand/query-floor-wiki/e1/test_node-recorded-read.patch: tests/test_node.cc is
  outside the set (Blocked on).

- Change 4 reverted rather than kept on CPU grounds: the lead's rule for this round keeps it only on a measured A/B
  win, and no server-CPU job measured it; it carries 64 KiB per reactor thread.
- g1-g5's verdict reads view/m0 (A4's own pair) beside view/m1 and m1/m0; noise, since the same binaries reverse sign.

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
