# query-fixed-cost review: design

Commit: 89e1a60a6
Verdict: CHANGES
Date: 2026-12-24

APPROVE: lands as is, at this commit's code, with no blocking finding. CHANGES: lands once each
blocking finding's fix and its test pass the suite at the fixed commit; with only nits, an APPROVE.
REJECT: the approach is wrong; the quest is re-planned. APPROVE pending J1 J2: an APPROVE once the
named jobs pass (a fails-without job by failing); the tool settles it, CHANGES naming a job that does
not pass, and reads it pending until then. A job still running is never a gap, nor a CHANGES. A
re-check after an APPROVE covers the diff since that APPROVE's commit; a new class outside the diff is
a new quest or a hunt row, not a CHANGES.

## Evidence I relied on

- Strict job 261224-193625-6f1c97 (done, exit 0; four rotated passes of s, sp, x, xp on C-wiki 50k) and its kept
  passes in `.scratch/xapiand/query-fixed-cost/r1/stamp/*.json` on the quest worktree. Builds 261224-193614-609c6b (S),
  261224-193624-3bf0e1 (SP), 261224-193615-fb99ff (XP), all done exit 0. The probe branch Xapiand:992171d02 is S's
  base (b682b5fea) plus `qfc_probe.h` and stamps in `handler.cc` and `search_views.cc` only (`git diff --stat
  639b81c20 992171d02 -- src`), so SP differs from S by the stamps alone.
- Both X binaries report 1.0.0-alpha.11 and link the same libraries (`otool -L`); they differ by 536 bytes. The plain X
  is query-floor-wiki's `xapiand-X` (built 2026-12-08), not a build from qfc_build.sh's tree.

## What I checked myself

Scripts in `/Users/kronuz/code/Kronuz/Xapiand-wt/xapiand/query-fixed-cost/.scratch/xapiand/query-fixed-cost/review/`
(`.purpose` kept). Both re-read r1's stamps with stampread.py's own attribution; neither measures anything.

- `bandsplit.py`, job 261224-202657-ceb5f5 (light, done): the stage split over the requests whose wall sits in the
  p40-p60 band of their class and arm, beside the all-request mean the draft uses. It also counts the threads per
  request: SP 1 in every request, XP 2 in every request.
- `perquery.py`, job 261224-202835-55308b (light, done): the engine stage and wall per kept query (median of its 40
  draws), S against X.

What the band and the per-query medians show (us, S then X):

| class | engine, all-request mean (the draft) | engine, p40-p60 band | per-query engine S/X: p50, S slower on |
|---|---|---|---|
| and/count | 102.3 / 120.9 | 90.1 / 61.5 | 1.63, 27 of 40 |
| and/search | 126.9 / 127.0 | 111.9 / 67.3 | 1.84, 30 of 40 |
| phrase/count | 120.5 / 64.5 | 109.6 / 62.6 | 2.02, 25 of 26 |
| phrase/search | 128.4 / 65.7 | 153.7 / 75.3 | 2.08, 25 of 26 |

The and/search hits stage at the band is 124.5 in S against 147.9 in X: S's hits already cost less than X's.

I also read the sites behind each change: `pass_gates` and `resolve_index_endpoints` (search_views.cc:2961-3076),
`IndexGates::pass` (index_delete.cc:198-212), `wide_search::resolve`, `XapiandManager::resolve_index_endpoints_impl`
(manager.cc:1818-1880), `IndexResolverLRU::resolve_index_endpoints` and `invalidate_settings` (index_resolver_lru.cc
756-830), index_delete's `forget_caches` (index_delete.cc:391-397), docs/mechanisms/index-delete.md "Nested indexes and
shards", `get_schema` (handler.cc:374-386) and `Schema::check_stop_words` (schema.cc:437-453), the latency summary
(search_views.cc:367-373), `process_header`'s Accept (search_views.cc:473-520), and harness/latency/idcheck.py.

## Findings

