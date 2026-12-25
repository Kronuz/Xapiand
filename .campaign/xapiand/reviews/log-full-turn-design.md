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

## Re-check: round 7 (D9, D10, D11, D12)

Commit: Xapiand:8906de8e519fa66ef2234575b393cca5b32f03d7 (head ce9039752: test fix cd0958407 and journal past it)
Verdict: CHANGES
Date: 2026-12-24

Scope: `git diff eb7490f20..ce9039752 -- src/ tests/ docs/` (the round past the master merge), the lifecycle table
(shard-checkpoint.md:39-50), the mutants no-d1-r7 1e4526e8f, no-d9-r7 630cbe2db and no-d12-r7 8744b9673, and the
journal's local runs (.scratch/xapiand/log-full-turn/r7/, node logs read for head-moved). I read code only: no probe
job. Each fact has its file:line.

### Answers

1. **D9.** Every end of `autocommit` now settles: A1 and A2 through `settled_unpinned` (shard.cc:2359, 2369), A4-A6
   through `group->settled` (shard.cc:2392-2394; `task::cancelled` is a std::exception, task/cancel.hh:54, so no end
   escapes the catches). The open's ends O4/O5 settle after `measure_open` (shard.cc:623-624), and O6 unlists first
   (shard.cc:706). An empty pin during a refused close is covered: a resident pin on `closing` answers none at once
   (catalog_pin.hh:268), the group is still listed because `close_group` unlists only at close_payload (shard.cc:732),
   and the debounce re-arms it. The `unpinned` case fails at no-d9-r7 (journal: the stream stalls, the follower closes
   with 15,729,198 B owed). On lifetime: the map holds raw pointers, but `settled_unpinned` settles under
   `measures_mtx_` (pool.cc:1060-1066) and every unlisting takes that lock before the group can go: close_group,
   refuse_opened_group, and `~ShardEndpoint` at the start of its body, while `group_` still lives. Only
   `refuse_opened_group` resets `group_` after its group is listed (shard.cc:717), and it unlists first. A reopen at
   the same key replaces the entry. `measure_closed` erases only its own pointer, and an old attempt that settles the
   new group does no harm: `settled` re-arms whenever `owes()`, and the debounce coalesces by key. A per-path registry
   duplicates what the catalog's slot already knows (key to payload), but without a strata change no unpinned peek
   exists, so it is the smallest owner in Xapiand (N8). It holds a lock across a callback, though: D14.
2. **D12.** Only the autocommit passes `TurnUse::chore` (shard.cc:2376 commit; shard.cc:966 settle_merges, which only
   the autocommit calls). Every other site keeps the barrier: the request commits through `Shard::commit`
   (shard.cc:1983) and FLUSH (pool.cc:2229) take `any`, and so does `checkpoint_in_turn` (shard.cc:956). Joining is
   right too. `skipped = unapplied_` is read under the turn (shard.cc:895). The flight is published only after its
   turn. An `any` commit does not join a skipped flight (shard.cc:874); it waits behind that flight's turn and finds
   `unapplied_` still set. The FLUSH check proves commit's own turn: no-d12-r7 (8744b9673, which passes `chore` to
   every commit) fails only there (journal: FLUSH 200, checkpointed past the barrier). The joined-flight condition has
   no test: D15.
3. **D10, D11.** Both are closed. no-d1-r7 removes only `skips = true` and keeps the precondition notice (1e4526e8f),
   so it fails on "completes its owed checkpoint" after the notice and the refused barrier (journal, nod1-moved
   node1.log:106-108). `mark` is now taken right after the owe (test_replica_checkpoint.py:427), and a checkpoint
   before the FLUSH ends the attempt as None (:471). One narrow false-failure band remains: D16.
4. **The class.** Nothing here latches `owed` or leaves a checkpoint unscheduled while the debounce runs. But the fix
   adds a new defect on the stop path, D14. It also makes A6's "never in a spin" (shard-checkpoint.md:44) false once
   the debounce stops: `owe(false)` falls back to `committer_commit` (shard.cc:608-611), so a re-arm runs again at once.

### Findings

