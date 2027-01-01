# torn-founding review: durability

Commit: 46f0e76963e37cd263f03ee42ede0892132070b4
Verdict: APPROVE
Date: 2027-01-01

Re-review of the delta since the APPROVE at fda1769184ec (a master merge, c3acd0cfe, plus journal
commits). The sections after "Delta" are the original review at fda1769184ec and still hold.

## Delta (fda1769184ec..46f0e7696)

1. `git diff fda1769184ec HEAD -- src tests`: 13 files, all master's (put-fresh-409 and the routed-write
   / relay changes: write_route, handler, index_resolver_lru, http_relay, search_views, test_put_fresh_*,
   test_relay_deadline_http, test_route, test_cluster_parity_parts). None to src/cluster/identity.cc,
   identity.h or tests/cluster/test_cluster_node.cc (empty `--stat` for those three). Against
   origin/master (1a1ff2ccf) the branch differs in src, tests and harness only by those three files
   (identity.cc +16, identity.h, test_cluster_node.cc +106): the reviewed fix and nothing else.
2. `git diff fda1769184ec HEAD -- harness/async_allowlist.tsv`: four added rows, no change to
   identity.cc's rows. The identity.cc `file .` row already allowed 39 at fda1769184ec (branch commit
   8789ea72e); master's 2f1445eb9 (the commit the prompt calls b9d3e0b5b, which resolves in neither
   checkout) made the same 36 to 39 change, so the merge kept one identical row. The added rows are
   shard_group.cc's two run_blocking handoff rows (mutex, wait) and search_views.cc's two test-switch
   sleeps (put-fresh-409). The branch's harness/async_allowlist.tsv equals origin/master's.
3. `/usr/local/bin/python3 -I harness/async_check.py` in the worktree: exit 0, "613 hits: allow 597,
   owed 0, compiled_out 16, unclassified 0". It reports two `shrunk` lines: the shard_group.cc handoff
   rows cover 0 of 1 hit, because the `std::mutex& mtx` handoff is not on master yet (held by
   tsan-unit-races; `git grep` finds none on origin/master). That state is master's, not this
   branch's; see N4.

## Evidence I relied on

- 261231-161107-a06b42 (fails-without at mutant cea346a77, which only drops the call at
  identity.cc:595): cluster_server_resolve fails at torn2 (`ca.key`, `node.key`, `ca.pem.new`,
  `node.pem.new`) with "cluster: refused: token (... holds a join key and no certificate ...)", the exact
  exit-78 refusal of cluster-gate's seed 1. Right reason.
- 261231-152852-f6c231 failed for a harness reason (configured without -DBUILD_TESTS=ON: "ninja: error:
  unknown target 'xapiand_cluster_test_server'"), not a test result. No run of resolve_torn with the fix
  has passed yet: A2's positive run is 261231-173453-75a6bf and A4 is 261231-173454-0f17e2 (after the
  Linux build 261231-173454-922a4c), all queued at this head. They are the criteria's evidence and land
  gates; this verdict rests on the crash model below, read from the code, not on them.

## What I checked myself

Read at fda176918: src/cluster/identity.cc (found_cluster :316-335, erase_ca_key :471-474,
discard_torn_founding :480-488, resolve_identity :573-620), server.cc :803-851, consensus 1f288fc1
admission_join.h (`publish` :457-479, `stage`, `save_join_key`, `Joined::save`), and the slot's completion
PosixIO::sync_directory (a real directory fsync, then F_FULLFSYNC on macOS in full mode; failure throws).
Copy of the consensus header under ~/.scratch/xapiand/review-torn-founding/. No probe job run.

1. Crash model, founding. `publish(ca.key)` stages, syncs, renames, syncs the directory (:327), so
   `ca.key` is whole and durable before `Joined::save` stages anything. `Joined::save` syncs all three
   `.new` files, renames node.key and ca.pem, syncs the directory, renames node.pem, syncs. So node.pem
   appears only whole (staged and synced before the rename) and only after node.key and ca.pem are durable;
   a node.pem `exists` sees is never half-written. Every cut leaves `ca.key` absent (only `.new` files:
   founds) or `ca.key` plus a subset of {node.key, ca.pem} (discarded, founds) or all four (loads).
   `stage` removes a leftover `.new` before `create_exclusive`, so stale staged files never block the
   refounding. node.pem with ca.key missing is reachable only after a complete founding, via erase_ca_key
   (node.cc:303) or save_trust: both normal loads.
