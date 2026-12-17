# one-delete review: design

Commit: Xapiand:7db6cca1b
Verdict: CHANGES
Date: 2026-12-16

APPROVE: lands as is, at this commit's code, with no blocking finding. CHANGES: lands once each
blocking finding's fix and its test pass the suite at the fixed commit; with only nits, an APPROVE.
REJECT: the approach is wrong; the quest is re-planned.

The shape is right: one tombstone path for every recorded index, the port opened in place first
(D1, D8), and the leave as the one holder-side delete. All three blocking findings are fixes to the
design text and the model, with no change of approach. Each one names the model probe or the
`file:line` that settles it. Line numbers are at Xapiand:09dbe9027, and `src/` and `tests/` are
identical at master Xapiand:646f3f0d3.

## Evidence I relied on

- Model M1 job 261216-130257-ca48f1 (at Xapiand:b1f2d23b2, exit 0, PASS). The model file is the same
  at Xapiand:7db6cca1b. I accepted its seven rows as reported and probed what they do not show.

## What I checked myself

- Probe job 261216-133201-bd09b4 (exit 0, at Xapiand:7db6cca1b). The script is
  `.scratch/xapiand/review-one-delete-design/model_probes.py`; rerun it with
  `campaign job submit --quest one-delete -- python3 -I <that path>`. It imports M1 unmodified and
  adds these variants:
  - P1 `unfenced_found`: M1's `unfenced`, with the pool's `found` as the code has it. A write to a
    missing replica of a tombstoned record is refused. The result: it never loses at fails=0
    (crashes 1 and 2). It loses at fails=1, because a failed leave leaves a replica that a write
    reaches.
  - P2 `split`: pass_gates' fence read and the write's apply run as two events (`search_views.cc:2956`
    reads, and `:2984` takes the gate). It never loses with 1 failure and 1 crash, or with 2 crashes:
    the fence-before-gate window is safe.
  - P3: M1 `tombstone` is not vacuous. Of its 1262 states, 535 hold a second incarnation, 455 a
    second tombstone, and 277 a write in a new group.
  - P4 `droprec`: the A2 (restart) row's mutant, a start's finish that erases the record by path. It
    never loses and every state completes, at fails 0 or 1 and crashes 1 or 2.
  - P5 `local_noclaim`: the A3 (node-local) row's mutant, a start's finish without the gate claim. It
    loses with crashes alone, so that fails-without is credible.
- I read every writer and dropper of a recorded index at Xapiand:09dbe9027:
  - Writers through `pass_gates`: the document and commit views at `search_views.cc:964-2774`.
  - Writers that skip `pass_gates`: the foreign schema save at `schemas_lru.cc:184-189` (F1), the
    foreign reload at `:943` (which reads only), `--restore` at `handler.cc:1149`, and the commits at
    `pool.cc:2181` and `shard.cc:1931`, which only flush. The resolver writes at
    `index_resolver_lru.cc:186`, `:234` and `:327` and the write at `manager.cc:1729` go to
    `.xapiand/indexes` and are node-local.
  - Droppers:
    - `index_delete::run`, `drop_here`, `finish` and `leave` (`index_delete.cc:685-830`, `:931`);
    - `finish_index_deletes` (`pool.cc:950`);
    - `DatabasePool::drop` and `drop_record` (`pool.cc:1751-1783`; only tests call `drop`);
    - `leave_replica` (`pool.cc:1394`);
    - the root's `Op::drop` (`shard_map.cc:257-261`, `:683-692`; `membership_root.cc:723`, `:1346`).
- Risk 2 (D1, D8), by reading:
  - Once the `Node` lives from start to unbind, no request's `Node*` can outlive it. `unbind` runs
    only after the request drain (`manager.cc:1606-1610`), and never when the drain is abandoned.
    `quiesce` keeps a closed node's own root readable (`server.cc:822`), so the drain's writes still
    pass the fence.
  - A half-opened port is not observable. `listen()` serves before `closed=false`, but the token
    create is answered only after `open_port` returns (`server.cc:544-567`). Schema writes are held
    until `release` (`server.cc:562-563`). So no peer, and no schema write, reaches the window.
  - The delete's crash table: I walked every row against the leave's steps and the start's order.
    Each row is recoverable, and no acknowledged write is lost (M1 `tombstone`, P2).
