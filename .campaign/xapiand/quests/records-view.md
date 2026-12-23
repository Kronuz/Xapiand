# records-view: Root records read on the requester's thread: one view any thread reads, no home-loop hop

Risk: high. The lead writes this quest; contributors read it and never edit it. Its machine state
(status, branch, checks, reviews) is in `state.json`: `campaign status records-view`.

## Outcome

A request reads its index's root record (pass_gates' tombstone check, the schema's record through
ClusterSchemas::read) on its own thread from one view of the root's records, on every node, a
closed cluster of one included, without posting to the ShardMap's home loop. The view never serves
a record the root has replaced, tombstoned or erased once that change is applied on this node, and
a change of root leader clears it. Found by query-floor-wiki (docs/perf/query-floor-wiki.md, "A2 per
class" and "Site R, option 2", jobs 261221-192302-b820a3 and 261221-204415-72355f..e9da99): the two
reads cost 14-35% of the server's busy samples, 0.076-0.091 ms per request, since one-delete
(Xapiand:5809a2908) made a closed node read its own root; an upper-bound memo moved every C-wiki
class's p50 to 0.58-0.80 of the head's, identity unchanged.

## Acceptance criteria

- A1 [artifact] A design, `docs/design/records-view.md`: the view's writers and readers, how a
  reader sees one consistent record (publication, lifetime, reclamation), and what clears or
  replaces an entry on an apply, a keepalive, a schema change, a delete's tombstone and erase, a
  root leader change and a close, as a lifecycle table (state, writer, readers, transition); the
  open question whether `cs::Driver` reports its role change answered from the code. Accepted by
  the design review before any code.
- A2 No read serves a stale record: tests in tests/cluster/test_shard_map.cc for each transition
  of A1's table (a replaced schema, a tombstone, an erase, a leader change, a close), each with a
  mutant killed (`--fails-without`), plus the suite.
- A3 TSan clean on the view's tests and the cluster suite, readers on several threads against an
  applying root.
- A4 [artifact] A request reads the records on its own thread: server wakes per request back to 1-4 on a
  closed cluster of one (t3's measure), and C-wiki and C-logs p50 per class against X, before and
  after at named commits, five strict rounds, identity unchanged, in docs/perf/query-floor-wiki.md
  (`docs/perf/query-floor-wiki.md`: "## A4 (records-view): a request reads the records on its own thread").

## Contracts

Consumes the root's records and RootRead (membership_root, shard_map); changes no wire or disk
format. `Server::record`, `Server::read` and ShardMap's read API keep their signatures.

## Decisions

- Lead, 2026-12-23 (A4 evidence): A4 is a measurement table, so it is an [artifact] row: the table at the landed code, citing its strict jobs by id suffix (master 7c15611b8 and head a7e05f1c5, src/ identical to the head). Its base lacks master's consensus/journal/completion pin bump (Xapiand:f7abf1bc9), which the head includes; the doc states that the gains mix both. The identity check passes with the head loading first (0 of 876 C-wiki and 0 of 1290 C-logs responses differ); with master loading first the head refuses the older journal manifest layout, which formats-open-until-release allows (hunt row: the message says damaged, not an older format). CMakeLists.txt joins the set (the generation-cache dependency, ruled 2026-12-22, now that consensus-founding-adopt has landed).
- Lead, 2026-12-22 (msg-1351): the leader-branch read gap (the asker becomes leader during its read retries, `lookup_from`'s `leads()` branch answers once, the leader's applied read refuses, nothing retries; the 503 in cluster_parity_delete_leader_down, the same at master) is fixed here in shard_map.cc, with a two-replica root test that fails without it: it is the read path this quest owns. cluster_process_multishard (one shard of five seen, once, this branch only) gets one check before a hunt row: whether the shard listing reads through the view; if it does, root-cause it against the lifecycle table; if not, a hunt row with its numbers. test_index_delete_http and cluster_parity_delete_down fail at master's ancestors too: the loaded-suite hunt row. A1's design review was accepted at dc4add11f.
- Lead, 2026-12-22 (msg-1335, msg-1336): the generation-cache dependency (cb12102, declared beside lru_cache, MakeAvailable, its source dir on the include path) is committed on this branch now, so jobs and CI build it; CMakeLists.txt joins the file set once consensus-founding-adopt, which holds it for its pins, lands, and this quest lands after it. tests/cluster/test_cluster_node.cc joins the set: :1197's expectation becomes the leader's hit answering the record.
- Lead, 2026-12-21: option 2 of query-floor-wiki's site R (a records view any thread reads), not
  a per-request memo or a carried read: it removes both hops on every node, closed or clustered.
  One-delete's removal of the `closed` answer stays: a closed node's delete goes through its own
  root's tombstone (one-delete D2), so the fix is a cheap local read, not the old shortcut.
- The design starts now on docs only; the code's files (src/cluster/shard_map.*,
  src/cluster/membership_root.*, src/cluster/node.cc, src/cluster/server.cc,
  tests/cluster/test_shard_map.cc) join the set after root-close-deadline lands, which holds them.

Lead, 2026-12-23 (converge): ruling: records-view's six evidence rounds are not one defect class: (1) load reruns of cluster tests that fail before this branch too (delete_down, index_delete_http, multishard, delete_writers: hunt row, Xapiand:54fd25c82); (2) one design gap at the root's leader branch, fixed in shard_map.cc with root_read_handoff and its killed mutant m8 (4ef3a3); (3) the correctness review's G1, the design's own named tests M8-M11 not built, closed by tests only (ddd3015b7) with a fails-without job per transition. No mechanism changes in round 3; the view's design (records-view.md rev 2) stands. Lands on G1's four mutant jobs, the suite at the head, and A4's table.; the count resets after a design-lens APPROVE reviewed after it.

## May land early

None: concurrency, reviewed whole.

## Tasks

None: one contributor (design, strong, high), then implementation (strong, high).
