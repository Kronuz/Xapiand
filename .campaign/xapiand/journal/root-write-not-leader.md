# root-write-not-leader: journal

State: waiting on jobs 261223-110252-eac9cd 261223-110258-a4c887 261223-110304-9a95ee 261223-110311-7652b3 261223-110320-25a63a 261223-110328-814a95 261223-110340-25dbb3 261223-110347-34caa9 261223-110354-71c797 261223-110359-b9045c (fix round 2 at Xapiand:78c845d4f, ready for review)
Quest: .campaign/xapiand/quests/root-write-not-leader.md (the lead's; never edit it)

Keep this current and commit it with the work, so a fresh contributor can continue. `campaign
status` reads State and the first step under Next. State is one of: working, waiting on jobs <ids>,
ready for review, fixing <findings>, blocked on <who>: <what>.

## Doing

One entry (a `-` bullet) per step, newest last; the live part of this journal (State, Next, Evidence,
open findings) stays under about 150 lines: `campaign journal <id> --trim` moves old entries out.

- A2: an end-to-end proposed-but-unknown write isn't reproducible here: with no partition seam, a
  placed write that can't commit waits until it is superseded or closed, past the ask's 2 s. The
  boundary rests on the consensus/strata contract (a refusal of a read or a propose places nothing,
  DRIVER.md "Staged proposals"), plus root_write_handoff's no-conflict check. A retry after the write's
  own apply shows as a conflict there. Probe 261223-041834-53ae72 runs root_write_handoff x10 at
  m2-placed-as-unplaced (912d23c7e) to see whether that check kills m2. If it does not, A2 needs a
  partition seam in the test fixture (a lead ruling: new scope).
- dcb933 (8 runs at 7e4c99d58): 4 failed, misses "create unknown" 305-510 ms (4), "replace unknown" 417 ms (1), no
  read unknowns, no conflicts; all during node 1's leave. Named from code: candidate (b). The leave transfers the
  lead; an entry placed before the transfer is on the target (consensus refuses proposals while transferring, Busy,
  which is unplaced), the new leader commits it, and the old leader's propose completes applied as a follower; then
  create_index/replace_attributes read the record back with `index_at`, which answers unknown off the leader (role
  check) or during the transfer (the read index is refused Busy). Superseded (another term's entry at the placement)
  needs the target to lack the entry, which the transfer rules out; closed needs the group closing first.
- Fix (15ff91abc): a decided write (applied, or refused at prepare) reads its answer from the replica's own applied
  records on the chore (`Group::own`, as the snapshot's cold read does), whatever its role; a refusal it cannot read
  answers unplaced (nothing placed). A failed (placed, unknown) one still reads at the leader and stays unknown.
- 53ae72 (m2 at 912d23c7e, 10 runs): 6 failed, all on the same residual unknowns, 0 conflicts: the no-conflict check
  does not kill m2. The end-to-end plan (followers stopped) cannot either: a placed write at the leader waits with no
  deadline until it commits (applied, the followers restarted) or is superseded (a follower elected; definitely not
  committed, so m2's retry is right there); the truly unknown endings (closed, compacted, fenced) need a fault seam.
  So A2 is pinned where the boundary is drawn: `membership::placed(placements, replied, accepted)` (strata's own
  placement count; unplaced only with none and no reply), used by `submit`, unit-tested by value in
  cluster_shard_map_placed_boundary. m2 rebuilt against it (d20f37f78); m1 rebuilt on 15ff91abc (ebe1d33b6).
- Probe 261223-051207-4aaea6 at 15ff91abc: root_write_handoff 0 of 8 runs failed, 0 unknown, 0 other (3 replaced,
  3-4 created a run; at 7e4c99d58: 4 of 8 failed); placed_boundary, attributes, view_write_answer, root_read_handoff pass.

- Review fix round 1 (correctness CHANGES at 15ff91abc). F1: root_write_handoff now also writes from node 2 (stays;
  its copy names the leaving leader), replacing its own path g at its stamp and creating fresh paths, values checked as
  before; `ShardMap::served_unplaced()` counts the asks `serve` answered unplaced and the test requires it above zero.
  Xapiand:610c7a8c8. Local (quiet light, worktree build): 0 of 10 runs failed, 1-4 asks served unplaced a run, 0 unknown;
  the serve-only mutant (not_leader answer removed, count kept) failed 3 of 3 locally on 1-30 unknowns a run at node 2.
  Mutants on 610c7a8c8: m4-serve-unavailable (597b755c3), m3-read-at-leader (42ad1ec84: `index_at(path, false)` at
  create_index and replace_attributes, N1), m1-leader-no-retry (a39d57ba1: ebe1d33b6's leader-branch half; its serve half is
  m4). The earlier m1 job 261223-062636-947120 (ebe1d33b6, both sites) stops counting once shard_map.cc changed.

- Fix round 2 (delete_twice regression, probes b9f98f 8 of 20 at the fix, b633b2 0 of 20 at master). Cause, from the
  code at 610c7a8c8: the second DELETE's root write is refused at prepare, `version_conflict`, against the first's
  tombstone while that is still pending. strata's writer prepares from the applied records plus this leader's commands
  not applied yet (`sp::view(ix, pending)`, membership_root.cc:704; group/submit.hh at strata:be39b21b), so the refusal
  is decided in 4-5 ms, before the first commits. 15ff91abc then reads the answer from this replica's applied records
  only (`index_at(path, decided)`, membership_root.cc:883-884, `own`): they still hold the record at the caller's
  stamp, so `moved` is false and :893-894 answer `AttributesAnswer{}`, unknown. Master read it back at the leader
  (`index_at(path)`, master:852), a read index whose round lets the first commit, so it read the tombstone: conflict,
  index_delete re-read it and answered 404. Not the unknown/unplaced boundary itself: the boundary is right (nothing
  was placed); the read-back of a decided refusal is read where the refusal's cause is not yet visible.
  Same class at create (:790-794): a create refused because the path exists only in a pending create reads it absent
  and answers no record ("did not commit"), where master read the record.
  Class: a refusal decided against this leader's writes in flight is answered only once its records show them.
  Fix: such a refusal (version_conflict whose own read still shows no conflict) answers unplaced: nothing was placed,
  so the ask is retried with the read retry's backoff; the retry's prepare refuses against the applied record (conflict
  naming it) or, if the in-flight write was lost, applies.
- Fix round 2 built: Xapiand:78c845d4f (membership_root.cc create_index and replace_attributes; test root_write_inflight,
  ctest cluster_server_root_write_inflight), docs/mechanisms/shard-groups.md (a7d924cfe). Master merged at 040d4b6c9
  (clean, cert-renewal in). Probes: 261223-093607-7d3b66 at 78c845d4f: delete_twice 0 of 20 failed (at 610c7a8c8, b9f98f:
  8 of 20), root_write_handoff 0 of 3 (its inflight part failed only on a wrong binary path, build/bin is right);
  261223-095241-e1f255: root_write_inflight 0 of 5 failed, each run 12 applied, 84 conflicts naming the applier's record,
  0 unknown, 96 of 96 creates answering the record.
- Mutants on 78c845d4f: m5-refusal-at-stamp-unknown (82aa37397: replace's refusal still at the stamp answers unknown, as
  610c7a8c8), m6-create-inflight-absent (86ceada49: a create refused against one in flight answers no record, as
  610c7a8c8), m3-read-at-leader-r2 (313fd95ff: m3 rebuilt, its two lines unchanged but the code around them moved).
  m1, m4 (shard_map.cc) and m2 (`placed`) revert code this round left alone. Refs local; the lead pushes them if needed.

## Next

1. Read fix round 2's jobs (State); on a failure, root-cause it. Then the lead re-reviews (fix round 2, the in-flight
   refusal).

## Blocked on

Nothing. cert-renewal landed; membership_root.* and tests/cluster/CMakeLists.txt are in the file set; master merged.

## Decisions

- msg-1 (lead, 2026-12-23): Option R ruled. Answer: built at Xapiand:8e650d6f8. The membership_root edit
  is `submit` (an `apart` flag answering `unplaced`; other callers keep `failed`) and the answer types
  (`AttributesAnswer::Outcome::unplaced`, `CreateAnswer`), nothing near cert-renewal's `cold_issue`.
  shard_map.cc serves unplaced as `not_leader` and retries it at the coordinator; docs/mechanisms/
  shard-groups.md says how.
- Option P (a role pre-check) was not built.

## Evidence

Jobs prove criteria by their tags (`--for A1`); paste `campaign brief`'s generated table here.
Write the rows of [artifact], [decision] and [manual] criteria (a `path`, a decision id, who
checked what). A row cites only what proves its criterion: every job it names passed at the code,
or is a fails-without result that still holds; a proof job still running stays in its row, where
`land` waits for it. Name the other jobs you examined, failures included, below the table (`campaign brief`
lists failed jobs no journal names), and answer each message by its id (msg-N).

| Criterion | Evidence |
|---|---|
| A1 | 261223-110252-eac9cd (root_write_inflight x5 at the fix); 261223-110258-a4c887 (root_write_handoff x10); 261223-110304-9a95ee (cluster_parity_delete_twice x20); fails without: 261223-110311-7652b3 (inflight at m5), 261223-110320-25a63a (inflight at m6), 261223-110328-814a95 (handoff at m3-r2), 261223-070229-fc5a95 (m4), 261223-070425-65dd9b (m1) |
| A2 | 261223-110340-25dbb3 (placed_boundary at 7e2ab3b0c); fails without: 261223-062646-43efd0 (m2) |
| A3 | 261223-110347-34caa9 (delete_writers 20 rounds beside busy loops, --cpus 8, at 7e2ab3b0c) |
| A4 | 261223-110354-71c797 (TSan cluster_shard_map_* and cluster_server_*, --cpus 4); 261223-110359-b9045c (campaign verify build-test) |

Examined, superseded at 610c7a8c8: 261223-070224-24b358, 261223-070232-456442 (m3), 261223-070243-0aa6e6 (verify,
failed: delete_twice, the regression of fix round 2), 261223-070234-822a3c, 261223-070544-d4e6e4, 261223-070548-6e5a55.
Regression probes: 261223-074254-b9f98f (delete_twice 8 of 20 failed at 610c7a8c8), 261223-074255-b633b2 (0 of 20 at master).

Probes (no criterion):
- 261223-093607-7d3b66, 261223-095241-e1f255 at the fix round 2 code: see Doing.
- 261223-062631-c4bf68 at f1f567103 (code 15ff91abc, root_write_handoff x10 before F1's writer): 0 of 10 failed.
- 261223-034253-0b1247 at ada5fea38 (unfixed): N1 reproduced, 5 of 5 runs FAIL at
  test_cluster_node.cc:2279 (unknown == 0), 2-64 unknowns per run.
- 261223-035122-fbfd85 at 8e650d6f8: build failed (create_index's test callers); superseded by 1542d3.
- 261223-041231-1542d3, 261223-041754-dcb933, 261223-041834-53ae72, 261223-051207-4aaea6: see Doing.
- msg (lead, 2026-12-23, evidence round): done, the jobs above; branch pushed at f1f567103, mutant refs pushed too.
- Mutant refs (rebuilt on 15ff91abc): refs/mutants/root-write-not-leader/m1-ignore-unplaced (ebe1d33b6: the shard
  map neither retries nor serves unplaced, for A1) and m2-placed-as-unplaced (d20f37f78: `placed` answers every
  write that did not apply accepted unplaced, placed ones included, for A2). Earlier: 5577e0022, 912d23c7e.

## Result

<When the round's jobs pass: what changed, its measured effect with numbers and the jobs behind them,
and what it leaves open. Results and how it works go in the docs of the repository it changed
(docs/perf/, docs/mechanisms/, a library's own); name them here. `campaign map` shows this.>

## Fix (review fix round 1, correctness at 15ff91abc)

| Finding | Commit | Job |
|---|---|---|
| F1 (serve's unplaced branch untested) | Xapiand:610c7a8c8 | 261223-070224-24b358 (root_write_handoff x10 at the fix); 261223-070229-fc5a95 (same at m4, --fails-without); 261223-070425-65dd9b (leader-branch site, m1, --fails-without) |
| N1 (read-back fix had no tagged fails-without) | mutant m3 on Xapiand:610c7a8c8 (42ad1ec84) | 261223-070232-456442 (root_write_handoff x10 at m3, --fails-without) |

Class (F1): unplaced is retried on every path. Sites: the leader branch (lookup_from, shard_map.cc:320-333; tested at the
leaving node, m1-leader-no-retry), `serve` (shard_map.cc:418-425; tested at node 2, m4). `ask`'s retry on not_leader is the existing
again_after rule; m4 shows a write it does not retry (unavailable) ends unknown.

Follow-ups for the lead to record (left alone this round, as asked):
- N2: the `cs::rejected` catch (membership_root.cc:716-719) sits outside `placed()` and has no test; correct by reading.
- N3: deterministic Core refusals (TooLarge, DuplicateRequest, LogFull after the retry) map to unplaced and retry to the
  deadline; Busy is served as not_leader.
- N4 (main): an applied create whose read-back fails answers no record, read as "did not commit".

## Fix (fix round 2, delete_twice regression)

| Finding | Commit | Job |
|---|---|---|
| delete_twice 503 unknown (a refusal against a write in flight read back at the stamp) | Xapiand:78c845d4f | 261223-110304-9a95ee (delete_twice x20); 261223-110252-eac9cd (inflight x5); 261223-110311-7652b3 (m5, --fails-without) |

Class: a refusal decided against this leader's writes in flight is answered only once its records show them. Sites: the
replace (membership_root.cc replace_attributes: delete, schema replace, leave ack, erase), tested by root_write_inflight's
replaces, m5; the create (create_index), tested by its creates, m6 (261223-110320-25a63a). No other submit reads its
answer back from its own records (record() and the departures read at the leader or answer the outcome alone).

Follow-up for the lead (not changed): a write refused at apply (committed, its condition failed: `proposal(c, false)`)
is `placed` unknown and read at the leader; if that read fails it answers unknown though decided and retry-safe.

## Rulings I made

- root_write_handoff runs one writer of h, so any conflict is a failure (a retry after its own apply would
  show as one); creates go on a second thread to put more asks in the lag window.
- A2's test is the boundary function's unit test, not an end-to-end run (see Doing, 53ae72): no fault seam reaches a
  placed write that ends unknown before its ask's deadline. A superseded write is placed but certainly not committed;
  it stays unknown (the ruling: placed stays unknown), though a retry would be safe: the lead may widen unplaced to it.
- tests/cluster/CMakeLists.txt (moved to cert-renewal) keeps two edits on the branch: root_write_handoff and
  placed_boundary registered as ctest cases. It comes back with membership_root.*.
- tests/cluster/test_cluster_parity_placement.cc:98 changed (one line, outside the file set): it called
  `create_index` with the old callback and would not build. Lead: add it to the set with membership_root.*.
