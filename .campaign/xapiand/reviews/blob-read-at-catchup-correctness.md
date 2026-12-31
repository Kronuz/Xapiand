# blob-read-at-catchup review: correctness

Commit: 165a8564d (branch head 315c961f7, journal-only commits past it)
Verdict: APPROVE
Date: 2026-12-31

APPROVE: lands as is, at this commit's code, with no blocking finding. CHANGES: lands once each
blocking finding's fix and its test pass the suite at the fixed commit; with only nits, an APPROVE.
REJECT: the approach is wrong; the quest is re-planned. APPROVE pending J1 J2: an APPROVE once the
named jobs pass (a fails-without job by failing); the tool settles it, CHANGES naming a job that does
not pass, and reads it pending until then. A job still running is never a gap, nor a CHANGES. A
re-check after an APPROVE covers the diff since that APPROVE's commit; a new class outside the diff is
a new quest or a hunt row, not a CHANGES.

## Evidence I relied on

All at b67e24890 (code = 165a8564d), read from the job logs, not the journal:

- 261231-065348-b12e06 (live test): node1 killed with P_H 39 > P_b 7, reopened serving below P_H, held replay
  resumed on a read; 1786 reads: 1782 200 byte-equal, 4 503, 0 500, 0 "ends before" lines.
- 261231-065355-720e1e (fails-without at cc9a91d8f, whose diff against 165a8564d is exactly the gate's 3 lines in
  Shard::storage_get_stored): reached the same forced state (P_H 39 > P_b 7, SERVES, RESUMES, does not lead) and
  failed only "no read answers 500" (3914 of 13066, 416 logged "ends before its locator's size").
- 261231-065351-c7c5a1 (in-process lone voter, CHECK_GT P_H > P_b, readable at open, 6 blobs byte-equal).
- 261231-065409-0230dd (A3, kill9 seeds 1-6): 0 short reads, 0 gate refusals.
- 261231-065415-0ed906 (TSan 25x in-process + test_pool blob cases) and the five TSan live sets bf3d1a c42b62
  d62d01 7335fe 438496: 25 of 25 rounds reached the forced state, 4 503 each, 0 500, no sanitizer report.

## What I checked myself

By reading the code at 165a8564d and strata at b0e267e7 (extracts under
`.scratch/xapiand/review-blob-read-at-catchup-correctness/` in the home checkout); no probe job was needed.

1. Visibility order. Steady apply (leader and replica): strata group.hh apply_entry runs `effects` (the volume
   `files.write`, shard_group.cc effects) before `transaction`/`ix_->apply`, and `applied_` moves after both, so a
   locator is never visible before its bytes. Replay after kill -9: adopt (group.hh ~1740-1760) sets
   `readable_at_ = P_H` and `applied_ = P_b`; every document in (P_b, P_H] is gated by readable() at the one blob
   read site (storage_read_blocking's only caller, shard.cc:2486-2498; both HTTP callers go through it,
   handler.cc:1019 and search_views.cc:2614). Leader reopen: catch_up applies through the commit index before the
   open returns (shard.cc:662-667), past P_H. Install activation: strata b0e267e7 renames set files before
   ix.install (the strata quest's, reviewed there). Merge settle in product: commits strata alone only at
   applied <= checkpointed, else checkpoints (shard.cc settle_merges), so it moves no P_H past P_b.
2. The gate. The deadline is always finite (WaitBound::deadline, cluster/deadline.h: request's deadline or 30 s
   for unrequested), so no wait is unbounded; refusals are not_available (503, http_utils.h:72), cancel is
   task::cancelled, damage is corrupt (500), matching the open's mapping (shard.cc:656). A caught-up replica pays
   one atomic load. After a damage reinstall, adopt resets readable_at_, so readable returns. read_stored is
   unchanged, so a short record at a readable replica still throws corrupt (500).
3. Switches. Both read getenv once into a static; unset, commit_group takes `checkpoint` and settle_merges takes the
   original `else if (owed)` branch byte for byte; hold_apply and blob_read_arrives return on `count() == 0`. No
   product path skips a bundle.
4. Concurrency. The poll reads only atomics (readable, damaged); the ShardGroup outlives the poll because the
   request's lk_shard pin holds the endpoint and group_ is reset only inside a failing open (shard.cc:651, 744);
   close_group keeps the object. The caller holds no view (lock_shard::pin already ran, which checks it).
5. Tests check statuses, byte equality and the node's log line; the live test fails without the gate.

## Findings

| ID | Blocking | Kind | Introduced | Finding | Evidence | Fix | Class | Regression |
|---|---|---|---|---|---|---|---|---|
| N1 | no | gap | this branch | A1 has no passing job tagged `--for A1` at the head: brief lists A1 pending; the probes that showed the race (bf68b6, c0e5f2) ran at 431988d6d. | `campaign status blob-read-at-catchup` | Lead's bookkeeping: tag a passing run for A1 or record its row. | evidence | "" |
| N2 | no | gap | this branch | readable()'s damaged and cancel branches have no test. | shard_group.cc:1210-1215 | A test_pool case: a blob read at a damaged replica answers corrupt. Or 503 for a self-repairing replica: owner's call; keeping 500 matches the open. | refusal mapping | "" |
| N3 | no | nit | this branch | commit_past_bundle() latches on first use; the in-process child sets the env after the pool is up, so an earlier commit_group or owed settle would latch it off. | shard.cc:1041-1045; test_blob_visibility.cc write_and_kill | Set the env before the child's pool starts. | test switch | "" |
| N4 | no | nit | this branch | The live test counts any 503 as the gate's, without checking its reason. | test_blob_visibility_http.py `waited` | Match "replays its log" when the 503 has a body. | test values | "" |
| N5 | no | nit | main | No test pins the short-record 500 at a readable replica. The code is unchanged, and 720e1e shows that answer still surfaces as HTTP 500. | shard_group.cc:194-202 | Hunt candidate: truncate a volume, GET, expect 500. | short record | "" |
| N6 | no | nit | this branch | The 1 ms poll is a second wait shape next to strata's applied_at waiter, which is private. | strata group.hh:1285 (after `private:` at 704) | Hunt candidate: a public readable waiter in strata. | one mechanism | "" |
| N7 | no | nit | this branch | No how-it-works note names the blob-read gate in Xapiand's docs. | diff touches no docs | A short paragraph in the shard-groups mechanism note. | docs | "" |

## Not run

No probe jobs. Not run: shutdown or fence during a blob read's poll (reasoned from shard.cc close_group and pins, not
run); a damaged replica's blob read; CI at 315c961f7 (running at review time); the branch still needs master merged
(CMakeLists.txt moved), and that merge re-runs the evidence, whose inputs include CMakeLists.txt.
