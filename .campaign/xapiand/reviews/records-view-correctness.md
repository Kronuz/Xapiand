# records-view review: correctness

Commit: 349b313a3
Verdict: CHANGES
Date: 2026-12-22

The code holds up wherever I could check it. I found no stale path, no retried write, no masked
not-found and no lifetime hole. One gap blocks landing. The accepted design (revision 2,
docs/design/records-view.md:150-152) names four lifecycle transitions with their tests and mutants
M8-M11: gaining the lead, an install, turning damaged, and a write's answer. None of the four was
built, and A2 needs a test with a killed mutant for each transition in the table.

## Evidence I relied on

- 261222-234756-d47f66: suite at 349b313a3, passed. Its ctest runs the `view_*` cases and
  `root_read_handoff`.
- 261222-225819-45f004: A3 TSan at 349b313a3, passed. It covers the view cases and the
  `cluster_(shard_map|server)_` ctests.
- Fails-without jobs, each done with its test failing on the mutant:
  - m1: 261222-203739-5344e2 and 261222-203743-265e49.
  - m2-m7: 261222-203748-9eaed0, 261222-203752-5f544c, 261222-203756-31bc8e,
    261222-203801-b8f10e, 261222-203807-acc11b and 261222-203814-dbc545.
  - m8, the leader read answering once: 261222-225655-4ef3a3. It fails at
    test_cluster_node.cc:2180 with `unknown == 0`.
- 261222-225659-0d1457 at a7e05f1c5 (the same code) failed only cluster_parity_delete_writers. That
  test fails before this branch too: 261217-101231-cb65fe at d74f662ca and 261214-211540-940d7b at
  a6a28c525. It is the lead's hunt row (Xapiand:54fd25c82), not this quest's.

## What I checked myself

I read the code at 349b313a3, strata's group.hh at the pinned be39b21b, and generation-cache
cb12102. The probe scripts are under `.scratch/xapiand/review-records-view-correctness/`:
`build.sh`, `probe.sh` and `mutants.py`.

- **Probe 261223-002525-23da46 (cancelled while queued; it never ran).** It applies the design's
  M8-M11 one at a time: `role_clear`, `install_clear`, `damaged_clear` and `write_erase`. After each
  it rebuilds the cluster test binaries and runs every `cluster_(shard_map|server)_` ctest, then
  reports KILLED (with the failing tests) or SURVIVED. A KILLED line names an existing test that may
  stand as that transition's fails-without. A SURVIVED line confirms G1 for that transition.

Answers to the named risks:

1. **Stale view after a change.**
   - **At the leader, a fill cannot keep a replaced record.** The apply erases in `advance` after
     strata's write and before `applied_` moves (group.hh:1138-1142). `read_applied` runs its read
     on the chore between entries (group.hh:408-427). A fill whose generation was read before the
     erase is refused. One read after it reads the applied state.
   - **At a follower, fills are the leader's linearizable reads,** whose read index is at or past
     the commit. So a local erase before the fill's generation implies the answer includes that
     change.
   - **Every write the root applies is erased.** The root's transaction is the command's own writes
     (strata root.hh:47-62), and `RootChanges::applied` erases the path of each one
     (membership_root.cc:463-473). No namespace write escapes it.
   - **An install clears early, which is safe.** `decode` runs from `decode_whole` on the loop,
     before activation (group.hh:700-703), so the clear comes early. A follower refills from the
     leader, and a leader does not install.
   - **The other edges clear.** Keepalive paths erase, and `floor`/`paths`/`back` clear
     (shard_map.cc:139-152). `Whole::lead` comes only from a node losing its own lead
     (membership_node.cc:470-476), after the same `take` that clears (membership_root.cc:1153).
   - **No stale path found.** The edges no test covers are G1.
2. **The leader-branch retry.**
   - **It never retries a write.** `again_after(create|attributes, nullopt)` is false
     (shard_map.cc:259-266), so a refused write keeps its unknown outcome.
   - **It masks no real not-found.** Absent is an answer (`a` is set, shard_map.cc:204-214), so it
     is never retried.
   - **It backs off.** Each retry goes through `again`'s timer: 100 ms, doubling to 1 s, and it ends
     at `until` (shard_map.cc:345-358). Every `WaitBound` is finite (deadline.h:60-83).
   - m8 4ef3a3 shows the test fails without the fix.
