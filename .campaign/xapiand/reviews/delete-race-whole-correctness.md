# delete-race-whole review: correctness

Commit: 809231001
Verdict: CHANGES
Date: 2026-12-23

APPROVE: lands as is, at this commit's code, with no blocking finding. CHANGES: lands once each
blocking finding's fix and its test pass the suite at the fixed commit; with only nits, an APPROVE.
REJECT: the approach is wrong; the quest is re-planned. APPROVE pending J1 J2: an APPROVE once the
named jobs pass (a fails-without job by failing); the tool settles it, CHANGES naming a job that does
not pass, and reads it pending until then. A job still running is never a gap, nor a CHANGES. A
re-check after an APPROVE covers the diff since that APPROVE's commit; a new class outside the diff is
a new quest or a hunt row, not a CHANGES.

## Evidence I relied on

None of the round's jobs had run when I reviewed: 261223-230619-37aa8a (suite), -230631-3eb145 (A2 20 of
20), -230635-df0fe0 (A2 fails-without), -230639-707af8 (node-test mutant) and -230642-870b98 (A3 node
test) were all still queued. I accepted nothing on their account. The A1 cause in the journal fits the code:
`leave` releases its remove gate before `at("acking")` and the ack (src/database/index_delete.cc:644-672).
At the base, `resolve_index_endpoints` saved settings before `place_index`. The original log
(job 261223-212313-b34220, log line 90814) shows the second row's setup failure.

## What I checked myself

Scripts are in `/Users/kronuz/code/Kronuz/Xapiand/.scratch/xapiand/review-delete-race-whole-correctness/`:

- `strict_probe.py BINARY` boots one node, sends creates that the resolve refuses, then reads the settings
  document and the record (DELETE answers 204 when a record exists and 404 when none does). I ran it locally
  under `quiet light` against copies of two slot binaries. The fix binary is the quest slot's, built at
  1de554664 with this commit's manager.cc. The base binary is duplicate-boot-clock's slot, built at
  ac4007320, which has one-delete and not this fix. Output is in `strict-local.log` there.
- `run.sh`, `seams.py` (job **261223-231652-77e130**, own slot, cancelled before it ran) run the same probe, then the
  HTTP race test twice each with my own delay seams. `DRW_ACK_DELAY_MS=300` is a leave's pause before its
  ack, with the gate released and the tombstone still up. `DRW_PLACE_DELAY_MS=300` is a create's pause right
  after the root accepted its place, which widens the reverse window. Each runs once with the branch's
  src/manager.cc and once with the base's (`1de554664^`). On the branch the job fails on any race FAIL or
  any refused create that leaves a record. It restores src/ at exit.
- I walked every create path to `resolve_index_endpoints_impl` (src/manager.cc:1818-1876):
  - Writes with `creates=true`: PUT, POST, PATCH, document DELETE and COMMIT (src/server/search_views.cc:967,
    1255, 1360, 1827, 1979).
  - The foreign save `save_shared` (src/database/schemas_lru.cc:185).
  - RESTORE (search_views.cc:2260) and the batch create (src/database/handler.cc:1149).
  - A relay, which has `creates=false` (search_views.cc:3043-3045): its sender placed, and the relay itself
    never places.

  Every create reaches the new order.

Answers to the lead's questions:

1. **The reverse window.**
   - A DELETE racing a placed create: the create holds its index gate through the follow and the settings
     save. A request takes it in `pass_gates`; a foreign save takes it in `foreign_gate` with `enter`. The
     leave's `remove` waits until no writer holds the gate (index_delete.cc:162-184), so the drop comes after
     the save and the index ends deleted whole.
   - A create that fails after its place without a refusal leaves a record and no settings. The record is
     authoritative and the next writable resolve follows it. The base had the same state for a create that
     failed after its resolve.
   - A refusal inside the resolve now comes after the place. The strict settings checks run only on a
     writable resolve, so the create is placed, then refused, and the record stays (F1).
2. **The window is closed, not narrowed, on every holder.** Two orderings make "settings saved after a delete
   was accepted" impossible:
   1. The root linearizes the place against the tombstone's compare-and-set: a tombstoned record answers
      `deleted`.
   2. On each node, the gate orders the create's local writes against that node's leave drop.

   That leaves three cases:
   1. Place before the tombstone: the drop follows the writes.
   2. Place between the tombstone and the erase: refused, nothing written.
   3. Place after the erase: a new, whole index.

   Two sites fall outside this ordering, both already on main: a coordinator that is not a holder (F3) and a
   relay with no place (F4). My delay-seam run (77e130) was cancelled before it ran.
3. **A3: yes.** After every race, `whole()` requires `lost` to be empty and the marker to answer 404 after the
   204. `lost` reads back every write that answered 2xx (tests/test_index_delete_http.py:193). The marker is
   the deleted index's own document (test:192).