| ID | Blocking | Kind | Class | Regression | Where | Finding | Evidence |
|---|---|---|---|---|---|---|---|
| D9 | no | defect | C1's: the owed checkpoint runs or stays scheduled | no | shard.cc:2366-2370; pool.cc:1037-1066 | Resolved. The empty-pin and stop ends settle on the listed measure, and the table has one row per end, none moot. The fix's lock is D14. | `unpinned` at head OK, at no-d9-r7 FAIL (journal round 7, r7/head-unpinned, r7/nod9-unpinned); test_log_full_turn 16 checks |
| D10 | no | gap | proof | no | pool.cc:408-411; test_replica_checkpoint.py:478-497 | Resolved. The precondition notice comes before the skip and survives no-d1-r7. The mutant fails on the owed checkpoint's completion. | 1e4526e8f; r7/nod1-moved (journal: node1.log:106-111) |
| D11 | no | gap | proof | no | test_replica_checkpoint.py:427, 471-474 | Resolved. `mark` is taken before A's stop, and an early checkpoint gives None, not False. | file:line |
| D12 | no | gap | only the autocommit's turn skips | no | shard.cc:874, 886, 895, 956, 966, 2376 | Resolved at every site by reading. The FLUSH check fails at no-d12-r7. | r7/nod12-moved (journal) |
| D14 | yes | defect | a re-arm that starts a commit at once once the stop began | yes (round 7) | pool.cc:1060-1066; shard.cc:603-612; control_plane.h:203-205; handler.cc:4135-4142; pool.cc:2003-2008, 2055-2064; manager.cc:1600, 1618 | `settled_unpinned` calls `LogMeasure::settled(true)`, and so `owe(false)`, under `measures_mtx_`. After Stop 2's `autocommits->stop()`, `touch` answers false and `owe` calls `committer_commit`. Once `set_control(nullptr)` has run, `run_detached` executes that autocommit with `sync_wait` on the thread that holds the lock. If the inner autocommit also ends unpinned it calls `settled_unpinned` again and deadlocks; so does any `measure_closed` (a close's start). An inner end is unpinned when a resident pin finds a slot `closing` (catalog_pin.hh:268), as Stop 3's closes do while the transport still applies (manager.cc:1514-1519), or at A1 in delay mode, where the cancelled sleep ends at once. One trigger: a follower's `counted` passes half during Stop 3, and `owe(true)` calls `committer_commit` inline. Before the control is cleared, the same chain re-posts at once instead of waiting a debounce period, a spin that lasts until the close unlists or Stop 2's deadline ends it with the control loop abandoned. Fix options: (a) `owe`'s `!now` branch does nothing when `touch` fails: the stop began and the close checkpoints what applied (Debounce's own contract, control_plane.h:222-223). This also covers A5/A6's pinned re-arm. (b) `settled_unpinned` decides under the lock and schedules after unlocking, with the autocommit's own `Endpoint`. (c) Drop A1's settle only: partial, A2 remains. Test (fails without): a listed measure whose `owe` re-enters the listing (`settled_unpinned` or `measure_closed`, the call the no-control fallback reaches), run on a thread joined with a timeout; at 8906de8e5 it deadlocks. Add table rows for the stop's events (the debounce stopped, the control cleared). | file:line; not run |
| D15 | no | gap | D12's sites | no | shard.cc:874 | The joined-flight site (`!commit_flight_->skipped`) has no test, and the journal says so. A mutant that drops it passes every case. A test switch that holds the autocommit's flight in its checkpoint, with a FLUSH issued meanwhile, would cover it. | journal round 7, D12 |
| D16 | no | gap | proof (D11's) | no | test_replica_checkpoint.py:465-476 | A head-side false failure, never a false pass. If A's delayed autocommit expires during the FLUSH's barrier wait (about 1 s: head-moved node2.log:30, 36), its `reached` and `done` lines fall in `during` and the attempt fails instead of giving None. That needs the down-wait plus the write to take about 39 s; the head run took 18.5 s. Fix: give None when `reached` precedes `refused` in `during`, and look for `done` only before `refused`. | file:line; head-moved node2.log:30-36, 73-74 |
| N7 | no | note | | no | pool.cc:2228-2232 | Owner's call, a consequence of D12. A FLUSH at a non-leader whose barrier is refused answers 500 and stops at that key: the per-key catch takes only `engine::Error`, and the refusal is a std::exception (journal: FLUSH 500 `consensus call rejected`). Later keys are not flushed. Keep it, or catch per key. | file:line |
| N8 | no | note | | no | pool.h:526-528 | The listing duplicates the catalog's key-to-payload mapping: one pool-wide mutex and one map node per open group (doc line 33). It is justified while strata offers no unpinned peek. If strata gains one, the registry goes. | file:line |
| N9 | no | nit | | no | pool.cc:408-410 | The precondition notice is INFO at every chore turn while `unapplied_` stays set at a follower: twice per autocommit, from commit and from settle_merges (head-moved node2.log:73, 75). | log |

### Not run

No probe. The evidence budget refuses tagged jobs, and reading settles D14's chain at each file:line. I did not run
it: the test D14 asks for is that run. Not checked: CI, TSan at this head, and jobs at this head (the journal lists
only local runs).

## Re-check: round 8 (D14, D15)

Commit: Xapiand:c712c167f (code; head bc7c5f6d7, journal only past it)
Verdict: APPROVE
Date: 2026-12-24

Scope: `git diff 8906de8e5..bc7c5f6d7 -- src/ tests/ docs/mechanisms/shard-checkpoint.md`, the stop table
(shard-checkpoint.md:61-76), the mutant refs no-d14-r8 1eb3089e9 and no-d15-r8 8e91349cb (diffed against c712c167f),
the journal's round 8 local runs (r8/c7-head-moved and r8/c7-nod15-moved read), and the stop path in manager.cc,
control_plane.h, pool.cc and task/coroutine.hh. Reading settled every question: no probe job.

### Answers

1. **D14.** `measures_mtx_` is a leaf lock. Only three functions take it (pool.cc:1040, 1052, 1062). Under it run only
   the map's find, emplace and erase, and `LogMeasure::settle()`, which is two atomic ops plus `owes()`'s loads
   (shard_group.cc:951-956). No call made under it posts, runs a task, waits or takes a lock. The scheduling moved out
   to the autocommit (shard.cc:2400-2401, 2412-2416), which uses its own `Endpoint` copy and no group pointer, so the
   group may be gone by then. Every `owe` site now ends in `owe_autocommit` (shard.cc:552-560). `owe(false)` touches
   the debounce, which refuses only after `stop()` (control_plane.h:199-205), and a refusal does nothing.
   `owe(true)` posts through `post_detached` (pool.cc:1997-2008), and `task::spawn` queues, never runs on the caller
   (task/coroutine.hh:244-257). Nothing runs inline. The control is set in the manager's constructor before any group
   exists (manager.cc:545), so a refused post happens only after Stop 2's `set_control(nullptr)` (manager.cc:1618).
   After Stop 2, nothing that applied is left without a checkpoint and lost. Every refusal is after the stop began,
   and Stop 3's `finish` closes each group through `close_group`, which unlists and then checkpoints
   (shard.cc:748-766). A close refused during shutdown is retried (catalog_transitions.hh:561-578). A close that throws
   or is abandoned (manager.cc:1637-1640) leaves its log standing, the replay recounts it, and the log, not the
   checkpoint, is what keeps the data. No path is left that needs the removed fallback.
2. **The stop rows.** S1-S4 hold for a stop that is not abandoned. S1 and S2: the touch is refused, and the post
   counts toward `detached()`, so the drain runs it (manager.cc:1473). S3: the post is refused, and what was queued is
   destroyed unrun. S4: the group is unlisted first. A6's "never in a spin" holds before and after
   `set_control(nullptr)`. A5 and A6 re-arm only through `touch`, on the debounce or not at all. Only A4's
   `owe(true)` re-arms at once, and only while applies outrun the checkpoint (the `modified` mark, shard.cc:630-632,
   ensures the next commit checkpoints). One omission: the abandoned stop has no row (D18). It still never spins.
3. **The new tests.** no-d14-r8 restores 8906de8e5's body: `settled(true)` runs under the lock. The test's hook then
   re-enters `settled_unpinned` on the same `std::mutex`, which deadlocks (the 10 s join and `_Exit(1)`) or throws
   EDEADLK (answer -1, so `CHECK_EQ(answer, 1)` fails). Either way it fails, and the journal shows the deadlock on
   macOS. no-d15-r8 is exactly the joined-flight condition dropped (shard.cc:909). It fails only on D15: the second
   FLUSH answers 200 (r8/c7-nod15-moved/out.txt:20), and at the head it is refused with 500
   (r8/c7-head-moved/out.txt:20). The hold switch is limited to the test, and only to the autocommit's skipped flight
   (shard.cc:938). Its log line is what the D15 step waits on. The D16 rule is the one I asked for
   (test_replica_checkpoint.py:475-497). The new None branch, a FLUSH that found nothing unapplied, cannot hide no-d12:
   there the FLUSH's checkpoint names the skipped barrier and fails the check, and five Nones fail the case anyway.
4. **Nothing reopens.** D9: A1 and A2 still settle the listed measure, and their re-arm now runs unlocked on the
   endpoint copy. The lifetime argument from round 7 no longer depends on the lock. D12: production is unchanged,
   because the hold defaults to 0. D1: no-d1-r8 still fails on the owed checkpoint's completion. The class: `owed`
   latches only after a refusal, and a refusal comes only after the stop began (point 1). The A2 re-arm is unmarked,
   but the next pinned end marks it through `owe` (shard.cc:630-632), so nothing goes unscheduled.
5. **The shape.** Inside Xapiand, "one flag, one scheduler, every end settles" is right, and eight rounds found
   defects only at its two seams: the unpinned end, and the stop. Both come from one gap, which is that Xapiand
   cannot see a closing slot's payload. The shape I would use moves that knowledge to the owner. strata's catalog
   would call a payload hook when a close is refused (`close_refused`, catalog_transitions.hh:677). The group, still
   alive and pinned by that close, then settles itself. An unpinned end would settle nothing. The listing, its mutex
   and the A1 and A2 settles would all go (N11).

### Findings

| ID | Blocking | Kind | Class | Regression | Where | Finding | Evidence |
|---|---|---|---|---|---|---|---|
| D14 | no | defect | a re-arm that starts a commit at once once the stop began | no | pool.cc:1059-1065; shard.cc:552-560, 2400-2416; shard_group.cc:951-965 | Resolved. The listing is a leaf lock that calls nothing out. A refused `touch` or post schedules nothing, and nothing runs inline. | no-d14-r8 1eb3089e9 FAIL (deadlocked), head OK 24 (journal round 8); file:line |
| D15 | no | gap | D12's sites | no | shard.cc:909, 938; test_replica_checkpoint.py:510-537 | Resolved. The joined-flight condition has a test that fails without it. | r8/c7-nod15-moved/out.txt:20 FAIL (200); r8/c7-head-moved/out.txt:20 ok (500) |
| D16 | no | gap | proof (D11's) | no | test_replica_checkpoint.py:475-497 | Resolved as proposed. | file:line |
| D17 | no | gap | D14's | no | shard.cc:552-560 | Two of the fix's owe-site changes are proved only by reading: a refused `touch` does nothing, and `owe(true)` posts and never runs inline. A mutant that restores either fallback passes every case. Inline after S3, `owe(true)` would sync_wait on the applying chore, which hangs Stop 3 once an apply passes half during the close. A unit test cannot see it, because `committer_commit` returns with no manager. Options: a test switch that notes an inline fallback, plus a stop under a full log; or accept the reading. This is the lead's call. | file:line |
| D18 | no | gap | doc | no | shard-checkpoint.md:61-76; manager.cc:1597, 1609-1619 | The stop table has no row for an abandoned stop. After an abandoned Stop 1, Stop 2 is skipped, and the debounce and control stay. After an abandoned Stop 2, the control stays. In both cases Stop 3's `run_control(0ms)` (manager.cc:1632) runs what `owe(true)` posts, so S3's and S4's "owes nothing" does not hold. It still never spins: A5 and A6 re-arm only on the debounce. Add one row. | file:line |
| N10 | no | note | | no | shard.cc:2033-2039; control_plane.h:197 | The module keeps one fallback on a refused `touch`: the write's own autocommit (`schedule_autocommit(const Shard&)`, "commit now"), which runs inline after S3. It predates this quest, is not the owed checkpoint, and runs under no lock. Debounce's comment "the caller then runs it now" now describes only that caller. | file:line |
| N11 | no | note | | no | pool.h:526-528; catalog_transitions.hh:677-684 | The shape point 5 names: a strata payload hook on `close_refused` would let the group re-owe itself and remove the listing. This supersedes N8's "unpinned peek". | file:line |

### Not run

No probe. Reading settled D14's sweep, the stop rows and the mutants' diffs. I relied on the journal for the
no-d14-r8 unit result and read the moved runs' outputs myself. Not checked: CI, TSan at c712c167f (the journal's TSan
run is at bdced24be), and jobs at this head. Those are the evidence this APPROVE lets run.