- Risk 3 (D2): `Server::record` reaches `ShardMap::stamped`, an `await_asio` posted to the home loop
  (`shard_map.cc:495-524`). It adds no blocking call on a reactor. The blocking `ShardMap::blocking`
  calls (`:640-647`) run in `found`'s chores, as today. On a closed node, forwarded writes do not
  exist, and resume runs through the leave. The fence on `pass_gates` writers is complete. F1 is the
  writer that skips it.
- `git tag --contains 84334ce7b` is empty: no tag carries `index.` intents, as D7 says.

## Findings

| ID | Blocking | Kind | Introduced | Finding | Evidence | Fix | Class | Regression |
|---|---|---|---|---|---|---|---|---|
| F1 | yes | gap | this branch | The class "every writer passes the tombstone" leaves one site open, and states a fence that does not exist. (1) Row 2 says "placement at the root refuses a tombstone", but `ShardMap::place` answers `placed` for any present record, tombstoned or not. Only the root's `create_index` refuses a tombstone, and `place` never reaches it for a present record. (2) Row 4, the foreign schema save, skips `pass_gates` and resolves with `creates` (so through `place`), then pins an existing replica with no root read. D2's own bullet makes a closed node's `ClusterSchemas::read` read no root. The design leaves this site to "T1 traces it", and the trace is done here: it writes the old incarnation's shard. A write that skips the fence loses an acknowledged write after one failed leave step, even with `found`'s refusal. `--restore` (`handler.cc:1149`, `creates=true`) takes the same path. Row 2's test (a PUT while tombstoned) is fenced by `pass_gates`, so it never exercises the placement claim. | `shard_map.cc:785-800`; `membership_root.cc:715-717`; `schemas_lru.cc:184-189`; `manager.cc:1783-1806`; design D2 bullet 2 and the class table rows 2 and 4. Probe P1 in job 261216-133201-bd09b4: `unfenced_found` fails=1 loses (trace: commit; step 0; fail at 1; write a@0 acked; crash; resume 1; lost). | Settle the fence in the design. Recommended: `ShardMap::place` answers a tombstoned record as refused or unknown (503), not `placed`. That one site fences every creates-resolve: the foreign save, `--restore`, and the PUT. The alternative is that `ClusterSchemas::read` reads the root for a writable read while closed. Either way, fix rows 2 and 4. Test: an index A whose leave failed with a shard left; a PUT to index B whose schema is foreign in A answers 503, and A's old shard is unchanged (document count and group). Once A's leave ends, the save creates A anew. Fails without: `place` as at `shard_map.cc:789-800`. | every writer passes the tombstone | "" |
| F2 | yes | gap | this branch | M1's control and D2's stated loss do not match the code. M1's `unfenced` founds a missing replica of a tombstoned record with the record's group. The code refuses that: `found` reads `deleted` (`pool.cc:1075-1077`), and a plain path's `create_index` refuses a tombstone. D2's window ("a write between the leave's gate release and its ack is acknowledged and then dropped") is therefore unreachable: every shard is dropped by then, and the write answers 503. So `("unfenced", 0, 1)` passes through a path the code does not have. As a result, the A2 (D2 probe) test, whose leave fails at `settings` after every shard is dropped, does not fail for its stated reason under the mutant. The PUT still answers 503 (`found`). The test fails only because nothing finishes the leave, so doc3 never answers 200: a liveness failure, not the lost write the row claims. The real loss needs a failed leave with a replica left, which is X3's row. | Probe P1 in job 261216-133201-bd09b4: `unfenced_found` never loses at fails=0 (386 and 648 states). M1 as is: `unfenced` fails=0 loses via "step 4; write a@0: acked". `pool.cc:1069-1086`; `membership_root.cc:716`. | In M1's `write`, refuse a missing replica of a tombstoned record (as `found` does), and expect `unfenced` to lose at (1, 1), not (0, 1). Restate D2's loss as a failed leave with a replica left. Make X3's row the safety fails-without. Either state the D2-probe row's fails-without as the liveness failure (doc3 stays 503, with no leave finished), or move its seam to a `shard` step before the last drop. | the fails-without proves the claim | "" |
| F3 | yes | gap | this branch | The A2 (restart) row's fails-without does not fail. With `drop_record` kept in `finish`, the start's finish erases the record before any request. On one node, nothing can tell that from the leave's ack: no new incarnation exists yet, as D5 argues for `by_path`. So the PUT after the restart survives, and the test passes under its mutant. "A restart mid-delete completes it exactly once" then has no fails-without, which A2 requires. | Probe P4 in job 261216-133201-bd09b4: `droprec` never loses, and every state completes, at fails 0 or 1 and crashes 1 or 2. | Name a mutant the test catches. Example: remove the start's `reconcile` (`manager.cc:1237`), and have the test read the record at the root right after the restart at `committed` and at `acking`, before any request. A request would meet the tombstone and finish the leave itself. Or check the exactly-once side: a second leave after the ack drops nothing, with a mutant ack that is not at the stamp. | the fails-without proves the claim | "" |
| N1 | no | nit | this branch | The deletion table omits the root's record-erase op. Once `drop_record` and `IndexRecords::drop_index` go, `Op::drop` and its handler are left. They have no caller, and they erase a record with no tombstone or stamp. | `shard_map.cc:257-261`, `:683-692`; `membership_root.cc:723-735`, `:1346` | Add them to "What is deleted" and to the grep gate (wire ops stay open until release). | one delete path | "" |
| N2 | no | nit | main | `leave_replica` drops with `only_group` 0, keyed only through the replica list's group lookup. It is a replica retire, not an index delete, and nothing reaches it on a closed node. The design's dropper list should still name it, as kept and why. | `pool.cc:1385-1394` | Name it in the class section. | one delete path | "" |
| N3 | no | nit | this branch | D8 has no crash rows for `listen()`'s steps. My reading: a crash before the marker restarts closed, and the token create was never answered. A crash after it restarts open and binds at the start. | `server.cc:544-567`, `:597-618` | Add the rows (bind, marker, serve) beside the delete's crash table. | first token in place | "" |
| N4 | no | nit | this branch | The D8 test's fails-without, "reverting `listen()` to the remake", is today's code, swap included, which passes. Say "the remake with the swap deleted". | design, Tests table, row A2 / D8 | Reword. | the fails-without proves the claim | "" |
| N5 | no | nit | this branch | A closed node's answers change. Its DELETE answers 204 where round 97 answered 504 (detach) or 500 (kept intent), and its writes answer 503 while a leave is pending. This is the quest's outcome, not an owner fork, but it is user-visible. | design D4; lifecycle tables | State it in `docs/mechanisms/index-delete.md` when T1 rewrites it. | "" | "" |
| N6 | no | nit | this branch | An `index.` intent that D7 refuses at the start keeps its replicas. If round 97 had already dropped the record, `register_indexes` may record them again. This happens only on dev nodes: no tag carries the format. | `pool.cc:1964-1995`; `git tag --contains 84334ce7b` (empty) | One line in D7's remedy. | "" | "" |

Risk 5: the rows A2 (X3), A3 (node-local, P5), A2 (one suite, two fixtures), A3's grep gate, A4,
A5 and M2 are value-checking, and each fails-without is credible or not needed. Q2 (a document DELETE
creates its index) is correctly the owner's call and outside this quest. I found nothing else
user-visible beyond N5.

## Not run

- No C++ probe. F1's path is shown from `file:line` and model P1, not from a running node. T1's F1
  test is that run.
- The open cluster's follower caches: `ShardMap::stamped`'s cache (`shard_map.cc:501-507`) and
  `placed_` (`:781`) against a fresh tombstone, on many nodes. This is the cluster quest's domain,
  not one node's.
- D9 (a) to (c), which the design assigns to T1's first jobs.
- M2.
- The session check: this reviewer runs as a subagent, not as a titled
  `xapiand · reviewer one-delete design` session.