| ID | Blocking | Kind | Introduced | Finding | Evidence | Fix | Class | Regression |
|---|---|---|---|---|---|---|---|---|
| F1 | yes | defect | this branch | The S-against-X split compares means, and X's means carry X's tail (and/count X mean 222.8 us, p50 167.0). At the p50 the targets are stated at, S's `and` engine is slower than X's, not "15% faster": 90.1 against 61.5 us at the band, the median query 1.63x X's and slower on 27 of 40 (and/search 1.84x, 30 of 40). S's and/search hits stage (124.5) is already below X's (147.9). So the `and` classes miss in the engine, like phrase, and the draft's levers for them (hits batched per shard, MsgPack to JSON for hits, "10-20% off the `and` engine") aim at the wrong stage. | jobs 261224-202657-ceb5f5, 261224-202835-55308b; design "Answer" item 2 and "Reachability" | Restate the stage tables and the reachability at the p50 (the band or per-query medians; the review's scripts do it from r1's passes, no rerun) and keep the means beside them. Recompute every class's "gap left" from p50 stages. | stage split at the target's percentile | |
| F2 | yes | gap | this branch | S's own probe adds 12-22 us at p50 on phrase (sp 228.0 against s 206.5 on phrase/count; 0.5-2 us on `and`), and its place is not found. The phrase engine gap (56-63 us) is read from SP. If that overhead sits in the engine stage, the gap is 25-47 us at the band, and whether phrase/count meets after engine parity turns on it (it needs 58 us). | r1 table.md "Client wall"; job 261224-202657-ceb5f5 | Find where SP's phrase overhead lands: an SP arm that stamps only M_ENG and M_SRCH, or s's Operation-Time against sp's per class. State the phrase engine gap as the range it leaves. | probe overhead located | |
| F3 | yes | defect | this branch | Change 5's resolved-route cache is rejected as drafted. (a) `pass_gates` is a wait, not a value: `IndexGates::pass` waits while a delete holds or awaits the path (index_delete.cc:198-212), so a cached pass lets a read run inside a delete. (b) The resolver already is a cache, `IndexResolverLRU`, whose `epoch_` `invalidate_settings` bumps (index_resolver_lru.cc:823), and index delete calls it through `forget_caches` (index_delete.cc:393-397). A route cache above it is a second cache for one mechanism. (c) The stamps put S's excess over X in the gates: X_EXP>X_GATE 3.0-4.5 us, while S's resolve (X_GATE>X_RES 3.7-5.2) equals X's whole lookup (X_QF>X_RES 3.8-4.9). | r1 table.md gap rows; files cited | Replace change 5 with two changes. First, a read fast path in `pass_gates`: return before building the path list when `removes_` is 0 and no record read is due. That is the acquire load `pass` already makes, so it saves about 3 us with no new state. Test it with a read during a pending delete (it still waits) and a delete of `twitter` with `twitter/user` live. Second, a cheaper `IndexResolverLRU` hit that keeps its epoch. If a route cache stays, write its lifecycle table first. Its key: `epoch_` (settings, deletes); the node table's activity (`Node::is_active` per shard, index_resolver_lru.cc:784-800); in a cluster the root record's version (manager.cc:1829); the exact normalized path (deleting `twitter` never touches `twitter/user`). It never covers pattern paths, whose expansion reads the root's records with no epoch, and never the gates. | no second cache over the resolver | |
| F4 | yes | gap | this branch | A2's identity tool does not do what the draft says. harness/latency/idcheck.py compares the harness client with latclient against one binary at a time, status and body with timing keys dropped (idcheck.py:125-150). It never compares one build with another and never compares headers. The kept queries are also static reads: they cannot show a cache (changes 3 and 5, change 4's Accept set) going stale after a settings change, a delete or a recreate. | idcheck.py:1-12, 125-150 | Name a cross-build check: the same data and plan against the before and after binaries; status, headers less Response-Time, Operation-Time and Date, and body bytes equal. Give it a fails-without (one changed byte fails it). For each cached change, name a mutation sequence test: settings PUT then read; delete, recreate with other types, then read; nested `twitter` and `twitter/user`. | identity proved across builds | |
| F5 | yes | gap | this branch | A3 cannot pass from this quest by the draft's own verdict, and the draft refutes D230's premise ("the cause is the per-request fixed cost"). With F1 the `and` classes join phrase in the engine. At the band: and/count needs 41 us (engine gap 29, fixed cost about 12-19 after the corrections below), and/search 72 (engine 45 plus fixed cost leaves 8-15 us), phrase/count 58, phrase/search 94. | D230 (PLAN.md:430); F1; design "Reachability" | The lead rules. One option: A3 becomes this quest's own fixed-cost target (S's server fixed cost at the p50 cut by the measured sum of the changes, the final table stated, 0.8x not gating), and 0.8x moves to the engine quests below and speed-floor. The draft states the case for that ruling. | criteria the quest can meet | |
| F6 | yes | gap | this branch | The Outcome and A3 include the C-logs agg_terms p50 and agg_stats p99 cells (0.80-0.82x, within their spread). The design neither splits them nor says whether its fixed-cost changes close them. They are the cells fixed cost alone may reach. | quest Outcome; design "Reachability" (C-wiki only) | Add both cells to the reachability: their p50 and p99 against the target and the predicted cut. Use a stamp run of the two classes if the arithmetic from query-floor-table's numbers does not settle it. | criteria the quest can meet | |
| N1 | no | gap | this branch | Change 3's 4-6 us cut is the whole schema stage, and the stamps do not support it. `SchemasLRU::get` stays, and `check_stop_words` already memoizes per schema (`verified_schemas`, schema.cc:445-453). X pays 2.8-6.6 us for the stage; S's excess is 1.0-1.9 us on count and about 0 on search. A shared Schema belongs on SchemasLRU's entry, so `forget` and a schema update drop it, and serves reads only (writers mutate `mut_schema`). | r1 schema rows; files cited | Split the stage (get against construct) and predict the delta. | | |
| N2 | no | nit | this branch | Change 6 adds a per-reactor scan beside the timer L_TIMED_VAR uses. That is a second timer mechanism (stash is the owner's design: reuse before new timers), and X pays the same stage (4.7-4.9 against S's 3.8-4.9). Owner's call: keep L_TIMED_VAR and cheapen its arm and cancel, measured, or the scan with its lifecycle table. | search_views.cc:3621-3651 | | | |
| N3 | no | nit | this branch | Change 7 (about 200 lines for 3-5 us) opens a second input path into QueryDSL, and S's body decode equals X's (4.7 against 4.7 on and/count). Drop it, or speed up the one JSON-to-MsgPack decoder. | r1 body decode row | | | |
| N4 | no | nit | this branch | Change 1 changes the floor only, outside the missed classes. Every caller of `find_docid_term` (GET, HEAD, DELETE, update) must keep the same 404 bytes. The draft's "headers byte for byte" must exclude Response-Time and Operation-Time. Change 2 is sound: the summary family is never `Remove`d (no `.Remove(` in src). X pays the same stage. | handler.cc:2054; metrics.cc:73 | | | |
| N5 | no | gap | main | S's server CPU per request is 2x X's here (0.423 against 0.205 ms on and/count). query-floor-wiki's A2 (job 261221-192302-8b17c5) measured S at 0.206 against X's 0.239 three days earlier, and its sample profile put S's search at 0.82-0.88x X's on phrase. A doubling of S's CPU since then, with an engine that now reads 1.6-2.1x X's, is a hunt candidate: a per-thread split and a bisect across master since query-floor-wiki's arm. | docs/perf/query-floor-wiki.md:88-123; r1 "Server per request" | | | |
| N6 | no | nit | this branch | The stamps add up to the wall by construction (consecutive gaps on one CLOCK_MONOTONIC), so "accounts for every microsecond" proves bucketing, not completeness. With one keep-alive connection and XP's two threads per request (bandsplit's count), time-window attribution is sound. X's write and wire-out read correctly only as a sum (wire-out -1.5 us). The stage bounds mostly match the changes. Shard lookup should show gates and resolve apart (the stamps exist), and the engine stage lumps Xapiand's adapter (src/engine/strata/search.cc), prospect and strata (the first recommended quest splits it). | stampread.py:96-140; bandsplit thread counts | | | |
| N7 | no | nit | this branch | XP's 16-45 us over plain X does not change S's ranking: it stands on SP, whose `and` overhead is 0.5-2 us. "X pays two handoffs" is confirmed as two threads per request, but their cost is an upper bound and may be near zero: XP's handoff, return and write rows (about 59 us on and/count) are where 45 us of XP's p50 excess can sit. The engine gap is a lower bound whichever row holds it. | job 261224-202657-ceb5f5; r1 walls | | | |

## Recommended quests

