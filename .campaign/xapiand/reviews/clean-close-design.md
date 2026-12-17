# clean-close review: design

Commit: Xapiand:4581f347a
Verdict: APPROVE pending 261217-040505-f8a269 261217-040508-3881bc
Date: 2026-12-17

Scope: the converge ruling (Xapiand:aa402d0ed): no finding was open, the design was APPROVED at 16cec668f, the
durability review was accepted at 7a88800e2, and the quest waits only on `after=cluster`. This review asks whether
the code at the head implements that ruling as one mechanism or still fixes instances. I read the quest's net diff
against the master it merged (`git diff 64cfeb1e5 4581f347a`, 11 files), its delta since 7a88800e2, the journal,
and docs/mechanisms/clean-close.md. Against 7a88800e2, the quest's own source delta is only msg-10's fix
(Xapiand:e013363a1, src/manager.cc). Everything else in `git log 7a88800e2..4581f347a` came from merging master.
cluster has landed, and the strata pin moved 7c6f95e2 → 85c64fba, which touches only placement and root records
(strata `git diff --stat`), not the group close.

## Evidence I relied on

- The durability rounds up to 7a88800e2 (reviews/clean-close-durability.md): F1-F3, the close paths and Stop 4's
  ordering. At the head the predicate and the mode code are byte-identical to those rounds (the diff-of-diffs
  above).
- The msg-10 test jobs at the head are queued: 261217-040505-f8a269 (plain) and 261217-040508-3881bc (must fail at
  the mutant Xapiand:513e7787c). The verdict is pending on them. The rest of the head's evidence (A1/A2 reruns, t10)
  belongs to the durability re-check and to A3. CI at 4581f347a (run 50048633808, including the TSan unit tests
  that found msg-10) is queued and is a landing gate.

## What I checked myself

No probe was run: reading settled each question, and the jobs that would settle the rest are already queued.
`.scratch/xapiand/review-clean-close-design/` holds the two diff captures (`old.diff` = 3fa467bb2..7a88800e2,
`new.diff` = 64cfeb1e5..4581f347a, both `-- src`).

- One mechanism, one decision point. The question "is this close staged?" is answered in one place:
  `close_group` passes `Close::deferred` exactly when `database_pool.finishing()` (shard.cc:496, pool.h:800).
  Staged closes are committed in one place, `Groups::stop` (groups.cc:438-446), in one table commit, and that runs
  from one caller, Stop 4 (manager.cc:1664-1673). The clean predicate is strata's close (applied ≤ published), not
  a Xapiand-side check. The mode travels per call through journal's own API, not through a host-wide switch, as the
  journal's "Rulings" entry says. No close path is special-cased. A sweep close after `finish()` stages and Stop 4
  commits it. `refuse_opened_group` (shard.cc:461) closes now on an open's failure, as the note's (b) says. The
  membership root's group closes (membership_root.cc:1267, 1408) are the root's, not index shards. Their stop bound
  is msg-11's, which is quest root-close-deadline.
- The pins at the head: the strata move did not reach the group close. Journal a2f10bf's `adopt_loop` and
  `commit_closes` (host.h:125, 330) are unchanged since the durability round.
- msg-10 as a class, not an instance. The journal names the class ("the manager's join completes on the main
  thread before main returns") and six sites. Both of run()'s catches now go through one routine,
  `join_with_status` (manager.cc:1094-1103). The Stop 3 throw that ended the join early and left the rest to the
  atexit handler is gone (it sat in join()'s Stop 3 loop, after the 10 ms `database_pool->join`). The dump and restore paths already join explicitly
  (main.cc:873-880, 911-918). The fix is the class's, but it leaves two shapes where one would do. See D1 and D2.
- The note's (c) gains the status stop, and its Files list names the exit test. The note matches the code.

## Findings

| ID | Blocking | Kind | Introduced | Finding | Evidence | Fix | Class | Regression |
|---|---|---|---|---|---|---|---|---|
| D1 | no | defect | this branch | run() exits two ways. The catches use `join_with_status`. The normal path (manager.cc:1129-1135) calls `shutdown_sig(0)` then `join()` and never rereads the status. A status raised during that join is therefore dropped. Here is how one arises: a task the join's drains resume (drain_control at manager.cc:1534 and 1584) fails, for example the node setup after a SIGTERM during `register_indexes` (which returns on `atom_sig != 0`, manager.cc:1306) followed by a taken HTTP port. `control_task_failed` (manager.cc:1009-1012) then sets `atom_sig = -69`. The removed Stop 3 check was the only reader of that value after the loop. Now run() returns, server() resets the manager, and main exits 0 right after logging "The node setup failed: ending the process with status 69". No data is at stake: the stop closes everything first. | manager.cc:1129-1135, 1009-1012, 1306; e013363a1 removed the Stop 3 reader | One exit routine on every path: join, then throw the status if `atom_sig` is negative after the join (the catches' captured status first). The normal path then calls the same routine. Owner's or lead's call: exiting 0 after a SIGTERM is defensible, but the log says 69. | a status stop ends with its status | msg-10 (e013363a1) |
| D2 | no | gap | main | The invariant still has a second site. `cleanup_manager` (main.cc:934-950) still calls `join()` at exit, after the main thread's thread-locals are destroyed. It does nothing only because every completed join resets `database_pool` (manager.cc:1656, checked at 1491). It decides `_Exit` from `atom_sig`, which any later signal overwrites (manager.cc:731: SIGTERM, SIGINT, SIGUSR1, SIGINFO). So if a signal lands in a status stop between Stop 3's wait and the exit, `_Exit` is skipped and `_manager`'s static destructor runs `~XapiandManager` in msg-10's order. By reading, it joins nothing and destroys only frames the join already destroyed (manager.cc:1602-1603). This was not run under TSan. | main.cc:934-950; manager.cc:731, 1491, 1656; main.cc:835-845 (server() resets the manager only when run() returns) | The design that ends the class: server() destroys the manager on the main thread on every path (a guard around `run()`, as dump and restore do), and `cleanup_manager` only maps a manager still alive to `_Exit`. A hunt row. | the manager's join completes on the main thread before main returns | "" |
| D3 | no | gap | this branch | tests/test_clean_close_exit.py takes only the first occurrence of each Stop line (`text.find`, lines 70-72). A join re-entered by the atexit handler after main's last line, which is what the removed Stop 3 throw caused once the pool's join took more than one 10 ms slice, would log its Stop lines a second time after "Removing the pid file." and still pass. In neither case is an index open, so Stop 3's wait does not iterate, and the throw's removal has no fails-without. | test_clean_close_exit.py:70-72; manager.cc:1613-1627 | Check that no Stop line follows main's last line (`rfind`), and that the join's end ("Stop 4: the journal host" when the cluster started, or "Server ended!" at -vv) comes before it. Optional. | the manager's join completes on the main thread before main returns | msg-10 (e013363a1) |

The clean close is one mechanism, with one decision point, one commit point and one caller. It is not a set of
instance fixes. msg-10's fix is a class fix. D1 and D2 are the two places where it stops short of one shape. Neither
loses data or reorders a close. D1 is the only behavior this branch changed, and the lead or owner can keep it.

## Not run

- No TSan run of the exit order (D2's late-signal path). CI's TSan unit tests at 4581f347a are queued, and the exit
  test runs as a plain job (f8a269), not under TSan.
- D1's trigger (a SIGTERM during `register_indexes`, then a taken port) was not run. It was read from the code.
- A3's t10 runs at the head are not this lens.
