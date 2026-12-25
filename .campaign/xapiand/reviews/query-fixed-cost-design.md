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
