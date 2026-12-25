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

## Converge check (evidence budget)

Commit: Xapiand:873cb982a64463e824d836363a7dbcb982e92da2 (code at Xapiand:6ad023e76; journal only past it)
Verdict: CHANGES
Date: 2026-12-24

Scope: the converge ruling (state.json), its claims checked against `git diff master...873cb982a -- . ':!.campaign'
':!.scratch'`, docs/mechanisms/shard-checkpoint.md, the moved case and the no-d1-r6 mutant (f12bd9a62), with strata
and consensus from the worktree's .deps. By reading only: no probe job; each fact below has its file:line.

### Answers

1. **owes() ⇒ owed ⇒ an autocommit scheduled or running.** Kept at every end of `autocommit` that pinned the index
   (shard.cc:2364-2366, after every catch), at the open's end (shard.cc:620), across a role change (the barrier's raw
   `rejected` is a std::exception: settled(true), debounced), a demotion (hot to warm keeps the payload and the group;
   a resident pin waits on `demoting`, catalog_pin.hh:266-276) and a reopen (a new `ShardGroup`, its replay recounts
   and the open's end settles). `settled` and `counted` race safely: both set `owed` by exchange, so one fires; a
   `modified` lost to commit_group's store (shard.cc:938) is re-set by the next `owe`. One end latches it: the empty
   resident pin, D9.
2. **D1 is safe.** A non-leader's checkpoint cuts at most what applied, at or below its durable commit
   (core.h:1032-1035), and keeps every entry past the cut (core.h:1046-1062); it can persist a prefix that lacks an
   ack=none write the leader applied, which is not a loss: the write is in the retained log above the cut (if committed
   it applies later; if not, a new leader may truncate it, which master's barrier does not prevent either). The
   witness `unapplied_` stays set, so every later read or write turn still takes the barrier (pool.cc:390-397). A
   leadership snapshot that goes stale (a replica elected right after the check) only checkpoints a leader's prefix
   without the barrier: the same argument. Under the quest's contract (checkpoint and turn semantics unchanged)
   acceptable; one user-visible narrowing is D12.
3. **The moved case is valid proof, read with its failing check.** At no-d1 (f12bd9a62: the barrier at every role,
   `unapplied_` always cleared) the notice can never say "its ack=none barrier skipped", so an attempt either reaches
   the path (barrier refused, no "checkpointed what it owed": False, the check "completes its owed checkpoint") or
   does not (the notice without the phrase: None, retried); five Nones fail loudly (test_replica_checkpoint.py:466).
   So it cannot pass at no-d1, and does fail if no attempt reaches the path. At the head the phrase is a sound
   witness: `unapplied_` true under a checkpoint's turn happens only when take_turn skipped (no other site sets it
   while the turn is held: shard.cc:1169, 1858, 1891 are write turns). Two notes: D10 (the mutant fails by
   construction, so its job proves D1 only by its failing message) and D11 (a head-side false failure).
4. **The model is right; the class is not closed.** One measure on `LogMeasure` and one scheduler (the autocommit)
   whose end decides `owed` is the right shape, and round 6 was a test race (the forward served at A's resume), not a
   design fault. Round 5 did change the mechanism (who clears `owed`: C1), so "rounds 5-6 changed proof, not
   design" is half true (D13). But C1's class (an end of the owed autocommit that leaves nothing scheduled) has one
   more site, marked moot by argument in the table (shard-checkpoint.md:39) and in the journal's site list: D9.

### Findings

| ID | Blocking | Kind | Where | Finding | Evidence |
|---|---|---|---|---|---|
| D9 | yes | defect | src/database/shard.cc:2341-2344; docs/mechanisms/shard-checkpoint.md:39 | The owed autocommit's empty-pin end returns before `settled`, latching `owed` while the group lives. The table's premise ("`pin_chore` empty: the group is closing, the reopen settles") is false for a refused close: a resident pin on a `closing` slot answers empty at once (strata catalog_pin.hh:268, unlike `opening`/`waking`/`demoting`, which it waits on); the sweep takes an idle warm slot `{0, open}` to `closing` (catalog.hh:22-24) and its chore refuses when `close_ready()` is false (catalog_transitions.hh:518-563), which it is whenever `applied_since_commit_ != 0` (index_open.hh:220), exactly an owed replica's state; `close_refused` returns the slot to its prior state with the payload and group untouched (catalog_transitions.hh:677-683). So an owed pin landing in that window ends with `owed` set and nothing scheduled; `counted()` then never fires (shard_group.cc:937) and at a follower nothing else schedules an autocommit but `app.freed`: its log fills, A1's stall. Reachable at a follower no request pins (idle past `close_idle` while applies continue: every sweep period re-enters `closing` and refuses), and by cap closes under the many-indexes workload; rare per event, permanent once hit. Class: C1's, "the owed checkpoint always runs or stays scheduled". Fix options: (a) make empty mean gone: a resident pin waits on `closing` for its outcome (a strata change: the quest says stop for the lead); (b) in Xapiand, the empty-pin end re-arms on the debounce while the catalog still holds the slot (a lookup that takes no pin); (c) another owner the pre-pin end can reach. Test (fails without): a test switch making the first owed autocommit's pin answer empty once per process (as XAPIAND_OWED_CHECKPOINT_FAILS_ONCE), A2's stream case first; at 6ad023e76 the follower closes owed and the stream stalls. | file:line in Finding; not run |
| D10 | no | gap | tests/cluster/test_replica_checkpoint.py:431-466 | The no-d1 fails-without cannot pass by construction (the witness is D1's own output), so its exit code alone proves nothing: the job proves D1 only if its failing check is "completes its owed checkpoint" (with `consensus call rejected` in A's log), not "none of 5 attempts reaches D1's path". The lead reads that line when the job runs; or the witness moves before the skip (a notice at take_turn naming `unapplied_` at a non-leader's checkpoint turn), present at head and mutant alike. | file:line |
| D11 | no | gap | tests/cluster/test_replica_checkpoint.py:395-425, 87-88 | An owed checkpoint that completes before `mark` (A's delayed autocommit, 45 s from the owe, expiring while A is stopped: the down-wait and the lead-move write may take up to 30 s each, then FOLLOW_SECONDS) ends the attempt False, not None: a head-side false failure, never a false pass. | file:line |
| D12 | no | gap | src/database/pool.cc:390-397; handler.cc:2541-2546 | D1 also skips the barrier for a user COMMIT or FLUSH at a non-leader (`commit()` is shared): such a COMMIT no longer waits for the outcome of this replica's earlier ack=none writes. Nothing acknowledged is lost (answer 2). Owner's call: keep, or skip only for chore pins (the autocommit, FLUSH). | file:line |
| D13 | no | nit | state.json converge ruling | "Rounds 5-6 changed proof, not design": round 5 moved `owed`'s clearing from `checkpoint()` to the autocommit's end (C1), a mechanism change; round 6 only proof. The mechanism the ruling names is round 5's, so only the sentence is off. | journal Doing, round 5 |

### Not run

No probe: D9's reachability is shown by file:line, not by a run; its fix's test above is the run. Not checked: the
no-d1-r6 job (refused by the evidence budget), A2/A4 at this head (261224-185433-f69812 queued, TSan and build-test
running), CI.
