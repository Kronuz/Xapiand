# query-floor-wiki: journal

State: waiting on jobs 261223-231600-b56b9c 261223-231605-7273e5 261223-231608-9c3136 261223-231610-0c4688 261223-231612-0b5b97 261223-231614-c6df47 261223-231616-4a0c19
Quest: .campaign/xapiand/quests/query-floor-wiki.md (the lead's; never edit it)

Keep this current and commit it with the work, so a fresh contributor can continue. `campaign
status` reads State and the first step under Next. State is one of: working, waiting on jobs <ids>,
ready for review, fixing <findings>, blocked on <who>: <what>.

## Doing

One entry (a `-` bullet) per step, newest last; the live part of this journal (State, Next, Evidence,
open findings) stays under about 150 lines: `campaign journal <id> --trim` moves old entries out.

- r4 done (docs "r4"; t9 and p7 exit 0, no CPU-limit note): per-stage wall split, head (bin/xapiand-S-3a438929b) against X: t9 261223-103148-7d7e5b
  (reqstage.sh: client send/wait/read and CPU, Response-Time, Operation-Time, server CPU; S X X S), p7
  261223-103155-eabaaa (profclass.sh as p5, strict). Smoke ran in the worktree under quiet light (light numbers).
- r5 read (docs "r5": per stage with the C client, A3 before and after, A3's result): every r5 job exit 0 except the
  suite 261223-143954-148a11 (cluster_cert_renewal_process_exchange, the lead's rerun 261223-185026-0f27b1). Reader
  `$Q/r5read.py wiki|logs|stage` beside abread.py; finals via closing_floor.py at Xapiand:37f4fec42. Docs and journal
  only, one commit.

## Next

1. Read r6's A/B when its jobs end: identity b56b9c (C-wiki), 7273e5 (C-logs), `--for A3`; strict latclient rounds
   1-5 on C-wiki 9c3136 0c4688 0b5b97 c6df47 4a0c19 (ab.sh into `$Q/r6/wiki`, names master = base
   bin/xapiand-S-6e4ad7839, head = change 5 bin/xapiand-S-a568c7d2e, aa = change 5 again). Read with
   `python3 $Q/r6ab.py wiki` (r5read.py on r6/); the decision: phrase/count and phrase/search p50 head/master past
   the A/A's own median and range, no other class worse; also the phase-P check that `~GenericDocument`'s `madvise` is
   gone (a p8 rerun at c5 is optional).
2. Resolves: A3 table again at the head (five strict rounds and one exclusive final per corpus as r5's jobs,
   `--for A3`), then the stage split as 261223-143856-8d9d35 at the final head with `--for A2`.
   Does not resolve: revert change 5 (restore Request::decode), the third loser by site (D198): docs "r6", journal,
   end; A3 reported as measured (r5), the gap to the owner. Then the A2 stage split at that final head.

## Blocked on

- Nothing (msg-7 ruled r5).

## Evidence

Jobs prove criteria by their tags (`--for A1`); paste `campaign brief`'s generated table here.
Write the rows of [artifact], [decision] and [manual] criteria (a `path`, a decision id, who
checked what). A row cites only what proves its criterion: every job it names passed at the code,
or is a fails-without result that still holds; a proof job still running stays in its row, where
`land` waits for it. Name the other jobs you examined, failures included, below the table (`campaign brief`
lists failed jobs no journal names), and answer each message by its id (msg-N).

| Criterion | Evidence |
|---|---|
| A3 (r6 change 5, docs "r6") | identity 261223-231600-b56b9c (C-wiki), 261223-231605-7273e5 (C-logs); A/B rounds 261223-231608-9c3136 -231610-0c4688 -231612-0b5b97 -231614-c6df47 -231616-4a0c19; build 261223-193954-35e2e6 (bin/xapiand-S-a568c7d2e) |
| A2 (r6 profile p8, docs "r6") | 261223-191226-b009c9 (phrprof.sh: S and X up at once, both clients interleaved over 30 rounds, then `sample` per arm, client, phrase class): the excess is libmalloc's medium `madvise` in Request::decode's DOM free, not the engine |
| A3 (r5 result, D224; docs "r5" "A3's result") | not met at and/phrase p50: strict median head/X and/count 0.91, and/search 0.92, phrase/count 0.91, phrase/search 0.90; final 0.788, 0.8005, 0.885, 0.817; phrase/count p99 final 1.155 (strict median 0.77); every other C-wiki class and the C-logs agg cells meet (jobs in the next row) |
| A3 (r5 identity of the instrument, D224) | C-wiki 261223-143831-adff3e, C-logs 261223-143835-968395 (idcheck.sh: request bytes and S/X responses, latclient against the driver's client) |
| A3 (r5, latclient; docs "r5") | builds master 261223-143151-ebc0a2 (bin/xapiand-S-c1c18c6da), head 261223-143155-b1c636 (bin/xapiand-S-6e4ad7839); strict rounds 1-5 in order (wiki: master, head, aa; logs: master and head; logs: aa) 261223-143856-8d9d35 261223-143859-69a8c6 261223-143901-03b8a5 261223-143903-233188 261223-143905-3c18ba 261223-143908-f158d5 261223-143910-66c0a0 261223-143912-b8789f 261223-143915-3272fe 261223-143917-60511e 261223-143920-e17860 261223-143923-547749 261223-143925-b50f45 261223-143928-2cb311 261223-143930-e8bbae 261223-143933-952cd7; exclusive finals wiki 261223-143944-696471, logs 261223-143947-e7a2fd |
| A2 (r5 per-stage split with latclient; docs "r5" "Per stage with the C client") | stage 261223-143856-8d9d35 (exit 0, at 32bd28b59 = the head's code): phrase's Operation-Time is where S spends time X does not (+0.025/+0.034 ms); and/count below X in every stage. Measurement, not tagged `--for A2`: brief's A2 row still names 4a06fd (other code), the lead's to tag or rerun |
| A1 (suite at the merged head) | 261223-143954-148a11 failed (exit 8, only cluster_cert_renewal_process_exchange `node1 logs node 4 down`, the cluster-flakes class); the lead's rerun 261223-185026-0f27b1 |
| A1 | profile p1 261221-130004-163c61 (docs "A1"); e1 261221-131318-00dcb9, -131319-9b375e, -131320-4f1b07, -131321-21ff16, -131323-cc2e9e; p3 261221-131324-05532a; builds 261221-131019-28d2e0, -131317-b7a3cb, 261221-152049-c649c1, -152051-db7b07; e2 (docs "e2", all done) 261221-152053-c7d818, -160233-e8ae70, -160248-d154cb, -160250-0c4a4e, -160252-510a9d, -160254-b013c9, -160256-33466c, 261221-164519-b9bffb, -164520-e2b299; suite 261221-180638-ce5d28 |
| A1 (r3 revert, kept node walk) | 261223-103254-326971 (passed at f718bf93c, code = Xapiand:ecac0a647) |
| A2 (r4, per stage; docs "r4") | t9 261223-103148-7d7e5b, p7 261223-103155-eabaaa |
| A3 (r3 site E, done: not resolved, reverted at Xapiand:ecac0a647; docs "ab/e") | identity 261223-092108-d7ca18, 261223-092110-190ad1; A/B ab/e 261223-092111-7c8af4, -092112-3771a1, -092113-f5006a, -092115-ad1ae1, -092116-2160d2 |
| A2 (r3 site E) | profile p6 261223-092041-b82942; build 261223-092017-ff5e1b |
| A1 (site E suite, at E's code, reverted) | 261223-092231-b018a3 (passed at 26bf50359) |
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

Criteria at Xapiand:42f8dd8e0 (src = master's + the node walk): A1 located and done in docs, suite rerun the lead's;
A2 done (p4-p7, t2-t9, r5's stage split); A2b done (e3, g1-g5; r5: both cells meet at every reading); A3 identity done
per change and for latclient, timing not met at and/phrase p50 (r5); A4 row above.

## Result

<When the round's jobs pass: what changed, its measured effect with numbers and the jobs behind them,
and what it leaves open. Results and how it works go in the docs of the repository it changed
(docs/perf/, docs/mechanisms/, a library's own); name them here. `campaign map` shows this.>

## Messages

- msg-7 (lead: r5 ruling, phrase's Operation-Time is the third site; profile both passes first): State is off
  "blocked"; r6 profiles it (Next 1) before any change.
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
- msg-6 (lead: D224 answered by the owner, a C client under harness/latency/): built (Xapiand:6e4ad7839), identity
  jobs 261223-143831-adff3e and 261223-143835-968395 passed, r5 ran A3 and the per-stage split with it; results in
  docs "r5", reading under For the lead. The owner's instrument item under Blocked on is closed by it.
- msg-4 (lead: option a, site E as one change measured as one A/B; the third-loser rule counts sites): building it;
  E1 and its test are back on the branch (Next 1-3). State is off "blocked".

## Rulings I made

- r6's change 5 edits `Request::decode` in src/server/search_views.cc, outside the set's list: the lead's msg-5 ruling
  builds search_views.cc on this branch (it joins the set when indexing-throughput lands). One piece, one site: the
  body's rapidjson DOM parses into a 4 KiB buffer in the decode's frame (a query body's DOM is a few hundred bytes;
  a larger one spills into the pool's 64 KiB chunks as before). The response MsgPack's free and http_lib's writer
  (the other `madvise` sites, outside Operation-Time) are not in it.
- r5's reading: "mean" is the harness's own mean measure, the geometric mean of each query's fastest run
  (`geomean_fastest_ms`); X's ms pool its 15 strict runs, ratios are medians of per-round S over the X run beside it.
  The reader (`$Q/r5read.py`) stays in the quest's scratch beside r4read.py: the round is docs and journal only.
- r5's instrument: the harness still builds every request (its `search_request`, `vary`, floor request, order);
  latclient only sends and times them, so the plan cannot drift from the driver's; statistics are loadtest's own
  functions. The A/A runs inside each round (head twice as names head and aa), so S-vs-S and X-vs-X (three X runs
  a round) sit beside master/head. C-logs takes two strict jobs a round (master+head, then aa) to fit 10 minutes;
  the stage split runs 20 runs per query (t9: 30) for the same reason.

- Site E reverted, one piece kept on its own: the resolver walks each shard's node names (`Node::get_node` per name, in
  order) instead of building `resolve_nodes`' vector of vectors first; that public static had one caller. Simpler (-19
  lines, one fewer API), identical by construction, no speed claim; its value tests are the two read tests in
  tests/test_node.cc (a read names the shards its paths parse to; a read follows a shard-count change). Not kept:
  Endpoint::normal and the relative-name fast path (more code, speed only), the parse-once through pass_gates and
  wide_search (a signature change made for speed). E1 was already gone, so restoring the files to
  Xapiand:3a438929b's, not `git revert` (which would bring E1 back), is the revert.
- r4's arm is bin/xapiand-S-3a438929b, the A/B's head arm: the head's src differs from it only by the kept node walk.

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
