# records-view: journal

State: waiting on jobs 261223-005341-809739 261223-005345-671172 261223-005348-35f5fc 261223-005351-76469f 261223-005947-43c7e4 261223-005949-e12a4e 261223-005952-0e9557 261222-225705-0083e4 261222-225707-0f82d1 261222-225708-627f61 261222-225710-f80740 261222-225712-04dab5 261222-225713-e3e96b 261222-225715-f1c64b 261222-225717-e8b883 261222-225718-589f32 261222-225720-1ca8c2
Quest: .campaign/xapiand/quests/records-view.md (the lead's; never edit it)

Keep this current and commit it with the work, so a fresh contributor can continue. `campaign
status` reads State and the first step under Next. State is one of: working, waiting on jobs <ids>,
ready for review, fixing <findings>, blocked on <who>: <what>.

## Doing

One entry (a `-` bullet) per step, newest last; the live part of this journal (State, Next, Evidence,
open findings) stays under about 150 lines: `campaign journal <id> --trim` moves old entries out.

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
- 2026-12-22 resume 2: head probe cae475 was cancelled by the head move; resubmitted at 98d3130e2 as 261222-214412-cbcd47
  (same spec, --cpus 6). A3 TSan 261222-203903-28313b passed. A4 chain requeued (`.scratch/records-view/a4submit.sh`):
  builds master 7c15611b8 261222-214456-5058ce, head 98d3130e2 261222-214457-2affbd; reqcpu t3 and ten abround rounds
  strict, --cpus 3 (S, X, driver), 10 min each (strict's cap; past rounds took 1.5-2.1 min).
- 2026-12-22 lead: suite c17166 at 993f35e41 failed 1 of 257, cluster_parity_delete_leader_down (503 in 2.7 s, "The
  root did not answer the delete: nothing is deleted"; the earlier three passed). Probes with it beside the three
  (`.scratch/records-view/flake2.sh`, 6 rounds of the four at once, 3 busy loops): head 261222-222617-680312, master
  261222-222619-a4b59b. Code read: the 503 is index_delete.cc:731, `Server::read` unknown. Suspect, same at master:
  `lookup_from`'s `leads()` branch answers once, so a node just elected whose `applied` read refuses (role not yet
  Leader in the driver, or `read_applied` throws before its term commits) answers unknown with no retry, while a
  follower's read retries to the deadline (`again_after`: a read always). Not a view transition: `read` never hits.
- 2026-12-22 probes read: 0 failures in 10 runs per test at head (cbcd47, 680312) and at master (cd8779, a4b59b);
  leader_down 6 runs each. Job history over ~95 suite passes: test_index_delete_http failed in 6 suites, 5 at master
  ancestors (e.g. 7b894bae8, dacf41); delete_down 4, incl. b1bd44 at 3c728f202 (in master); multishard only 7a2bf1;
  leader_down only c17166 (96eb3e, a TSan run where every process test failed, not counted). Sent as hunt rows with
  the leader_down code path and its fix candidate: msg-1351 (lead's ruling wanted on (3)/(4)). Suite requeued at the
  head: 261222-224215-2cf413.
- 2026-12-22 lead's rulings (quest Decision, ef6a1f134): master merged (81fc6a8a3). multishard does not go
  through the view: its check (test_cluster_process.py:2930 `placed_as`) reads each node's on-disk group markers
  (`shard_markers`, `<data>/<index>/.__N/group`), and the founding it waits on reads the root by `lookup_until`
  (`place`: shard_map.cc record and create asks, no view hit; `record_index` blocking create). The only view
  touch on that path is the create answer's erase. One failure in about 100 suite runs (7a2bf1, load 79 on 16
  CPUs; 0 of 10 at head and at master under the probes): the lead's hunt row.
  leader_down: the leader-branch read retry in shard_map.cc `lookup_from` (a read refused while the copy names this
  node is asked again to the deadline, as a failed ask is); test `root_read_handoff` (test_cluster_node.cc, 4
  nodes, root of 3: the leader's leave hands its lead off; reads at it in a tight loop through the handoff, none
  unknown). Committed at records-view:3ffe48408; locally 3 of 3 runs fail without it (unknowns), 3 of 3 pass with it
  (63-176 reads present, 0 unknown); test_shard_map 665, server placement 26, root_leave 12 pass. Mutant
  refs/mutants/records-view/m8-leader-read-once (the leader branch answers once).

- 2026-12-23 fix round 1 (reviews/records-view-correctness.md, CHANGES at 349b313a3): master merged
  (e49b47635). G1's four transitions get a value-checking test each, committed at records-view:ddd3015b7 (tests only,
  src/ unchanged): `view_install`, `view_damaged` (test_shard_map.cc, the lone voter reopened: a stale record
  planted in the view before open, or after open over strata's damage marker `root/records/rd`);
  `view_lead_gain` (test_cluster_node.cc, root of 3: stale records planted at both followers, the leader stopped,
  the new leader's view lacks it and answers the root's version; then its last peer stopped, CheckQuorum steps it
  down with its replica kept, the record planted again is gone and the read unknown); `view_write_answer`
  (test_cluster_node.cc, node 2 with no replica: fill, replace through its map, the next read names the replace's
  version and "W"). N2: `root_read_handoff` checks every present read names h's group and attributes. Locally (quiet
  light) each of the reviewer's mutants fails its test: role_clear 7 FAIL lines (gain and loss each fail), install_clear
  4, damaged_clear 4, write_erase 4; at the fix test_shard_map 680 checks, view_lead_gain 19, view_write_answer 11,
  root_read_handoff 7, placement 26 pass. Mutant commits refs/mutants/records-view/m9-role-clear,
  m10-install-clear, m11-damaged-clear, m12-write-erase (`.scratch/records-view/mkg1.sh`).

- 2026-12-23 CI at 349b313a3 (run 51251664571) failed one TSan unit test, cluster_shard_map_view_fill_race: a data
  race between ~Reader's io_context (main thread) and the root's home thread still inside the post that resumed the
  reader. A test-fixture lifetime, not the view. Class: "a test's Reader outlives every thread that posts into it";
  sites view_fill_race, view_hit_no_post, view_readers (every Reader use), each declared its Reader after the Root;
  fixed at records-view:26fa179fc (Reader first; `Root::close` joins the home thread). Locally the three pass (4, 6,
  207 checks). The A3 TSan rerun at the head runs all three under TSan.

## Next

1. Read the fix round's jobs (Fix round 1 table below); then `campaign accept` is the lead's.
2. A4 outputs in `.scratch/records-view/a4/` (t3/*/reqcpu.json via reqcpu.py's table; wiki/, logs/ via
   `python3 /Users/kronuz/code/Kronuz/Xapiand/.scratch/xapiand/query-floor-wiki/compare.py .scratch/records-view/a4/wiki master head`):
   the table into docs/perf/query-floor-wiki.md, then "ready for review".

Fix round 1 (reviews/records-view-correctness.md). Each test passes at the head (A2 job below) and fails at its mutant:

| Finding | Test | Pass at head | Mutant: fails-without |
|---|---|---|---|
| G1 (a) `take`'s role clear, gain and loss | view_lead_gain (test_cluster_node.cc) | 261223-005947-43c7e4 | m9-role-clear: 261223-005341-809739 |
| G1 (b) `RootApp::decode`'s install clear | view_install (test_shard_map.cc) | 261223-005947-43c7e4 | m10-install-clear: 261223-005345-671172 |
| G1 (c) `take`'s damaged clear | view_damaged (test_shard_map.cc) | 261223-005947-43c7e4 | m11-damaged-clear: 261223-005348-35f5fc |
| G1 (d) `lookup_until`'s write-answer erase, no replica | view_write_answer (test_cluster_node.cc) | 261223-005947-43c7e4 | m12-write-erase: 261223-005351-76469f |
| N2 `root_read_handoff` checks the record | root_read_handoff | 261223-005947-43c7e4 | m8-leader-read-once: 261222-225655-4ef3a3 (done, killed) |
| CI TSan race, the Reader's lifetime | view_fill_race, view_hit_no_post, view_readers under TSan | A3 261223-005952-0e9557 | none: a timing race; CI 51251664571 is the failure |

G1 answered: the four transitions have a value-checking test each (the record and version, or unknown), every one
killed by its mutant locally and queued as a fails-without above; the reviewer's probe 261223-002525-23da46 (existing
tests) is no longer needed for G1 but stays queued (not mine to cancel).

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

Nothing. msg-1351 answered by the lead's rulings (ef6a1f134): the fix taken here, multishard journaled above. msg-1335 answered: the generation-cache hunk is its own commit (records-view:89ca85333), as the lead's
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
| A1 | [artifact] `docs/design/records-view.md` revision 2; the design review accepted at Xapiand:dc4add11f |
| A2 | fix round 1 (the table under Next): G1 mutants m9-m12 261223-005341-809739, 261223-005345-671172, 261223-005348-35f5fc, 261223-005351-76469f (pending); the G1/N2 tests and every shard_map case at the head 261223-005947-43c7e4 (pending); suite at the head 261223-005949-e12a4e (pending). Earlier: fails-without at the mutants (all 8 killed; m8-leader-read-once: 261222-225655-4ef3a3 (done, killed)), one per row (m1 schema_replace, m1 tombstone, m2 erase, m3 fill_race, m4 hit_no_post, m5 lead_loss, m6 close, m7 bound): 261222-203739-5344e2, 261222-203743-265e49, 261222-203748-9eaed0, 261222-203752-5f544c, 261222-203756-31bc8e, 261222-203801-b8f10e, 261222-203807-acc11b, 261222-203814-dbc545 (pending); suite 261222-234756-d47f66 at 349b313a3 (passed; it replaces 0d1457, which failed only cluster_parity_delete_writers, the lead's hunt row, Xapiand:54fd25c82); 261222-212242-c17166 at 993f35e41 failed 1 of 257 (leader_down, msg-1351) |
| A3 | at the head 261223-005952-0e9557 (pending; reruns 45f004, which passed at 349b313a3). TSan, `.scratch/records-view/tsan.sh` (view cases, ctest `^cluster_(shard_map|server)_`): 261222-203903-28313b (passed, at 29613bfd1; src unchanged since, only the ctest list). Its build-tsan shares the slot's `.deps` (FetchContent's `*-build` dirs): if the next `build` in the slot links mixed objects, that is the cause |
| A4 | chain at master 7c15611b8 and head a7e05f1c5 (pending): builds 261222-214456-5058ce, 261222-225701-e33771; server wakes per request (reqcpu t3) 261222-225703-59dde9; wiki r1-r5 261222-225705-0083e4, 261222-225707-0f82d1, 261222-225708-627f61, 261222-225710-f80740, 261222-225712-04dab5; logs r1-r5 261222-225713-e3e96b, 261222-225715-f1c64b, 261222-225717-e8b883, 261222-225718-589f32, 261222-225720-1ca8c2 (the chain at 98d3130e2 cancelled by the lead) |

Load probes (no criterion; the suite's three 7a2bf1 failures): head 261222-214412-cbcd47, master 261222-211311-cd8779; with c17166's leader_down: head 261222-222617-680312, master 261222-222619-a4b59b; all four passed every round; cae475 cancelled by the head move. The first A4 chain 261222-203828-3cdf47 (failed build, wrong slot's dir) and its skipped jobs are superseded.

## Result

<When the round's jobs pass: what changed, its measured effect with numbers and the jobs behind them,
and what it leaves open. Results and how it works go in the docs of the repository it changed
(docs/perf/, docs/mechanisms/, a library's own); name them here. `campaign map` shows this.>

## Rulings I made

- G1's tests: `view_install` and `view_damaged` run in test_shard_map.cc's lone voter, not the design's placement
  fixture: recovery's adopt runs the same `RootApp::decode` an install's activation runs (strata group.hh:1659), and
  strata's damage marker found at open is `adopt_damaged`'s edge, both deterministic there. `view_lead_gain` cannot:
  a lone voter's open sets its snapshot as leader (membership_root.cc:1105-1110), so `take` sees no gain; it runs in
  a root of three, which also gives the loss with the replica kept (its last peer stopped). The planted record is a
  stale `Kept` (attributes "stale", version + 1000), the fill a pre-transition read would have left.
- A4 is not rerun: this round changed tests/ and the journal only, src/ is identical to a7e05f1c5's, so the chain at
  a7e05f1c5 measures the head's server. The tool marks its builds "ran other code" (the commit moved, not src/).
- The leader-branch retry reuses `again_after(op, nullopt)`: reads are asked again to their deadline, a refused
  write (create, attributes) keeps its unknown outcome, the follower branch's one rule.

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