2. Crash model, the discard. Removes node.key and ca.pem, syncs the directory (:485), then erase_ca_key
   removes ca.key and syncs (:472-473). Cuts before :485 leave ca.key (discard again); after :485 node.key
   and ca.pem are durably gone before ca.key's unlink is issued; a cut after ca.key's unlink leaves either
   ca.key alone (discard again) or only `.new` files (founds / joins). The one bad state, node.key without
   ca.key (read as a torn join, exit 78), needs :485 missing. ca.key's erase is durable before
   found_cluster's or save_join_key's next write. No cut leaves a state that is neither whole nor discarded.
3. A3. The cluster id exists only in memory in found_cluster (`ct::fresh_identity`, :317) until node.pem
   and ca.pem hold it; server.cc:817 resolves before make_node (:829, the only port bind) and before the
   ControlSocket is made (:832) and started (Server::start, :850). A torn founding means the founding
   process died inside found_cluster, so the id never left it. node.pem is removed by no code but
   erase_retired, behind the `retired` marker resolve_identity refuses first (:576). The discard cannot
   destroy an identity a peer could hold.
4. Joining. The discard runs after load_identity (node.pem present returns at :588-593, never reaching
   :595) and after the token decodes (a malformed token throws before any removal), before join_cluster.
   A join never writes ca.key (no other `ca.key` writer in src), so a join's node.key without node.pem
   is untouched and still refuses; the test's join0/join1 check the message and that node.key is kept.
   After a torn founding with a token, ca.key's erase is synced before save_join_key writes the join key.
5. Tests. resolve_torn covers every founding prefix of item 1 (ca.key alone, with node.key, with ca.pem,
   with both; with and without staged files), checks values (a new cluster id, node 1, a second start
   loading the same cluster, founder_record's key equal to the new ca.key and unlike the old one), the
   token path's removals, both join prefixes' message and files, and a whole founding loading.

## Findings

| ID | Blocking | Kind | Introduced | Finding | Evidence | Fix | Class | Regression |
|---|---|---|---|---|---|---|---|---|
| N1 | no | gap | this branch | The discard's own ordering (the directory sync at identity.cc:485 before erase_ca_key) has no fails-without test: a mutant dropping :485 passes every test, and power_loss_check.sh cuts only the first run's log, never the restart's discard. Settled here by reading (item 2), not by a run. discard_torn_founding and erase_ca_key use std::filesystem rather than journal::IO, so journal's MemoryIO crash model cannot run them. | identity.cc:480-488, :471-474 | Hunt candidate: route both through an IO and test a cut at every sync over MemoryIO. | torn-identity ordering | "" |
| N2 | no | nit | this branch | The mutant run shows only torn2 distinguishing: torn0/torn1 pass without the fix (old code founds over a lone ca.key), and founder_record at test :2090 throws outside the `resolve` wrapper, aborting the case, so torn3-5, torn_token, join0/1 and loaded never ran against the mutant. | 261231-161107-a06b42 log :580-588; tests/cluster/test_cluster_node.cc:2090 | Optional: wrap founder_record so a mutant reports every case. | test reach | "" |
| N3 | no | nit | this branch | A directory torn by founding and then started with a token under a pre-fix binary may hold the founding's node.key as a sent join key; the discard drops it and the retry joins with a fresh key, which a single-use token may refuse as `used`. No released binary carries the old path, so a note only. | identity.cc:521, :595 | None needed before release. | torn-identity ordering | "" |
| N4 | no | nit | master | async_check reports the shard_group.cc rows at harness/async_allowlist.tsv:91-92 `shrunk` (cover 0 of 1) until tsan-unit-races lands the run_blocking handoff; exit 0, and the rows are not this quest's. | async_check output at 46f0e7696; harness/async_allowlist.tsv:91-92 | None here: the rows match once that code lands. | allowlist drift | "" |

## Not run

Delta: no build, no job, no test rerun; only the two diffs and the async_check run above. The A2 and
A4 reruns and CI at 46f0e7696 are the lead's land gates and were not waited on.

Original review at fda1769184ec: No probe job and no build; the discard's mid-cut ordering (N1) is proven by reading only. A2 at head
(261231-173453-75a6bf), A4 seed 1 (261231-173454-0f17e2, after 261231-173454-922a4c) and CI (A5) are
queued and were not waited on; nothing in this review substitutes for them. harness/async_allowlist.tsv
(outside the file set) was read, not judged: the lead's file-set item.
