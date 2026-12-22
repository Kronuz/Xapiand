# numeric-id-collision: journal

State: ready for review (round 1 at Xapiand:2f412b684; jobs 261222-174852-8f8bf5 test, 261222-174900-4bf1b2 mutant, 261222-174934-e2693a and 261222-174939-9963a8 20 rounds beside 8 busy, 261222-174918-45eb52 TSan, 261222-174953-669190 build-test)
Quest: .campaign/xapiand/quests/numeric-id-collision.md (the lead's; never edit it)

Keep this current and commit it with the work, so a fresh contributor can continue. `campaign
status` reads State and the first step under Next. State is one of: working, waiting on jobs <ids>,
ready for review, fixing <findings>, blocked on <who>: <what>.

## Doing

- 2026-12-22 round 1 (option 1, master merged at Xapiand:e086b6bba), fix Xapiand:d805a9cbe; mutant
  Xapiand:3ad1e741f (refs/mutants/numeric-id-collision: handler.{cc,h} back at e086b6bba, tests kept).
  Local at the fix: the A2 test 36 checks (ids 3 and 7 on all four paths), lone write 22, serial
  model 13, sharded model 549; test_node ids_are_themselves 456, spread 44 (4 per shard), stride 71.
  The change: DocIndexer's apply_range gives each
  new numeric id `id_floor`, the largest explicit numeric id after it in the range (a suffix max, one
  pass); `DatabaseHandler::replace_document_term(..., id_floor)` passes it in DB_SLOT_SHARDS (1 shard
  too, which carried none) and places the id with `new_id_shard(floor)`: the shard of the first id
  above the floor and every counter whose shard is active, the bucket placement explicit ids have.
  The 1-shard parallel path (apply_shards) puts the floor in the slot itself. `least_used_shard` and
  the uncalled `DatabaseHandler::add_document` are gone. A2's test now also checks the id: n + 2.
  Sent msg-1328 to the lead: tests/test_node.cc (stride_s3 expects least-used ids 10,13,16) and
  docs/mechanisms/{placement,document-ids-and-versions}.md are outside the file set; the lead added
  them (msg-2). Updated: test_node.cc's test_document_ids_are_themselves (a POST after PUT 2 is 3 on
  every shard count), stride_s3 (10,11,12 in shards 0,1,2, then 13 in shard 0 after the reopen) and
  the spread test's comment; both docs describe bucket placement and `id_floor`.
- Visible id change (user-visible, ruled by option 1): new numeric ids no longer stride per shard by
  load. Over 3 shards holding 2,3,5,6,8,9, three POSTs gave 10,13,16 (all in least-used shard 0)
  and now give 10,11,12 (shards 0,1,2: consecutive across buckets); a RESTORE's id-less object goes
  above the explicit numeric ids after it in the pending window. Range and type unchanged.
- 2026-12-22 round 0: wrote the deterministic tests in tests/test_loop_yield.cc (Xapiand:afc4c0ab9):
  `test_a_new_numeric_id_never_takes_an_explicit_id_later_in_its_restore` (fails at master, all
  four placements) and `test_a_lone_new_numeric_id_takes_no_written_id` (passes at master). Local
  run at master code: the RESTORE's id-less object got 2 on every path (1 and 5 shards, parallel and
  serial), total 2 + n expected, 1 + n found, GET of its id answers the explicit object's n; lone
  POST got 3 (1 shard) and 7 (5 shards), 22 checks passed. Probe job 261222-012010-dfb8e5 (both
  tests at afc4c0ab9, no `--for`) failed as expected, same lines as the local run.
- Mechanism found (A1, below); the fix lives in src/database/handler.{cc,h}, outside the set, and
  is an id-choice change the contract reserves to the lead. Stopped.

## Next

1. Lead: correctness review of round 1 (fix at Xapiand:d805a9cbe) once its jobs pass.
2. Follow-ups, not built: option 4 (the whole-stream guarantee past the pending window, hunt row);
   a counter-only Shard read for new_id_shard (R4).

## Mechanism (A1)

- An object with no `_id` in a numeric-id index gets the term NEW_NUMERIC_KEY at prepare
  (src/database/schema/index.cc:220-231); its id is issued only when it is written.
- DatabaseHandler::replace_document_term (src/database/handler.cc:2218-2224) sends it to
  least_used_shard() (handler.cc:2120-2144): the active shard with the fewest documents "as the
  writes left them" (Shard::written_load, shard.cc:1256-1262), and a floor, the largest of the
  shards' id counters.
- The shard issues next_auto_id(max(its counter, floor), shard, n) (shard.cc:988-1001,
  handler.cc:185-194): the first id above the floor in a bucket it owns (bucket = (id-1) % 1024,
  shard = bucket % n). So the new id is one of floor+1 .. floor+n, which one decided by the
  placement.
- The counters know only written ids: an explicit id raises its shard's counter when it is written
  (shard.cc:1024; logged at :895). A later object of the same RESTORE is not written yet, so the
  issued id can equal its explicit `_id`; when that object is written its replace_key write
  (shard.cc:1016) replaces the new document. One document lost, the RESTORE answers 200. Nothing
  in the DocIndexer (handler.cc:3420-3448: a new id takes the serial path after a join of the
  writes before it) looks at the objects after it.
- Why the serial-model test flakes (hunt row 15): its body (explicit 100+i, id-less every 4th)
  leaves most of floor+1 .. floor+5 explicit later, so most placements lose a document; the
  least-used shard counts a document replaced while still buffered twice
  (strata Shard::written_count, src/engine/strata/shard.cc:1392-1404, adds buffered_count), so
  the shard chosen, the id, and whether a document is lost depend on when the buffer flushes. The
  two RESTOREs disagree when they flush at different times (seen: 137 vs 136).
