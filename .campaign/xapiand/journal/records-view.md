# records-view: journal

State: ready to land
Quest: .campaign/xapiand/quests/records-view.md (the lead's; never edit it)

Keep this current and commit it with the work, so a fresh contributor can continue. `campaign
status` reads State and the first step under Next. State is one of: working, waiting on jobs <ids>,
ready for review, fixing <findings>, blocked on <who>: <what>.

## Doing

One entry (a `-` bullet) per step, newest last; the live part of this journal (State, Next, Evidence,
open findings) stays under about 150 lines: `campaign journal <id> --trim` moves old entries out.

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

- 2026-12-23 documentation + evidence step: master merged (records-view:52883a8c4, the accepted design re-check and
  the converge ruling). A4's table written into docs/perf/query-floor-wiki.md ("A4 (records-view)"), from the chain at
  records-view:a7e05f1c5; `git diff --stat a7e05f1c5 HEAD -- src` is empty at the head, so it measures the head's
  server. Headline: wakeups per request 7.6-14.6 -> 1.3-3.4; C-wiki p50 1.18-1.66x faster than master on every class
  (and/count S/X 1.40 -> 0.92, phrase/count 1.54 -> 0.86); C-logs within X's A/A except agg_stats/search p99 10% slower.
  The quest's "identity unchanged" had no job in the chain: queued idcheck probes master vs head (wiki 3e3c2a, logs
  903b0b). G1 closed: m9-m12 failed with FAIL lines, suite and TSan passed at 55dfa6e69.
- 2026-12-23 identity (lead's msg on 3e3c2a, 903b0b): root-caused with `.scratch/records-view/a4tab/idkeep.sh`
  (idcheck.sh keeping the work dir). Master first (41ec4a): the head's node.log "The replica list
  '.xapiand/groups.replicas' is damaged: an owned manifest names its generation's start: the node does not start",
  exit 65. Product, not the view: journal 9e507b4's manifest format (.deps/journal-src/CHANGELOG.md:78, "No reader for
  the older layout"), pinned on master by f7abf1bc9 after A4's base 7c15611b8. Head first: 0 of 876 wiki (59c3dc) and
  0 of 1290 logs (d3d77f) differ. 43c7e4 passed (G1/N2 tests, every shard_map case).

## Next

1. Nothing of mine: landing is the lead's. A4's base question below (Lead, not blocking).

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

Lead, not blocking: A4's base 7c15611b8 predates master's pin bump f7abf1bc9 (consensus bc89f1a, journal 9e507b4,
completion c4d6fab), which the head carries, so the latency columns hold both changes; t3's wakeups are the view's by
mechanism. Options: (a) accept as is, the confound stated in the doc (recommended: the wakeup drop is the criterion's
mechanism); (b) rerun the wiki rounds with master at the branch's current merge base (~25 min strict, five rounds).
A data dir written before f7abf1bc9 does not open after it (exit 65): journal's greenfield format, master's, not this quest's.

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
| A2 | fix round 1 (the table under Next): G1 mutants m9-m12, fails-without, each failed with FAIL lines: 261223-005341-809739, 261223-005345-671172, 261223-005348-35f5fc, 261223-005351-76469f; the G1/N2 tests and every shard_map case at the head 261223-005947-43c7e4 (passed); suite at 55dfa6e69 261223-005949-e12a4e (passed). Earlier: m1-m8 fails-without, all killed: 261222-225655-4ef3a3 (m8), 261222-203739-5344e2, 261222-203743-265e49, 261222-203748-9eaed0, 261222-203752-5f544c, 261222-203756-31bc8e, 261222-203801-b8f10e, 261222-203807-acc11b, 261222-203814-dbc545 (m1-m7); suite 261222-234756-d47f66 at 349b313a3 (passed) |
| A3 | TSan at 55dfa6e69 261223-005952-0e9557 (passed); `.scratch/records-view/tsan.sh` (view cases, ctest `^cluster_(shard_map|server)_`) |
| A4 | [artifact] `docs/perf/query-floor-wiki.md`, "A4 (records-view)": master 7c15611b8 vs head a7e05f1c5 (src/ identical to the head), builds ending 5058ce, e33771; server wakes per request ending 59dde9; C-wiki r1-r5 ending 0083e4, 0f82d1, 627f61, f80740, 04dab5; C-logs r1-r5 ending 1cc24d, 5ae296, e8b883, 589f32, 1ca8c2 (1cc24d and 5ae296 rerun e3e96b and f1c64b, which met the CPU speed limit: invalid, excluded); identity, the head loading first, 0 differing: ids ending 59c3dc (wiki), d3d77f (logs); master first fails at open (journal 9e507b4's format, not the view): 3e3c2a, 903b0b, 41ec4a |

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
- A4 is not rerun: this round changed tests/ and the journal only, src/ is identical to a7e05f1c5's (`git diff --stat
  a7e05f1c5 HEAD -- src` empty at records-view:52883a8c4), so the chain at a7e05f1c5 measures the head's server. The
  tool marks its builds "ran other code" (the commit moved, not src/) and the rounds "raced" (d47f66, the suite, ran in
  the slot between the build and the rounds; the rounds run the copied binaries in `.scratch/records-view/a4/bin/`,
  which no later job rebuilt): the lead's to accept.
- A4's identity: the quest names "identity unchanged" and the chain had no identity job, so I queued `idcheck.sh`
  probes (no `--for`) of master's and the head's binaries over both kept sets rather than assume it.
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
