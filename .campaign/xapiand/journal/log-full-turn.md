# log-full-turn: journal

State: ready for review at c5d168cba (round 9, CI fix: the checkpoint's chore hop takes no host lock on the loop)
Quest: .campaign/xapiand/quests/log-full-turn.md (the lead's; never edit it)

## Doing

- Round 9, CI fix (CI run 51714119940 at 589f863d9 red). Root cause of the ASan e2e hang: a lock-order deadlock between
  the group loop and the journal host's open lock, introduced at Xapiand:17efe9ad1 (on_checkpoint off `read_applied`).
  `checkpoint()` (src/database/shard_group.cc:884, at a959ae100) hops to `shard_group.chore()` on the group's loop JL;
  `ShardGroup::chore()` called `Groups::chore(id)` (src/cluster/groups.cc:232), which locks `open_mutex_`.
  `Groups::holds` (groups.cc:199-208) and `delete_group` (groups.cc:574-) hold `open_mutex_` across `on_loop`
  (groups.cc:105-113), a synchronous wait for a lambda on that same loop. An index's open or drop (pool.cc:1281, 1294,
  1302, 1694; shard.cc:695) calls them on a WorkPool worker while an autocommit's or COMMIT's checkpoint runs on JL:
  JL waits for the lock, the lock's holder waits for JL. A node has one JL (manager.cc:549), so every group stops,
  the root's included: the e2e's requests hang (newman 30 s each), and the stop's `Groups::stop` (groups.cc:420) would
  wait on the same lock. Proof: tests/test_log_full_turn.cc `test_a_checkpoint_takes_no_host_lock_on_the_loop` (40
  checkpoints while a thread asks `holds()` without pause): at the base 3 of 3 runs FAIL
  (`FAIL: a checkpoint deadlocked with Groups::holds`), sample .scratch/xapiand/log-full-turn/ci-hang/fix/base-sample.txt:
  `Xapiand:JL` in `checkpoint(ShardGroup&) shard_group.cc:884 -> cluster::Groups::chore groups.cc:232 ->
  std::mutex::lock`, the asker in `cluster::Groups::holds groups.cc:207` (on_loop); at the fix 3 of 3 pass.
- Fix (c5d168cba): `ShardGroup` reads its chore once at the open (`chore_scheduler`, passed to strata's group too);
  `chore()` returns it, lock-free, from any thread. docs/mechanisms/shard-checkpoint.md ("Why on_checkpoint's refresh
  stays under the turn") states the rule.
- async_check (CI item 1): harness/async_allowlist.tsv gains `pool.cc mutex measures_mtx_ 3` (O(log n) sections, atomics
  only, no I/O, await or call out; open/close chores and the unpinned autocommit on the control loop) and
  `shard.cc sleep co_await task::sleep_for 2` (the two test switches' coroutine timers, which CI also listed
  unclassified). Local `harness/async_check.sh --strict --extern strata=.deps/strata-src` exits 0. The
  `handler.cc [pool] /lock_shard/ covers 24 of 25` warning is not this branch's: handler.cc is unchanged from the
  merge base a4d24ceb6 (`git diff master...HEAD` names no handler.cc), so master shows it too; left to the lead.
- test_index_delete_http (CI item 3): its symptom (a setup PUT unanswered for 60 s, tests/test_index_delete_http.py:53,
  165) is a stopped loop, not the hunt rows' half-whole index or 503 (hunt.md near 733, 779); the race's DELETE takes
  `delete_group` under `open_mutex_` (pool.cc:1694) while its writers' `?commit` checkpoints hop on JL: the same
  deadlock. A probe job runs it at the head five times.
- Local repro notes: the plain macOS e2e passed twice at a959ae100 (one run with a 43 s GET and a 503 open deadline,
  F_FULLFSYNC-bound, the other clean); the deadlock needs the lock's holder to meet the checkpoint's hop, which ASan's
  timing on the 4-CPU runner made likely. Logs in .scratch/xapiand/log-full-turn/ci-hang/.

### Lifecycle of the hung path (owner rule V5)

| Who (thread) | Holds | Waits on | Woken by |
|---|---|---|---|
| An index's open or drop (WorkPool worker: pool.cc:1281/1294/1302 `holds`, pool.cc:1694 `delete_group`, shard.cc:695) | `Groups::open_mutex_` | its lambda on JL (`on_loop`, a promise) | JL running the lambda |
| JL, a checkpoint's continuation after `group.checkpoint()` (shard_group.cc:884, before the fix) | the shard's turn (its caller's: autocommit, COMMIT, pressure, FLUSH) | `open_mutex_` in `Groups::chore(id)` | the opener releasing it: never |
| Every other group on JL (all shards, the root) | | JL | never |
| Requests | pins, turns | a placement, a barrier or a turn on those groups | never (newman's 30 s, the request's own deadlines where they exist) |
| The stop (Stop 4, `Groups::stop`) | | `open_mutex_` | never |

At the fix the checkpoint's hop reads a scheduler kept since the open: JL takes no lock any thread holds across a wait on
JL, and the opener's lambda runs at JL's next turn.

### Sweep (class: nothing on a group loop or chore takes a lock that a thread holds across a synchronous wait on that loop or chore)

| Site (this branch's loop/chore code, and the Groups lock's readers) | Runs on | Takes | Result |
|---|---|---|---|
| `checkpoint()` hop, `ShardGroup::chore()` (shard_group.cc:884) | JL | was `open_mutex_` | the bug; fixed (cached), test above |
| `checkpoint()` `cut()`, `checkpointed.store` | JL | atomics | clear |
| `leadership()` / `leadership_here` (shard_group.cc:1128, 771) in `take_turn` | JL | `driver().state()` (consensus driver.h:312, loop-confined map) | clear |
| `LogMeasure::counted` from `ShardApplication::advance` | chore | atomics; `owe(true)` -> L_INFO, `post_detached` (control->spawn, a post) | clear |
| `settled()` / `owe(false)` -> `schedule_autocommit` -> Debounce::touch (control_plane.h:198) | control loop, open chore | the debounce's `mtx_`, O(1), no wait under it | clear |
| `settled_unpinned` under `measures_mtx_`; `measure_open`, `measure_closed` | control loop; open/close chores, ~ShardEndpoint | `measures_mtx_`, O(log n), atomics, no call out (D14) | clear |
| `Shard::checkpointed` (on_checkpoint) | chore | engine core refresh, as the engine's other chores | clear |
| ShardGroup ctor `loop_of`, `chore(id)`; `group_chores_on` (shard.cc:782) | the open's WorkPool worker | `open_mutex_` | off-loop, allowed (groups.h:215) |
| membership_root.cc:614-615 `loop_of`, `chore()` | the root's construction, off-loop | `open_mutex_` | off-loop, not this branch's |
| `Groups::bind`, `unbind`, `stop`, `open` | node start, stop | `open_mutex_` across `on_loop` | holders, not loop readers; no loop code reaches them |

## Blocked on

- Nothing.

## Messages

- None listed by `campaign brief` this session.

## Evidence

| Criterion | Evidence |
|---|---|
| A1 | 261224-210302-066d96 (the replica checkpoint test passes at the head); fails without: 261224-210416-e64839 (the head's test over master's src, base-r8: document 43 of 160 stalls 30 s, the next write 503s); attribution in the history file, "Attribution (A1, round 0)"; logs in .scratch/xapiand/log-full-turn/{base,diag,diag-docs}/ |
| A2 | round 8 at 78282c1cb: 261224-210302-066d96 (the default case at the head), 261224-210409-59e5cd (`--fails-without` at no-owe-r8); C1: 261224-210308-cbc0b3 (`failed` at the head), 261224-210413-0af736 (`--fails-without` at no-c1-r8); D1/D12/D15: 261224-210314-cc4c7f (`moved` at the head), 261224-210354-f0b1fc (no-d1-r8), 261224-210357-5e6c2c (no-d12-r8), 261224-210400-45c3b2 (no-d15-r8), each `--fails-without`; D9: 261224-210348-4a6b26 (`unpinned` at the head), 261224-210403-f6ffbf (`--fails-without` at no-d9-r8); D14: 261224-210351-028b24 (test_log_full_turn and test_shard_group at the head), 261224-210406-e130d5 (`--fails-without`, test_log_full_turn at no-d14-r8) |
| A3 | [artifact] docs/mechanisms/shard-checkpoint.md, the lifecycle table first, design-checked (CHANGES, D1-D8) and updated for D1, D3-D7 at 17efe9ad1; round 7: one row per end of autocommit and the open (A1-A6, O1-O6, none moot), the measure listing, D12's barrier rule, the unpinned case, at 8906de8e5+; round 8: the listing's no-call-under-lock rule, "The stop" (S1-S4 x owe(false), owe(true), unpinned end), A1/A2/A6 rows, D15's joined-flight proof, at c712c167f; design re-check APPROVE (Xapiand:b03002611) |
| A4 | round 8 at 78282c1cb: 261224-210249-bf71fb (`campaign verify`, build-test); TSan: 261224-210320-80def5 (test_shard_group, test_pool, the default and moved cases), 261224-210326-a63b41 (test_shard_group, test_pool, the default case), 261224-210331-2ef462 (the failed and moved cases), 261224-210418-e75366 (test_log_full_turn incl. D14's deadlock case, test_shard_group; build-tsan, those two targets only) |

## Confirms

- C1=261224-210308-cbc0b3 (the correctness review's one blocking finding: `failed` at the head, the first owed
  checkpoint per node failing once with a non-busy error, both copies cut; its mutant no-c1-r8 is 261224-210413-0af736)

## Review findings

- Correctness (dbdfaa30f) C1, C2, N1 fixed, M1 master's: history. Design converge check (873cb982a): D9, D10,
  D11, D12 in round 7 (Doing); D13 is the ruling's text, the lead's.
- Design re-check round 7 (Xapiand:dc0445129): D9-D12 resolved; D14 (blocking), D15, D16 fixed in round 8
  (round 8); N7 the lead's hunt row; N8 noted (the listing goes if strata gains an unpinned peek); N9 kept (Rulings).
- Design re-check round 8 (Xapiand:b03002611): APPROVE; D14-D16 resolved; D17 (owe-site fallbacks proved by
  reading) the lead's call; D18 (the abandoned stop's row) and N10, N11 noted for the lead.

## Result

- docs/mechanisms/shard-checkpoint.md: the replica checkpoint's lifecycle, the follower's cut, leadership and
  restart, on_checkpoint under the turn, every co_await under a shard's turn; the proof's two cases.
- tests/cluster/test_replica_checkpoint.py: A1/A2's test (3 nodes, one shard at two copies, 40 MiB of documents and a
  40 MiB stream in 4 s, the next write in its turn, read back at both copies, deadlines) and D1's `moved` case.
- src/database/shard.cc: the test switch XAPIAND_AUTOCOMMIT_DELAY_MS; the owed checkpoint's notices.

## Rulings I made

- Round 8, D14: `owe(true)` posts the debounce's own call (`fire_autocommit` -> committer_commit) through
  `post_detached` rather than calling committer_commit: run_detached runs a task inline once the control is cleared,
  which on the applying chore is a sync_wait on the chore's own work. A refused post schedules nothing, like a refused
  `touch`. The hop keeps autocommit_and_rearm (handler.cc, outside the file set) the one re-arm wrapper.
  `post_detached` moved to pool.h's public part for it.
- Round 8, D14: the unpinned re-arm is not marked (`modified`): the endpoint may be gone once the listing unlocks.
  The next attempt's pinned end (A4, a `commit` that finds nothing modified) marks it with `owe` if it still owes:
  one more autocommit in that rare case (a FLUSH committed between the owe and the empty pin).
- Round 8, N9 not done: L_DEBUG compiles to nothing without LOGGER_DEBUG (logger.h:767-772), and the moved case's
  D10 check reads the precondition notice, so the notice stays L_INFO (twice per autocommit while `unapplied_` stays).
- Round 8, N7 (the FLUSH's per-key catch) left to the hunt row, per the lead.

