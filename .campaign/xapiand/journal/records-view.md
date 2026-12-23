# records-view: journal

State: waiting on jobs 261222-211309-cae475 261222-211311-cd8779 261222-212242-c17166 261222-203903-28313b
Quest: .campaign/xapiand/quests/records-view.md (the lead's; never edit it)

Keep this current and commit it with the work, so a fresh contributor can continue. `campaign
status` reads State and the first step under Next. State is one of: working, waiting on jobs <ids>,
ready for review, fixing <findings>, blocked on <who>: <what>.

## Doing

One entry (a `-` bullet) per step, newest last; the live part of this journal (State, Next, Evidence,
open findings) stays under about 150 lines: `campaign journal <id> --trim` moves old entries out.

- 2026-12-21 A1: wrote docs/design/records-view.md from the code at Xapiand:ac882fcf5 (shard_map.*, membership_root.*,
  node.cc, server.cc, manager.cc, schemas_lru.cc; consensus f6bc278, strata 85c64fb). D1-D10, lifecycle table, Q1-Q2.
- 2026-12-21 design review (reviews/records-view-design.md, CHANGES): revision 2 of the doc, 186 lines (was 187).
  F1 (a) damaged clear at the refresh (D4, row, `view_damaged`/M10); (b) writes erase, never insert (D3, row,
  `view_write_answer`/M11); (c) `read` folded into the miss row (D7). F5 `take` is the one role clear, `Whole::lead`
  kept for `placed_` and the epoch (D6). F6 both window sentences corrected. F8 `ViewKey` seeded XXH64; `placed_`
  stays the home loop's (D1, D2). F2 stripe generations, F7 counted clear and release outside the lock: in scope of
  the library quest. F3 in scope via D3's write erase. D2's "as today" replaced by today's rule (shard_map.cc:143,
  :162-170) and the hit cost (72.9-125 ns against 76-91 us).

- 2026-12-22 implementation: the view built (membership_root.h `RecordsView`/`ViewKey`/`Kept`; RootChanges::applied
  erases, RootApp::decode clears, `take` clears on a lead move or the damaged edge, `drop` and `close` clear;
  ShardMap reads on the caller's thread, fills at the miss's generations, every write's answer erases in
  `lookup_until`). Tests `view_*` in test_shard_map.cc. msg-1335 (generation-cache pin, CMakeLists.txt) and msg-1336
  (test_cluster_node.cc:1197 asserts the leader caches nothing) sent to the lead.

- 2026-12-22 resume: generation-cache hunk committed (89ca85333, msg-1335); master merged (5fda60179);
  test_cluster_node.cc:1197 expects the leader's hit (msg-1336); A3 script `.scratch/records-view/tsan.sh`.
