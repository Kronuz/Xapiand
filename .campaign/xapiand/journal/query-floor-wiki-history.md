# query-floor-wiki: journal history

Doing entries trimmed from the journal, oldest first.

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


- r3 closed: ab/e (7c8af4 3771a1 f5006a ad1ae1 2160d2, all exit 0) straddles 1.0 on 15 of 16 cells; E leads 1, 3, 5
  and the corrected gmean is 0.983 at p50 (0.735-1.355). Site E is the second loser (by site). Reverted at
  Xapiand:ecac0a647, the resolver's node walk kept (Rulings). Docs "ab/e".

- r5 (D224): master merged (Xapiand:a87d28b5a); latclient and its driver shim under harness/latency/ (README.md),
  Xapiand:6e4ad7839. Smoke in the worktree under quiet light (light numbers, not evidence): identity C-wiki 976
  request byte streams equal, 684 responses equal on S and on X; ab.sh and stage.sh ran end to end. All r5 jobs
  queued (Evidence); results go to the shared scratch's r5/ (Q=.scratch/xapiand/query-floor-wiki in the home).


## Rulings, r1-r2 (moved from the journal)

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

## For the lead, r3-r4, and criteria at Xapiand:eafa425e7 (moved from the journal at r5)

- r3: site E resolves no win (ab/e, docs "ab/e"); second loser by site. Reverted at Xapiand:ecac0a647; kept the
  resolver's node walk (simplification, identity unchanged; Rulings).
- r4 (docs "r4", t9 261223-103148-7d7e5b, p7 261223-103155-eabaaa; p5 beside it): of and/count's client 0.352 ms
  (mean), 0.172 is the Python driver's own CPU (same in X), 0.032 loopback and server outside its window, 0.148 the
  server window (0.040 resolve+serialize, 0.108 open+parse+search). phrase/count: 0.368 = 0.175 + 0.044 + 0.150.
  S's server CPU already equals X's on and/count (0.203 / 0.267 unsampled).
- Third site: none can. 0.8 needs a 0.091 ms cut on and/count (0.367 -> 0.276), 0.092 on phrase/count (0.347 -> 0.255),
  0.087 on phrase/search: 61%/61%/44% of S's whole server window. The largest stage, routing and resolve, is 0.043-0.058
  ms unsampled: removed whole, and/count reaches (0.367-0.058)/0.345 = 0.90, phrase/count (0.347-0.058)/0.319 = 0.91;
  at X's cost 0.92-0.96. phrase/count's 0.8 target (0.255) is below a missing-id GET at the same client (S 0.268, X
  0.260). All of S's excess over X combined (three components: resolve, http library, engine) is 0.06-0.14 ms CPU,
  an upper bound of 0.66-0.86 that needs every stage cut at once.
- Recommendation: rule A3 for the sub-0.4 ms classes at this client unreachable by a site (a Decisions row), or change
  the instrument (a C client, or server-window S/X), the owner's call as a gate change (Blocked on).

Criteria at Xapiand:eafa425e7 (src = Xapiand:3a438929b's): A1 located and done in docs (the next code round needs its
suite); A2 done (p4, p5, t2-t8; docs "A2 per class", "r2", "r3"); A2b done (e3, g1-g5: both cells meet 0.8 on every
arm); A3 identity done per change, timing open: at the head p50 `and` 0.92-1.01, phrase 0.94-0.97, phrase p99 1.00,
against 0.8; the release floor needs the A3 table at the gate's procedure (five strict rounds, one exclusive) once a
change set reaches 0.8; A4 row above.

## Rulings, r3 E1 (moved from the journal at r5)

- E1 dropped from site E (its code reverted again, its test removed): `Server::shards` answers `closed` on a node that
  is its own root (src/cluster/server.cc), so a closed cluster of one, the bench's node and test_node's, records no
  shards and never takes E1's branch. Its parked test failed in the worktree on exactly that (recorded empty), and p5
  shows `Server::shards` with no callee (the early return). ab/e1's 5-8% lean was therefore noise; E1 changes only a
  real cluster's read, which no test in the set can reach. No fails-without job at E1 reverted: there is nothing
  for it to fail on.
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
- r4 done (docs "r4"; t9 and p7 exit 0, no CPU-limit note): per-stage wall split, head (bin/xapiand-S-3a438929b) against X: t9 261223-103148-7d7e5b
  (reqstage.sh: client send/wait/read and CPU, Response-Time, Operation-Time, server CPU; S X X S), p7
  261223-103155-eabaaa (profclass.sh as p5, strict). Smoke ran in the worktree under quiet light (light numbers).