4. **The second row: yes, and the setup is now checked.** `not_available` maps to 503
   (src/server/http_utils.h:72). The fa9 link PUT failed on its open deadline, so fa9 stayed plain, fs9 was
   never created, and its DELETE answered 404. `until_placed` retries a setup 503 (test:65). Any other setup
   failure becomes a `("setup", ...)` FAIL row (test:169).
5. **The mutant: yes, of the fix's main hunk.** `mutant-settings-first.patch` moves the settings save back
   before the place. It leaves two things unmutated:
   - The `nullptr` to `settings` argument change. The suite's cluster tests that create with
     `number_of_shards` cover it, and my probe's control stored `number_of_shards: 2`.
   - The `follow_record` move (F2).

## Findings

| ID | Blocking | Kind | Introduced | Finding | Evidence | Fix | Class | Regression |
|---|---|---|---|---|---|---|---|---|
| F1 | yes | defect | this branch | A create that the resolve refuses now leaves a record at the root. The pre-place resolve is not writable (src/manager.cc:1841), so the strict checks are skipped there: "Value of 'number_of_shards' is missing" and "Index settings are missing" (src/index_resolver_lru.cc:675, 692, 722). `place_index` records the index (manager.cc:1846). The writable resolve at manager.cc:1867 then throws a 412. Across nodes, `follow_record_impl` (manager.cc:1865) also saves settings before that 412: a refused create keeps a record and settings, the quest's class in reverse. The refused request's defaults also fix the record's shard count for a later, corrected create. | `strict_probe.py`, `strict-local.log`: the fix binary answers the `_strict` PUT without `number_of_shards` with 412, then the DELETE answers **204** (a record). The same with no `_settings`. The base binary answers 412, then **404**. Control: an invalid count (400, refused before the place) answers 404 on both. Job 261223-231652-77e130 was meant to rerun it at this commit; it was cancelled. | Run every refusal of the writable resolve before the place. Either validate the writable settings, strictness included, in the pre-place resolve without saving, or call a validate-only step first. Add a test that fails at this head: a strict create missing `number_of_shards` (and one with no `_settings`) answers 412, then its DELETE answers 404 and `/.xapiand/indexes/<i>` answers 404 (node test or the HTTP test). | No root record or local settings for a create the request refuses | round 1 (1de554664) |
| F2 | no | gap | this branch | The `follow_record` move (journal site 4) has no test and no mutant. In a cluster of one, `Server::shards` answers `closed` (src/cluster/server.cc:803-804), so `recorded` is always empty and `follow_record_impl` never runs in the node test or the HTTP test. The mutant leaves the move in place. It matters only across nodes, with a stale shard-map view (src/cluster/shard_map.cc:670-671). | manager.cc:1864-1866; `.scratch/delete-race-whole/mutant-settings-first.patch` | A cluster test (or a node test with a stale-view seam) where a create with a cached record meets a tombstone and writes no settings; or a journal ruling that leaves it to the cluster gate. | Settings after the root accepts | |
| F3 | no | gap | main | A create coordinated by a node that holds no replica saves settings there (`follow_record_impl`, manager.cc:1865). The tombstone names only the members of the index's shards (docs/mechanisms/index-delete.md, "In a cluster", step 1), so that node's leave never runs and its settings outlive the record. Not probed (needs several nodes). Both orders do this. | manager.cc:1865; src/database/index_delete.cc:744 (`holders_of`) | Hunt candidate. | No settings outlive their record | |
| F4 | no | gap | main | A relayed write has `creates=false`. Its `pass_gates` reads the record before it takes the gate (src/server/search_views.cc:2990-3013), so the leave can drop in between. The resolve then finds the record absent (a tombstone reads as absent, shard_map.cc:665) and saves settings through the local resolver with no place (manager.cc:1867). Not probed (needs several nodes). | search_views.cc:3043-3045, manager.cc:1867 | Hunt candidate: a relay whose record reads absent writes nothing. | No settings outlive their record | |

## Not run

- My delay-seam races (job 261223-231652-77e130, cancelled before it ran: resubmit `run.sh` from the probe directory). Its branch half is the
  required probe for the next round.
- The round's own evidence jobs (37aa8a, 3eb145, df0fe0, 707af8, 870b98), all still queued. Without a
  delay, the A2 fails-without job (df0fe0) may not fail at the mutant: the journal reports 0 broken races in
  30 alone and 4x30 beside each other. The node-test mutant (707af8) is the deterministic kill.
- Anything with several nodes (F2-F4), TSan, ASan, CI.
- Notes, one line each:
  - The pre-place resolve caches the refused request's unsaved settings after the leave's forget
    (index_resolver_lru.cc `store_settings`). It is cache only, and narrower than the base, which persisted
    them.
  - The race's `lost` check reads back the writer's own index, which the DELETE never touches. A re-created
    fs's schema content is not checked.
  - Session title not checked: I ran as a subagent.