- 2026-12-22 suite 261222-203939-7a2bf1 at 29613bfd1 failed 3 of 248 (lead's message): test_index_delete_http
  (foreign-schema race: DELETE 404), cluster_process_multishard (only .__5 placed in 15 s), cluster_parity_delete_down
  (node3's x5 holders not cleared in 20 s). Rerun alone at the head under `quiet light`: all three pass (38 s, 24 s,
  25 s; in the suite 204 s, 78 s, 38 s, at load 79 on 16 CPUs). Code read: applies erase on the chore between
  entries (strata group.hh:1138, read_applied :408), so a fill begun before an apply is refused; no stale path found
  yet. Probes at head and master under load (`.scratch/records-view/flake.sh`, 4 rounds of the three beside 3 busy
  loops): 261222-211309-cae475 (head), 261222-211311-cd8779 (master). view_* registered in tests/cluster/CMakeLists.txt.
  A4 chain failed at its build (the harness's build dir belongs to query-floor-wiki's slot); `.scratch/records-view/a4build.sh`
  builds in `build-release-<commit9>` of this slot instead.

## Next

1. Read the probes 261222-211309-cae475 (head) and 261222-211311-cd8779 (master). Fails at both: pre-existing load
   flakes, report to the lead with the job ids. Fails at head only: root-cause by test (the view entry a write,
   tombstone or erase leaves), fix with a test that fails without it, requeue the suite and any voided A2/A3 job.
2. Then the A4 chain at the fixed head: `a4build.sh` at master 7c15611b8 and at the head (light, --cpus 4), reqcpu t3
   and ten abround jobs (strict, 10 min) naming `.scratch/records-view/a4/bin/xapiand-S-<commit9>`; refs CH=ec4e6d93,
   SF=37f4fec4 (see `.scratch/records-view/submit.sh`).
3. A4's table into docs/perf/query-floor-wiki.md (ask the lead to add it), then "ready for review".

Mutants, each killed locally at records-view:cc67bd085 (iteration under quiet light, not evidence):

| Mutant | Case | Local result |
|---|---|---|
| m1 `RootChanges::applied` skips the erase | view_schema_replace, view_tombstone | 3 FAIL each |
| m2 the erase skips erase-kind writes | view_erase | 3 FAIL |
| m3 the fill takes the generation at its insert | view_fill_race | 2 FAIL |
| m4 the hit posts (always a miss) | view_hit_no_post | 2 FAIL |
| m5 `drop` skips the clear | view_lead_loss | 3 FAIL |
| m6 `close` skips the clear | view_close | 3 FAIL |
| m7 no bound check | view_bound | 6 FAIL |

Local runs at records-view:5fda60179 (master merged): test_shard_map 665 checks pass (view_readers 1.44 M reads, none
stale); test_node 102 pass; test_server placement 26 pass (:1197 the leader's hit). Earlier, at cc67bd085: test_shard_map 665 checks pass (view_readers: 1.34 M reads over 200 replaces, none stale);
cluster ctest: cluster_server_placement fails only at test_cluster_node.cc:1197 (msg-1336, by design D1).

## Blocked on

Nothing. msg-1335 answered: the generation-cache hunk is its own commit (records-view:89ca85333), as the lead's
Decision of 2026-12-22 rules. msg-1336 answered: test_cluster_node.cc:1197 now expects the leader's hit to answer
the record (`cached(c[1]) == 1`). The lead's note (msg-1 for records-view: State off "blocked on lead") answered:
the rulings are in, State moved.

Lead, not blocking: the view cases (`view_*`) are not in tests/cluster/CMakeLists.txt's shard_map ctest list
(outside the set), so the suite does not run them; an A2 job runs the binary with every case at the head. Adding
them to the foreach list there is a one-line change for whoever owns that file.

## Evidence

Jobs prove criteria by their tags (`--for A1`); paste `campaign brief`'s generated table here.
Write the rows of [artifact], [decision] and [manual] criteria (a `path`, a decision id, who
checked what). A row cites only what proves its criterion: every job it names passed at the code,
or is a fails-without result that still holds; a proof job still running stays in its row, where
`land` waits for it. Name the other jobs you examined, failures included, below the table (`campaign brief`
lists failed jobs no journal names), and answer each message by its id (msg-N).

| Criterion | Evidence |
|---|---|
| A1 | [artifact] `docs/design/records-view.md` revision 2; awaits the design re-review |
| A2 | fails-without at the mutants (all 8 killed), one per row (m1 schema_replace, m1 tombstone, m2 erase, m3 fill_race, m4 hit_no_post, m5 lead_loss, m6 close, m7 bound): 261222-203739-5344e2, 261222-203743-265e49, 261222-203748-9eaed0, 261222-203752-5f544c, 261222-203756-31bc8e, 261222-203801-b8f10e, 261222-203807-acc11b, 261222-203814-dbc545 (pending); every shard_map case at the head 261222-203819-daa083 (passed); suite 261222-212242-c17166 at 993f35e41 (pending; view_* now registered) |
| A3 | TSan, `.scratch/records-view/tsan.sh` (view cases, ctest `^cluster_(shard_map|server)_`): 261222-203903-28313b (pending, at 29613bfd1; src unchanged since, only the ctest list). Its build-tsan shares the slot's `.deps` (FetchContent's `*-build` dirs): if the next `build` in the slot links mixed objects, that is the cause |
| A4 | failed at its first build (the harness build dir is query-floor-wiki's slot's); the chain below was skipped and is requeued after the suite fixes: Release builds master 7c15611b8 261222-203828-3cdf47, head 29613bfd1 261222-203830-e76e29; server wakes per request (reqcpu t3 shape) 261222-203833-77769d; abround wiki r1-r5 and logs r1-r5: 261222-203906-e7ed8b, 261222-203909-fb4f35, 261222-203911-b1f9f5, 261222-203914-c34eea, 261222-203916-03c4bb, 261222-203919-b5cd57, 261222-203921-2b2764, 261222-203924-1c2092, 261222-203927-43987e, 261222-203929-56c813 (all pending; outputs in `.scratch/records-view/a4/`, compare with query-floor-wiki's compare.py) |

## Result

<When the round's jobs pass: what changed, its measured effect with numbers and the jobs behind them,
and what it leaves open. Results and how it works go in the docs of the repository it changed
(docs/perf/, docs/mechanisms/, a library's own); name them here. `campaign map` shows this.>

## Rulings I made

- The view's guarantee is per node (applied here, or heard by keepalive), not linearizable; `read` stays the root
  read (D7). The role clear is this node's own role change only (D6), observed at the 250 ms refresh, not strata's
  dropped `RoleChanged` (strata group.hh:87).
- F1 (a): clear on the refresh's `damaged()` edge, not D5's keepalive as the bound: a damaged leader hears no
  keepalive, so it would have no bound; the cost is one atomic load per 250 ms.
- F3: a write's answer erases rather than a version guard in `try_insert`: a delete and re-create can repeat a
  version (membership_root.h:214), and the erase needs no library change.
- D10's owner: `RootRecords` owns the view (`std::shared_ptr`), its group holds a copy for the chore, and a map with
  no root records makes its own. node.h is outside the set, and shared ownership gives D10's lifetime (it outlives
  both, built before any group opens, no atomic publication) with no Node member.
- F9's "one rule for every write": `lookup_until` erases the path at every create or attributes answer, so the
  map's `create`, `replace_attributes`, placement's create and found's `record_index` share it.
- F7's `bound` count is `ShardMap::bounded()`, outside `rpc::RootChange::Whole` (no wire change); exporting it to
  /:metrics needs server.h and manager.cc, outside the set: a follow-up for the lead.
- `Whole::lead` in `changed` drops `placed_` and counts, but leaves the view to `take`'s clear (F5's one role clear).
- m1 kills both the schema and the tombstone case: both are the same apply erase; no separate mechanism to mutate.
- On the closed node a request's root reads are `pass_gates`' only: `ClusterSchemas::read` answers local there
  (manager.cc:158). The wiki's "twice a request" holds on an open node.
