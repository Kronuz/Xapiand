# asan-delete-flakes review: correctness

Commit: Xapiand:dbb87fa12
Verdict: APPROVE
Date: 2026-12-21

## Evidence I relied on

- 261221-221456-1e464f (passed, f601f3555): 0 of 50 rounds failed under ASan + UBSan beside 4 busy
  processes. `git diff f601f3555 dbb87fa12 -- ':!.campaign'` is empty, so it is the head's code. The
  build is ASan + UBSan, Debug, -O1, asserts on (261221-221109-5fbbce's cmake line).
- 261221-225858-2fc544 (failed as expected, bd2c3a9f7, master's test): 25 of 50 rounds failed. Its log
  rebuilds `tests/test_index_delete.cc.o` and prints master's failure line (no `listed:` suffix), so
  it ran master's test, not the head's binary. bd2c3a9f7 and the head differ only in that test file.
- 261221-225854-d99909 (fails-without, held, 8f000906bc3c, parent f601f3555): the mutant removes only
  the release and the settle. It failed 3 of 3 rounds at every create cut 0-9 with
  `listed: 2a:pending` on FAIL lines test_index_delete.cc:1749-1750. It holds: the test file is
  unchanged since f601f3555.
- 261221-225900-662ccc (passed, probe): in the two-voter window ({node1, node2}), killing node2
  leaves no root leader answering `token list`. With three voters, one answers. CI run 50916740996's
  log matches the claim: "node3 joined as a member (2)", the four FAILs ending "node remove 2 ...
  no root leader answers", then the 180 s timeout.

## What I checked myself

No probe jobs were needed. Every question is settled by the jobs above together with these
`file:line` readings at dbb87fa12.

1. Question 1, product readers of a `pending` entry while its promote is queued
   (src/database/pool.cc:1454, posted by listed_live from src/database/shard.cc:378). None reads it
   as a lost or wrong index:
   - `held_marker` (pool.cc:1174-1180) and `begin_drop` (pool.cc:1542) ignore the state.
   - `join_replica`, `leave_replica` and `check_member` (pool.cc:1369, :1404, :1436) refuse only
     `dropping`, so a `pending` entry counts as present.
   - `wake` (pool.cc:1747) opens a founded `pending` entry like a `live` one.
   - `start_replicas` (pool.cc:1665-1708) and `register_indexes` (pool.cc:1953-1957) read `live`
     only. Both run at start: `start_replicas` before any open (pool.cc:920), and
     `register_indexes` from setup_node_task before make_servers (manager.cc:1273), when no request
     can found yet.
   - After a power cut, a `pending` entry is settled by the start: its marker is read, or written
     again from the entry's bytes, then put `live` (pool.cc:1688-1703). The promote syncs the marker
     before turning the entry `live` (pool.cc:1458-1469), and a failed sync leaves it `pending` for
     that start.
2. Question 2, the fix is test-only. The product diff is tests/test_index_delete.cc alone.
   `PoolTestAccess` was already a friend on master (src/database/pool.h:189, :402, :459), and no
   product line changed.
   - `settle_list_work` is `replica_work_->wait()`, the drain the product uses itself in
     `~DatabasePool` (pool.cc:1845, :1867). That wait does not end the group: strata executor.hh:28-35
     says wait() returns once nothing is queued or running and may be called from outside the group.
   - It waits for the right thing. `replica_work_` is posted at exactly three places: the list's
     checkpoint (pool.cc:915), the promote (:1454) and wake (:1731). A checkpoint changes no entry
     (lookup reads changes_ first, replica_list.cc:581-586), and wake only reads. That leaves the
     promote as the one queued step that changes the list.
   - The promote is posted inside the open, before `use()` returns, so it happens before the settle.
   - The gate only delays posted work, which is a legal schedule in production, where the promote is
     unwaited by design (replica_list.h:99-102). The gate is declared after `Server`, so it is
     released before the pool is destroyed.
   - The fix makes the test stricter. A promote that never runs, or a marker sync that fails, now
     fails the test on every create cut, where before the race could hide it.
3. Question 3, the evidence is sound (above). The A1 run is at the head's code; the master rate and
   the head rate were measured in the same slot under the same load; the mutant fails deterministically
   on FAIL lines naming the cause.

## Findings

| ID | Blocking | Kind | Introduced | Finding | Evidence | Fix | Class | Regression |
|---|---|---|---|---|---|---|---|---|
| N1 | no | nit | main | The mutant's log shows that the checked Server founds anew at all ten create cuts. A `pending` entry after `found_at` comes only from a found's put (pool.cc:1272), because the start settles or erases every `pending` entry (pool.cc:1694-1703) and clears owed_ (replica_list.cc:482-489). So no create cut reaches the start's L4 rewrite of a durable `pending` entry, which the test's comment (test_index_delete.cc:1761-1762) says a cut past the put exercises. | 261221-225854-d99909 (pending at cuts 0-9) | A hunt row: check whether the create loop's cuts reach past the entry's durable put in the faultfs model | power-cut coverage of L4 | "" |
| N2 | no | gap | this branch | `campaign status` still counts 261221-221521-41fade, the probe's first run that failed on its own down-line expectation, against A3. The passing rerun 261221-225900-662ccc is not tagged `--for A3`. | `campaign status asan-delete-flakes` | The lead waives 41fade with that reason, or retags 662ccc | criterion bookkeeping | "" |

## Not run

- No probe of my own. In particular, nothing ran with the settle and the gate both removed: master's
  natural failures (24 at cut 6, 1 at cut 8) were not printed with their entries' states. They are
  attributed to `pending` by the posted-work argument in question 2 and by 0 of 50 failing at the
  head, not by a captured line.
- Strata's `placement/repair.hh` one-promotion-at-a-time step was not read. A3 rests on probe
  662ccc and on CI run 50916740996's log.
- A4 (CI at the landed commit) is still running and outside this lens.
- No sanitizer or platform other than the local ASan + UBSan slot.
