# one-delete: journal history

Doing entries trimmed from the journal, oldest first.

- T0 design accepted at Xapiand:a7cc23c41 (F1-F3 confirmed by jobs). D216 rulings: Q5 (a) (state the new codes in
  index-delete.md), Q2 and Q1 and Q3 out of scope, Q4 file set extended (membership_root.*, membership_node.*,
  tests/CMakeLists.txt still out: parity-rows holds them).

- T1 round 1 (implementation), master merged at 70db06896:
  - Step 1 (D1, D8): `Node::listen` opens the closed node's port in place; the swap, the tagged word,
    `Placements`, `root_step`, `exclusive_for_test`, `placement_bound` deleted; the four swap tests replaced by
    `test_the_first_token_under_load_loses_no_write` (50 rounds); shard-groups.md "The root view" rewritten.
  - Step 2a (D10): `ShardMap::place` answers `Placement::Outcome::deleted` for a tombstoned record (503);
    `test_a_foreign_save_into_a_tombstoned_index_is_refused` (open fixture now; closed fixture after step 2b).

- T1 round 2 (step 2b) at Xapiand:5809a2908 and round 3 at Xapiand:d7c06c1a3: see one-delete-history.md and the
  Evidence below.