Each carries part of D198's 0.8x for the C-wiki classes; this quest keeps the fixed cost (changes 1-4, F3's two
replacements, and 6 if the owner keeps it). Margins are from r1 at the p40-p60 band on this host.

1. `engine-stage-split` (Xapiand, docs, design first). It splits the engine stage (handler.cc:1654, M_ENG>M_SRCH)
   into Xapiand's adapter (src/engine/strata/search.cc, query.cc), prospect's evaluation (postings, positions,
   collect) and strata's reads, per kept query, for and/count and phrase/count at S and X. It reconciles the result
   with query-floor-wiki's "search 0.82-0.88x X" and N5's CPU doubling. A1: the parts sum to M_ENG>M_SRCH within 2%
   per class, strict, at master; each part at file:line and its repository named.
2. `prospect-phrase-cost` (prospect, with a Xapiand pin bump). A1: the C-wiki phrase/count engine stage, the median
   query over the 26 kept, at most X's (today 2.02x; 109.6 against 62.6 us at the band), strict, with phrase/search
   beside it (2.08x).
3. `prospect-and-cost` (prospect, with a Xapiand pin bump). A1: the and/count engine stage, the median query over the
   40 kept, at most X's (today 1.63x, slower on 27 of 40), strict, with and/search beside it (1.84x).
4. `and-search-hits` (Xapiand search_view and strata's document reads; after 3, only if and/search still misses). A1:
   the and/search hits and serialize stages (124.5 plus 22.0 us at the band) cut by the gap 3 leaves, strict, with
   the cross-build identity (F4).
5. `phrase-p99-tail` (Xapiand and prospect; after 2). A1: phrase/count p99 at most 0.8x X's (target 0.278 ms, today
   0.446), its tail requests (above p95) split by stage from the stamp probe, strict.
6. Hunt row, not a quest yet: S's server CPU per request, 2x X's (N5). A1: a per-thread CPU split at master and at
   query-floor-wiki's arm, which names the thread that burns the extra core.

## Not run

No new measurement: every number above re-reads r1's strict passes. I did not locate SP's phrase overhead (F2) or
XP's overhead over X (N7), did not split the schema or engine stages, did not run the C-logs agg classes (F6), and did
not check the per-change line estimates. The next round's required probes: F1's restated tables, F2's location of the
phrase overhead, and F6's agg cells.

## Re-check: design revision (D231)

Commit: 9287980cd
Verdict: CHANGES
Date: 2026-12-24

Scope: `git diff 89e1a60a6..9287980cd -- docs/ .scratch/` on quest/xapiand/query-fixed-cost (the index-delete.md hunk
is master's delete-race-whole, merged at 78ffdecb2; no src/ change), the journal, and the jobs below. Read against
the quest's Outcome, A2 and A3 as D231 rescoped them.

### Evidence I relied on

- r2 strict 261224-205457-8abc11 (s, sp, sp0 on C-wiki), 261224-205458-4210d3 and 261224-205459-7816df (C-logs agg,
  S's arms then X's), all done exit 0; their median reads 261224-204943-106a59 (r1) and 261224-210822-d00c1e (logs),
  done exit 0, and `r2/wiki/median.md`. median.py's band (median.py:120-151) is per class, arm and pass, p40-p60 of
  the wall; its per-query grouping (median.py:189-212) reproduces my round-1 perquery.py (1.63, 27 of 40).
- idproof light 261224-210820-5b1c3a (done exit 0) and the failed 261224-205404-11cdfa: its 146 differences were all
  MessagePack `\xa4took\xcb<8 bytes>`, in the A/A as well as S against SP (its log), so the failure was the mask, and
  the fix (idcross.py:40, float64 or float32 after the `took` key only) masks nothing else.
- query-floor-table's journal (Result): "the final meets every cell" on C-logs, which the design cites.

### What I checked myself

- Probe 261224-212635-bf659b (light, done exit 0), `.scratch/xapiand/query-fixed-cost/review2/mutstatus.py` on the
  quest worktree (`.purpose` kept): idcross.py's mutation sequence against S on an empty data directory, each status
  and body head. The recreate takes effect: `PUT /twitter/ {"number_of_shards": 2}` and `{"user": 7}` both answer 204,
  then `GET /twitter/` shows `number_of_shards: 2` and `user` integer. The four 400s are the text query `user:"kimchy"`
  against the new integer field (`expects a value of type integer`), which is correct. SEARCH and COUNT on a deleted
  index answer 200 with nothing found, so the sequence yields 10 404s, not 16. `twitter/user` reads 200 throughout
  `twitter`'s delete, and `twitter` reads 200 after `twitter/user`'s.
- Code read for Q2: `IndexGates::remove`, `claim`, `pass` and `release` (index_delete.cc:160-232); `pass_gates` and
  `resolve_index_endpoints` (search_views.cc:2961-3077); `Server::shards` and `record` (cluster/server.cc:802-835);
  `ShardMap::stamped`, `fill`, `forget` and the RootChange erase (shard_map.cc:160-206, 585-597); the resolver's
  `store_settings`, `cached_settings`, `resolve_index_settings`, `resolve_index_endpoints` and `invalidate_settings`
  (index_resolver_lru.cc:463-530, 626-848); `resolve_index_endpoints_impl` (manager.cc:1835-1892); index-delete.md's
  gate, nested-index and cache-epoch sections.

### Answers

1. **The band.** A band does not read the median query. It averages whichever requests sit at each arm's p40-p60, and
   that mix differs between S and X. phrase/search shows it most: S's band engine is 153.7 us (r1) and 126.2 (r2),
   against an all-request mean of 128.4 and 113.2 and a median query of 114.8. The band is the right reading for what
   makes up each arm's p50 wall, which is what the targets name. The per-query medians are the like-for-like engine
   comparison. The design gives both, so F1 is closed. Its "the rest" column uses band differences (and/count +28.6,
   phrase/search +78.4), where the per-query medians give +22.0 and +51.3; see N9. **F2** is answered as far as this
   host allows. In r2, sp is below s on every class, on wall, Response-Time and Operation-Time (phrase/count OT -11.5),
   and sp0 sits between them. In r1, sp was above s. The sign flips between runs, and each arm's pass p50s span 30-90
   us, so no probe overhead stands above the noise. "The 35 stamps cost about 1 us" is an estimate, not a
   measurement. The engine stage carries no stamp inside it, and its run-to-run swing (97.5 against 109.6) sets the
   35-47 us range the design states. **F6** is closed: the engine is 99.5-99.6% of the band wall, S's engine is
   0.66-0.70x X's on all 20 kept queries, and the fixed cost is 142-146 us of 60-80 ms. Fixed cost has no role in
   either cell; their misses are round spread (0.71-0.83 and 0.60-1.32), and query-floor-table's exclusive final met
   both.
2. **The pass_gates fast path is correct as specified.**
   (a) `quiet()` is the same acquire load `pass` already makes (index_delete.cc:200). `remove` and `claim` raise
   `removes_` under the gates' mutex before they hold or wait (165-167, 189-192). Loads and RMWs of one atomic are
   totally ordered. A load that reads 0 therefore precedes the delete's increment, which is the lifecycle row
   "delete of p begins after the read's load". Today's `pass` has the same window after it returns. Nothing at the
   gate closes that window. The open closes it: the drop hands back its pin, new pins wait, and the slot that opens
   answers `index_not_created` (DB_OPEN never creates; index-delete.md "One shard's drop"). The read gets either the
   old data or not found, exactly as today.
   (b) Nested indexes: the gates and `invalidate_settings` key on the exact unsharded path. The erase covers `p` and
   `p/.__1..N` only (index_resolver_lru.cc:838-846). So a delete of `twitter` sends a `twitter/user` read down the
   slow path, where `pass` finds no entry and passes; the reverse case is symmetric. The probe shows both live.
   (c) A node going inactive: no gate reads the node table, and today's hit and change 4's hit both read
   `Node::is_active` per call (index_resolver_lru.cc:784-800).
   (d) Tombstones: the view keeps present records only. `fill` erases on absent (shard_map.cc:193-196), a namespace
   change erases its paths (170), and `replace_attributes` empties its path. A tombstoned or unseen path therefore
   misses and takes today's path, `index_delete::met` included. The bit can sit on `Kept` at the view's one insert
   (shard_map.cc:206).
   (e) Change 4's `shared_ptr<const IndexSettings>`: entries change only by whole-value assignment or erase (469,
   483, 688, 843-846), never in place. The pointer is stored and copied under `resolve_index_lru_mtx`, which
   publishes the object. An erase or eviction only drops a reference, so the lifetime is safe. Building the endpoints
   outside the mutex reads what today's copy reads. `_impl`'s synchronous skip is the `Root::State::own` test that
   `Server::shards` makes first (server.cc:803-804), so it is equivalent.
