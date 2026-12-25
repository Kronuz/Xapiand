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