3. **Nested paths.** `ViewKey` is the exact path. `path_of` maps each namespace key to exactly one
   path (strata records.hh:115-129). Nothing erases by prefix and no write covers a range. `twitter`
   and `twitter/user` can share a stripe, which only refuses extra fills.
4. **Lifetimes.**
   - **Hits copy a shared pointer.** A hit copies a `shared_ptr<const Kept>` under the shared lock
     (generation_cache.hh:379-385). The coroutine holds that copy, never a reference into the cache.
   - **The view outlives the chore's raw pointer.** `RootChanges::view` is a raw pointer, but its
     owner is the Group's `shared_ptr` member declared first, so it is destroyed last
     (membership_root.cc:530, :554).
   - **Callbacks are covered.** The write wrapper captures `view_` by value (shard_map.cc:298-302).
     Every continuation checks `alive` before it touches `this`.
   - I found no use after erase across a `co_await`.
5. **Values over counts.** Most view tests check values: the version, the attributes `"S"`, holders
   `{2}`, and `r.record == root.at(p)`. `root_read_handoff` counts only (N2). The four transitions
   in G1 have no test at all.

## Findings

| ID | Blocking | Kind | Introduced | Finding | Evidence | Fix | Class | Regression |
|---|---|---|---|---|---|---|---|---|
| G1 | yes | gap | this branch | Four lifecycle transitions have no test and no killed mutant: (a) `take`'s role clear on a gain, and on a loss while the replica stays; `view_lead_loss` exercises `drop()`'s clear, not this one; (b) `RootApp::decode`'s install clear; (c) `take`'s damaged clear; (d) `lookup_until`'s write-answer erase at a coordinator that holds no replica. The accepted design names them `view_lead_gain`, `view_install`, `view_damaged` and `view_write_answer` (M8-M11). A2 asks for a test per transition of A1's table, each with its mutant killed. | docs/design/records-view.md:150-152; tests/cluster/CMakeLists.txt:89-90 and test_cluster_node.cc (none of the four is present); journal mutant table m1-m7; probe 261223-002525-23da46 | Add the design's four tests, each with a `--fails-without` job at its mutant. If probe 23da46 shows an existing test KILLED a mutant, that test's job may stand for its transition instead. | the view's invalidation edges each proven | |
| N1 | no | nit | this branch | The leader-branch retry now waits out the deadline on a permanent unknown at the leader: an invalid path (`index_at` answers `RootRead{}`, membership_root.cc:745-748), or a closed group (`run`'s fallback, :1342-1344). It used to answer unknown at once. A follower already waits the same way through the leader's `unavailable`, so the shape is now one; the cost is latency on error paths only. | shard_map.cc:316-327 | None needed. Optional: answer an invalid path before `lookup`. | leader-branch retry | |
| N2 | no | nit | this branch | `root_read_handoff` counts present and unknown reads but never checks the record it read. | test_cluster_node.cc:2154-2181 | Check `r.record` against the created `h`. | values not counts | |
| N3 | no | nit | this branch | At the bound, a fill empties the whole view and refuses every fill in flight (D9, accepted). Under the many-indexes workload past 65,536 hot indexes, the view cycles. A4 cannot show this. | shard_map.cc:177-181 | None for this quest. A many-indexes measurement could decide it later. | view bound | |
| N4 | no | nit | this branch | A deposed leader now serves hits without a quorum for about 750 ms, where its reads used to refuse. The design's "hard case" accepts this. | docs/design/records-view.md:130-136 | None (accepted). | role window | |

## Not run

- Probe 261223-002525-23da46 never ran: it was cancelled while still queued (exit -1, no output).
  To rerun it unchanged, submit `sh build.sh` as its `--build` and `sh probe.sh` as its command, at
  the fixed head. Its KILLED and SURVIVED lines decide which of G1's transitions an existing test
  already covers.
- I did not run a multi-node probe of follower staleness: a replica that holds its view through an
  election, or a non-replica coordinator reading its own write. I argued both from the code, and
  G1's tests are the run that settles them.
- I did not review A4's measurements: that chain is still queued.