3. **F4 is closed.** idcross.py compares two binaries on clones of one load, in one order, over one keep-alive
   connection. It compares status, every header in order (less Response-Time, Operation-Time and Date, and Server's
   build ids), Content-Length against the body, and the body with `took` masked (idcross.py:137-177). The self-test
   flips one Content-Type byte and one body byte; both are caught (5b1c3a's log). The binary mutant fails with 1,042
   differences, exit 1. S against SP passes, so a second build with the same responses passes. The sequence exercises
   delete, recreate with two shards and another type, and both nested directions (my probe).
4. **The ranked changes and their cuts stand.** Each cut is the S stage less what remains: Accept 3-4 of 4.8-7.5;
   gates 2.5-4 of 2.8-4.5; summary 2-2.5 of 2.8-3.5; resolve 1.5-2.5 of 3.5-5.1; schema 1-2 on count. They sum to
   10-15 us, as stated. The Reachability's closing sentence does not stand (F7). One further change is worth naming
   (N11).

### Findings

| ID | Blocking | Kind | Introduced | Where | Finding | Evidence | Fix | Class | Regression |
|---|---|---|---|---|---|---|---|---|---|
| F1 | no | closed | this branch | design "S against X at the median", perf "Stage split at the band" | Tables are restated at the band, with per-query medians and means beside them. | median.py:120-212; jobs 106a59, 8abc11 | | stage split at the target's percentile | |
| F2 | no | closed | this branch | perf "Where SP's overhead sits" | The probe's effect is below run noise (the sign flips between r1 and r2). The phrase/count engine gap is a 35-47 us range. "about 1 us" is an estimate; N8. | `r2/wiki/median.md` probe-overhead lines | | probe overhead located | |
| F3 | no | closed | this branch | design "The read fast path and the cheaper resolver hit" | The route cache is dropped. The fast path reuses `pass`'s load and the shard map's view, adds no state and makes no suspension between them. Correct for a delete after the load, nested deletes both ways, an inactive node and tombstones (Answer 2). The resolver hit is safe in lifetime and publication. | index_delete.cc:160-232; shard_map.cc:160-206; index_resolver_lru.cc:463-848; server.cc:802-835 | | no second cache over the resolver | |
| F4 | no | closed | this branch | `.scratch/.../idcross.py`, idproof.sh | The cross-build check compares status, headers and body. Its self-test and the binary mutant both fail as required. The mutation sequence does what it says. | jobs 5b1c3a, 11cdfa; probe bf659b | | identity proved across builds | |
| F5 | no | closed | | quest Decisions D231 | Ruled by the lead: A3 is scoped to the fixed-cost cut and the agg cells. | quest file | | criteria the quest can meet | |
| F6 | no | closed | this branch | perf "The C-logs agg cells" | Split done. Fixed cost decides neither cell; the spread does. See N10. | jobs 4210d3, 7816df, d00c1e | | criteria the quest can meet | |
| F7 | yes | defect | this branch | design "Reachability", last sentence | "With every fixed-cost change and the engine at X's cost, and/count and phrase/count meet" is contradicted by the table above it. and/count: gap 47 us, minus 10-15 fixed and 28.6 engine (band), leaves 3.4-8.4 us short. phrase/count: gap 65, minus 10-15 and 35-47, leaves 3-20 short. Per-query engine gaps (22.0, 42.4) leave them 10-15 and 7.6-12.6 short. Engine parity, read against XP, meets neither class. The sentence would set engine-stage-split's and the prospect quests' targets at X's engine when they need to go below it. | design Reachability table; perf "The engine per kept query" | State each class's residual at engine parity (and/count 3-15 us, phrase/count 3-20) and the engine cut below X's that meeting needs. Say that XP's inflation (N7) could only shrink it, unmeasured. | reachability from the split | |
| N8 | no | gap | this branch | perf "Where SP's overhead sits" | Plain S moved 206.5 to 250.5 us on phrase/count between r1 and r2 (journal). Pass p50s span 30-90 us, and sp sits 6-42 us from s with a sign that flips. A wall before/after under strict cannot resolve a 10-15 us cut on this host. The design already says the implementation round stamps each change's sub-steps before and after. Make those stage deltas A2's proof of each cut, with the wall before/after and its A/A as the no-regression check. | journal "Rulings"; `r2/wiki/median.md` | | | |
| N9 | no | nit | this branch | design Reachability "the rest" | The engine residuals are band differences between different query mixes (phrase/search +78.4 at the band, +51.3 by per-query median). Give the per-query figure beside it, as the engine quests will target per query. | perf tables | | | |
| N10 | no | gap | this branch | quest A3 | The agg cells pass or miss A3 on round spread alone (strict median 0.819 and 0.801; exclusive final and r2 meet). The journal's option (a), more rounds under exclusive with the verdict stated as the spread decides, is the lead's call. No change here moves them. | journal "Rulings"; query-floor-table journal Result | | | |
| N11 | no | gap | this branch | perf stage split, "QueryDSL, prepare" | The largest server fixed-cost stage is unranked: QueryDSL and prepare, 10.6-14.2 us at the band (X pays alike, 9.7-13.6). A3's target is 0.8x X, so cutting below X counts. A sub-step split (handler.cc:1362-1504) in the implementation round would show whether it holds a cut like change 1's. | perf band table | | | |
| N12 | no | gap | this branch | design "Tests" (change 2) | The fast path's fails-without test must go through `pass_gates` (a read request while p's delete is held), not `IndexGates` alone. A fast path that skips `quiet()` still answers 200 or 404 in test_index_delete_http.py's readers, because the open meets the drop. The wait is visible only as all-or-nothing over a multi-shard delete, or as the read's completion after the release. Also handle `server == nullptr` (search_views.cc:2988) as "no record due". | search_views.cc:2985-3013; index-delete.md gate section | | | |
| N13 | no | gap | this branch | idcross.py `mutations()` | The sequence changes settings only by create and recreate. It never sends a live `_settings` PUT, such as `number_of_replicas` on an existing index, followed by `GET /twitter/`, the row change 4's lifecycle table names "settings change of p". Add it before change 4 lands. The JSON `took` mask (idcross.py:39) also matches a document field named `took`; key it to the top-level object. | idcross.py:39, 52-86; probe bf659b | | | |

