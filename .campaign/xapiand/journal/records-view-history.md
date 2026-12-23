# records-view: journal history

Doing entries trimmed from the journal, oldest first.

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


