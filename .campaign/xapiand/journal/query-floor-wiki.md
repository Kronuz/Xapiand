# query-floor-wiki: journal

State: ready for review (r7 at the master merge Xapiand:2efe3567f, code Xapiand:908ef1c2a: suite 9baa1e, stage split 5418a6, p2 09157b and edcfaf passed; earlier rounds kept as "earlier" rows)
Quest: .campaign/xapiand/quests/query-floor-wiki.md (the lead's; never edit it)

Keep this current and commit it with the work, so a fresh contributor can continue. `campaign
status` reads State and the first step under Next. State is one of: working, waiting on jobs <ids>,
ready for review, fixing <findings>, blocked on <who>: <what>.

## Doing

One entry (a `-` bullet) per step, newest last; the live part of this journal (State, Next, Evidence,
open findings) stays under about 150 lines: `campaign journal <id> --trim` moves old entries out.

- r7 (after indexing-throughput landed): `git merge master` at Xapiand:2efe3567f, clean (the revert left this branch
  no search_views.cc hunk; master's is restore_database_view, the write path). Final-head evidence at the merge.

## Next

1. Read r7's jobs when they end: suite 261224-125355-9baa1e (A1); A2b p2 split, S 261224-125416-09157b and X
   261224-125418-edcfaf (out `$Q/r8/p2`, read as p2 was; a CPU-speed-limit exit 124 reruns that half alone); A2 stage
   split at the merge 261224-125430-5418a6 (builds bin/xapiand-S-908ef1c2a; out `$Q/r8/stage`, read with
   `$Q/r5read.py stage` as 8d9d35). A failed suite test: compare with hunt.md first (cluster flakes, test_node ack_none).
2. Tabulate r7 in docs "r7" (stage split at the merged head beside r5's 8d9d35; p2 beside e3), then State "ready for
   review" for the lead's landing; A3 stays query-floor-table's (converge split).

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
| A1 (merged head, r7) | suite 261224-125355-9baa1e at Xapiand:908ef1c2a; p1 at fd94be68d 261223-233120-b1459b (exit 0; profpair.sh on pinned binaries S fix 2 444ba0a3d, S bump b8ba49455, X: no head code in it, so it holds at the merge; docs "A1") |
| A2 (merged head, r7) | stage split at the merge 261224-125430-5418a6 (bin/xapiand-S-908ef1c2a, the head's own binary; r5's 8d9d35 again, docs "r5" "Per stage", "r6" p8 261223-191226-b009c9) |
| A2b (merged head, r7; untagged: the tool has no A2b) | p2 split in two: S 261224-125416-09157b, X 261224-125418-edcfaf (profcorpus.sh, C-logs agg, pinned S b8ba49455 and X; docs "e3", g1-g5) |
| earlier A3 (r6 change 5, reverted at Xapiand:95a94b7e5: no win; docs "r6") | identity 261223-231600-b56b9c (C-wiki), 261223-231605-7273e5 (C-logs); A/B rounds 261223-231608-9c3136 -231610-0c4688 -231612-0b5b97 -231614-c6df47 -231616-4a0c19; build 261223-193954-35e2e6 (bin/xapiand-S-a568c7d2e) |
| earlier A2 (r6 profile p8, docs "r6") | 261223-191226-b009c9 (phrprof.sh: S and X up at once, both clients interleaved over 30 rounds, then `sample` per arm, client, phrase class): the excess is libmalloc's medium `madvise` in Request::decode's DOM free, not the engine |
| earlier A3 (r5 result, D224; docs "r5" "A3's result") | not met at and/phrase p50: strict median head/X and/count 0.91, and/search 0.92, phrase/count 0.91, phrase/search 0.90; final 0.788, 0.8005, 0.885, 0.817; phrase/count p99 final 1.155 (strict median 0.77); every other C-wiki class and the C-logs agg cells meet (jobs in the next row) |
| earlier A3 (r5 identity of the instrument, D224) | C-wiki 261223-143831-adff3e, C-logs 261223-143835-968395 (idcheck.sh: request bytes and S/X responses, latclient against the driver's client) |
| earlier A3 (r5, latclient; docs "r5") | builds master 261223-143151-ebc0a2 (bin/xapiand-S-c1c18c6da), head 261223-143155-b1c636 (bin/xapiand-S-6e4ad7839); strict rounds 1-5 in order (wiki: master, head, aa; logs: master and head; logs: aa) 261223-143856-8d9d35 261223-143859-69a8c6 261223-143901-03b8a5 261223-143903-233188 261223-143905-3c18ba 261223-143908-f158d5 261223-143910-66c0a0 261223-143912-b8789f 261223-143915-3272fe 261223-143917-60511e 261223-143920-e17860 261223-143923-547749 261223-143925-b50f45 261223-143928-2cb311 261223-143930-e8bbae 261223-143933-952cd7; exclusive finals wiki 261223-143944-696471, logs 261223-143947-e7a2fd |
| earlier A2 (r5 per-stage split with latclient; docs "r5" "Per stage with the C client") | stage 261223-143856-8d9d35 (exit 0, at 32bd28b59 = the head's code): phrase's Operation-Time is where S spends time X does not (+0.025/+0.034 ms); and/count below X in every stage. Measurement, not tagged; its final-head rerun is af737f (row A2, final head) |
| earlier A1 (suite at the merged head) | 261223-143954-148a11 failed (exit 8, only cluster_cert_renewal_process_exchange `node1 logs node 4 down`, the cluster-flakes class); the lead's rerun 261223-185026-0f27b1 |
| earlier A1 | profile p1 261221-130004-163c61 (docs "A1"); e1 261221-131318-00dcb9, -131319-9b375e, -131320-4f1b07, -131321-21ff16, -131323-cc2e9e; p3 261221-131324-05532a; builds 261221-131019-28d2e0, -131317-b7a3cb, 261221-152049-c649c1, -152051-db7b07; e2 (docs "e2", all done) 261221-152053-c7d818, -160233-e8ae70, -160248-d154cb, -160250-0c4a4e, -160252-510a9d, -160254-b013c9, -160256-33466c, 261221-164519-b9bffb, -164520-e2b299; suite 261221-180638-ce5d28 |
| earlier A1 (r3 revert, kept node walk) | 261223-103254-326971 (passed at f718bf93c, code = Xapiand:ecac0a647) |
| earlier A2 (r4, per stage; docs "r4") | t9 261223-103148-7d7e5b, p7 261223-103155-eabaaa |
| earlier A3 (r3 site E, done: not resolved, reverted at Xapiand:ecac0a647; docs "ab/e") | identity 261223-092108-d7ca18, 261223-092110-190ad1; A/B ab/e 261223-092111-7c8af4, -092112-3771a1, -092113-f5006a, -092115-ad1ae1, -092116-2160d2 |
| earlier A2 (r3 site E) | profile p6 261223-092041-b82942; build 261223-092017-ff5e1b |
| earlier A1 (site E suite, at E's code, reverted) | 261223-092231-b018a3 (passed at 26bf50359) |
| earlier A3 (r3 E1, done: not resolved, reverted at Xapiand:eafa425e7; docs "r3") | identity 261223-063719-dd791c, 261223-063722-0ff83d; A/B ab/e1 (abroundn.sh 15) 261223-063729-f7895e, -063733-d86ef0, -063740-5f8648, -063747-54ee0a, -063751-d81e7d |
| earlier A2 (r3, done; docs "r3") | t7 261223-063725-4a06fd; t8 261223-074907-922394, -074908-23aea8, -074910-52c2bc, -074911-392bcc, -074912-c931aa; build 261223-063716-93df47; site E's split from p5 261223-033939-4cf485 |
| A4 [artifact] | `docs/perf/query-floor-wiki.md` (sections "A1" and "Decisions on changes 1-3"): no change in prospect, termdict, automata or strata; every change is in Xapiand, so no pin commit. None left unlanded. |
| earlier A3 (r2 change 4, done: not resolved, reverted at Xapiand:a18664ece; docs "ab/c4") | identity 261223-041047-ccce01, 261223-041050-5e9369; A/B ab/c4 261223-041052-a9225a, -041055-1a9c79, -041057-e0d8e2, -041059-4a057d, -041101-d790aa |
| earlier A2 (r2, done; docs "r2") | p5 261223-033939-4cf485, t5 261223-033940-406906, t6 261223-040944-d490a3; class bound ab/nm 261223-043256-f77cd3, -043257-3fce5a, -043258-c32df4, -043259-6001d1, -043300-cbfca8; agg_stats p99 attribution g1-g5 261223-033941-391e12, 261223-040946-fd33e8, -040949-fec737, -040952-932d87, -040954-189f61 |
| earlier A2 | profile p4 261221-192302-b820a3 (head, X, per class) and probe t2 261221-192302-8b17c5 (c1, c2, X; unsampled CPU): docs/perf/query-floor-wiki.md "A2 per class"; site R's share, docs "Probe r1": build 261221-204357-52a89d, identity 261221-204408-8aaad5, 261221-204411-3c61c6, t3 261221-204413-578a5a, A/B r1 261221-204415-72355f, -204417-be0fc2, -204420-48ceb5, -204422-8e5e03, -204424-e9da99, t4 261221-214006-f062b1; probe t1 261221-131325-da7c4a and profile p1 261221-130004-163c61 (docs "A2", "A1") |
| (build) | head binary 261221-180543-cc2c90 (bin/xapiand-S-e9b56bd9e, code = Xapiand:3b7464d6b = the merged head's src) |
| earlier A3 | identity 261221-180626-1fd96f (C-wiki kept set), 261221-180632-b4392a (C-logs agg): bodies master rebuild -> c1 -> c2 -> c3 -> head; timing part open (`and`/phrase p50, phrase p99) |
| earlier A2b | profile p2 261221-130148-dbb100; e3 (docs "e3", done) 261221-164521-c99861, -164523-42dc1e, -164524-b136c2, -164526-51c28e, -164527-91837b |

Examined, not evidence: r7 replaced the fd94be68d final-head jobs (change 5's code): suite 261223-233207-036bf7
(exit 0), stage 261223-233115-af737f (exit 0, change 5's binary bin/xapiand-S-a568c7d2e, not the reverted head's), identity
261223-231600-b56b9c and -231605-7273e5 (exit 0, change 5's identity: moot after the revert), p2 261223-233149-0e2720
(exit 124: quiet's CPU speed limit at 86% in the X arm, the command itself exit 0; split in two at r7); suites 261223-143954-148a11 (exit 8, cluster_cert_renewal_process_exchange) and the lead's rerun 261223-185026-0f27b1 (exit 8, test_serialize_validation_date_http, cluster_process_fanout, cluster_parity_delete_removed), replaced by 036bf7; CI run 51477917739 at 00416dcfd red only on test_node's test_ack_none_answers_at_placement_and_linearizable_reads_wait_for_it under ASan+UBSan (the master flake hunt.md line 752); suite 261223-063759-4bc9c6 at db49cd393 (E1, reverted): failed only cluster_process_cold_lagging `node3 stops`, the master flake hunt.md records (line 709); the next code round's suite replaces it; p4's first run 261221-180650-9a556b (exit 125, the slot moved under it), superseded by b820a3; t2's first run 261221-180648-31a283 (exit 0, its files overwritten by the rerun 8b17c5); e2 5a first try 261221-160259-368561 (exit 124, CPU speed limit); -160302-64e65c and e3 -160306-b745c6, -160309-0cb4a5, -160311-a8ea12, -160313-ac4a55 skipped after it; CI run 50902102058 red on test_loop_yield under TSan (known flake, loop-yield-tsan).

Criteria at Xapiand:42f8dd8e0 (src = master's + the node walk): A1 located and done in docs, suite rerun the lead's;
A2 done (p4-p7, t2-t9, r5's stage split); A2b done (e3, g1-g5; r5: both cells meet at every reading); A3 identity done
per change and for latclient, timing not met at and/phrase p50 (r5); A4 row above.

## Result

What lands here: changes 1-3 (early), the records view and the resolver's node walk. r6 change 5 (Request::decode's
DOM in a 4 KiB frame buffer, Xapiand:a568c7d2e) is reverted at Xapiand:95a94b7e5: its A/B shows no win. A1 located (docs "A1": no other repository's function holds the bump's
cost; per-request medium frees, taken by changes 1 and 2), A2 per class and per stage (docs "A2 per class", "r4",
"r5", "r6"), A2b (docs "e3", g1-g5, r5). r6's cause of phrase's Operation-Time excess: libmalloc's medium-zone
`madvise` when the 64 KiB rapidjson pool chunk is freed per request (p8, 261223-191226-b009c9; docs "r6").

For query-floor-table (A3, measured on master after this lands; `$S` = /Users/kronuz/code/Kronuz/Xapiand/.scratch/xapiand,
`$Q` = $S/query-floor-wiki, kept for it):
- Instrument (D224): `harness/latency/ab.sh` (latclient, README there) with `--ref CH=Xapiand:ec4e6d937` (harness)
  and `--ref SF=Xapiand:37f4fec42` (speed-floor's closing_floor.py); data `$S/speed-floor/data`; X `$Q/bin/xapiand-X`.
- Corpora: C-wiki 50k (`$S/speed-floor/data/queries/wiki.kept.jsonl`), C-logs 200k (`logs.kept.jsonl`), `--runs 3`.
- Round: `sh harness/latency/ab.sh $S/speed-floor/data $Q/bin/xapiand-X OUT ROUND CORPUS 3 QUERIES master=BIN head=BIN
  aa=BIN`, strict, 10 min; C-logs in two jobs a round (master+head, then aa). Five strict rounds and one exclusive
  final (master and head) per corpus. Readers: `harness/latency/abread.py`, `$Q/r5read.py wiki|logs|stage`,
  `$Q/r6ab.py wiki`; finals with closing_floor.py report at SF.
- Identity first: `sh $Q/idcheck.sh OUT CORPUS QUERIES base=BIN new=BIN` (light; refs as above).
- Binaries: `$Q/buildq.sh` as a job's `--build` (Release, -G Ninja, copied to `$Q/bin/xapiand-S-<commit9>`).
  Before = master Xapiand:c1c18c6da (`bin/xapiand-S-c1c18c6da`, build 261223-143151-ebc0a2); r5 head
  Xapiand:6e4ad7839; change 5 Xapiand:a568c7d2e (build 261223-193954-35e2e6). After = master once this lands.
- r6 change 5's A/B (C-wiki, base 6e4ad7839 vs c5 vs c5 again): 261223-231608-9c3136, -231610-0c4688, -231612-0b5b97,
  -231614-c6df47, -231616-4a0c19, read with `$Q/r6ab.py wiki`; its result is query-floor-table's.
- r5's reading of A3 (docs "A3's result"): misses at p50 and/count 0.91, and/search 0.92, phrase/count 0.91,
  phrase/search 0.90 (strict median head/X; A/A 0.87-1.16); every other cell meets.

## Messages

- msg-8 (lead: stop-registry-task edits src/manager.cc): this quest has no edit to src/manager.* (E1 was reverted at
  Xapiand:eafa425e7) and plans none.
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

- r7: change 5 stays reverted (Xapiand:95a94b7e5), against the lead's "change 5 stays" (which read Next 1's identity
  rule, written before the A/B was read): identity passed, but the five strict rounds read c5/base 1.10-1.27 at p50 on
  every C-wiki class beside an A/A of 0.84-0.98, no win (D198: one change, A/B beside an A/A, the third loser stops).
  A no-win change is reverted, as changes 4, E1 and site E were. Restoring it is one revert of 95a94b7e5 if the lead
  rules otherwise; the stage split would then rerun with its binary.
- r7's merge does not change what the profiles measured: p1, p2 and p8 run pinned binaries (444ba0a3d, b8ba49455,
  6e4ad7839, X), and the merged head's src differs from bin/xapiand-S-6e4ad7839's only in master's 11 files
  (restore_database_view and DocIndexer::commit on the write path, shard.cc/pool.h restore slices, cluster root
  membership); none is on the search request path the bench runs. The stage split still reruns on the head's own binary.

- No master merge at this head: master's 9 files are cluster code and records, and indexing-throughput must land first
  and changes src/server/search_views.cc; one merge after it, with the suite again. The final-head jobs run at
  fd94be68d and stay valid at that merge (main's code).
- A2b's job is tagged `--for A2`: the tool reads the quest's criteria as A1, A2, A4.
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