### Not run

No new timing. I did not measure a stamp's cost or XP's overhead over plain X. I did not split QueryDSL and prepare,
and I did not check the line estimates.

## Converge ruling check

Commit: 6180052fc
Verdict: CHANGES
Date: 2026-12-26

Scope: the lead's converge ruling of 2026-12-26 (quest file, Decisions, last entry), not the code. Read against A2,
A3 and A4 as written, the journal at 6180052fc, hunt rows 821-822 on master, and the job records below.

### Evidence I relied on

- C-wiki loads: cd48af and 396160 (`r4/wall4-wiki/load.txt`, `r4/stamps4-wiki/load.txt`: 5 of 5 dirty each, seg-18.sx
  25.8-29.4 MB, 208.0-211.3 MB), 294cbf (`r4/wall-wiki/load.txt`: 209.6 MB, seg-18.sx), 4c0893 (log: dirty after the
  load, still dirty after reopens idle 15 s and 60 s). Every one of these 12 loads ran a master-built binary: stamp4.sh
  loads with the first arm only (`first=${1#*=}`), which is sb = S-3f22590d2 in cd48af and pb = SP-2070cacf8 in 396160.
  4c0893 runs S-3f22590d2 (its spec).
- Suites: 00b862, 44c144 and 87c86b each hit their 30-minute bound (exit 124, quiet's "reached its 30-minute deadline")
  at ctest 45, 42 and 191 of 297, with no failed test in their logs. bc0cc4 passed (exit 0, 297 of 297) in 23 minutes,
  1271 s of it ctest.
- Slot exits: dbffbc (TSan, `--after` 7135dc, env {}), 5a7b35 (probe build, `--after` 02664b), c15cc3 (TSan, `--after`
  4fe758, env {}). All three ended with exit 125 and "the command did not run" (state.json notes).
- The quest's code against master: `git diff 3f22590d2 6180052fc -- src/ harness/ CMakeLists.txt cmake/` touches
  handler.{cc,h}, index_delete.{cc,h}, index_resolver_lru.{cc,h}, manager.cc, search_views.{cc,h} and
  async_allowlist.tsv. The merge base is 3f22590d2, and strata stays pinned at b0d2321f at 3f22590d2, e0a942c58 and
  6180052fc. No hunk touches merging, the stop, or the strata pin.

### What I checked myself

- Probe 261226-074039-cd29f3 (light, `--fresh` at 6180052fc, CH=ec4e6d9375da, SF=37f4fec423a3, done exit 0):
  `.scratch/xapiand/review-query-fixed-cost-design/loadpair.sh` (`.purpose` kept). It runs one closing_floor load per
  corpus and binary, then loadstate.sh. Results:
  - C-logs with master S-3f22590d2: 207.6 MB, **clean**.
  - C-logs with head S-e0a942c58: 211.6 MB, **dirty**: `logs/strata` seg-37.sx (3.6 MB), "never committed: seg-37".
  - C-wiki with master: 182.4 MB, **clean**.
  - C-wiki with head: 182.8 MB, **clean**.

### Answers

1. **Outside the quest's code: yes. The class's description: no.** Every dirty C-wiki load came from a master-built
   binary (above), and the quest's diff touches no merge or stop path, so the leftover is not query-fixed-cost's. But
   the leftover is not "every C-wiki load at master". cd29f3's master C-wiki load is clean. It is also not C-wiki's
   alone: cd29f3's C-logs load leaves the same uncommitted merge (seg-37.sx). The defect is intermittent and
   corpus-independent: 12 of 12 quest loads dirty, against 1 of 4 in cd29f3. One load per binary cannot tell head
   from master on C-logs. It does not need to, because the measurement loads use the first arm, master's binary. The
   suites' timeouts are outside the code, since the passing run took 23 of its 30 minutes. The slot exits are outside
   the code too, since none of them ran its command.
2. **No.** No job before cd29f3 ran loadstate on a C-logs load: the loadstate jobs 08b3cb, f3838e, f6d1c0 and 6fdf06
   are all C-wiki. cd29f3 shows master's C-logs load clean once and the head's dirty once. Ruling point (1) assumes
   C-logs "pass the clean-load check unchanged", and the defect it routes around hits C-logs too. So stamp4.sh can
   refuse a C-logs measurement (exit 3) exactly as it refused cd48af and 396160.
3. **It narrows A2 in substance, though not in words.** A2 names no corpus. The stage deltas stay meaningful on
   C-logs, because the stamps time each stage directly and the changed stages run for any search or count. A2's wall
   check is a different matter: "the wall before/after, median and p99, is the no-regression check". On C-logs it
   cannot see a regression the size of the fixed cost:
   - C-logs' fastest query class, term_range/count, sits at p50 1.5-2.8 ms (docs/perf/query-floor.md:71), and range
     and sort classes at about 10 ms.
   - X's own A/A ratio there spans 0.84-1.08 (query-floor.md:69-72).
   - The whole server fixed cost is 57-78 us and the cuts are 10-15 us (journal, Result), under 1% of that wall.
   Only the floor class, a missing-id GET (stamprun.py:82), keeps a sub-millisecond wall on C-logs. The changes aimed
   at count and search (Accept, summary child, schema) have no sensitive wall check there. Also, stamprun.py:25's
   default classes are C-wiki's (`and`, `phrase`); C-logs has none of them, so a C-logs run needs QFC_CLASSES named.
   For the C-wiki rows, point (2) is faithful to A3, which sets them no threshold. Note that A3's literal "not gating"
   applies to the Linux VM rows; the C-wiki rows are ungated because they carry no target. A3 still requires the rows
   and the per-class cut, and stating them on the dirty load with the leftover named meets that.
4. **(3) ends the race only for the jobs it names. (4) does not end the timeouts.**
   - Point (3). A slot dependent is voided when any job at other code (another commit or other `--ref`s) uses the slot
     between its `--after` build and its start (host.md "A passed job that ran `--after`..."). The environment does
     not enter into it. dbffbc and c15cc3 had env {}, the same as the jobs they followed. bc0cc4 at 4b14c36dd moved
     dbffbc's slot, and the jobs at 6180052fc with CH/SF refs (4c0893) moved c15cc3's. Both are A4's TSan, which is
     not a "measurement job". The TSan's own `sh -c` already runs cmake and ninja, so it needs no `--after` at all.
   - Point (4). The suite is A4's evidence once at the landed code, so running it once loses nothing. But one run at a
     30-minute bound still times out under the load that stopped three of four runs. bc0cc4 needed 23 minutes.
     Raising the bound ends the timeouts; running fewer suites does not. Another quest's suite holds 90 minutes today
     (follower-read-availability's be4e5b, in `quiet check`).

### Findings

| ID | Blocking | Kind | Introduced | Finding | Evidence | Fix | Class | Regression |
|---|---|---|---|---|---|---|---|---|
| C1 | yes | defect | this branch | The ruling's description of the leftover is wrong, and its corpus split rests on that. The uncommitted-merge leftover is intermittent and hits both corpora: master's C-wiki load was clean, and the head's C-logs load left seg-37.sx. So point (1) can be refused by the same guard, and "every C-wiki load at master" is not so. | probe cd29f3 (log); cd48af, 396160 load.txt; stamp4.sh `first=` | Restate the class as an uncommitted merge's file left at the stop, intermittent, either corpus (hunt row 822 to match). Pick one design for both corpora: (a) keep the guard and stamp4.sh's reloads, reporting every attempt, and accept that a run may end with no clean load; (b) for A2's relative deltas only, measure arms on clones of one load whatever its state, with the leftover named (every arm reads the same bytes; 4c0893 shows a reopen leaves it unchanged), keeping the guard for A3's S/X rows; (c) a harness-side wait for merges to settle before the stop. (b) or (c) changes the guard's use, which the lead states. | evidence loads independent of the quest's code | |
| C2 | yes | gap | this branch | Point (1) narrows A2's no-regression wall check in substance while the ruling says no criterion changes. On C-logs only the floor class has a wall a fixed-cost regression can move; the count and search changes get no sensitive wall check. | docs/perf/query-floor.md:69-72; stamprun.py:25, :82; journal Result | Either keep A2's wall check on C-wiki (with C1's (b) or (c)), or record the narrowing with `--weaken` and the floor class as the C-logs wall check. Name QFC_CLASSES for any C-logs run. | criteria the quest can meet | |
| C3 | yes | defect | this branch | Point (3) names the wrong mechanism ("different --env") and covers measurement jobs only. Two of its three sites, dbffbc and c15cc3, are A4's TSan with env {}, voided by other-code jobs in the slot. A TSan resubmitted as before is voided again. | dbffbc, c15cc3 state.json and spec; host.md slot rule | "Every job of the quest that builds in the slot, the TSan included, builds in its own command or `--build`, with no `--after` on a slot build." Resubmit the TSan without `--after` (its command already builds build-tsan). | evidence jobs voided by the slot | |
| C4 | yes | gap | this branch | Point (4) does not end the timeouts. The three runs stopped at their 30-minute bound with no failure; the pass took 23 minutes. | 00b862, 44c144, 87c86b logs (exit 124); bc0cc4 | The suite at the landing head runs with `--minutes 60` (or more), stated in the ruling. | evidence jobs stopped by their bound | |
| C5 | no | nit | this branch | "5 of 5 loads in cd48af and 396160": each ran 5, so 10 of 10, and 12 of 12 with 294cbf and 4c0893. | load.txt files | Fix the count when restating. | | |
| C6 | no | nit | this branch | (3)'s binaries go to the worktree's `.scratch/.../bin`, outside the slot (qfc_build4.sh:9), so the tool's slot guard never sees them. Only the sha256 each run prints ties a run to its build. | qfc_build4.sh:9, :88-91 | Keep the printed sha256 in the evidence rows, or build into `$JOB_OUT`. | | |

### Not run

- No repeated loads per binary, so no dirty rate for head against master on C-logs; one load each.
- Not checked why the quest's loads (exclusive, the slot, port 18997) were dirty 12 of 12 while cd29f3's (light,
  fresh checkout, port 18996) were dirty 1 of 4.
- No timing measured.

## Re-check: the architecture ruling (Commit 4894fb683)

Commit: 4894fb683fff4ae67c897441e856f887c2b59d43
Verdict: CHANGES
Date: 2026-12-26

Scope: the lead's second converge ruling (quest file, Decisions, 2026-12-26, citing
.campaign/xapiand/reviews/query-fixed-cost-architecture.md at Xapiand:6b77e9b8d, sections 3-4), its
implementation in the r5 harness and job specs, and the three split quests. No code review. No job run.

### Evidence I relied on

- Job specs (`campaign job show`): 005eac, 617efe, 41c695, 3940ac are `exclusive`, 10 minutes, `after: []`,
  `env: {}`, at aa6a0fc47. Each `--build` runs qfc_build4.sh and then `stamp5.sh load` with master's
  S-3f22590d2 as the loader. 005eac and 617efe carry `--for A2` (C-wiki), and the C-logs pair carries no tag.
  926671 (TSan) builds build-tsan in its own `--build`, with `after: []`. The r3 identity reruns c6f0e8..d12232
  have no build and no `--after`, and the r4b identity jobs build in `--build`.
- Suite bc0cc4: commit 4b14c36dd, the same command as the quest's `check=` (RelWithDebInfo, ASSERTS=ON),
  exit 0, began 1798279572 and ended 1798280968 (23.3 minutes). It ran under a 30-minute bound.
- `git diff --name-only 4b14c36dd 4894fb683` lists no path outside `.campaign/` and `docs/`.
- `git diff master 4894fb683 -- docs/perf/retired-segments-linger` is empty, so loadstate.sh and stopdelay.py
  are master's.
- Times: a5054e954 (the reading rule) was committed at 09:07:35. delta4.py's mtime is 09:06:35 and
  stamp5.sh's is 09:08:10 (the per-arm narrowing). The jobs were submitted between 09:12:42 and 09:13:05, and
  all five are still queued.

### Answers

1. **Matches the ruling, with one reading defect (R1).**
   - The hold is 60 s: `STOPDELAY_S=${QFC_STOPDELAY:-60}` (stamp5.sh:51). The jobs set no QFC_STOPDELAY, and
     60 s is under the harness's 120 s kill.
   - The gate is loadstate.sh, unchanged, exit 0 on the whole load directory (stamp5.sh:56-59). That is
     stricter than esp_guard's optional SUB. There are at most 3 loads, and none clean exits 3 with no run.
   - The load is checked again before the passes (stamp5.sh:78). Every arm runs on a fresh APFS clone and is
     checked after its stop (stamp5.sh:102-105).
   - The narrowing is sound. The check keeps loadstate exit 0 on the whole clone and compares only the corpus
     index's generation, doc count and head names (stamp5.sh:22-25, 28-37). A merge left in the corpus is
     still caught:
     - A committed merge moves the generation and the head names.
     - An uncommitted output file, or a segment id the log allocated with no commit naming it, makes loadstate
       exit 1 "whether or not its output file is left" (loadstate.sh:4-6).
     - The parse fails closed: an empty or different line fails `cmp` (exit 4), and an empty head.txt at the
       load exits 2.
     - What it tolerates is the root records' commit at each start. That commit is alike on every fresh clone,
       and any uncommitted root file still fails the whole-directory loadstate.
   - C-wiki gates A2: only the C-wiki pair carries `--for A2`.
   - No `--after` anywhere, and each binary's sha256 is printed: at the load (stamp5.sh:47, :62), per arm into
     delta.md (stamp5.sh:86, :112), and by qfc_build4.sh:75.
2. **Pre-stated: yes. Fair: yes. Applied as written: not for changes 2 and 4 (R1).**
   - The rule's text, its count and delta4.py all predate any number bearing on the cut. The only dry run that
     wrote a delta.md came after the 09:08:10 edit, and per the journal it ran master's binary in every arm, so
     it was an A/A. I could not check its arms myself, because its outputs were not kept.
   - The 3-of-4 count is symmetric and committed. With no effect, the per-class test `pb - pa > |pb2 - pb|`
     passes about one time in four. If the classes were independent, 3 of 4 would pass about 5% of the time.
     The classes share arms and passes, so the real rate is somewhat higher. That is acceptable: a false
     "proved" keeps a change that is already identity-proved.
   - Change 6 is read on the floor alone (about 1 in 4 with no effect), but its predicted cut is the 56 us
     throw, so this is not a power problem (N5).
   - The wall rule matches review item 6, applied per cell rather than per class, which is stricter. With no
     effect, all four signs positive happen 1 time in 16 before the A/A bar.
   - The review's literal `pa - pb` has the wrong sign. The journal's `pb - pa` is right (N2).
3. **Yes.** bc0cc4 ran the head's exact code, since no path outside `.campaign/` and `docs/` changed since
   4b14c36dd. It used the `check=` command and passed with 6.7 minutes to spare. The 60 minutes was the ruling's
   remedy for timeouts, and a pass makes the bound moot. The reuse lapses if r5 reverts a change, and then
   `check=suite:light:60` runs the suite again at 60 minutes, as the ruling asks.
4. **One split's file set misses its own sites (R2).** The rest are scheduling or wording notes (N6, N7, N9).
   query-fixed-cost-table's file set (its doc and its scratch) conflicts with nothing.

### Findings

| ID | Blocking | Kind | Introduced | Finding | Evidence | Fix | Class | Regression |
|---|---|---|---|---|---|---|---|---|
| R1 | yes | defect | this branch | The pre-stated rule reads change 2 on `X_EXP>X_GATE` and change 4 on `X_GATE>X_RES`, but the only "reading" column delta4.py prints is in the every-stage table, and the journal's Next 1 says to apply the rule from that column. There, both gaps fall in one row, "shard lookup: names, gates and records, resolver", together with the X_QF, X_RES>X_DSHARD, X_DSHARD and X_ROUTE gaps. That row's verdict proves or fails changes 2 and 4 together, so it can keep a change with no cut or revert one that has a cut. Changes 1, 3, 5 and 6 map one to one. | stampread.py:45-48; delta4.py:44-47, :122-132; delta.py:27-33 ("Each change's stage" prints pa - pb and pb2 - pb with no reading); journal Next 1 | Before 005eac reports, commit a journal line saying each change is read on its named gaps in "Each change's stage", verdict `-(pa - pb) > |pb2 - pb|` from that table's columns. Or add the reading column there (delta4.py runs inside the job, so this is still pre-stated while 005eac is queued) and record delta4.py's new sha256. No rerun is needed either way. | the pre-stated reading | |
| R2 | yes | gap | this branch | query-fixed-cost-server's file set lacks the sites its own Outcome and the design name: src/cluster/shard_map.{h,cc} (the view's no-tombstone bit, computed at the fill, shard_map.cc:206), src/server/search_views.{cc,h} (pass_gates, which reads condition 2) and src/manager.cc (`cluster_server->shards` in `_impl`, manager.cc:1848, :1888, change 4's skip). As set, its A1 cannot be built inside its scope. | state.json `query-fixed-cost-server.files`; docs/design/query-fixed-cost.md:112-119, :130-136, :176-185 | `campaign set query-fixed-cost-server files=...` adding those five paths (all held by query-fixed-cost until it lands, which the quest already waits on). | split file sets | |
| N1 | no | gap | this branch | The narrowed per-arm comparison has no run that shows it firing on a moved corpus head. The dry run fired only the earlier whole-directory comparison, on the root. It is sound by construction (answer 1). | journal Doing (r5 dry runs); stamp5.sh:22-25 | Optional one-off: clone a held load, commit one document to the corpus, and run `check`. Expect exit 4. | | |
| N2 | no | nit | review | Architecture review item 6 writes "`pa - pb` ... exceeds"; a cut is `pb - pa > |pb2 - pb|`, as the journal and delta4.py:47 have it. | architecture review section 3 item 6 | None for r5. Read item 6 by the journal's sign. | | |
| N3 | no | nit | this branch | The job records hash stamp5.sh and the binaries only. delta4.py, delta.py, stampread.py and qfc_build4.sh are not in them, and delta.md does not print delta4.py's hash. The journal's bef97d372855 matches the file now. | job specs `scripts`; stamp5.sh:113 | Keep delta4.py unchanged until the reading (or R1's edit, hash recorded), or print its sha256 in delta.md. | | |
| N4 | no | gap | this branch | The wall rule does not say what a regression that counts (flagged twice) does. The wall compares the whole head with master, so no single change is the one to revert. | journal Doing (rule 2) | One line: a counted regression fails A2's wall check and goes to the lead. | | |
| N5 | no | nit | this branch | Change 6 is read on one class with one A/A comparison, about 1 in 4 to pass with no effect. Its predicted cut (the 56 us throw) makes this immaterial. | journal Doing (rule 1) | None. | | |
| N6 | no | gap | split | loads-settle-merges: `docs/perf/**` and `harness/**/*.sh` overlap query-fixed-cost, -table, speed-floor, cluster-gate and cert-ca-replace (the tool's "files may overlap"). Its A2 ("every speed driver") needs harness/closing_floor.py, which is in speed-floor's `harness/closing*.py`, outside its own set. Its A1 still says "reports the head's segment count", the signal its own 2026-12-26 Decision rules insufficient. | state.json files; quest A1, A2, Decisions | Narrow the set to harness/systems.py, the drivers and docs/perf/retired-segments-linger/**, and word A1 by `merges_pending()` / `merge_output_unsynced()`. | | |
| N7 | no | nit | split | query-fixed-cost's Outcome still says "the C-logs agg_terms and agg_stats cells meet 0.8x X" now that A3 has moved. query-fixed-cost-table's "cut stated per class" can only cite query-fixed-cost's stage job, because after the landing only master exists. | quest Outcome; query-fixed-cost-table A1 | Reword the Outcome. Name 005eac as the table's source for the cut. | | |
| N8 | no | nit | other | `campaign status` shows CI failed at 4894fb683. This is a landing gate outside the ruling. | status `to land` | Lead triage. | | |
| N9 | no | nit | split | query-fixed-cost-server's ordering after cert-ca-replace rests only on their overlap on src/cluster/server.* (`after: []`). | state.json | Add `after=cert-ca-replace`, as the ruling says. | | |

### Not run

- No probe or measurement, as the prompt directs. N1's one-off is not run.
- The r5 dry-run outputs were not kept, so that run's arms rest on the journal's statement.

## Re-check: R1 and R2 (Commit 1ae355692170d5c3f49d82657a86cc6e8ab4c7f5)

Commit: 1ae355692170d5c3f49d82657a86cc6e8ab4c7f5
Verdict: APPROVE
Date: 2026-12-26

Scope: R1 and R2 only. No probe or measurement.

### Evidence

- R1: commit 1ae355692 (2026-12-26 09:23:17 -06:00, `git log -p -- .campaign/xapiand/journal/query-fixed-cost.md`)
  adds item 0 under the r5 reading rule (journal, rule block before item 1): each change is read on its own gaps in
  the per-change table ("pa - pb" beside "pb2 - pb"), never from the every-stage table's combined shard-lookup row;
  change 2 on X_EXP>X_GATE alone, change 4 on X_GATE>X_RES alone.
- Ordering: `campaign job show 261226-091242-005eac` still reports state `queued`, attempt 1 (submitted 09:12:42, no
  start). `date` read 09:23:55, after the commit. No r5 number from 005eac exists, so the rule precedes every
  number it applies to.
- Applicability: delta.py:27-33 (CHANGES) lists "2: gates and records" = ("X_EXP>X_GATE",) and "4: resolve" =
  ("X_GATE>X_RES",) as separate rows, and delta.py:106 prints them under "Each change's stage" with pa - pb and
  pb2 - pb columns (delta.py:113-121). delta4.py:27-31 appends change 5 to the same list and does not change this
  table, so change 2's and change 4's gaps print separately and the rule can be applied. delta4.py is unchanged
  since the earlier review (mtime 09:06).
- R2: `campaign get query-fixed-cost-server` shows `files=` including src/cluster/shard_map.h,
  src/cluster/shard_map.cc, src/server/search_views.cc, src/server/search_views.h and src/manager.cc (with
  server.{h,cc}, handler.cc, the tests and the doc).

### Findings

| ID | Blocking | Kind | Status |
|---|---|---|---|
| R1 | no | defect | closed: journal item 0 at 1ae355692, committed before 005eac starts; delta.py:27-33, :106 |
| R2 | no | gap | closed: query-fixed-cost-server `files=` now holds the five paths (state via `campaign get`) |

N3 stays as noted: the job records do not hash delta4.py or delta.py; neither has changed since the review.
