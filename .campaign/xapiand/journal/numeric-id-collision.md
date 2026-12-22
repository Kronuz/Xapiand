# numeric-id-collision: journal

State: working
Quest: .campaign/xapiand/quests/numeric-id-collision.md (the lead's; never edit it)

Keep this current and commit it with the work, so a fresh contributor can continue. `campaign
status` reads State and the first step under Next. State is one of: working, waiting on jobs <ids>,
ready for review, fixing <findings>, blocked on <who>: <what>.

## Doing

- 2026-12-22 round 0: wrote the deterministic tests in tests/test_loop_yield.cc
  (`test_a_new_numeric_id_never_takes_an_explicit_id_later_in_its_restore`,
  `test_a_lone_new_numeric_id_takes_no_written_id`); building them in the worktree (`build/`, own
  `.deps` cloned from leader-none-bound's) to see them fail at master code.

## Next

1. Run both tests locally, then queue the at-master probe job (no `--for`), cite it below.

## Blocked on

Nothing yet.

## Evidence

| Criterion | Evidence |
|---|---|
| A1 | <no evidence yet> |
| A2 | <no evidence yet> |
| A3 | <no evidence yet> |
| A4 | <no evidence yet> |

## Result

None yet.

## Rulings I made

- R1 The quest's file set names src/database/doc_indexer.{cc,h}, which exist on no branch: DocIndexer
  lives in src/database/handler.{cc,h} (handler.h:515, handler.cc:3001-3725). The tests go in
  tests/test_loop_yield.cc (in the set), next to test_new_numeric_ids_match_their_serial_model.