- r5 read (docs "r5": per stage with the C client, A3 before and after, A3's result): every r5 job exit 0 except the
  suite 261223-143954-148a11 (cluster_cert_renewal_process_exchange, the lead's rerun 261223-185026-0f27b1). Reader
  `$Q/r5read.py wiki|logs|stage` beside abread.py; finals via closing_floor.py at Xapiand:37f4fec42. Docs and journal
  only, one commit.

- r6 close (A3 split to query-floor-table by the converge rule): change 5's identity run locally under quiet light at
  Xapiand:a568c7d2e's binaries (iteration, not evidence): C-wiki base -> c5 0 of 876 bodies differ, C-logs 0 of 1290;
  change 5 stays. Final-head evidence queued at fd94be68d (A1 p1 again, A2 stage split, A2b p2 again, the suite).
  No master merge here: indexing-throughput lands first and changes search_views.cc, so the one merge waits for it.

- r6 A/B read, change 5 reverted (Xapiand:95a94b7e5): `$Q/r6ab.py wiki` over 9c3136..4a0c19, c5/base p50 1.10-1.27
  on every C-wiki class against an A/A (c5 again / c5) of 0.84-0.98: no win, the third loser in a row (D198).

## Evidence of rounds r1-r6 (moved from the journal at r7, 2026-12-24)

| Criterion | Evidence |
|---|---|
| earlier A-3 (r6 change 5, reverted at Xapiand:95a94b7e5: no win; docs "r6") | identity 261223-231600-b56b9c (C-wiki), 261223-231605-7273e5 (C-logs); A/B rounds 261223-231608-9c3136 -231610-0c4688 -231612-0b5b97 -231614-c6df47 -231616-4a0c19; build 261223-193954-35e2e6 (bin/xapiand-S-a568c7d2e) |
| earlier A-2 (r6 profile p8, docs "r6") | 261223-191226-b009c9 (phrprof.sh: S and X up at once, both clients interleaved over 30 rounds, then `sample` per arm, client, phrase class): the excess is libmalloc's medium `madvise` in Request::decode's DOM free, not the engine |
| earlier A-3 (r5 result, D224; docs "r5" "A-3's result") | not met at and/phrase p50: strict median head/X and/count 0.91, and/search 0.92, phrase/count 0.91, phrase/search 0.90; final 0.788, 0.8005, 0.885, 0.817; phrase/count p99 final 1.155 (strict median 0.77); every other C-wiki class and the C-logs agg cells meet (jobs in the next row) |
| earlier A-3 (r5 identity of the instrument, D224) | C-wiki 261223-143831-adff3e, C-logs 261223-143835-968395 (idcheck.sh: request bytes and S/X responses, latclient against the driver's client) |
| earlier A-3 (r5, latclient; docs "r5") | builds master 261223-143151-ebc0a2 (bin/xapiand-S-c1c18c6da), head 261223-143155-b1c636 (bin/xapiand-S-6e4ad7839); strict rounds 1-5 in order (wiki: master, head, aa; logs: master and head; logs: aa) 261223-143856-8d9d35 261223-143859-69a8c6 261223-143901-03b8a5 261223-143903-233188 261223-143905-3c18ba 261223-143908-f158d5 261223-143910-66c0a0 261223-143912-b8789f 261223-143915-3272fe 261223-143917-60511e 261223-143920-e17860 261223-143923-547749 261223-143925-b50f45 261223-143928-2cb311 261223-143930-e8bbae 261223-143933-952cd7; exclusive finals wiki 261223-143944-696471, logs 261223-143947-e7a2fd |
| earlier A-2 (r5 per-stage split with latclient; docs "r5" "Per stage with the C client") | stage 261223-143856-8d9d35 (exit 0, at 32bd28b59 = the head's code): phrase's Operation-Time is where S spends time X does not (+0.025/+0.034 ms); and/count below X in every stage. Measurement, not tagged; its final-head rerun is af737f (row A2, final head) |
| earlier A-1 (suite at the merged head) | 261223-143954-148a11 failed (exit 8, only cluster_cert_renewal_process_exchange `node1 logs node 4 down`, the cluster-flakes class); the lead's rerun 261223-185026-0f27b1 |
| earlier A-1 | profile p1 261221-130004-163c61 (docs "A1"); e1 261221-131318-00dcb9, -131319-9b375e, -131320-4f1b07, -131321-21ff16, -131323-cc2e9e; p3 261221-131324-05532a; builds 261221-131019-28d2e0, -131317-b7a3cb, 261221-152049-c649c1, -152051-db7b07; e2 (docs "e2", all done) 261221-152053-c7d818, -160233-e8ae70, -160248-d154cb, -160250-0c4a4e, -160252-510a9d, -160254-b013c9, -160256-33466c, 261221-164519-b9bffb, -164520-e2b299; suite 261221-180638-ce5d28 |
| earlier A-1 (r3 revert, kept node walk) | 261223-103254-326971 (passed at f718bf93c, code = Xapiand:ecac0a647) |
| earlier A-2 (r4, per stage; docs "r4") | t9 261223-103148-7d7e5b, p7 261223-103155-eabaaa |
| earlier A-3 (r3 site E, done: not resolved, reverted at Xapiand:ecac0a647; docs "ab/e") | identity 261223-092108-d7ca18, 261223-092110-190ad1; A/B ab/e 261223-092111-7c8af4, -092112-3771a1, -092113-f5006a, -092115-ad1ae1, -092116-2160d2 |
| earlier A-2 (r3 site E) | profile p6 261223-092041-b82942; build 261223-092017-ff5e1b |
| earlier A-1 (site E suite, at E's code, reverted) | 261223-092231-b018a3 (passed at 26bf50359) |
| earlier A-3 (r3 E1, done: not resolved, reverted at Xapiand:eafa425e7; docs "r3") | identity 261223-063719-dd791c, 261223-063722-0ff83d; A/B ab/e1 (abroundn.sh 15) 261223-063729-f7895e, -063733-d86ef0, -063740-5f8648, -063747-54ee0a, -063751-d81e7d |
| earlier A-2 (r3, done; docs "r3") | t7 261223-063725-4a06fd; t8 261223-074907-922394, -074908-23aea8, -074910-52c2bc, -074911-392bcc, -074912-c931aa; build 261223-063716-93df47; site E's split from p5 261223-033939-4cf485 |
| earlier A-3 (r2 change 4, done: not resolved, reverted at Xapiand:a18664ece; docs "ab/c4") | identity 261223-041047-ccce01, 261223-041050-5e9369; A/B ab/c4 261223-041052-a9225a, -041055-1a9c79, -041057-e0d8e2, -041059-4a057d, -041101-d790aa |
| earlier A-2 (r2, done; docs "r2") | p5 261223-033939-4cf485, t5 261223-033940-406906, t6 261223-040944-d490a3; class bound ab/nm 261223-043256-f77cd3, -043257-3fce5a, -043258-c32df4, -043259-6001d1, -043300-cbfca8; agg_stats p99 attribution g1-g5 261223-033941-391e12, 261223-040946-fd33e8, -040949-fec737, -040952-932d87, -040954-189f61 |
| earlier A-2 | profile p4 261221-192302-b820a3 (head, X, per class) and probe t2 261221-192302-8b17c5 (c1, c2, X; unsampled CPU): docs/perf/query-floor-wiki.md "A2 per class"; site R's share, docs "Probe r1": build 261221-204357-52a89d, identity 261221-204408-8aaad5, 261221-204411-3c61c6, t3 261221-204413-578a5a, A/B r1 261221-204415-72355f, -204417-be0fc2, -204420-48ceb5, -204422-8e5e03, -204424-e9da99, t4 261221-214006-f062b1; probe t1 261221-131325-da7c4a and profile p1 261221-130004-163c61 (docs "A2", "A1") |
| earlier A-3 | identity 261221-180626-1fd96f (C-wiki kept set), 261221-180632-b4392a (C-logs agg): bodies master rebuild -> c1 -> c2 -> c3 -> head; timing part open (`and`/phrase p50, phrase p99) |
| earlier A-2b | profile p2 261221-130148-dbb100; e3 (docs "e3", done) 261221-164521-c99861, -164523-42dc1e, -164524-b136c2, -164526-51c28e, -164527-91837b |
