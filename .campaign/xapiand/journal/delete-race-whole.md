# delete-race-whole: journal

State: ready for review (fix round 1 confirmed at 4c340874a: ebf924, b52b7d, 4860a9; A3's mutant rebuilt as ca5920; master merge next, by the lead)
Quest: .campaign/xapiand/quests/delete-race-whole.md (the lead's; never edit it)

## Doing

- Round 1 code done at 983bccb48 (fix 1de554664, setup retry and runner 983bccb48); evidence queued (below).
- Fix round 1 (correctness review, F1 blocking, F2 gap): every refusal of the writable resolve runs before the place;
  code at 90eb9a5f7. Jobs queued below.

## Next

1. Lead: reruns at the master merge, then accept correctness with F1 confirmed by the refusal test, then land. F2 (no test for the follow_record move in a one-node cluster) stays non-blocking; F3 and F4 are hunt rows.

## Blocked on

For the lead (msg-1387): F1's one validation step lives in src/index_resolver_lru.cc and .h, outside the file set
(held by query-floor-wiki, whose hunks are `resolve_nodes` and `resolve_index_endpoints`; this branch's are
`resolve_index_settings`, two new static helpers and one declaration). Widen the set with both files.

## A1: the cause

Two failures in job 261223-212313-b34220's row, two causes.

1. (204, False, 200, [204, 503]): a create that the root refuses has already written its settings document.
   `XapiandManager::resolve_index_endpoints_impl` (src/manager.cc) ran `index_settings_resolver->resolve_index_endpoints`
   (which saves `.xapiand/indexes/<index>`) before `place_index`. A holder's leave (`leave` in
   src/database/index_delete.cc) drops the replicas and deletes the settings documents under its remove gate, releases
   the gate, and only then acks (the last ack erases the record). A foreign save waiting at that gate (`foreign_gate`,
   schemas_lru.cc) runs in that window: the LRU was forgotten, so it stores a fresh settings document (`_version` 1),
   then `place_index` answers `deleted` (tombstone still up) and the request answers 503. The erase follows: settings
   with no record and no shard files, and `GET /fs/` answers 200. A later successful create masks it, so it shows only
   when no writer creates after the erase (under load, the ack's root write widens the window).
   Repro (scratch, ~/.scratch/xapiand/delete-race-whole/repro.py; diagnostic build with DRW log lines and a 300 ms
   delay before the ack, run on a work-pool thread; 1 writer that stops at its 503): base 7 of 10 races broken with
   exactly (204, False, 200, [204, 503]), settings `{"_id":"fs0","number_of_shards":5,"number_of_replicas":0,"_version":1}`;
   timeline of race 0: `leave fs0: dropped, releasing the remove gate t=1377040498` -> `create fs0: settings resolved
   (writable=true) before the place t=1377040658` -> `place answered 3 (Index fs0 is being deleted ...) t=1377040658`
   -> `leave fs0: acked (erase when last) t=1377040886`. With the fix, same repro: 0 of 10 broken, each
   (204, False, 404, [204, 503]). Without the delay: 30 races alone and 4x30 beside each other, 0 broken (the window is
   ~4 ms there); the failure needs load.
2. (404, False, 404, [204]): the test's setup failed under load and the test did not check it: `PUT /fa9/` (the
   foreign link) answered an error after 18.6 s ("unhandled exception in PUT /fa9/: The index 'fa9/.__1' did not open
   by the request's deadline", same log), so fa9 had a plain schema, its writes never touched fs9, and the DELETE of
   the never-created fs9 answered 404. Not the race.

## Evidence

Fix round 1 at 90eb9a5f7 (jobs at 08cc97de4). Round 1's jobs at 809231001 are superseded: the code
they ran changed.

| Criterion | Evidence |
|---|---|
| A1 | this journal, "A1: the cause"; 261223-234235-d1e45c (node test at the settings-first mutant, fails-without) |
| A2 | 261224-160303-ebf924 (20 of 20 beside the suite at 4c340874a, rerun of b96078); 261223-234235-d1e45c (the settings-first mutant killed on the node test's FAIL line) |
| A3 | 261224-160303-ebf924 (every race's values at 4c340874a); 261224-160304-b52b7d (node test at 4c340874a: refused creates write nothing, rerun of 045767); 261224-172026-ca5920 (the refusal test at F1's revert rebuilt on 4c340874a, mutant/delete-race-whole/f1-r2: fails-without, FAIL test_index_delete_node.cc:462) |
| A4 | 261224-160256-4860a9 (build-test gate at 4c340874a) |
| A5 | [ci] CI at the landed commit (branch pushed after the jobs) |

Mutant: .scratch/delete-race-whole/mutant-settings-first.patch (the writable resolve moved back before the check and
the place), regenerated for 90eb9a5f7.

Local iteration (quiet light, not evidence): `xapiand_test_index_delete_node refuse` at 90eb9a5f7, closed and open:
rs1-rs7 PUT 412/400, settings 404, DELETE 404; rs1 corrected takes 3 shards. The reviewer's probe
(strict-local.log) shows the same requests at 1de554664 answer DELETE 204.

### Review findings (correctness, 809231001)

- F1 (blocking), fixed at 90eb9a5f7. Class: no root record or local settings for a request its settings refuse.
  Sites, each now refused before the place (docs/mechanisms/index-delete.md, "Refusals before the place"), one test
  case each in `test_a_refused_create_is_neither_recorded_nor_saved`:
  1. strict, `number_of_shards` missing (412) - was after the place: rs1, fails at 809231001.
  2. strict, `number_of_replicas` missing (412) - was after the place: rs2.
  3. strict, no `_settings` (412) - was after the place: rs3, fails at 809231001.
  4. `_strict` not boolean (400), 5. `number_of_shards` 0 (400), 6. not integer (400), 7. `number_of_replicas` not
     numeric (400) - already before the place (non-writable checks); rs4-rs7 hold that.
  8. a changed `number_of_shards` of a loaded or recorded index (400) - before the place for a local index (rs8:
     refused, keeps 2); for a recorded one it ran after the place and the follow's save, now against the record
     before both. Multi-node only (a cluster of one reads no record), so no single-node test reaches it.
  The refused request's defaults no longer fix a later create's count: rs1's corrected create stores 3 shards.
- F2 (non-blocking): left unmutated. In a cluster of one `Server::shards` answers closed, so `recorded` is empty and
  `follow_record` never runs in the node or HTTP test; a mutant there would survive every test this quest has. A
  multi-node test is not cheap here; the move rests on the cluster gate. Site 8's record check shares this gap.
- Found while sweeping (pre-existing on main, not fixed): a refusal after the resolve, the strict schema's "Type of
  field 'a' is missing" (412), leaves the record and the settings. .scratch/delete-race-whole/schema_probe.py: base
  ac4007320 and this branch both answer PUT 412, settings 200, DELETE 204. Hunt candidate for the lead.

## Result

The create's resolve places first, then writes: `place_index` before the settings save and before `follow_record`
(src/manager.cc, `resolve_index_endpoints_impl`). A refused place writes nothing on this node; after the erase the
place records a new index and the create writes it whole. docs/mechanisms/index-delete.md, "In a cluster" (the
paragraph after step 4) and the answers table.

## Rulings I made

- Class (one line): no node writes local state for an index before the root accepts its record. Sites: (1) a foreign
  schema's save (`save_shared`, resolve with creates) - fixed, node test checks no settings at the refused save; (2) a
  request's own index write while a tombstone stands - `pass_gates` refuses before any resolve; the node test checks no
  settings while it waits and a whole index after; (3) the batch create in src/database/handler.cc:1149 - the same
  resolve, so the same order; (4) a writable resolve of a recorded index (`follow_record`, which saves settings) - now
  after the place, so a stale cached record whose place answers `deleted` writes nothing; no deterministic test (a
  stale shards cache is not reachable from the node test's hooks).
- F1's one validation step is `apply_settings` (src/index_resolver_lru.cc); `requested_settings` exposes it for the
  check before the place. A recorded index is checked as a loaded index of the record's count: the follow makes this
  node's settings the record's, so the writable resolve after it refuses nothing the check did not. The check runs
  for every clustered writable resolve (an LRU hit for a known index), so a relay's follow is never followed by a
  refusal either.
- The HTTP race test retries a setup call that answers 503 (up to 5, 1 s apart): the setup is not the race, and the
  Dec 23 failure's second row was a setup create that did not open by its deadline under load. Any other setup failure
  is a FAIL row of its own (`("setup", statuses)`), never read as a half-whole index.
- The HTTP race's writers stop at their own 503: a refusal is each writer's last request, so a later create by the
  same writer does not hide what the refusal left. The race still ends present when a writer that was not refused
  creates after the erase.
- A3's values: after every race the test reads back every write that answered 2xx (no acknowledged write lost) and a
  marker document of the deleted index (`fs/marker`, 404 after a 204 even when a writer created the index again).
- The journal's rulings below this list came with the journal template (hunt rows of other quests); left as they are.
