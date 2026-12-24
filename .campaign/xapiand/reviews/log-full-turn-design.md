# log-full-turn review: design

Commit: 8a76e4b4f
Verdict: CHANGES
Date: 2026-12-24

Scope: the design check of docs/mechanisms/shard-checkpoint.md (A3's lifecycle table) and the plan for
A1/A2, before any fix code. Read at Xapiand-wt/xapiand/log-full-turn 8a76e4b4f against the pinned strata
153f0d02 and consensus bc89f1a (.deps, matching CMakeLists.txt:752-753).

## Evidence I relied on

- None terminal: A1's fails-without job 261224-120838-2c3b0a is still running (`campaign status`); its
  result is not judged here. The journal's attribution runs (.scratch/xapiand/log-full-turn/) are read as
  the contributor's account, not as evidence.

## What I checked myself

By reading only (no build, no probe job; no fact needed one):

- The A1 cycle as stated: shard_group.cc:880-882 runs `on_checkpoint` through `read_applied`, which is
  `driver().read` then `applied_at` (strata group.hh:408-430); a leader's read is a quorum probe
  (core.h:1276-1288), a follower's is forwarded (core.h:1267, 1439-1448); a refused append acknowledges
  no probe (core.h:1782 only on success; failure branch 1784-1800). Confirmed.
- What `read_applied` gave `on_checkpoint`: (1) a read barrier, the refresh runs once this replica applied
  through the leader's commit index at the read; (2) the damage guard (group.hh:410, 414-422). Neither
  is needed for correctness of the refresh: `Shard::checkpointed` (src/engine/strata/shard.cc:1093-1099)
  clears `pending` and refreshes to what applied, on the chore, serialized with `advance` (which sets
  `pending`, shard.cc:1084-1089), so the chore hop (GroupChores::within, shard_group.h:293-311) keeps
  `pending` exact. The turn holder's own writes are applied before it (ack quorum waits on this replica's
  apply; ack=none is covered by take_turn's caught_up, pool.cc:390-392). Call 1 is right: strata's
  checkpoint already ends on the chore (group.hh:1495-1499), and a checkpoint should not wait on a peer.
- No refresh or cut at an uncommitted or truncatable position: consensus fences an Applied past its
  durable commit (core.h:1117-1118), refuses a checkpoint past `applied_` or with `applied_ > commit`
  (core.h:1035), and keeps every entry past the cut (core.h:1050-1056). A new leader truncates only an
  uncommitted suffix (core.h:1714), which is never applied. Confirmed.
- Follower cut against a lagging peer and a new leader: compacted answer (core.h:1659-1660), leader moves
  `next` (core.h:1790-1797, throws only on a conflicting committed prefix), below the leader's base it
  installs. Role changes release flights (core.h:803), so the Busy wait (group.hh:1467-1492) ends.
  Confirmed.
- Restart: recovery adopts the bundle and sets `applied_` to it (group.hh:1664-1693); the replay runs every
  entry above it through `apply_entry`, skipped ones included (group.hh:1172-1176 returns done, then
  `advance` at 1138), so the measure recounts what the log holds. Confirmed.
- Citations spot-checked and right: core.h:1032-1062, 1267, 1276, 1659-1660, 1701-1712, 1784, 1790-1797,
  1821; retained_log.h:164; types.h:131; group.hh:1114-1145, 1331-1345, 1407, 1460, 1474-1492.
- The co_await table against `grep co_await` in shard.cc, shard_group.cc and pool.cc:360-417: the sites
  under a turn are listed (the unlisted ones are before `take_turn` or after the turn's scope, e.g.
  shard.cc:1480, 1531, 1584, 1935). One reason is wrong (D1).
- The A1 test (tests/cluster/test_replica_checkpoint.py): every call has a timeout (put_doc, get,
  put_streamed, until), the bulk loop breaks at the first failure, the read-back stops at three misses,
  and SIGALRM bounds the run at 20 minutes (:225-226, :255-256), so it fails instead of hanging.

## Findings

| ID | Blocking | Kind | Introduced | Finding | Evidence | Fix | Class | Regression |
|---|---|---|---|---|---|---|---|---|
| D1 | yes | defect | this branch | The owed checkpoint at a replica that does not lead can await a peer, contradicting the table's "a follower's checkpoint works with no leader" (shard-checkpoint.md:92) and its co_await row for pool.cc:391 ("never this one", :98-99). The owed task takes the turn through `commit()` → `take_turn`, which runs `caught_up()` (a linearizable read) when `unapplied_` is set (pool.cc:390-392). `unapplied_` is set by a leader's ack=none RESTORE (shard.cc:1818, 1851) and cleared only by that read succeeding (pool.cc:392), so it survives a lost lead. At the ex-leader, now a follower, the read is forwarded (core.h:1267), refused NotLeader with no leader (core.h:1440), and otherwise needs the new leader's quorum probe, which with two voters needs this replica's ack, and so its log room, which only this checkpoint gives. Each retry fails the same way once the log is full: the A1 stall, at the follower. | file:line above; reading only | The owed checkpoint takes the turn without the ack=none barrier at a replica that does not lead (a non-leader prepares nothing, so `caught_up` has no purpose there; or clear `unapplied_` when the lead is lost), and the table's pool.cc:391 row says which. Test (fails without): after an ack=none RESTORE at the leader, its lead moves, then the ex-leader owes a checkpoint and completes it with the other copy stopped (no leader). | a checkpoint never awaits a peer | "" |
| D2 | yes | gap | this branch | The planned A2 log-bound check ("each replica's log under its bound", journal Next 3) cannot fail: consensus refuses every append past the bound at every replica (core.h:1701-1712), so the log is under its bound at the base too. It proves nothing about checkpoints. | journal :18-20; core.h:1701-1712 | Name the count and threshold before the code: per copy, after the run, the retained log (consensus `retained_log_bytes`, core.h:186, or charged bytes) at most half the bound plus the window (4 MiB, types.h:131), and zero capacity refusals at the follower, or its published-through past the first bound; the A2 mutant must fail that check, not only the stall. | each replica's log is cut | "" |
| D3 | no | gap | this branch | The table does not say what leaving `read_applied` drops: its read barrier (not needed, see above) and its damage guard (group.hh:410, 414-422): a refresh that meets damaged bytes then reaches commit_group as a plain error (shard.cc:892-895) instead of marking the replica damaged. The engine's other group chores lack the guard too (shard_group.cc:942-946), so this matches them. | file:line | One sentence in "Why on_checkpoint's refresh stays under the turn". | | |
| D4 | no | nit | this branch | The row "becomes leader with a full log" says its first proposal meets LogFull; with an old-term suffix above its commit the NoOp is deferred and the ready point's read is refused NotReady (core.h:1292-1295, 1943-1944), so the write answers 503 before it proposes and only the owed task cuts (owes() holds: at most a window of the log is uncommitted). | core.h:1292-1295 | Reword the row; the mechanism is right. | | |
| D5 | no | gap | this branch | The A1 test checks two holders (:146) but not that both are voters; the A1 cycle needs the follower's ack in the quorum. A learner copy would still fail the read-back but would not exercise the probe. | test :126-154 | Assert both copies are voters of the group (from its membership or the logs). | | |
| D6 | no | nit | this branch | "Every replica" names no roles: a learner (joiner) runs the same group and application, so the same path; a witness is strata's `witness` with no application (strata witness.hh:20), so it has no measure. One line in the table. | shard_map.h:60-62 | Text. | | |
| D7 | no | nit | this branch | Two measures of one log at the leader (`placed_*` and `applied_*`), and two schedulers for one owed checkpoint (a new no-debounce task, then `schedule_autocommit` retries). The table justifies the first (the in-turn pressure trigger fires first); the second could be one path, `app.freed`'s shape (shard.cc:586-591) with a zero debounce. | shard-checkpoint.md:20-25 | Owner's taste; keep or unify. | | |
| D8 | no | gap | main | `unapplied_` outliving a lost lead (D1's root) also makes every `fresh()` and `take_turn` at an ex-leader pay a forwarded read (pool.cc:390-392, 413): a hunt candidate beyond D1's fix. | pool.cc:390-392 | Hunt row for the lead. | | |

## Answers to the named risks

- read_applied's guarantee: a barrier at the leader's commit index plus the damage guard; losing the
  barrier is safe, the guard is D3. A replica cannot refresh or cut past its commit, nor at a position a
  new leader truncates (core.h:1035, 1117).
- Follower cut against a lagging peer, a leadership change mid-checkpoint, a restart: safe as the table
  says; a follower that becomes leader with a full log is cut by its owed task (D4 rewords the row).
- Every co_await under the turn: listed; the reason for pool.cc:391 is wrong at a replica that does not
  lead (D1).
- The A1 test: bounded and fails at deadlines; voters are inferred, not asserted (D5). The A2 log-bound
  check as planned is not enough (D2).

## Not run

No build, no probe job: every fact above was settled by reading. Not checked: the A1 job
261224-120838-2c3b0a's result (running); whether a forwarded read's deadline (core.h:1450-1452) and the
turn timeout interleave into a livelock in practice for D1 (D1's test settles it); the stepwise retirement's
headroom under sustained ingest at a follower (the half-bound margin is argued in the table, not measured:
A2's D2 check measures it); TSan and the suite (A4).
