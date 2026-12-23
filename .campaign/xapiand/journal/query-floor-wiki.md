# query-floor-wiki: journal

State: waiting on jobs 261223-092111-7c8af4 261223-092112-3771a1 261223-092113-f5006a 261223-092115-ad1ae1 261223-092116-2160d2 261223-092231-b018a3
Quest: .campaign/xapiand/quests/query-floor-wiki.md (the lead's; never edit it)

Keep this current and commit it with the work, so a fresh contributor can continue. `campaign
status` reads State and the first step under Next. State is one of: working, waiting on jobs <ids>,
ready for review, fixing <findings>, blocked on <who>: <what>.

## Doing

One entry (a `-` bullet) per step, newest last; the live part of this journal (State, Next, Evidence,
open findings) stays under about 150 lines: `campaign journal <id> --trim` moves old entries out.

- E1 (Xapiand:aa1b7aaae, State at Xapiand:db49cd393): a plain read of a recorded index answers from the record and
  skips the settings resolver (p5: IndexResolverLRU::resolve_index_endpoints 187-245 inclusive samples, 5-6.5% of the
  count classes). Queued: build 261223-063716-93df47 (bin/xapiand-S-db49cd393); after it, identity e1 vs head C-wiki
  261223-063719-dd791c, C-logs 261223-063722-0ff83d (id5/); t7 reqcpu head, e1, X 261223-063725-4a06fd (t7/); A/B
  ab/e1 rounds 1-5 with the longer latency phase (abroundn.sh 15: 15 latency runs per arm, abround's 3) 261223-063729-f7895e,
  -063733-d86ef0, -063740-5f8648, -063747-54ee0a, -063751-d81e7d; suite 261223-063759-4bc9c6.

- E1 read (2026-12-23; all E1 jobs ended; strict jobs exit 0). Identity dd791c 0/876, 0ff83d 0/1290. ab/e1
  (f7895e, d86ef0, 5f8648, 54ee0a, d81e7d; 15 latency runs per arm, 2.1-2.6 s timed per arm): e1/head p50 gmean per
  round 1.006/0.923/0.977/0.847/0.955 against X/X 1.067/0.975/0.979/0.993/1.038; drift-corrected 0.852-0.998, gmean
  0.931; `and`+phrase p50 raw 0.813-0.966 (all five rounds below 1, both orders) against X/X 0.903-1.144. Leans 5-8%
  faster, the size p5 predicts, but the median sits inside the A/A band: not resolved. t7 4a06fd (one run): CPU e1/head
  0.90-1.40, mixed; head's own floor CPU read 0.151 here and 0.374 in t6: one run can't resolve it. Suite 4bc9c6:
  only cluster_process_cold_lagging `node3 stops` (master flake, hunt.md line 709). Queued t8 (server CPU decides E1
  under the keep rule): reqcpu x5 strict, arms head, e1 and hb (head again: the A/A), order rotating:
  261223-074907-922394, -074908-23aea8, -074910-52c2bc, -074911-392bcc, -074912-c931aa (t8/r1-r5, `t8read.py`).

- t8 read (all five exit 0, no speed-limit note): the head against itself (hb/head) spans 0.73-2.21 a round
  (gmean over classes), e1/head 0.78-1.84: process CPU over a 20-run block cannot see a 5% site. E1 resolves no
  win in latency (ab/e1) or CPU (t7, t8): reverted at Xapiand:eafa425e7 (src = Xapiand:3a438929b's). Docs "r3"
  (ab/e1 per class and per round, t7/t8, what is left: site E split from p5 by `esplit.py`).

- Site E whole (msg-4, lead's option a): E1 restored (revert of Xapiand:eafa425e7) and its parked test applied and
  registered in tests/test_node.cc (test_a_read_of_a_recorded_index_reads_no_settings), committed unbuilt, no jobs.

- Site E built (Xapiand:472edd54c the Endpoint parse, Xapiand:c34657904 the resolver's shard endpoints and E1
  dropped, Xapiand:286304f5f one parse per name). Worktree (RelWithDebInfo, ASSERTS): test_endpoint 412 checks,
  test_node's two new cases pass. Queued: build 261223-092017-ff5e1b (bin/xapiand-S-286304f5f); profile p6 (light,
  head and E per class) 261223-092041-b82942; identity C-wiki 261223-092108-d7ca18, C-logs 261223-092110-190ad1
  (id6/); A/B ab/e (abroundn.sh 15) rounds 1-5 261223-092111-7c8af4, -092112-3771a1, -092113-f5006a,
  -092115-ad1ae1, -092116-2160d2 (after p6); suite (campaign verify --for A1) 261223-092231-b018a3. Local
  test_node whole: 3556 checks pass.

- Site E read so far: build ff5e1b exit 0; identity d7ca18 0/876, 190ad1 0/1290; p6 b82942 (light): the parse's
  inclusive share halves on every class (1.0-1.7% -> 0.5-1.0%), the resolver's drops (0.6-1.3% -> 0.4-0.5%),
  pass_gates 1.0-2.1% -> 0.5-0.8%; all of E -1.4 to -3 points on the count classes, flat on search. Expected 1-3%,
  inside the A/A band. Docs "r3", "Site E whole". A/B rounds held by the CPU speed limit (56%) at hand-off.

## Next

1. When ab/e's five rounds end (7c8af4, 3771a1, f5006a, ad1ae1, 2160d2): `compare.py ab/e head e wiki` and
   `orderread.py ab/e head e wiki e,head,e,head,e` (E leads rounds 1, 3, 5); tabulate in docs "r3", "Site E whole",
   against X's A/A. An exit 124 round (CPU limit) is rerun once. Keep site E only on a resolved win; else it is the
   second loser in a row (D198's third-loser rule counts sites) and the report goes to the lead.
2. The suite b018a3 (at Xapiand:bdf6b19f9, code = Xapiand:286304f5f): its result goes in the A1 row.
3. Then, if E is kept, the A3 table at the gate's procedure (five strict rounds of abround's 3 runs, one exclusive),
   master merged.

## Blocked on

- For the owner (instrument, the gate's harness): its 0.64-0.86 s latency phase per arm resolves about 10% at p50.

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
| A3 (r3 site E, A/B pending) | identity 261223-092108-d7ca18, 261223-092110-190ad1; A/B ab/e 261223-092111-7c8af4, -092112-3771a1, -092113-f5006a, -092115-ad1ae1, -092116-2160d2 (running) |
| A2 (r3 site E) | profile p6 261223-092041-b82942; build 261223-092017-ff5e1b |
| A1 (site E suite) | 261223-092231-b018a3 (running) |
| A3 (r3 E1, done: not resolved, reverted at Xapiand:eafa425e7; docs "r3") | identity 261223-063719-dd791c, 261223-063722-0ff83d; A/B ab/e1 (abroundn.sh 15) 261223-063729-f7895e, -063733-d86ef0, -063740-5f8648, -063747-54ee0a, -063751-d81e7d |
| A2 (r3, done; docs "r3") | t7 261223-063725-4a06fd; t8 261223-074907-922394, -074908-23aea8, -074910-52c2bc, -074911-392bcc, -074912-c931aa; build 261223-063716-93df47; site E's split from p5 261223-033939-4cf485 |
| A4 [artifact] | No other repository changes: A1's profile (docs "A1") puts prospect's own growth at 0.004 ms per request (no prospect, termdict or automata function above +13 self samples); the cost was per-request medium frees, taken in Xapiand by changes 1 and 2 (strata's `stored(ordinal)` frame is reused per thread there, docs "Decisions on changes 1-3"). No pin moves. |
| A3 (r2 change 4, done: not resolved, reverted at Xapiand:a18664ece; docs "ab/c4") | identity 261223-041047-ccce01, 261223-041050-5e9369; A/B ab/c4 261223-041052-a9225a, -041055-1a9c79, -041057-e0d8e2, -041059-4a057d, -041101-d790aa |
| A2 (r2, done; docs "r2") | p5 261223-033939-4cf485, t5 261223-033940-406906, t6 261223-040944-d490a3; class bound ab/nm 261223-043256-f77cd3, -043257-3fce5a, -043258-c32df4, -043259-6001d1, -043300-cbfca8; agg_stats p99 attribution g1-g5 261223-033941-391e12, 261223-040946-fd33e8, -040949-fec737, -040952-932d87, -040954-189f61 |
| A2 | profile p4 261221-192302-b820a3 (head, X, per class) and probe t2 261221-192302-8b17c5 (c1, c2, X; unsampled CPU): docs/perf/query-floor-wiki.md "A2 per class"; site R's share, docs "Probe r1": build 261221-204357-52a89d, identity 261221-204408-8aaad5, 261221-204411-3c61c6, t3 261221-204413-578a5a, A/B r1 261221-204415-72355f, -204417-be0fc2, -204420-48ceb5, -204422-8e5e03, -204424-e9da99, t4 261221-214006-f062b1; probe t1 261221-131325-da7c4a and profile p1 261221-130004-163c61 (docs "A2", "A1") |
| (build) | head binary 261221-180543-cc2c90 (bin/xapiand-S-e9b56bd9e, code = Xapiand:3b7464d6b = the merged head's src) |
| A3 | identity 261221-180626-1fd96f (C-wiki kept set), 261221-180632-b4392a (C-logs agg): bodies master rebuild -> c1 -> c2 -> c3 -> head; timing part open (`and`/phrase p50, phrase p99) |
| A2b | profile p2 261221-130148-dbb100; e3 (docs "e3", done) 261221-164521-c99861, -164523-42dc1e, -164524-b136c2, -164526-51c28e, -164527-91837b |

Examined, not evidence: suite 261223-063759-4bc9c6 at db49cd393 (E1, reverted): failed only cluster_process_cold_lagging `node3 stops`, the master flake hunt.md records (line 709); the next code round's suite replaces it; p4's first run 261221-180650-9a556b (exit 125, the slot moved under it), superseded by b820a3; t2's first run 261221-180648-31a283 (exit 0, its files overwritten by the rerun 8b17c5); e2 5a first try 261221-160259-368561 (exit 124, CPU speed limit); -160302-64e65c and e3 -160306-b745c6, -160309-0cb4a5, -160311-a8ea12, -160313-ac4a55 skipped after it; CI run 50902102058 red on test_loop_yield under TSan (known flake, loop-yield-tsan).

Criteria at Xapiand:eafa425e7 (src = Xapiand:3a438929b's): A1 located and done in docs (the next code round needs its
suite); A2 done (p4, p5, t2-t8; docs "A2 per class", "r2", "r3"); A2b done (e3, g1-g5: both cells meet 0.8 on every
arm); A3 identity done per change, timing open: at the head p50 `and` 0.92-1.01, phrase 0.94-0.97, phrase p99 1.00,
against 0.8; the release floor needs the A3 table at the gate's procedure (five strict rounds, one exclusive) once a
change set reaches 0.8; A4 row above.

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

- msg-3 (lead: tests/test_node.cc in the set; apply E1's parked test with a fails-without job): applied with E1's
  return under msg-4 (tests/test_node.cc); its fails-without job runs with site E's A/B (Next 3), since E1 alone did
  not resolve (ab/e1, t8) and was reverted at Xapiand:eafa425e7 in between.

- msg-5 (lead: wide_search.*, schemas_lru.*, tests/test_endpoint.cc in the set; search_views.cc built here, joins
  after indexing-throughput lands): done; E4 edits src/server/search_views.cc and src/database/wide_search.* on this
  branch; schemas_lru.* gets no piece (Rulings). State is off "blocked".
- msg-4 (lead: option a, site E as one change measured as one A/B; the third-loser rule counts sites): building it;
  E1 and its test are back on the branch (Next 1-3). State is off "blocked".

## Rulings I made

- E1 dropped from site E (its code reverted again, its test removed): `Server::shards` answers `closed` on a node that
  is its own root (src/cluster/server.cc), so a closed cluster of one, the bench's node and test_node's, records no
  shards and never takes E1's branch. Its parked test failed in the worktree on exactly that (recorded empty), and p5
  shows `Server::shards` with no callee (the early return). ab/e1's 5-8% lean was therefore noise; E1 changes only a
  real cluster's read, which no test in the set can reach. No fails-without job at E1 reverted: there is nothing
  for it to fail on.
- Site E's pieces, as the bench's node runs them: E2 the Endpoint parse (src/endpoint.cc: a relative name under a
  plain data directory normalizes alone, no concatenation with cwd; a segment is checked for a UUID before it is
  copied); E3 the resolver sets each shard's endpoint (`Endpoint::normal`, the path already normal) instead of parsing
  it per replica, and reads each replica's node as it walks them (src/index_resolver_lru.cc; the record's
  `recorded_endpoints` takes the same helper); E4 each request name is parsed once for the gates, the resolve and
  wide_search (search_views.cc, wide_search.*). Identical by construction; value tests:
  test_a_relative_path_parses_as_its_absolute_spelling (tests/test_endpoint.cc),
  test_a_read_names_the_shards_its_paths_parse_to, test_a_read_follows_a_shard_count_change (tests/test_node.cc).
- The schema lookup gets no piece: on a cached hit its per-request work is one `Schema::check` of the cached schema
  (p5 0.7%, `validate_schema`) and two LRU lookups; dropping the check needs a memo per cached schema, a cache the
  lead's rule for this round excludes (the record version does not give it). Its foreign-URI output is needed each
  time.

- t8 before the revert: t7 was one run, and the keep rule allows a measured server-CPU drop; t8's own A/A (the head
  twice, 0.73-2.21 a round) showed reqcpu cannot decide a 5% site, so E1 is reverted on both instruments.
- No suite at Xapiand:eafa425e7: its src equals Xapiand:3a438929b's (master merged, no quest change), nothing in it
  lands, and the next code round queues its own.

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
