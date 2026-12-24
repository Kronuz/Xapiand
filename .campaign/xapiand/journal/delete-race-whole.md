# delete-race-whole: journal

State: ready for review
Quest: .campaign/xapiand/quests/delete-race-whole.md (the lead's; never edit it)

## Doing

- Round 1 code done at 983bccb48 (fix 1de554664, setup retry and runner 983bccb48); evidence queued (below).

## Next

1. Wait on the round's jobs; fold their results into Evidence; push the branch once only jobs remain.

## Blocked on

Nothing. For the lead: the fix is in src/manager.cc (and the new test in tests/test_index_delete_node.cc), both outside
the file set; src/manager.* is held by query-floor-wiki and stop-registry-task (src/manager.cc): widen the set.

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

| Criterion | Evidence |
|---|---|
| A1 | this journal, "A1: the cause"; 261223-230639-707af8 (node test at the settings-first mutant, fails-without) |
| A2 | 261223-230631-3eb145 (20 of 20 beside the suite, --cpus 8); 261223-230635-df0fe0 (fails-without, the same 20 at the mutant); 261223-230639-707af8 (mutant killed on the node test's FAIL line) |
| A3 | 261223-230631-3eb145 (every race's values); 261223-230642-870b98 (node test: a refused create writes nothing) |
| A4 | 261223-230619-37aa8a (build-test gate) |
| A5 | [ci] CI at the landed commit (branch pushed after the jobs) |

Mutant: .scratch/delete-race-whole/mutant-settings-first.patch (the settings resolve moved back before the place).
Superseded, not evidence: 261223-225801-9d3c88 (build-test at 1de554664, before the setup retry).

Local iteration (quiet light, not evidence): tests/test_index_delete_node.cc
`test_a_create_the_tombstone_refuses_writes_nothing` (closed and open) fails at the base on
`CHECK(call("GET", "/.xapiand/indexes/fz").status == 404)` (line 416) and passes with the fix.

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
- The HTTP race test retries a setup call that answers 503 (up to 5, 1 s apart): the setup is not the race, and the
  Dec 23 failure's second row was a setup create that did not open by its deadline under load. Any other setup failure
  is a FAIL row of its own (`("setup", statuses)`), never read as a half-whole index.
- The HTTP race's writers stop at their own 503: a refusal is each writer's last request, so a later create by the
  same writer does not hide what the refusal left. The race still ends present when a writer that was not refused
  creates after the erase.
- A3's values: after every race the test reads back every write that answered 2xx (no acknowledged write lost) and a
  marker document of the deleted index (`fs/marker`, 404 after a 204 even when a writer created the index again).
- The journal's rulings below this list came with the journal template (hunt rows of other quests); left as they are.