- Lone write: no exposure to written ids. A POST issues above every shard's counter inside the
  shard's turn (Shard::replace_document_term, shard.cc:1714-1716), and an explicit write raises the
  counter inside its turn, so it never takes an id that is written, buffered or not
  (test_a_lone_new_numeric_id_takes_no_written_id: 3 and 7 above buffered 2..n+1). Its only
  exposure is a later request naming its id, which replaces it in request order, as a PUT on any
  existing id does: the serial semantics, not a collision. Within one RESTORE the later object is
  known to the server, which is the case the quest names.

## Blocked on

Lead ruled option 1 (quest Decisions); option 4 became a hunt row. Waits for memory-floor-wiki to
land, which holds src/database/handler.{cc,h}. The options as written for the ruling:

Lead: the fix changes how a new numeric id is chosen ("reserving explicit ids" in the contract) and
needs src/database/handler.{cc,h} (the file set names src/database/doc_indexer.*, which do not
exist: DocIndexer is handler.h:515 and handler.cc:3001-3725). Options:

1. Recommended. A new id goes above the RESTORE's later explicit ids and to its own bucket's shard:
   DocIndexer::apply_range passes, for each new numeric id, the largest explicit numeric id among
   the later objects it holds (a suffix max over the range, O(n)) as an extra floor; the handler
   issues the first id above max(every counter, that floor) whose bucket's shard is active, in
   that shard (the placement explicit ids already have), instead of the least-used shard. Fixes the
   loss for every object the indexer holds, and makes the ids independent of flush timing, so
   test_new_numeric_ids_match_their_serial_model is deterministic. Ids keep range and type; they
   come out higher (above the batch's explicit ids) and spread round-robin instead of by load.
   Leaves: an explicit id in an object past the pending window (a later body chunk, after the
   pending bound wrote the new id) can still hit it, as a later request would.
2. The extra floor only, least-used placement kept: fixes the loss within the window; the
   serial-model test still flakes (ids depend on written_count's double count).
3. Exact written_count (a buffered replace counted once, src/engine/strata/shard.cc): fixes the
   flake only; documents are still lost whenever the chosen shard's next id is explicit later.
4. Whole-stream guarantee: the indexer remembers the ids this RESTORE issued; a later explicit id
   that hits one re-issues that document at a new id and updates its result. Closes option 1's
   window gap; costs a set per RESTORE, a read-back and a rewrite per hit, and more code. Can
   follow option 1.

## Evidence

| Criterion | Evidence |
|---|---|
| A1 | Mechanism above; at the fix 261222-174852-8f8bf5 (pending: the lone-write test with the A2 and placement tests). Round 0: tests at Xapiand:afc4c0ab9, at-master probe 261222-012010-dfb8e5 failed as expected: 8 of 32 checks FAIL at test_loop_yield.cc:892 (total 1+n, want 2+n) and :894 (the new id's GET answers the explicit object) on all four placements; the lone-write test passed, 22 checks (ids 3 and 7) |
| A2 | 261222-174852-8f8bf5 (A2 test, serial model, test_node placement tests at Xapiand:2f412b684, pending); mutant 261222-174900-4bf1b2 (`--fails-without` at Xapiand:3ad1e741f, handler.{cc,h} reverted to e086b6bba, pending) |
| A3 | 261222-174934-e2693a + 261222-174939-9963a8 (whole test_loop_yield, 10 + 10 rounds beside 8 busy loops; a single 20-round job needs --long, which proves nothing), 261222-174918-45eb52 (TSan, halt_on_error), build-test 261222-174953-669190 (all pending) |
| A4 | <no evidence yet> |

## Result

None yet.

## Messages

- msg-2 (lead, file set): tests/test_node.cc and docs/mechanisms/{placement,document-ids-and-versions}.md
  added; done: expectations and wording moved to bucket placement, add_document and
  least_used_shard removed, the visible id change recorded under Doing.
- msg-1: my own request, sent to the quest by mistake; resent to the lead as msg-1328 (file set:
  tests/test_node.cc, docs/mechanisms/placement.md, docs/mechanisms/document-ids-and-versions.md).
- Lead ruling (2026-12-22, coordinator message): option 1; quest parked until memory-floor-wiki
  lands; option 4 a hunt row. Done: test and probe committed, State set, pushed, no handler.cc code.

## Rulings I made

- R1 The file set's src/database/doc_indexer.{cc,h} exist on no branch; DocIndexer lives in
  src/database/handler.{cc,h}. The tests went into tests/test_loop_yield.cc (in the set), beside
  test_new_numeric_ids_match_their_serial_model, using its RunningNode and FixedRanges.
- R2 The A2 test is placement-free: explicit ids 2..n+1 after an id-less object with highest id 1
  cover every shard's next id, so whichever shard the placement picks, at master a document is
  lost; it runs 1 and 5 shards, parallel and serial path (`seams.serial`).
- R4 `least_used_shard` and `DatabaseHandler::add_document` (no caller on any path) are removed:
  one placement for every numeric id, no second placement left behind. `Shard::written_load`'s
  doccount is now unread (only its id counter is used); a counter-only read in src/database/shard.*
  (outside the set) would drop a written_count per shard per new id: follow-up, not built.
- R3 Built locally with the worktree's own `.deps` (sources cloned from leader-none-bound's; the
  home's `.deps` lacks datetime_math.cc and faultlab). `.deps/` and `build/` are untracked.
